// X-ray, build side: which index ranges of each chunk mesh belong to which part.
//
// The game builds a body's geometry in 4 m chunks. A chunk's build takes the parts overlapping it from the body's voxel
// tree into a list and writes part after part into submeshes (three streams each: opaque, glass, additive; a new
// submesh when one would pass the 16-bit index limit, also in the middle of a part). Nothing in the vertices says which
// part they belong to, and the CPU copies are freed after the upload. So, as the game builds:
//   - just before the part loop the list is put in a stable order with the plain building blocks first: a chunk then
//     holds its blocks in one range and every other part after them, so hiding the blocks costs one or two draws a
//     chunk instead of one per gap. Only the order of the triangles in the opaque stream changes (blocks have no glass
//     or additive geometry), so the game's own drawing looks the same;
//   - each pass of the part loop records where the part starts (the current submesh and its index count per stream);
//   - when the build returns, the starts become ranges per submesh and stream (xray_logic.h's split), kept by submesh;
//   - when a submesh is uploaded into a chunk's mesh record, its ranges move to the record's geometry resources (the
//     objects every draw of that geometry names), checked against the submesh's counts;
//   - when a chunk's mesh records are released (rebuilt, removed, the body freed), their resources' ranges go.
// The draw (draw.cpp) uses a resource's ranges only while their total equals the GL mesh's index count and the GL mesh
// is the one it first saw.
//
// Seams (xray_logic.h): the game leaves out a part's face where a neighbour covers it, so a part shown without its
// neighbours would be open there. In the editor's builds the cull test answers "not covered" for a face between two
// parts that aren't both plain building blocks; the game writes the face, and at the end of that surface's pass (the
// surface loop's step, gated) the face is copied into a seam store of X-ray's own and the submesh's counts are put
// back (seam_capture.h): the game's submesh never keeps it, so the game's meshes are what the game builds, for every
// other use of them (its thumbnail, the PLY export, the Selection Grid, the ghosted views), whatever X-ray does next.
// When the submesh is recorded and uploaded, its store is uploaded by the game's own upload into a mesh record of
// X-ray's own (released with the game's record); the draw adds it, only while a filter is on and only where a seam's
// neighbour isn't drawn. Faces between blocks stay culled (a block-heavy build would grow several times over); a block
// shown alone keeps the black back-face cap.
#include "xray_internal.h"
#include "xray_patterns.h"
#include "seam_capture.h"
#include "seam_records.h"

#include "hooks.h"
#include "log.h"
#include "native_patch.h"
#include "resolve.h"

#include <windows.h>
#include <malloc.h>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <iterator>
#include <string>
#include <unordered_map>

namespace xray::detail {
Fields fields;
std::atomic<bool> enabled{false};

bool read_raw(void* out, Ptr from, size_t size) {
    if (from < 0x10000) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(from), size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

namespace {
using namespace logic;
using Registers = swml4::patch::Registers;

bool write_raw(Ptr to, const void* from, size_t size) {
    if (to < 0x10000) return false;
    __try {
        std::memcpy(reinterpret_cast<void*>(to), from, size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace

bool structure_part(Ptr part) {
    Ptr definition = 0;
    int32_t type = -1, category = -1;
    if (!rd(part + Ptr(fields.definition), definition) || !rd(definition + Ptr(fields.type), type)) return false;
    if (type == 9 && (!fields.category || !rd(definition + Ptr(fields.category), category))) category = -1;
    return plain_type(type, category);
}

namespace {
// ---- the editor's vehicle -----------------------------------------------------------------------------------------
// Only the vehicle editor's own vehicle is recorded. The editor builds it through three functions only it calls (the
// whole vehicle, a fresh one-block vehicle, the chunks an edit touched); each names the vehicle's bodies and runs the
// chunk builds (and their uploads) inside, on its thread. A chunk build is recorded only inside one of them, for one of
// the bodies it names (read live). Everything else, gameplay vehicles included, goes straight to the game.
thread_local Ptr editor_bodies = 0; // the bodies ring of the editor build running on this thread

bool in_ring(Ptr ring_at, Ptr item) {
    Ring r;
    if (!read_ring(ring_at, r) || r.count > 0x10000) return false;
    for (uint32_t i = 0; i < r.count; ++i) {
        Ptr v = 0;
        if (rd(r.at(i, 8), v) && v == item) return true;
    }
    return false;
}

bool editor_body(Ptr body) { return editor_bodies && in_ring(editor_bodies, body); }

// ---- one chunk's build (per thread) --------------------------------------------------------------------------------
struct Builder {
    Ptr out = 0;
    bool bad = false;
    std::vector<Boundary> bounds;
    Builder* outer = nullptr;
    Ptr part = 0;                   // the part being written (tagged)
    bool seam = false;              // a seam face is being written (the surface loop's step takes it out)
    uint32_t seam_submesh = 0;      // the submesh it started in, and that submesh's counts then
    seams::Counts seam_start;
    uintptr_t seam_against = 0;     // the neighbour (tagged)
    std::vector<seams::Store> stores; // seams taken out, by submesh
};
thread_local Builder* builder = nullptr;
thread_local std::vector<Ptr> order_scratch;

// ---- tables (any thread) --------------------------------------------------------------------------------------------
SRWLOCK lock = SRWLOCK_INIT;
struct Guard {
    Guard() { AcquireSRWLockExclusive(&lock); }
    ~Guard();
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
};

struct Pending { // a built submesh, until its upload
    uint64_t serial = 0;
    Ptr data = 0; // its stream 0 index data (a heap block of this build: a later build at the same address has another)
    Totals totals{};
    SubmeshSpans spans;
    seams::Store seams; // its seams (not in the game's submesh)
};
struct Mesh { // one stream of an uploaded submesh, by its geometry resource
    uint8_t stream = 0;
    uint32_t total = 0;
    Ptr gl = 0; // the GL mesh at the first draw: another one later means the resource holds other geometry now
    std::vector<Span> spans;
    uint64_t generation = 0; // of the filter `runs` were made for
    std::vector<Run> runs;
    // Its seams: a geometry resource of X-ray's own seam record (same stream), their spans and runs.
    Ptr seam = 0, seam_gl = 0;
    uint32_t seam_total = 0;
    double seam_box[6] = {};
    std::vector<Span> seam_spans;
    std::vector<Run> seam_runs;
};
using seams::Private;
std::unordered_map<Ptr, Pending> pending; // by submesh address
std::unordered_map<Ptr, Mesh> meshes;     // by geometry resource
seams::Records privates;
seams::AddressFilter recorded; // the keys of `meshes`, for the hooks' lock-free first look
uint64_t serial = 0;
// Records held (pending + meshes), for the upload and release hooks to pass straight on without the lock when X-ray
// holds nothing (outside the editor).
std::atomic<size_t> tracked{0};
Guard::~Guard() {
    tracked.store(pending.size() + meshes.size() + privates.size(), std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&lock);
}
constexpr uint64_t kPendingKeep = 1 << 15; // builds never uploaded (a chunk that came out empty) age out
constexpr size_t kMeshesMax = 1 << 22;     // never reached by a real game; a safety net against an endless leak
Ptr geometry_vtable = 0;

logic::Filter filter;
uint64_t filter_generation = 1;
std::atomic<bool> filter_on{false};

// What the draw did with the current filter, logged when it changes (in-game diagnosis: are the editor's chunk meshes
// recorded, are blocks tagged as blocks). Counted only while a filter is on.
struct Stats {
    std::atomic<uint32_t> ranged{0}, unrecorded{0}, changed{0}; // chunk submits: by range / whole (no record, other mesh)
    std::atomic<uint32_t> planned{0}, spans{0}, plain{0}, hidden{0}, seams{0}; // meshes planned, their spans
    // builds (any time, logged with the next line): seam faces that couldn't be taken back out of the game's mesh
    // (that chunk unrecorded), seams of a submesh the game never uploads that couldn't join the one before it
    std::atomic<uint32_t> seam_failed{0}, seam_lost{0};
    std::atomic<uint32_t> coarsened{0}; // meshes (or seam meshes) past the draw budget: some ghosting / seams dropped
} stats;
const char* mode_name(Mode m) {
    switch (m) {
    case Mode::highlight: return "highlight";
    case Mode::hide_blocks: return "hide blocks";
    case Mode::only_matches: return "only matches";
    default: return "off";
    }
}
// Called with the lock held, before the filter changes: the old filter's counts, to log once the lock is released.
// `changed`: the mode or the box turned on or off; otherwise (new matches, the view box's walk sending its list in
// steps) at most one line every 10 s, the counts adding up in between.
std::string take_stats(bool changed) {
    std::string out;
    if (!filter.active()) return out;
    static uint64_t last_ms = 0;
    const uint64_t now = GetTickCount64();
    if (!changed && now - last_ms < 10000) return out;
    last_ms = now;
    char line[512];
    std::snprintf(line, sizeof line,
                  "x-ray: filter %s (%zu matches, view box %s) drew %u chunk meshes by range, %u whole (%u not recorded, "
                  "%u changed since); %u meshes planned: %u spans, %u of plain blocks, %u hidden; %u seam spans; "
                  "since the last line %u seam faces left in the game's mesh (chunk unrecorded), %u lost; %u over the draw budget",
                  mode_name(filter.mode), filter.matches.size(), filter.box ? "on" : "off", stats.ranged.load(),
                  stats.unrecorded.load() + stats.changed.load(), stats.unrecorded.load(), stats.changed.load(),
                  stats.planned.load(), stats.spans.load(), stats.plain.load(), stats.hidden.load(), stats.seams.load(),
                  stats.seam_failed.load(), stats.seam_lost.load(), stats.coarsened.load());
    for (auto* c : {&stats.ranged, &stats.unrecorded, &stats.changed, &stats.planned, &stats.spans, &stats.plain,
                    &stats.hidden, &stats.seams, &stats.seam_failed, &stats.seam_lost, &stats.coarsened})
        c->store(0, std::memory_order_relaxed);
    return line;
}

// The draw budget per mesh (xray_logic.h coarsen / thin_seams): about 354 meshes on a big vehicle, each run a draw at
// a few draw sites, so a few thousand draws a frame at most.
constexpr size_t kMaxRuns = 12, kMaxSeamRuns = 8;

uint32_t submesh_count(Ptr submesh, int stream) {
    uint32_t n = 0;
    return rd(submesh + Ptr(fields.indices[stream]), n) ? n : UINT32_MAX;
}
// `meshes` changes only through these two, so `recorded` always holds its keys.
Mesh& add_mesh(Ptr resource) {
    const auto [it, fresh] = meshes.try_emplace(resource);
    if (fresh) recorded.add(resource);
    return it->second;
}
void drop_mesh(Ptr resource) {
    if (meshes.erase(resource)) recorded.remove(resource);
}
// A resource's record goes; a seam record kept under it is handed back to be released (outside the lock).
void erase_mesh(Ptr resource, std::vector<Private>& released) {
    drop_mesh(resource);
    Private p;
    if (privates.take(resource, p)) released.push_back(p); // reserved by the callers: no allocation under way here
}

// The current state of the build: the current submesh (the ring's last) and its index count per stream.
bool boundary_now(const Builder& b, Boundary& at) {
    Ring ring;
    if (!read_ring(b.out + Ptr(fields.submesh_ring), ring) || ring.count == 0) return false;
    at.submesh = ring.count - 1;
    const Ptr submesh = ring.at(at.submesh, uint32_t(fields.submesh_size));
    for (int s = 0; s < kStreams; ++s)
        if ((at.at[s] = submesh_count(submesh, s)) == UINT32_MAX) return false;
    return true;
}
Ptr submesh_data(Ptr submesh) { // the index ring's data, 0x10 before its count
    Ptr d = 0;
    return rd(submesh + Ptr(fields.indices[0]) - 0x10, d) ? d : 0;
}

struct GameMemory {
    bool read(void* out, Ptr from, size_t size) { return read_raw(out, from, size); }
    bool write(Ptr to, const void* from, size_t size) { return write_raw(to, from, size); }
};
seams::Layout seam_layout() {
    seams::Layout l;
    for (int s = 0; s < kStreams; ++s) {
        l.vertices[s] = fields.vertices[s] - 0x10;
        l.indices[s] = fields.indices[s] - 0x10;
    }
    l.vertex_size = uint32_t(fields.vertex_size);
    return l;
}

// ---- hooks ---------------------------------------------------------------------------------------------------------
using BuildFn = void(__fastcall*)(Ptr body, Ptr bounds, Ptr out, Ptr flag);
using UploadFn = void(__fastcall*)(Ptr record, Ptr context, Ptr submesh);
using ReleaseFn = void(__fastcall*)(Ptr records, Ptr context);
using ReleaseSlotFn = void(__fastcall*)(Ptr context, Ptr slot);
BuildFn original_build = nullptr;
UploadFn original_upload = nullptr;
ReleaseFn original_release = nullptr;
ReleaseSlotFn release_slot = nullptr; // the release's own per-resource call (a destroy event, the slot cleared)
}  // namespace
// (named outside the anonymous namespace so GameRecords can reach it past its own member of the same name)
void release_slot_call(Ptr context, Ptr slot) { release_slot(context, slot); }
namespace {

// The game as seam_records.h uses it: X-ray's record memory, the game's upload (the original, not the detour) and the
// release's per-resource call (X-ray's seam records go back to the resource manager as the game's release does it, slot
// by slot; not through the whole release, which frees its ring's data with the game's allocator).
struct GameRecords {
    Ptr allocate(size_t size) {
        void* m = _aligned_malloc(size, 16);
        if (m) std::memset(m, 0, size);
        return reinterpret_cast<Ptr>(m);
    }
    void free(Ptr p) { _aligned_free(reinterpret_cast<void*>(p)); }
    void upload(Ptr record, Ptr context, Ptr submesh) { original_upload(record, context, submesh); }
    void release_slot(Ptr context, Ptr slot) { release_slot_call(context, slot); }
    bool read(void* out, Ptr from, size_t size) { return read_raw(out, from, size); }
};
seams::RecordLayout record_layout() {
    seams::RecordLayout r;
    for (int s = 0; s < kStreams; ++s) r.slots[s] = fields.slots[s];
    r.record_size = fields.record_size;
    r.submesh_size = fields.submesh_size;
    return r;
}
void release_private(const Private& p) {
    GameRecords g;
    seams::destroy(g, p, record_layout());
}
void release_all(const std::vector<Private>& list) {
    for (const Private& p : list) release_private(p);
}

void finish(Builder& b) {
    Ring ring;
    if (!read_ring(b.out + Ptr(fields.submesh_ring), ring) || ring.count == 0) return;
    std::vector<Ptr> submeshes(ring.count);
    for (uint32_t i = 0; i < ring.count; ++i) submeshes[i] = ring.at(i, uint32_t(fields.submesh_size));
    // Whatever an earlier build left under these submesh addresses (freed and reused since) must not reach an upload.
    // The seams taken out of this build stay out: the game's submeshes are as the game built them.
    auto drop = [&] {
        Guard g;
        for (Ptr s : submeshes) pending.erase(s);
    };
    if (b.bad) return drop();
    std::vector<Totals> totals(ring.count);
    for (uint32_t i = 0; i < ring.count; ++i)
        for (int s = 0; s < kStreams; ++s)
            if ((totals[i][s] = submesh_count(submeshes[i], s)) == UINT32_MAX) return drop();
    // Nothing was built in this call and yet there are submeshes: Physics Fixes built the chunk on another thread and handed it over (its
    // list of submeshes, not a copy). It was recorded there.
    if (b.bounds.empty()) {
        Guard g;
        bool known = true;
        for (uint32_t i = 0; i < ring.count && known; ++i) {
            const auto it = pending.find(submeshes[i]);
            known = it != pending.end() && it->second.data == submesh_data(submeshes[i]) && it->second.totals == totals[i];
        }
        if (known) return;
    }
    std::vector<SubmeshSpans> spans;
    if (!split(b.bounds, totals, spans)) return drop(); // drawn whole, as the game does
    // A submesh the game won't upload (no stream 0 indices or vertices: a face that started it was taken out again)
    // has no record to draw its seams with: they join the last submesh before it that will be uploaded.
    for (uint32_t i = 0; i < ring.count && i < b.stores.size(); ++i) {
        uint32_t vertices0 = 0;
        if (b.stores[i].empty() || (totals[i][0] && rd(submeshes[i] + Ptr(fields.vertices[0]), vertices0) && vertices0))
            continue;
        bool joined = false;
        for (uint32_t j = i; j-- > 0 && !joined;) {
            uint32_t v = 0;
            if (!totals[j][0] || !rd(submeshes[j] + Ptr(fields.vertices[0]), v) || !v) continue;
            joined = seams::merge(b.stores[j], b.stores[i], uint32_t(fields.vertex_size));
            break;
        }
        if (!joined) ++stats.seam_lost;
        b.stores[i] = seams::Store{};
    }
    for (seams::Store& st : b.stores) seams::group(st, seam_layout().vertex_size); // false: build order (more draws)
    Guard g;
    ++serial;
    for (uint32_t i = 0; i < ring.count; ++i) {
        Pending& p = pending[submeshes[i]];
        p.serial = serial;
        p.data = submesh_data(submeshes[i]);
        p.totals = totals[i];
        p.spans = std::move(spans[i]);
        p.seams = i < b.stores.size() ? std::move(b.stores[i]) : seams::Store{};
    }
    if (pending.size() > 2 * kPendingKeep)
        for (auto it = pending.begin(); it != pending.end();)
            it = it->second.serial + kPendingKeep < serial ? pending.erase(it) : std::next(it);
}

void __fastcall build_detour(Ptr body, Ptr bounds, Ptr out, Ptr flag) {
    if (!enabled.load(std::memory_order_relaxed) || !editor_body(body)) return original_build(body, bounds, out, flag);
    Builder b;
    b.out = out;
    b.outer = builder;
    builder = &b;
    original_build(body, bounds, out, flag);
    builder = b.outer;
    if (b.seam) { // checked never to happen (every written face reaches the step): left in the game's mesh
        b.bad = true;
        ++stats.seam_failed;
    }
    try {
        finish(b);
    } catch (...) {
        fail("out of memory while recording a chunk");
    }
}

// Just before the part loop: blocks first, the rest after them, each in the game's order.
void order_hook(Registers& r) {
    if (!builder || !enabled.load(std::memory_order_relaxed)) return;
    Ring list;
    if (!read_ring(r.rbp + Ptr(intptr_t(patterns::build_parts_list)), list) || list.count < 2) return;
    try {
        order_scratch.resize(list.count);
        for (uint32_t i = 0; i < list.count; ++i)
            if (!rd(list.at(i, 8), order_scratch[i])) return;
        std::stable_partition(order_scratch.begin(), order_scratch.end(), [](Ptr part) { return structure_part(part); });
        for (uint32_t i = 0; i < list.count; ++i)
            if (!write_raw(list.at(i, 8), &order_scratch[i], sizeof(Ptr))) {
                builder->bad = true;
                return;
            }
    } catch (...) {
        builder->bad = true;
    }
}

void loop_hook(Registers& r) {
    Builder* b = builder;
    if (!b) return;
    if (b->seam) { // as in build_detour
        b->bad = true;
        b->seam = false;
        ++stats.seam_failed;
    }
    if (b->bad) return;
    Boundary at;
    at.part = tag(r.r15, structure_part(r.r15));
    if (!boundary_now(*b, at)) {
        b->bad = true;
        return;
    }
    b->part = at.part;
    try {
        b->bounds.push_back(at);
    } catch (...) {
        b->bad = true;
    }
}

// ---- seams ---------------------------------------------------------------------------------------------------------
using CullFn = uint8_t(__fastcall*)(Ptr unused, Ptr surface, Ptr part, Ptr neighbour);
CullFn original_cull = nullptr;
// A whole-vehicle build's cost, logged when it is done: seam faces kept (and how many of them between two blocks).
struct BuildStats {
    std::atomic<uint32_t> faces{0}, between_blocks{0}, dropped{0};
} build_stats;

// The surface loop's step runs its hook only while an editor build is under way (editor_scopes > 0).
volatile uint8_t* step_gate = nullptr;
SRWLOCK scope_lock = SRWLOCK_INIT;
uint32_t editor_scopes = 0;

// The current submesh of a build: its ordinal and address.
bool current_submesh(const Builder& b, uint32_t& ordinal, Ptr& submesh) {
    Ring ring;
    if (!read_ring(b.out + Ptr(fields.submesh_ring), ring) || ring.count == 0) return false;
    ordinal = ring.count - 1;
    submesh = ring.at(ordinal, uint32_t(fields.submesh_size));
    return true;
}

// The cull test of one face of the part being written (in the editor's builds only, where `builder` is set). Any
// other caller (the gameplay builds, the set-B build, Physics Fixes' damage overlay workers) gets the game's answer.
uint8_t __fastcall cull_detour(Ptr unused, Ptr surface, Ptr part, Ptr neighbour) {
    const uint8_t covered = original_cull(unused, surface, part, neighbour);
    Builder* b = builder;
    if (!covered || !b || b->bad || b->seam || !step_gate || !enabled.load(std::memory_order_relaxed)) return covered;
    if (part_of(b->part) != part) return covered; // not the part the loop is at: as the game does
    const bool neighbour_plain = structure_part(neighbour);
    // Between two blocks too (test, after the second in-game test): a wall the View Box cuts through shows its cut face.
    Ptr submesh = 0;
    if (!current_submesh(*b, b->seam_submesh, submesh)) return covered;
    GameMemory m;
    if (!seams::read_counts(m, submesh, seam_layout(), b->seam_start)) return covered;
    b->seam_against = tag(neighbour, neighbour_plain);
    b->seam = true;
    return 0; // the game writes the face; the step takes it out again
}

// The end of a surface's pass: a seam face written in it is copied out and the submesh put back (also when the
// chunk isn't being recorded any more: the game's mesh must not keep it).
void step_hook(Registers&) {
    Builder* b = builder;
    if (!b || !b->seam) return;
    b->seam = false;
    uint32_t ordinal = 0;
    Ptr submesh = 0;
    if (!current_submesh(*b, ordinal, submesh)) {
        b->bad = true;
        ++stats.seam_failed;
        return;
    }
    seams::Counts start = b->seam_start;
    if (ordinal == b->seam_submesh + 1) start = {}; // the face started a new submesh (16-bit limit): it began at 0
    else if (ordinal != b->seam_submesh) {
        b->bad = true;
        ++stats.seam_failed;
        return;
    }
    static thread_local seams::Store scratch; // where a face that won't be kept goes
    seams::Store* store = &scratch;
    if (!b->bad) try {
            if (b->stores.size() <= ordinal) b->stores.resize(ordinal + 1);
            store = &b->stores[ordinal];
        } catch (...) {
            b->bad = true;
        }
    GameMemory m;
    const seams::Capture result = seams::capture(m, submesh, seam_layout(), start, b->part, b->seam_against, *store);
    if (store == &scratch) scratch = seams::Store{};
    if (result == seams::Capture::kept) {
        build_stats.faces.fetch_add(1, std::memory_order_relaxed);
        if (plain_block(b->part) && plain_block(b->seam_against)) build_stats.between_blocks.fetch_add(1, std::memory_order_relaxed);
    }
    if (result == seams::Capture::dropped) build_stats.dropped.fetch_add(1, std::memory_order_relaxed);
    if (result == seams::Capture::failed) {
        b->bad = true;
        ++stats.seam_failed;
    }
}

bool is_geometry(Ptr resource) {
    Ptr vtable = 0;
    if (!rd(resource, vtable) || !vtable) return false;
    if (geometry_vtable) return vtable == geometry_vtable;
    if (!native_object_is_a(reinterpret_cast<const void*>(resource), "c_resource_object_geometry")) return false;
    geometry_vtable = vtable;
    return true;
}

// The seams of a recorded submesh, uploaded by the game's own upload into a record of X-ray's, attached to the game
// record's meshes (released at once when they can't be). Outside the lock (game code).
void upload_seams(const Ptr (&resources)[kStreams], Ptr context, seams::Store& store) {
    GameRecords game;
    Ptr seam[kStreams];
    const Private made = seams::make(game, context, store, seam_layout(), record_layout(), seam);
    if (!made.record) return;
    double box[6] = {};
    const bool boxed = rd(made.record + Ptr(patterns::record_bounds), box);
    bool attached = false;
    {
        Guard g;
        try {
            // the game record is still the one recorded (nothing released or re-uploaded it meanwhile) and has none yet
            if (meshes.count(resources[0]) && !privates.has(resources[0]) && privates.attach(resources[0], made)) {
                attached = true;
                for (int s = 0; s < kStreams; ++s) {
                    const auto it = meshes.find(resources[s]);
                    if (!boxed || !seam[s] || store.indices[s].empty() || it == meshes.end() || !is_geometry(seam[s]))
                        continue;
                    Mesh& mesh = it->second;
                    std::memcpy(mesh.seam_box, box, sizeof box);
                    mesh.seam = seam[s];
                    mesh.seam_gl = 0;
                    mesh.seam_total = uint32_t(store.indices[s].size());
                    mesh.seam_spans = std::move(store.spans[s]);
                    mesh.generation = 0;
                }
            }
        } catch (...) {
            // the record stays attached (its slots are released with the game record); nothing draws what failed
        }
    }
    if (!attached) release_private(made);
}

// Whether a game record (its three slots) may hold geometry X-ray recorded: without the lock.
bool maybe_recorded(Ptr record) {
    for (int s = 0; s < kStreams; ++s) {
        Ptr res = 0;
        if (rd(record + Ptr(fields.slots[s]), res) && recorded.maybe(res)) return true;
    }
    return false;
}

void __fastcall upload_detour(Ptr record, Ptr context, Ptr submesh) {
    original_upload(record, context, submesh);
    if (tracked.load(std::memory_order_relaxed) == 0) return; // nothing pending, recorded or held (outside the editor)
    // Only an editor build (on its own thread, inside its scope) has pending submeshes; anything else matters only if
    // it re-uploads geometry X-ray recorded. Every other upload (gameplay, the damage overlay) goes on without the lock.
    if (!editor_bodies && !maybe_recorded(record)) return;
    Ptr resources[kStreams] = {};
    for (int s = 0; s < kStreams; ++s) rd(record + Ptr(fields.slots[s]), resources[s]);
    bool wrong_kind = false, with_seams = false;
    seams::Store seam_store;
    std::vector<Private> released;
    try {
        released.reserve(kStreams); // at most one record per resource
    } catch (...) {
        return; // (out of memory: the resources' old records, if any, stay until their release)
    }
    {
        Guard g;
        for (Ptr res : resources)
            if (res) erase_mesh(res, released); // new geometry: whatever was recorded for the resource is gone
        const auto it = pending.find(submesh);
        if (it != pending.end()) {
            Pending p = std::move(it->second);
            pending.erase(it);
            const bool ours = enabled.load(std::memory_order_relaxed) && p.data == submesh_data(submesh) &&
                              meshes.size() + kStreams <= kMeshesMax;
            bool recorded0 = false;
            try {
                for (int s = 0; s < kStreams && ours && !wrong_kind; ++s) {
                    if (!resources[s] || p.totals[s] == 0 || submesh_count(submesh, s) != p.totals[s]) continue;
                    if (!is_geometry(resources[s])) {
                        wrong_kind = true;
                        break;
                    }
                    Mesh& m = add_mesh(resources[s]);
                    m.stream = uint8_t(s);
                    m.total = p.totals[s];
                    m.spans = std::move(p.spans.stream[s]);
                    recorded0 |= s == 0;
                }
            } catch (...) {
                for (Ptr res : resources) drop_mesh(res); // fresh entries: no seam record under them yet
                recorded0 = false;
            }
            if (recorded0 && !wrong_kind && !p.seams.empty()) {
                seam_store = std::move(p.seams);
                with_seams = true;
            }
        }
    }
    for (const Private& p : released) release_private(p);
    if (wrong_kind) fail("a chunk mesh's resource is not the expected kind");
    else if (with_seams) upload_seams(resources, context, seam_store);
}

// Also after X-ray failed: X-ray's seam records go with the game's. Records holding nothing X-ray recorded (every
// gameplay release) go on without the lock.
void __fastcall release_detour(Ptr records, Ptr context) {
    Ring ring;
    bool ours = false;
    if (tracked.load(std::memory_order_relaxed) != 0 && read_ring(records, ring))
        for (uint32_t i = 0; i < ring.count && !ours; ++i) ours = maybe_recorded(ring.at(i, uint32_t(fields.record_size)));
    if (ours) {
        std::vector<Private> released;
        bool listed = true;
        try {
            released.reserve(size_t(ring.count) * kStreams); // at most one record per resource
        } catch (...) {
            listed = false;
        }
        {
            Guard g;
            for (uint32_t i = 0; i < ring.count; ++i) {
                const Ptr record = ring.at(i, uint32_t(fields.record_size));
                for (int s = 0; s < kStreams; ++s) {
                    Ptr res = 0;
                    if (!rd(record + Ptr(fields.slots[s]), res) || !res) continue;
                    if (listed) {
                        erase_mesh(res, released);
                    } else { // out of memory for the list: released here, under the lock (the manager's queue only)
                        drop_mesh(res);
                        Private p;
                        if (privates.take(res, p)) release_private(p);
                    }
                }
            }
        }
        for (const Private& p : released) release_private(p); // after the lock: no game code under it
    }
    original_release(records, context);
}

// Every chunk built inside an editor build was uploaded inside it too: whatever is still pending can't be consumed (and
// dropping it changes nothing for the game: its seams were never in the game's submeshes).
struct EditorScope {
    Ptr outer;
    bool counted = false;
    explicit EditorScope(Ptr bodies) : outer(editor_bodies) {
        editor_bodies = bodies;
        if (bodies && step_gate) { // the surface loop's step hook runs while any editor build is under way
            AcquireSRWLockExclusive(&scope_lock);
            *step_gate = ++editor_scopes != 0;
            ReleaseSRWLockExclusive(&scope_lock);
            counted = true;
        }
    }
    ~EditorScope() {
        if (counted) {
            AcquireSRWLockExclusive(&scope_lock);
            *step_gate = --editor_scopes != 0;
            ReleaseSRWLockExclusive(&scope_lock);
        }
        editor_bodies = outer;
        if (outer) return;
        Guard g;
        pending.clear();
    }
};

using VehicleBuildFn = void(__fastcall*)(Ptr vehicle, Ptr context, Ptr flag);
VehicleBuildFn original_vehicle_build = nullptr;
void __fastcall vehicle_build_detour(Ptr vehicle, Ptr context, Ptr flag) {
    const bool on = enabled.load(std::memory_order_relaxed);
    LARGE_INTEGER t0{}, t1{}, f{};
    QueryPerformanceCounter(&t0);
    build_stats.faces = 0, build_stats.between_blocks = 0, build_stats.dropped = 0;
    {
        EditorScope scope(on ? vehicle : 0); // the vehicle is its bodies ring
        original_vehicle_build(vehicle, context, flag);
    }
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&f);
    const double ms = f.QuadPart ? double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(f.QuadPart) : 0;
    const uint32_t faces = build_stats.faces.load(), blocks = build_stats.between_blocks.load(),
                   dropped = build_stats.dropped.load();
    if (on && ms >= 20) // a whole vehicle of some size: what X-ray's seams cost it (in-game measure)
        swlog("x-ray: whole-vehicle build took %.0f ms; %u seam faces kept (%u between two blocks, %u dropped), about "
              "%u KB", ms, faces, blocks, dropped,
              unsigned((uint64_t(faces) * (4 * 0x1c + 6 * 2 + sizeof(logic::Span))) / 1024));
}
// The fresh one-block vehicle: (vehicle, ...), one argument on the stack (forwarded with the caller's next slots).
using VehicleResetFn = void(__fastcall*)(Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr);
VehicleResetFn original_vehicle_reset = nullptr;
void __fastcall vehicle_reset_detour(Ptr vehicle, Ptr a1, Ptr a2, Ptr a3, Ptr a4, Ptr a5, Ptr a6, Ptr a7) {
    EditorScope scope(enabled.load(std::memory_order_relaxed) ? vehicle : 0);
    original_vehicle_reset(vehicle, a1, a2, a3, a4, a5, a6, a7);
}
// The chunks an edit touched: (resource context, chunks, the vehicle's bodies, flag).
using RebuildFn = void(__fastcall*)(Ptr context, Ptr chunks, Ptr bodies, Ptr flag);
RebuildFn original_rebuild = nullptr;
void __fastcall rebuild_detour(Ptr context, Ptr chunks, Ptr bodies, Ptr flag) {
    EditorScope scope(enabled.load(std::memory_order_relaxed) ? bodies : 0);
    original_rebuild(context, chunks, bodies, flag);
}

template <class F> bool detour(Ptr at, F hook, F& original) {
    return hook_address(at, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(&original));
}
struct MeshPatch { // the code X-ray changes inside the chunk build: where, what the game has there and what X-ray made of it
    Ptr at;
    const uint8_t* original;
    uint32_t size;
    uint8_t changed[36];
};
static_assert(sizeof(MeshPatch) == 56);
MeshPatch mesh_patches[3]{};
} // namespace

// For Physics Fixes, which builds the chunks of the editor's vehicle on several threads.
// The bodies of the editor build under way on this thread (0: none); with `set` the ones a worker thread builds chunks of from now on. -> what it was
extern "C" __declspec(dllexport) uintptr_t editor_qol_build_bodies(uintptr_t bodies, int set) noexcept {
    const Ptr was = editor_bodies;
    if (set) editor_bodies = bodies;
    return was;
}
// The places X-ray changes in the chunk build and what the game has there, so that the rest of that code can be checked. -> how many
extern "C" __declspec(dllexport) int editor_qol_mesh_patches(void* out, int most) noexcept {
    int n = 0;
    for (const MeshPatch& m : mesh_patches)
        if (m.at && n < most) std::memcpy(static_cast<MeshPatch*>(out) + n++, &m, sizeof m);
    return n;
}

bool install_spans(Ptr build, Ptr parts_hook, Ptr loop_hook_at, Ptr upload, Ptr release, Ptr vehicle_build,
                   Ptr vehicle_reset, Ptr rebuild, Ptr cull, Ptr step, Ptr release_one) {
    using swml4::patch::mid_hook;
    namespace p = patterns;
    const MeshPatch places[3] = {{step, p::surface_next_expected, sizeof p::surface_next_expected, {}},
                                 {parts_hook, p::build_parts_expected, sizeof p::build_parts_expected, {}},
                                 {loop_hook_at, p::build_loop_expected, sizeof p::build_loop_expected, {}}};
    static_assert(sizeof p::surface_next_expected <= 36 && sizeof p::build_parts_expected <= 36 && sizeof p::build_loop_expected <= 36);
    release_slot = reinterpret_cast<ReleaseSlotFn>(release_one);
    // The step's gate first: the cull test writes seams only once the step can end them.
    const bool ok = gated_mid_hook(step, p::surface_next_expected, sizeof p::surface_next_expected, &step_hook, step_gate) &&
           detour(cull, &cull_detour, original_cull) &&
           detour(vehicle_reset, &vehicle_reset_detour, original_vehicle_reset) &&
           detour(vehicle_build, &vehicle_build_detour, original_vehicle_build) &&
           detour(rebuild, &rebuild_detour, original_rebuild) &&
           mid_hook(reinterpret_cast<uint8_t*>(parts_hook), p::build_parts_expected, sizeof p::build_parts_expected,
                    &order_hook) &&
           mid_hook(reinterpret_cast<uint8_t*>(loop_hook_at), p::build_loop_expected, sizeof p::build_loop_expected,
                    &loop_hook) &&
           detour(build, &build_detour, original_build) && detour(upload, &upload_detour, original_upload) &&
           detour(release, &release_detour, original_release);
    for (int i = 0; ok && i < 3; ++i) {
        mesh_patches[i] = places[i];
        std::memcpy(mesh_patches[i].changed, reinterpret_cast<const void*>(places[i].at), places[i].size);
    }
    return ok;
}

void set_filter(Mode mode, std::vector<uintptr_t> parts) {
    if (mode == Mode::highlight && parts.empty()) mode = Mode::off;
    if (mode != Mode::highlight && mode != Mode::hide_blocks && mode != Mode::only_matches) mode = Mode::off;
    std::string done;
    {
        Guard g;
        done = take_stats(mode != filter.mode);
        filter.mode = mode;
        filter.matches = std::move(parts);
        ++filter_generation;
        filter_on.store(filter.active(), std::memory_order_relaxed);
    }
    if (!done.empty()) swlog("%s", done.c_str());
}

void set_flash(std::vector<uintptr_t> parts) {
    Guard g;
    filter.flash = std::move(parts);
    ++filter_generation;
    filter_on.store(filter.active(), std::memory_order_relaxed);
}

void set_box(bool on, std::vector<uintptr_t> inside) {
    std::string done;
    {
        Guard g;
        done = take_stats(on != filter.box);
        filter.box = on;
        filter.inside = on ? std::move(inside) : std::vector<uintptr_t>{};
        ++filter_generation;
        filter_on.store(filter.active(), std::memory_order_relaxed);
    }
    if (!done.empty()) swlog("%s", done.c_str());
}

bool filter_active() { return filter_on.load(std::memory_order_relaxed); }

logic::Look look_for(Ptr part) {
    if (!filter_active()) return logic::Look::normal;
    AcquireSRWLockShared(&lock); // only reads the filter
    const logic::Look look = filter.active() ? logic::look_of(filter, part) : logic::Look::normal;
    ReleaseSRWLockShared(&lock);
    return look;
}

bool part_hidden(Ptr part) {
    return part && enabled.load(std::memory_order_relaxed) && filter_active() &&
           look_for(logic::tag(part, structure_part(part))) == logic::Look::hidden;
}

bool runs_for(Ptr resource, int stream, std::vector<Run>& out, Ptr& seam, std::vector<Run>& seam_out,
              double (&seam_box)[6]) {
    // The common case (the runs already made for this filter, the GL meshes already seen) only reads, under the shared
    // lock; otherwise a second pass makes them under the exclusive one.
    for (int pass = 0; pass < 2; ++pass) {
        const bool exclusive = pass == 1;
        if (exclusive) AcquireSRWLockExclusive(&lock);
        else AcquireSRWLockShared(&lock);
        bool result = false, again = false;
        seam = 0;
        const auto it = filter.active() ? meshes.find(resource) : meshes.end();
        const bool known = it != meshes.end() && it->second.stream == stream;
        Ptr gl = 0, seam_gl = 0;
        uint32_t count = 0, seam_count = 0;
        // the geometry the record was made for: the same GL mesh as at the first draw, with the recorded count
        const bool current = known && rd(resource + Ptr(fields.gl_mesh), gl) && gl &&
                             (!it->second.gl || it->second.gl == gl) && rd(gl + Ptr(fields.gl_count), count) &&
                             count == it->second.total;
        if (filter.active() && !exclusive) (!known ? stats.unrecorded : !current ? stats.changed : stats.ranged)++;
        if (current) {
            Mesh& m = it->second;
            // its seam mesh once the game made it (its upload is a deferred event): same rules
            const bool seam_ready = m.seam && rd(m.seam + Ptr(fields.gl_mesh), seam_gl) && seam_gl &&
                                    (!m.seam_gl || m.seam_gl == seam_gl) && rd(seam_gl + Ptr(fields.gl_count), seam_count) &&
                                    seam_count == m.seam_total;
            const bool stale = m.generation != filter_generation || !m.gl || (seam_ready && !m.seam_gl);
            if (stale && !exclusive) {
                again = true;
            } else {
                try {
                    if (stale) {
                        m.gl = gl;
                        if (seam_ready) m.seam_gl = seam_gl;
                        make_runs(m.spans, filter, m.runs);
                        make_runs(m.seam_spans, filter, m.seam_runs);
                        stats.coarsened += coarsen(m.runs, kMaxRuns);
                        stats.coarsened += thin_seams(m.seam_runs, kMaxSeamRuns);
                        m.generation = filter_generation;
                        ++stats.planned;
                        stats.seams += uint32_t(m.seam_spans.size());
                        for (const Span& sp : m.spans) {
                            ++stats.spans;
                            stats.plain += plain_block(sp.part);
                            stats.hidden += look_of(filter, sp) == Look::hidden;
                        }
                    }
                    out.assign(m.runs.begin(), m.runs.end());
                    seam_out.clear();
                    if (seam_ready) {
                        seam_out.assign(m.seam_runs.begin(), m.seam_runs.end());
                        std::memcpy(seam_box, m.seam_box, sizeof seam_box);
                        seam = m.seam;
                    }
                    result = true;
                } catch (...) {
                    result = false; // drawn as the game submitted it
                }
            }
        }
        if (exclusive) ReleaseSRWLockExclusive(&lock);
        else ReleaseSRWLockShared(&lock);
        if (!again) return result;
    }
    return false;
}
} // namespace xray::detail

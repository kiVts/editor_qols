// X-ray, draw side: the vehicle editor's draw of each chunk mesh, by range.
//
// The editor draws a body chunk by chunk; per mesh record it submits each stream's geometry whole (first index 0,
// count 0) to the render scene: stream 0 opaque (or ghosted in the editor modes that show the vehicle see-through, or
// through the section plane: its black back-face pass, then the normal pass), stream 0's depth item (shadows), stream 1
// (glass) and stream 2 (additive). Every draw item already carries a first index and an index count, and every pass of
// the renderer honours them. Here those ten calls go through forwarders: for geometry X-ray has no ranges for the call
// goes on unchanged, as it does without a filter; with one the mesh is submitted as its ranges (xray_logic.h's plan):
//   - hidden parts are left out of every pass, shadows included;
//   - ghosted parts go to the game's own ghost submit, with the colour the game ghosts with;
//   - matches are drawn as the game draws them (their own colours): in highlight mode they stand out because the rest
//     is ghosted; in the game's own ghosted modes (logic view, select tool) they are ghosted like everything else;
//   - a part next to a part that isn't drawn gets its seam toward it (the face the game left out, from X-ray's own seam
//     mesh of that chunk mesh, submitted like it), so it is whole;
//   - solid parts get the section plane's trick first: their back faces in black, so holes left where faces between
//     plain blocks were culled read as solid instead of see-through.
#include "xray_internal.h"
#include "xray_patterns.h"

#include "log.h"
#include "native_patch.h"

#include <windows.h>
#include <cstring>

namespace xray::detail {
namespace {
using namespace logic;
using U = uint64_t;
constexpr int kArgs = 20; // more than any of these submits takes (17); the rest are the caller's own stack slots
using Submit = void(__fastcall*)(U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U);
void call(Submit f, const U* a) {
    f(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], a[12], a[13], a[14], a[15], a[16], a[17],
      a[18], a[19]);
}

constexpr U kBlack = 0xff000000u; // RGBA bytes, as the section plane's back-face pass
constexpr U kGhost = 0x3c000000u; // the colour the game ghosts a vehicle with in its editor modes
constexpr U kFlash = 0xff2020ffu, kFlashGhost = 0xb02020ffu; // red: solid, and in the game's ghosted modes
constexpr uint64_t kFlashMs = 350;
bool flash_lit() { return GetTickCount64() / kFlashMs % 2 == 0; }

// Argument layouts of the submits (index of each argument).
enum class Layout : uint8_t { opaque, clip, glass, glass_clip, depth, additive, animated };
enum class Source : uint8_t { chunk, item, animated };
struct Site {
    int offset; // from mesh_loop
    Layout layout;
    logic::Site kind;
    int stream;
    Source source;
};
namespace p = patterns;
constexpr int kItems = p::items_at;
// clang-format off
constexpr Site kSites[] = {
    {p::site_ghost_clip,    Layout::glass_clip, logic::Site::ghost,    0, Source::chunk},
    {p::site_ghost,         Layout::glass,      logic::Site::ghost,    0, Source::chunk},
    {p::site_clip_cap,      Layout::clip,       logic::Site::clip_cap, 0, Source::chunk},
    {p::site_clip,          Layout::clip,       logic::Site::clip,     0, Source::chunk},
    {p::site_opaque,        Layout::opaque,     logic::Site::opaque,   0, Source::chunk},
    {p::site_depth,         Layout::depth,      logic::Site::depth,    0, Source::chunk},
    {p::site_glass_clip,    Layout::glass_clip, logic::Site::other,    1, Source::chunk},
    {p::site_glass,         Layout::glass,      logic::Site::other,    1, Source::chunk},
    {p::site_additive_clip, Layout::additive,   logic::Site::other,    2, Source::chunk},
    {p::site_additive,      Layout::additive,   logic::Site::other,    2, Source::chunk},
    {kItems + p::item_ghost_clip,    Layout::glass_clip, logic::Site::ghost,  0, Source::item},
    {kItems + p::item_ghost,         Layout::glass,      logic::Site::ghost,  0, Source::item},
    {kItems + p::item_additive_clip, Layout::additive,   logic::Site::other,  2, Source::item},
    {kItems + p::item_additive,      Layout::additive,   logic::Site::other,  2, Source::item},
    {kItems + p::item_glass_clip,    Layout::glass_clip, logic::Site::other,  1, Source::item},
    {kItems + p::item_glass,         Layout::glass,      logic::Site::other,  1, Source::item},
    {kItems + p::item_clip,          Layout::clip,       logic::Site::clip,   0, Source::item},
    {kItems + p::item_opaque,        Layout::opaque,     logic::Site::opaque, 0, Source::item},
    {kItems + p::item_depth,         Layout::depth,      logic::Site::depth,  0, Source::item},
    {kItems + p::item_anim_clip,     Layout::animated,   logic::Site::other,  0, Source::animated},
    {kItems + p::item_anim,          Layout::animated,   logic::Site::other,  0, Source::animated},
};
// clang-format on
constexpr int kSiteCount = int(sizeof kSites / sizeof kSites[0]);
enum : int { kGhostClip, kGhostPlain, kClipCap, kClip, kOpaque, kDepth, kGlassClip, kGlass, kAdditiveClip, kAdditive,
             kItemGhostClip, kItemGhost, kItemAdditiveClip, kItemAdditive, kItemGlassClip, kItemGlass, kItemClip,
             kItemOpaque, kItemDepth, kAnimClip, kAnim };

Submit targets[kSiteCount] = {};
Submit opaque_fn = nullptr, clip_fn = nullptr, glass_fn = nullptr, glass_clip_fn = nullptr;
alignas(8) volatile U camera = 0;
alignas(8) volatile U item_register = 0;
alignas(8) volatile U part_register = 0;
alignas(8) volatile U frame_register = 0;
using TransformBox = void(__fastcall*)(double* out, const double* matrix, const double* box);
TransformBox transform_box = nullptr; // the draw's own record bounds function

// ---- parts drawn from their own render items -------------------------------------------------------------------------
// The collector appends each part's render items to the body's list, part after part. Where each part starts (the
// list's two item counts) is recorded during the editor's call of it; after it, each item's owner by its place.
struct Collection {
    bool on = false;
    Ptr list = 0;
    struct Start {
        Ptr part; // tagged
        uint32_t a, b;
    };
    std::vector<Start> starts;
    Ring ring[2];
    std::vector<Ptr> owner[2]; // tagged part per item, in list order
    bool valid = false;
};
thread_local Collection collection;
constexpr int kListAt[2] = {p::item_list_a, p::item_list_b}, kItemSize[2] = {p::item_size_a, p::item_size_b};
Submit original_collect = nullptr;

void collector_hook(swml4::patch::Registers& r) {
    Collection& c = collection;
    if (!c.on || r.r15 != c.list) return;
    Ring a, b;
    if (!read_ring(c.list + kListAt[0], a) || !read_ring(c.list + kListAt[1], b)) {
        c.on = false;
        return;
    }
    try {
        c.starts.push_back({tag(r.rdi, structure_part(r.rdi)), a.count, b.count});
    } catch (...) {
        c.on = false;
    }
}

void finish_collection(Collection& c) {
    c.valid = false;
    for (int k = 0; k < 2; ++k) {
        if (!read_ring(c.list + kListAt[k], c.ring[k])) return;
        c.owner[k].assign(c.ring[k].count, 0);
    }
    for (size_t j = 0; j < c.starts.size(); ++j) {
        const uint32_t from[2] = {c.starts[j].a, c.starts[j].b};
        for (int k = 0; k < 2; ++k) {
            const uint32_t to = j + 1 < c.starts.size() ? (k ? c.starts[j + 1].b : c.starts[j + 1].a) : c.ring[k].count;
            if (to < from[k] || to > c.ring[k].count) return;
            for (uint32_t i = from[k]; i < to; ++i) c.owner[k][i] = c.starts[j].part;
        }
    }
    c.valid = true;
}

// The part whose render item `item` is (an item of list ring k): false when unknown. part 0: an item the collector
// added before the parts (its first pass over the body's linked groups, such as track rails); it gets the look of a
// part that is neither a match nor structure nor inside the box.
bool owner_of(int k, Ptr item, Ptr& part) {
    const Collection& c = collection;
    const Ring& r = c.ring[k];
    if (!c.valid || !r.capacity || item < r.data) return false;
    const Ptr offset = item - r.data, size = Ptr(kItemSize[k]);
    if (offset % size || offset / size >= r.capacity) return false;
    const uint32_t ordinal = uint32_t((offset / size + r.capacity - r.head % r.capacity) % r.capacity);
    if (ordinal >= c.owner[k].size()) return false;
    part = c.owner[k][ordinal];
    return true;
}

// The collector's part hook runs only while the editor's own call is in progress: a gate in front of it (a byte flag)
// sends every other caller (the world's vehicles) straight on.
volatile uint8_t* collect_gate = nullptr;

#define XRAY_ARGS U a0, U a1, U a2, U a3, U a4, U a5, U a6, U a7, U a8, U a9, U a10, U a11, U a12, U a13, U a14, U a15, \
                  U a16, U a17, U a18, U a19
void __fastcall collect_forward(XRAY_ARGS) {
    Collection& c = collection;
    c.valid = false;
    c.starts.clear();
    c.list = a1;
    c.on = enabled.load(std::memory_order_relaxed) && filter_active();
    if (c.on) *collect_gate = 1;
    original_collect(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17, a18, a19);
    if (!c.on) return;
    *collect_gate = 0;
    c.on = false;
    try {
        finish_collection(c);
    } catch (...) {
        c.valid = false;
    }
}

// ---- the editor's per-part warnings ---------------------------------------------------------------------------------
// After collecting a body's render items the editor calls each part's warning draw (its icon when the part has a
// problem). A hidden part's call goes to a function that does nothing.
void __fastcall no_warning(U, U, U, U, U, U, U) {}
void warning_hook(swml4::patch::Registers& r) {
    if (!enabled.load(std::memory_order_relaxed) || !filter_active() || !r.rcx) return;
    if (look_for(tag(r.rcx, structure_part(r.rcx))) == Look::hidden) r.r10 = reinterpret_cast<uint64_t>(&no_warning);
}

} // namespace

// A mid-hook behind a gate: at `site` a jump to `cmp byte [flag], 0; jne slow; <expected>; jmp back` /
// `slow: <expected> (the mid-hook); jmp back`. The gate's code runs in the game function's frame (its unwind data the
// game's, as at `site`), so the mid-hook placed on its copy unwinds into the game function too.
bool gated_mid_hook(Ptr site, const uint8_t* expected, size_t size, swml4::patch::Handler handler,
                    volatile uint8_t*& flag) {
    using namespace swml4::patch;
    auto* at = reinterpret_cast<uint8_t*>(site);
    if (size < 5 || size > 32 || std::memcmp(at, expected, size) != 0) return false;
    uint8_t* block = allocate_near(site, 0x1000);
    if (!block) return false;
    uint8_t* gate_flag = block + 0x80;
    *gate_flag = 0;
    uint8_t* p = block + 0x100;
    uint8_t* gate = p;
    auto rel32 = [](uint8_t* field, const uint8_t* target, const uint8_t* next) {
        const intptr_t d = target - next;
        if (d != int32_t(d)) return false;
        const int32_t v = int32_t(d);
        std::memcpy(field, &v, 4);
        return true;
    };
    bool ok = true;
    p[0] = 0x80, p[1] = 0x3D;
    ok &= rel32(p + 2, gate_flag, p + 7);
    p[6] = 0;
    p += 7;
    uint8_t* jne = p; // jne slow
    p[0] = 0x0F, p[1] = 0x85;
    p += 6;
    std::memcpy(p, expected, size), p += size; // fast: the game's instructions, back
    p[0] = 0xE9;
    ok &= rel32(p + 1, at + size, p + 5);
    p += 5;
    uint8_t* slow = p;
    std::memcpy(p, expected, size), p += size; // slow: the same, where the mid-hook goes
    p[0] = 0xE9;
    ok &= rel32(p + 1, at + size, p + 5);
    p += 5;
    ok &= rel32(jne + 2, slow, jne + 6);
    if (!ok) return false;
    unwind::Table table(block, block + 0x200, block + 0x1000, 1);
    table.add(gate, p, table.in_game_frame(site, gate, false));
    if (!table.commit()) return false;
    FlushInstructionCache(GetCurrentProcess(), block, 0x1000);
    if (!mid_hook(slow, expected, size, handler)) return false;
    uint8_t jump[32];
    std::memset(jump, 0x90, sizeof jump);
    jump[0] = 0xE9;
    if (!rel32(jump + 1, gate, at + 5)) return false;
    flag = gate_flag;
    return write_code(at, jump, size);
}

namespace {

bool __fastcall no_properties(U) { return false; }
const void* const no_properties_vtable[8] = {nullptr, nullptr, nullptr, nullptr, nullptr,
                                             reinterpret_cast<const void*>(&no_properties), nullptr, nullptr};
void select_hook(swml4::patch::Registers& r) {
    if (part_hidden(r.r14)) r.rax = reinterpret_cast<U>(no_properties_vtable);
}
// The logic view submits each part's render items; a hidden part's are left out.
Submit logic_submit = nullptr;
void __fastcall logic_item_forward(XRAY_ARGS) {
    if (part_hidden(Ptr(part_register))) return;
    logic_submit(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17, a18, a19);
}

int mesh_arg(Layout l) { return l == Layout::opaque || l == Layout::clip || l == Layout::depth ? 1 : 2; }

// What a stream 0 submit draws with, whatever its layout.
struct Item {
    U scene = 0, camera = 0, mesh = 0, world = 0, previous = 0, bounds = 0, light = 0, plane = 0;
    bool clip = false;
};
Item item_of(Layout l, const U* a) {
    Item it;
    it.scene = a[0];
    switch (l) {
    case Layout::opaque:
    case Layout::clip:
        it.mesh = a[1], it.world = a[4], it.previous = a[5], it.bounds = a[6], it.light = a[7];
        it.camera = camera;
        it.clip = l == Layout::clip;
        if (it.clip) it.plane = a[12];
        break;
    case Layout::glass:
    case Layout::glass_clip:
        it.camera = a[1], it.mesh = a[2], it.world = a[5], it.previous = a[6], it.bounds = a[7], it.light = a[8];
        it.clip = l == Layout::glass_clip;
        if (it.clip) it.plane = a[10];
        break;
    default: break;
    }
    return it;
}

// The black back-face pass (the section plane's cap): forced black, front faces culled, polygon offset.
void submit_cap(const Item& it, uint32_t first, uint32_t count) {
    U b[kArgs] = {};
    if (it.clip) {
        const U v[] = {it.scene, it.mesh, first, count, it.world, it.previous, it.bounds, it.light, kBlack, 0, 1, 1,
                       it.plane, 1, 1};
        std::memcpy(b, v, sizeof v);
        call(clip_fn, b);
    } else {
        const U v[] = {it.scene, it.mesh, first, count, it.world, it.previous, it.bounds, it.light, kBlack, kBlack, kBlack,
                       0, 1, 1, 1, 1, 0};
        std::memcpy(b, v, sizeof v);
        call(opaque_fn, b);
    }
}

void submit_ghost(const Item& it, uint32_t first, uint32_t count, U colour = kGhost) {
    U b[kArgs] = {};
    if (it.clip) {
        const U v[] = {it.scene, it.camera, it.mesh, first, count, it.world, it.previous, it.bounds, it.light, colour,
                       it.plane, 0};
        std::memcpy(b, v, sizeof v);
        call(glass_clip_fn, b);
    } else {
        const U v[] = {it.scene, it.camera, it.mesh, first, count, it.world, it.previous, it.bounds, it.light, colour, 0};
        std::memcpy(b, v, sizeof v);
        call(glass_fn, b);
    }
}

thread_local std::vector<Run> runs, seam_runs;
thread_local std::vector<Draw> draws, seam_scratch;
thread_local U seam_mesh = 0; // the geometry resource of the seam mesh the draws marked `seam` come from
thread_local double seam_box[6] = {};    // its record's bounds
alignas(16) thread_local double seam_bounds[6] = {}; // the seam draws' bounds argument, made as the game makes the record's

// The bounds argument of a layout (its index).
int bounds_arg(Layout l) {
    return l == Layout::opaque || l == Layout::clip || l == Layout::depth ? 6 : 7;
}
bool seam_bounds_for(Layout l, const U* a) {
    const U frame = frame_register, arg = a[bounds_arg(l)];
    double matrix[16];
    if (!frame || !rd(Ptr(frame + U(patterns::frame_matrix)), matrix)) return false;
    if (arg == frame + U(patterns::frame_bounds) && transform_box) {
        transform_box(seam_bounds, matrix, seam_box);
        return true;
    }
    if (arg == frame + U(patterns::frame_corners)) {
        corner_bounds(matrix, seam_box, seam_bounds);
        return true;
    }
    return false;
}

// false: the call goes on unchanged.
bool plan_for(const Site& site, const U* a, int m) {
    if (!enabled.load(std::memory_order_relaxed) || !filter_active()) return false;
    try {
        if (site.source == Source::chunk) {
            // a whole-mesh submit only (first 0, count 0); anything else the game asked for goes on as asked
            if (!a[m] || !whole_mesh_submit(a[m + 1], a[m + 2])) return false;
            Ptr seam = 0;
            if (!runs_for(Ptr(a[m]), site.stream, runs, seam, seam_runs, seam_box)) return false;
            if (seam && !seam_bounds_for(site.layout, a)) seam = 0; // not the bounds the game made: no seams here
            if (!seam) seam_runs.clear();
            seam_mesh = seam;
            plan_with_seams(site.kind, runs, seam_runs, draws, seam_scratch);
            return true;
        }
        // a part's own render item: one range (count 0 = the whole mesh), the part's look; a closed mesh, no cap
        Ptr part = 0;
        if (!(site.source == Source::item ? owner_of(0, Ptr(item_register), part) : owner_of(1, Ptr(a[1]), part)))
            return false;
        const Look look = look_for(part);
        if (look == Look::normal) return false;
        if (site.source == Source::animated) { // drawn as it is, or not at all
            draws.clear();
            return look == Look::hidden;
        }
        runs.assign(1, Run{uint32_t(a[m + 1]), uint32_t(a[m + 2]), look});
        plan(site.kind, runs, draws, true);
    } catch (...) {
        return false;
    }
    return true;
}

void dispatch(int index, const U* a) {
    const Site& site = kSites[index];
    const Submit original = targets[index];
    const int m = mesh_arg(site.layout);
    if (!plan_for(site, a, m)) return call(original, a);
    const Item own = item_of(site.layout, a);
    Item seam = own;
    seam.mesh = seam_mesh;
    seam.bounds = reinterpret_cast<U>(seam_bounds);
    for (const Draw& d : draws) {
        if (d.seam && !seam_mesh) continue;
        const Item& it = d.seam ? seam : own;
        switch (d.call) {
        case Call::flash:
            if (site.kind == logic::Site::ghost) {
                submit_ghost(it, d.first, d.count, flash_lit() ? kFlashGhost : kGhost);
                break;
            }
            [[fallthrough]];
        case Call::as_is: {
            U b[kArgs];
            std::memcpy(b, a, sizeof b);
            b[m] = d.seam ? seam_mesh : a[m]; // (item_of reads the mesh only for the stream 0 layouts)
            if (d.seam) b[bounds_arg(site.layout)] = reinterpret_cast<U>(seam_bounds);
            b[m + 1] = d.first;
            b[m + 2] = d.count;
            // The game's own "in this colour", as it greys the bodies that aren't selected: the colours, then the flag.
            if (d.call == Call::flash && flash_lit()) {
                if (site.layout == Layout::opaque) b[8] = b[9] = b[10] = kFlash, b[12] = 1;
                else if (site.layout == Layout::clip) b[8] = kFlash, b[10] = 1;
            }
            call(original, b);
            break;
        }
        case Call::cap: submit_cap(it, d.first, d.count); break;
        case Call::ghost: submit_ghost(it, d.first, d.count); break;
        }
    }
}

template <int I> void __fastcall forward(XRAY_ARGS) {
    const U a[kArgs] = {a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17, a18, a19};
    dispatch(I, a);
}
#undef XRAY_ARGS
using Forward = void(__fastcall*)(U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U);
constexpr Forward kForwards[kSiteCount] = {
    &forward<0>,  &forward<1>,  &forward<2>,  &forward<3>,  &forward<4>,  &forward<5>,  &forward<6>,
    &forward<7>,  &forward<8>,  &forward<9>,  &forward<10>, &forward<11>, &forward<12>, &forward<13>,
    &forward<14>, &forward<15>, &forward<16>, &forward<17>, &forward<18>, &forward<19>, &forward<20>};

constexpr size_t kStubSize = 0x50;
size_t write_stub(uint8_t* p, const void* target) {
    const U slot = reinterpret_cast<U>(&camera), item = reinterpret_cast<U>(&item_register);
    const U part = reinterpret_cast<U>(&part_register), to = reinterpret_cast<U>(target);
    const U frame = reinterpret_cast<U>(&frame_register);
    size_t n = 0;
    p[n++] = 0x49, p[n++] = 0xBB;
    std::memcpy(p + n, &slot, 8), n += 8;
    p[n++] = 0x4D, p[n++] = 0x89, p[n++] = 0x23;
    p[n++] = 0x49, p[n++] = 0xBB;
    std::memcpy(p + n, &item, 8), n += 8;
    p[n++] = 0x49, p[n++] = 0x89, p[n++] = 0x1B;
    p[n++] = 0x49, p[n++] = 0xBB;
    std::memcpy(p + n, &part, 8), n += 8;
    p[n++] = 0x4D, p[n++] = 0x89, p[n++] = 0x3B;
    p[n++] = 0x49, p[n++] = 0xBB;
    std::memcpy(p + n, &frame, 8), n += 8;
    p[n++] = 0x49, p[n++] = 0x89, p[n++] = 0x2B;
    p[n++] = 0x49, p[n++] = 0xBB;
    std::memcpy(p + n, &to, 8), n += 8;
    p[n++] = 0x41, p[n++] = 0xFF, p[n++] = 0xE3;
    while (n < kStubSize) p[n++] = 0xCC;
    return n;
}

Ptr call_target(Ptr at) {
    uint8_t op = 0;
    int32_t rel = 0;
    if (!rd(at, op) || op != 0xE8 || !rd(at + 1, rel)) return 0;
    return at + 5 + Ptr(intptr_t(rel));
}
} // namespace

bool install_draw(Ptr loop, Ptr select_parts, Ptr logic_items) {
    Ptr to[kSiteCount] = {};
    for (int i = 0; i < kSiteCount; ++i)
        if (!(to[i] = call_target(loop + Ptr(kSites[i].offset)))) return false;
    // The same submit for the same kind of draw, as the game's code has them; the render items go to the same ones.
    for (int i : {kGlassClip, kItemGhostClip, kItemGlassClip})
        if (to[i] != to[kGhostClip]) return false;
    for (int i : {kGlass, kItemGhost, kItemGlass})
        if (to[i] != to[kGhostPlain]) return false;
    if (to[kClipCap] != to[kClip] || to[kItemClip] != to[kClip] || to[kItemOpaque] != to[kOpaque] ||
        to[kItemDepth] != to[kDepth] || to[kItemAdditive] != to[kAdditive] || to[kItemAdditiveClip] != to[kAdditiveClip])
        return false;
    const struct {
        int site;
        const char* pattern;
    } checks[] = {{kGhostClip, p::submit_glass_clip}, {kGhostPlain, p::submit_glass}, {kClip, p::submit_clip},
                  {kOpaque, p::submit_opaque}, {kDepth, p::submit_depth}, {kAdditiveClip, p::submit_additive_clip},
                  {kAdditive, p::submit_additive}};
    for (const auto& c : checks)
        if (!code_at(to[c.site], c.pattern, true)) {
            swlog("x-ray: the editor's submit %d differs from the supported version", c.site);
            return false;
        }
    // The record bounds function (for the seam draws' bounds).
    const Ptr box_fn = call_target(loop + Ptr(p::mesh_loop_bounds_call));
    if (!box_fn || !code_at(box_fn, p::transform_box, true)) {
        swlog("x-ray: the editor's record bounds function differs from the supported version");
        return false;
    }
    transform_box = reinterpret_cast<TransformBox>(box_fn);
    // The body's render items: the collector the item loop's list comes from, its part loop.
    const Ptr collect_at = loop + Ptr(kItems + p::item_collect);
    const Ptr collector = call_target(collect_at);
    if (!collector || !code_at(collector, p::collector, true)) {
        swlog("x-ray: the editor's render item collector differs from the supported version");
        return false;
    }
    // the logic view's item submit is the opaque submit too
    const Ptr logic_at = logic_items + p::logic_items_call;
    if (call_target(logic_at) != to[kOpaque]) return false;
    uint8_t* block = swml4::patch::allocate_near(loop, 0x1000);
    if (!block || (kSiteCount + 2) * kStubSize > 0x1000) return false;
    for (int i = 0; i < kSiteCount; ++i) {
        targets[i] = reinterpret_cast<Submit>(to[i]);
        write_stub(block + i * kStubSize, reinterpret_cast<const void*>(kForwards[i]));
    }
    original_collect = reinterpret_cast<Submit>(collector);
    write_stub(block + kSiteCount * kStubSize, reinterpret_cast<const void*>(&collect_forward));
    logic_submit = reinterpret_cast<Submit>(to[kOpaque]);
    write_stub(block + (kSiteCount + 1) * kStubSize, reinterpret_cast<const void*>(&logic_item_forward));
    opaque_fn = targets[kOpaque], clip_fn = targets[kClip], glass_fn = targets[kGhostPlain], glass_clip_fn = targets[kGhostClip];
    DWORD old = 0;
    VirtualProtect(block, 0x1000, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), block, 0x1000);
    if (!gated_mid_hook(collector + p::collector_hook, p::collector_expected, sizeof p::collector_expected,
                        &collector_hook, collect_gate))
        return false;
    // the editor's per-part warnings (after the collector, in items_a)
    const Ptr warning_at = loop + Ptr(kItems + p::item_warning_hook);
    if (!swml4::patch::mid_hook(reinterpret_cast<uint8_t*>(warning_at), p::item_warning_expected,
                                sizeof p::item_warning_expected, &warning_hook))
        return false;
    if (!swml4::patch::mid_hook(reinterpret_cast<uint8_t*>(select_parts + p::select_parts_hook), p::select_parts_expected,
                                sizeof p::select_parts_expected, &select_hook))
        return false;
    auto redirect = [&](Ptr at, int stub) {
        const intptr_t rel = intptr_t(reinterpret_cast<Ptr>(block + stub * kStubSize)) - intptr_t(at + 5);
        if (rel != intptr_t(int32_t(rel))) return false;
        const int32_t rel32 = int32_t(rel);
        return swml4::patch::write_code(reinterpret_cast<void*>(at + 1), &rel32, 4);
    };
    // calls already redirected keep passing every draw on unchanged until X-ray is enabled
    for (int i = 0; i < kSiteCount; ++i)
        if (!redirect(loop + Ptr(kSites[i].offset), i)) return false;
    return redirect(collect_at, kSiteCount) && redirect(logic_at, kSiteCount + 1);
}
} // namespace xray::detail

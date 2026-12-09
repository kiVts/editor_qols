#include "native_adapter.h"
#include "qol_status.h"
#include "native_snapshot.h"
#include "native_signatures.h"
#include "code_match.h"
#include "pipe_plan.h"
#include "sdk_v4.hpp"
#include "game.h"
#include "hooks.h"
#include <windows.h>
#include <map>
#include <memory>
#include <stdexcept>

namespace smart_piping {
namespace {
using Ptr = uintptr_t;
template<class T> T& at(Ptr p, size_t offset = 0) { return *reinterpret_cast<T*>(p + offset); }
struct Ring { Ptr data = 0; uint32_t capacity = 0, head = 0, count = 0; };
Ptr element(const Ring& ring, uint32_t index, size_t stride = 8) {
    if (index >= ring.count || !ring.capacity || ring.count > ring.capacity || !ring.data)
        throw std::runtime_error("invalid native list");
    return ring.data + (uint64_t(ring.head) + index) % ring.capacity * stride;
}
struct Position { int32_t x, y, z, pad = 0; Ptr body; };
using Event = void(*)(Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, uint32_t, uint32_t);
using Attach = uint64_t(*)(Ptr, Ptr, Ptr, Position*, uint8_t);
using Append = void(*)(Ptr, Ptr, Ptr, Ring*, Ptr);
using Dispatch = void(*)(Ptr, uint8_t, Ptr, Ptr, Ptr, Ptr, Ptr);
using Capture = Ptr(*)(Ptr, Ptr, Ptr);
using Copy = Ptr(*)(Ptr, Ptr);
using Remove = void(*)(Ptr, Ptr, Ptr, Ptr, Ptr);
using Add = void(*)(Ptr, Ptr, Ptr, Ptr, Ptr, Ptr);
using Lookup = Ptr(*)(Ptr, const int32_t*);
using Refresh = void(*)(Ptr, Ptr, uint8_t);
using DestroyList = void(*)(Ptr);
using Destroy = Ptr(*)(Ptr, uint64_t);
Event original_event{};
Attach original_attach{};
Append original_append{};
Dispatch original_dispatch{};
DestroyList original_destroy_list{};
Capture capture_native{};
Copy copy_native{};
Remove remove_native{};
Add add_native{};
Lookup lookup_native{}, vehicle_lookup_native{};
Refresh refresh_native{};
bool active = false, faulted = false;
const native::Layout* L = nullptr; // this build's editor / body / world fields
int bypass_key = VK_LMENU;
struct Placement { Ptr editor = 0; };
thread_local Placement* placement = nullptr;
thread_local bool replaying = false;
struct Scope { bool& value; bool old; explicit Scope(bool& p) : value(p), old(p) { p = true; } ~Scope() { value = old; } };

std::vector<Rotation> rotations = native_rotations();
Catalog catalog;
Ptr catalog_world = 0;
struct Loaded {
    std::array<Ptr, 8> pointers{};
    std::array<std::vector<Surface>, 8> surfaces;
};
std::map<std::string, Loaded, std::less<>> definitions;

bool bypass() { return bypass_key && (GetAsyncKeyState(bypass_key) & 0x8000); }
void fail(const char* reason) {
    faulted = true;
    qol::status(qol::pipes, "stopped: %s; restart the game before further smart edits", reason);
    swlog("smart piping: stopped: %s", reason);
}
void dispose(Ptr p) { if (p) reinterpret_cast<Destroy>(at<Ptr>(at<Ptr>(p)))(p, 0); }
struct Temporary {
    alignas(16) std::array<uint8_t, 200> bytes{};
    bool initialized = false;
    Ptr address() { return reinterpret_cast<Ptr>(bytes.data()); }
    ~Temporary() { if (initialized) dispose(address()); }
};
struct Snapshot {
    std::array<uint8_t, 200> header{};
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> connections;
    Ptr definition() const { return load_value<Ptr>(header.data(), 0x50); }
    uint32_t body_id() const { return load_value<uint32_t>(header.data(), 0xa8); }
    Position position() const {
        return {load_value<int32_t>(header.data(), 0x58), load_value<int32_t>(header.data(), 0x5c),
            load_value<int32_t>(header.data(), 0x60), 0, load_value<Ptr>(header.data(), 0x68)};
    }
    Rotation rotation() const { return load_value<Rotation>(header.data(), 0x70); }
    void view(Temporary& out) const {
        out.bytes = header;
        store_value<Ptr>(out.bytes.data(), 0x98, reinterpret_cast<Ptr>(bytes.data()));
        store_value<uint32_t>(out.bytes.data(), 0xa0, uint32_t(bytes.size()));
        Ring ring{reinterpret_cast<Ptr>(connections.data()), uint32_t(connections.size()/28), 0, uint32_t(connections.size()/28)};
        std::memcpy(out.bytes.data() + 0xb0, &ring, sizeof(ring));
    }
    void clone(Temporary& out) const {
        Temporary borrowed;
        view(borrowed);
        copy_native(out.address(), borrowed.address()); out.initialized = true;
    }
};
Snapshot capture(Ptr editor, Ptr component) {
    if (at<uint32_t>(editor, 0x3d8) != 1) throw std::runtime_error("binary editor serializer unavailable");
    Temporary temp;
    capture_native(temp.address(), component, editor + 0x3b8); temp.initialized = true;
    Snapshot out;
    out.header = temp.bytes;
    auto size = at<uint32_t>(temp.address(), 0xa0);
    if (size > 1024*1024 || at<Ptr>(temp.address(), 0x48)) throw std::runtime_error("unsupported pipe snapshot");
    auto* begin = reinterpret_cast<uint8_t*>(at<Ptr>(temp.address(), 0x98));
    if (!begin || !size) throw std::runtime_error("empty pipe snapshot");
    out.bytes.assign(begin, begin + size);
    const auto& ring = at<Ring>(temp.address(), 0xb0);
    if (ring.count > 4096) throw std::runtime_error("oversized pipe connection list");
    for (uint32_t i = 0; i < ring.count; ++i) {
        auto* data = reinterpret_cast<uint8_t*>(element(ring, i, 28));
        out.connections.insert(out.connections.end(), data, data + 28);
    }
    // Keep only self-contained metadata in the owned header.
    store_value<Ptr>(out.header.data(), 0x98, 0);
    std::memset(out.header.data() + 0xb0, 0, 20);
    return out;
}

bool load_catalog(Ptr editor) {
    Ptr world = at<Ptr>(editor, 0x70);
    if (catalog_world == world) return !definitions.empty();
    catalog_world = 0; definitions.clear();
    const auto& ring = at<Ring>(world + L->definitions, 0xf8);
    if (ring.count > 16384) return false;
    std::vector<Definition> loaded;
    for (uint32_t i = 0; i < ring.count; ++i) {
        Ptr d = at<Ptr>(element(ring, i));
        Ptr p = at<Ptr>(d, 0x288);
        uint32_t length = at<uint32_t>(d, 0x290);
        if (!p || length > 64) continue;
        std::string id(reinterpret_cast<const char*>(p), length);
        auto* allowed_definition = eligibility(id);
        if (!allowed_definition) continue;
        Loaded entry;
        for (unsigned mirror = 0; mirror < entry.pointers.size(); ++mirror) {
            Ptr definition = at<Ptr>(d, mirror * 8);
            if (!definition || (mirror == 0 && definition != d) ||
                at<uint8_t>(definition, 0x40) != mirror || at<uint32_t>(definition, 0x2ac) != 6) return false;
            entry.pointers[mirror] = definition;
            const auto& surface_ring = at<Ring>(definition, 0x48);
            if (surface_ring.count > 6 || !surface_ring.count) return false;
            Ports mask = 0;
            for (uint32_t j = 0; j < surface_ring.count; ++j) {
                Ptr s = at<Ptr>(element(surface_ring, j));
                unsigned face = at<uint32_t>(s, 0xc), type = at<uint32_t>(s, 0x3c);
                if (face >= 6 || at<int32_t>(s) || at<int32_t>(s, 4) || at<int32_t>(s, 8)) return false;
                entry.surfaces[mirror].push_back({face, type});
                if (type == 1) mask |= bit(face ^ ((mirror >> (face / 2)) & 1u));
            }
            const auto& voxels = at<Ring>(definition, 0xa8);
            if (voxels.count != 1) return false;
            Ptr voxel = element(voxels, 0, 60);
            if (at<int32_t>(voxel) || at<int32_t>(voxel,4) || at<int32_t>(voxel,8) ||
                mask != allowed_definition->local_ports) return false;
        }
        loaded.push_back({id, 6, allowed_definition->local_ports, true});
        definitions.emplace(id, std::move(entry));
    }
    std::vector<Orientation> orientations;
    for (size_t i = 0; i < rotations.size(); ++i) orientations.push_back(*native_orientation(rotations[i], i+1));
    if (!catalog.load(loaded, std::move(orientations))) { definitions.clear(); return false; }
    catalog_world = world;
    swlog("smart piping: native pipe catalog ready: ordinary=%d enclosed=%d", catalog.enabled(Family::ordinary), catalog.enabled(Family::enclosed));
    return true;
}
std::optional<Variant> variant(Ptr definition, const Rotation& r) {
    for (auto& [id, item] : definitions) {
        auto found = std::find(item.pointers.begin(), item.pointers.end(), definition);
        if (found == item.pointers.end()) continue;
        auto effective = mirror_local(r, unsigned(found - item.pointers.begin()));
        auto rotation = std::find(rotations.begin(), rotations.end(), effective);
        if (rotation == rotations.end()) return std::nullopt;
        auto token = uint64_t(rotation - rotations.begin()) + 1;
        auto orientation = *native_orientation(effective, token);
        Ports ports = 0;
        for (auto s : item.surfaces[0]) if (s.type == 1) ports |= bit(orientation.face_to_grid[s.face]);
        Variant out{id, eligibility(id)->family, token, ports};
        if (catalog.contains(out)) return out;
    }
    return std::nullopt;
}
std::optional<Part> part(Ptr component) {
    if (!component) return std::nullopt;
    auto v = variant(at<Ptr>(component, 0x58), at<Rotation>(component, 0x30));
    if (!v) return std::nullopt;
    return Part{{at<Ptr>(component, 0x28), at<int32_t>(component, 0x18), at<int32_t>(component, 0x1c),
        at<int32_t>(component, 0x20)}, component, *v};
}
Ptr occupant(Cell cell) {
    const int32_t xyz[]{cell.x, cell.y, cell.z};
    Ptr slot = lookup_native(cell.body, xyz);
    return slot ? at<Ptr>(slot) : 0;
}
Plan make_plan(std::span<const Part> parts) {
    return plan(catalog, parts, [](Cell c) { return part(occupant(c)); });
}
Snapshot prepare(Ptr editor, const Replacement& replacement) {
    auto before = capture(editor, replacement.before.identity);
    auto& old_def = definitions.at(replacement.before.variant.id);
    auto& new_def = definitions.at(replacement.after.id);
    auto found = std::find(old_def.pointers.begin(), old_def.pointers.end(), before.definition());
    if (found == old_def.pointers.end()) throw std::runtime_error("pipe mirror definition differs");
    auto mirror = size_t(found - old_def.pointers.begin());
    const auto old_r = *native_orientation(before.rotation(), replacement.before.variant.orientation);
    const auto new_rotation = mirror_local(rotations.at(size_t(replacement.after.orientation-1)), unsigned(mirror));
    const auto new_r = *native_orientation(new_rotation, replacement.after.orientation);
    uint32_t count = at<uint32_t>(replacement.before.identity, 0x78);
    if (count != old_def.surfaces[mirror].size()) throw std::runtime_error("surface paint count differs");
    auto* data = reinterpret_cast<uint32_t*>(at<Ptr>(replacement.before.identity, 0x70));
    if (!data && count) throw std::runtime_error("surface paint missing");
    std::vector<uint32_t> colors(data, data + count);
    auto paint = transfer_paint(old_def.surfaces[mirror], old_r, colors, new_def.surfaces[mirror], new_r,
        at<uint32_t>(replacement.before.identity, 0x60));
    if (!paint) throw std::runtime_error("ambiguous surface paint mapping");
    auto bytes = replace_serialized_paint(before.bytes, before.rotation(), new_rotation, colors, *paint);
    if (!bytes) throw std::runtime_error("unrecognized serialized pipe paint");
    Snapshot after = before;
    after.bytes = std::move(*bytes);
    store_value<Ptr>(after.header.data(), 0x50, new_def.pointers[mirror]);
    store_value<Rotation>(after.header.data(), 0x70, new_rotation);
    return after;
}

struct Change { Snapshot before, after; };
struct Action {
    Ptr editor = 0, document = 0;
    std::vector<Change> changes;
    std::vector<Snapshot> placed;
    bool applied = true;
};
std::map<Ptr, std::shared_ptr<Action>> actions;

Ptr find_body(Ptr editor, uint32_t id) {
    const auto& ring = at<Ring>(at<Ptr>(editor, L->vehicle));
    for (uint32_t i = 0; i < ring.count; ++i) {
        Ptr body = at<Ptr>(element(ring, i));
        if (at<uint32_t>(body, L->body_id) == id) return body;
    }
    return 0;
}
// The placement support check refuses a body that isn't one of the edited vehicle's (Stormworks v1.15.28 and later):
// a placement is never made supported on one.
bool vehicle_body(Ptr editor, Ptr body) {
    const auto& ring = at<Ring>(at<Ptr>(editor, L->vehicle));
    for (uint32_t i = 0; i < ring.count; ++i)
        if (at<Ptr>(element(ring, i)) == body) return true;
    return false;
}
bool restore(Ptr editor, const Snapshot& target) {
    auto p = target.position();
    Ptr body = find_body(editor, target.body_id());
    if (!body) return false;
    Ptr current = occupant({body, p.x, p.y, p.z});
    if (current && !part(current)) return false;
    const int32_t xyz[]{p.x,p.y,p.z};
    if (current && vehicle_lookup_native(at<Ptr>(editor, L->vehicle), xyz) != current) return false;
    Temporary removal, insertion;
    // Clone into the game's allocator: removal updates its connection list.
    target.clone(removal); target.clone(insertion);
    if (current) remove_native(0,0,0,removal.address(),editor);
    if (occupant({body,p.x,p.y,p.z})) return false;
    add_native(0,0,0,0,insertion.address(),editor);
    Ptr result = occupant({body,p.x,p.y,p.z});
    return result && at<Ptr>(result,0x58) == target.definition() && at<Rotation>(result,0x30) == target.rotation();
}
bool placed_state(const Action& action, bool present) {
    for (auto& snapshot : action.placed) {
        Ptr body = find_body(action.editor,snapshot.body_id());
        auto p = snapshot.position();
        Ptr component = body ? occupant({body,p.x,p.y,p.z}) : 0;
        if (!present) { if (component) return false; }
        else if (!component || at<Ptr>(component,0x58) != snapshot.definition() ||
            at<Rotation>(component,0x30) != snapshot.rotation()) return false;
    }
    return true;
}
bool repair_placed(const Action& action, bool present) {
    for (auto& snapshot : action.placed) {
        auto p = snapshot.position();
        Ptr body = find_body(action.editor,snapshot.body_id());
        Ptr component = body ? occupant({body,p.x,p.y,p.z}) : 0;
        if (component && (at<Ptr>(component,0x58) != snapshot.definition() ||
            at<Rotation>(component,0x30) != snapshot.rotation())) return false;
        if (bool(component) == present) continue;
        Temporary copy; snapshot.clone(copy);
        if (present) add_native(0,0,0,0,copy.address(),action.editor);
        else {
            const int32_t xyz[]{p.x,p.y,p.z};
            if (vehicle_lookup_native(action.document,xyz) != component) return false;
            remove_native(0,0,0,copy.address(),action.editor);
        }
    }
    return placed_state(action,present);
}
void refresh(Ptr editor) {
    refresh_native(at<Ptr>(editor,L->vehicle),at<Ptr>(editor,8),at<uint8_t>(at<Ptr>(editor,L->refresh_flag)));
}
bool write(Action& action, bool before) {
    size_t attempted = 0;
    for (auto& change : action.changes) {
        ++attempted;
        try { if (restore(action.editor,before?change.before:change.after)) continue; }
        catch (const std::exception&) {}
        bool rolled_back = true;
        while (attempted) {
            auto& c = action.changes[--attempted];
            try { if (!restore(action.editor,before?c.after:c.before)) rolled_back = false; }
            catch (const std::exception&) { rolled_back = false; }
        }
        refresh(action.editor);
        if (!rolled_back) fail("pipe rollback failed");
        return false;
    }
    refresh(action.editor);
    return true;
}

uint64_t attach_hook(Ptr editor, Ptr definition, Ptr extra, Position* position, uint8_t mirrored) {
    auto native = original_attach(editor,definition,extra,position,mirrored);
    if ((native & 0xff) || !active || faulted || replaying || bypass() || !position) return native;
    try {
        if (!load_catalog(editor)) return native;
        Rotation r = at<Rotation>(editor,L->rotation);
        if (mirrored) {
            int axis = at<int32_t>(editor,L->symmetry_axis)-1;
            if (axis < 0 || axis >= 3) return native;
            for (int column = 0; column < 3; ++column) r[size_t(column*3+axis)] *= -1;
        }
        auto v = variant(definition,r);
        if (!v || !position->body || !vehicle_body(editor,position->body)) return native;
        Part preview{{position->body,position->x,position->y,position->z},1,*v};
        auto planned = make_plan(std::span<const Part>(&preview,1));
        return planned.valid && !planned.replacements.empty() ? (native | 1) : native;
    } catch (const std::exception&) { return native; }
}
// Diagnostics: one line per placement that reaches the history boundary.
void skip(const char* reason) { swlog("smart piping: placement not connected: %s", reason); }
const char* hand(uint64_t token) { return catalog.is_reflected(token) ? "reflected" : "proper"; }
void append_hook(Ptr history, Ptr a, Ptr b, Ring* snapshots, Ptr editor) {
    original_append(history,a,b,snapshots,editor);
    if (!active || faulted || replaying || !placement || placement->editor != editor || history != editor+0x370) return;
    if (bypass()) { skip("bypass key held"); return; }
    try {
        if (!load_catalog(editor)) { skip("pipe catalog unavailable"); return; }
        if (!snapshots || !snapshots->count) { skip("no placement snapshots"); return; }
        // Click placement creates through one native helper, drag/line placement
        // through the component factory; both list every new part here.
        std::vector<Part> placed;
        for (uint32_t i = 0; i < snapshots->count; ++i) {
            Ptr s = at<Ptr>(element(*snapshots,i));
            Ptr body = find_body(editor,at<uint32_t>(s,0xa8));
            if (!body) { skip("placed body not found"); return; }
            Ptr component = occupant({body,at<int32_t>(s,0x58),at<int32_t>(s,0x5c),at<int32_t>(s,0x60)});
            if (!component || at<Ptr>(component,0x58) != at<Ptr>(s,0x50)) { skip("placed part not at its snapshot cell"); return; }
            if (auto p = part(component)) placed.push_back(*p);
        }
        if (placed.empty()) return; // no pipes in this placement
        auto planned = make_plan(placed);
        if (!planned.valid) { skip("invalid plan"); return; }
        for (auto& s : planned.skipped)
            swlog("smart piping: neighbor (%d,%d,%d) skipped: %s",s.cell.x,s.cell.y,s.cell.z,
                s.reason == SkipReason::no_exact_variant ? "no exact variant" : "invalid neighbor");
        if (planned.replacements.empty()) {
            swlog("smart piping: placed %zu pipes (%u snapshots), no neighbor needs a new shape",placed.size(),snapshots->count);
            return;
        }
        auto& ring = at<Ring>(history);
        uint32_t cursor = at<uint32_t>(history,24);
        if (!cursor || cursor >= ring.count) { skip("history cursor out of range"); return; }
        Ptr undo = at<Ptr>(element(ring,cursor-1)), redo = at<Ptr>(element(ring,cursor));
        if (at<uint32_t>(undo,0x88) != 2 || at<uint32_t>(redo,0x88) != 2 ||
            at<Ptr>(undo,0xd8) != editor || at<Ptr>(redo,0xd8) != editor) { skip("unexpected history record"); return; }
        auto action = std::make_shared<Action>();
        action->editor = editor; action->document = at<Ptr>(editor,L->vehicle);
        for (auto& created : placed) action->placed.push_back(capture(editor,created.identity));
        for (auto& replacement : planned.replacements)
            action->changes.push_back({capture(editor,replacement.before.identity),prepare(editor,replacement)});
        auto first = actions.emplace(undo,action);
        if (!first.second) { skip("history record already owned"); return; }
        try {
            if (!actions.emplace(redo,action).second) { actions.erase(undo); skip("history record already owned"); return; }
        } catch (...) { actions.erase(undo); throw; }
        Scope guard(replaying);
        if (!write(*action,false)) { actions.erase(undo); actions.erase(redo); skip("native write failed"); return; }
        for (auto& r : planned.replacements)
            swlog("  (%d,%d,%d) %s#%llu %s -> %s#%llu %s",r.before.cell.x,r.before.cell.y,r.before.cell.z,
                r.before.variant.id.c_str(),(unsigned long long)r.before.variant.orientation,hand(r.before.variant.orientation),
                r.after.id.c_str(),(unsigned long long)r.after.orientation,hand(r.after.orientation));
        swlog("smart piping: connected %zu neighboring pipes for %zu placed pipes",action->changes.size(),placed.size());
    } catch (const std::exception& error) { swlog("smart piping: pipe connection skipped: %s",error.what()); }
}
void dispatch_hook(Ptr record, uint8_t undo, Ptr a, Ptr b, Ptr c, Ptr d, Ptr paired) {
    auto found = actions.find(record);
    if (found == actions.end() || replaying) { original_dispatch(record,undo,a,b,c,d,paired); return; }
    auto action = found->second;
    uint32_t& cursor = at<uint32_t>(action->editor,0x388);
    const uint32_t entered = cursor;
    auto reject = [&] { cursor = undo ? entered+1 : entered-1; };
    if (faulted || action->document != at<Ptr>(action->editor,L->vehicle) || (bool(undo) != action->applied)) {
        reject(); fail("pipe history no longer matches the editor"); return;
    }
    Scope guard(replaying);
    if (!placed_state(*action,undo != 0)) { reject(); fail("placed pipe history differs"); return; }
    if (undo) {
        if (!write(*action,true)) { reject(); return; }
        original_dispatch(record,undo,a,b,c,d,paired);
        if (!placed_state(*action,false)) {
            bool repaired = repair_placed(*action,true);
            if (!write(*action,false)) repaired = false;
            reject(); if (!repaired) fail("native undo rollback failed"); return;
        }
    } else {
        original_dispatch(record,undo,a,b,c,d,paired);
        if (!placed_state(*action,true)) {
            bool repaired = repair_placed(*action,false);
            refresh(action->editor); reject();
            if (!repaired) fail("native redo rollback failed"); return;
        }
        if (!write(*action,false)) {
            bool repaired = repair_placed(*action,false);
            refresh(action->editor); reject();
            if (!repaired) fail("native redo rollback failed"); return;
        }
    }
    action->applied = !undo;
}
void destroy_list_hook(Ptr list) {
    // Every native record teardown destroys its owned snapshot list first.
    actions.erase(list-0xc0);
    original_destroy_list(list);
}
void event_hook(Ptr editor, Ptr a, Ptr b, Ptr c, Ptr d, Ptr e, uint32_t button, uint32_t state) {
    Placement current{editor};
    auto* previous = placement;
    placement = &current;
    original_event(editor,a,b,c,d,e,button,state);
    placement = previous;
}

const native::Build* active_build = nullptr;
Ptr binding(const char* name) {
    if (!active_build) return 0;
    for (auto* item = active_build->begin; item != active_build->end; ++item)
        if (std::strcmp(item->name,name) == 0) return game_base()+item->rva;
    return 0;
}
// The placement support check ("attach") may carry swQolSuite's always-supported patch (code_match.h): then it isn't
// hooked, and pipes still connect through the other hooks.
bool attach_patched = false;
bool verify(const native::Signature& signature) {
    const bool attach = std::strcmp(signature.name,"attach") == 0;
    switch (match_code(reinterpret_cast<const uint8_t*>(game_base()+signature.rva),signature.pattern,attach)) {
    case CodeMatch::same: return true;
    case CodeMatch::returns_true:
        attach_patched = true;
        swlog("smart piping: the placement support check already returns true (swQolSuite's Disable Placement Support "
              "Check); it is left as it is and pipes still connect");
        return true;
    case CodeMatch::changed: break;
    }
    swlog("smart piping: native binding changed: %s",signature.name);
    return false;
}
}
bool install_native() {
    const native::Build* build = nullptr;
    for (auto& candidate : native::builds) if (candidate.build == game_build()) build = &candidate;
    for (auto& layout : native::layouts) if (build && layout.build == build->build) L = &layout;
    if (!build || !L) { qol::status(qol::pipes, "unavailable: game build has no verified pipe editor bindings"); return false; }
    for (auto* item = build->begin; item != build->end; ++item) if (!verify(*item)) { qol::status(qol::pipes, "unavailable: native pipe editor code differs"); return false; }
    active_build = build;
    capture_native = reinterpret_cast<Capture>(binding("capture"));
    copy_native = reinterpret_cast<Copy>(binding("copy"));
    remove_native = reinterpret_cast<Remove>(binding("remove"));
    add_native = reinterpret_cast<Add>(binding("add"));
    lookup_native = reinterpret_cast<Lookup>(binding("lookup"));
    vehicle_lookup_native = reinterpret_cast<Lookup>(binding("vehicle_lookup"));
    refresh_native = reinterpret_cast<Refresh>(binding("refresh"));
    bypass_key = VK_LMENU;
    std::string bypass;
    if (swml4::get("pipe_bypass", bypass) == SWML_OK) {
        if (bypass == "\"Left Ctrl\"") bypass_key = VK_LCONTROL;
        else if (bypass == "\"Left Shift\"") bypass_key = VK_LSHIFT;
        else if (bypass == "\"None\"") bypass_key = 0;
    }
    if (!hook_address(binding("event"),reinterpret_cast<void*>(&event_hook),reinterpret_cast<void**>(&original_event)) ||
        (!attach_patched && !hook_address(binding("attach"),reinterpret_cast<void*>(&attach_hook),reinterpret_cast<void**>(&original_attach))) ||
        !hook_address(binding("append"),reinterpret_cast<void*>(&append_hook),reinterpret_cast<void**>(&original_append)) ||
        !hook_address(binding("dispatch"),reinterpret_cast<void*>(&dispatch_hook),reinterpret_cast<void**>(&original_dispatch)) ||
        !hook_address(binding("list_destroy"),reinterpret_cast<void*>(&destroy_list_hook),reinterpret_cast<void**>(&original_destroy_list))) return false;
    active = true;
    qol::status(qol::pipes, attach_patched ? "active: automatic pipe junctions (placement support check left to swQolSuite)"
                                           : "active: automatic pipe junctions");
    return true;
}
}

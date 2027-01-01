// X-ray: per-part visibility in the vehicle editor, at draw time. spans.cpp records, as the game builds a body's chunk
// meshes, which index ranges belong to which part; draw.cpp draws each chunk mesh as the ranges the current filter
// shows. Changing the filter rebuilds nothing. Every game function and field is found from the code (xray_patterns.h);
// anything unexpected leaves X-ray off and the game drawing as always.
#include "xray_internal.h"
#include "view_box_filter.h"
#include "xray_patterns.h"
#include "qol_status.h"

#include "game.h"
#include "log.h"
#include "resolve.h"

#include <algorithm>

namespace xray {
namespace detail {
void fail(const char* why) {
    if (!enabled.exchange(false)) return;
    swlog("x-ray: off, %s", why);
    qol::status(qol::xray, "unavailable: %s", why);
}

bool code_at(Ptr at, const char* pattern, bool allow_jump) {
    if (!at || !pattern) return false;
    size_t i = 0;
    uint8_t first = 0;
    if (!rd(at, first)) return false;
    const bool jumped = allow_jump && first == 0xE9;
    for (const char* p = pattern; *p;) {
        if (*p == ' ') {
            ++p;
            continue;
        }
        if (p[0] == '?') {
            p += p[1] == '?' ? 2 : 1;
        } else {
            auto nibble = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
            const uint8_t want = uint8_t(nibble(p[0]) << 4 | nibble(p[1]));
            uint8_t have = 0;
            // a detour's jump replaced the first instruction(s): 5 bytes, and what is left of a longer instruction
            if (!(jumped && i < 8) && (!rd(at + i, have) || have != want)) return false;
            p += 2;
        }
        ++i;
    }
    return i > 0;
}
} // namespace detail

namespace {
using namespace detail;
using Ptr = detail::Ptr;

Ptr find(const char* name, const char* pattern) {
    const Ptr at = native_find_pattern(pattern);
    if (!at) swlog("x-ray: game code \"%s\" not found (game updated?)", name);
    return at;
}
template <class T> T at_offset(Ptr at, int offset) {
    T v{};
    rd(at + Ptr(intptr_t(offset)), v);
    return v;
}
Ptr call_target(Ptr at) {
    uint8_t op = 0;
    int32_t rel = 0;
    if (!rd(at, op) || op != 0xE8 || !rd(at + 1, rel)) return 0;
    return at + 5 + Ptr(intptr_t(rel));
}

bool unavailable(const char* why) {
    swlog("x-ray: off, %s", why);
    qol::status(qol::xray, "unavailable: %s", why);
    return false;
}
} // namespace

bool install() {
    if (dedicated_server()) {
        qol::status(qol::xray, "not on a dedicated server");
        return false;
    }
    namespace p = patterns;
    constexpr const char* kDiffers = "the game's vehicle drawing differs from the supported version";
    const Ptr build = find("build_entry", p::build_entry), upload = find("upload_entry", p::upload_entry);
    const Ptr upload1 = find("upload_stream1", p::upload_stream1), release = find("release", p::release);
    const Ptr loop = find("mesh_loop", p::mesh_loop), gl = find("gl_count", p::gl_count);
    const Ptr types = find("type_switch", p::type_switch);
    const Ptr vehicle_build = find("editor_build", p::editor_build), vehicle_reset = find("editor_reset", p::editor_reset);
    const Ptr rebuild = find("editor_rebuild", p::editor_rebuild);
    const Ptr select_parts = find("select_parts", p::select_parts), logic_items = find("logic_items", p::logic_items);
    const Ptr surface_cull = find("surface_cull", p::surface_cull), surface_next = find("surface_next", p::surface_next);
    if (!build || !upload || !upload1 || !release || !loop || !gl || !types || !vehicle_build || !vehicle_reset ||
        !rebuild || !select_parts || !logic_items || !surface_cull || !surface_next)
        return unavailable(kDiffers);
    // The build's part list and part loop where they are on every supported build, the submesh append it calls (it
    // may carry another mod's detour), the upload's stream 1 code inside the upload, the loop's tail after its head.
    const bool layout = code_at(build + p::build_parts_at, p::build_parts, false) &&
                        code_at(build + p::build_loop_at, p::build_loop, false) &&
                        code_at(call_target(build + p::build_entry_append_call), p::submesh_append, true) &&
                        upload1 > upload && upload1 < upload + p::upload_stream1_range &&
                        code_at(loop + p::mesh_loop_tail_at, p::mesh_loop_tail, false) &&
                        code_at(loop + p::items_at, p::items_a, false) &&
                        code_at(loop + p::items_at + p::items_b_at, p::items_b, false) &&
                        code_at(loop + p::items_at + p::items_c_at, p::items_c, false);
    if (!layout) return unavailable(kDiffers);
    // The faces between parts: the cull test in the build's surface loop, whose "covered" branch goes to the loop's step.
    const Ptr cull = call_target(surface_cull + p::surface_cull_call);
    const bool seams = surface_cull > build && surface_cull < build + p::build_size && surface_next > build &&
                       surface_next < build + p::build_size &&
                       surface_cull + p::surface_cull_skip + 4 + Ptr(intptr_t(at_offset<int32_t>(surface_cull, p::surface_cull_skip))) ==
                           surface_next &&
                       code_at(cull, p::cull_entry, true);
    if (!seams) return unavailable(kDiffers);

    Fields& f = fields;
    f.submesh_ring = at_offset<int8_t>(build, p::build_entry_ring);
    f.indices[0] = at_offset<int8_t>(upload, p::upload_entry_indices);
    f.indices[1] = at_offset<uint8_t>(upload1, p::upload_stream1_indices);
    f.indices[2] = 2 * f.indices[1] - f.indices[0];
    const int32_t vertices0 = at_offset<int8_t>(upload, p::upload_entry_vertices);
    const int32_t vertices1 = at_offset<int8_t>(upload1, p::upload_stream1_vertices);
    f.vertices[0] = vertices0, f.vertices[1] = vertices1, f.vertices[2] = 2 * vertices1 - vertices0;
    // the upload's vertex copy: the vertex size (both of its multiplications)
    f.vertex_size = 0;
    for (Ptr at = upload; at < upload + p::upload_stream1_range && !f.vertex_size; ++at)
        if (code_at(at, p::upload_vertex_copy, false) &&
            at_offset<uint8_t>(at, p::upload_vertex_size_a) == at_offset<uint8_t>(at, p::upload_vertex_size_b))
            f.vertex_size = at_offset<uint8_t>(at, p::upload_vertex_size_a);
    // the release's per-resource call, the same function for the three slots
    const Ptr release_one = call_target(release + p::release_slot_call_a);
    const bool release_ok = release_one && call_target(release + p::release_slot_call_b) == release_one &&
                            call_target(release + p::release_slot_call_c) == release_one;
    f.slots[0] = 0; // the upload creates stream 0's resource in the record's first slot
    f.slots[1] = at_offset<int8_t>(upload1, p::upload_stream1_slot);
    f.slots[2] = 2 * f.slots[1];
    f.definition = at_offset<uint8_t>(build + p::build_loop_at, p::build_loop_definition);
    f.type = at_offset<int32_t>(types, p::type_switch_offset);
    f.gl_count = at_offset<uint8_t>(gl, p::gl_count_offset);
    // The definition's category (only to keep linear track extensions out of the structure); without it, type 9
    // parts aren't counted as structure.
    f.category = int32_t(game_field("definition", 0x2a8));
    if (!f.category) swlog("x-ray: the definition's category is unknown; windows, railings and stairs stay in hide blocks");
    const bool fields_ok = f.submesh_ring > 0 && f.submesh_ring % 8 == 0 && vertices0 == 0x10 &&
                           vertices1 == vertices0 + 0x18 && f.indices[0] == vertices0 + 3 * 0x18 &&
                           f.indices[1] == f.indices[0] + 0x18 && f.indices[2] + 4 <= f.submesh_size &&
                           f.slots[1] == 0x10 && f.definition > 0 && f.definition % 8 == 0 && f.type > 0 &&
                           f.type < 0x10000 && f.type % 4 == 0 && f.gl_count > 0 && f.gl_count % 4 == 0 &&
                           f.vertex_size == 0x1c && release_ok;
    if (!fields_ok) {
        swlog("x-ray: fields ring +%#x, indices +%#x/+%#x/+%#x, vertices +%#x/+%#x, slots +%#x, definition +%#x, type "
              "+%#x, gl count +%#x", f.submesh_ring, f.indices[0], f.indices[1], f.indices[2], vertices0, vertices1,
              f.slots[1], f.definition, f.type, f.gl_count);
        return unavailable(kDiffers);
    }
    // Hooks pass everything on unchanged until `enabled` is set; one that went in stays (and passes on) if a later
    // one fails.
    if (!install_draw(loop, select_parts, logic_items)) return unavailable("could not hook the editor's vehicle drawing");
    if (!install_spans(build, build + p::build_parts_at + p::build_parts_hook, build + p::build_loop_at + p::build_loop_hook,
                       upload, release, vehicle_build, vehicle_reset, rebuild, cull, surface_next + p::surface_next_hook,
                       release_one))
        return unavailable("could not hook the vehicle mesh build");
    enabled = true;
    swlog("x-ray: on (submesh ring +%#x, index counts +%#x/+%#x/+%#x, resource slots +%#x/+%#x/+%#x, definition +%#x, "
          "component type +%#x, GL index count +%#x)", f.submesh_ring, f.indices[0], f.indices[1],
          f.indices[2], f.slots[0], f.slots[1], f.slots[2], f.definition, f.type, f.gl_count);
    qol::status(qol::xray, "on");
    return true;
}

bool available() { return enabled.load(std::memory_order_relaxed); }

bool hidden(uintptr_t part) { return part_hidden(part); }

void show(Mode mode, std::vector<uintptr_t> parts) {
    std::sort(parts.begin(), parts.end());
    parts.erase(std::unique(parts.begin(), parts.end()), parts.end());
    try {
        set_filter(mode, std::move(parts));
    } catch (...) {
        set_filter(Mode::off, {});
    }
}

void flash(std::vector<uintptr_t> parts) {
    if (!available()) return;
    std::sort(parts.begin(), parts.end());
    parts.erase(std::unique(parts.begin(), parts.end()), parts.end());
    try {
        set_flash(std::move(parts));
    } catch (...) {
        set_flash({});
    }
}

void show_box(bool on, std::vector<uintptr_t> inside) {
    std::sort(inside.begin(), inside.end());
    inside.erase(std::unique(inside.begin(), inside.end()), inside.end());
    try {
        set_box(on, std::move(inside));
    } catch (...) {
        set_box(false, {});
    }
}
} // namespace xray

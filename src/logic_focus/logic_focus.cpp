// Logic Focus. In the vehicle editor's logic view the game draws the hovered node, its links and the nodes at their
// other ends highlighted, after everything else; every other node and link is drawn in its type colour. While a node
// is hovered (for a moment, and no link is being dragged) those others fade to a set opacity: mid-hooks scale the
// alpha of the colour each of them is drawn with (native_patterns.h). Node size: the editor's node radii, which its
// hover test uses as well, are scaled once per editor. After the same delay the hovered node and the nodes linked to
// it grow, at the fade's pace, and shrink back the same way (their drawn radius only).
// Part Search (set_search, search_view.h): while a search is active the matching nodes are sent to the game's own
// highlight pass and grown, the links between them drawn white, and everything else faded the same way.
#include "logic_focus.h"
#include "fade.h"
#include "native_patterns.h"
#include "search_hook.h"
#include "search_view.h"
#include "qol_status.h"

#include "live_settings.h"
#include "log.h"
#include "native_patch.h"
#include "resolve.h"
#include "sdk_v2.hpp"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace logic_focus {
namespace {
using Ptr = uintptr_t;
using Registers = swml4::patch::Registers;

// Read out of the matched windows at install.
struct Fields {
    int32_t hovered = 0, drag = 0;            // editor: hovered node, node a link is being dragged from (0: none)
    int32_t hovered_body = 0, hovered_voxel[3] = {}; // editor: the hovered node's body and voxel
    int32_t radius[3] = {};                   // editor: node radii
    int32_t node_x = 0, node_y = 0, node_z = 0, node = 0, body = 0;
    int32_t node_radius = 0;
    int32_t ring_colour = 0, fill_colour = 0;
    int32_t node_near = 0, node_far = 0;
    int32_t link_from = 0, link_to = 0, link_colour = 0, link_near = 0, link_far = 0;
    int32_t camera[3] = {};                   // camera argument: position (doubles)
    int32_t part = 0;
} fields;

constexpr uint64_t kDelayUs = 100000; // hovered this long before the others start to fade

bool focus_on = false;
float size_factor = 1, hover_factor = 1;
FadeConfig config, search_config;
// The settings a player can change while the game runs: read on the game's thread, taken over by the drawing one before it
// draws a node or a link (the four above are the drawing thread's).
std::atomic<uint32_t> wanted{0}; // packed(); 0: nothing read yet
uint32_t taken = 0;
bool can_focus = false, can_size = false, can_grow = false; // the hooks each one needs are in
uint32_t packed(const Settings& s) {
    return 1u << 31 | uint32_t(s.focus) << 30 | uint32_t(std::clamp(s.opacity_percent, 0, 100)) << 16 |
           uint32_t(std::clamp(s.size_percent, 50, 150)) << 8 | uint32_t(std::clamp(s.hover_size_percent, 100, 200));
}
void take_settings() {
    const uint32_t now = wanted.load(std::memory_order_relaxed);
    if (now == taken) return;
    taken = now;
    config.dim = float(now >> 16 & 0x7f) / 100.f;
    search_config = config;
    search_config.dim = search::search_dim(config.dim);
    focus_on = can_focus && (now >> 30 & 1) && config.dim < 1;
    size_factor = can_size ? float(now >> 8 & 0xff) / 100.f : 1.f;
    hover_factor = can_grow ? float(now & 0xff) / 100.f : 1.f;
}
uint64_t hover_since_us = 0; // 0: nothing hovered
FadeTable links, nodes;
float fill_alpha = 1; // set by the ring draw for the fill drawn right after it

bool read_raw(void* out, Ptr from, size_t size) {
    if (!from) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(from), size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool write_raw(Ptr to, const void* from, size_t size) {
    if (!to) return false;
    __try { std::memcpy(reinterpret_cast<void*>(to), from, size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool rd(Ptr at, T& out) { return read_raw(&out, at, sizeof(T)); }

uint64_t now_us() {
    static const double ticks_per_us = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return double(f.QuadPart) / 1e6; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return uint64_t(double(t.QuadPart) / ticks_per_us);
}

// Moving straight from one node to another keeps the others faded; the delay only applies when hovering starts.
bool hover_active(Ptr editor, uint64_t now) {
    Ptr hovered = 0, drag = 0;
    if (!rd(editor + fields.hovered, hovered) || !hovered || !rd(editor + fields.drag, drag) || drag) {
        hover_since_us = 0;
        return false;
    }
    if (!hover_since_us) hover_since_us = now;
    return now - hover_since_us >= kDelayUs;
}

// ---- Part Search ---------------------------------------------------------------------------------------------------
// Set by set_search() once all of its hooks are in; until then (and while no search is active) nothing below changes
// what is drawn.
SearchHooks search_hooks;
bool search_ready = false;
search::MatchedVoxels matched_voxels;

bool searching() { return search_ready && search_hooks.active(); }

// The node being drawn, as the group hook (which every drawn node passes first) found it; read by the size and
// colour hooks that follow for the same node.
struct Current {
    bool searching = false;
    search::NodeLook look;
} current;

// A link: its ends, from the link_hover registers; read by link_type_hook and link_hook further on in the same
// iteration.
struct CurrentLink {
    bool searching = false;
    bool matched = false;
    bool hidden = false; // an end is a node of a hidden part
} current_link;

// ---- hidden parts --------------------------------------------------------------------------------------------------
// Set by set_hidden() once all of its hooks are in. A node of a hidden part gets the type the logic view skips (in the
// draw and in the hover test, so it can't be hovered, dragged from or linked to); a link with such a node at an end
// likewise. Links carry only their ends' voxels: the node pass collects the hidden nodes' voxels, and the next frame's
// link pass (links are drawn first) leaves out the links touching one.
bool (*part_hidden)(uintptr_t) = nullptr;
bool hidden_ready = false;
search::MatchedVoxels hidden_voxels; // version 0: published per frame only

bool hidden(Ptr part) { return hidden_ready && part && part_hidden(part); }

void node_type_hook(Registers& r) {
    if (!hidden_ready) return;
    Ptr part = 0;
    if (!rd(r.rbp + fields.part, part) || !hidden(part)) {
        hidden_voxels.node(0, {}, false);
        return;
    }
    int32_t origin[3], rotation[9], position[3];
    if (read_raw(origin, part + patterns::part_origin, sizeof origin) &&
        read_raw(rotation, part + patterns::part_rotation, sizeof rotation) &&
        read_raw(position, r.r14 + patterns::record_position, sizeof position))
        hidden_voxels.node(0, search::node_voxel(origin, rotation, position), true);
    r.rcx = patterns::skip_type;
}

void hover_type_hook(Registers& r) {
    if (!hidden(r.r15)) return;
    r.r11 = r.rcx = patterns::skip_type;
}

void link_type_hook(Registers& r) {
    if (!current_link.hidden) return;
    r.r14 = r.rcx = patterns::skip_type;
}

void group_hook(Registers& r) {
    current = Current{};
    if (!searching()) return;
    int32_t x = 0, y = 0, z = 0;
    Ptr part = 0, record = 0, drag = 0;
    if (!rd(r.rbp + fields.node_x, x) || !rd(r.rbp + fields.node_y, y) || !rd(r.rbp + fields.node_z, z) ||
        !rd(r.rbp + fields.part, part) || !rd(r.rbp + fields.node, record) || !part || !record ||
        !rd(r.r15 + fields.drag, drag))
        return;
    const bool matched = search_hooks.node_matches(part, record) || search_hooks.part_matches(part);
    const bool group = (r.r10 & 0xff) != 0;
    current.searching = true;
    matched_voxels.node(search_hooks.version(), {x, y, z}, matched);
    const bool lit = matched || matched_voxels.lit_end({x, y, z}); // a match, or wired to one
    current.look = search::node_look(true, lit, group, drag != 0, hover_active(r.r15, now_us()), focus_on);
    if (current.look.queue && !group) r.r10 = (r.r10 & ~uint64_t(0xff)) | 1;
}

void ends_hook(Registers& r) {
    current_link = CurrentLink{};
    const search::Voxel from{int32_t(r.rax), int32_t(r.rcx), int32_t(r.rdx)},
        to{int32_t(r.r9), int32_t(r.r10), int32_t(r.r11)};
    if (hidden_ready) {
        hidden_voxels.link_pass(0);
        current_link.hidden = hidden_voxels.touches(from, to);
    }
    if (!searching()) return;
    matched_voxels.link_pass(search_hooks.version());
    current_link.searching = true;
    current_link.matched = matched_voxels.lit_link(from, to);
}

// ---- node size -----------------------------------------------------------------------------------------------------
struct Radii { Ptr editor = 0; float written[3] = {}, own[3] = {}; float factor = 1; } radii; // own: the game's

// Scales a radius the game (re)set; leaves the ones already scaled. Runs on every node frame, so a new editor or a
// reset value is picked up right away, and so is another size from the settings.
void apply_size(Ptr editor) {
    if (size_factor == 1 && (radii.editor != editor || radii.factor == 1)) return;
    if (radii.editor != editor) radii = Radii{editor}, radii.factor = size_factor;
    const bool again = radii.factor != size_factor;
    radii.factor = size_factor;
    for (int i = 0; i < 3; ++i) {
        float value = 0;
        if (!rd(editor + fields.radius[i], value)) continue;
        if (value == radii.written[i]) {
            if (!again) continue;
            value = radii.own[i];
        }
        if (!std::isfinite(value) || value <= 0 || value > 1) continue; // not a node radius
        radii.own[i] = value;
        radii.written[i] = value * size_factor;
        write_raw(editor + fields.radius[i], &radii.written[i], sizeof(float));
    }
}

// ---- colour hooks --------------------------------------------------------------------------------------------------
struct Vec { double x, y, z; };
double distance(const Vec& a, const Vec& b) {
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}
bool camera_of(Ptr camera, Vec& out) {
    return rd(camera + fields.camera[0], out.x) && rd(camera + fields.camera[1], out.y) &&
           rd(camera + fields.camera[2], out.z);
}
void set_alpha(Ptr at, float alpha) {
    uint8_t byte = alpha_byte(alpha);
    write_raw(at + 3, &byte, 1); // RGBA bytes
}

// A link about to be drawn in its type colour, its arguments on the stack. The shader fades it along its length; one
// alpha replaces that, so it gets the fade's average along the line. A link between two search matches is drawn
// white instead (its alpha left to the shader's distance fade).
void link_hook(Registers& r) {
    take_settings();
    const bool search_on = current_link.searching;
    if (!focus_on && !search_on) return;
    uint32_t entry[patterns::link_color_entry_size / 4];
    if (!read_raw(entry, r.rsi, sizeof entry)) return;
    uint64_t key = 0x4c494e4b;
    for (uint32_t v : entry) key = mix(key, v);
    const uint64_t now = now_us();
    const auto look = search::link_look(search_on, current_link.matched, hover_active(r.r15, now), focus_on);
    const Ptr stack = reinterpret_cast<Ptr>(&r) + sizeof(Registers);
    if (look.white) {
        const uint8_t white[3] = {0xff, 0xff, 0xff};
        write_raw(stack + fields.link_colour, white, sizeof white); // RGB, alpha kept
    }
    const float opacity = links.opacity(key, now, look.dim, search_on ? search_config : config);
    if (opacity >= 1) return;
    Ptr from = 0, to = 0;
    Vec a{}, b{}, offset{}, camera{};
    float near_distance = 0, far_distance = 0;
    if (!rd(stack + fields.link_from, from) || !rd(stack + fields.link_to, to) || !rd(from, a) || !rd(to, b) ||
        !rd(r.r9, offset) || !camera_of(r.r8, camera) || !rd(stack + fields.link_near, near_distance) ||
        !rd(stack + fields.link_far, far_distance))
        return;
    float sum = 0;
    constexpr int kSamples = 9;
    for (int i = 0; i < kSamples; ++i) {
        const double t = double(i) / (kSamples - 1);
        const Vec p{a.x + (b.x - a.x) * t + offset.x, a.y + (b.y - a.y) * t + offset.y, a.z + (b.z - a.z) * t + offset.z};
        sum += distance_alpha(distance(p, camera), near_distance, far_distance);
    }
    set_alpha(stack + fields.link_colour, sum / kSamples * opacity);
}

// A node's ring, drawn in its darker type colour; the fill follows at fill_hook, at the same alpha.
void ring_hook(Registers& r) {
    fill_alpha = 1;
    take_settings();
    apply_size(r.r15);
    const bool search_on = current.searching;
    if (!focus_on && !search_on) return;
    int32_t x = 0, y = 0, z = 0;
    Ptr node = 0;
    if (!rd(r.rbp + fields.node_x, x) || !rd(r.rbp + fields.node_y, y) || !rd(r.rbp + fields.node_z, z) ||
        !rd(r.rbp + fields.node, node))
        return;
    const uint64_t key = mix(mix(mix(mix(0x4e4f4445, uint32_t(x)), uint32_t(y)), uint32_t(z)), node);
    const uint64_t now = now_us();
    // A search match drawn here (a link is being dragged) stays unfaded; every other node fades while searching.
    const bool dim = search_on ? current.look.dim : hover_active(r.r15, now);
    const float opacity = nodes.opacity(key, now, dim, search_on ? search_config : config);
    if (opacity >= 1) return;
    const Ptr stack = reinterpret_cast<Ptr>(&r) + sizeof(Registers);
    Vec centre{}, camera{};
    float near_distance = 0, far_distance = 0;
    if (!rd(r.rax + 0x60, centre) || !camera_of(r.r8, camera) || !rd(stack + fields.node_near, near_distance) ||
        !rd(stack + fields.node_far, far_distance))
        return;
    // Both draws at the node's own distance alpha cover its fill area this much; faded, `opacity` of that.
    const float natural = coverage(distance_alpha(distance(centre, camera), near_distance, far_distance));
    fill_alpha = layer_alpha(natural * opacity);
    set_alpha(stack + fields.ring_colour, fill_alpha);
}

void fill_hook(Registers& r) {
    if (fill_alpha >= 1) return;
    set_alpha(r.rbp + fields.fill_colour, fill_alpha);
    fill_alpha = 1;
}

// ---- hovered group size --------------------------------------------------------------------------------------------
// Every node passes one of two places each frame with its radius in the frame, before anything is drawn from it:
// queued for the highlight pass (the hovered node and the nodes linked to it, search matches) or about to be drawn
// in its own colour. While searching, the matches grow as well.
GrowTable sizes;

void resize(Registers& r, bool queued) {
    take_settings();
    int32_t x = 0, y = 0, z = 0;
    Ptr node = 0;
    float radius = 0;
    const Ptr at = r.rbp + fields.node_radius;
    if (!rd(r.rbp + fields.node_x, x) || !rd(r.rbp + fields.node_y, y) || !rd(r.rbp + fields.node_z, z) ||
        !rd(r.rbp + fields.node, node) || !rd(at, radius) || !std::isfinite(radius) || radius <= 0 || radius > 1)
        return;
    const uint64_t key = mix(mix(mix(mix(0x4e4f4445, uint32_t(x)), uint32_t(y)), uint32_t(z)), node);
    const uint64_t now = now_us();
    const bool grow = current.searching ? current.look.grow : queued && hover_active(r.r15, now);
    const float target = grow ? hover_factor : 1.f;
    const float scale = sizes.scale(key, now, target, hover_factor, config);
    if (scale == 1) return;
    radius *= scale;
    write_raw(at, &radius, sizeof radius);
}
void queue_hook(Registers& r) { resize(r, true); }
void normal_hook(Registers& r) { resize(r, false); }

// ---- install -------------------------------------------------------------------------------------------------------
Ptr find(const char* name, const char* pattern) {
    const Ptr at = native_find_pattern(pattern);
    if (!at) swlog("logic focus: game code \"%s\" not found (game updated?)", name);
    return at;
}
template <class T> T at_offset(Ptr window, int offset) {
    T v{};
    rd(window + Ptr(offset), v);
    return v;
}
bool sane_editor_field(int32_t v) { return v > 0 && v < 0x100000; }
bool sane_frame_field(int32_t v) { return v > -0x10000 && v < 0x10000; }

// The matched windows, found once for install() and set_search().
struct Sites {
    Ptr link_hover = 0, link_color = 0, node_size = 0, node_small = 0, node_hover = 0, node_draw = 0, node_queue = 0,
        shader_camera = 0;
} sites;
int resolved = 0; // 0: not tried, 1: found and consistent, -1: not

bool resolve() {
    if (resolved) return resolved > 0;
    resolved = -1;
    namespace p = patterns;
    Sites s;
    s.link_hover = find("link_hover", p::link_hover);
    s.link_color = find("link_color", p::link_color);
    s.node_size = find("node_size", p::node_size);
    s.node_small = find("node_small", p::node_small);
    s.node_hover = find("node_hover", p::node_hover);
    s.node_draw = find("node_draw", p::node_draw);
    s.node_queue = find("node_queue", p::node_queue);
    s.shader_camera = find("shader_camera", p::shader_camera);
    if (!s.link_hover || !s.link_color || !s.node_size || !s.node_small || !s.node_hover || !s.node_draw ||
        !s.node_queue || !s.shader_camera || s.node_queue != s.node_hover + p::node_hover_length)
        return false;
    fields.hovered = at_offset<int32_t>(s.link_hover, p::link_hover_hovered);
    fields.drag = at_offset<int32_t>(s.node_hover, p::node_hover_drag);
    fields.hovered_body = at_offset<int32_t>(s.node_hover, p::node_hover_hovered_body);
    fields.hovered_voxel[0] = at_offset<int32_t>(s.node_hover, p::node_hover_hovered_x);
    fields.hovered_voxel[1] = at_offset<int32_t>(s.node_hover, p::node_hover_hovered_y);
    fields.hovered_voxel[2] = at_offset<int32_t>(s.node_hover, p::node_hover_hovered_z);
    fields.radius[0] = at_offset<int32_t>(s.node_size, p::node_size_a);
    fields.radius[1] = at_offset<int32_t>(s.node_size, p::node_size_b);
    fields.radius[2] = at_offset<int32_t>(s.node_small, p::node_small_size);
    fields.node_x = at_offset<int32_t>(s.node_hover, p::node_hover_x);
    fields.node_y = at_offset<int32_t>(s.node_hover, p::node_hover_y);
    fields.node_z = at_offset<int32_t>(s.node_hover, p::node_hover_z);
    fields.node = at_offset<int32_t>(s.node_hover, p::node_hover_node);
    fields.body = at_offset<int32_t>(s.node_hover, p::node_hover_body);
    fields.node_radius = at_offset<int8_t>(s.node_size, p::node_size_radius);
    fields.ring_colour = at_offset<int8_t>(s.node_draw, p::node_ring_colour);
    fields.fill_colour = at_offset<int8_t>(s.node_draw, p::node_fill_colour);
    fields.node_near = at_offset<int8_t>(s.node_draw, p::node_near);
    fields.node_far = at_offset<int8_t>(s.node_draw, p::node_far);
    fields.link_from = at_offset<int8_t>(s.link_color, p::link_color_from);
    fields.link_to = at_offset<int8_t>(s.link_color, p::link_color_to);
    fields.link_colour = at_offset<int8_t>(s.link_color, p::link_color_colour);
    fields.link_near = at_offset<int8_t>(s.link_color, p::link_color_near);
    fields.link_far = at_offset<int8_t>(s.link_color, p::link_color_far);
    fields.camera[0] = at_offset<int8_t>(s.shader_camera, p::shader_camera_x);
    fields.camera[1] = at_offset<int8_t>(s.shader_camera, p::shader_camera_y);
    fields.camera[2] = at_offset<int8_t>(s.shader_camera, p::shader_camera_z);
    for (int32_t v : {fields.node_near, fields.node_far, fields.link_from, fields.link_to, fields.link_colour,
                      fields.link_near, fields.link_far, fields.camera[0]})
        if (v <= 0) return false;
    if (fields.camera[1] != fields.camera[0] + 8 || fields.camera[2] != fields.camera[0] + 16) return false;
    // The editor fields, read from three windows, must keep their layout: the hovered node, its voxel right after it,
    // its body and the drag start further on; the three node radii side by side.
    bool consistent = fields.hovered_voxel[0] == at_offset<int32_t>(s.link_hover, p::link_hover_x) &&
                      fields.hovered_voxel[1] == at_offset<int32_t>(s.link_hover, p::link_hover_y) &&
                      fields.hovered_voxel[2] == at_offset<int32_t>(s.link_hover, p::link_hover_z) &&
                      fields.hovered_voxel[0] == fields.hovered + 8 && fields.hovered_voxel[1] == fields.hovered + 12 &&
                      fields.hovered_voxel[2] == fields.hovered + 16 && fields.hovered_body == fields.hovered + 0x18 &&
                      fields.drag == fields.hovered + 0x20 && fields.radius[1] == fields.radius[0] + 4 &&
                      fields.radius[2] == fields.radius[0] + 8;
    consistent = consistent && fields.hovered == at_offset<int32_t>(s.node_hover, p::node_hover_hovered) &&
                      fields.node_radius == at_offset<int8_t>(s.node_small, p::node_small_radius) &&
                      fields.radius[0] == at_offset<int32_t>(s.node_size, p::node_size_c) && fields.ring_colour > 0;
    for (int32_t v : {fields.hovered, fields.drag, fields.hovered_body, fields.hovered_voxel[0], fields.hovered_voxel[1],
                      fields.hovered_voxel[2], fields.radius[0], fields.radius[1], fields.radius[2]})
        consistent = consistent && sane_editor_field(v);
    for (int32_t v : {fields.node_x, fields.node_y, fields.node_z, fields.node, fields.body, fields.node_radius})
        consistent = consistent && sane_frame_field(v);
    if (!consistent) return false;
    sites = s;
    resolved = 1;
    return true;
}

// Each hook goes in once, whichever of install() and set_search() needs it first.
struct Installed {
    bool ring = false, fill = false, link = false, normal = false, queue = false, group = false, ends = false;
    bool link_type = false, hover_type = false, node_type = false;
} in;
using swml4::patch::Handler;
bool hook_once(bool& done, Ptr at, const unsigned char* expected, size_t size, Handler handler) {
    if (!done) done = swml4::patch::mid_hook(reinterpret_cast<uint8_t*>(at), expected, size, handler);
    return done;
}
bool hook_ring() {
    return hook_once(in.ring, sites.node_draw + patterns::node_ring_hook, patterns::node_draw_expected,
                     sizeof patterns::node_draw_expected, &ring_hook);
}
bool hook_fades() {
    namespace p = patterns;
    return hook_once(in.fill, sites.node_draw + p::node_fill_hook, p::node_draw_expected, sizeof p::node_draw_expected,
                     &fill_hook) &&
           hook_once(in.link, sites.link_color + p::link_color_hook, p::link_color_expected,
                     sizeof p::link_color_expected, &link_hook);
}
} // namespace

Settings settings() {
    Settings s;
    s.focus = swml2::boolean(L"general", L"logic_focus", s.focus);
    s.opacity_percent = int(swml2::integer(L"general", L"logic_focus_opacity", s.opacity_percent, 0, 100));
    s.size_percent = int(swml2::integer(L"general", L"logic_node_size", s.size_percent, 50, 150));
    s.hover_size_percent = int(swml2::integer(L"general", L"logic_hover_size", s.hover_size_percent, 100, 200));
    return s;
}
namespace {
void read_live() {
    const Settings s = settings();
    if (wanted.exchange(packed(s)) != packed(s))
        swlog("logic focus: hover focus %s at %d%%, node size %d%%, hovered node %d%% now (settings)", s.focus ? "on" : "off",
              s.opacity_percent, s.size_percent, s.hover_size_percent);
}
}

bool install(const Settings& s) {
    wanted = packed(s); // take_settings() below, once it is known which hooks are in
    auto unavailable = [](const char* why) {
        swlog("logic focus: off, %s", why);
        qol::status(qol::logic_focus, "unavailable: %s", why);
        return false;
    };
    if (!resolve()) return unavailable("the game's logic view code differs from the supported version");

    namespace p = patterns;
    // The ring hook also keeps the node size; the fill and link hooks only fade.
    if (!hook_ring()) return unavailable("could not patch the logic view");
    can_size = true;
    can_focus = hook_fades(); // a hook in place can't be taken out: the ring hook keeps the size and stops fading
    if (!can_focus) swlog("logic focus: could not patch the link or node fill colour; hover focus is off");
    can_grow = hook_once(in.normal, sites.node_small + p::node_small_hook, p::node_small_expected,
                         sizeof p::node_small_expected, &normal_hook) &&
               hook_once(in.queue, sites.node_queue + p::node_queue_hook, p::node_queue_expected,
                         sizeof p::node_queue_expected, &queue_hook);
    // with only the normal hook in, every node just stays at scale 1
    if (!can_grow) swlog("logic focus: could not patch the node radius; hovered nodes keep their size");
    take_settings();
    settings_follow(&read_live);
    swlog("logic focus: on (hover focus %s at %d%% after %d ms, node size %d%%, hovered node %d%%)",
          focus_on ? "on" : "off", int(std::lround(config.dim * 100)), int(kDelayUs / 1000),
          int(std::lround(size_factor * 100)), int(std::lround(hover_factor * 100)));
    qol::status(qol::logic_focus, "on");
    return true;
}

namespace {
constexpr const char* kDiffers = "the game's logic view code differs from the supported version";

// The node pass's part slot (node_part), found once for set_search() and set_hidden().
Ptr node_part_site = 0;
int part_resolved = 0; // 0: not tried, 1: found and consistent, -1: not
bool resolve_part() {
    if (part_resolved) return part_resolved > 0;
    part_resolved = -1;
    if (!resolve()) return false;
    namespace p = patterns;
    const Ptr node_part = find("node_part", p::node_part);
    // One draw function: the link pass, then each part's node list, then the node hover test.
    if (!node_part || !(sites.link_hover < node_part && node_part < sites.node_hover) ||
        sites.node_hover - node_part > 0x4000)
        return false;
    const int32_t part = at_offset<int32_t>(node_part, p::node_part_part);
    if (at_offset<int32_t>(node_part, p::node_part_node) != fields.node || !sane_frame_field(part) ||
        part == fields.node || part == fields.body)
        return false;
    fields.part = part;
    node_part_site = node_part;
    part_resolved = 1;
    return true;
}

bool hook_ends() {
    if (in.ends) return true; // shared by set_hidden() and set_search(): the second caller would read our own jump
    namespace p = patterns;
    unsigned char expected[p::link_ends_size];
    if (!read_raw(expected, sites.link_hover + p::link_ends_hook, sizeof expected) || expected[0] != 0x4D ||
        expected[1] != 0x8B || expected[2] != 0x87)
        return false;
    return hook_once(in.ends, sites.link_hover + p::link_ends_hook, expected, sizeof expected, &ends_hook);
}
} // namespace

// Part Search's highlight needs Logic Focus's windows and two more places: the part slot of the node pass and the
// link pass's end comparison. It works with Logic Focus off in its settings (its node size, hover fade and hover
// size then stay off); call after install(), at setup.
void set_search(const SearchHooks& hooks) {
    search_ready = false;
    search_hooks = hooks;
    matched_voxels.clear();
    if (!hooks.node_matches || !hooks.part_matches || !hooks.active || !hooks.version) return;
    auto off = [](const char* why) { swlog("logic focus: Part Search highlight off, %s", why); };
    namespace p = patterns;
    if (!resolve_part() ||
        std::memcmp(reinterpret_cast<const void*>(sites.node_queue + p::node_group_test), p::node_group_test_bytes,
                    sizeof p::node_group_test_bytes) != 0)
        return off(kDiffers);
    const char* failed = !hook_ring() ? "node ring" : !hook_fades() ? "fades" : !hook_ends() ? "link ends"
        : !hook_once(in.group, sites.node_queue + p::node_group_hook, p::node_group_expected,
                     sizeof p::node_group_expected, &group_hook) ? "node group" : nullptr;
    if (failed) { // the hooks already in do nothing until search_ready
        unsigned char now[5]{};
        read_raw(now, sites.node_queue + p::node_group_hook, sizeof now);
        char why[160];
        std::snprintf(why, sizeof why, "could not patch the logic view (%s; group site holds %02x %02x %02x %02x %02x)",
                      failed, now[0], now[1], now[2], now[3], now[4]);
        return off(why);
    }
    search_ready = true;
    swlog("logic focus: Part Search highlight on (others at %d%%, matches at %d%% size)",
          int(std::lround(search_config.dim * 100)), int(std::lround(hover_factor * 100)));
}

// Hidden parts need the node pass's record window (node_type, right after node_part), the link pass's type load
// (link_type, right after link_hover) and the node hover test's record loop (hover_part / hover_type). Any of them
// missing or changed: nothing is left out (the logic view draws and hovers every node, as the game does).
void set_hidden(bool (*hidden_fn)(uintptr_t)) {
    hidden_ready = false;
    part_hidden = hidden_fn;
    hidden_voxels.clear();
    if (!hidden_fn) return;
    auto off = [](const char* why) { swlog("logic focus: hidden parts stay in the logic view, %s", why); };
    if (!resolve_part()) return off(kDiffers);
    namespace p = patterns;
    const Ptr node_type = find("node_type", p::node_type), link_type = find("link_type", p::link_type);
    const Ptr hover_part = find("hover_part", p::hover_part), hover_type = find("hover_type", p::hover_type);
    if (!node_type || !link_type || !hover_part || !hover_type ||
        node_type != node_part_site + p::node_type_at_part || link_type != sites.link_hover + p::link_type_at_hover ||
        hover_type < hover_part + p::hover_type_min || hover_type > hover_part + p::hover_type_max ||
        at_offset<int32_t>(node_type, p::node_type_node) != fields.node ||
        at_offset<int32_t>(node_type, p::node_type_x) != fields.node_x ||
        at_offset<int32_t>(node_type, p::node_type_y) != fields.node_y ||
        at_offset<int32_t>(node_type, p::node_type_z) != fields.node_z)
        return off(kDiffers);
    unsigned char node_expected[p::node_type_size];
    if (!read_raw(node_expected, node_type + p::node_type_hook, sizeof node_expected)) return off(kDiffers);
    // All or none: the hooks already in do nothing until hidden_ready.
    if (!hook_ends() ||
        !hook_once(in.link_type, link_type + p::link_type_hook, p::link_type_expected, sizeof p::link_type_expected,
                   &link_type_hook) ||
        !hook_once(in.hover_type, hover_type + p::hover_type_hook, p::hover_type_expected,
                   sizeof p::hover_type_expected, &hover_type_hook) ||
        !hook_once(in.node_type, node_type + p::node_type_hook, node_expected, sizeof node_expected, &node_type_hook))
        return off("could not patch the logic view");
    hidden_ready = true;
    swlog("logic focus: nodes and links of hidden parts left out of the logic view");
}
} // namespace logic_focus

// Logic Focus. In the vehicle editor's logic view the game draws the hovered node, its links and the nodes at their
// other ends highlighted, after everything else; every other node and link is drawn in its type colour. While a node
// is hovered (for a moment, and no link is being dragged) those others fade to a set opacity: mid-hooks scale the
// alpha of the colour each of them is drawn with (native_patterns.h). Node size: the editor's node radii, which its
// hover test uses as well, are scaled once per editor. After the same delay the hovered node and the nodes linked to
// it grow, at the fade's pace, and shrink back the same way (their drawn radius only).
#include "logic_focus.h"
#include "fade.h"
#include "native_patterns.h"
#include "qol_status.h"

#include "log.h"
#include "native_patch.h"
#include "resolve.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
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
    int32_t node_x = 0, node_y = 0, node_z = 0, node = 0, body = 0; // node pass frame [rbp+]: the node being drawn
    int32_t node_radius = 0;                  // node pass frame [rbp+]: its radius
    int32_t ring_colour = 0, fill_colour = 0; // node pass: ring colour [rsp+], fill colour [rbp+]
    int32_t node_near = 0, node_far = 0;      // node pass: the shader's near / far distance [rsp+]
    int32_t link_from = 0, link_to = 0, link_colour = 0, link_near = 0, link_far = 0; // line draw arguments [rsp+]
    int32_t camera[3] = {};                   // camera argument: position (doubles)
} fields;

constexpr uint64_t kDelayUs = 100000; // hovered this long before the others start to fade

bool focus_on = false;
float size_factor = 1, hover_factor = 1;
FadeConfig config;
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

// ---- node size -----------------------------------------------------------------------------------------------------
struct Radii { Ptr editor = 0; float written[3] = {}; } radii;

// Scales a radius the game (re)set; leaves the ones already scaled. Runs on every node frame, so a new editor or a
// reset value is picked up right away.
void apply_size(Ptr editor) {
    if (size_factor == 1) return;
    if (radii.editor != editor) radii = Radii{editor};
    for (int i = 0; i < 3; ++i) {
        float value = 0;
        if (!rd(editor + fields.radius[i], value) || value == radii.written[i]) continue;
        if (!std::isfinite(value) || value <= 0 || value > 1) continue; // not a node radius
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
// alpha replaces that, so it gets the fade's average along the line.
void link_hook(Registers& r) {
    uint32_t entry[patterns::link_color_entry_size / 4];
    if (!read_raw(entry, r.rsi, sizeof entry)) return;
    uint64_t key = 0x4c494e4b;
    for (uint32_t v : entry) key = mix(key, v);
    const uint64_t now = now_us();
    const float opacity = links.opacity(key, now, hover_active(r.r15, now), config);
    if (opacity >= 1) return;
    const Ptr stack = reinterpret_cast<Ptr>(&r) + sizeof(Registers); // rsp at the patched instruction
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
    apply_size(r.r15);
    if (!focus_on) return;
    int32_t x = 0, y = 0, z = 0;
    Ptr node = 0;
    if (!rd(r.rbp + fields.node_x, x) || !rd(r.rbp + fields.node_y, y) || !rd(r.rbp + fields.node_z, z) ||
        !rd(r.rbp + fields.node, node))
        return;
    const uint64_t key = mix(mix(mix(mix(0x4e4f4445, uint32_t(x)), uint32_t(y)), uint32_t(z)), node);
    const uint64_t now = now_us();
    const float opacity = nodes.opacity(key, now, hover_active(r.r15, now), config);
    if (opacity >= 1) return;
    const Ptr stack = reinterpret_cast<Ptr>(&r) + sizeof(Registers); // rsp at the patched instruction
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
// queued for the highlight pass (the hovered node and the nodes linked to it) or about to be drawn in its own colour.
GrowTable sizes;

void resize(Registers& r, bool group) {
    int32_t x = 0, y = 0, z = 0;
    Ptr node = 0;
    float radius = 0;
    const Ptr at = r.rbp + fields.node_radius;
    if (!rd(r.rbp + fields.node_x, x) || !rd(r.rbp + fields.node_y, y) || !rd(r.rbp + fields.node_z, z) ||
        !rd(r.rbp + fields.node, node) || !rd(at, radius) || !std::isfinite(radius) || radius <= 0 || radius > 1)
        return;
    const uint64_t key = mix(mix(mix(mix(0x4e4f4445, uint32_t(x)), uint32_t(y)), uint32_t(z)), node);
    const uint64_t now = now_us();
    const float target = group && hover_active(r.r15, now) ? hover_factor : 1.f;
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
} // namespace

bool install(const Settings& s) {
    focus_on = s.focus;
    size_factor = float(std::clamp(s.size_percent, 50, 150)) / 100.f;
    hover_factor = float(std::clamp(s.hover_size_percent, 100, 200)) / 100.f;
    config.dim = float(std::clamp(s.opacity_percent, 0, 100)) / 100.f;
    if (config.dim >= 1) focus_on = false;
    if (!focus_on && size_factor == 1 && hover_factor == 1) {
        qol::status(qol::logic_focus, "disabled in settings");
        return false;
    }
    namespace p = patterns;
    const Ptr link_hover = find("link_hover", p::link_hover), link_color = find("link_color", p::link_color);
    const Ptr node_size = find("node_size", p::node_size), node_small = find("node_small", p::node_small);
    const Ptr node_hover = find("node_hover", p::node_hover), node_draw = find("node_draw", p::node_draw);
    const Ptr node_queue = find("node_queue", p::node_queue), shader_camera = find("shader_camera", p::shader_camera);
    auto unavailable = [](const char* why) {
        swlog("logic focus: off, %s", why);
        qol::status(qol::logic_focus, "unavailable: %s", why);
        return false;
    };
    if (!link_hover || !link_color || !node_size || !node_small || !node_hover || !node_draw || !node_queue || !shader_camera ||
        node_queue != node_hover + p::node_hover_length)
        return unavailable("the game's logic view code differs from the supported version");
    fields.hovered = at_offset<int32_t>(link_hover, p::link_hover_hovered);
    fields.drag = at_offset<int32_t>(node_hover, p::node_hover_drag);
    fields.hovered_body = at_offset<int32_t>(node_hover, p::node_hover_hovered_body);
    fields.hovered_voxel[0] = at_offset<int32_t>(node_hover, p::node_hover_hovered_x);
    fields.hovered_voxel[1] = at_offset<int32_t>(node_hover, p::node_hover_hovered_y);
    fields.hovered_voxel[2] = at_offset<int32_t>(node_hover, p::node_hover_hovered_z);
    fields.radius[0] = at_offset<int32_t>(node_size, p::node_size_a);
    fields.radius[1] = at_offset<int32_t>(node_size, p::node_size_b);
    fields.radius[2] = at_offset<int32_t>(node_small, p::node_small_size);
    fields.node_x = at_offset<int32_t>(node_hover, p::node_hover_x);
    fields.node_y = at_offset<int32_t>(node_hover, p::node_hover_y);
    fields.node_z = at_offset<int32_t>(node_hover, p::node_hover_z);
    fields.node = at_offset<int32_t>(node_hover, p::node_hover_node);
    fields.body = at_offset<int32_t>(node_hover, p::node_hover_body);
    fields.node_radius = at_offset<int8_t>(node_size, p::node_size_radius);
    fields.ring_colour = at_offset<int8_t>(node_draw, p::node_ring_colour);
    fields.fill_colour = at_offset<int8_t>(node_draw, p::node_fill_colour);
    fields.node_near = at_offset<int8_t>(node_draw, p::node_near);
    fields.node_far = at_offset<int8_t>(node_draw, p::node_far);
    fields.link_from = at_offset<int8_t>(link_color, p::link_color_from);
    fields.link_to = at_offset<int8_t>(link_color, p::link_color_to);
    fields.link_colour = at_offset<int8_t>(link_color, p::link_color_colour);
    fields.link_near = at_offset<int8_t>(link_color, p::link_color_near);
    fields.link_far = at_offset<int8_t>(link_color, p::link_color_far);
    fields.camera[0] = at_offset<int8_t>(shader_camera, p::shader_camera_x);
    fields.camera[1] = at_offset<int8_t>(shader_camera, p::shader_camera_y);
    fields.camera[2] = at_offset<int8_t>(shader_camera, p::shader_camera_z);
    for (int32_t v : {fields.node_near, fields.node_far, fields.link_from, fields.link_to, fields.link_colour,
                      fields.link_near, fields.link_far, fields.camera[0]})
        if (v <= 0) return unavailable("the game's logic view code differs from the supported version");
    if (fields.camera[1] != fields.camera[0] + 8 || fields.camera[2] != fields.camera[0] + 16)
        return unavailable("the game's logic view code differs from the supported version");
    // The editor fields, read from three windows, must keep their layout: the hovered node, its voxel right after it,
    // its body and the drag start further on; the three node radii side by side.
    bool consistent = fields.hovered_voxel[0] == at_offset<int32_t>(link_hover, p::link_hover_x) &&
                      fields.hovered_voxel[1] == at_offset<int32_t>(link_hover, p::link_hover_y) &&
                      fields.hovered_voxel[2] == at_offset<int32_t>(link_hover, p::link_hover_z) &&
                      fields.hovered_voxel[0] == fields.hovered + 8 && fields.hovered_voxel[1] == fields.hovered + 12 &&
                      fields.hovered_voxel[2] == fields.hovered + 16 && fields.hovered_body == fields.hovered + 0x18 &&
                      fields.drag == fields.hovered + 0x20 && fields.radius[1] == fields.radius[0] + 4 &&
                      fields.radius[2] == fields.radius[0] + 8;
    consistent = consistent && fields.hovered == at_offset<int32_t>(node_hover, p::node_hover_hovered) &&
                      fields.node_radius == at_offset<int8_t>(node_small, p::node_small_radius) &&
                      fields.radius[0] == at_offset<int32_t>(node_size, p::node_size_c) && fields.ring_colour > 0;
    for (int32_t v : {fields.hovered, fields.drag, fields.hovered_body, fields.hovered_voxel[0], fields.hovered_voxel[1],
                      fields.hovered_voxel[2], fields.radius[0], fields.radius[1], fields.radius[2]})
        consistent = consistent && sane_editor_field(v);
    for (int32_t v : {fields.node_x, fields.node_y, fields.node_z, fields.node, fields.body, fields.node_radius})
        consistent = consistent && sane_frame_field(v);
    if (!consistent) return unavailable("the game's logic view code differs from the supported version");

    using swml4::patch::mid_hook;
    auto* ring_at = reinterpret_cast<uint8_t*>(node_draw + p::node_ring_hook);
    auto* fill_at = reinterpret_cast<uint8_t*>(node_draw + p::node_fill_hook);
    auto* link_at = reinterpret_cast<uint8_t*>(link_color + p::link_color_hook);
    auto* queue_at = reinterpret_cast<uint8_t*>(node_queue + p::node_queue_hook);
    const size_t draw_size = sizeof p::node_draw_expected;
    // The ring hook also keeps the node size; the fill and link hooks only fade.
    if ((focus_on || size_factor != 1) && !mid_hook(ring_at, p::node_draw_expected, draw_size, &ring_hook))
        return unavailable("could not patch the logic view");
    if (focus_on && (!mid_hook(fill_at, p::node_draw_expected, draw_size, &fill_hook) ||
                     !mid_hook(link_at, p::link_color_expected, sizeof p::link_color_expected, &link_hook))) {
        focus_on = false; // a hook in place can't be taken out: the ring hook keeps the size and stops fading
        swlog("logic focus: could not patch the link or node fill colour; hover focus is off");
    }
    auto* normal_at = reinterpret_cast<uint8_t*>(node_small + p::node_small_hook);
    if (hover_factor != 1 &&
        (!mid_hook(normal_at, p::node_small_expected, sizeof p::node_small_expected, &normal_hook) ||
         !mid_hook(queue_at, p::node_queue_expected, sizeof p::node_queue_expected, &queue_hook))) {
        hover_factor = 1; // with only the normal hook in, every node just stays at scale 1
        swlog("logic focus: could not patch the node radius; hovered nodes keep their size");
    }
    swlog("logic focus: on (hover focus %s at %d%% after %d ms, node size %d%%, hovered node %d%%)",
          focus_on ? "on" : "off", int(std::lround(config.dim * 100)), int(kDelayUs / 1000),
          int(std::lround(size_factor * 100)), int(std::lround(hover_factor * 100)));
    qol::status(qol::logic_focus, "on");
    return true;
}
} // namespace logic_focus


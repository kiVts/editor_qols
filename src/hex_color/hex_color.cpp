#include "hex_color.h"
#include "hex_text.h"
#include "native_patterns.h"
#include "native_edit/native_edit.h"
#include "qol_status.h"

#include "hooks.h"
#include "log.h"
#include "native_ui_controls.h"
#include "resolve.h"
#include "sdk_v4.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace hex_color {
namespace {
using Ptr = uintptr_t;
using qol_edit::rd;
using qol_edit::rd_or;
struct Ring { Ptr data; uint32_t capacity, head, count; };
using Update = void (*)(Ptr panel, Ptr traversal, Ptr context);
using SliderGet = float (*)(Ptr slider);
using SliderSet = void (*)(Ptr slider, Ptr context, float value);

constexpr size_t kParent = 0x20, kChildren = 0x30; // UI element parent, composite children ring (as the core)
constexpr size_t kContextFocus = 0x190;   // UI context: element with keyboard focus (as settings_copy and the core)
constexpr size_t kSliderMin = 0x68, kSliderMax = 0x6c; // spelled out in the slider_get signature
constexpr uint32_t kLimit = 16;           // room for a pasted colour on top of the one shown
constexpr const char* kDigits = "0123456789abcdefABCDEF";
// The heading row is 0.7 wide, "CUSTOM COLORS" ends at about 0.29, a rule runs under it at -0.073.
constexpr float kBoxX = 0.33f, kBoxY = 0.0f, kBoxW = 0.17f, kBoxH = 0.06f;
constexpr uint32_t kTopLeft = 0;

struct Natives {
    SliderGet slider_get{};
    SliderSet slider_set{};
    Ptr slider_vtable = 0, column_vtable = 0;
    int32_t slider_at[3] = {};
} g;
Update original_update{};

// UI thread only (the panel update).
struct State {
    Ptr panel = 0, box = 0;       // the field, a child of the panel's column
    std::string raw;              // what the field holds: "#" and the digits
    std::string text;             // the digits
    std::optional<Rgb> shown;     // the colour the field was last set to show
    bool failed_logged = false;
} s;

bool children(Ptr composite, Ring& r) {
    return rd(composite + kChildren, r) && r.data && r.capacity && r.count <= r.capacity && r.count <= 4096;
}
Ptr child(const Ring& r, uint32_t i) { return rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8); }
Ptr first_child_of(Ptr composite, Ptr vtable) {
    Ring r{};
    if (!children(composite, r)) return 0;
    for (uint32_t i = 0; i < r.count; ++i)
        if (const Ptr c = child(r, i); c && rd_or<Ptr>(c) == vtable) return c;
    return 0;
}
bool has_child(Ptr composite, Ptr object) {
    Ring r{};
    if (!children(composite, r)) return false;
    for (uint32_t i = 0; i < r.count; ++i)
        if (child(r, i) == object) return true;
    return false;
}

bool sliders_of(Ptr panel, Ptr (&out)[3]) {
    for (int i = 0; i < 3; ++i) {
        float lo = -1, hi = -1;
        if (!rd(panel + g.slider_at[i], out[i]) || rd_or<Ptr>(out[i]) != g.slider_vtable || !rd(out[i] + kSliderMin, lo) ||
            !rd(out[i] + kSliderMax, hi) || lo != 0.f || hi != 255.f)
            return false;
    }
    return true;
}
uint8_t channel(float v) { return uint8_t(std::lround(std::fmin(255.f, std::fmax(0.f, v)))); }

bool focus_inside(Ptr box, Ptr context) {
    Ptr p = rd_or<Ptr>(context + kContextFocus);
    for (int depth = 0; p && depth < 6; ++depth) {
        if (p == box) return true;
        p = rd_or<Ptr>(p + kParent);
    }
    return false;
}

// ---- the field -----------------------------------------------------------------------------------------------------
bool read_text(std::string& out) { return qol_edit::read(s.box, out); }
// The field always starts with a "#" (put back if it's deleted or typed in front of).
void show(const std::string& digits, Ptr context) {
    const std::string raw = "#" + digits;
    if (qol_edit::set(s.box, context, raw)) {
        s.raw = raw;
        s.text = digits;
    }
}

Ptr make_box(Ptr column, Ptr context) {
    return qol_edit::make(column, context, kBoxX, kBoxY, kBoxW, kBoxH, kTopLeft, kDigits, kLimit);
}

void take(const Edit& e, Ptr context, std::optional<Rgb>& pending) {
    if (e.text) show(*e.text, context);
    if (e.apply) pending = s.shown = *e.apply;
}

void update_hook(Ptr panel, Ptr traversal, Ptr context) {
    original_update(panel, traversal, context);
    Ptr slider[3];
    const Ptr column = first_child_of(panel, g.column_vtable);
    if (!column || !sliders_of(panel, slider)) return;
    // A new panel, or the field was taken down with its column: build it (once per panel if that fails).
    if (panel != s.panel || (s.box && !has_child(column, s.box))) {
        s = State{.failed_logged = s.failed_logged};
        s.panel = panel;
        s.box = make_box(column, context);
        if (s.box && !qol_edit::content(s.box)) s.box = 0;
        if (!s.box && !s.failed_logged) swlog("hex colour: could not add the field to the Custom Colours panel");
        s.failed_logged |= !s.box;
    }
    if (!s.box) return;
    const Rgb now{channel(g.slider_get(slider[0])), channel(g.slider_get(slider[1])), channel(g.slider_get(slider[2]))};
    std::optional<Rgb> pending;
    std::string raw;
    if (read_text(raw) && raw != s.raw) { // typed, pasted or the "#" deleted
        const std::string digits = digits_only(raw);
        const Edit edit = edited(s.text, digits);
        const std::string final_digits = edit.text ? *edit.text : digits;
        s.raw = raw;
        s.text = digits;
        if ("#" + final_digits != raw) show(final_digits, context);
        if (edit.apply) pending = s.shown = *edit.apply;
    } else if (s.shown != now) { // moved by a slider, a picked colour or the eyedropper
        show(format(now), context);
        s.shown = now;
    } else if (!focus_inside(s.box, context)) {
        take(left(s.text, now), context, pending);
    }
    if (pending) {
        const uint8_t v[3] = {pending->r, pending->g, pending->b};
        for (int i = 0; i < 3; ++i) g.slider_set(slider[i], context, float(v[i]));
    }
}

// ---- install -------------------------------------------------------------------------------------------------------
Ptr find_function(const char* name, const char* pattern) {
    const Ptr at = qol_edit::find_quiet(pattern);
    if (!at) swlog("hex colour: game code \"%s\" not found (game updated?)", name);
    return at;
}
template <class T, size_t N> Ptr signature(const T (&table)[N], const char* name) {
    for (const auto& entry : table)
        if (!std::strcmp(entry.name, name)) return find_function(name, entry.pattern);
    return 0;
}

Ptr call_target(Ptr call) {
    int32_t rel = 0;
    return rd_or<uint8_t>(call) == 0xE8 && rd(call + 1, rel) ? call + 5 + Ptr(intptr_t(rel)) : 0;
}
bool unavailable(const char* fmt, int code = 0) {
    char why[160];
    std::snprintf(why, sizeof why, fmt, code);
    swlog("hex colour: off, %s", why);
    qol::status(qol::hex_color, "unavailable: %s", why);
    return false;
}
} // namespace

bool install() {
    namespace p = patterns;
    const Ptr update = find_function("panel_update", p::panel_update);
    const Ptr reads = find_function("editor_reads", p::editor_reads);
    const Ptr get = signature(kNativeControlSignatures, "slider_get");
    const Ptr table = native_find_vtable("paint_slider_toolshelf");
    g.slider_set = reinterpret_cast<SliderSet>(signature(kNativeControlSignatures, "slider_set"));
    const bool edit = qol_edit::resolve("hex colour");
    g.slider_vtable = native_find_vtable("c_ui_element_slider");
    g.column_vtable = native_find_vtable("c_ui_element_composite_ext");
    bool ok = update && reads && get && table && edit && g.slider_set && g.slider_vtable && g.column_vtable &&
              rd_or<Ptr>(table + p::panel_update_slot * 8) == update;
    for (int i = 0; ok && i < 3; ++i) {
        g.slider_at[i] = rd_or<int32_t>(reads + p::editor_reads_slider[i]);
        ok = g.slider_at[i] > 0 && g.slider_at[i] < 0x1000 && call_target(reads + p::editor_reads_call[i]) == get &&
             rd_or<uint8_t>(reads + p::editor_reads_byte[i]) == rd_or<uint8_t>(reads + p::editor_reads_byte[0]) + i;
    }
    if (!ok) return unavailable("the game's paint panel code differs from the supported version");
    g.slider_get = reinterpret_cast<SliderGet>(get);
    if (!hook_address(update, reinterpret_cast<void*>(&update_hook), reinterpret_cast<void**>(&original_update)))
        return unavailable("could not hook the paint panel");
    swlog("hex colour: on");
    qol::status(qol::hex_color, "on");
    return true;
}
} // namespace hex_color

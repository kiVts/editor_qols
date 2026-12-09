#include "hex_color.h"
#include "hex_text.h"
#include "native_patterns.h"
#include "qol_status.h"
#include "settings_copy/native_patterns.h"

#include "hooks.h"
#include "log.h"
#include "native_ui_controls.h"
#include "native_ui_signatures.h"
#include "resolve.h"
#include "sdk_v4.hpp"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace hex_color {
namespace {
using Ptr = uintptr_t;
struct GameString { char* data; uint32_t len, cap; };
struct Ring { Ptr data; uint32_t capacity, head, count; };
using Update = void (*)(Ptr panel, Ptr traversal, Ptr context);
using SliderGet = float (*)(Ptr slider);
using SliderSet = void (*)(Ptr slider, Ptr context, float value);
using GameNew = Ptr (*)(size_t);
using Reserve = void (*)(GameString*, uint32_t);
using EditCtor = Ptr (*)(Ptr self, float x, float y, float w, float h, uint32_t anchor, GameString* text, uint32_t action);
using EditSet = void (*)(Ptr self, Ptr context, GameString* text);
using EditFilter = void (*)(Ptr self, GameString* allowed);
using Attach = void (*)(Ptr parent, Ptr context, Ptr child);

constexpr size_t kParent = 0x20, kChildren = 0x30; // UI element parent, composite children ring (as the core)
constexpr size_t kContextFocus = 0x190;   // UI context: element with keyboard focus (as settings_copy and the core)
constexpr size_t kSliderMin = 0x68, kSliderMax = 0x6c; // spelled out in the slider_get signature
constexpr size_t kEditSize = 0x80;        // edit box object, as the core allocates it
constexpr size_t kEditContent = 0x78;     // spelled out in the edit_get signature
size_t content_text = 0, content_limit = 0; // the value string and the typed-character limit, read from the code
constexpr uint32_t kLimit = 16;           // room for a pasted colour on top of the one shown
constexpr const char* kDigits = "0123456789abcdefABCDEF";
// The heading row is 0.7 wide, "CUSTOM COLORS" ends at about 0.29, a rule runs under it at -0.073.
constexpr float kBoxX = 0.33f, kBoxY = 0.0f, kBoxW = 0.17f, kBoxH = 0.06f;
constexpr uint32_t kTopLeft = 0;

struct Natives {
    SliderGet slider_get{};
    SliderSet slider_set{};
    GameNew game_new{};
    Reserve reserve{};
    EditCtor edit_ctor{};
    EditSet edit_set{};
    EditFilter edit_filter{};
    Attach attach{};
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
GameString scratch{}; // reused for every string the game copies (filter, text); never freed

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
template <class T> T rd_or(Ptr at, T fallback = {}) { T v{}; return rd(at, v) ? v : fallback; }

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
GameString* game_string(const std::string& text) {
    const auto n = uint32_t(text.size());
    if (!scratch.data || scratch.cap < n + 1) {
        scratch = {};
        g.reserve(&scratch, n < 63 ? 64 : n + 1);
        if (!scratch.data || scratch.cap < n + 1) return nullptr;
    }
    std::memcpy(scratch.data, text.c_str(), n + 1);
    scratch.len = n;
    return &scratch;
}
bool read_text(std::string& out) {
    const Ptr content = rd_or<Ptr>(s.box + kEditContent);
    GameString t{};
    if (!content || !rd(content + content_text, t)) return false;
    if (!t.len) { out.clear(); return true; }
    if (!t.data || t.len > 4096 || t.len >= t.cap) return false;
    out.resize(t.len);
    return read_raw(out.data(), reinterpret_cast<Ptr>(t.data), t.len);
}
// The field always starts with a "#" (put back if it's deleted or typed in front of).
void show(const std::string& digits, Ptr context) {
    const std::string raw = "#" + digits;
    if (GameString* str = game_string(raw)) {
        g.edit_set(s.box, context, str);
        s.raw = raw;
        s.text = digits;
    }
}

Ptr make_box(Ptr column, Ptr context) {
    const Ptr box = g.game_new(kEditSize);
    if (!box) return 0;
    std::memset(reinterpret_cast<void*>(box), 0, kEditSize);
    GameString initial{}; // taken over by the constructor
    g.reserve(&initial, 8);
    if (!initial.data) return 0;
    initial.data[0] = 0;
    initial.len = 0;
    g.edit_ctor(box, kBoxX, kBoxY, kBoxW, kBoxH, kTopLeft, &initial, 0);
    g.attach(column, context, box);
    if (GameString* allowed = game_string(kDigits)) g.edit_filter(box, allowed);
    const Ptr content = rd_or<Ptr>(box + kEditContent);
    write_raw(content + content_limit, &kLimit, sizeof kLimit);
    return box;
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
        if (s.box && !rd_or<Ptr>(s.box + kEditContent)) s.box = 0;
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
// Another mod may have put a 5-byte jump on a function's entry: then the rest of it has to match.
Ptr find_quiet(const char* pattern) {
    if (const Ptr at = native_find_pattern(pattern)) return at;
    std::string rest(pattern);
    size_t cut = 0;
    for (int token = 0; token < 5 && cut != std::string::npos; ++token) cut = rest.find(' ', cut + 1);
    if (cut != std::string::npos) {
        rest = "?? ?? ?? ?? ??" + rest.substr(cut);
        if (const Ptr at = native_find_pattern(rest.c_str()); at && rd_or<uint8_t>(at) == 0xE9) return at;
    }
    return 0;
}
Ptr find_function(const char* name, const char* pattern) {
    const Ptr at = find_quiet(pattern);
    if (!at) swlog("hex colour: game code \"%s\" not found (game updated?)", name);
    return at;
}
template <class T, size_t N> Ptr signature(const T (&table)[N], const char* name) {
    for (const auto& entry : table)
        if (!std::strcmp(entry.name, name)) return find_function(name, entry.pattern);
    return 0;
}
Ptr shared(const char* name) {
    for (const auto& p : esc::patterns::all) // the first form that matches (a name can have two)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = native_find_pattern(p.bytes)) return at;
    for (const auto& p : esc::patterns::all)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = find_function(name, p.bytes)) return at;
    return 0;
}
// The edit box functions: every one of a family (the original, else Stormworks v1.15.28's) and the content's value
// string and limit from that family's edit_get (mov r64, [content + text]) and edit_insert (cmp r32, [content + limit]).
struct EditFamily { const NativeControlSignature* begin; const NativeControlSignature* end; uint32_t text_load, limit_compare; };
template <size_t N> EditFamily family(const NativeControlSignature (&t)[N], uint32_t text, uint32_t limit) {
    return {t, t + N, text, limit};
}
bool edit_functions() {
    for (const EditFamily& f : {family(kNativeControlSignatures, kEditTextLoad, kEditLimitCompare),
                                family(kNativeControlEdit1528, kEdit1528TextLoad, kEdit1528LimitCompare)}) {
        auto find = [&](const char* name) -> Ptr {
            for (auto* e = f.begin; e != f.end; ++e)
                if (!std::strcmp(e->name, name)) return find_quiet(e->pattern);
            return 0;
        };
        const Ptr ctor = find("edit_ctor"), set = find("edit_set"), filter = find("edit_filter"), get = find("edit_get"),
                  insert = find("edit_insert");
        if (!ctor || !set || !filter || !get || !insert)
            continue;
        const uint32_t text = rd_or<uint32_t>(get + f.text_load), limit = rd_or<uint32_t>(insert + f.limit_compare);
        if (text < 0x80 || text >= 0x400 || limit != text + 0x14) continue; // {data, length, capacity}, then the limit
        g.edit_ctor = reinterpret_cast<EditCtor>(ctor);
        g.edit_set = reinterpret_cast<EditSet>(set);
        g.edit_filter = reinterpret_cast<EditFilter>(filter);
        content_text = text, content_limit = limit;
        return true;
    }
    swlog("hex colour: game code \"edit box\" not found (game updated?)");
    return false;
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
    const bool edit = edit_functions();
    g.attach = reinterpret_cast<Attach>(signature(kNativeUiSignatures, "attach"));
    g.game_new = reinterpret_cast<GameNew>(shared("game_new"));
    g.reserve = reinterpret_cast<Reserve>(shared("string_reserve"));
    g.slider_vtable = native_find_vtable("c_ui_element_slider");
    g.column_vtable = native_find_vtable("c_ui_element_composite_ext");
    bool ok = update && reads && get && table && edit && g.slider_set &&
              g.edit_ctor && g.edit_set && g.edit_filter && g.attach && g.game_new && g.reserve && g.slider_vtable &&
              g.column_vtable && rd_or<Ptr>(table + p::panel_update_slot * 8) == update;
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

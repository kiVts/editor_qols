#include "part_search.h"
#include "results.h"
#include "search_state.h"
#include "matcher.h"
#include "native_patterns.h"
#include "walk.h"
#include "column/editor_column.h"
#include "native_edit/native_edit.h"
#include "spawn_info/native_patterns.h"
#include "keys/editor_keys.h"
#include "xray/xray.h"
#include "qol_status.h"

#include "game.h"
#include "hooks.h"
#include "log.h"
#include "resolve.h"

#include <windows.h>
#include <atomic>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace part_search {
namespace {
using qol_edit::rd;
using qol_edit::rd_or;
using Update = uintptr_t (*)(Ptr self, Ptr traversal, Ptr ui, Ptr extra);

// UI element x / y / width / height / anchor / visible, composite children ring (as the core and editor_column).
constexpr size_t kX = 0x08, kY = 0x0c, kWidth = 0x10, kHeight = 0x14, kAnchor = 0x18, kVisible = 0x1c, kChildren = 0x30;
constexpr size_t kEditorFromContext = 0x448; // the editor's UI context (Editor Settings Copy, verified live)
constexpr size_t kBoxColumn = 0x60;          // settings box -> its column (editor_column)
constexpr uint32_t kTopRight = 2, kMiddleRight = 5;
constexpr size_t kBudget = 20000;            // parts looked at per frame after the text or the vehicle changed
constexpr size_t kRefreshBudget = 2000;      // ... and while only re-checking for renames (no hitch on big builds)
constexpr uint64_t kRefreshMs = 1000;        // a finished search is done again this often (renames)

struct Natives {
    Offsets offsets;
    size_t vehicle = 0;       // editor -> its vehicle
    size_t mc_slot = 0;
    Ptr interface_vtable = 0, box_vtable = 0, edit_vtable = 0;
    Ptr image_begin = 0, image_end = 0;
} g;
Update original_update{};

std::unordered_map<Ptr, uint8_t> kinds;

bool in_image(Ptr p) { return p >= g.image_begin && p < g.image_end; }
uint8_t classify(Ptr part, Ptr table) {
    const void* object = reinterpret_cast<const void*>(part);
    if (!native_object_is_a(object, "c_scene_vehicle_component_base")) return kind_skip;
    uint8_t code[4]{};
    const Ptr slot = rd_or<Ptr>(table + g.mc_slot);
    if (!in_image(slot) || !qol_edit::read_raw(code, slot, sizeof code)) return kind_skip;
    uint8_t kind = kind_plain;
    if (!std::memcmp(code, patterns::slot_mc, sizeof patterns::slot_mc)) {
        if (!native_object_is_a(object, "c_scene_vehicle_component_microprocessor")) return kind_skip;
        kind |= kind_mc;
    } else if (std::memcmp(code, patterns::slot_other, sizeof patterns::slot_other)) {
        return kind_skip; // a slot that does something else: not a part this understands
    }
    if (g.offsets.custom_name && (native_object_is_a(object, "c_scene_vehicle_component_dynamic_base") ||
                                  native_object_is_a(object, "c_scene_vehicle_component_extended_base")))
        kind |= kind_custom;
    return kind;
}
struct Memory {
    bool read(void* out, Ptr from, size_t size) { return qol_edit::read_raw(out, from, size); }
    uint8_t kind(Ptr part) {
        const Ptr table = rd_or<Ptr>(part);
        if (!in_image(table)) return kind_skip;
        if (const auto it = kinds.find(table); it != kinds.end()) return it->second;
        const uint8_t k = classify(part, table);
        if (kinds.size() < 4096) kinds.emplace(table, k);
        return k;
    }
} part_memory;

// ---- the published result (results.h) ----------------------------------------------------------------------------
SRWLOCK result_lock = SRWLOCK_INIT;
std::shared_ptr<const Result> published; // guarded by result_lock
std::atomic<bool> result_active{false};
std::atomic<uint64_t> result_version{0};

void publish(std::shared_ptr<const Result> next) {
    AcquireSRWLockExclusive(&result_lock);
    const bool same = (!published && !next) || (published && next && *published == *next);
    if (!same) published = std::move(next);
    result_active = published && !published->empty();
    ReleaseSRWLockExclusive(&result_lock);
    if (!same) ++result_version;
}
std::shared_ptr<const Result> current() {
    AcquireSRWLockShared(&result_lock);
    auto r = published;
    ReleaseSRWLockShared(&result_lock);
    return r;
}

// ---- the search (UI thread) ----------------------------------------------------------------------------------------
struct Search {
    std::unique_ptr<Walk<Memory>> walk;
    std::string query;
    Ptr vehicle = 0;
    uint64_t fingerprint = 0, started_ms = 0;
    bool walking = false, refreshing = false;
    struct Shown { int mode = -1; uint64_t version = ~0ull; bool on = false; } shown;
} se;

void show_xray() {
    UiState& s = ui_state();
    if (!s.xray) return;
    // The search keeps showing while the panel is closed (the field keeps its text: clearing it ends the search), and
    // Hide blocks needs no text: with none, it ghosts every plain block.
    const bool on = s.editor && (s.searching || s.mode == int(xray::Mode::hide_blocks));
    const uint64_t v = result_version.load();
    if (se.shown.on == on && se.shown.mode == s.mode && se.shown.version == v) return;
    se.shown = {s.mode, v, on};
    if (!on) { xray::show(xray::Mode::off, {}); return; }
    const auto r = s.searching ? current() : nullptr;
    xray::show(xray::Mode(s.mode), r ? r->parts() : std::vector<uintptr_t>{});
}

void stop() {
    se.walk.reset();
    se.walking = false;
    se.query.clear();
    se.vehicle = 0;
    publish(nullptr);
    UiState& s = ui_state();
    if (s.searching || !s.summary.empty()) ++s.revision;
    s.searching = false;
    s.summary.clear();
    show_xray();
}

void drive(Ptr editor, const std::string& query) {
    UiState& s = ui_state();
    if (query.empty() || !editor) {
        stop();
        if (!query.empty() && s.summary != "Not available here") { s.summary = "Not available here"; ++s.revision; }
        return;
    }
    if (!se.walk) se.walk = std::make_unique<Walk<Memory>>(part_memory, g.offsets);
    const Ptr vehicle = rd_or<Ptr>(editor + g.vehicle);
    const uint64_t fingerprint = se.walk->fingerprint(vehicle);
    const uint64_t now = GetTickCount64();
    const bool changed = query != se.query || vehicle != se.vehicle || fingerprint != se.fingerprint;
    if (changed || (!se.walking && now - se.started_ms >= kRefreshMs)) {
        se.query = query, se.vehicle = vehicle, se.fingerprint = fingerprint, se.started_ms = now;
        se.walk->begin(vehicle, query);
        se.walking = true;
        se.refreshing = !changed;
        if (!s.searching) { s.searching = true; ++s.revision; }
    }
    if (se.walking && se.walk->step(se.refreshing ? kRefreshBudget : kBudget)) {
        se.walking = false;
        auto result = std::make_shared<const Result>(se.walk->take());
        std::string text = summary(*result);
        publish(std::move(result));
        if (text != s.summary) { s.summary = std::move(text); ++s.revision; }
    }
    show_xray();
}

// ---- the field -----------------------------------------------------------------------------------------------------
struct Field {
    Ptr iface = 0, box = 0;
    bool captured = false, failed_logged = false;
} f;
bool installed = false;
Ptr last_iface = 0, last_context = 0; // of the interface's last update (UiState::editor: it is still there)
bool want_focus = false;         // the search key: the cursor goes into the field once it is there
std::atomic<bool> let_go{false}; // Enter or Escape: the field gives the keyboard back to the editor (next update)

void leave_field(Ptr, Ptr) { let_go = true; }

void set_float(Ptr at, float value) {
    if (rd_or<float>(at) != value) qol_edit::write_raw(at, &value, sizeof value);
}
void set_visible(Ptr element, bool on) {
    const uint8_t v = on ? 1 : 0;
    if (element && rd_or<uint8_t>(element + kVisible) != v) qol_edit::write_raw(element + kVisible, &v, 1);
}
bool has_child(Ptr composite, Ptr object) {
    struct Ring { Ptr data; uint32_t capacity, head, count; } r{};
    if (!rd(composite + kChildren, r) || !r.data || !r.capacity || r.count > r.capacity || r.count > 4096) return false;
    for (uint32_t i = 0; i < r.count; ++i)
        if (rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8) == object) return true;
    return false;
}
Ptr child_of_class(Ptr composite, Ptr vtable) {
    struct Ring { Ptr data; uint32_t capacity, head, count; } r{};
    if (!vtable || !rd(composite + kChildren, r) || !r.data || !r.capacity || r.count > r.capacity || r.count > 4096)
        return 0;
    for (uint32_t i = 0; i < r.count; ++i)
        if (const Ptr c = rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8); c && rd_or<Ptr>(c) == vtable)
            return c;
    return 0;
}
bool field_alive() {
    return f.box && rd_or<Ptr>(f.box) == g.edit_vtable && qol_edit::content(f.box) && has_child(f.iface, f.box);
}
void forget_field() {
    qol_edit::release(f.box);
    f = Field{.failed_logged = f.failed_logged};
}
bool focused(Ptr context) {
    const Ptr content = qol_edit::content(f.box);
    return content && rd_or<Ptr>(context + qol_edit::kContextFocus) == content;
}
void drop_focus(Ptr context) { qol_edit::unfocus(f.box, context); }

// Where the panel goes: left of the right-hand column (the settings box, anchored middle right, and its column).
Space space_of(Ptr iface) {
    Space space;
    const float h = rd_or<float>(iface + kHeight);
    if (h > 0.5f && h < 100.f) space.height = h;
    const Ptr box = child_of_class(iface, g.box_vtable);
    if (box && rd_or<uint32_t>(box + kAnchor) == kMiddleRight)
        if (const Ptr column = rd_or<Ptr>(box + kBoxColumn))
            space.right = panel_right(rd_or<float>(box + kX), rd_or<float>(column + kWidth));
    return space;
}

// The editor whose interface this is, or 0.
Ptr editor_of(Ptr context) {
    static Ptr known = 0;
    const Ptr editor = context - kEditorFromContext;
    const Ptr table = rd_or<Ptr>(editor);
    if (!table) return 0;
    if (table == known) return editor;
    if (!in_image(table) || !native_object_is_a(reinterpret_cast<const void*>(editor), "c_game_state_vehicle_editor"))
        return 0;
    known = table;
    return editor;
}

void before_update(Ptr iface, Ptr context) {
    UiState& s = ui_state();
    s.editor = true;
    last_iface = iface, last_context = context;
    // The editor's own views (load, save, workshop, the microprocessor designer) are its interface's children made before
    // the panel, so the panel would be drawn over them: it hides while one is open.
    const bool covered = qol_edit::menu_open(iface);
    if (covered != s.covered) { s.covered = covered; ++s.revision; }
    const bool xray_now = xray::available();
    if (xray_now != s.xray) { s.xray = xray_now; ++s.revision; }
    const PanelLayout layout = part_search::layout(Style::card, space_of(iface), s.xray);
    if (!(layout == s.layout)) { s.layout = layout; ++s.revision; }

    if (iface != f.iface || (f.box && !field_alive())) forget_field();
    // Made once the panel's widgets exist, so the field is drawn over the panel's background and gets the clicks there
    // (the game hit-tests children from the last one made).
    if (s.open && s.panel_ready && !f.box && (iface != f.iface || !f.failed_logged)) {
        f.iface = iface;
        f.box = qol_edit::make(iface, context, layout.field.x, layout.field.y, layout.field.w, layout.field.h, kTopRight,
                               kLetters, uint32_t(kMaxQuery));
        if (!f.box && !f.failed_logged) swlog("part search: could not add the search field to the editor");
        f.failed_logged |= !f.box;
    }
    std::string text;
    if (f.box) {
        const bool shown = s.open && !s.covered;
        set_visible(f.box, shown);
        set_float(f.box + kX, layout.field.x);
        set_float(f.box + kY, layout.field.y);
        if (shown && !f.captured) qol_edit::capture(f.box, &leave_field, &leave_field);
        if (!shown && f.captured) {
            qol_edit::release(f.box);
            drop_focus(context); // a hidden field mustn't keep the keyboard
        }
        f.captured = shown;
        if (!shown) want_focus = false; // a menu came first: not when it closes again
        if (let_go.exchange(false)) drop_focus(context);
        if (want_focus && shown) {
            if (rd_or<uint8_t>(iface + kVisible)) qol_edit::focus(f.box, context);
            want_focus = false;
        }
        qol_edit::read(f.box, text);
    }
    const bool field_ok = f.box != 0, is_focused = f.box && focused(context), empty = text.empty();
    if (field_ok != s.field_ok || is_focused != s.focused || empty != s.empty) {
        s.field_ok = field_ok, s.focused = is_focused, s.empty = empty;
        ++s.revision;
    }
    drive(editor_of(context), fold(text)); // also while the panel is closed
}

uintptr_t update_hook(Ptr iface, Ptr traversal, Ptr context, Ptr extra) {
    if (iface && rd_or<Ptr>(iface) == g.interface_vtable) before_update(iface, context);
    return original_update(iface, traversal, context, extra);
}

// ---- install -------------------------------------------------------------------------------------------------------
bool unavailable(const char* why) {
    swlog("part search: off, %s", why);
    qol::status(qol::part_search, "unavailable: %s", why);
    return false;
}
Ptr slot(Ptr vtable, size_t index) { return vtable ? rd_or<Ptr>(vtable + index * 8) : 0; }
Ptr call_target(Ptr call) {
    int32_t rel = 0;
    return rd_or<uint8_t>(call) == 0xE8 && rd(call + 1, rel) ? call + 5 + Ptr(intptr_t(rel)) : 0;
}
Ptr rip_target(Ptr at, Ptr end) { return end + Ptr(intptr_t(rd_or<int32_t>(at))); }
bool string_at(Ptr at, const char* expected) {
    char buffer[32]{};
    const size_t n = std::strlen(expected) + 1;
    return n <= sizeof buffer && in_image(at) && qol_edit::read_raw(buffer, at, n) && !std::memcmp(buffer, expected, n);
}
size_t custom_name_offset(Ptr function) {
    uint8_t code[0x100]{};
    if (!in_image(function) || !qol_edit::read_raw(code, function, sizeof code)) return 0;
    for (size_t i = 0; i + 7 <= sizeof code; ++i) {
        if (code[i] != 0x4C || code[i + 1] != 0x8D || (code[i + 2] & 0xF8) != 0x88 || code[i + 2] == 0x8C) continue;
        int32_t disp = 0;
        std::memcpy(&disp, code + i + 3, 4);
        for (size_t j = i + 7; j + 7 <= sizeof code && j < i + 7 + 0x20; ++j)
            if (code[j] == 0x4C && code[j + 1] == 0x8D && code[j + 2] == 0x05 &&
                string_at(rip_target(function + j + 3, function + j + 7), "custom_name"))
                return disp > 0 && disp < 0x1000 ? size_t(disp) : 0;
    }
    return 0;
}
// `pattern` with `count` tokens from token `from` on turned into wildcards.
std::string masked(const char* pattern, int from, int count) {
    std::string out;
    int token = 0;
    for (const char* c = pattern; *c;) {
        while (*c == ' ') ++c;
        if (!*c) break;
        if (!out.empty()) out += ' ';
        out += token >= from && token < from + count ? std::string("??") : std::string(c, 2);
        c += 2;
        ++token;
    }
    return out;
}

// Every offset the walk uses, from the code that uses it; false on any mismatch.
bool bind(std::string& why) {
    namespace pt = patterns;
    namespace sp = spawn_info::patterns;
    auto disp32 = [](Ptr p, int off) { return size_t(rd_or<uint32_t>(p + off)); };
    auto disp8 = [](Ptr p, int off) { const int8_t v = rd_or<int8_t>(p + off); return v > 0 ? size_t(v) : size_t(0); };
    // Other Editor QOLs parts may already have patched bytes inside these windows when Part Search installs (Logic
    // Focus's node-type hook in the node list's last instruction, Spawn Info's mid-hook in the mass read): those bytes
    // are masked, and nothing is read from them.
    const std::string list_pattern = masked(pt::node_list, pt::node_list_patched, 7);
    const std::string mass_pattern = masked(sp::mass_site, sp::mass_hook_offset, 5);
    const Ptr list = native_find_pattern(list_pattern.c_str());
    const Ptr walk = native_find_pattern(sp::parts_loop), mass = native_find_pattern(mass_pattern.c_str());
    const Ptr rebuild = native_find_pattern(pt::mc_rebuild), serializer = native_find_pattern(pt::mc_serializer);
    if (!list || !walk || !mass) { why = "the game's editor code differs from the supported version"; return false; }
    if (!rebuild || !serializer) { why = "the game's microcontroller code differs from the supported version"; return false; }
    Offsets& o = g.offsets;
    // The vehicle and its body parts rings: the tooltip's part walk and its mass read name the same vehicle field.
    g.vehicle = disp32(walk, sp::parts_loop_vehicle);
    o.body_parts = disp32(walk, sp::parts_loop_data);
    const bool walk_ok = g.vehicle == disp32(mass, sp::mass_site_vehicle) &&
                         disp32(walk, sp::parts_loop_cap) == o.body_parts + 8 &&
                         disp32(walk, sp::parts_loop_head) == o.body_parts + 0xc &&
                         disp32(walk, sp::parts_loop_count) == o.body_parts + 0x10;
    // The node lists, as the logic view picks them.
    g.mc_slot = disp32(list, pt::node_list_slot);
    o.mc_nodes = disp32(list, pt::node_list_mc_nodes);
    o.definition = disp8(list, pt::node_list_definition);
    o.def_nodes = disp8(list, pt::node_list_def_nodes);
    // The microcontroller's definition inside it, and its name there.
    const size_t def_ring = disp32(rebuild, pt::mc_rebuild_nodes);
    const size_t name_in_def = disp8(serializer, pt::mc_serializer_name);
    const bool strings = string_at(rip_target(serializer + pt::mc_serializer_name_string,
                                              serializer + pt::mc_serializer_name_string + 4), "name") &&
                         string_at(rip_target(serializer + pt::mc_serializer_description_string,
                                              serializer + pt::mc_serializer_description_string + 4), "description");
    const bool mc_ok = strings && def_ring < o.mc_nodes && o.mc_nodes - def_ring >= 0x60 &&
                       disp8(serializer, pt::mc_serializer_description) == name_in_def + 0x10;
    o.mc_name = mc_ok ? o.mc_nodes - def_ring + name_in_def : 0;
    // The definition's name, from its serializer; the field after it must be where game_field() has it.
    if (const Ptr def = native_find_pattern(pt::definition_name)) {
        const size_t name = disp32(def, pt::definition_name_field), next = disp32(def, pt::definition_name_next);
        const bool ok = string_at(rip_target(def + pt::definition_name_string, def + pt::definition_name_string + 4),
                                  "name") && next == name + 0x10 && next == game_field("definition", 0x2a8);
        o.def_name = ok ? name : 0;
    }
    // A part's own name, from both serializers that write it (they must agree; none: no own names, the rest works).
    const size_t a = custom_name_offset(slot(native_find_vtable("c_scene_vehicle_component_dynamic_base"), pt::custom_name_slot));
    const size_t b = custom_name_offset(slot(native_find_vtable("c_scene_vehicle_component_extended_base"), pt::custom_name_slot));
    o.custom_name = a && a == b ? a : 0;
    for (size_t v : {g.vehicle, o.body_parts, o.mc_nodes})
        if (v < 8 || v >= 0x10000 || v % 8) { why = "the game's editor code differs from the supported version"; return false; }
    if (!walk_ok || g.mc_slot % 8 || g.mc_slot >= 0x800 || !o.definition || o.definition % 8 || !o.def_nodes ||
        o.def_nodes % 8) {
        why = "the game's editor code differs from the supported version";
        return false;
    }
    if (!o.mc_name) { why = "the game's microcontroller code differs from the supported version"; return false; }
    if (!o.def_name) { why = "the part definition's name wasn't found (game updated?)"; return false; }
    if (!o.custom_name) swlog("part search: parts' own names not found (game updated?); searching the rest");
    return true;
}

// ---- the column row ------------------------------------------------------------------------------------------------
std::atomic<bool> row_failed{false};
void row_pressed() { toggle_open(); }
bool row_lit() { return ui_state().open; }
void row_failed_cb() {
    row_failed = true;
    qol::status(qol::part_search, "unavailable: the Search button couldn't be added");
}
} // namespace

UiState& ui_state() {
    static UiState s;
    return s;
}
void toggle_open() {
    UiState& s = ui_state();
    s.open = !s.open && !row_failed;
    want_focus = false;
    ++s.revision;
}
bool wants_search_key(bool in_field) {
    if (!installed || row_failed || !ui_state().editor || !last_iface) return false;
    if (!rd_or<uint8_t>(last_iface + kVisible) || qol_edit::menu_open(last_iface)) return false;
    return f.box && focused(last_context) ? in_field : !editor_keys::typing(last_context);
}
void search_key() {
    const bool close = ui_state().open && f.box && focused(last_context);
    if (close || !ui_state().open) toggle_open();
    want_focus = !close;
}
void set_mode(int mode) {
    UiState& s = ui_state();
    if (mode < int(xray::Mode::highlight) || mode > int(xray::Mode::hide_blocks)) return;
    // Hide blocks pressed again while it is on turns it off (back to Highlight): with an empty field, the blocks return.
    if (mode == s.mode) {
        if (mode != int(xray::Mode::hide_blocks)) return;
        mode = int(xray::Mode::highlight);
    }
    s.mode = mode;
    ++s.revision;
    show_xray();
}
// The editor's interface went away (panel.cpp, on UNMOUNT): its parts may go with it.
void interface_gone() {
    UiState& s = ui_state();
    s.editor = false;
    want_focus = false;
    s.panel_ready = false;
    forget_field();
    stop();
}

bool node_matches(uintptr_t part, uintptr_t record) {
    if (!result_active.load(std::memory_order_relaxed)) return false;
    AcquireSRWLockShared(&result_lock);
    const bool hit = published && published->node(part, record);
    ReleaseSRWLockShared(&result_lock);
    return hit;
}
bool part_matches(uintptr_t part) {
    if (!result_active.load(std::memory_order_relaxed)) return false;
    AcquireSRWLockShared(&result_lock);
    const bool hit = published && published->named(part);
    ReleaseSRWLockShared(&result_lock);
    return hit;
}
bool active() { return result_active.load(); }
uint64_t version() { return result_version.load(); }

bool install() {
    if (dedicated_server()) {
        qol::status(qol::part_search, "off on a dedicated server");
        return false;
    }
    g.image_begin = game_base();
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g.image_begin);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(g.image_begin + dos->e_lfanew);
    g.image_end = g.image_begin + nt->OptionalHeader.SizeOfImage;

    std::string why;
    if (!bind(why)) return unavailable(why.c_str());
    if (!qol_edit::resolve("part search") || !qol_edit::keys_available("part search"))
        return unavailable("the game's edit box code differs from the supported version");
    g.interface_vtable = native_find_vtable("c_ui_vehicle_editor_interface");
    g.box_vtable = native_find_vtable("c_ui_vehicle_editor_settings_box");
    g.edit_vtable = native_find_vtable("c_ui_element_editbox");
    const Ptr update = slot(g.interface_vtable, 3);
    const Ptr composite_update = slot(native_find_vtable("c_ui_element_composite_ext"), 3);
    bool update_ok = false; // the interface's own update calls the composite update (as Editor Chat checks)
    for (Ptr at = update; update && at < update + 0x20 && !update_ok; ++at) update_ok = call_target(at) == composite_update;
    if (!update_ok || !g.box_vtable || !g.edit_vtable) return unavailable("the game's editor screen differs from the supported version");
    if (!panel_install()) return unavailable("this SWML can't show the search panel (update SWML)");
    // Hooked before the row is added: a row whose feature failed would open nothing.
    if (!qol_edit::capture_keys("part search") ||
        !hook_address(update, reinterpret_cast<void*>(&update_hook), reinterpret_cast<void**>(&original_update)))
        return unavailable("could not hook the game"); // hooks already in place pass every call on

    editor_column::Row row;
    row.icon = "item_binocular";
    row.title = "SEARCH";
    row.body = "Find parts by their name, part type, microcontroller name or logic input / output label.";
    row.pressed = &row_pressed;
    row.lit = &row_lit;
    row.failed = &row_failed_cb;
    if (editor_column::add(row) < 0) return unavailable("the right-hand column is full");
    if (!editor_column::install("part search")) return unavailable("the editor's right-hand column differs from the supported version");
    swlog("part search: on (X-ray %s; vehicle +0x%zx, body parts +0x%zx, definition +0x%zx: nodes +0x%zx, name +0x%zx; "
          "microcontroller nodes +0x%zx, name +0x%zx; own name +0x%zx)", xray::available() ? "available" : "unavailable",
          g.vehicle, g.offsets.body_parts, g.offsets.definition, g.offsets.def_nodes, g.offsets.def_name,
          g.offsets.mc_nodes, g.offsets.mc_name, g.offsets.custom_name);
    installed = true;
    qol::status(qol::part_search, xray::available() ? "on" : "on (X-ray unavailable)");
    return true;
}
} // namespace part_search

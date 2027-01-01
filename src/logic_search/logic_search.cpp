#include "logic_search.h"
#include "card_state.h"
#include "fade.h"
#include "column/editor_column.h"
#include "keys/editor_keys.h"
#include "native_edit/native_edit.h"
#include "qol_status.h"

#include "game.h"
#include "hooks.h"
#include "live_settings.h"
#include "log.h"
#include "resolve.h"
#include "sdk_v2.hpp"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <unordered_map>

namespace logic_search {
namespace {
using mc::Piece;
using mc::Ptr;
using qol_edit::rd;
using qol_edit::rd_or;
using Update = uintptr_t (*)(Ptr self, Ptr traversal, Ptr ui, Ptr extra);
using OverUi = uint64_t (*)(Ptr editor, Ptr a, Ptr b);

// UI element x / y / width / height / visible, children ring (as part_search and the core).
constexpr size_t kX = 0x08, kY = 0x0c, kWidth = 0x10, kHeight = 0x14, kAnchor = 0x18, kVisible = 0x1c, kParent = 0x20, kChildren = 0x30;
constexpr size_t kContextHover = 0x188; // UI context: the element under the mouse (native_ui_focus.h)
constexpr uint32_t kTopLeft = 0;
constexpr size_t kFirstReads = 64;       // blocks read per frame while some are still unknown
constexpr size_t kSlowReads = 2;         // blocks looked at again per frame otherwise
constexpr uint64_t kSelectedMs = 200;    // the selected block is looked at again this often
constexpr uint32_t kGoneAfter = 5;       // updates without the canvas being drawn: another screen is in front

Update original_update{};
OverUi original_over_ui{};
Ptr interface_vtable = 0, edit_vtable = 0;
std::atomic<int> opacity{10}; // percent

// ---- what is known about the blocks --------------------------------------------------------------------------------
struct Known {
    Piece piece;
    std::vector<std::string> texts;
    uint8_t ports = 0;
    bool read = false, fresh = false, there = false, kept = true; // fresh: read since the search was last started
};
struct Search {
    std::unordered_map<Ptr, Known> known; // by block
    std::vector<Piece> pieces;
    std::string text;       // folded
    Filter filter = Filter::all;
    bool active = false, dirty = false;
    size_t turn = 0;
    uint64_t selected_ms = 0;
    Ptr selected = 0;       // looked at once more when another one is, or none
} se;

float alpha_of(Ptr block) {
    const auto it = se.known.find(block);
    return it == se.known.end() || it->second.kept ? 1.f : float(opacity.load(std::memory_order_relaxed)) / 100.f;
}
bool kept(Ptr block) {
    const auto it = se.known.find(block);
    return it == se.known.end() || it->second.kept;
}
float wire_alpha(Ptr from, Ptr to, int type) {
    return keeps_wire(kept(from), kept(to), type, se.filter) ? 1.f : float(opacity.load(std::memory_order_relaxed)) / 100.f;
}

void look_at(Known& k) {
    std::vector<std::string> texts;
    uint8_t ports = 0;
    const bool ok = mc::read(k.piece, texts, ports);
    k.fresh = true;
    if (!ok) texts.clear(), ports = 0;
    static bool told = false;
    if (!ok && !told) {
        told = true;
        swlog("logic search: a block's texts couldn't be read (type %d); it always stays visible", k.piece.type);
    }
    if (k.read && texts == k.texts && ports == k.ports) return;
    k.texts = std::move(texts);
    k.ports = ports;
    k.read = true;
    se.dirty = true;
}

// Another microcontroller came in through the editor's own load screen: most of what was there is gone.
bool replaced(const std::vector<Piece>& before, const std::vector<Piece>& now) {
    size_t same = 0;
    for (const Piece& p : now)
        for (const Piece& q : before)
            if (p.id == q.id && p.type == q.type && !p.node == !q.node) { ++same; break; }
    return same * 2 < std::max(now.size(), before.size());
}

void forget() {
    se = Search{};
    set_fade(nullptr, nullptr);
}

void read_blocks(Ptr editor) {
    static std::vector<Piece> now;
    if (!mc::list(editor, now)) return;
    if (now != se.pieces) {
        for (auto& [block, k] : se.known) k.there = false;
        for (const Piece& p : now) {
            Known& k = se.known[p.block];
            if (!(k.piece == p)) k = Known{.piece = p};
            k.there = true;
        }
        std::erase_if(se.known, [](const auto& e) { return !e.second.there; });
        se.pieces = now;
        se.dirty = true;
    }
    size_t budget = kFirstReads;
    for (const Piece& p : se.pieces) {
        Known& k = se.known[p.block];
        if (k.fresh) continue;
        look_at(k);
        if (!--budget) break;
    }
    if (budget == kFirstReads)
        for (size_t i = 0; i < kSlowReads && !se.pieces.empty(); ++i) look_at(se.known[se.pieces[se.turn++ % se.pieces.size()].block]);
    const uint64_t ms = GetTickCount64();
    const Ptr chosen = mc::selected(editor);
    if (ms - se.selected_ms < kSelectedMs && chosen == se.selected) return;
    for (const Ptr block : {se.selected, chosen})
        if (const auto it = se.known.find(block); it != se.known.end()) look_at(it->second);
    se.selected = chosen;
    se.selected_ms = ms;
}

void drive(Ptr editor, const std::string& text) {
    CardState& s = card();
    const bool active = s.open && (!text.empty() || s.filter != Filter::all);
    if (!active) {
        if (se.active) {
            set_fade(nullptr, nullptr);
            se.active = false;
        }
        if (!s.count.empty()) { s.count.clear(); ++s.revision; }
        return;
    }
    if (!se.active || text != se.text || s.filter != se.filter) {
        if (!se.active)
            for (auto& [block, k] : se.known) k.fresh = false; // anything may have changed meanwhile
        se.active = se.dirty = true;
        se.text = text;
        se.filter = s.filter;
    }
    read_blocks(editor);
    if (!se.dirty) return;
    se.dirty = false;
    size_t stays = 0;
    for (auto& [block, k] : se.known) {
        k.kept = !k.read || (k.texts.empty() && !k.ports) || keeps_block(k.ports, k.texts, se.filter, se.text);
        stays += k.kept;
    }
    set_fade(&alpha_of, &wire_alpha);
    std::string count = count_text(stays, se.known.size());
    if (count != s.count) { s.count = std::move(count); ++s.revision; }
}

// ---- the field ---------------------------------------------------------------------------------------------------------
struct Field {
    Ptr iface = 0, box = 0;
    bool captured = false, failed = false, take_focus = false;
} f;
std::atomic<bool> let_go{false}; // Enter: the keyboard goes back to the editor (next update)
void enter_pressed(Ptr, Ptr) { let_go = true; }

struct Ring { Ptr data; uint32_t capacity, head, count; };
template <class Test> Ptr child_where(Ptr composite, Test&& test) {
    Ring r{};
    if (!rd(composite + kChildren, r) || !r.data || !r.capacity || r.count > r.capacity || r.count > 4096) return 0;
    for (uint32_t i = 0; i < r.count; ++i)
        if (const Ptr c = rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8); c && test(c)) return c;
    return 0;
}
bool field_alive() {
    return f.box && rd_or<Ptr>(f.box) == edit_vtable && qol_edit::content(f.box) &&
           child_where(f.iface, [](Ptr c) { return c == f.box; });
}
void forget_field() {
    qol_edit::release(f.box);
    f = Field{.failed = f.failed, .take_focus = f.take_focus};
}
bool focused(Ptr context) {
    const Ptr content = qol_edit::content(f.box);
    return content && rd_or<Ptr>(context + qol_edit::kContextFocus) == content;
}
void put(Ptr at, float value) {
    if (rd_or<float>(at) != value) qol_edit::write_raw(at, &value, sizeof value);
}

void show_field(Ptr iface, Ptr context, std::string& text) {
    CardState& s = card();
    if (iface != f.iface || (f.box && !field_alive())) forget_field();
    if (s.open && s.ready && !f.box && (iface != f.iface || !f.failed)) {
        f.iface = iface;
        const Box& b = s.layout.field;
        f.box = qol_edit::make(iface, context, b.x, b.y, b.w, b.h, kTopLeft, part_search::kLetters, uint32_t(part_search::kMaxQuery));
        if (!f.box) swlog("logic search: could not add the search field to the editor");
        f.failed = !f.box;
    }
    if (!f.box) return;
    const bool shown = s.open && s.front;
    const uint8_t visible = shown;
    if (rd_or<uint8_t>(f.box + kVisible) != visible) qol_edit::write_raw(f.box + kVisible, &visible, 1);
    put(f.box + kX, s.layout.field.x);
    put(f.box + kY, s.layout.field.y);
    if (shown && !f.captured) qol_edit::capture(f.box, &enter_pressed, &enter_pressed);
    if (!shown && f.captured) {
        qol_edit::unfocus(f.box, context); // a hidden field mustn't keep the keyboard
        qol_edit::release(f.box);
    }
    f.captured = shown;
    if (shown && f.take_focus) qol_edit::focus(f.box, context);
    f.take_focus = false;
    if (let_go.exchange(false)) qol_edit::unfocus(f.box, context);
    qol_edit::read(f.box, text);
}

// ---- the button in the top toolbar -------------------------------------------------------------------------------------
Ptr toolbar_vtable = 0, shelf_vtable = 0;
struct Opener {
    Ptr toolbar = 0;
    editor_column::Made made;
    bool failed = false;
} opener;
void opener_pressed();

Ptr shelf_of(Ptr box) {
    return child_where(box, [](Ptr c) { return rd_or<Ptr>(c) == shelf_vtable; });
}
void show_opener(Ptr iface, Ptr context, bool shown) {
    // The toolbar's icons sit in a shelf in a box in the middle of the bar: the button goes into that box, after the last icon.
    const Ptr bar = child_where(iface, [](Ptr c) { return rd_or<Ptr>(c) == toolbar_vtable; });
    const Ptr toolbar = bar ? child_where(bar, [](Ptr c) { return shelf_of(c) != 0; }) : 0;
    if (!toolbar) return;
    if (toolbar != opener.toolbar || (opener.made.button && !editor_column::alive(toolbar, opener.made))) {
        if (opener.made.button) editor_column::forget(opener.made);
        opener = Opener{.toolbar = toolbar};
    }
    if (!opener.made.button) {
        if (opener.failed || !card().ready) return;
        editor_column::Single s;
        s.icon = "item_binocular";
        s.title = "SEARCH";
        s.body = "Find logic by its name, label, property values or script, and show only number, on/off or composite logic.";
        s.pressed = &opener_pressed;
        opener.made = editor_column::make_top(toolbar, context, rd_or<float>(shelf_of(toolbar) + kWidth) + 0.045f, s);
        opener.failed = !opener.made.button;
        if (opener.failed) {
            swlog("logic search: could not add its button to the toolbar; the search key still opens it");
            return;
        }
    }
    const uint8_t visible = shown;
    if (rd_or<uint8_t>(opener.made.button + kVisible) != visible)
        qol_edit::write_raw(opener.made.button + kVisible, &visible, 1);
    editor_column::set(opener.made, card().open, false);
}

// What the card has to stay clear of.
Screen screen_of(Ptr iface, Ptr editor) {
    Screen s{rd_or<float>(iface + kWidth), rd_or<float>(iface + kHeight)};
    if (!editor) return s;
    s.properties = mc::properties_width(editor);
    // Link trace's panel, whichever mod it comes from: a shown box 1.5 wide that hangs from the top right corner.
    const Ptr trace = child_where(iface, [](Ptr c) {
        const float width = rd_or<float>(c + kWidth);
        return rd_or<uint32_t>(c + kAnchor) == 2 && rd_or<uint8_t>(c + kVisible) && width > 1.45f && width < 1.55f;
    });
    if (trace) {
        s.trace_left = s.width + rd_or<float>(trace + kX) - rd_or<float>(trace + kWidth);
        s.trace_bottom = rd_or<float>(trace + kHeight) - rd_or<float>(trace + kY);
    }
    return s;
}

// ---- the update --------------------------------------------------------------------------------------------------------
Ptr last_context = 0;
uint32_t frames_seen = 0, updates_since = kGoneAfter;

void leave(Ptr context) { // another screen, another microcontroller: nothing is kept
    CardState& s = card();
    if (f.box && context) {
        qol_edit::set(f.box, context, "");
        qol_edit::unfocus(f.box, context);
    }
    s.open = false;
    s.filter = Filter::all;
    s.empty = true;
    s.count.clear();
    ++s.revision;
    forget();
}

void before_update(Ptr iface, Ptr context) {
    CardState& s = card();
    last_context = context;
    const Canvas& c = canvas();
    if (c.frames != frames_seen) {
        frames_seen = c.frames;
        updates_since = 0;
    } else if (updates_since < kGoneAfter && ++updates_since == kGoneAfter) {
        leave(context);
    }
    const bool here = updates_since < kGoneAfter && mc::interface_of(c.editor) == iface;
    const bool on_canvas = here && mc::state(c.editor) == mc::kCanvasState;
    // Another of the editor's screens (load, new, design, script) came in front, and went away again.
    static bool away = false;
    static std::vector<Piece> before;
    if (here && !on_canvas && !away) mc::list(c.editor, before);
    if (on_canvas && away) {
        std::vector<Piece> now;
        if (mc::list(c.editor, now) && replaced(before, now)) leave(context);
    }
    if (here) away = !on_canvas;
    const bool front = on_canvas && !s.paused && !mc::inventory_open(c.editor); // the inventory lies where the card is
    if (front != s.front) { s.front = front; ++s.revision; }
    const CardLayout layout = card_layout(screen_of(iface, on_canvas ? c.editor : 0));
    if (!(layout == s.layout)) { s.layout = layout; ++s.revision; }
    std::string text;
    show_field(iface, context, text);
    show_opener(iface, context, on_canvas);
    if (text.empty() != s.empty) { s.empty = text.empty(); ++s.revision; }
    if (front) drive(c.editor, part_search::fold(text));
}

// The mouse is over the card: the canvas must not show what is under it, zoom, or start a selection.
bool over_card(Ptr editor) {
    const CardState& s = card();
    const Ptr iface = mc::interface_of(editor);
    if (!s.open || !s.front || !iface || !last_context) return false;
    Ptr e = rd_or<Ptr>(last_context + kContextHover);
    for (int i = 0; e && i < 16; ++i) {
        const Ptr parent = rd_or<Ptr>(e + kParent);
        if (parent != iface) { e = parent; continue; }
        const Box& p = s.layout.panel;
        const float x = rd_or<float>(e + kX), y = rd_or<float>(e + kY);
        return rd_or<uint32_t>(e + kAnchor) == kTopLeft && x >= p.x - 1e-3f && x + rd_or<float>(e + kWidth) <= p.x + p.w + 1e-3f &&
               y <= p.y + 1e-3f && y >= p.y - p.h;
    }
    return false;
}
uint64_t over_ui_hook(Ptr editor, Ptr a, Ptr b) {
    const uint64_t over = original_over_ui(editor, a, b);
    return (over & 0xff) || !over_card(editor) ? over : 1;
}

uintptr_t update_hook(Ptr iface, Ptr traversal, Ptr context, Ptr extra) {
    if (iface && rd_or<Ptr>(iface) == interface_vtable) before_update(iface, context);
    return original_update(iface, traversal, context, extra);
}

void read_live() {
    swml_live::update(opacity, int(swml2::integer(L"general", L"logic_search_opacity", 10, 0, 50)),
                      "logic search: visibility of what doesn't match");
}
bool unavailable(const char* why) {
    swlog("logic search: off, %s", why);
    qol::status(qol::logic_search, "unavailable: %s", why);
    return false;
}
} // namespace

CardState& card() {
    static CardState s;
    return s;
}
namespace {
void open_card() {
    CardState& s = card();
    if (s.open) return;
    s.open = true;
    f.take_focus = true;
    ++s.revision;
}
void close_card() {
    CardState& s = card();
    if (!s.open) return;
    s.open = false;
    ++s.revision;
}
void opener_pressed() { card().open ? close_card() : open_card(); }
} // namespace
void set_filter(Filter filter) {
    CardState& s = card();
    if (s.filter == filter) return;
    s.filter = filter;
    ++s.revision;
}
void interface_gone() {
    CardState& s = card();
    qol_edit::release(f.box);
    f.box = 0; // it goes with the interface, as the button does
    if (opener.made.button) editor_column::forget(opener.made);
    opener = Opener{};
    leave(0);
    forget_field();
    s.front = s.ready = false;
    updates_since = kGoneAfter;
}

bool wants_search_key() {
    if (!card().front || !card().ready || GetTickCount64() - canvas().ms > 1000) return false;
    return (f.box && focused(last_context)) || !editor_keys::typing(last_context);
}
bool leave_field() {
    if (!card().front || !f.box || !last_context || !focused(last_context)) return false;
    let_go = true;
    return true;
}
void search_key() {
    if (!wants_search_key()) return;
    if (!card().open) return open_card();
    if (f.box && last_context && focused(last_context)) return close_card();
    f.take_focus = true;
}

bool install() {
    if (dedicated_server()) {
        qol::status(qol::logic_search, "off on a dedicated server");
        return false;
    }
    opacity = int(swml2::integer(L"general", L"logic_search_opacity", 10, 0, 50));
    std::string why;
    if (!mc::bind(why)) return unavailable(why.c_str());
    if (!qol_edit::resolve("logic search") || !qol_edit::keys_available("logic search"))
        return unavailable("the game's edit box code differs from the supported version");
    toolbar_vtable = native_find_vtable("c_ui_vehicle_editor_microprocessor_toolbar");
    shelf_vtable = native_find_vtable("c_ui_element_tool_shelf");
    interface_vtable = native_find_vtable("c_ui_microprocessor_editor_interface");
    edit_vtable = native_find_vtable("c_ui_element_editbox");
    const Ptr composite = native_find_vtable("c_ui_element_composite_ext");
    const Ptr update = interface_vtable ? rd_or<Ptr>(interface_vtable + 3 * 8) : 0;
    const Ptr base = composite ? rd_or<Ptr>(composite + 3 * 8) : 0;
    bool update_ok = false; // the interface's own update calls the composite update first
    for (Ptr at = update; update && at < update + 0x20 && !update_ok; ++at) {
        int32_t rel = 0;
        update_ok = rd_or<uint8_t>(at) == 0xE8 && rd(at + 1, rel) && at + 5 + Ptr(intptr_t(rel)) == base;
    }
    if (!update_ok || !edit_vtable) return unavailable("the game's microcontroller screen differs from the supported version");
    if (!card_install()) return unavailable("this SWML can't show the search card (update SWML)");
    if (!qol_edit::capture_keys("logic search") || !install_fade() ||
        !hook_address(mc::functions().over_ui, reinterpret_cast<void*>(&over_ui_hook), reinterpret_cast<void**>(&original_over_ui)) ||
        !hook_address(update, reinterpret_cast<void*>(&update_hook), reinterpret_cast<void**>(&original_update)))
        return unavailable("could not hook the game"); // hooks already in place pass every call on
    if (!toolbar_vtable || !shelf_vtable || !editor_column::install("logic search")) {
        opener.failed = true;
        toolbar_vtable = 0; // no toolbar is found then
        swlog("logic search: no button in the toolbar; the search key opens the card");
    }
    settings_follow(&read_live);
    swlog("logic search: on (what doesn't match is drawn at %d%%)", opacity.load());
    qol::status(qol::logic_search, "on");
    return true;
}
} // namespace logic_search

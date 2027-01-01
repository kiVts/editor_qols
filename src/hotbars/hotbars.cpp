#include "hotbars.h"
#include "keys/editor_keys.h"
#include "layout.h"
#include "native_edit/native_edit.h"
#include "native_patterns.h"
#include "own_file/own_file.h"
#include "qol_status.h"
#include "store.h"
#include "tap.h"

#include "game.h"
#include "hooks.h"
#include "input_bindings.h"
#include "live_settings.h"
#include "log.h"
#include "resolve.h"
#include "sdk_v3.hpp"
#include "sdk_v4.hpp"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace hotbars {
namespace {
using Ptr = uintptr_t;
using qol_edit::GameString;
using qol_edit::rd;
using qol_edit::rd_or;

using Update = uintptr_t (*)(Ptr iface, Ptr traversal, Ptr context, Ptr extra);
using MouseMove = void (*)(Ptr state, Ptr input, Ptr prefs, Ptr a, Ptr b, Ptr mouse, float dx, float dy, int32_t wheel);
using MouseButton = void (*)(Ptr state, Ptr input, Ptr prefs, Ptr a, Ptr b, Ptr mouse, int32_t button, int32_t down);
using Event = void (*)(Ptr state, Ptr input, Ptr prefs, Ptr a, Ptr b, uint32_t id);
using Drop = void (*)(Ptr hotbar, Ptr input, Ptr context, Ptr names, Ptr entry, uint64_t cursor);
using Refresh = void (*)(Ptr slot, Ptr context);
using DlcInfo = Ptr (*)();

constexpr size_t kX = 0x08, kY = 0x0c, kWidth = 0x10, kVisible = 0x1c, kParent = 0x20, kChildren = 0x30;
constexpr size_t kPressed = 0x58, kSelected = 0x60, kSlotRing = 0x68, kHotbarSize = 0x80;
constexpr size_t kEntry = 0x88, kSelectedFlag = 0x104;
constexpr float kRow = 0.14f;

struct Ring { Ptr data; uint32_t capacity, head, count; };
struct NameList { Ptr names; uint32_t count; }; // in the editor's preferences

struct Natives {
    Refresh refresh{};
    DlcInfo dlc{};
    Ptr hotbar = 0, chooser = 0;                    // vtables
    size_t mode = 0, chooser_open = 0, view_open = 0; // editor state, inventory, view container
    Ptr pause = 0;
    Ptr hints = 0;
    size_t pause_page = 0;   // 0: closed
    size_t def_name = 0, def_name_length = 0, def_hidden = 0, def_dlc = 0;
} g;
MouseMove original_move{};
MouseButton original_button{};
Event original_event{};
Drop original_drop{};
Update original_pause{};

std::atomic<uint64_t> hold_ms{2000};
void read_live() {
    swml_live::update(hold_ms, uint64_t(swml2::number(L"general", L"second_hotbar_hold_seconds", 2, 0.5, 5) * 1000 + .5), "hold time of the hotbar key (ms)");
}

struct Key {
    const char *action, *label;
    swml_input::Binding fallback{}, now{};
    uint64_t read_ms = 0;
    bool game_first = false, told = false;
};

struct Editor {
    const char* name;
    const char* interface_class;
    const char* toolbar_class;
    bool logic = false;
    Key key;
    // Found once.
    Ptr interface_vtable = 0, toolbar_vtable = 0;
    size_t hotbar_at = 0, names_at = 0; // interface -> its hotbar, preferences -> its name list
    Update original_update{};
    // This interface's.
    Ptr iface = 0, context = 0, toolbar = 0, shelf = 0, bar = 0, second = 0, chooser = 0;
    bool filled = false, failed = false, shown = false;
    Ptr hidden_hints = 0; // put away while the row is over them
    Tap tap;
    // The second row's names, as the game's preferences hold those of the first.
    GameString names[kSlots]{};
    // The labels (SDK).
    swml_ui_handle label[2] = {};
    swml3::ui::TextOutline outline;
    int labelled = -1;
    bool no_labels = false;
} editors[kEditors];

Ptr game_state = 0, preferences = 0; // as last handed to the editor's functions
bool left_down = false;
Store store;

Bars& bars(const Editor& e) { return store.bars[e.logic ? 1 : 0]; }

// ---- reading the game's objects ------------------------------------------------------------------------------------------
bool ring_at(Ptr at, Ring& r, uint32_t limit) { return rd(at, r) && r.data && r.capacity && r.count <= r.capacity && r.count <= limit; }
Ptr item(const Ring& r, uint32_t i) { return rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8); }
bool has_child(Ptr parent, Ptr child) {
    Ring r{};
    if (!child || !ring_at(parent + kChildren, r, 4096)) return false;
    for (uint32_t i = 0; i < r.count; ++i)
        if (item(r, i) == child) return true;
    return false;
}
Ptr child_of_class(Ptr parent, Ptr vtable) {
    Ring r{};
    if (!vtable || !ring_at(parent + kChildren, r, 4096)) return 0;
    for (uint32_t i = 0; i < r.count; ++i)
        if (const Ptr c = item(r, i); c && rd_or<Ptr>(c) == vtable) return c;
    return 0;
}
Ptr slot_of(Ptr bar, int i) {
    Ring r{};
    return ring_at(bar + kSlotRing, r, 64) && r.count == uint32_t(kSlots) ? item(r, uint32_t(i)) : 0;
}
int index_of(Ptr bar, Ptr slot) {
    for (int i = 0; slot && i < kSlots; ++i)
        if (slot_of(bar, i) == slot) return i;
    return -1;
}
std::string text_of(Ptr at) {
    GameString s{};
    if (!at || !rd(at, s) || !s.data || !s.len || s.len > 1024) return {};
    std::string out(s.len, '\0');
    return qol_edit::read_raw(out.data(), reinterpret_cast<Ptr>(s.data), s.len) ? out : std::string{};
}
template <class T> void put(Ptr at, T value) { qol_edit::write_raw(at, &value, sizeof value); }
void show(Ptr element, bool on) {
    if (rd_or<uint8_t>(element + kVisible) != uint8_t(on)) put<uint8_t>(element + kVisible, on);
}

// The names of the game's hotbar in its preferences; false when they aren't ten.
bool game_names(const Editor& e, Ptr& names) {
    NameList list{};
    if (!preferences || !rd(preferences + e.names_at, list) || !list.names || list.count != uint32_t(kSlots)) return false;
    names = list.names;
    return true;
}
Set read_set(Ptr names) {
    Set out;
    for (int i = 0; i < kSlots; ++i) out[size_t(i)] = text_of(names + size_t(i) * sizeof(GameString));
    return out;
}

// What the game calls an entry of the inventory in save.xml ("" for one it wouldn't put there), as its own function that fills a slot.
std::string name_of(Ptr entry) {
    switch (rd_or<int32_t>(entry, -1)) {
    case 0: {
        const Ptr def = rd_or<Ptr>(entry + 0x08);
        if (!def) return {};
        GameString s{rd_or<char*>(def + g.def_name), rd_or<uint32_t>(def + g.def_name_length), 0};
        return text_of(reinterpret_cast<Ptr>(&s));
    }
    case 1: return rd_or<Ptr>(entry + 0x18) ? std::to_string(rd_or<int32_t>(entry + 0x20) + 1) : std::string{};
    case 2: return text_of(rd_or<Ptr>(entry + 0x38));
    }
    return {};
}
// May the game put it into a hotbar by itself (as its own fill at the start)?
bool offered(Ptr entry) {
    if (rd_or<uint8_t>(entry + 0x14, 1)) return false;
    switch (rd_or<int32_t>(entry, -1)) {
    case 0: {
        const Ptr def = rd_or<Ptr>(entry + 0x08);
        if (!def || rd_or<uint8_t>(def + g.def_hidden, 1)) return false;
        return rd_or<uint8_t>(def + g.def_dlc) || rd_or<uint8_t>(g.dlc() + 0x31);
    }
    case 1: {
        const Ptr type = rd_or<Ptr>(entry + 0x18);
        return type && !rd_or<uint8_t>(type + 0x78, 1);
    }
    case 2: return rd_or<Ptr>(entry + 0x38) != 0;
    }
    return false;
}
Ptr find_entry(Ptr chooser, const std::string& name) {
    Ring r{};
    if (name.empty() || !ring_at(chooser + 0x60, r, 100000)) return 0;
    for (uint32_t i = 0; i < r.count; ++i)
        if (const Ptr entry = item(r, i); entry && offered(entry) && name_of(entry) == name) return entry;
    return 0;
}
// The part the inventory has selected (its chooser panel, the panel's buttons, the selected one, its entry): 0 unless it is one of its entries.
Ptr inventory_selected(Ptr chooser) {
    const Ptr panel = rd_or<Ptr>(chooser + 0x78), buttons = panel ? rd_or<Ptr>(panel + 0xb0) : 0;
    const Ptr button = buttons ? rd_or<Ptr>(buttons + 0x90) : 0, entry = button ? rd_or<Ptr>(button + 0x58) : 0;
    Ring r{};
    if (!entry || !ring_at(chooser + 0x60, r, 100000)) return 0;
    for (uint32_t i = 0; i < r.count; ++i)
        if (item(r, i) == entry) return entry;
    return 0;
}

// ---- the two rows ------------------------------------------------------------------------------------------------------------
void unselect(Ptr bar) {
    if (const Ptr s = rd_or<Ptr>(bar + kSelected)) {
        put<uint8_t>(s + kSelectedFlag, 0);
        put<Ptr>(bar + kSelected, 0);
    }
}
bool set_name(Ptr at, const std::string& text) {
    GameString s{};
    if (!rd(at, s)) return false;
    if (!must_write(s.data != nullptr, text_of(at), text)) return true;
    s = {};
    if (!qol_edit::new_string(s, text)) return false;
    put(at, s); // (the old string's few bytes stay behind: this runs once per editor at most)
    return true;
}
void set_entry(Ptr slot, Ptr entry, Ptr context) {
    if (!slot || rd_or<Ptr>(slot + kEntry) == entry) return;
    put(slot + kEntry, entry);
    g.refresh(slot, context);
}
void fill(Editor& e, Ptr bar, Ptr names, const Set& set) {
    for (int i = 0; i < kSlots; ++i) {
        const std::string& name = set[size_t(i)];
        if (!set_name(names + size_t(i) * sizeof(GameString), name)) continue;
        // A part that isn't there (its mod removed, its file deleted): an empty slot that keeps the name, as the game's own hotbar does.
        set_entry(slot_of(bar, i), find_entry(e.chooser, name), e.context);
    }
}

own_file::File store_file{L"hotbars.txt", L"hotbars.unreadable.txt", "hotbars"};
void save_store() { own_file::save(store_file, serialize(store)); }
void load_store() {
    own_file::load(store_file, [](const std::string& text) { return parse(text, store); });
}

// Swaps what the two rows show, and the names behind them.
// Not while our file can't be kept: the set that leaves the game's hotbar would then be nowhere but in memory, and gone at the next start.
bool switch_bars(Editor& e) {
    Ptr names = 0;
    if (!e.filled || !game_names(e, names)) return false;
    static bool told = false;
    const bool kept = own_file::keeps(store_file);
    if (!bars(e).may_switch(kept)) {
        save_store(); // tried again: once it works, the next tap switches
        if (!std::exchange(told, true)) {
            swlog("hotbars: not switched, because hotbars.txt can't be saved");
            qol::status(qol::hotbars, "can't switch: hotbars.txt in the mod's data folder can't be saved");
        }
        return false;
    }
    if (kept && std::exchange(told, false)) qol::status(qol::hotbars, "on");
    for (int i = 0; i < kSlots; ++i) { // the game must never be given a name without a buffer
        const Ptr own = reinterpret_cast<Ptr>(&e.names[i]);
        if (!set_name(own, text_of(own))) return false;
    }
    unselect(e.bar), unselect(e.second);
    for (int i = 0; i < kSlots; ++i) {
        const Ptr a = slot_of(e.bar, i), b = slot_of(e.second, i), at = names + size_t(i) * sizeof(GameString);
        GameString first{};
        if (!a || !b || !rd(at, first)) continue;
        put(at, e.names[i]);
        e.names[i] = first;
        const Ptr was = rd_or<Ptr>(a + kEntry), other = rd_or<Ptr>(b + kEntry);
        set_entry(a, other, e.context), set_entry(b, was, e.context);
    }
    bars(e).switched(kept);
    save_store();
    return true;
}

// Whatever changed a slot in either row (the game, on a click or a drag) is in the names: into the file at once.
void keep_changes(Editor& e) {
    Ptr names = 0;
    if (!e.filled || !game_names(e, names)) return;
    Bars& b = bars(e);
    Set main = read_set(names), other = read_set(reinterpret_cast<Ptr>(e.names));
    if (main == b.main() && other == b.other()) return;
    b.main() = std::move(main), b.other() = std::move(other);
    b.see();
    save_store();
}

// The game's hotbar class, as the toolbars make it, one row higher; first in the shelf, so the game's tooltips are drawn over it.
Ptr make_second(Editor& e) {
    const Ptr bar = qol_edit::allocate(kHotbarSize);
    if (!bar) return 0;
    uint8_t raw[kHotbarSize] = {};
    auto set = [&](size_t at, auto v) { std::memcpy(raw + at, &v, sizeof v); };
    set(0x00, g.hotbar);
    set(kX, rd_or<float>(e.bar + kX)), set(kY, rd_or<float>(e.bar + kY) + kRow);
    set(0x18, rd_or<uint32_t>(e.bar + 0x18)); // anchor
    set(0x1c, uint16_t(1));
    set(0x28, 1.f);
    if (!qol_edit::write_raw(bar, raw, sizeof raw)) return 0;
    qol_edit::attach(e.shelf, e.context, bar);
    if (!slot_of(bar, 0) || !slot_of(bar, kSlots - 1)) {
        show(bar, false);
        return 0;
    }
    Ring r{};
    if (ring_at(e.shelf + kChildren, r, 4096) && r.count > 1 && item(r, r.count - 1) == bar) {
        auto place = [&](uint32_t i) { return r.data + (uint64_t(r.head) + i) % r.capacity * 8; };
        for (uint32_t i = r.count - 1; i; --i) put(place(i), item(r, i - 1));
        put(place(0), bar);
    }
    return bar;
}

void forget(Editor& e) {
    e.iface = e.context = e.toolbar = e.shelf = e.bar = e.second = e.chooser = 0;
    e.filled = e.failed = e.shown = false;
    e.hidden_hints = 0;
    e.label[0] = e.label[1] = 0;
    e.labelled = -1;
    e.no_labels = false;
    e.outline.forget();
    e.tap = Tap{};
}
bool alive(const Editor& e) {
    return e.bar && e.second && rd_or<Ptr>(e.bar) == g.hotbar && rd_or<Ptr>(e.second) == g.hotbar && rd_or<Ptr>(e.iface + e.hotbar_at) == e.bar &&
        rd_or<Ptr>(e.second + kParent) == e.shelf && has_child(e.shelf, e.second) && rd_or<Ptr>(e.chooser) == g.chooser;
}
bool unmade(Editor& e, const char* why) {
    e.failed = true;
    swlog("hotbars: no second hotbar in the %s: %s", e.name, why);
    return false;
}
// The rows of this interface, made and filled.
bool ready(Editor& e, Ptr iface, Ptr context) {
    if (iface != e.iface) {
        forget(e);
        e.iface = iface;
    }
    e.context = context;
    if (e.failed) return false;
    if (!e.second) {
        e.toolbar = child_of_class(iface, e.toolbar_vtable);
        e.chooser = child_of_class(iface, g.chooser);
        e.bar = rd_or<Ptr>(iface + e.hotbar_at);
        e.shelf = e.bar ? rd_or<Ptr>(e.bar + kParent) : 0;
        if (!e.toolbar || !e.chooser || rd_or<Ptr>(e.bar) != g.hotbar || !has_child(e.shelf, e.bar) || !has_child(e.toolbar, e.shelf) || !slot_of(e.bar, 0))
            return unmade(e, "its toolbar isn't as expected");
        e.second = make_second(e);
        if (!e.second) return unmade(e, "it could not be made");
        show(e.second, false);
        static bool told[kEditors] = {};
        if (!std::exchange(told[e.logic], true)) swlog("hotbars: the second hotbar is in the %s", e.name);
    }
    if (!alive(e)) { // another interface in the old one's place that nobody told of: found again with the next frame
        static int again = 0;
        if (++again > 20) return unmade(e, "its toolbar keeps changing");
        forget(e);
        return false;
    }
    if (!e.filled) {
        Ptr names = 0;
        if (!game_names(e, names)) return false; // the preferences are known with the first movement of the cursor
        Bars& b = bars(e);
        const bool restore = b.start(read_set(names));
        if (restore) {
            swlog("hotbars: save.xml has an older hotbar of the %s; the one last seen is back", e.name);
            fill(e, e.bar, names, b.main());
        }
        fill(e, e.second, reinterpret_cast<Ptr>(e.names), b.other());
        e.filled = true;
        b.filled();
        save_store();
    }
    return true;
}

// ---- the key ---------------------------------------------------------------------------------------------------------------------
bool game_in_front() {
    DWORD pid = 0;
    const HWND window = GetForegroundWindow();
    return window && GetWindowThreadProcessId(window, &pid) && pid == GetCurrentProcessId();
}
// The key as set now, from the settings file (a change in Controls counts without a restart).
void read_binding(Key& k) {
    const uint64_t now = GetTickCount64();
    if (k.read_ms && now - k.read_ms < 250) return;
    k.read_ms = now;
    k.now = editor_keys::binding(k.action, k.fallback);
    // The shipped key on a row of the game too: the player had it there first, and it keeps doing only that. (The game's rows don't act
    // in the microcontroller editor.)
    if (k.game_first && k.now.key == k.fallback.key && !k.now.modifiers && editor_keys::game_has(k.now)) {
        if (!std::exchange(k.told, true))
            swlog("hotbars: %s is one of the game's own keys here; choose another one for \"%s\" in Settings > Controls", swml_input::format(k.now).c_str(), k.label);
        k.now = {};
    }
}
bool other_keys[256] = {};
// Another key or a mouse button went down since the last look. The first look (start) only notes what is down already.
bool other_used(uint32_t own, bool start) {
    bool used = false;
    for (int vk = 1; vk < 255; ++vk) {
        // The plain Ctrl / Shift / Alt repeat their left or right one.
        if (uint32_t(vk) == own || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) continue;
        const SHORT s = GetAsyncKeyState(vk);
        const bool down = (s & 0x8000) != 0;
        used |= (down && !other_keys[vk]) || (s & 1);
        other_keys[vk] = down;
    }
    return used && !start;
}
Tap::Out read_key(Editor& e, bool allowed) {
    Key& k = e.key;
    read_binding(k);
    KeyInput in;
    in.now = GetTickCount64();
    in.limit = hold_ms.load(std::memory_order_relaxed);
    const SHORT s = k.now.key ? GetAsyncKeyState(int(k.now.key)) : SHORT(0);
    in.down = (s & 0x8000) != 0;
    in.allowed = allowed && k.now.key && game_in_front() && (e.tap.holding() || editor_keys::modifiers_now() == k.now.modifiers);
    in.short_press = (s & 1) && !in.down;
    const bool held = e.tap.holding();
    if (held) in.other = other_used(k.now.key, false);
    const Tap::Out out = e.tap.look(in);
    if (!held && e.tap.holding()) other_used(k.now.key, true);
    return out;
}

// ---- each frame ------------------------------------------------------------------------------------------------------------------
bool logic_open() { return game_state && rd_or<int32_t>(game_state + g.mode) == 9; }
bool inventory_open(const Editor& e) { return rd_or<uint8_t>(e.chooser + g.chooser_open) != 0; }

// The pause menu (Escape) lies over the editor, whose screen goes on underneath. Its own update runs every frame, open or not.
uint64_t paused_ms = 0;
uintptr_t pause_hook(Ptr menu, Ptr traversal, Ptr context, Ptr extra) {
    if (menu && rd_or<Ptr>(menu) == g.pause && rd_or<int32_t>(menu + g.pause_page)) paused_ms = GetTickCount64();
    return original_pause(menu, traversal, context, extra);
}
bool paused() { return paused_ms && GetTickCount64() - paused_ms < 250; }

// The game's hints would be read through the row where the two meet: they go for as long as it is there.
void clear_hints(Editor& e) {
    if (e.shown && !e.hidden_hints && g.hints) {
        const Ptr hints = child_of_class(e.iface, g.hints);
        Ring r{};
        if (!hints || !rd_or<uint8_t>(hints + kVisible) || !ring_at(hints + kChildren, r, 64)) return;
        float right = 0;
        for (uint32_t i = 0; i < r.count; ++i)
            if (const Ptr h = item(r, i); h && rd_or<uint8_t>(h + kVisible) && rd_or<float>(h + kWidth) > 0)
                right = std::max(right, rd_or<float>(hints + kX) + rd_or<float>(h + kX) + rd_or<float>(h + kWidth));
        const float left = row_left(rd_or<float>(e.toolbar + kWidth), rd_or<float>(e.shelf + kX), rd_or<float>(e.shelf + kWidth), rd_or<float>(e.second + kX));
        if (!meets_hints(left, right)) return;
        show(hints, false);
        e.hidden_hints = hints;
    } else if (!e.shown && e.hidden_hints) {
        if (child_of_class(e.iface, g.hints) == e.hidden_hints) show(e.hidden_hints, true);
        e.hidden_hints = 0;
    }
}

void frame(Editor& e, Ptr iface, Ptr context) {
    if (!ready(e, iface, context)) return;
    // One editor at a time: under the MC editor the vehicle editor's screen is still there.
    const bool here = game_state && logic_open() == e.logic && rd_or<uint8_t>(e.toolbar + g.view_open) && (e.logic || !qol_edit::menu_open(iface));
    const bool inventory = here && inventory_open(e);
    if (!inventory) unselect(e.second); // as the game does with its own when the inventory closes
    const Tap::Out key = read_key(e, here && !paused() && !editor_keys::typing(context));
    keep_changes(e);
    if (key.switched) switch_bars(e);
    e.shown = here && (inventory || key.show || (e.shown && left_down)); // not away under a part that is being dragged there
    show(e.second, e.shown);
    clear_hints(e);
}
template <int I> uintptr_t update_hook(Ptr iface, Ptr traversal, Ptr context, Ptr extra) {
    Editor& e = editors[I];
    if (iface && rd_or<Ptr>(iface) == e.interface_vtable) frame(e, iface, context);
    return e.original_update(iface, traversal, context, extra);
}

// ---- the game's own handling, for the second row ---------------------------------------------------------------------------------
// For the length of one call the interface's hotbar is the second row and the preferences' names are its names.
class Lend {
public:
    explicit Lend(Editor& e) : hotbar_(e.iface + e.hotbar_at), names_(preferences + e.names_at), bar_(e.bar) {
        if (!alive(e) || !game_names(e, old_names_)) { hotbar_ = 0; return; }
        put(names_, reinterpret_cast<Ptr>(e.names));
        put(hotbar_, e.second);
    }
    ~Lend() {
        if (!hotbar_) return;
        put(hotbar_, bar_);
        put(names_, old_names_);
    }
    Lend(const Lend&) = delete;
    Lend& operator=(const Lend&) = delete;

private:
    Ptr hotbar_, names_, bar_, old_names_ = 0;
};
Editor& current() { return editors[logic_open() ? 1 : 0]; }
bool usable(const Editor& e) { return e.filled && e.iface && alive(e); }
void remember(Ptr state, Ptr prefs) { game_state = state, preferences = prefs; }
// The second row's slot the mouse button went down on (or up again, after a click); forgotten at the next press or release.
Ptr pressed(const Editor& e) { return usable(e) ? rd_or<Ptr>(e.second + kPressed) : 0; }

void move_hook(Ptr state, Ptr input, Ptr prefs, Ptr a, Ptr b, Ptr mouse, float dx, float dy, int32_t wheel) {
    remember(state, prefs);
    Editor& e = current();
    if (left_down && pressed(e)) { // may start to drag the part out of its slot
        const Lend lent(e);
        return original_move(state, input, prefs, a, b, mouse, dx, dy, wheel);
    }
    original_move(state, input, prefs, a, b, mouse, dx, dy, wheel);
}
void button_hook(Ptr state, Ptr input, Ptr prefs, Ptr a, Ptr b, Ptr mouse, int32_t button, int32_t down) {
    remember(state, prefs);
    if (button == 0) {
        left_down = down == 1;
        // The slot's own button sets it again within the call, if it is the one.
        for (const Editor& e : editors)
            if (usable(e)) put<Ptr>(e.second + kPressed, 0);
    }
    original_button(state, input, prefs, a, b, mouse, button, down);
}
void drop_hook(Ptr hotbar, Ptr input, Ptr context, Ptr names, Ptr entry, uint64_t cursor) {
    original_drop(hotbar, input, context, names, entry, cursor);
    for (Editor& e : editors) {
        if (hotbar != e.bar || !e.shown || !usable(e)) continue;
        NameList second{reinterpret_cast<Ptr>(e.names), uint32_t(kSlots)};
        original_drop(e.second, input, context, reinterpret_cast<Ptr>(&second), entry, cursor);
    }
}
Fill filling(Ptr bar, Ptr entry) {
    Fill f;
    f.selected = rd_or<Ptr>(bar + kSelected) != 0;
    for (int i = 0; i < kSlots; ++i) {
        const Ptr has = rd_or<Ptr>(slot_of(bar, i) + kEntry);
        f.has_room |= !has;
        f.has_part |= has && has == entry;
    }
    return f;
}
void event_hook(Ptr state, Ptr input, Ptr prefs, Ptr a, Ptr b, uint32_t id) {
    remember(state, prefs);
    Editor& e = current();
    auto pass = [&] { original_event(state, input, prefs, a, b, id); };
    if (id == patterns::event_slot_click && usable(e)) {
        const Ptr slot = pressed(e);
        if (!slot) {
            pass();
            if (rd_or<Ptr>(e.bar + kSelected)) unselect(e.second); // one selected slot in both
            return;
        }
        if (inventory_open(e)) {
            {
                const Lend lent(e);
                pass();
            }
            if (rd_or<Ptr>(e.second + kSelected)) unselect(e.bar);
            return;
        }
        // Without the inventory: the part's hotbar becomes the active one, and the part is picked there.
        if (const int i = index_of(e.second, slot); i >= 0) {
            if (!switch_bars(e)) return;
            put(e.bar + kPressed, slot_of(e.bar, i));
            put<Ptr>(e.second + kPressed, 0);
            e.tap.spoil();
        }
        return pass();
    }
    if (id == patterns::event_inventory_double && usable(e) && e.shown) {
        const Ptr entry = inventory_selected(e.chooser);
        if (goes_to_other(filling(e.bar, entry), filling(e.second, entry))) {
            const Lend lent(e);
            return pass();
        }
    }
    pass();
}

// ---- 1 and 2 beside the rows (SDK) -------------------------------------------------------------------------------------------------
void label_event(const swml_ui_event* event, void* user) {
    Editor& e = *static_cast<Editor*>(user);
    if (event->kind == SWML_UI_UNMOUNT) { // the world goes, and the editor's state with it: known again with the next movement of the cursor
        game_state = preferences = 0;
        return forget(e);
    }
    if (event->kind != SWML_UI_UPDATE || !e.filled || e.no_labels) return;
    if (!e.label[0] || !e.label[1]) {
        for (uint32_t n = 0; n < 2; ++n) {
            swml_ui_handle bar = 0;
            swml_ui_info info{};
            info.size = sizeof info;
            if (swml3::ui::find(event->root, "c_ui_component_hotbar", bar, n) != SWML_OK ||
                swml3::api()->ui_inspect(swml_self(), bar, &info) != SWML_OK) return;
            const bool second = info.rect.y > kRow / 2;
            // Left of the first slot, midway to Editor Chat's mute button. The second row has no bar behind it, so its number gets an outline.
            auto d = swml3::ui::description(SWML_UI_LABEL, {-0.032f, 0, 0.04f, 0.048f, SWML_UI_MIDDLE_LEFT}, "");
            d.font_size = 1;
            d.foreground = 0xff141616;
            bool ok = !second || e.outline.create(bar, d, 0.004f) == SWML_OK;
            if (second && ok) e.outline.rect(d.rect);
            d.foreground = 0xffe6e6e6;
            if (!ok || swml3::ui::create(bar, d, e.label[second]) != SWML_OK) {
                static bool told = false;
                if (!std::exchange(told, true)) swlog("hotbars: the rows' numbers could not be made");
                e.no_labels = true; // not again for this interface
                return;
            }
        }
    }
    const int active = bars(e).active;
    if (e.labelled == active) return;
    e.labelled = active;
    swml3::ui::text(e.label[0], active ? "2" : "1");
    swml3::ui::text(e.label[1], active ? "1" : "2");
    e.outline.text(active ? "1" : "2");
}

// ---- install ------------------------------------------------------------------------------------------------------------------------
Ptr slot(Ptr vtable, int index) { return vtable ? rd_or<Ptr>(vtable + size_t(index) * 8) : 0; }
Ptr call_target(Ptr call) {
    int32_t rel = 0;
    return call && rd_or<uint8_t>(call) == 0xE8 && rd(call + 1, rel) ? call + 5 + Ptr(intptr_t(rel)) : 0;
}
// The one match of `pattern` in [start, start + size), or 0.
Ptr find_in(Ptr start, size_t size, const char* pattern) {
    std::vector<int> bytes;
    for (const char* c = pattern; *c;) {
        while (*c == ' ') ++c;
        if (!*c) break;
        bytes.push_back(c[0] == '?' ? -1 : int(std::strtoul(std::string(c, 2).c_str(), nullptr, 16)));
        c += 2;
    }
    std::vector<uint8_t> code(size);
    if (!start || !qol_edit::read_raw(code.data(), start, size)) return 0;
    Ptr found = 0;
    for (size_t at = 0; at + bytes.size() <= size; ++at) {
        size_t i = 0;
        while (i < bytes.size() && (bytes[i] < 0 || code[at + i] == bytes[i])) ++i;
        if (i < bytes.size()) continue;
        if (found) return 0; // twice
        found = start + at;
    }
    return found;
}
size_t field(Ptr at) { // a displacement that can be a field of these objects
    const uint32_t v = at ? rd_or<uint32_t>(at) : 0;
    return v < 0x10000 ? v : 0;
}
// The call of `target` in the first bytes of `function`, and what it is handed: the interface's hotbar and the preferences' names.
bool drop_site(Ptr function, Ptr target, Editor& e) {
    for (Ptr at = function; function && at < function + 0x200; ++at) {
        if (call_target(at) != target) continue;
        const Ptr names = find_in(at - 0x40, 0x40, patterns::list_argument), bar = find_in(at - 7, 7, patterns::hotbar_argument);
        e.names_at = names ? field(names + 3) : 0;
        e.hotbar_at = bar ? field(bar + 3) : 0;
        return e.names_at && e.hotbar_at && e.names_at % 8 == 0 && e.hotbar_at % 8 == 0;
    }
    return false;
}

struct Targets { Ptr move, button, event, drop, pause; };
bool bind(Targets& t, std::string& why) {
    namespace pt = patterns;
    const char* const other = "the game's hotbar code differs from the supported version";
    why = other;
    g.hotbar = native_find_vtable("c_ui_component_hotbar");
    g.chooser = native_find_vtable("c_ui_component_chooser");
    g.hints = native_find_vtable("c_ui_help_popup_container");
    const Ptr hotbar_slot = native_find_vtable("hotbar_slot@c_ui_component_hotbar");
    t.drop = qol_edit::find_quiet(pt::drop);
    g.refresh = reinterpret_cast<Refresh>(qol_edit::find_quiet(pt::refresh));
    const Ptr fill_site = native_find_pattern(pt::fill);
    if (!g.hotbar || !g.chooser || !hotbar_slot || !t.drop || !g.refresh || !fill_site) return false;
    const Ptr build = slot(g.hotbar, 1), slot_build = slot(hotbar_slot, 1);
    if (find_in(slot(g.hotbar, 33), 5, pt::hotbar_pressed) != slot(g.hotbar, 33) || !find_in(build, 0x260, pt::hotbar_slot_size) ||
        !find_in(build, 0x260, pt::hotbar_slot_index) || !find_in(build, 0x260, pt::hotbar_size) || !find_in(slot_build, 0x200, pt::slot_click) ||
        !find_in(slot_build, 0x200, pt::slot_press) || !find_in(slot_build, 0x200, pt::slot_double)) return false;
    const Ptr assign = call_target(t.drop + pt::drop_assign_call);
    const Ptr name = find_in(assign, 0x240, pt::assign_name);
    if (!name || !find_in(assign, 0x240, pt::assign_file) || !find_in(assign, 0x240, pt::assign_logic)) return false;
    g.def_name = field(name + pt::assign_name_data), g.def_name_length = field(name + pt::assign_name_length);
    g.def_hidden = field(fill_site + pt::fill_hidden), g.def_dlc = field(fill_site + pt::fill_dlc);
    g.dlc = reinterpret_cast<DlcInfo>(call_target(fill_site + pt::fill_dlc_call));
    if (!g.def_name || g.def_name_length != g.def_name + 8 || !g.def_hidden || !g.def_dlc || !g.dlc) return false;

    why = "the inventory's code differs from the supported version";
    const Ptr open = find_in(slot(g.chooser, 3), 0x20, pt::chooser_open);
    const Ptr view = find_in(slot(native_find_vtable("c_ui_element_view_container"), 3), 0x60, pt::view_open);
    g.chooser_open = open ? field(open + 3) : 0, g.view_open = view ? field(view + 2) : 0;
    if (!g.chooser_open || !g.view_open) return false;

    why = "the editor's code differs from the supported version";
    const Ptr state = native_find_vtable("c_game_state_vehicle_editor");
    t.move = slot(state, pt::state_mouse_move), t.button = slot(state, pt::state_mouse_button), t.event = slot(state, pt::state_event);
    const Ptr m1 = find_in(t.move, 0x60, pt::game_state_mode), m2 = find_in(t.button, 0xa0, pt::game_state_mode), m3 = find_in(t.event, 0x80, pt::game_state_mode);
    g.mode = m1 ? field(m1 + 2) : 0;
    if (!g.mode || !m2 || !m3 || field(m2 + 2) != g.mode || field(m3 + 2) != g.mode) return false;
    // The MC editor's mouse function: the first call after that comparison.
    Ptr logic_button = 0;
    for (Ptr at = m2 + 7; at < m2 + 0x40 && !logic_button; ++at)
        if (const Ptr to = call_target(at); to > game_base() && to < m2 + 0x4000000 && (find_in(to, 3, "48 8B C4") || rd_or<uint8_t>(to) == 0xE9)) logic_button = to; // (another mod's jump)
    if (!drop_site(t.button, t.drop, editors[0]) || !drop_site(logic_button, t.drop, editors[1])) return false;

    why = "the pause menu's code differs from the supported version";
    g.pause = native_find_vtable("c_ui_pause_menu_interface");
    t.pause = slot(g.pause, 3);
    const Ptr page = find_in(t.pause, 0x20, pt::pause_page);
    g.pause_page = page ? rd_or<uint8_t>(page + 2) : 0;
    if (!g.pause_page) return false;

    why = "the editor's screens differ from the supported version";
    const Ptr composite_update = slot(native_find_vtable("c_ui_element_composite_ext"), 3);
    for (Editor& e : editors) {
        e.interface_vtable = native_find_vtable(e.interface_class);
        e.toolbar_vtable = native_find_vtable(e.toolbar_class);
        const Ptr update = slot(e.interface_vtable, 3);
        bool ok = false; // the interface's own update calls the composite update (as Editor Chat checks)
        for (Ptr at = update; update && at < update + 0x20 && !ok; ++at) ok = call_target(at) == composite_update;
        if (!ok || !e.toolbar_vtable) return false;
    }
    return true;
}

bool unavailable(const char* why) {
    swlog("hotbars: off, %s", why);
    qol::status(qol::hotbars, "unavailable: %s", why);
    return false;
}
} // namespace

bool install() {
    if (dedicated_server()) {
        qol::status(qol::hotbars, "off on a dedicated server");
        return false;
    }
    Editor &vehicle = editors[0], &logic = editors[1];
    vehicle.name = "vehicle editor", logic.name = "microcontroller editor";
    vehicle.interface_class = "c_ui_vehicle_editor_interface", logic.interface_class = "c_ui_microprocessor_editor_interface";
    vehicle.toolbar_class = "c_ui_vehicle_editor_bottom_toolbar", logic.toolbar_class = "c_ui_vehicle_editor_microprocessor_component_toolbar";
    logic.logic = true;
    vehicle.key.action = "editor_qol.hotbar_vehicle", vehicle.key.label = "Switch Hotbar (Vehicle)";
    logic.key.action = "editor_qol.hotbar_logic", logic.key.label = "Switch Hotbar (Logic)";
    vehicle.key.game_first = true;
    vehicle.key.fallback = {'R', 0}, logic.key.fallback = {VK_CAPITAL, 0};
    for (Editor& e : editors) read_binding(e.key);

    if (!swml2::api() || !swml3::api()) return unavailable("this SWML is too old (update SWML)");
    if (!qol_edit::resolve("hotbars")) return unavailable("the game's interface code differs from the supported version");
    Targets t{};
    std::string why;
    if (!bind(t, why)) return unavailable(why.c_str());
    settings_follow(&read_live);
    read_live();
    load_store();

    swml_handle watch[kEditors] = {};
    for (int i = 0; i < kEditors; ++i)
        if (swml3::ui::watch(editors[i].interface_class, &label_event, &editors[i], watch[i]) != SWML_OK) {
            swml3::ui::unwatch(watch[0]);
            return unavailable("the editor's screens can't be observed");
        }
    // The interface updates last: without them nothing is made, and the other hooks pass every call on.
    if (!hook_address(t.move, reinterpret_cast<void*>(&move_hook), reinterpret_cast<void**>(&original_move)) ||
        !hook_address(t.button, reinterpret_cast<void*>(&button_hook), reinterpret_cast<void**>(&original_button)) ||
        !hook_address(t.event, reinterpret_cast<void*>(&event_hook), reinterpret_cast<void**>(&original_event)) ||
        !hook_address(t.drop, reinterpret_cast<void*>(&drop_hook), reinterpret_cast<void**>(&original_drop)) ||
        !hook_address(t.pause, reinterpret_cast<void*>(&pause_hook), reinterpret_cast<void**>(&original_pause)) ||
        !hook_address(slot(vehicle.interface_vtable, 3), reinterpret_cast<void*>(&update_hook<0>), reinterpret_cast<void**>(&vehicle.original_update)) ||
        !hook_address(slot(logic.interface_vtable, 3), reinterpret_cast<void*>(&update_hook<1>), reinterpret_cast<void**>(&logic.original_update))) {
        for (swml_handle& w : watch) swml3::ui::unwatch(w);
        return unavailable("could not hook the game");
    }
    editor_keys::Where where{};
    for (Editor& e : editors) where = editor_keys::add_row(e.key.action, e.key.label, e.key.fallback);
    swlog("hotbars: on (keys %s and %s, %s; hotbar +0x%zx / +0x%zx, names +0x%zx / +0x%zx, state +0x%zx)", swml_input::format(vehicle.key.now).c_str(),
          swml_input::format(logic.key.now).c_str(), editor_keys::where_text(where), vehicle.hotbar_at, logic.hotbar_at, vehicle.names_at, logic.names_at, g.mode);
    qol::status(qol::hotbars, "on");
    return true;
}
} // namespace hotbars

#include "editor_column.h"
#include "column_fit.h"
#include "build_area/native_patterns.h"
#include "save_folders/native_patterns.h"
#include "settings_copy/native_patterns.h"

#include "game.h"
#include "hooks.h"
#include "log.h"
#include "native_ui_signatures.h"
#include "resolve.h"

#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace editor_column {
namespace {
using Ptr = uintptr_t;
struct GameString { char* data; uint32_t len, cap; };
struct Ring { Ptr data; uint32_t capacity, head, count; };

using ToggleButton = Ptr (*)(Ptr unused, float x, float y, uint32_t anchor, GameString* icon, uint32_t event,
                             uint32_t kind, Ptr bound);
using AddChild = Ptr (*)(Ptr parent, Ptr context, Ptr child);
using IconCtor = Ptr (*)(Ptr self, float x, float y, float size, uint32_t anchor, GameString* icon, uint32_t colour, uint32_t colour2, uint32_t flag);
using Release = void (*)(Ptr self, Ptr input, Ptr context, Ptr events);
using BoxUpdate = void (*)(Ptr box, Ptr traversal, Ptr context, Ptr extra);
using RoundedResize = void (*)(Ptr self, Ptr context, float width, float height);
using Reserve = void (*)(GameString*, uint32_t);
using GameNew = Ptr (*)(size_t);
using CapsuleTooltip = Ptr (*)(Ptr self, float, float, float, float, uint32_t color, int32_t style);
using AttachTooltip = Ptr (*)(Ptr button, Ptr context, Ptr capsule);
using ToolTooltip = Ptr (*)(Ptr self, GameString* title, GameString* body, float width);
using TooltipContent = void (*)(Ptr capsule, Ptr context, Ptr content);
using StateSet = void (*)(Ptr state, uint8_t on);
using StateGet = uint8_t (*)(Ptr state);

constexpr size_t kX = 0x08, kY = 0x0c, kWidth = 0x10, kHeight = 0x14, kAnchor = 0x18, kVisible = 0x1c, kParent = 0x20;
constexpr size_t kChildren = 0x30;
constexpr size_t kBoxColumn = 0x60, kColumnBackground = 0x58, kColumnFirst = 0x60, kColumnLast = 0xa8;
constexpr uint32_t kMiddleLeft = 3, kCentre = 4, kMiddleRight = 5;
constexpr size_t kEnabled = 0xa0, kHovered = 0x1d, kToggleState = 0x100;
constexpr size_t kSlotRelease = 18, kSlotRoundedResize = 34, kSlotUpdate = 3, kVtableCopySlots = 64;
constexpr uint32_t kTooltipColor = 0xff27292a;
constexpr float kToolbar = 0.14f, kMargin = 0.02f; // the editor's top and bottom toolbars are 0.14 high

struct Natives {
    ToggleButton toggle_button{};
    AddChild add_child{};
    RoundedResize rounded_resize{};
    Reserve reserve{};
    GameNew game_new{};
    CapsuleTooltip capsule_tooltip{};
    AttachTooltip attach_tooltip{};
    ToolTooltip tool_tooltip{};
    TooltipContent tooltip_content{};
    Release release{};
    IconCtor icon_ctor{}; // only for make(): the column does without
} g;
BoxUpdate original_box_update{};
Ptr image_begin = 0, image_end = 0, vt_toggle = 0, vt_rounded = 0, vt_icon = 0;

std::mutex rows_lock;
std::vector<Row> rows;     // registered rows, in order
std::once_flag once;
bool ready = false;

// UI thread.
struct Column {
    Ptr column = 0;           // the column these were read from: another one (a new editor) starts over
    Stock stock;
    std::vector<float> stock_y; // each game row's own y
    bool known = false;
    std::vector<Ptr> buttons; // per row (0: not made, or failed)
    std::vector<bool> failed;
};
std::unordered_map<Ptr, Column> columns; // per settings box
std::unordered_map<Ptr, size_t> button_row; // button -> row index
std::unordered_map<Ptr, void (*)()> singles; // make()'s buttons -> what a click does

struct VtableCopy {
    std::array<Ptr, kVtableCopySlots + 1> slots{};
    Ptr table() { return reinterpret_cast<Ptr>(&slots[1]); }
} button_table;

// ---- guarded memory ------------------------------------------------------------------------------
bool read_raw(void* out, Ptr from, size_t size) {
    if (!from) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(from), size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool rd(Ptr at, T& out) { return read_raw(&out, at, sizeof(T)); }
template <class T> T rd_or(Ptr at, T fallback = {}) { T v{}; return rd(at, v) ? v : fallback; }
bool in_image(Ptr p) { return p >= image_begin && p < image_end; }
void set_float(Ptr at, float value) {
    if (rd_or<float>(at) != value) *reinterpret_cast<float*>(at) = value;
}

std::string type_name(Ptr table) {
    if (!in_image(table)) return {};
    Ptr col = rd_or<Ptr>(table - 8);
    uint32_t signature = 0, type_rva = 0, self_rva = 0;
    if (!in_image(col) || !rd(col, signature) || signature != 1 || !rd(col + 12, type_rva) || !rd(col + 20, self_rva) ||
        image_begin + self_rva != col) return {};
    char buffer[160]{};
    if (!read_raw(buffer, image_begin + type_rva + 0x10, sizeof buffer - 1)) return {};
    return buffer;
}
bool is_column(Ptr object) {
    static Ptr known = 0;
    const Ptr table = rd_or<Ptr>(object);
    if (!table) return false;
    if (table == known) return true;
    const std::string name = type_name(table);
    if (name != ".?AUsettings_box@c_ui_vehicle_editor_settings_box@@" &&
        name != ".?AVsettings_box@c_ui_vehicle_editor_settings_box@@") return false;
    known = table;
    return true;
}
bool has_child(Ptr parent, Ptr object) {
    Ring ring{};
    if (!rd(parent + kChildren, ring) || ring.count > ring.capacity || ring.count > 4096 || (ring.count && !ring.data))
        return false;
    for (uint32_t i = 0; i < ring.count; ++i)
        if (rd_or<Ptr>(ring.data + (uint64_t(ring.head) + i) % ring.capacity * 8) == object) return true;
    return false;
}

bool state_interface_ok(Ptr secondary_table) {
    uint8_t set[4]{}, get[5]{};
    return read_raw(set, rd_or<Ptr>(secondary_table), 4) && read_raw(get, rd_or<Ptr>(secondary_table + 8), 5) &&
        !std::memcmp(set, "\x88\x51\x28\xC3", 4) &&
        (!std::memcmp(get, "\x0F\xB6\x41\x28\xC3", 5) || !std::memcmp(get, "\x8A\x41\x28\xC3", 4));
}

// ---- the buttons ---------------------------------------------------------------------------------
GameString make_string(const char* text) {
    GameString s{};
    const auto n = uint32_t(std::strlen(text));
    g.reserve(&s, n + 1);
    if (!s.data || s.cap < n + 1) return {};
    std::memcpy(s.data, text, n + 1);
    s.len = n;
    return s;
}
void release_hook(Ptr self, Ptr input, Ptr context, Ptr events) {
    const bool click = rd_or<uint8_t>(self + kEnabled) && rd_or<uint8_t>(self + kHovered);
    g.release(self, input, context, events);
    if (!click) return;
    if (const auto one = singles.find(self); one != singles.end()) {
        if (one->second) one->second();
        return;
    }
    const auto row = button_row.find(self);
    if (row == button_row.end()) return;
    void (*pressed)() = nullptr;
    {
        std::lock_guard guard(rows_lock);
        if (row->second < rows.size()) pressed = rows[row->second].pressed;
    }
    if (pressed) pressed();
}
bool prepare_table() {
    for (size_t i = 0; i <= kVtableCopySlots; ++i)
        if (!rd(vt_toggle - 8 + i * 8, button_table.slots[i])) return false;
    button_table.slots[1 + kSlotRelease] = reinterpret_cast<Ptr>(&release_hook);
    return true;
}
Ptr make_button(Ptr column, Ptr context, float y, const Row& row, uint32_t anchor = 2 /*top right, as the column's own*/, bool above = false, bool top_bar = false) {
    auto icon = make_string(row.icon);
    if (!icon.data) return 0;
    const Ptr button = g.toggle_button(0, 0.f, y, anchor, &icon, 0 /*no editor event*/, top_bar ? 0 : above ? 1 : 3 /*its line above or below, as in the bars; or at its right, as in the column*/, 0);
    if (!button || rd_or<Ptr>(button) != vt_toggle || !state_interface_ok(rd_or<Ptr>(button + kToggleState))) {
        if (button) *reinterpret_cast<uint8_t*>(button + kVisible) = 0; // no dead button on screen
        return 0;
    }
    g.add_child(column, context, button);
    // A tooltip to the left, made as the column makes its own; or above / below, as the bottom / top toolbars make them.
    const Ptr capsule = g.game_new(0xa8);
    if (top_bar) g.capsule_tooltip(capsule, 0.07f, -0.119f, 0.f, 0.f, kTooltipColor, 1);
    else if (above) g.capsule_tooltip(capsule, 0.07f, -0.021f, 0.f, 0.f, kTooltipColor, 0);
    else g.capsule_tooltip(capsule, 0.021f, -0.07f, 0.f, 0.f, kTooltipColor, 2);
    const Ptr tooltip = g.attach_tooltip(button, context, capsule);
    const Ptr content = g.game_new(0xa0);
    auto title = make_string(row.title);
    auto body = make_string(row.body);
    g.tool_tooltip(content, &title, &body, 0.56f);
    g.tooltip_content(tooltip, context, content);
    *reinterpret_cast<Ptr*>(button) = button_table.table();
    return button;
}
void show_lit(Ptr button, bool on) {
    const Ptr state = button + kToggleState;
    const Ptr state_table = rd_or<Ptr>(state);
    auto get = reinterpret_cast<StateGet>(rd_or<Ptr>(state_table + 8));
    auto set = reinterpret_cast<StateSet>(rd_or<Ptr>(state_table));
    if (in_image(reinterpret_cast<Ptr>(get)) && in_image(reinterpret_cast<Ptr>(set)) && (get(state) != 0) != on)
        set(state, on ? 1 : 0);
}

std::vector<Ptr> native_rows(Ptr column) {
    std::vector<Ptr> out;
    for (size_t at = kColumnFirst; at <= kColumnLast; at += 8) {
        const Ptr row = rd_or<Ptr>(column + at);
        if (!row || !in_image(rd_or<Ptr>(row))) continue; // an empty slot or no UI element there
        out.push_back(row);
    }
    std::stable_sort(out.begin(), out.end(), [](Ptr a, Ptr b) { return rd_or<float>(a + kY) > rd_or<float>(b + kY); });
    if (out.size() < 2 || rd_or<Ptr>(out.back()) != vt_toggle || rd_or<Ptr>(column + kColumnLast) != out.back()) return {};
    return out;
}
// The column as the game made it: its rows' own y (kept, so rows needn't be evenly spaced), their average pitch, the
// height under the last row and the settings box's y.
bool read_stock(Ptr box, Ptr column, const std::vector<Ptr>& native, Stock& s, std::vector<float>& ys) {
    ys.clear();
    for (const Ptr row : native) ys.push_back(rd_or<float>(row + kY));
    s.rows = int(native.size());
    s.first = ys.front();
    s.pitch = (ys.front() - ys.back()) / float(native.size() - 1);
    s.pad = rd_or<float>(column + kHeight) + ys.back(); // 0.165 on the stock layout
    s.box_y = rd_or<float>(box + kY);
    for (size_t i = 1; i < ys.size(); ++i)
        if (!(ys[i] < ys[i - 1])) return false; // top to bottom
    return s.pitch > 0.05f && s.pitch < 0.5f && s.pad > 0.f && s.pad < 0.5f && std::isfinite(s.box_y);
}
// Logged once per reason: a column this code leaves alone, and why.
void skipped(const char* why) {
    static std::string logged;
    if (logged.find(why) != std::string::npos) return;
    logged += why;
    logged += '|';
    swlog("editor column: the game's column is left as it is (%s); no extra rows", why);
}

void update_column(Ptr box, Ptr context) {
    const Ptr column = rd_or<Ptr>(box + kBoxColumn);
    if (!column || !is_column(column)) return skipped("not the settings column");
    const Ptr background = rd_or<Ptr>(column + kColumnBackground);
    if (!background || rd_or<Ptr>(background) != vt_rounded) return skipped("its background isn't a rounded rectangle");
    const auto native = native_rows(column);
    if (native.empty()) return skipped("its last row isn't the Editor Warnings toggle");
    Column& c = columns[box];
    if (c.column != column) { // a new settings box at a freed one's address: nothing of the old one holds
        for (const Ptr b : c.buttons) button_row.erase(b);
        c = Column{};
        c.column = column;
    }
    if (!c.known) {
        if (!read_stock(box, column, native, c.stock, c.stock_y)) {
            char why[160];
            std::snprintf(why, sizeof why, "rows %zu, top %.3f, bottom %.3f, column %.3f high, box at %.3f",
                          native.size(), rd_or<float>(native.front() + kY), rd_or<float>(native.back() + kY),
                          rd_or<float>(column + kHeight), rd_or<float>(box + kY));
            return skipped(why);
        }
        c.known = true;
    }
    std::vector<Row> wanted;
    {
        std::lock_guard guard(rows_lock);
        wanted = rows;
    }
    c.buttons.resize(wanted.size(), 0);
    c.failed.resize(wanted.size(), false);
    // The interface the box sits in, if the box is anchored as expected: then the column is kept between the bars.
    Space space{1e6f, 0, 0, 0};
    const Ptr iface = rd_or<Ptr>(box + kParent);
    const float iface_h = iface ? rd_or<float>(iface + kHeight) : 0.f;
    if (rd_or<uint32_t>(box + kAnchor) == kMiddleRight && iface_h > 0.5f && iface_h < 100.f)
        space = {iface_h, kToolbar, kToolbar, kMargin};
    const Layout l = fit(c.stock, space, int(wanted.size()));
    // The game's rows keep their own spacing, scaled when the column has to close up.
    if (native.size() != c.stock_y.size()) return skipped("its rows changed");
    const float scale = l.pitch / c.stock.pitch;
    for (size_t i = 0; i < native.size(); ++i) set_float(native[i] + kY, l.first + (c.stock_y[i] - c.stock.first) * scale);
    for (size_t i = 0; i < wanted.size(); ++i) {
        const float y = l.first + (c.stock_y.back() - c.stock.first) * scale - float(i + 1) * l.pitch;
        Ptr& button = c.buttons[i];
        if (button && (rd_or<Ptr>(button) != button_table.table() || !has_child(column, button))) {
            button_row.erase(button);
            button = 0;
        }
        if (!button && !c.failed[i]) {
            button = make_button(column, context, y, wanted[i]);
            if (!button) {
                c.failed[i] = true;
                swlog("editor column: could not add the %s button", wanted[i].title);
                if (wanted[i].failed) wanted[i].failed();
                continue;
            }
            button_row[button] = i;
        }
        if (!button) continue;
        set_float(button + kY, y);
        if (wanted[i].lit) show_lit(button, wanted[i].lit());
    }
    if (rd_or<float>(background + kHeight) != l.height)
        g.rounded_resize(background, context, rd_or<float>(background + kWidth), l.height);
    set_float(column + kHeight, l.height);
    set_float(box + kHeight, l.height);
    set_float(box + kY, l.box_y);
}
void box_update_hook(Ptr box, Ptr traversal, Ptr context, Ptr extra) {
    update_column(box, context);
    original_box_update(box, traversal, context, extra);
}

Ptr find(const char* who, const char* name) { // the first form that matches (a name can have two)
    for (const auto& p : build_area::patterns::all)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = native_find_pattern(p.bytes)) return at;
    swlog("%s: game code \"%s\" not found (game updated?)", who, name);
    return 0;
}
Ptr shared(const char* name) {
    for (const auto& p : esc::patterns::all) // the first form that matches (a name can have two)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = native_find_pattern(p.bytes)) return at;
    return 0;
}
bool install_once(const char* who) {
    image_begin = game_base();
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image_begin);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image_begin + dos->e_lfanew);
    image_end = image_begin + nt->OptionalHeader.SizeOfImage;
    const Ptr release = find(who, "toggle_release"), box_update = find(who, "box_update");
    g.toggle_button = reinterpret_cast<ToggleButton>(find(who, "toggle_button"));
    g.add_child = reinterpret_cast<AddChild>(find(who, "add_child"));
    g.reserve = reinterpret_cast<Reserve>(shared("string_reserve"));
    g.game_new = reinterpret_cast<GameNew>(shared("game_new"));
    g.capsule_tooltip = reinterpret_cast<CapsuleTooltip>(shared("capsule_tooltip"));
    g.attach_tooltip = reinterpret_cast<AttachTooltip>(shared("attach_tooltip"));
    g.tool_tooltip = reinterpret_cast<ToolTooltip>(shared("tool_tooltip"));
    g.tooltip_content = reinterpret_cast<TooltipContent>(shared("tooltip_content"));
    Ptr rounded_resize = 0;
    for (const auto& s : kNativeUiSignatures)
        if (!std::strcmp(s.name, "rounded_resize")) rounded_resize = native_find_pattern(s.pattern);
    vt_toggle = native_find_vtable("c_ui_element_point_button_toggle");
    vt_rounded = native_find_vtable("c_ui_element_rounded_rectangle");
    const Ptr vt_box = native_find_vtable("c_ui_vehicle_editor_settings_box");
    if (!release || !box_update || !g.toggle_button || !g.add_child || !g.reserve || !g.game_new || !g.capsule_tooltip ||
        !g.attach_tooltip || !g.tool_tooltip || !g.tooltip_content || !rounded_resize || !vt_toggle || !vt_rounded ||
        !vt_box)
        return false;
    // The classes' own slots must be the functions the patterns found.
    if (rd_or<Ptr>(vt_toggle + kSlotRelease * 8) != release || rd_or<Ptr>(vt_box + kSlotUpdate * 8) != box_update ||
        rd_or<Ptr>(vt_rounded + kSlotRoundedResize * 8) != rounded_resize) {
        swlog("%s: the editor column's classes differ from the supported version", who);
        return false;
    }
    g.rounded_resize = reinterpret_cast<RoundedResize>(rounded_resize);
    namespace sf = save_folders::patterns;
    if (const Ptr site = native_find_pattern(sf::new_card_icon_site)) { // (its call of the icon's constructor)
        const Ptr call = site + sf::icon_ctor_call;
        int32_t rel = 0;
        if (rd_or<uint8_t>(call) == 0xE8 && rd(call + 1, rel) && in_image(call + 5 + Ptr(intptr_t(rel)))) g.icon_ctor = reinterpret_cast<IconCtor>(call + 5 + Ptr(intptr_t(rel)));
    }
    vt_icon = native_find_vtable("c_ui_element_icon");
    g.release = reinterpret_cast<Release>(release);
    if (!prepare_table()) return false;
    return hook_address(box_update, reinterpret_cast<void*>(&box_update_hook), reinterpret_cast<void**>(&original_box_update));
}
} // namespace

int add(const Row& row) {
    std::lock_guard guard(rows_lock);
    if (rows.size() >= 8) return -1;
    rows.push_back(row);
    return int(rows.size() - 1);
}

bool install(const char* who) {
    std::call_once(once, [&] { ready = install_once(who); });
    return ready;
}

Made make(uintptr_t parent, uintptr_t context, float right, const Single& s) {
    Made m;
    if (!ready || !g.icon_ctor || !vt_icon) return m;
    Row row;
    row.icon = s.icon, row.title = s.title, row.body = s.body;
    m.button = make_button(parent, context, 0.f, row, kMiddleLeft, true);
    if (!m.button) return m;
    singles[m.button] = s.pressed;
    set_float(m.button + kX, right - rd_or<float>(m.button + kWidth));
    const Ptr badge = g.game_new(0xa0);
    auto name = make_string(s.badge);
    if (!badge || !name.data) return m;
    g.icon_ctor(badge, 0.022f, -0.022f, 0.06f, kCentre, &name, s.badge_colour, 0, 1);
    if (rd_or<Ptr>(badge) != vt_icon) return m;
    g.add_child(m.button, context, badge);
    m.badge = badge;
    return m;
}
Made make_top(uintptr_t parent, uintptr_t context, float x, const Single& s) {
    Made m;
    if (!ready) return m;
    Row row;
    row.icon = s.icon, row.title = s.title, row.body = s.body;
    m.button = make_button(parent, context, 0.f, row, kMiddleLeft, false, true);
    if (!m.button) return m;
    singles[m.button] = s.pressed;
    set_float(m.button + kX, x);
    return m;
}
bool alive(uintptr_t parent, const Made& m) {
    return m.button && rd_or<Ptr>(m.button) == button_table.table() && has_child(parent, m.button);
}
void set(const Made& m, bool lit, bool badge) {
    show_lit(m.button, lit);
    const uint8_t on = badge ? 1 : 0;
    if (m.badge && rd_or<Ptr>(m.badge) == vt_icon && rd_or<uint8_t>(m.badge + kVisible) != on) *reinterpret_cast<uint8_t*>(m.badge + kVisible) = on;
}
void forget(const Made& m) { singles.erase(m.button); }
} // namespace editor_column

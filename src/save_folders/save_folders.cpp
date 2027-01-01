#include "save_folders.h"
#include "folders.h"
#include "folder_picture.h"
#include "native_patterns.h"
#include "build_time/build_time.h"
#include "build_time/native_patterns.h"
#include "qol_status.h"
#include "settings_copy/native_patterns.h"
#include "native_ui_signatures.h"

#include "hooks.h"
#include "log.h"
#include "resolve.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace save_folders {
namespace {
using Ptr = uintptr_t;
struct GameString { char* data; uint32_t len, cap; };
struct Ring { Ptr data; uint32_t capacity, head, count; };

// ---- layout ----------------------------------------------------------------------------------------------------------
// Element base: position, size, anchor, visible flag, parent; composite children ring.
constexpr size_t kX = 0x08, kY = 0x0c, kWidth = 0x10, kHeight = 0x14, kAnchor = 0x18, kParent = 0x20;
constexpr size_t kChildren = 0x30;
constexpr size_t kSlotVisible = 30;
constexpr size_t kGridPressedSlot = 33;
constexpr size_t kGridCards = 0x58;      // ring of cards
constexpr size_t kGridSelected = 0xa0;   // the card last clicked
constexpr size_t kGridGroups = 0xd8;     // the editor's group list
constexpr size_t kGridDropdown = 0xe8;   // the group dropdown
constexpr size_t kDropValues = 0xa0, kDropSelected = 0xd0;
constexpr size_t kCardKind = 0xb0, kCardA4 = 0xb8, kCardStamp = 0xc0, kCardName = 0xc8, kCardFile = 0xe8,
                 kCardPng = 0xf8, kCardRemove = 0x119, kCardGroup = 0x120, kCardKey = 0x130;
constexpr size_t kCardBack = 0x58, kCardNameRow = 0x70, kCardDateRow = 0x78, kCardPicture = 0x108;
constexpr size_t kGridNewRect = 0x70, kGridNewIcon = 0x78;
constexpr size_t kRectNormal = 0x68, kRectHover = 0x6c, kRectPressed = 0x70;
constexpr size_t kIconColour = 0x88, kIconColour2 = 0x8c, kIconFlag = 0x94;
constexpr size_t kRowStyle = 0x90, kRowSize = 0xb8;
// Views: the Save menu's grid; the Load menu's active tab and its tabs, each with its grid.
constexpr size_t kSaveViewGrid = 0xa0;
constexpr size_t kLoadTab = 0xe0;
constexpr size_t kLoadTabs[] = {0x90, 0x98, 0xa0, 0xa8, 0xb0};
constexpr size_t kTabGrid = 0xa0;
constexpr size_t kGroupSize = 0x28, kGroupNames = 0x10, kNameSize = 0x10;
constexpr uint32_t kOpenNewGroup = 4, kNewGroup = 5, kDeleteGroup = 7, kSaveNewName = 0x0a, kSaveCard = 0x0c,
                   kLoadCard = 0x11;
constexpr size_t kEditorActionSlot = 20, kLoadFillSlot = 39, kGridVisibleSlot = 30;
constexpr size_t kGridHeader = 0x108, kGridPlus = 0xf0, kGridTrash = 0xf8;
// Actions of the path's links (outside the editor's own 2..0x91): kPathAction + link slot.
constexpr uint32_t kPathAction = 0x7a00;
constexpr int kPathSlots = 4;

constexpr uint32_t kTextWhite = 0xffe6e6e6;                // the cards' own text colour (0xAABBGGRR)
constexpr uint32_t kOrange = 0xff5c82d6;                   // the menus' title colour, 214/130/92
constexpr uint32_t kDeckRim1 = 0xff505050, kDeckFill1 = 0xff2c2a28, kDeckRim2 = 0xff404040, kDeckFill2 = 0xff22201e;
constexpr const char* kFolderIcon = "group_category";      // the game's group icon (the cards' Set Group button)
constexpr const char* kNewKey = "\x01\x01" "a";             // sorts before every folder ("\x01" + path)
constexpr const char* kBackKey = "\x01\x01" "b";
constexpr const char* kNowhere = "\x02";                   // a group string no group has: the card is hidden

// ---- natives ---------------------------------------------------------------------------------------------------------
using GameNew = Ptr (*)(size_t);
using Reserve = void (*)(GameString*, uint32_t);
using GridAdd = Ptr (*)(Ptr grid, Ptr context, Ptr name, Ptr a4, Ptr stamp, Ptr xml, Ptr png, Ptr a8, Ptr a9, Ptr a10,
                        Ptr a11);
using Relayout = void (*)(Ptr grid, Ptr context);
using SaveFill = void (*)(Ptr view, Ptr context, uint64_t clear);
using LoadFill = void (*)(Ptr view, Ptr context, uint64_t clear);
using DropdownFill = void (*)(Ptr grid, Ptr context, Ptr groups);
using DropdownSelect = void (*)(Ptr dropdown, Ptr context, int32_t value);
using RingAppend = Ptr (*)(Ptr ring);
using RingRemove = void (*)(Ptr ring, uint32_t index);
using RowCtor = Ptr (*)(Ptr self, float x, float y, float w, float h, uint32_t anchor, GameString* icon,
                        GameString* text, uint32_t align, uint32_t back, uint32_t fore, float a, float b, uint32_t c);
using RowText = void (*)(Ptr self, Ptr context, GameString* text);
using RectCtor = Ptr (*)(Ptr self, float x, float y, float w, float h, uint32_t anchor, uint32_t action, uint32_t normal,
                         uint32_t hover, uint32_t pressed, uint32_t flag);
using IconCtor = Ptr (*)(Ptr self, float x, float y, float size, uint32_t anchor, GameString* icon, uint32_t colour,
                         uint32_t colour2, uint32_t flag);
using AddChild = Ptr (*)(Ptr parent, Ptr context, Ptr child);
using Visible = void (*)(Ptr self, Ptr context, uint64_t shown);
using TextCtor = Ptr (*)(Ptr self, float x, float y, float w, float h, uint32_t anchor, GameString* text, uint32_t align,
                         uint32_t colour, float scale, float spacing, uint8_t auto_height);
using TextSet = void (*)(Ptr self, Ptr context, const GameString* text);
using TextLayout = void (*)(Ptr self, Ptr context);
using ButtonResize = void (*)(Ptr self, Ptr context, float w, float h);
constexpr size_t kSlotResize = 34;
using Action = void (*)(Ptr editor, Ptr a1, Ptr a2, Ptr a3, Ptr a4, Ptr action);

struct Natives {
    GameNew game_new{};
    Reserve reserve{};
    GridAdd grid_add{};
    Relayout relayout{};
    DropdownFill dropdown_fill{};
    DropdownSelect dropdown_select{};
    RingAppend group_append{}, name_append{};
    RingRemove group_remove{}, name_remove{};
    RowCtor row_ctor{};
    RowText row_text{};
    RectCtor rect_ctor{};
    IconCtor icon_ctor{};
    AddChild add_child{};
    TextCtor text_ctor{};
    TextSet text_set{};
    TextLayout text_layout{};
    ButtonResize button_resize{};
    SaveFill save_fill{};   // the game's entry (through our hook)
    LoadFill load_fill{};
} g;
Relayout original_relayout{};
SaveFill original_save_fill{};
LoadFill original_load_fill{};
Action original_action{};

Ptr image_begin = 0, image_end = 0;
Ptr grid_vtable = 0, card_vtable = 0, row_vtable = 0, rect_vtable = 0, icon_vtable = 0, picture_vtable = 0;
Ptr save_view_vtable = 0, load_view_vtable = 0, text_vtable = 0;
Visible original_grid_visible{};
using MakeSortButton = Ptr (*)(Ptr unused, Ptr context, GameString* icon, GameString* tooltip, uint32_t flags);
using Pressed = void (*)(Ptr grid, Ptr context, Ptr element);
MakeSortButton make_sort_button{};
using TooltipShow = void (*)(Ptr tooltip);
using HoverLook = void (*)(Ptr button, Ptr context);
TooltipShow tooltip_show{}; // set only when everything pass_hover uses was found
Ptr point_button_vtable = 0, tooltip_vtable = 0;
constexpr size_t kSlotHoverOn = 15, kSlotHoverOff = 16;
Pressed original_pressed{};
struct SortFields { size_t none = 0, atoz = 0, search = 0, mode = 0; } sort_fields;
enum class Sort : uint8_t { none, atoz, folders };
struct SortButton {
    Sort sort = Sort::none;
    Ptr none = 0, atoz = 0, folders = 0, search = 0, row = 0; // the buttons and the search box as made (one set per grid build; folders: 0 in a grid without any)
};
std::unordered_map<Ptr, SortButton> sort_buttons; // by grid
std::atomic<bool> active{false};
std::recursive_mutex lock; // the menus' hooks call each other (a fill lays out, an action fills)

// ---- guarded memory --------------------------------------------------------------------------------------------------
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
template <class T> bool wr(Ptr at, const T& v) { return write_raw(at, &v, sizeof v); }
bool in_image(Ptr p) { return p >= image_begin && p < image_end; }
bool is(Ptr object, Ptr vtable) { return object && vtable && rd_or<Ptr>(object) == vtable; }
template <class F> F slot(Ptr object, size_t index) {
    const Ptr table = rd_or<Ptr>(object);
    const Ptr fn = in_image(table) ? rd_or<Ptr>(table + index * 8) : 0;
    return in_image(fn) ? reinterpret_cast<F>(fn) : nullptr;
}

bool read_string(Ptr at, std::string& out) {
    GameString s{};
    out.clear();
    if (!rd(at, s)) return false;
    if (!s.len) return true;
    if (!s.data || s.len >= s.cap || s.cap > (1u << 16)) return false;
    out.resize(s.len);
    return read_raw(out.data(), reinterpret_cast<Ptr>(s.data), s.len);
}
std::string string_at(Ptr at) {
    std::string s;
    read_string(at, s);
    return s;
}
// Write into a game string the game owns (a card's or a group's), in the game's allocator.
bool set_string(Ptr at, const std::string& text) {
    const auto n = uint32_t(text.size());
    auto* s = reinterpret_cast<GameString*>(at);
    g.reserve(s, n + 1);
    GameString now{};
    if (!rd(at, now) || !now.data || now.cap < n + 1) return false;
    if (!write_raw(reinterpret_cast<Ptr>(now.data), text.c_str(), n + 1)) return false;
    return wr(at + offsetof(GameString, len), n);
}
// A temporary in the game's allocator, for the native calls that take one over and free it.
bool make_string(const std::string& text, GameString& out) {
    out = {};
    const auto n = uint32_t(text.size());
    g.reserve(&out, n + 1);
    if (!out.data || out.cap < n + 1) return false;
    std::memcpy(out.data, text.c_str(), n + 1);
    out.len = n;
    return true;
}
// A string the callee only copies.
GameString borrowed(const std::string& s) {
    return {const_cast<char*>(s.c_str()), uint32_t(s.size()), uint32_t(s.size() + 1)};
}

bool read_ring(Ptr at, Ring& ring, uint32_t limit) {
    if (!rd(at, ring)) return false;
    if (!ring.count) return true;
    return ring.data && ring.capacity && ring.count <= ring.capacity && ring.capacity <= limit;
}
Ptr ring_item(const Ring& ring, uint32_t i, size_t size) {
    return ring.data + ((uint64_t(ring.head) + i) % ring.capacity) * size;
}
template <class F> bool each_child(Ptr element, F&& f) {
    Ring ring{};
    if (!read_ring(element + kChildren, ring, 4096)) return false;
    for (uint32_t i = 0; i < ring.count; ++i) f(rd_or<Ptr>(ring_item(ring, i, 8)));
    return true;
}
bool has_child(Ptr element, Ptr child) {
    bool found = false;
    each_child(element, [&](Ptr c) { found |= c == child; });
    return found;
}
template <class F> bool each_card(Ptr grid, F&& f) {
    Ring ring{};
    if (!read_ring(grid + kGridCards, ring, 1u << 20)) return false;
    for (uint32_t i = 0; i < ring.count; ++i) {
        const Ptr card = rd_or<Ptr>(ring_item(ring, i, 8));
        if (is(card, card_vtable)) f(card);
    }
    return true;
}

// ---- groups ----------------------------------------------------------------------------------------------------------
bool read_groups(Ptr list, Groups& out) {
    out.clear();
    Ring ring{};
    if (!list || !read_ring(list, ring, 1u << 16)) return false;
    for (uint32_t i = 0; i < ring.count; ++i) {
        const Ptr entry = ring_item(ring, i, kGroupSize);
        Group group;
        Ring names{};
        if (!read_string(entry, group.name) || !read_ring(entry + kGroupNames, names, 1u << 20)) return false;
        for (uint32_t j = 0; j < names.count; ++j) {
            std::string name;
            if (!read_string(ring_item(names, j, kNameSize), name)) return false;
            group.files.push_back(std::move(name));
        }
        out.push_back(std::move(group));
    }
    return true;
}
bool same(const Groups& a, const Groups& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].name != b[i].name || a[i].files != b[i].files) return false;
    return true;
}
// Make the game's list equal want: every entry removed and appended again with the game's own ring functions.
bool write_groups(Ptr list, const Groups& want) {
    Groups now;
    if (!read_groups(list, now)) return false;
    if (same(now, want)) return true;
    for (size_t i = now.size(); i-- > 0;) g.group_remove(list, uint32_t(i));
    for (const Group& group : want) {
        const Ptr entry = g.group_append(list);
        if (!entry || !set_string(entry, group.name)) return false;
        for (const std::string& file : group.files) {
            const Ptr name = g.name_append(entry + kGroupNames);
            if (!name || !set_string(name, file)) return false;
        }
    }
    Groups check;
    const bool ok = read_groups(list, check) && same(check, want);
    if (!ok) swlog("save folders: the group list didn't read back as written");
    return ok;
}
// Every folder becomes a group of its own with its plain path as name (no '//', no implied parents), so the game's
// group filter and the cards' group strings agree.
bool tidy(Groups& groups) {
    bool changed = false;
    for (Group& group : groups) {
        const std::string path = normalize(group.name);
        if (path != group.name && !path.empty()) {
            group.name = path;
            changed = true;
        }
    }
    changed |= merge_duplicates(groups);
    for (const std::string& path : all_folders(groups)) {
        if (!find_group(groups, path)) {
            groups.push_back({path, {}});
            changed = true;
        }
    }
    return changed;
}

// ---- grids -----------------------------------------------------------------------------------------------------------
Ptr save_view = 0, load_view = 0; // the views last filled (checked by class before use)
Ptr context_seen = 0;             // the UI context the menus pass to their own calls
bool last_menu_save = true;       // which menu was filled last (the New Group dialog belongs to it)
Ptr pending_new_grid = 0;         // New folder was clicked in this grid; the New Group dialog is open

bool usable_grid(Ptr grid) {
    return is(grid, grid_vtable) && rd_or<Ptr>(grid + kGridDropdown) && rd_or<Ptr>(grid + kGridGroups);
}
Ptr save_grid() {
    if (!is(save_view, save_view_vtable)) return 0;
    const Ptr grid = rd_or<Ptr>(save_view + kSaveViewGrid);
    return usable_grid(grid) ? grid : 0;
}
// The Load menu's tab grids that list the user's saved vehicles (cards from data/vehicles/).
bool lists_saves(Ptr grid) {
    bool found = false;
    each_card(grid, [&](Ptr card) {
        if (found) return;
        const std::string file = string_at(card + kCardFile);
        found = file.rfind("data/vehicles/", 0) == 0;
    });
    return found;
}
std::vector<Ptr> load_grids() {
    std::vector<Ptr> out;
    if (!is(load_view, load_view_vtable)) return out;
    for (const size_t at : kLoadTabs) {
        const Ptr tab = rd_or<Ptr>(load_view + at);
        const Ptr grid = tab ? rd_or<Ptr>(tab + kTabGrid) : 0;
        if (usable_grid(grid)) out.push_back(grid);
    }
    return out;
}
Ptr load_active_grid() {
    if (!is(load_view, load_view_vtable)) return 0;
    const uint32_t tab_index = rd_or<uint32_t>(load_view + kLoadTab);
    const size_t at = tab_index >= 1 && tab_index <= 4 ? kLoadTabs[tab_index] : kLoadTabs[0];
    const Ptr tab = rd_or<Ptr>(load_view + at);
    const Ptr grid = tab ? rd_or<Ptr>(tab + kTabGrid) : 0;
    return usable_grid(grid) ? grid : 0;
}
std::vector<Ptr> known_grids() {
    std::vector<Ptr> out = load_grids();
    if (const Ptr grid = save_grid()) out.push_back(grid);
    return out;
}
Ptr group_list() {
    for (const Ptr grid : known_grids())
        if (const Ptr list = rd_or<Ptr>(grid + kGridGroups)) return list;
    return 0;
}

// The group the grid's dropdown shows: -1 for the default entry (vehicles in no group).
int32_t selected_value(Ptr grid) {
    const Ptr dropdown = rd_or<Ptr>(grid + kGridDropdown);
    Ring values{};
    const uint32_t row = rd_or<uint32_t>(dropdown + kDropSelected);
    if (!dropdown || !read_ring(dropdown + kDropValues, values, 1u << 16) || row >= values.count) return -1;
    return rd_or<int32_t>(ring_item(values, row, 4), -1);
}
// The open folder: the selected group's path ("" = root).
std::string open_folder(Ptr grid, const Groups& groups) {
    const int32_t value = selected_value(grid);
    return value >= 0 && size_t(value) < groups.size() ? normalize(groups[size_t(value)].name) : std::string();
}
std::string open_folder(Ptr grid) {
    Groups groups;
    read_groups(rd_or<Ptr>(grid + kGridGroups), groups);
    return open_folder(grid, groups);
}
int32_t group_index(const Groups& groups, const std::string& path) {
    if (path.empty()) return -1;
    for (size_t i = 0; i < groups.size(); ++i)
        if (normalize(groups[i].name) == path) return int32_t(i);
    return -1;
}

// ---- our cards -------------------------------------------------------------------------------------------------------
enum class Kind { folder, new_folder, back };
struct Owned {
    Ptr grid = 0;
    Kind kind = Kind::folder;
    std::string path;       // folder: its path
    std::vector<Ptr> parts; // shown and hidden with the card
    bool hide_picture = false, hide_date = false;
    bool hide_rows = false; // New folder / Back: none of the card's text rows (the New save card has none)
    bool hide_top = false;  // folders: no top row (Build Time's); the name is in the middle row
    Ptr where = 0;          // Back: the label naming the folder it goes back to
};
std::unordered_map<Ptr, Owned> owned;

bool ours(Ptr card) {
    std::string name;
    return read_string(card + kCardName, name) && is_card_key(name);
}
void forget_grid(Ptr grid) {
    for (auto it = owned.begin(); it != owned.end();) it = it->second.grid == grid ? owned.erase(it) : std::next(it);
}

// Top row (Build Time's): folder name, New folder, Back.
bool row_override(uintptr_t card, std::string& icon, std::string& text) {
    if (!active) return false;
    std::lock_guard guard(lock);
    const auto it = owned.find(card);
    if (it == owned.end() || !ours(card)) return false;
    switch (it->second.kind) {
    case Kind::folder: icon = kFolderIcon; text = leaf(it->second.path); return true;
    case Kind::new_folder: icon = "new"; text = "New folder"; return true;
    case Kind::back: icon = kFolderIcon; text = "Back"; return true;
    }
    return false;
}
// Before the card is in the registry (inside the add-card call), the row is built from this.
struct Pending { Kind kind; std::string path; } pending_card{Kind::folder, {}};
bool pending_set = false;
bool row_override_entry(uintptr_t card, std::string& icon, std::string& text) {
    if (pending_set) {
        std::string name;
        if (read_string(card + kCardName, name) && is_card_key(name)) {
            switch (pending_card.kind) {
            case Kind::folder: icon = kFolderIcon; text = leaf(pending_card.path); return true;
            case Kind::new_folder: icon = "new"; text = "New folder"; return true;
            case Kind::back: icon = kFolderIcon; text = "Back"; return true;
            }
        }
    }
    return row_override(card, icon, text);
}

Ptr grid_of(Ptr element) {
    for (int depth = 0; element && depth < 6; ++depth, element = rd_or<Ptr>(element + kParent))
        if (is(element, grid_vtable)) return element;
    return 0;
}
bool folders_only(Ptr grid) {
    const auto it = sort_buttons.find(grid);
    return it != sort_buttons.end() && it->second.sort == Sort::folders;
}

void card_visible(uintptr_t card, uintptr_t context, uint64_t shown) {
    if (!active) return;
    std::lock_guard guard(lock);
    // Folders only: a vehicle card the game shows goes again (the folder, Back and New folder cards stay).
    if ((shown & 0xff) && !ours(card) && folders_only(grid_of(card))) {
        if (const auto visible = slot<Visible>(card, kSlotVisible)) visible(card, context, 0);
        return;
    }
    const auto it = owned.find(card);
    if (it == owned.end() || !ours(card)) return;
    const Owned& o = it->second;
    for (const Ptr part : o.parts)
        if (has_child(card, part))
            if (const auto visible = slot<Visible>(part, kSlotVisible)) visible(part, context, shown);
    if (o.hide_picture) {
        const Ptr picture = rd_or<Ptr>(card + kCardPicture);
        if (is(picture, picture_vtable))
            if (const auto visible = slot<Visible>(picture, kSlotVisible)) visible(picture, context, 0);
    }
    if (o.hide_date) {
        const Ptr row = rd_or<Ptr>(card + kCardDateRow);
        if (is(row, row_vtable))
            if (const auto visible = slot<Visible>(row, kSlotVisible)) visible(row, context, 0);
    }
    if (o.hide_rows || o.hide_top) {
        const Ptr name_row = rd_or<Ptr>(card + kCardNameRow), date_row = rd_or<Ptr>(card + kCardDateRow);
        each_child(card, [&](Ptr child) {
            if (!is(child, row_vtable) || std::find(o.parts.begin(), o.parts.end(), child) != o.parts.end()) return;
            if (!o.hide_rows && (child == name_row || child == date_row)) return; // hide_top: only the extra row
            if (const auto visible = slot<Visible>(child, kSlotVisible)) visible(child, context, 0);
        });
    }
}

void set_row_text(Ptr row, Ptr context, const std::string& text) {
    if (!is(row, row_vtable) || string_at(row + 0x80) == text) return;
    GameString label{};
    if (make_string(text, label)) g.row_text(row, context, &label);
}

// A text row like the card's date row, in its place, with another icon, text and colour.
Ptr add_row_like_date(Ptr card, Ptr context, const char* icon_name, const std::string& text, uint32_t colour) {
    const Ptr date = rd_or<Ptr>(card + kCardDateRow);
    if (!is(date, row_vtable)) return 0;
    float x = 0, y = 0, w = 0, h = 0;
    uint32_t anchor = 0, style[6]{};
    if (!rd(date + kX, x) || !rd(date + kY, y) || !rd(date + kWidth, w) || !rd(date + kHeight, h) ||
        !rd(date + kAnchor, anchor) || !read_raw(style, date + kRowStyle, sizeof style))
        return 0;
    const Ptr row = g.game_new(kRowSize);
    GameString icon{}, label{};
    if (!row || !make_string(icon_name, icon) || !make_string(text, label)) return 0;
    float a, b;
    std::memcpy(&a, &style[3], 4);
    std::memcpy(&b, &style[4], 4);
    g.row_ctor(row, x, y, w, h, anchor, &icon, &label, style[0], style[1], colour, a, b, style[5]);
    if (!is(row, row_vtable)) return 0;
    g.add_child(card, context, row);
    return row;
}

struct Box { float x = 0, y = 0, w = 0, h = 0; uint32_t anchor = 0; };
bool picture_box(Ptr card, Box& box) {
    const Ptr picture = rd_or<Ptr>(card + kCardPicture);
    return is(picture, picture_vtable) && rd(picture + kX, box.x) && rd(picture + kY, box.y) &&
           rd(picture + kWidth, box.w) && rd(picture + kHeight, box.h) && rd(picture + kAnchor, box.anchor) &&
           std::isfinite(box.w) && box.w > 0.05f && box.w < 2 && std::isfinite(box.x) && std::isfinite(box.y);
}

// Put the given children right before before in the card's children ring (drawn behind it).
void move_before(Ptr card, const std::vector<Ptr>& moved, Ptr before) {
    Ring ring{};
    if (!read_ring(card + kChildren, ring, 4096) || !ring.count) return;
    std::vector<Ptr> order;
    for (uint32_t i = 0; i < ring.count; ++i) order.push_back(rd_or<Ptr>(ring_item(ring, i, 8)));
    std::vector<Ptr> rest;
    for (const Ptr p : order)
        if (std::find(moved.begin(), moved.end(), p) == moved.end()) rest.push_back(p);
    auto at = std::find(rest.begin(), rest.end(), before);
    if (at == rest.end() || rest.size() + moved.size() != order.size()) return;
    rest.insert(at, moved.begin(), moved.end());
    for (uint32_t i = 0; i < ring.count; ++i) wr(ring_item(ring, i, 8), rest[i]);
}

// Two cards behind box (a folder's picture, or the New folder card), seen from the front: each one higher and
// narrower than the one before it, so a strip of each shows above box, with its outline on the top and the sides.
// Only those strips are drawn, above the card's background (its hover highlight stays under them) and outside box
// (so they never cover the part of the card that is clicked). Sizes from the render at game scale: per card 9/222
// of box's width higher, 14/222 narrower each side, a 3/222 outline (at least 0.0045, about 3 screen pixels).
void add_deck(Ptr card, Ptr context, Owned& o, const Box& box) {
    const float step = box.w * (9.0f / 222), inset = box.w * (14.0f / 222);
    const float b = std::max(0.0045f, box.w * (3.0f / 222));
    const uint32_t col = box.anchor % 3, row = box.anchor / 3;
    const float x0 = box.x - float(col) * box.w * 0.5f, x1 = x0 + box.w;
    const float top = box.y + float(row) * box.h * 0.5f;
    const auto rect = [&](float l, float r, float t, float bt, uint32_t colour) {
        if (r - l <= 0.0005f || t - bt <= 0.0005f) return;
        const Ptr e = g.game_new(0xc8);
        if (!e) return;
        // The same anchor as box: its point on this rectangle.
        const float ax = l + float(col) * (r - l) * 0.5f, ay = t - float(row) * (t - bt) * 0.5f;
        g.rect_ctor(e, ax, ay, r - l, t - bt, box.anchor, 0, colour, colour, colour, 0);
        if (!is(e, rect_vtable)) return;
        g.add_child(card, context, e);
        o.parts.push_back(e);
    };
    for (int i = 2; i >= 1; --i) { // the farther card first
        const float l = x0 + inset * float(i), r = x1 - inset * float(i);
        const float t = top + step * float(i), bt = top + step * float(i - 1); // the strip that shows
        const uint32_t rim = i == 2 ? kDeckRim2 : kDeckRim1, fill = i == 2 ? kDeckFill2 : kDeckFill1;
        rect(l, r, t, bt, fill);
        rect(l, r, t, t - b, rim);      // top edge
        rect(l, l + b, t, bt, rim);     // left edge
        rect(r - b, r, t, bt, rim);     // right edge
    }
}

// The New save card's look, read from the Save menu grid's own New save card (so it is the game's, whatever it is).
struct NewLook {
    bool ok = false;
    float w = 0, h = 0;                 // the card
    float icon_x = 0, icon_y = 0, icon_size = 0; // the icon, relative to the card's top left
    uint32_t icon_anchor = 0, normal = 0, hover = 0, pressed = 0, colour = 0, colour2 = 0, flag = 0;
} new_look;
void read_new_look(Ptr grid) {
    const Ptr rect = rd_or<Ptr>(grid + kGridNewRect), icon = rd_or<Ptr>(grid + kGridNewIcon);
    if (!is(rect, rect_vtable) || !is(icon, icon_vtable)) return;
    NewLook l;
    float rx = 0, ry = 0, ix = 0, iy = 0;
    uint32_t rect_anchor = 0;
    if (!rd(rect + kX, rx) || !rd(rect + kY, ry) || !rd(rect + kWidth, l.w) || !rd(rect + kHeight, l.h) ||
        !rd(rect + kAnchor, rect_anchor) || !rd(rect + kRectNormal, l.normal) || !rd(rect + kRectHover, l.hover) ||
        !rd(rect + kRectPressed, l.pressed) || !rd(icon + kX, ix) || !rd(icon + kY, iy) ||
        !rd(icon + kWidth, l.icon_size) || !rd(icon + kAnchor, l.icon_anchor) || !rd(icon + kIconColour, l.colour) ||
        !rd(icon + kIconColour2, l.colour2) || !rd(icon + kIconFlag, l.flag))
        return;
    l.icon_x = ix - rx;
    l.icon_y = iy - ry;
    const auto sane = [](float v) { return std::isfinite(v) && std::fabs(v) < 3; };
    if (rect_anchor != 0 || !sane(l.w) || !sane(l.h) || l.w <= 0.05f || l.h <= 0.05f || !sane(l.icon_x) ||
        !sane(l.icon_y) || !sane(l.icon_size) || l.icon_size <= 0.01f)
        return;
    l.ok = true;
    if (!new_look.ok)
        swlog("save folders: New save card %.3f x %.3f, icon %.3f at %.3f %.3f (anchor %u), colours %08x %08x %08x "
              "icon %08x %08x flag %u", l.w, l.h, l.icon_size, l.icon_x, l.icon_y, l.icon_anchor, l.normal, l.hover,
              l.pressed, l.colour, l.colour2, l.flag);
    new_look = l;
}

Ptr add_text(Ptr card, Ptr context, Owned& o, float x, float y, float w, const std::string& text, uint32_t colour) {
    const Ptr t = g.game_new(0xc8);
    GameString value{};
    if (!t || !make_string(text, value)) return 0;
    // Top-centre aligned, one line high (0.048 units at the game's glyph scale).
    g.text_ctor(t, x, y, w, 0.05f, 0, &value, 1, colour, 0.0005f, 1.0f, 0);
    if (!is(t, text_vtable)) return 0;
    g.add_child(card, context, t);
    g.text_layout(t, context);
    o.parts.push_back(t);
    return t;
}

// New folder and Back look like the game's New save card: its size, grey card and round icon (New folder: the same
// +, with a stack behind it; Back: the menus' round blue back button), and a label under the icon. The card's picture
// and text rows are hidden.
void style_like_new(Ptr card, Ptr context, Owned& o, Kind kind) {
    o.hide_picture = true;
    o.hide_rows = true;
    const Ptr back = rd_or<Ptr>(card + kCardBack);
    Box box;
    if (!is(back, rect_vtable) || !rd(back + kX, box.x) || !rd(back + kY, box.y) || !rd(back + kWidth, box.w) ||
        !rd(back + kHeight, box.h) || !rd(back + kAnchor, box.anchor) || box.anchor != 0)
        return;
    NewLook l = new_look;
    if (l.ok) { // the card itself takes the New save card's size (the game sizes its background from the card)
        wr(card + kWidth, l.w);
        wr(card + kHeight, l.h);
    } else { // the Load menu before the Save menu was opened: the colours the game makes the New save card with
        l.w = box.w;
        l.h = box.h;
        l.icon_size = box.w;
        l.icon_x = 0;
        l.icon_y = -(box.h - box.w) * 0.5f;
        l.icon_anchor = 0;
        l.normal = 0xff27292a;
        l.hover = 0xffb49140;
        l.pressed = 0xff5678c0;
        l.colour = kTextWhite;
        l.colour2 = 0;
        l.flag = 1;
    }
    if (box.w != l.w || box.h != l.h) g.button_resize(back, context, l.w, l.h);
    box.w = l.w;
    box.h = l.h;
    wr(back + kRectNormal, l.normal);
    wr(back + kRectHover, l.hover);
    wr(back + kRectPressed, l.pressed);
    if (kind == Kind::new_folder) add_deck(card, context, o, box);

    // The icon box is the New save card's; its circle is centred in it.
    const float cx = box.x + l.icon_x + l.icon_size * 0.5f, cy = box.y + l.icon_y - l.icon_size * 0.5f;
    float size = l.icon_size;
    uint32_t colour = l.colour, circle = l.colour2, flag = l.flag;
    const char* name = "new";
    if (kind == Kind::back) { // the round blue back button: blue filled circle, white arrow
        name = "arrow_left";
        size = l.icon_size * 0.36f;
        colour = kTextWhite;
        circle = l.hover;
        flag = 0;
    }
    const Ptr icon = g.game_new(0xa0);
    GameString icon_name{};
    if (icon && make_string(name, icon_name)) {
        g.icon_ctor(icon, cx - size * 0.5f, cy + size * 0.5f, size, 0, &icon_name, colour, circle, flag);
        if (is(icon, icon_vtable)) {
            g.add_child(card, context, icon);
            o.parts.push_back(icon);
        }
    }
    // Labels under the circle, as in the mockup: about 0.16 below its centre.
    const float label = cy - l.icon_size * 0.37f;
    if (kind == Kind::new_folder) {
        add_text(card, context, o, box.x, label, box.w, "New folder", kTextWhite);
    } else {
        add_text(card, context, o, box.x, label, box.w, "Back", kTextWhite);
        o.where = add_text(card, context, o, box.x, label - 0.05f, box.w, "Vehicles", 0xff969696);
    }
}

struct VehicleCard {
    std::string key, file, png;
    uint64_t stamp = 0;
    uint32_t kind = 0;
    Ptr a4 = 0;
};

Ptr add_card(Ptr grid, Ptr context, const std::string& key, const VehicleCard& from, uint64_t stamp, Kind kind,
             const std::string& path) {
    const GameString name = borrowed(key), file = borrowed(from.file), png = borrowed(from.png);
    pending_card = {kind, path};
    pending_set = true;
    const Ptr card = g.grid_add(grid, context, reinterpret_cast<Ptr>(&name), from.a4, stamp,
                                reinterpret_cast<Ptr>(&file), reinterpret_cast<Ptr>(&png), 0, 0, from.kind, 0);
    pending_set = false;
    return is(card, card_vtable) ? card : 0;
}

// ---- the header's folder path ------------------------------------------------------------------------------------------
// The dropdown and its + button make way for the open folder's path, in the dropdown's box: "Vehicles › SHIP › Tugs",
// the folders above the open one as links. The trash button (Delete Group) stays inside a folder only.
constexpr float kPathScale = 0.0005f;  // glyph scale: the cards' rows' size (smaller than the dropdown's: long paths)
constexpr float kPathLine = 0.048f * kPathScale / 0.0005f;
constexpr float kPathIcon = 0.045f; // the group icon's box (its glyph is 60% of it)
constexpr uint32_t kBlue = 0xffc29640;  // the menus' link blue, 64/150/194
constexpr uint32_t kGrey = 0xff969696;

// Noto Sans (rom/graphics/fonts/noto.ttf, 2048 units per em) advance widths for ' '..'~'; a line of 0.048 units at
// glyph scale 0.0005 is the font's 1.362 em line, so one font unit is 1.7212e-5 UI units at that scale.
constexpr uint16_t kAdvance[95] = {532, 551, 836, 1323, 1171, 1702, 1499, 461, 614, 614, 1128, 1171, 549, 659, 549, 762,
    1171, 1171, 1171, 1171, 1171, 1171, 1171, 1171, 1171, 1171, 549, 549, 1171, 1171, 1171, 889, 1841, 1309, 1331, 1294,
    1495, 1139, 1063, 1491, 1518, 694, 559, 1268, 1073, 1858, 1556, 1599, 1239, 1599, 1274, 1124, 1139, 1497, 1229, 1905,
    1200, 1159, 1171, 674, 762, 674, 1171, 909, 1188, 1149, 1260, 983, 1260, 1155, 705, 1260, 1266, 528, 528, 1094, 528,
    1915, 1266, 1239, 1260, 1260, 846, 981, 739, 1266, 1040, 1610, 1083, 1044, 963, 778, 1128, 778, 1171};
float text_width(const std::string& text, float scale) {
    float units = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c >= 32 && c < 127) units += kAdvance[c - 32];
        else if (c == 0xE2 && i + 2 < text.size()) { units += 635; i += 2; } // '›' (and other 3-byte UTF-8)
        else if (c < 0x80 || c >= 0xC0) units += 1171;
    }
    return units * 1.7212e-5f * (scale / 0.0005f);
}

struct Header {
    Ptr container = 0, box = 0;
    Box area;                     // the box, in the header's coordinates
    float text_x = 0, text_y = 0; // where the dropdown's own label starts, in the header's coordinates
    float scale = kPathScale;     // and its glyph scale
    Ptr link[kPathSlots]{}, text[kPathSlots]{}, sep[kPathSlots]{};
    Ptr icon = 0;                 // the game's group icon in front of the path
    int depth[kPathSlots]{};      // the folder depth link i opens
    std::string shown;            // the path last shown
};
std::unordered_map<Ptr, Header> headers;

// How much of each grid shows (0 .. 255): the game fades a tab in and out by handing this to everything in it, every frame. Our controls are given the same, else they
// stay solid until the tab is gone, moving away with it beside the next one's.
std::unordered_map<Ptr, uint8_t> grid_alpha;
uint8_t alpha_of(Ptr grid) {
    if (!rd_or<uint8_t>(grid + 0x1c)) return 0;
    const auto it = grid_alpha.find(grid);
    return it == grid_alpha.end() ? 0xff : it->second;
}
void show(Ptr element, Ptr context, uint8_t alpha) {
    if (const auto visible = element ? slot<Visible>(element, kSlotVisible) : nullptr) visible(element, context, alpha);
}
bool header_alive(Ptr grid, const Header& h) {
    return h.container && rd_or<Ptr>(grid + kGridHeader) == h.container && has_child(h.container, h.box);
}
Ptr header_text(Ptr parent, Ptr context, uint32_t colour, uint32_t anchor, float scale) {
    const Ptr t = g.game_new(0xc8);
    GameString value{};
    if (!t || !make_string(" ", value)) return 0;
    // Auto height (flag 1, height 0, as the SDK makes its labels): only then does the game's layout wrap the text
    // again at a new width, and its height becomes its lines', so a middle anchor centres it.
    g.text_ctor(t, 0, 0, 1.0f, 0.0f, anchor, &value, 0, colour, scale, 1.0f, 1);
    if (!is(t, text_vtable)) return 0;
    g.add_child(parent, context, t);
    return t;
}
Ptr header_rect(Ptr parent, Ptr context, const Box& b, uint32_t action, uint32_t normal, uint32_t hover, uint32_t pressed) {
    const Ptr r = g.game_new(0xc8);
    if (!r) return 0;
    g.rect_ctor(r, b.x, b.y, b.w, b.h, b.anchor, action, normal, hover, pressed, 0);
    if (!is(r, rect_vtable)) return 0;
    g.add_child(parent, context, r);
    return r;
}
// The path box, made once per grid header, in the dropdown's place (over the dropdown and the + button).
Header* header_of(Ptr grid, Ptr context) {
    auto it = headers.find(grid);
    if (it != headers.end() && header_alive(grid, it->second)) return &it->second;
    const Ptr container = rd_or<Ptr>(grid + kGridHeader), dropdown = rd_or<Ptr>(grid + kGridDropdown);
    const Ptr plus = rd_or<Ptr>(grid + kGridPlus);
    Header h;
    static int reports = 0;
    if (!container || !has_child(container, dropdown) || !rd(dropdown + kX, h.area.x) || !rd(dropdown + kY, h.area.y) ||
        !rd(dropdown + kWidth, h.area.w) || !rd(dropdown + kHeight, h.area.h) || !rd(dropdown + kAnchor, h.area.anchor) ||
        h.area.anchor > 8 || h.area.anchor % 3 != 0 || !std::isfinite(h.area.w) || h.area.w <= 0.05f ||
        h.area.h <= 0.02f) {
        if (reports++ < 3)
            swlog("save folders: no path box (header %p, dropdown %p in it %d, anchor %u, %.3f x %.3f)", (void*)container,
                  (void*)dropdown, int(container && has_child(container, dropdown)), h.area.anchor, h.area.w, h.area.h);
        return nullptr;
    }
    // The dropdown is left anchored in the header row (the game's: middle left); everything here uses its anchor.
    float px = 0, pw = 0;
    uint32_t pa = 99;
    if (has_child(container, plus) && rd(plus + kX, px) && rd(plus + kWidth, pw) && rd(plus + kAnchor, pa) &&
        pa == h.area.anchor && px > h.area.x && px + pw - h.area.x < 3 * h.area.w)
        h.area.w = px + pw - h.area.x; // the box reaches over the + button's place
    h.text_x = h.area.x + 0.02f;
    h.text_y = h.area.y;
    const Ptr label = rd_or<Ptr>(dropdown + 0x80);
    float lx = 0, ly = 0, lscale = 0;
    uint32_t la = 99;
    if (is(label, text_vtable) && rd(label + kX, lx) && rd(label + kY, ly) && rd(label + kAnchor, la) &&
        rd(label + 0x70, lscale) && std::isfinite(lx) && std::isfinite(ly) && std::fabs(lx) < h.area.w &&
        std::fabs(ly) < 0.2f) {
        if (la % 3 == 0) h.text_x = h.area.x + lx;
        if (la / 3 == h.area.anchor / 3) h.text_y = h.area.y + ly;
    }
    swlog("save folders: dropdown label %p at %.3f %.3f (anchor %u, scale %.5f); path text at %.3f %.3f", (void*)label,
          lx, ly, la, lscale, h.text_x, h.text_y);
    h.container = container;
    // An invisible marker (it tells whether our parts are still in this header); the path has no box behind it.
    h.box = header_rect(container, context, h.area, 0, 0x00000000, 0x00000000, 0x00000000);
    if (!h.box) return nullptr;
    {
        const Ptr icon = g.game_new(0xa0);
        GameString name{};
        if (icon && make_string(kFolderIcon, name)) {
            g.icon_ctor(icon, h.text_x, h.text_y, kPathIcon, h.area.anchor, &name, kGrey, 0, 1);
            if (is(icon, icon_vtable)) {
                g.add_child(container, context, icon);
                h.icon = icon;
            }
        }
    }
    for (int i = 0; i < kPathSlots; ++i) {
        h.link[i] = header_rect(container, context, h.area, kPathAction + uint32_t(i), 0x00000000, 0x40ffffff, 0x70ffffff);
        h.text[i] = header_text(container, context, kTextWhite, h.area.anchor, h.scale);
        h.sep[i] = header_text(container, context, kGrey, h.area.anchor, h.scale);
        if (!h.link[i] || !h.text[i] || !h.sep[i]) return nullptr;
    }
    headers[grid] = h;
    swlog("save folders: path box %.3f x %.3f at %.3f %.3f", h.area.w, h.area.h, h.area.x, h.area.y);
    return &headers[grid];
}

void set_text(Ptr text, Ptr context, const std::string& value, uint32_t colour, float x, float y, float w) {
    wr(text + kX, x);
    wr(text + kY, y);
    wr(text + kWidth, w);
    wr(text + 0x68, colour);
    const GameString v = borrowed(value);
    g.text_set(text, context, &v);
    g.text_layout(text, context);
}

// Show the open folder's path; hide the dropdown and +, the trash only in the root.
void update_header(Ptr grid, Ptr context, const std::string& path) {
    Header* h = header_of(grid, context);
    if (!h) return;
    const uint8_t alpha = alpha_of(grid);
    show(rd_or<Ptr>(grid + kGridDropdown), context, 0);
    show(rd_or<Ptr>(grid + kGridPlus), context, 0);
    const Ptr trash = rd_or<Ptr>(grid + kGridTrash);
    if (has_child(h->container, trash)) show(trash, context, path.empty() ? 0 : alpha);

    // "Vehicles", then each folder; deep paths keep the root, "…" and the last two.
    std::vector<std::pair<std::string, int>> parts{{"Vehicles", 0}};
    int depth = 0;
    for (size_t i = 0; i <= path.size() && !path.empty();) {
        const size_t j = std::min(path.find('/', i), path.size());
        parts.push_back({path.substr(i, j - i), ++depth});
        i = j + 1;
    }
    if (parts.size() > size_t(kPathSlots)) {
        std::vector<std::pair<std::string, int>> cut{parts[0], {"\xE2\x80\xA6", -1}};
        cut.insert(cut.end(), parts.end() - (kPathSlots - 2), parts.end());
        parts = cut;
    }
    // On the dropdown label's line (its anchor row is the box's: middle left), from where it started.
    const float gap = 0.012f * h->scale / kPathScale, y = h->text_y;
    // The game's font has no '›': the names are separated by a grey "/", with room round it.
    const char* separator = "/";
    const float sep_w = text_width(separator, h->scale);
    float x = h->text_x;
    if (h->icon) { // the group icon first, then the path
        show(h->icon, context, alpha);
        x += kPathIcon + gap;
    }
    show(h->box, context, alpha);
    for (int i = 0; i < kPathSlots; ++i) {
        const bool used = size_t(i) < parts.size();
        const bool last = size_t(i) + 1 == parts.size();
        if (!used) {
            show(h->link[i], context, 0);
            show(h->text[i], context, 0);
            show(h->sep[i], context, 0);
            continue;
        }
        const std::string& name = parts[size_t(i)].first;
        const float w = text_width(name, h->scale);
        const bool link = !last && parts[size_t(i)].second >= 0;
        h->depth[i] = parts[size_t(i)].second;
        set_text(h->text[i], context, name, link ? kBlue : (last ? kTextWhite : kGrey), x, y, std::max(w + 0.08f, h->area.x + h->area.w - x));
        show(h->text[i], context, alpha);
        // The link is a button the size of its name: the name's width and one line, with a margin round it, on the
        // text's line (same anchor: middle left). Resized natively, so its drawn hover follows (see button_resize).
        const float mx = 0.008f, my = 0.006f, bw = w + 2 * mx, bh = 0.048f * h->scale / 0.0005f + 2 * my;
        wr(h->link[i] + kX, x - mx);
        wr(h->link[i] + kY, y);
        if (rd_or<float>(h->link[i] + kWidth) != bw || rd_or<float>(h->link[i] + kHeight) != bh)
            g.button_resize(h->link[i], context, bw, bh);
        show(h->link[i], context, link ? alpha : 0);
        x += w + gap;
        if (!last) {
            set_text(h->sep[i], context, separator, kGrey, x, y, std::max(sep_w + 0.05f, h->area.x + h->area.w - x));
            show(h->sep[i], context, alpha);
            x += sep_w + gap;
        } else {
            show(h->sep[i], context, 0);
        }
    }
    h->shown = path;
}

// ---- one sort button -------------------------------------------------------------------------------------------------
void open(Ptr grid, Ptr context, const std::string& path);
float rf(Ptr at) { return rd_or<float>(at); }
// Only the grids of the player's own vehicles have folders: the Workshop's and the others' get no Folders only.
bool has_folders(Ptr grid) { return grid == save_grid() || headers.count(grid) != 0 || lists_saves(grid); }
// The game's two sort buttons and, where there are folders, a third for Folders only, made with the game's own call, all where None is; only the
// current state's is shown. The search box takes the freed room. Made once per grid build (the buttons it has).
SortButton* sort_button(Ptr grid, Ptr context) {
    if (!make_sort_button || !sort_fields.none || !usable_grid(grid)) return nullptr;
    const Ptr none = rd_or<Ptr>(grid + sort_fields.none), atoz = rd_or<Ptr>(grid + sort_fields.atoz);
    const Ptr search = rd_or<Ptr>(grid + sort_fields.search);
    if (!none || !atoz || !search) return nullptr;
    SortButton& b = sort_buttons[grid];
    const Ptr row = rd_or<Ptr>(none + kParent);
    // A grid built anew can get all the same addresses; the third button is ours only while it is in the row.
    const bool ours_there = b.folders && row && has_child(row, b.folders);
    const bool placed = b.none == none && b.atoz == atoz && b.search == search && row && b.row == row && rf(atoz + kX) == rf(none + kX);
    if (placed && ours_there) return &b;
    const bool want_folders = has_folders(grid);
    if (placed && !want_folders) return b.folders = 0, &b;
    if (!row || rd_or<Ptr>(atoz + kParent) != row) return nullptr;
    const float x = rf(none + kX), y = rf(none + kY), w = rf(none + kWidth);
    Ptr folders = 0;
    if (want_folders) {
        GameString icon{}, tooltip{};
        if (!make_string(kFolderIcon, icon) || !make_string("Sort: Folders", tooltip)) return nullptr;
        folders = make_sort_button(0, context, &icon, &tooltip, 0); // takes and frees both strings
        if (!folders) return nullptr;
        g.add_child(row, context, folders);
        wr(folders + kX, x), wr(folders + kY, y);
        if (placed) { // the grid turned out to hold the player's own vehicles
            b.folders = folders;
            return &b;
        }
    }
    const float gap = std::max(0.f, rf(atoz + kX) - (x + w)); // the game's, between its two buttons
    wr(atoz + kX, x), wr(atoz + kY, y);
    // The search box moves left into the room the second button had, keeping its right edge.
    const float sx = rf(search + kX);
    const float new_x = x + w + gap;
    if (sx > new_x) wr(search + kX, new_x), wr(search + kWidth, rf(search + kWidth) + (sx - new_x));
    b = SortButton{.sort = rd_or<int32_t>(grid + sort_fields.mode) == 2 ? Sort::atoz : Sort::none,
                   .none = none, .atoz = atoz, .folders = folders, .search = search, .row = row};
    return &b;
}
void show_sort(Ptr context, const SortButton& b, uint8_t alpha) {
    show(b.none, context, b.sort == Sort::none ? alpha : 0);
    show(b.atoz, context, b.sort == Sort::atoz ? alpha : 0);
    show(b.folders, context, b.sort == Sort::folders ? alpha : 0);
}
void pass_hover(Ptr context, Ptr from, Ptr to) {
    constexpr size_t kContextHovered = 0x188, kHovered = 0x1d, kTooltip = 0x88, kEntered = 0xa1, kLeft = 0xa2;
    constexpr size_t kTooltipDuration = 0x80, kTooltipStep = 0x84;
    if (!tooltip_show || from == to || !is(from, point_button_vtable) || !is(to, point_button_vtable)) return;
    if (rd_or<Ptr>(context + kContextHovered) != from || !rd_or<uint8_t>(from + kHovered)) return;
    slot<HoverLook>(from, kSlotHoverOff)(from, context);
    wr(from + kHovered, uint8_t(0));
    wr(context + kContextHovered, to);
    wr(to + kHovered, uint8_t(1));
    slot<HoverLook>(to, kSlotHoverOn)(to, context);
    const Ptr tooltip = rd_or<Ptr>(to + kTooltip);
    if (!is(tooltip, tooltip_vtable)) return;
    tooltip_show(tooltip);
    const uint32_t duration = rd_or<uint32_t>(tooltip + kTooltipDuration);
    if (duration) wr(tooltip + kTooltipStep, duration - 1);
    wr(to + kEntered, uint8_t(1));
    wr(to + kLeft, uint8_t(0));
}
// A press in the grid: on the sort button, the next state (the game gets the press its mode needs).
void pressed_hook(Ptr grid, Ptr context, Ptr element) {
    if (!active) return original_pressed(grid, context, element);
    std::unique_lock guard(lock);
    SortButton* b = sort_button(grid, context);
    if (!b || !element || (element != b->none && element != b->atoz && element != b->folders)) {
        guard.unlock();
        return original_pressed(grid, context, element);
    }
    const Sort was = b->sort;
    b->sort = was == Sort::none ? Sort::atoz : was == Sort::atoz && b->folders ? Sort::folders : Sort::none;
    const Ptr game_press = b->sort == Sort::atoz ? b->atoz : b->none;
    const SortButton now = *b;
    guard.unlock();
    original_pressed(grid, context, game_press); // the game's own sort (and its search box cleared)
    guard.lock();
    show_sort(context, now, alpha_of(grid));
    // Into or out of Folders only: the folder opened again, so the game's group filter shows its cards anew (and the
    // card hook above hides the vehicles while Folders only is on).
    if (now.sort == Sort::folders || was == Sort::folders) open(grid, context, open_folder(grid));
    pass_hover(context, element, now.sort == Sort::none ? now.none : now.sort == Sort::atoz ? now.atoz : now.folders);
}

// The grid shows or hides its header's controls (the dropdown and + among them): ours go after.
void grid_visible_hook(Ptr grid, Ptr context, uint64_t shown) {
    original_grid_visible(grid, context, shown);
    if (!active) return;
    std::lock_guard guard(lock);
    if (grid_alpha.size() > 256) grid_alpha.clear();
    grid_alpha[grid] = uint8_t(shown);
    if (SortButton* b = sort_button(grid, context)) show_sort(context, *b, uint8_t(shown));
    const auto it = headers.find(grid);
    if (it == headers.end() || !header_alive(grid, it->second)) return;
    update_header(grid, context, open_folder(grid));
}


// The folder, New folder and Back cards of one grid, made again from its vehicle cards and the groups.
void build(Ptr grid, Ptr context, bool save_menu) {
    if (!usable_grid(grid)) return;
    if (!save_menu && !lists_saves(grid)) return;
    // Old cards of ours are dropped at the next layout (the game's own removal flag).
    std::vector<VehicleCard> vehicles;
    uint64_t newest_any = 0;
    each_card(grid, [&](Ptr card) {
        if (ours(card)) {
            const uint8_t remove = 1;
            wr(card + kCardRemove, remove);
            return;
        }
        if (rd_or<uint8_t>(card + kCardRemove)) return;
        VehicleCard v;
        v.key = string_at(card + kCardKey);
        v.file = string_at(card + kCardFile);
        v.png = string_at(card + kCardPng);
        v.stamp = rd_or<uint64_t>(card + kCardStamp);
        v.kind = rd_or<uint32_t>(card + kCardKind);
        v.a4 = rd_or<Ptr>(card + kCardA4);
        if (v.key.empty()) return;
        newest_any = std::max(newest_any, v.stamp);
        vehicles.push_back(std::move(v));
    });
    forget_grid(grid);

    const Ptr list = rd_or<Ptr>(grid + kGridGroups);
    Groups groups;
    if (!read_groups(list, groups)) return;
    Groups tidied = groups;
    if (tidy(tidied)) {
        // Each grid keeps its open folder: read them while the selections still index the old list.
        std::vector<Ptr> grids = known_grids();
        if (std::find(grids.begin(), grids.end(), grid) == grids.end()) grids.push_back(grid);
        std::vector<std::string> paths;
        for (const Ptr other : grids) paths.push_back(open_folder(other, groups));
        if (write_groups(list, tidied)) {
            groups = tidied;
            for (size_t i = 0; i < grids.size(); ++i) {
                g.dropdown_fill(grids[i], context, list);
                g.dropdown_select(rd_or<Ptr>(grids[i] + kGridDropdown), context, group_index(groups, paths[i]));
            }
        }
    }

    Files files;
    std::unordered_map<std::string, const VehicleCard*> by_key;
    for (const VehicleCard& v : vehicles) {
        files[v.key] = int64_t(v.stamp);
        by_key[v.key] = &v;
    }
    const VehicleCard blank{std::string(), std::string(), std::string(), 0,
                            vehicles.empty() ? (save_menu ? 4u : 0u) : vehicles.front().kind,
                            vehicles.empty() ? 0 : vehicles.front().a4};

    for (const std::string& path : all_folders(groups)) {
        Entry entry;
        for (const Entry& e : children(groups, parent(path), files))
            if (e.path == path) entry = e;
        const auto newest = by_key.find(entry.newest);
        VehicleCard from = newest != by_key.end() ? *newest->second : blank;
        if (!from.png.empty()) from.png = folder_picture(from.png); // its chevrons yellow (tint.h)
        const Ptr card = add_card(grid, context, card_key(path), from, from.stamp, Kind::folder, path);
        if (!card) continue;
        Owned o;
        o.grid = grid;
        o.kind = Kind::folder;
        o.path = path;
        // Shown only inside its parent folder (the parent's group name; the root's is empty).
        const int32_t up = group_index(groups, parent(path));
        set_string(card + kCardGroup, up >= 0 ? groups[size_t(up)].name : std::string());
        set_row_text(rd_or<Ptr>(card + kCardNameRow), context, leaf(path));
        o.hide_top = true;
        if (const Ptr label = add_row_like_date(card, context, kFolderIcon, "Folder", kOrange)) {
            o.parts.push_back(label);
            o.hide_date = true;
        }
        if (entry.newest.empty()) o.hide_picture = true;
        Box picture;
        if (picture_box(card, picture)) add_deck(card, context, o, picture);
        owned[card] = std::move(o);
    }

    // New folder (Save menu only) and Back: first in the newest-first order, in every folder (their group string
    // follows the open folder before each layout, see follow_open_folder).
    if (save_menu) read_new_look(grid);
    if (Header* h = header_of(grid, context)) (void)h;
    const struct { Kind kind; const char* key; uint64_t stamp; } special[] = {
        {Kind::new_folder, kNewKey, newest_any + 2}, {Kind::back, kBackKey, newest_any + 1}};
    for (const auto& s : special) {
        if (s.kind == Kind::new_folder && !save_menu) continue;
        const Ptr card = add_card(grid, context, s.key, blank, s.stamp, s.kind, std::string());
        if (!card) continue;
        Owned o;
        o.grid = grid;
        o.kind = s.kind;
        style_like_new(card, context, o, s.kind);
        owned[card] = std::move(o);
    }
}

// Before each layout: New folder and Back follow the open folder; Back is hidden in the root.
void follow_open_folder(Ptr grid, Ptr context) {
    Groups groups;
    if (!read_groups(rd_or<Ptr>(grid + kGridGroups), groups)) return;
    if (headers.count(grid)) update_header(grid, context, open_folder(grid, groups));
    const int32_t value = selected_value(grid);
    const std::string open = value >= 0 && size_t(value) < groups.size() ? groups[size_t(value)].name : std::string();
    const std::string path = normalize(open);
    for (auto& [card, o] : owned) {
        if (o.grid != grid || o.kind == Kind::folder || !ours(card)) continue;
        const std::string group = o.kind == Kind::back && path.empty() ? std::string(kNowhere) : open;
        if (string_at(card + kCardGroup) != group) set_string(card + kCardGroup, group);
        if (o.kind == Kind::back && is(o.where, text_vtable) && has_child(card, o.where) && context) {
            const std::string up = parent(path);
            const std::string label = up.empty() ? std::string("Vehicles") : leaf(up);
            const GameString shown = borrowed(label);
            g.text_set(o.where, context, &shown);
        }
    }
}


void open(Ptr grid, Ptr context, const std::string& path) {
    const Ptr list = rd_or<Ptr>(grid + kGridGroups);
    Groups groups;
    if (!usable_grid(grid) || !read_groups(list, groups)) return;
    int32_t index = group_index(groups, path);
    if (index < 0 && !path.empty()) { // a folder with no group of its own yet
        Groups more = groups;
        more.push_back({path, {}});
        if (!write_groups(list, more)) return;
        groups = more;
        index = int32_t(groups.size() - 1);
        for (const Ptr other : known_grids()) {
            const std::string was = other == grid ? std::string() : open_folder(other);
            g.dropdown_fill(other, context, list);
            g.dropdown_select(rd_or<Ptr>(other + kGridDropdown), context, group_index(groups, was));
        }
    }
    g.dropdown_select(rd_or<Ptr>(grid + kGridDropdown), context, index);
    g.relayout(grid, context);
}

// Each known grid's open folder. Read before the game's own group dialogs run: they refill every dropdown, which
// selects the default entry (the root).
std::vector<std::pair<Ptr, std::string>> open_folders() {
    std::vector<std::pair<Ptr, std::string>> out;
    for (const Ptr grid : known_grids()) out.push_back({grid, open_folder(grid)});
    return out;
}
// Refill the dropdowns from the list as it is now and open each grid's folder again (moved where the edit moved it).
template <class F> void refill_dropdowns(Ptr context, Ptr list, const std::vector<std::pair<Ptr, std::string>>& was,
                                         F&& moved) {
    Groups groups;
    if (!read_groups(list, groups)) return;
    for (const auto& [grid, path] : was) {
        if (!usable_grid(grid)) continue;
        g.dropdown_fill(grid, context, list);
        g.dropdown_select(rd_or<Ptr>(grid + kGridDropdown), context, group_index(groups, normalize(moved(path))));
    }
}

// ---- hooks -----------------------------------------------------------------------------------------------------------
void relayout_hook(Ptr grid, Ptr context) {
    if (active) {
        std::lock_guard guard(lock);
        context_seen = context;
        follow_open_folder(grid, context);
    }
    original_relayout(grid, context);
}

void save_fill_hook(Ptr view, Ptr context, uint64_t clear) {
    if (!active) return original_save_fill(view, context, clear);
    std::lock_guard guard(lock);
    const Ptr before = is(view, save_view_vtable) ? rd_or<Ptr>(view + kSaveViewGrid) : 0;
    if (before && (clear & 0xff)) forget_grid(before); // the game empties the grid
    original_save_fill(view, context, clear);
    if (!is(view, save_view_vtable)) return;
    save_view = view;
    context_seen = context;
    last_menu_save = true;
    if (const Ptr grid = save_grid()) {
        build(grid, context, true);
        g.relayout(grid, context);
    }
}

void load_fill_hook(Ptr view, Ptr context, uint64_t clear) {
    if (!active) return original_load_fill(view, context, clear);
    std::lock_guard guard(lock);
    if (is(view, load_view_vtable) && (clear & 0xff)) {
        load_view = view;
        for (const Ptr grid : load_grids()) forget_grid(grid);
    }
    original_load_fill(view, context, clear);
    if (!is(view, load_view_vtable)) return;
    load_view = view;
    context_seen = context;
    last_menu_save = false;
    for (const Ptr grid : load_grids()) {
        if (!lists_saves(grid)) continue;
        build(grid, context, false);
        g.relayout(grid, context);
    }
}

// A click on one of our cards: true when taken.
bool clicked(Ptr grid, Ptr editor, Ptr a1, Ptr a2, Ptr a3, Ptr a4) {
    if (!grid || !context_seen) return false;
    const Ptr card = rd_or<Ptr>(grid + kGridSelected);
    if (!is(card, card_vtable) || !ours(card)) return false;
    const auto it = owned.find(card);
    if (it == owned.end()) return true; // ours but stale: never treat it as a vehicle
    switch (it->second.kind) {
    case Kind::folder: open(grid, context_seen, it->second.path); break;
    case Kind::back: open(grid, context_seen, parent(open_folder(grid))); break;
    case Kind::new_folder:
        pending_new_grid = grid;
        original_action(editor, a1, a2, a3, a4, kOpenNewGroup);
        break;
    }
    return true;
}

void new_group(Ptr editor, Ptr a1, Ptr a2, Ptr a3, Ptr a4, Ptr action) {
    const Ptr list = group_list();
    const Ptr grid = pending_new_grid ? pending_new_grid : (last_menu_save ? save_grid() : load_active_grid());
    const bool from_card = pending_new_grid != 0;
    pending_new_grid = 0;
    Groups before, after;
    const bool known = list && read_groups(list, before);
    const auto was = open_folders();
    const std::string base = grid ? open_folder(grid, before) : std::string();
    original_action(editor, a1, a2, a3, a4, action);
    if (!known || !context_seen || !grid || !read_groups(list, after) || after.size() != before.size() + 1) return;
    // The game added the typed name at the end; it becomes a folder inside the open one.
    Groups model = before;
    const std::string path = create_folder(model, base, after.back().name);
    if (!write_groups(list, path.empty() ? before : model)) return;
    refill_dropdowns(context_seen, list, was, [](const std::string& p) { return p; });
    if (path.empty()) return;
    for (const Ptr other : known_grids()) {
        build(other, context_seen, other == save_grid());
        g.relayout(other, context_seen);
    }
    open(grid, context_seen, path);
    // From the Save menu the vehicle's name is asked straight away: the next tick saves it in the new folder.
    if (from_card && grid == save_grid()) original_action(editor, a1, a2, a3, a4, kSaveNewName);
}

void delete_group(Ptr editor, Ptr a1, Ptr a2, Ptr a3, Ptr a4, Ptr action) {
    const Ptr list = group_list();
    Groups before, after;
    const bool known = list && read_groups(list, before);
    const auto was = open_folders();
    original_action(editor, a1, a2, a3, a4, action);
    if (!known || !context_seen || !read_groups(list, after) || after.size() + 1 != before.size()) return;
    std::string removed;
    for (size_t i = 0; i < before.size(); ++i)
        if (i >= after.size() || before[i].name != after[i].name) {
            removed = normalize(before[i].name);
            break;
        }
    if (removed.empty()) return;
    // Its vehicles and folders move up instead of its vehicles going to the root and its folders staying.
    Groups model = before;
    if (!delete_folder(model, removed) || !write_groups(list, model)) return;
    // The cards' group strings came from the old list: fill the menus again (our fill hooks add the folders), then
    // open each grid's folder again, moved up if it was the deleted one or inside it.
    if (is(save_view, save_view_vtable)) g.save_fill(save_view, context_seen, 1);
    if (is(load_view, load_view_vtable)) g.load_fill(load_view, context_seen, 1);
    refill_dropdowns(context_seen, list, was, [&](const std::string& p) {
        return within(p, removed) ? join(parent(removed), p.size() > removed.size() ? p.substr(removed.size() + 1) : "")
                                  : p;
    });
    for (const Ptr grid : known_grids()) g.relayout(grid, context_seen);
}

void action_hook(Ptr editor, Ptr a1, Ptr a2, Ptr a3, Ptr a4, Ptr action) {
    if (!active) return original_action(editor, a1, a2, a3, a4, action);
    std::unique_lock guard(lock);
    const uint32_t code = uint32_t(action);
    if (code >= kPathAction && code < kPathAction + kPathSlots) {
        const Ptr grid = last_menu_save ? save_grid() : load_active_grid();
        const auto it = grid ? headers.find(grid) : headers.end();
        if (it != headers.end() && context_seen) {
            const int depth = it->second.depth[code - kPathAction];
            const std::string path = open_folder(grid);
            std::string up;
            int level = 0;
            for (size_t i = 0; depth > 0 && i <= path.size();) {
                const size_t j = std::min(path.find('/', i), path.size());
                up = path.substr(0, j);
                if (++level == depth) break;
                i = j + 1;
            }
            open(grid, context_seen, depth <= 0 ? std::string() : up);
        }
        return; // ours: not an editor action
    }
    switch (code) {
    case kSaveCard:
        if (clicked(save_grid(), editor, a1, a2, a3, a4)) return;
        break;
    case kLoadCard:
        if (clicked(load_active_grid(), editor, a1, a2, a3, a4)) return;
        break;
    case kNewGroup: return new_group(editor, a1, a2, a3, a4, action);
    case kDeleteGroup: return delete_group(editor, a1, a2, a3, a4, action);
    default: break;
    }
    guard.unlock();
    original_action(editor, a1, a2, a3, a4, action);
}

// ---- install ---------------------------------------------------------------------------------------------------------
Ptr find(const char* name, const char* pattern) {
    const Ptr at = native_find_pattern(pattern);
    if (!at) swlog("save folders: game code \"%s\" not found (game updated?)", name);
    return at;
}
Ptr shared(const char* name) {
    for (const auto& p : esc::patterns::all) // the first form that matches (a name can have two)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = native_find_pattern(p.bytes)) return at;
    for (const auto& p : esc::patterns::all)
        if (!std::strcmp(p.name, name)) return find(name, p.bytes);
    return 0;
}
// The target of the rel32 call at site + offset.
Ptr call_target(Ptr site, int offset) {
    if (!site || rd_or<uint8_t>(site + Ptr(offset)) != 0xE8) return 0;
    const int32_t rel = rd_or<int32_t>(site + Ptr(offset) + 1);
    const Ptr target = site + Ptr(offset) + 5 + Ptr(intptr_t(rel));
    return in_image(target) ? target : 0;
}
// The masked pattern within [from, from + size).
bool pattern_in(Ptr from, size_t size, const char* pattern) {
    std::vector<int> bytes;
    for (const char* p = pattern; *p;) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if (p[0] == '?') bytes.push_back(-1);
        else bytes.push_back(int(std::strtoul(std::string(p, 2).c_str(), nullptr, 16)));
        p += 2;
    }
    std::vector<uint8_t> code(size + bytes.size());
    if (!read_raw(code.data(), from, code.size())) return false;
    for (size_t i = 0; i < size; ++i) {
        size_t k = 0;
        while (k < bytes.size() && (bytes[k] < 0 || code[i + k] == uint8_t(bytes[k]))) ++k;
        if (k == bytes.size()) return true;
    }
    return false;
}
template <class F> bool detour(Ptr at, F hook, F& original) {
    return hook_address(at, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(&original));
}
} // namespace

bool install() {
    const auto base = reinterpret_cast<Ptr>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    image_begin = base;
    image_end = base + nt->OptionalHeader.SizeOfImage;

    namespace bt = build_time::patterns;
    namespace sf = patterns;
    g.game_new = reinterpret_cast<GameNew>(shared("game_new"));
    g.reserve = reinterpret_cast<Reserve>(shared("string_reserve"));
    g.grid_add = reinterpret_cast<GridAdd>(find("grid_add", bt::grid_add));
    g.row_ctor = reinterpret_cast<RowCtor>(find("text_icon_ctor", bt::text_icon_ctor));
    g.row_text = reinterpret_cast<RowText>(find("text_icon_set", bt::text_icon_set));
    const Ptr relayout = find("grid_relayout", sf::grid_relayout);
    Ptr save_fill = native_find_pattern(sf::save_fill_1_15_28);
    if (!save_fill) save_fill = find("save_fill", sf::save_fill);
    g.dropdown_fill = reinterpret_cast<DropdownFill>(find("dropdown_fill", sf::dropdown_fill));
    g.dropdown_select = reinterpret_cast<DropdownSelect>(find("dropdown_select", sf::dropdown_select));
    g.group_remove = reinterpret_cast<RingRemove>(find("group_remove", sf::group_remove));
    g.name_remove = reinterpret_cast<RingRemove>(find("name_remove", sf::name_remove));
    g.group_append = reinterpret_cast<RingAppend>(
        call_target(find("group_append_site", sf::group_append_site), sf::group_append_call));
    g.name_append = reinterpret_cast<RingAppend>(
        call_target(find("name_append_site", sf::name_append_site), sf::name_append_call));
    g.rect_ctor =
        reinterpret_cast<RectCtor>(call_target(find("new_card_rect_site", sf::new_card_rect_site), sf::rect_ctor_call));
    const Ptr icon_site = find("new_card_icon_site", sf::new_card_icon_site);
    g.icon_ctor = reinterpret_cast<IconCtor>(call_target(icon_site, sf::icon_ctor_call));
    g.add_child = reinterpret_cast<AddChild>(call_target(icon_site, sf::add_child_call));
    for (const auto& sig : kNativeUiSignatures) {
        if (!std::strcmp(sig.name, "text_ctor")) g.text_ctor = reinterpret_cast<TextCtor>(find("text_ctor", sig.pattern));
        if (!std::strcmp(sig.name, "set_text")) g.text_set = reinterpret_cast<TextSet>(find("set_text", sig.pattern));
        if (!std::strcmp(sig.name, "layout_text")) g.text_layout = reinterpret_cast<TextLayout>(find("layout_text", sig.pattern));
        if (!std::strcmp(sig.name, "button_resize"))
            g.button_resize = reinterpret_cast<ButtonResize>(find("button_resize", sig.pattern));
    }
    text_vtable = native_find_vtable("c_ui_element_text");
    g.relayout = reinterpret_cast<Relayout>(relayout);
    g.save_fill = reinterpret_cast<SaveFill>(save_fill);

    grid_vtable = native_find_vtable("c_ui_element_file_grid");
    card_vtable = native_find_vtable("c_ui_element_file_thumbnail");
    row_vtable = native_find_vtable("c_ui_element_text_icon");
    rect_vtable = native_find_vtable("c_ui_element_rectangle_button");
    icon_vtable = native_find_vtable("c_ui_element_icon");
    picture_vtable = native_find_vtable("c_ui_element_image");
    save_view_vtable = native_find_vtable("c_ui_vehicle_editor_save_vehicle_view");
    load_view_vtable = native_find_vtable("c_ui_vehicle_editor_load_vehicle_view");
    const Ptr editor_vtable = native_find_vtable("c_game_state_vehicle_editor");
    const Ptr action = editor_vtable ? rd_or<Ptr>(editor_vtable + kEditorActionSlot * 8) : 0;
    const Ptr load_fill = load_view_vtable ? rd_or<Ptr>(load_view_vtable + kLoadFillSlot * 8) : 0;
    const bool action_ok = in_image(action) && pattern_in(action, 0x200, sf::action_dispatch);
    const Ptr grid_visible = grid_vtable ? rd_or<Ptr>(grid_vtable + kGridVisibleSlot * 8) : 0;
    g.load_fill = reinterpret_cast<LoadFill>(load_fill);
    const Ptr pressed = grid_vtable ? rd_or<Ptr>(grid_vtable + kGridPressedSlot * 8) : 0;
    make_sort_button = reinterpret_cast<MakeSortButton>(native_find_pattern(sf::sort_button));
    if (in_image(pressed) && make_sort_button) {
        uint8_t code[0x180] = {};
        if (read_raw(code, pressed, sizeof code)) {
            auto field = [&](std::initializer_list<uint8_t> op, size_t& out) {
                size_t hits = 0;
                for (size_t i = 0; i + op.size() + 4 <= sizeof code; ++i)
                    if (std::equal(op.begin(), op.end(), code + i)) {
                        uint32_t d = 0;
                        std::memcpy(&d, code + i + op.size(), 4);
                        if (!hits++) out = d;
                        else if (out != d) out = 0; // two different: not the handler described
                    }
            };
            field({0x4C, 0x3B, 0x81}, sort_fields.none);
            field({0x48, 0x3B, 0xB7}, sort_fields.atoz);
            field({0x48, 0x8B, 0x99}, sort_fields.search);
            field({0xC7, 0x87}, sort_fields.mode);
        }
        const SortFields& f = sort_fields;
        if (!f.none || f.atoz != f.none + 8 || !f.search || f.search >= f.none || !f.mode || f.mode < f.atoz ||
            f.mode > 0x400)
            sort_fields = {}, make_sort_button = nullptr;
    }
    if (make_sort_button) {
        point_button_vtable = native_find_vtable("c_ui_element_point_button");
        tooltip_vtable = native_find_vtable("c_ui_element_capsule_tooltip");
        const Ptr hover_on = point_button_vtable ? rd_or<Ptr>(point_button_vtable + kSlotHoverOn * 8) : 0;
        const Ptr hover_off = point_button_vtable ? rd_or<Ptr>(point_button_vtable + kSlotHoverOff * 8) : 0;
        if (tooltip_vtable && in_image(hover_on) && in_image(hover_off) && pattern_in(hover_on, 1, sf::hover_on) &&
            pattern_in(hover_off, 1, sf::hover_off))
            tooltip_show = reinterpret_cast<TooltipShow>(native_find_pattern(sf::tooltip_show));
        if (!tooltip_show) swlog("save folders: the sort button's hover isn't carried over (the game's buttons differ)");
    }
    if (!make_sort_button) swlog("save folders: the sort buttons differ from the supported version; they stay the game's");

    if (!g.game_new || !g.reserve || !g.grid_add || !g.row_ctor || !g.row_text || !relayout || !save_fill ||
        !g.dropdown_fill || !g.dropdown_select || !g.group_remove || !g.name_remove || !g.group_append ||
        !g.name_append || !g.rect_ctor || !g.icon_ctor || !g.add_child || !g.text_ctor || !g.text_set ||
        !g.text_layout || !text_vtable || !g.button_resize ||
        rd_or<Ptr>(rect_vtable + kSlotResize * 8) != reinterpret_cast<Ptr>(g.button_resize) || !grid_vtable ||
        !card_vtable || !row_vtable ||
        !rect_vtable || !icon_vtable || !picture_vtable || !save_view_vtable || !load_view_vtable || !action_ok ||
        !in_image(load_fill) || !in_image(grid_visible)) {
        swlog("save folders: action dispatch %s, load fill %p", action_ok ? "found" : "not found", (void*)load_fill);
        qol::status(qol::save_folders, "unavailable: the game's menu code differs from the supported version");
        return false;
    }
    // Our cards' extra parts must hide with the card: without the card show/hide hook they would stay on screen.
    if (!build_time::ensure_card_visible()) {
        qol::status(qol::save_folders, "unavailable: card show/hide can't be followed");
        return false;
    }
    build_time::set_row_override(&row_override_entry);
    build_time::set_card_visible(&card_visible);
    if (!detour(relayout, &relayout_hook, original_relayout) || !detour(save_fill, &save_fill_hook, original_save_fill) ||
        !detour(load_fill, &load_fill_hook, original_load_fill) || !detour(action, &action_hook, original_action) ||
        !detour(grid_visible, &grid_visible_hook, original_grid_visible) ||
        (make_sort_button && !detour(pressed, &pressed_hook, original_pressed))) {
        qol::status(qol::save_folders, "unavailable: could not hook the menus");
        return false;
    }
    active = true;
    swlog("save folders: on (folder rows %s)", build_time::rows_on() ? "with Build Time's top row" : "without a top row");
    qol::status(qol::save_folders, "on");
    return true;
}
} // namespace save_folders

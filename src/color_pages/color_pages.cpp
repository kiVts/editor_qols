#include "color_pages.h"
#include "color_list.h"
#include "native_patterns.h"
#include "page_layout.h"
#include "hex_color/native_patterns.h"
#include "native_edit/native_edit.h"
#include "own_file/own_file.h"
#include "qol_status.h"

#include "game.h"
#include "hooks.h"
#include "live_settings.h"
#include "log.h"
#include "resolve.h"
#include "sdk_v2.hpp"

#include <windows.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace color_pages {
namespace {
using Ptr = uintptr_t;
using qol_edit::rd;
using qol_edit::rd_or;
struct Ring { Ptr data; uint32_t capacity, head, count; };
using Update = void (*)(Ptr panel, Ptr traversal, Ptr context);
using Pressed = void (*)(Ptr panel, Ptr context, Ptr child, uint32_t flag);
using SetColor = void (*)(Ptr panel, Ptr context, uint32_t place, uint32_t color);
using Resize = void (*)(Ptr self, Ptr context, float width, float height);
using Mouse = void (*)(Ptr editor, Ptr renderer, Ptr settings, Ptr a4, Ptr a5, const float* position, float dx, float dy, int wheel);

// UI element x / y / width / height / anchor / visible / hovered / parent, composite children ring and listener.
constexpr size_t kX = 0x08, kY = 0x0c, kWidth = 0x10, kHeight = 0x14, kAnchor = 0x18, kVisible = 0x1c, kHovered = 0x1d,
                 kParent = 0x20, kOpacity = 0x28, kChildren = 0x30, kListener = 0x50, kCompositeSize = 0x58;
// The panel (panel_layout, panel_pressed), the grid, a colour button, the paint box (box_layout), a rectangle.
constexpr size_t kBackground = 0x58, kOpen = 0x74, kColumn = 0x78, kHeading = 0x80, kSliders[3] = {0x88, 0x90, 0x98},
                 kGrid = 0xa0, kSave = 0xa8, kButtons = 0xb0, kPicked = 0xc8, kPickedPlace = 0xcc, kSaving = 0xd0;
constexpr size_t kGridCell = 0x70, kGridRow = 0x74, kGridPad = 0x78, kGridColumns = 0x7c;
constexpr size_t kButtonSize = 0x78, kColor = 0x68, kEvent = 0x6c, kPlace = 0x70, kBlink = 0x74;
constexpr size_t kBoxParts[5] = {0x58, 0x60, 0x78, 0x80, 0x88}, kBoxPanel = 0x90;
constexpr size_t kInterfaceBox = 0x68; // hex_color::patterns::editor_reads
constexpr size_t kRectangleSize = 0x60, kRectangleColor = 0x58, kRectangleOpacity = 0x5c;
constexpr uint32_t kColorEvent = 0x4b, kSaveEvent = 0x4c, kTopLeft = 0, kSlotResize = 34;
constexpr uint32_t kOurs = 0x10000;       // added to the place of a colour that isn't the game's
constexpr float kToolbar = 0.14f, kMargin = 0.02f; // the editor's top toolbar, as in editor_column
constexpr float kSpill = 0.012f;          // a button's hover ring may reach over its cell
constexpr float kStrip = 0.05f;           // free beside the grid, inside the panel
constexpr float kMarkMiddle = 0.0175f;    // in that strip: half way between the last ring and the panel's edge
constexpr uint32_t kMark = 0xff5c5e61, kMarkHover = 0xffb49140, kMarkOn = 0xffe6e6e6;
constexpr int kMakePerUpdate = 12;        // buttons made ahead of the panel's opening, a few at a time

struct Natives {
    Ptr vt_panel = 0, vt_box = 0, vt_button = 0, vt_grid = 0, vt_clip = 0, vt_group = 0, vt_rectangle = 0, vt_rounded = 0, vt_point = 0;
    size_t interface_at = 0; // editor -> its interface (0: no mouse wheel)
} g;
Update original_update{};
Pressed original_pressed{};
SetColor original_set_color{};
Mouse original_mouse{};
std::atomic<int> per_page{35}, page_count{5};

ColorList colors;

struct Button { Ptr at = 0; uint32_t color = 0; int place = -1; };
struct Part { Ptr at = 0; float natural = 0.f, written = 0.f; };
// UI thread only (the panel's update, its clicks and the editor's mouse).
struct State {
    Ptr panel = 0, context = 0, column = 0, grid = 0, clip[2] = {}, rail = 0;
    Grid cells;
    int native_rows = 0;
    float grid_y = 0, grid_height = 0, slider_y[3] = {}, column_height = 0, panel_height = 0; // as the game made them
    std::vector<Button> buttons[2]; // the pages with an even and with an odd number
    std::vector<Ptr> mark;
    std::vector<Ptr> native;        // the game's own colour buttons, hidden
    Ptr save = 0, save_copy[2][2] = {}; // the game's save button (0: it stays where it is); [page's set][saving: a cross]
    Ptr box = 0;
    Part box_parts[5], box_self;
    float box_natural = 0.f, box_written = -1.f;
    Window window;
    Marks marks;
    float mark_y = -1.f;            // mouse in the strip of marks, down from its top
    bool failed = false;
    Rect wheel;                     // the colours and the marks, in the mouse's -1..1
    bool wheel_ready = false;
} s;
Slide slide;       // the page stays when the editor is left and entered again
int shown_per_page = 0;
int wheel_turns = 0;

std::array<Ptr, 65> rail_table;

// ---- elements ------------------------------------------------------------------------------------------------------
void put_float(Ptr at, float v) {
    if (rd_or<float>(at) != v) qol_edit::write_raw(at, &v, sizeof v);
}
void put_byte(Ptr at, uint8_t v) {
    if (rd_or<uint8_t>(at) != v) qol_edit::write_raw(at, &v, sizeof v);
}
void put_u32(Ptr at, uint32_t v) {
    if (rd_or<uint32_t>(at) != v) qol_edit::write_raw(at, &v, sizeof v);
}
bool ring_of(Ptr at, Ring& r) {
    return rd(at, r) && r.data && r.capacity && r.count <= r.capacity && r.count <= 4096;
}
Ptr entry(const Ring& r, uint32_t i) { return rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8); }
bool has_child(Ptr parent, Ptr child) { // ours are the last ones
    Ring r{};
    if (!child || !ring_of(parent + kChildren, r)) return false;
    for (uint32_t i = r.count; i-- > 0;)
        if (entry(r, i) == child) return true;
    return false;
}
// The fields the game's inlined constructors set; the rest is 0 (make_color_button in native_patterns.h).
Ptr make_element(Ptr table, size_t size, float x, float y, float w, float h) {
    const Ptr e = qol_edit::allocate(size);
    if (!e) return 0;
    std::memset(reinterpret_cast<void*>(e), 0, size);
    *reinterpret_cast<Ptr*>(e) = table;
    *reinterpret_cast<float*>(e + kX) = x;
    *reinterpret_cast<float*>(e + kY) = y;
    *reinterpret_cast<float*>(e + kWidth) = w;
    *reinterpret_cast<float*>(e + kHeight) = h;
    *reinterpret_cast<uint32_t*>(e + kAnchor) = kTopLeft;
    *reinterpret_cast<uint8_t*>(e + kVisible) = 1;
    *reinterpret_cast<float*>(e + kOpacity) = 1.f;
    return e;
}
Ptr make_button(Ptr clip) {
    const Ptr b = make_element(g.vt_button, kButtonSize, 0.f, 0.f, s.cells.cell, s.cells.cell);
    if (!b) return 0;
    *reinterpret_cast<uint32_t*>(b + kColor) = kDefault;
    *reinterpret_cast<uint32_t*>(b + kEvent) = kColorEvent;
    qol_edit::attach(clip, s.context, b);
    *reinterpret_cast<Ptr*>(b + kListener) = s.panel; // its clicks go to the panel, as the grid passes the game's on
    put_byte(b + kVisible, 0);
    return b;
}
// The buttons of both pages that can be on screen at a time, at most `most` new ones; true once all are there.
bool make_buttons(int count, int most) {
    for (auto& set : s.buttons)
        while (int(set.size()) < count) {
            if (most-- <= 0) return false;
            Button b;
            b.at = make_button(s.clip[s.cells.column(int(set.size())) != 0]);
            if (!b.at) { s.failed = true; return false; }
            set.push_back(b);
        }
    return true;
}

// ---- the strip of marks: an element of its own class's table, with these three slots of ours -----------------------------
Ptr rail_hit(Ptr self, float x, float y) {
    const float w = rd_or<float>(self + kWidth), h = rd_or<float>(self + kHeight);
    return x > 0.f && x < w && y > 0.f && y < h ? self : 0;
}
void rail_moved(Ptr self, Ptr, uint64_t position, float, float, int) { // position: float x, y from the element's lower left corner
    float at[2];
    std::memcpy(at, &position, sizeof at);
    if (self == s.rail) s.mark_y = rd_or<float>(self + kHeight) - at[1];
}
void rail_released(Ptr self, Ptr, Ptr, Ptr) {
    if (self != s.rail || !rd_or<uint8_t>(self + kHovered)) return;
    if (const int page = s.marks.hit(s.mark_y); page >= 0) slide.go(page, page_count);
}

// ---- the panel -----------------------------------------------------------------------------------------------------------
bool read_panel(Ptr panel) {
    Ring buttons{};
    float cell = 0, row = 0;
    uint32_t columns = 0;
    s.column = rd_or<Ptr>(panel + kColumn);
    s.grid = rd_or<Ptr>(panel + kGrid);
    if (rd_or<Ptr>(s.column) != g.vt_group || rd_or<Ptr>(s.grid) != g.vt_grid || rd_or<Ptr>(rd_or<Ptr>(panel + kBackground)) != g.vt_rounded)
        return false;
    if (!rd(s.grid + kGridCell, cell) || !rd(s.grid + kGridRow, row) || !rd(s.grid + kGridPad, s.cells.pad) ||
        !rd(s.grid + kGridColumns, columns) || cell != row || !(cell > 0.01f && cell < 0.5f) || !(s.cells.pad >= 0.f && s.cells.pad < 0.1f) ||
        columns < 2 || columns > 36)
        return false;
    s.cells.cell = cell;
    s.cells.columns = int(columns);
    if (!ring_of(panel + kButtons, buttons) || buttons.count != uint32_t(kGameColors)) return false;
    for (uint32_t i = 0; i < buttons.count; ++i) {
        const Ptr b = entry(buttons, i);
        if (rd_or<Ptr>(b) != g.vt_button || rd_or<uint32_t>(b + kPlace) != i) return false;
        s.native.push_back(b);
    }
    s.save = rd_or<Ptr>(panel + kSave);
    if (rd_or<Ptr>(s.save) != g.vt_point || rd_or<Ptr>(s.save + kParent) != s.grid) s.save = 0;
    s.native_rows = s.cells.rows(kGameColors);
    s.grid_y = rd_or<float>(s.grid + kY);
    s.grid_height = rd_or<float>(s.grid + kHeight);
    s.column_height = rd_or<float>(s.column + kHeight);
    s.panel_height = rd_or<float>(panel + kHeight);
    for (int i = 0; i < 3; ++i) s.slider_y[i] = rd_or<float>(rd_or<Ptr>(panel + kSliders[i]) + kY);
    if (std::fabs(s.grid_height - s.cells.height(s.native_rows)) > 0.002f || !(s.panel_height > s.column_height && s.panel_height < 2.f))
        return false;
    const Ptr box = rd_or<Ptr>(panel + kParent);
    if (rd_or<Ptr>(box) != g.vt_box || rd_or<Ptr>(box + kBoxPanel) != panel) return false;
    s.box = box;
    return true;
}
bool build(Ptr panel, Ptr context) {
    s = State{};
    s.panel = panel;
    s.context = context;
    if (!read_panel(panel)) return false;
    for (Ptr& clip : s.clip) {
        clip = make_element(g.vt_clip, kCompositeSize, 0.f, 0.f, 0.f, 0.f);
        if (!clip) return false;
        qol_edit::attach(s.grid, context, clip);
    }
    constexpr const char* kSaveIcons[2] = {"add", "action_cross"}; // as the panel's own update sets them
    for (int i = 0; i < 4 && s.save; ++i) {
        const Ptr b = g.vt_point ? qol_edit::point_button(0.f, 0.f, rd_or<float>(s.save + kWidth), kSaveIcons[i & 1], kSaveEvent) : 0;
        if (!b || rd_or<Ptr>(b) != g.vt_point) {
            swlog("colour pages: the button that saves a colour couldn't be copied; it stays in place while the pages slide");
            s.save = 0;
            break;
        }
        qol_edit::attach(s.clip[0], context, b);
        put_byte(b + kVisible, 0);
        s.save_copy[i >> 1][i & 1] = b;
    }
    s.rail = make_element(reinterpret_cast<Ptr>(&rail_table[1]), kCompositeSize, rd_or<float>(s.grid + kWidth), 0.f, kStrip, 0.f);
    if (!s.rail) return false;
    qol_edit::attach(s.grid, context, s.rail);
    return true;
}

uint32_t color_at(int place) { // page 1 as the game has it, also right after it was loaded or saved
    return place < kGameColors ? rd_or<uint32_t>(s.native[size_t(place)] + kColor, kDefault) : colors.at(place);
}

// A child of the paint box: where the game put it, also when it has laid the box out again since.
float natural(Part& p, Ptr at, bool first) {
    const float now = rd_or<float>(at + kY);
    if (first || p.at != at || now != p.written) p.natural = now;
    p.at = at;
    return p.natural;
}
void put_part(Part& p, float y) {
    p.written = y;
    put_float(p.at + kY, y);
}
void lay_out_box(float panel_height) {
    const bool first = s.box_written < 0.f;
    const float height = rd_or<float>(s.box + kHeight);
    if (first || height != s.box_written) s.box_natural = height;
    const BoxGrowth grown = grow_box(s.box_natural, natural(s.box_self, s.box, first), panel_height);
    s.box_written = s.box_natural + grown.extra;
    put_float(s.box + kHeight, s.box_written);
    s.box_written = rd_or<float>(s.box + kHeight);
    put_part(s.box_self, grown.box_y);
    for (int i = 0; i < 5; ++i) {
        const Ptr part = rd_or<Ptr>(s.box + kBoxParts[i]);
        if (!part) continue;
        const float y = natural(s.box_parts[i], part, first);
        put_part(s.box_parts[i], y + child_shift(rd_or<uint32_t>(part + kAnchor), grown.extra));
    }
}
void lay_out_panel(Ptr panel, Ptr context) {
    const Ptr iface = rd_or<Ptr>(s.box + kParent);
    const float screen = rd_or<float>(iface + kHeight);
    const float box_height = s.box_written < 0.f ? rd_or<float>(s.box + kHeight) : s.box_natural;
    const float box_y = s.box_written < 0.f ? rd_or<float>(s.box + kY) : s.box_self.natural;
    const float rest = s.panel_height - s.grid_height;
    float room = s.grid_height;
    if (screen > 0.5f && screen < 100.f) room = room_for_panel(screen, box_height, box_y, kToolbar, kMargin) - rest;
    s.window = fit(s.cells, per_page, room, s.native_rows);

    const float grid = s.cells.height(s.window.rows), more = grid - s.grid_height, panel_height = s.panel_height + more;
    put_float(s.grid + kHeight, grid);
    for (int i = 0; i < 3; ++i) put_float(rd_or<Ptr>(panel + kSliders[i]) + kY, s.slider_y[i] - more);
    put_float(s.column + kHeight, s.column_height + more);
    put_float(panel + kHeight, panel_height);
    const Ptr background = rd_or<Ptr>(panel + kBackground);
    if (std::fabs(rd_or<float>(background + kHeight) - panel_height) > 1e-5f)
        reinterpret_cast<Resize>(rd_or<Ptr>(g.vt_rounded + kSlotResize * 8))(background, context, rd_or<float>(background + kWidth), panel_height);
    lay_out_box(panel_height);
    put_float(s.rail + kHeight, grid);
}
// The clip containers: over the first column, while nothing moves only under the save button, and over the other columns.
void lay_out_clips(bool save_moves) {
    const float step = s.cells.step(), grid = s.cells.height(s.window.rows);
    const float x[2] = {-kSpill, step - s.cells.pad}, top[2] = {save_moves ? -kSpill : step - s.cells.pad, -kSpill};
    const float right[2] = {step - s.cells.pad, rd_or<float>(s.grid + kWidth) + kSpill};
    for (int i = 0; i < 2; ++i) {
        put_float(s.clip[i] + kX, x[i]);
        put_float(s.clip[i] + kY, -top[i]);
        put_float(s.clip[i] + kWidth, right[i] - x[i]);
        put_float(s.clip[i] + kHeight, grid + kSpill - top[i]);
    }
}
// The save button: the game's own, or while it moves the copies on the two pages on screen.
void lay_out_save(bool moves) {
    if (!s.save) return;
    put_byte(s.save + kVisible, !moves);
    const float period = float(s.window.rows) * s.cells.step(), clip_top = -rd_or<float>(s.clip[0] + kY);
    const int saving = rd_or<uint8_t>(s.panel + kSaving) != 0;
    for (int page = slide.upper(); page <= slide.upper() + 1; ++page) {
        const float down = page_top(slide, page, period) - rd_or<float>(s.save + kY); // from the grid's top edge
        for (int cross = 0; cross < 2; ++cross) {
            const Ptr b = s.save_copy[page & 1][cross];
            put_byte(b + kVisible, moves && cross == saving);
            put_float(b + kX, rd_or<float>(s.save + kX) - rd_or<float>(s.clip[0] + kX));
            put_float(b + kY, clip_top - down);
        }
    }
}
// One of the two sets of buttons: shows `page` at its place in the slide, or nothing.
void lay_out_page(std::vector<Button>& set, int page, bool on) {
    const float period = float(s.window.rows) * s.cells.step(), top = page_top(slide, page, period);
    const uint8_t blink = rd_or<uint8_t>(s.panel + kSaving);
    for (int i = 0; i < int(set.size()); ++i) {
        Button& b = set[size_t(i)];
        const int column = s.cells.column(i), clip = column != 0;
        const float down = top + float(s.cells.row(i)) * s.cells.step(); // from the grid's top edge
        const float clip_top = -rd_or<float>(s.clip[clip] + kY), clip_height = rd_or<float>(s.clip[clip] + kHeight);
        const bool shown = on && i < s.window.colors && down + s.cells.cell > clip_top && down < clip_top + clip_height;
        put_byte(b.at + kVisible, shown);
        b.place = shown ? place(page, i, s.window.colors) : -1;
        if (!shown) continue;
        put_float(b.at + kX, float(column) * s.cells.step() - rd_or<float>(s.clip[clip] + kX));
        put_float(b.at + kY, clip_top - down);
        put_u32(b.at + kColor, color_at(b.place));
        put_byte(b.at + kBlink, blink);
    }
}
void lay_out_marks(Ptr context) {
    const float height = rd_or<float>(s.rail + kHeight);
    s.marks = marks(page_count, height);
    while (int(s.mark.size()) < s.marks.pages) {
        const Ptr m = make_element(g.vt_rectangle, kRectangleSize, 0.f, 0.f, 0.f, 0.f);
        if (!m) { s.marks = {}; break; }
        *reinterpret_cast<uint8_t*>(m + kRectangleOpacity) = 0xff;
        qol_edit::attach(s.rail, context, m);
        s.mark.push_back(m);
    }
    put_byte(s.rail + kVisible, s.marks.pages > 0);
    const int hovered = rd_or<uint8_t>(s.rail + kHovered) ? s.marks.hit(s.mark_y) : -1;
    for (int i = 0; i < int(s.mark.size()); ++i) {
        const Ptr m = s.mark[size_t(i)];
        put_byte(m + kVisible, i < s.marks.pages);
        if (i >= s.marks.pages) continue;
        const float size = s.marks.size;
        put_float(m + kX, kMarkMiddle - size * 0.5f);
        put_float(m + kY, -(s.marks.middle(i) - size * 0.5f));
        put_float(m + kWidth, size);
        put_float(m + kHeight, size);
        put_u32(m + kRectangleColor, i == slide.target ? kMarkOn : i == hovered ? kMarkHover : kMark);
    }
}
// Where the colours and the marks are on the screen, for the mouse wheel: through the parents up to the interface.
void find_wheel_area() {
    s.wheel_ready = false;
    float x = 0.f, y = 0.f; // the grid's lower left corner
    Ptr e = s.grid;
    const Ptr iface = rd_or<Ptr>(s.box + kParent);
    for (int depth = 0; e && e != iface; ++depth) {
        const Ptr parent = rd_or<Ptr>(e + kParent);
        const uint32_t anchor = rd_or<uint32_t>(e + kAnchor);
        if (!parent || depth > 6 || anchor > 8) return;
        x += rd_or<float>(e + kX) + (rd_or<float>(parent + kWidth) - rd_or<float>(e + kWidth)) * 0.5f * float(anchor % 3);
        y += rd_or<float>(e + kY) + (rd_or<float>(parent + kHeight) - rd_or<float>(e + kHeight)) * 0.5f * float(2 - anchor / 3);
        e = parent;
    }
    const float w = rd_or<float>(iface + kWidth), h = rd_or<float>(iface + kHeight);
    if (!e || !(w > 0.5f) || !(h > 0.5f)) return;
    const float gw = rd_or<float>(s.grid + kWidth) + kStrip, gh = rd_or<float>(s.grid + kHeight);
    s.wheel = {x / w * 2.f - 1.f, 1.f - (y + gh) / h * 2.f, (x + gw) / w * 2.f - 1.f, 1.f - y / h * 2.f};
    s.wheel_ready = true;
}

void before_update(Ptr panel, Ptr context) {
    if (panel != s.panel || (!s.failed && !has_child(s.grid, s.rail))) {
        if (!build(panel, context)) {
            swlog("colour pages: the Custom Colours panel isn't built as expected; it stays as it is");
            s.failed = true;
        }
    }
    if (s.failed) return;
    const bool open = rd_or<uint8_t>(panel + kOpen) != 0;
    if (!make_buttons(per_page, open ? 1 << 20 : kMakePerUpdate)) return;
    lay_out_panel(panel, context);
    if (s.window.colors != shown_per_page) { // another number of colours: go on with the first one that was up
        slide.jump(page_after(slide.target, shown_per_page, s.window.colors, page_count), page_count);
        shown_per_page = s.window.colors;
    }
    if (slide.target >= page_count) slide.jump(slide.target, page_count);
    if (wheel_turns) slide.go(slide.target - wheel_turns, page_count); // turned away from you: towards the first page
    wheel_turns = 0;
    slide.update();
    for (const Ptr b : s.native) put_byte(b + kVisible, 0);
    const int upper = slide.upper();
    const bool save_moves = s.save && slide.moving();
    lay_out_clips(save_moves);
    lay_out_save(save_moves);
    lay_out_page(s.buttons[upper & 1], upper, true);
    lay_out_page(s.buttons[(upper + 1) & 1], upper + 1, slide.moving());
    lay_out_marks(context);
    find_wheel_area();
}
void update_hook(Ptr panel, Ptr traversal, Ptr context) {
    if (rd_or<Ptr>(panel) == g.vt_panel) before_update(panel, context);
    original_update(panel, traversal, context);
}

void pressed_hook(Ptr panel, Ptr context, Ptr child, uint32_t flag) {
    original_pressed(panel, context, child, flag);
    if (panel != s.panel || s.failed) return;
    for (const auto& set : s.buttons)
        for (const Button& b : set)
            if (b.at == child && b.place >= 0) {
                put_u32(panel + kPicked, color_at(b.place));
                put_u32(panel + kPickedPlace, b.place < kGameColors ? uint32_t(b.place) : kOurs + uint32_t(b.place));
                return;
            }
}

own_file::File colour_file{L"custom_colours.txt", L"custom_colours.broken.txt", "colour pages"};
void save_colors() { own_file::save(colour_file, colors.text()); }
void set_color_hook(Ptr panel, Ptr context, uint32_t place, uint32_t color) {
    if (place < kOurs || place == 0xffffffffu) return original_set_color(panel, context, place, color);
    if (colors.set(int(place - kOurs), color)) save_colors();
}

// ---- the mouse wheel --------------------------------------------------------------------------------------------------
bool over_colors(Ptr editor, const float* position) {
    float at[2];
    if (s.failed || !s.wheel_ready || !qol_edit::read_raw(at, reinterpret_cast<Ptr>(position), sizeof at) || !s.wheel.has(at[0], at[1])) return false;
    const Ptr iface = rd_or<Ptr>(editor + g.interface_at), box = rd_or<Ptr>(iface + kInterfaceBox), panel = rd_or<Ptr>(box + kBoxPanel);
    if (!panel || panel != s.panel || rd_or<Ptr>(panel) != g.vt_panel || !rd_or<uint8_t>(panel + kOpen)) return false;
    for (const Ptr e : {iface, box, panel})
        if (!rd_or<uint8_t>(e + kVisible)) return false;
    return !qol_edit::menu_open(iface);
}
void mouse_hook(Ptr editor, Ptr renderer, Ptr settings, Ptr a4, Ptr a5, const float* position, float dx, float dy, int wheel) {
    if (wheel && over_colors(editor, position)) {
        wheel_turns += wheel;
        wheel = 0;
    }
    original_mouse(editor, renderer, settings, a4, a5, position, dx, dy, wheel);
}

// ---- install ------------------------------------------------------------------------------------------------------------
void read_live() {
    swml_live::update(per_page, int(swml2::integer(L"general", L"custom_colors_per_page", 35, kGameColors, kMaxPerPage)), "custom colours per page");
    swml_live::update(page_count, int(swml2::integer(L"general", L"custom_color_pages", 5, 1, kMaxPages)), "colour pages");
}
void load_colors() {
    const auto parse = [](const std::string& text) {
        if (text.empty()) return true; // nothing in it to lose
        auto list = ColorList::parse(text);
        if (list) colors = std::move(*list);
        return list.has_value();
    };
    if (own_file::load(colour_file, parse) == own_file::State::loaded) swlog("colour pages: %d colours loaded", colors.stored());
}
bool prepare_rail() {
    for (size_t i = 0; i < rail_table.size(); ++i)
        if (!rd(g.vt_group - 8 + i * 8, rail_table[i])) return false;
    rail_table[1 + 6] = reinterpret_cast<Ptr>(&rail_hit);
    rail_table[1 + 18] = reinterpret_cast<Ptr>(&rail_released);
    rail_table[1 + 24] = reinterpret_cast<Ptr>(&rail_moved);
    return true;
}
bool unavailable(const char* why) {
    swlog("colour pages: off, %s", why);
    qol::status(qol::color_pages, "unavailable: %s", why);
    return false;
}
// The mouse wheel only: without it the marks still turn the pages.
bool hook_wheel() {
    const Ptr table = native_find_vtable("c_game_state_vehicle_editor"), reads = qol_edit::find_quiet(hex_color::patterns::editor_reads);
    const Ptr mouse = qol_edit::find_quiet(patterns::editor_mouse);
    if (!table || !reads || !mouse || rd_or<Ptr>(table + patterns::slot_mouse * 8) != mouse) return false;
    const int32_t at = rd_or<int32_t>(reads + patterns::editor_reads_interface);
    if (at <= 0 || at > 0x10000) return false;
    g.interface_at = size_t(at);
    return hook_address(mouse, reinterpret_cast<void*>(&mouse_hook), reinterpret_cast<void**>(&original_mouse));
}
} // namespace

bool install() {
    namespace p = patterns;
    if (dedicated_server()) {
        qol::status(qol::color_pages, "off on a dedicated server");
        return false;
    }
    const auto* v2 = swml2::api();
    if (!v2 || !(v2->capabilities() & SWML_CAP_STORAGE)) return unavailable("SWML storage is missing");
    g.vt_panel = native_find_vtable("paint_slider_toolshelf");
    g.vt_box = native_find_vtable("c_ui_vehicle_editor_paint_box");
    g.vt_button = native_find_vtable("c_ui_vehicle_editor_paint_button");
    g.vt_grid = native_find_vtable("c_ui_element_grid_container");
    g.vt_clip = native_find_vtable("c_ui_element_clip_container");
    g.vt_group = native_find_vtable("c_ui_element_composite_ext");
    g.vt_rectangle = native_find_vtable("c_ui_element_rectangle");
    g.vt_rounded = native_find_vtable("c_ui_element_rounded_rectangle");
    g.vt_point = native_find_vtable("c_ui_element_point_button"); // only for the save button's copies
    const Ptr update = qol_edit::find_quiet(hex_color::patterns::panel_update), pressed = qol_edit::find_quiet(p::panel_pressed),
              set_color = qol_edit::find_quiet(p::panel_set_color);
    const bool code = update && pressed && set_color && qol_edit::find_quiet(p::panel_set_saving) && qol_edit::find_quiet(p::panel_layout) &&
                      qol_edit::find_quiet(p::make_color_button) && qol_edit::find_quiet(p::box_layout);
    const bool classes = g.vt_panel && g.vt_box && g.vt_button && g.vt_grid && g.vt_clip && g.vt_group && g.vt_rectangle && g.vt_rounded;
    if (!code || !classes || !qol_edit::resolve("colour pages") ||
        rd_or<Ptr>(g.vt_panel + hex_color::patterns::panel_update_slot * 8) != update || rd_or<Ptr>(g.vt_panel + p::slot_pressed * 8) != pressed ||
        rd_or<Ptr>(g.vt_panel + p::slot_layout * 8) != qol_edit::find_quiet(p::panel_layout) ||
        rd_or<Ptr>(g.vt_rectangle + p::slot_draw * 8) != qol_edit::find_quiet(p::rectangle_draw) || !prepare_rail())
        return unavailable("the game's paint panel code differs from the supported version");
    read_live();
    load_colors();
    // The clicks first: without them the buttons would do nothing, so the update that shows them comes last.
    if (!hook_address(set_color, reinterpret_cast<void*>(&set_color_hook), reinterpret_cast<void**>(&original_set_color)) ||
        !hook_address(pressed, reinterpret_cast<void*>(&pressed_hook), reinterpret_cast<void**>(&original_pressed)) ||
        !hook_address(update, reinterpret_cast<void*>(&update_hook), reinterpret_cast<void**>(&original_update)))
        return unavailable("could not hook the paint panel");
    if (!hook_wheel()) swlog("colour pages: the editor's mouse code wasn't recognised; the pages turn with the marks only");
    settings_follow(&read_live);
    swlog("colour pages: on (%d pages of %d)", page_count.load(), per_page.load());
    qol::status(qol::color_pages, "on");
    return true;
}
} // namespace color_pages

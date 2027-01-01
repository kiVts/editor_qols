#pragma once
// Where everything of the colour pages goes: rows, the window of the long list a page shows, the slide between pages, the
// column of marks and how far the panel grows. UI units, y up as in the game. Kept apart from the game hooks so it can be
// tested.
#include <algorithm>
#include <cmath>

namespace color_pages {

struct Grid {
    int columns = 9;
    float cell = 0.075f, pad = 0.003125f; // cell is as high as wide; pad between cells and between rows

    float step() const { return cell + pad; }
    int rows(int colors) const { return (std::max(colors, 0) + 1 + columns - 1) / columns; }
    float height(int rows) const { return rows > 0 ? float(rows) * cell + float(rows - 1) * pad : 0.f; }
    int capacity(int rows) const { return rows * columns - 1; }
    int row(int color) const { return (color + 1) / columns; }
    int column(int color) const { return (color + 1) % columns; }
};

struct Window {
    int rows = 4;    // rows shown
    int colors = 35; // colours on a page: fewer than asked for when the rows don't fit
};
// `room` is the greatest height the grid may have. Never fewer rows than the game's own `least`.
inline Window fit(const Grid& g, int wanted, float room, int least) {
    Window w;
    const int rows = g.rows(wanted);
    int fitting = int(std::floor((room + g.pad) / g.step() + 1e-3f));
    fitting = std::max(fitting, least);
    w.rows = std::min(rows, fitting);
    w.colors = std::min(wanted, g.capacity(w.rows));
    return w;
}
// A page is a window on the one long list: the place of a page's colour in it.
inline int place(int page, int color, int per_page) { return page * per_page + color; }
// The page that shows most of what `page` showed, when a page now holds another number of colours: the one with its first colour.
inline int page_after(int page, int per_page_before, int per_page_now, int pages) {
    if (per_page_before <= 0 || per_page_now <= 0) return 0;
    return std::clamp(page * per_page_before / per_page_now, 0, std::max(pages, 1) - 1);
}

// The slide: `at` goes to the page asked for the way the game slides its own shelves out (a fifth of the way each update),
// through the pages in between. Two pages are on screen while it is between them.
struct Slide {
    float at = 0.f;
    int target = 0;

    void go(int page, int pages) { target = std::clamp(page, 0, std::max(pages, 1) - 1); }
    void jump(int page, int pages) { go(page, pages); at = float(target); }
    bool moving() const { return at != float(target); }
    void update() {
        at += (float(target) - at) * 0.2f;
        if (std::fabs(at - float(target)) < 0.004f) at = float(target);
    }
    int upper() const { return int(std::floor(at)); }        // the page with its top edge at or above the grid's
    float offset() const { return at - float(upper()); }     // how much of it has gone up, 0..1 of a page
};
// y of a page's top edge under the grid's top edge (negative: above it). `period`: from one page's top to the next one's.
inline float page_top(const Slide& s, int page, float period) { return (float(page) - s.at) * period; }

// The column of marks, one square per page, in a strip beside the grid. y down from the strip's top edge.
struct Marks {
    int pages = 0;
    float pitch = 0.f, size = 0.f, first = 0.f; // first: the first mark's middle

    float middle(int page) const { return first + float(page) * pitch; }
    // The mark nearest to `y`; -1 beyond the first and the last one.
    int hit(float y) const {
        if (pages <= 0 || pitch <= 0.f) return -1;
        const int i = int(std::floor((y - first) / pitch + 0.5f));
        return i >= 0 && i < pages ? i : -1;
    }
};
// Nothing with a single page. Squares of `size` at most, `pitch` apart at most, closer together and smaller when the strip is short.
inline Marks marks(int pages, float height, float pitch = 0.034f, float size = 0.016f) {
    Marks m;
    if (pages < 2 || height <= 0.f) return m;
    m.pages = pages;
    m.pitch = std::min(pitch, height / float(pages));
    m.size = std::min(size, m.pitch * 0.62f);
    m.first = (height - m.pitch * float(pages - 1)) * 0.5f;
    return m;
}

// The panel sits in the paint box, both with their bottom edges together; the box is centred on the left edge of the screen and
// cuts off what is outside of it. A panel higher than the box makes the box higher: `extra`, and the box goes up by half of it so
// that its bottom edge stays.
struct BoxGrowth { float extra = 0.f, box_y = 0.f; };
inline BoxGrowth grow_box(float natural_height, float natural_y, float panel_height) {
    BoxGrowth b;
    b.extra = std::max(0.f, panel_height - natural_height);
    b.box_y = natural_y + b.extra * 0.5f;
    return b;
}
// How a child of the box keeps its place on the screen while the box grows upwards, by its anchor (0-2 top, 3-5 middle, 6-8 bottom).
inline float child_shift(unsigned anchor, float extra) { return anchor < 3 ? -extra : anchor < 6 ? -extra * 0.5f : 0.f; }
// The height left for the panel between its bottom edge and the top toolbar.
inline float room_for_panel(float screen, float box_height, float box_y, float toolbar, float margin) {
    const float bottom = screen * 0.5f + box_y - box_height * 0.5f;
    return screen - toolbar - margin - bottom;
}

struct Rect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool has(float x, float y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
};

} // namespace color_pages

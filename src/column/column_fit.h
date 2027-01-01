#pragma once
#include <algorithm>

namespace editor_column {

struct Stock {        // the column as the game made it
    int rows = 0;     // the game's own rows
    float first = 0;  // first row's y (negative: below the column's top)
    float pitch = 0;  // between rows
    float pad = 0;    // under the last row
    float box_y = 0;  // the settings box's y
};
struct Space {        // where it may go
    float height = 0; // the interface's height
    float top = 0;    // top toolbar height
    float bottom = 0; // bottom toolbar height
    float margin = 0; // kept clear of each toolbar
};
struct Layout {
    float pitch = 0, height = 0, box_y = 0;
    float row_y(int row) const { return first - float(row) * pitch; }
    float first = 0;
    bool squeezed = false; // rows closer than the game's own
};

constexpr float kMinPitch = 0.10f; // the toggles are about 0.085 high

inline float column_height(const Stock& s, int rows, float pitch) {
    return -s.first + float(rows > 0 ? rows - 1 : 0) * pitch + s.pad;
}

// `extra` rows under the game's. The bottom stays where the game has it while everything fits (as one extra row
// always did); a taller column moves up as far as the top toolbar allows; one that still doesn't fit gets its rows
// closer together, down to kMinPitch.
inline Layout fit(const Stock& s, const Space& space, int extra) {
    const int rows = s.rows + extra;
    Layout l;
    l.first = s.first;
    l.pitch = s.pitch;
    const float room = space.height - space.top - space.bottom - 2 * space.margin;
    if (column_height(s, rows, l.pitch) > room && rows > 1) {
        const float pitch = (room - (-s.first) - s.pad) / float(rows - 1);
        l.pitch = std::max(kMinPitch, std::min(s.pitch, pitch));
        l.squeezed = l.pitch < s.pitch;
    }
    l.height = column_height(s, rows, l.pitch);
    const float stock_height = column_height(s, s.rows, s.pitch);
    l.box_y = s.box_y + (l.height - stock_height) / 2; // bottom where it was
    const float highest = space.height / 2 - space.top - space.margin - l.height / 2;
    const float lowest = -space.height / 2 + space.bottom + space.margin + l.height / 2;
    if (l.box_y > highest) l.box_y = highest;
    if (l.box_y < lowest) l.box_y = std::min(lowest, highest); // too tall even squeezed: keep the top in view
    return l;
}

} // namespace editor_column

#pragma once
// Where the second row is on the screen, in the interface's units (2 high, as wide as the picture is): it shares the lowest
// 0.14 .. 0.28 with the game's hints at the left edge. On narrow pictures, or with long hints, the two meet.
namespace hotbars {

inline constexpr float kNumberRoom = 0.045f; // the row's number, left of its first slot

// The toolbar is as wide as the screen, its shelf centred in it, the hotbar somewhere on the shelf.
inline float row_left(float toolbar_width, float shelf_x, float shelf_width, float bar_x) {
    return (toolbar_width - shelf_width) / 2 + shelf_x + bar_x - kNumberRoom;
}
// hint_right: the right edge of the widest hint, 0 without any.
inline bool meets_hints(float row_left_edge, float hint_right) { return hint_right > 0 && hint_right > row_left_edge; }

} // namespace hotbars

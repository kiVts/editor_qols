#pragma once
// Extra toggle buttons in the vehicle editor's right-hand column, under the game's own, laid out so the column never
// reaches into the top or bottom toolbar (column_fit.h). Used by Build Outside Bench and Part Search.
#include <cstdint>

namespace editor_column {

struct Row {
    const char* icon = "";   // one of the game's icon names
    const char* title = "";  // tooltip title (the game's style: upper case)
    const char* body = "";   // tooltip text
    void (*pressed)() = nullptr;   // a click (UI thread)
    bool (*lit)() = nullptr;       // whether the toggle shows on (read every frame)
    void (*failed)() = nullptr;    // its button couldn't be made: the row's feature must switch itself off
};

// Registers a row (before or after install; rows keep their order). -1 when full.
int add(const Row& row);
// Finds the game code and hooks the column (once; later calls return the first answer). `who` names the caller.
bool install(const char* who);

// A button of the column's kind somewhere else in the editor, its tooltip above it (as the bottom toolbar's), with a second small icon over its own that can be shown and hidden (a
// mute's cross). All of it on the UI thread, after install().
struct Single {
    const char* icon = "";
    const char* title = "";
    const char* body = "";
    void (*pressed)() = nullptr;
    const char* badge = "";      // the second icon's name
    uint32_t badge_colour = 0;   // ABGR
};
struct Made { uintptr_t button = 0, badge = 0; };
// In `parent`, its right edge at `right`, halfway up. button 0: it couldn't be made (nothing is left behind on screen).
Made make(uintptr_t parent, uintptr_t context, float right, const Single& s);
// One for a bar at the top of the screen: its left edge at `x`, halfway up, its line and tooltip as those bars have them. No badge.
Made make_top(uintptr_t parent, uintptr_t context, float x, const Single& s);
bool alive(uintptr_t parent, const Made& m);   // still that button, in that parent
void set(const Made& m, bool lit, bool badge); // every frame: whether it shows on, and its badge
void forget(const Made& m);

} // namespace editor_column

#pragma once
// Logic search's state shared by the search (logic_search.cpp: the editor interface's update, the field, the matching) and the
// card (card.cpp: the SDK widgets). UI thread only.
#include "card_layout.h"
#include "logic_match.h"

#include <cstdint>
#include <string>

namespace logic_search {

struct CardState {
    bool open = false;       // the card is shown while its canvas is
    bool front = false;      // the logic canvas is in front, with nothing of the editor's own over the card's place
    bool paused = false;     // the Escape menu is over it
    bool ready = false;      // the card's widgets exist (the field is made after them)
    bool empty = true;       // no text in the field
    Filter filter = Filter::all;
    std::string count;       // the count line; empty: the hint
    CardLayout layout;
    uint64_t revision = 0;   // bumped when anything the card shows changes
};
CardState& card();

// From the card's buttons.
void set_filter(Filter filter);

bool card_install();         // the watch that makes the widgets
void interface_gone();       // the editor's interface went away, and its blocks with it

} // namespace logic_search

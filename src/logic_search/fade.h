#pragma once
// Logic search: draws what doesn't match almost invisible, by scaling the opacity the game hands to its own draw calls.
#include "mc_editor.h"

namespace logic_search {

// Hooks the canvas function and its draws; false when one couldn't be hooked (those in place then pass everything on).
bool install_fade();

struct Canvas {
    mc::Ptr editor = 0;   // the microcontroller editor last drawn
    uint32_t frames = 0;  // how often it was
    uint64_t ms = 0;      // when
};
const Canvas& canvas();

// What the next frames show: nullptrs = everything as the game draws it. UI thread.
void set_fade(mc::AlphaOf alpha_of, mc::WireAlpha wire_alpha);

} // namespace logic_search

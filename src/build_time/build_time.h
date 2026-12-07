#pragma once
// Build Time: active editor time per vehicle, kept across saves (also under a new name) in the mod's storage, and
// shown as a vanilla row on the vehicle cards of the editor's Load and Save menus.
#include <cstdint>
#include <string>

namespace build_time {
bool install();

// For Save Folders, which adds cards of its own to the same grids:
// - a row override gives a card's top row another icon and text (true: use them instead of a time);
// - the card visibility callback runs after the game shows or hides a card (its own parts), for parts added to it.
using RowOverride = bool (*)(uintptr_t card, std::string& icon, std::string& text);
using CardVisible = void (*)(uintptr_t card, uintptr_t context, uint64_t shown);
void set_row_override(RowOverride fn);
void set_card_visible(CardVisible fn);
// The cards of the user's vehicles get the top row (Build Time is on).
bool rows_on();
// Calls to the card visibility callback are guaranteed: hooks the card's show/hide (when Build Time is off it hooks
// only that, for the callback). False when the game code differs.
bool ensure_card_visible();
} // namespace build_time

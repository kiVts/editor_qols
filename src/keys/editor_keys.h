#pragma once
// Editor QOLs' keys as rows in the game's Settings > Controls, after Spawn Vehicle, and the search key (Ctrl+F).
#include "input_bindings.h"
#include "sdk_v4.hpp"
#include <cstdint>

namespace editor_keys {
// Where the player sets a key: a row in Settings > Controls, or only Editor QOLs' settings (an SWML without such rows,
// or one whose rows would turn Ctrl+C into C), or nowhere (no actions at all).
enum class Where { controls, settings, nowhere };
const char* where_text(Where where);
// Registers `name` ("editor_qol.x") as an action of the vehicle editor, with a row `label`. `fallback` is the shipped default:
// what Reset to defaults brings back, not the key set now. The part reads its key itself (binding()): an
// action's callback comes only after the player left the workbench (editor_keys.cpp).
Where add_row(const char* name, const char* label, swml_input::Binding fallback);
// The key set now, by the same name; `fallback` when it isn't a key. A change in Controls counts at once.
swml_input::Binding binding(const char* name, swml_input::Binding fallback);
// A text box the player can see has the keyboard. `context` is the editor's UI context. UI thread.
bool typing(uintptr_t context);
// A row of the game's own Vehicle Editor section has this bare key or mouse button. UI thread.
bool game_has(swml_input::Binding key);
uint32_t modifiers_now(); // Ctrl, Shift, Alt, Windows held (SWML_KEY_* bits)

// The search key: Part Search in the vehicle editor, the logic search in the microcontroller editor. Call after both installed.
bool install_search();
} // namespace editor_keys

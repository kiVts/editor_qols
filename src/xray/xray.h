#pragma once
#include <cstdint>
#include <vector>

namespace xray {

enum class Mode : int {
    off = 0,          // the game's own drawing, nothing recorded is used
    highlight = 1,    // the matching parts drawn as the game draws them, everything else ghosted
    hide_blocks = 2,  // plain building blocks ghosted (unless they match); every other part drawn
    only_matches = 3, // only the matching parts drawn
};

// Hooks the game's chunk mesh build and the editor's body draw. Client only; call once from setup. false: X-ray is
// unavailable on this game build (nothing of it stays hooked, or what stays passes every call on unchanged); Part
// Search then still finds and lists parts and highlights logic nodes.
bool install();
bool available();

// Whether the editor vehicle's part `part` is hidden right now (by the search mode or the view box). Main thread, cheap
// (called per logic node per frame). False while X-ray is off or unavailable.
bool hidden(uintptr_t part);

// These parts flash red and everything else of the vehicle is see-through, whatever the modes and the view box say, until it is called with none. UI thread.
void flash(std::vector<uintptr_t> parts);

// What to draw, from the UI thread (any time; the next frame uses it). `parts`: component pointers of the matches.
// Mode::off, or an empty list in highlight mode, draws exactly as the game does.
void show(Mode mode, std::vector<uintptr_t> parts);

} // namespace xray

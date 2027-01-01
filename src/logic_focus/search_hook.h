#pragma once
// The logic view's side of Part Search: setup hands Logic Focus the search's result functions (part_search/results.h),
// so the logic view can highlight matching input/output nodes and the links between them. Until then (or with Part
// Search off) the logic view is drawn as before. Main thread.
#include <cstdint>

namespace logic_focus {

struct SearchHooks {
    bool (*node_matches)(uintptr_t part, uintptr_t record) = nullptr; // a drawn node's record matches
    bool (*part_matches)(uintptr_t part) = nullptr;                   // the part itself matches
    bool (*active)() = nullptr;                                       // a search with matches is active
    uint64_t (*version)() = nullptr;                                  // changes with the result
};
void set_search(const SearchHooks& hooks);

// Hidden parts (X-ray / View Box: xray::hidden): the logic view leaves out every node of a part for which `hidden`
// is true (not drawn, not hovered, so no link can be dragged from or to it) and every link with such a node at one
// end. Null: nothing left out. Call once at setup, after X-ray's install; main thread, called per node and per frame.
void set_hidden(bool (*hidden)(uintptr_t part));

} // namespace logic_focus

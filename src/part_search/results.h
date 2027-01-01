#pragma once
// Part Search's current result, for the features that show it (the logic view highlight in logic_focus).
// Main thread only (the editor's update and the logic view's draw); implemented in part_search.cpp.
#include <cstdint>

namespace part_search {

bool node_matches(uintptr_t part, uintptr_t record);
// Whether the part itself matches (its own name, type name or microcontroller name).
bool part_matches(uintptr_t part);
// True while a search with at least one match is active (the logic view then dims what doesn't match).
bool active();
// Changes whenever the result changes (cache invalidation).
uint64_t version();

} // namespace part_search

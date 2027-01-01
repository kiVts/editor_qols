#pragma once
// X-ray's side of the view box (src/view_box/): while it is on, only the given parts of the editor's vehicle are drawn
// (on top of whatever the search mode shows). Implemented in xray.cpp. UI thread.
#include <cstdint>
#include <vector>

namespace xray {
// `inside`: component pointers of the parts wholly inside the box. on = false: no box (drawn as the search mode says).
void show_box(bool on, std::vector<uintptr_t> inside);
} // namespace xray

#pragma once
// One mod status line for all features: each feature reports its own part.
namespace qol {
enum Feature { pipes, settings_copy, spawn_info, build_time, logic_focus, hex_color, autosave_thumb, save_folders,
               centre_of_lift, build_area, feature_count };
void status(Feature feature, const char* fmt, ...);
}

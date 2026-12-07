#include "qol_status.h"
#include "sdk.h"
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace qol {
namespace {
std::mutex lock;
std::string parts[feature_count] = {"off", "off", "off", "off", "off", "off", "off", "off", "off", "off"};
}
void status(Feature feature, const char* fmt, ...) {
    char text[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    std::lock_guard guard(lock);
    parts[feature] = text;
    mod_status("Smart Piping: %s | Settings Copy: %s | Spawn Info: %s | Build Time: %s | Logic Focus: %s | Hex Colour: %s"
               " | Fast Autosave: %s | Save Folders: %s | Centre of Lift: %s | Build Outside Bench: %s",
               parts[pipes].c_str(), parts[settings_copy].c_str(), parts[spawn_info].c_str(),
               parts[build_time].c_str(), parts[logic_focus].c_str(), parts[hex_color].c_str(),
               parts[autosave_thumb].c_str(), parts[save_folders].c_str(), parts[centre_of_lift].c_str(), parts[build_area].c_str());
}
}

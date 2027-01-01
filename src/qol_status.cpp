#include "qol_status.h"
#include "sdk.h"
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace qol {
namespace {
std::mutex lock;
constexpr const char* kNames[feature_count] = {"Smart Piping", "Settings Copy", "Spawn Info", "Build Time", "Logic Focus", "Hex Colour", "Fast Autosave",
    "Save Folders", "Centre of Lift", "Build Outside Bench", "Text Fields", "Editor Chat", "X-ray", "Part Search", "View Box", "Link Tracer",
    "Logic Search", "Second Hotbar", "Colour Pages"};
struct Parts {
    std::string text[feature_count];
    Parts() { for (auto& t : text) t = "off"; }
    std::string& operator[](int i) { return text[i]; }
} parts;
}
void status(Feature feature, const char* fmt, ...) {
    char text[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    std::lock_guard guard(lock);
    parts[feature] = text;
    // The line holds 511 characters: only what isn't simply on is named, so after a game update nothing falls off its end.
    std::string line;
    int on = 0;
    for (int i = 0; i < feature_count; ++i) {
        const std::string& s = parts[i];
        if (s == "on" || s.rfind("on ", 0) == 0 || s.rfind("active", 0) == 0) { ++on; if (s.find("unavailable") == s.npos) continue; }
        if (!line.empty()) line += " | ";
        line += std::string(kNames[i]) + ": " + s;
    }
    mod_status("%d of %d parts on%s%s", on, int(feature_count), line.empty() ? "" : " | ", line.c_str());
}
}

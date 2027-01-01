#pragma once

namespace text_fields {
struct Settings {
    double font_scale = .8;   // glyph size relative to the game's
    double box_height = .21;  // larger multi-line property boxes, native UI units
};
bool install(const Settings& settings);
} // namespace text_fields

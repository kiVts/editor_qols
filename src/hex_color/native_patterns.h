#pragma once
namespace hex_color::patterns {
inline constexpr const char* panel_update =
    "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 30 49 8B F0 48 8B D9 E8 ?? ?? ?? ?? 0F 57 D2 0F 57 DB 8B 4B 68 85 C9 "
    "74 49 83 E9 01 74 2B 83 E9 01 74 12 83 F9 01 75 4D 80 7B 74 00 75 47 F3 0F 10 5B 10 EB 40 80 7B 74 00 75 3A F3 "
    "0F 10 5B 10 0F 57 1D ?? ?? ?? ?? EB 2C 80 7B 74 00 74 05";
inline constexpr int panel_update_slot = 3;
inline constexpr const char* editor_reads =
    "48 8B 48 68 48 8B 89 90 00 00 00 48 8B 89 88 00 00 00 E8 ?? ?? ?? ?? F3 0F 2C C0 88 44 24 58 48 8B 86 ?? ?? ?? "
    "?? 48 8B 48 68 48 8B 89 90 00 00 00 48 8B 89 90 00 00 00 E8 ?? ?? ?? ?? F3 0F 2C C0 88 44 24 59 48 8B 86 ?? ?? "
    "?? ?? 48 8B 48 68 48 8B 89 90 00 00 00 48 8B 89 98 00 00 00 E8 ?? ?? ?? ?? F3 0F 2C C0 88 44 24 5A";
inline constexpr int editor_reads_slider[3] = {14, 52, 90};
inline constexpr int editor_reads_call[3] = {18, 56, 94};
inline constexpr int editor_reads_byte[3] = {30, 68, 106};
} // namespace hex_color::patterns

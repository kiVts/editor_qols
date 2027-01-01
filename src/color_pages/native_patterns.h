#pragma once
namespace color_pages::patterns {
inline constexpr const char* panel_pressed =
    "40 53 44 8B 99 C0 00 00 00 48 8B DA 45 33 C9 90 45 3B CB 74 43 8B 81 BC 00 00 00 33 D2 41 03 C1 F7 B1 B8 00 00 00 48 "
    "8B 81 B0 00 00 00 48 8B 14 D0 48 8B 81 A0 00 00 00 48 3B 90 90 00 00 00 74 05 41 FF C1 EB CA 8B 42 68 89 81 C8 00 00 "
    "00 8B 42 70 89 81 CC 00 00 00 48 8B 49 50 48 85 C9 74 14 48 8B 01 41 B9 01 00 00 00 48 8B D3 5B 48 FF A0 08 01 00 00 "
    "5B C3";
// The panel's save mode was on when a colour was pressed (panel, ui, place, colour): the button with that place gets the
// colour. A place without a button does nothing. The editor then writes the game's list, for places the list has.
inline constexpr const char* panel_set_color =
    "48 89 5C 24 08 8B 99 C0 00 00 00 4C 8B D9 45 33 D2 44 3B D3 74 5C 41 8B 83 BC 00 00 00 33 D2 41 03 C2 41 F7 B3 B8 00 "
    "00 00 49 8B 83 B0 00 00 00 48 8B 0C D0 44 39 41 70 74 05 41 FF C2 EB D2 44 89 49 68 48 8B 49 60 44 38 49 60 75 21 41 "
    "8B C1 C1 E8 08 38 41 61 75 16 41 8B C1 C1 E8 10 38 41 62 75 0B 41 8B C1 C1 E8 18 38 41 63 74 04 44 89 49 60 48 8B 5C "
    "24 08 C3";
inline constexpr const char* panel_set_saving =
    "88 91 D0 00 00 00 44 0F B6 DA 44 8B 91 C0 00 00 00 4C 8B C9 45 33 C0 45 3B C2 74 27 41 8B 81 BC 00 00 00 33 D2 41 03 "
    "C0 41 F7 B1 B8 00 00 00 49 8B 81 B0 00 00 00 41 FF C0 48 8B 0C D0 44 88 59 74 EB D4 C3";
inline constexpr const char* panel_layout =
    "48 89 5C 24 08 57 48 83 EC 30 48 8B 81 80 00 00 00 48 8B D9 0F 29 74 24 20 48 8B FA 0F 57 F6 C7 40 0C 00 00 00 00 48 "
    "8B 81 80 00 00 00 F3 0F 5C 70 14 48 8B 81 A0 00 00 00 F3 0F 11 70 0C 48 8B 89 A0 00 00 00 48 8B 01 FF 90 28 01 00 00 "
    "48 8B 83 A0 00 00 00 48 8B D7 F3 0F 10 40 14 48 8B 83 88 00 00 00 F3 0F 58 05 ?? ?? ?? ?? F3 0F 5C F0 F3 0F 11 70 0C "
    "48 8B 83 88 00 00 00 F3 0F 5C 70 14 48 8B 83 90 00 00 00 F3 0F 11 70 0C 48 8B 83 90 00 00 00 F3 0F 5C 70 14 48 8B 83 "
    "98 00 00 00 F3 0F 11 70 0C 48 8B 83 98 00 00 00 48 8B 4B 78 F3 0F 5C 70 14 48 8B 83 A0 00 00 00 8B 40 10 0F 54 35 ?? "
    "?? ?? ?? 89 41 10 48 8B 43 78 F3 0F 11 70 14 48 8B 43 78 48 8B 4B 58";
inline constexpr const char* make_color_button =
    "4D 8B A6 A0 00 00 00 B9 78 00 00 00 E8 ?? ?? ?? ?? 48 8B F0 48 89 45 77 48 8D 05 ?? ?? ?? ?? 48 89 06 33 C9 48 89 4E "
    "08 C7 46 10 9A 99 99 3D 48 C7 46 14 9A 99 99 3D 66 C7 46 1C 01 00 88 4E 1E 48 89 4E 20 C7 46 28 00 00 80 3F 48 8D 05 "
    "?? ?? ?? ?? 48 89 06 48 8D 46 30 48 89 45 7F 48 89 08 48 89 48 08 89 48 10 66 89 4E 48 89 7E 4A 48 8D 05 ?? ?? ?? ?? "
    "48 89 06 48 89 4E 50 48 8D 05 ?? ?? ?? ?? 48 89 06 89 5E 68 C7 46 6C 4B 00 00 00 44 89 6E 70 88 4E 74 4C 8B C6 48 8B "
    "55 6F 49 8B CC E8";
inline constexpr const char* box_layout =
    "48 8B 81 80 00 00 00 4C 8B C1 F3 0F 10 1D ?? ?? ?? ?? 4C 8B CA C7 40 0C CD CC CC BC 48 8B 81 88 00 00 00 C7 40 0C CD "
    "CC CC BC 48 8B 81 80 00 00 00 F3 0F 5C 58 14 48 8B 41 60 F3 0F 11 58 0C 48 8B 41 60 F3 0F 5C 58 14 48 8B 41 78 F3 0F "
    "11 58 0C 48 8B 51 60 48 8B 41 78 F3 0F 10 40 14 F3 0F 58 05 ?? ?? ?? ?? 48 8B 81 90 00 00 00 F3 0F 5C D8 0F 54 1D ?? "
    "?? ?? ?? F3 0F 11 59 14 F3 0F 10 40 10 48 8B 89 88 00 00 00 F3 0F 5F 41 10 49 8B 48 58";
inline constexpr const char* rectangle_draw =
    "48 8B C4 53 55 56 57 41 56 41 57 48 81 EC A8 00 00 00 0F 29 70 B8 0F 29 78 A8 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 "
    "24 70 F3 0F 10 49 10 4C 8B FA F3 0F 10 41 14 48 8B F1 F3 0F 10 B4 24 00 01 00 00 49 8D 88 A0 00 00 00 F3 0F 10 BC 24 "
    "08 01 00 00 49 8B D1 F3 0F 11 4C 24 30 4D 8B F1 F3 0F 11 44 24 44 49 8B E8 F3 0F 11 74 24 60 F3 0F 11 7C 24 64 48 C7 "
    "44 24 38 00 00 00 00 48 C7 44 24 48 00 00 00 00 48 C7 44 24 58 00 00 80 3F C7 44 24 68 00 00 00 00 C7 44 24 6C 00 00 "
    "80 3F C7 44 24 34 00 00 00 00 C7 44 24 40 00 00 00 00 48 C7 44 24 50 00 00 00 00 E8 ?? ?? ?? ?? 0F B6 46 5C 48 8D 54 "
    "24 30 44 8B 46 58";
inline constexpr const char* editor_mouse =
    "40 55 56 41 54 41 55 41 56 48 8D AC 24 90 FD FF FF 48 81 EC 70 03 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 A0 01 "
    "00 00 83 B9 ?? ?? 00 00 09 49 8B F0 4C 8B A5 C8 02 00 00 4C 8B EA 4C 8B F1 75 3C 8B 85 E0 02 00 00";
inline constexpr int slot_pressed = 33, slot_layout = 39, slot_draw = 4, slot_mouse = 11;
// In hex_color::patterns::editor_reads: the editor's field with its interface.
inline constexpr int editor_reads_interface = 34;
} // namespace color_pages::patterns

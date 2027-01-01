#pragma once
namespace save_folders::patterns {
// grid_relayout: file grid: filter, sort and lay out the cards (grid, context). Matches per build: [1, 1, 1, 1, 1]
inline constexpr const char* grid_relayout =
    "40 55 48 83 EC 50 48 89 74 24 68 48 8B EA 48 89 7C 24 70 48 8B F1 8B 89 20 01 00 00 4C 89 74 24 48 4C 89 7C 24 40 85 C9 74 1E 83 E9 01 74 0F 83 F9 01 75 1C 48 8B CE E8 ?? ?? ?? ?? EB 12 48 8B CE E8 ?? ?? ?? ?? EB 08 48 8B CE E8 ?? ?? ?? ?? 45 33 FF 45 8B F7 41 8B FF 44 39 7E 68 0F 86 ?? ?? ?? ??";
// save_fill: save view: (re)build its grid from data/vehicles (view, context, clear). Matches per build: [1, 1, 1, 1, 1]
inline constexpr const char* save_fill =
    "48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 80 FE FF FF 48 81 EC 80 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 70 01 00 00";
// save_fill, as Stormworks v1.15.28 builds it (a smaller stack frame; same arguments and fields).
inline constexpr const char* save_fill_1_15_28 =
    "48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 90 FE FF FF 48 81 EC 70 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 68 01 00 00 41 0F B6 F8 4C 8B F2 48 89 55 B0 4C 8B E9 48 89 8D 80 00 00 00 33 F6 44 8B FE 89 74 24 60 48 89 B5 90 00 00 00 48 89 B5 98 00 00 00 89 B5 A0 00 00 00 48 89 74 24 78 48 89 75 80 48 8D 4C 24 78 E8 ?? ?? ?? ?? 90 48 89 75 68 48 89 75 70 89 75 70 8D 56 01 48 8D 4D 68 E8 ?? ?? ?? ?? 44 8B 45 70 49 FF C0 48 8D 15 ?? ?? ?? ?? 4C 8B 65 68 49 8B CC";
// dropdown_fill: file grid: refill the group dropdown (grid, context, groups*). Matches per build: [1, 1, 1, 1, 1]
inline constexpr const char* dropdown_fill =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 40 48 8B EA 48 8B F1 33 DB 4C 89 81 D8 00 00 00 48 8B 89 E8 00 00 00 E8 ?? ?? ?? ?? 48 8B BE E8 00 00 00 BA 99 0A 00 00 48 8D 4C 24 28 E8 ?? ?? ?? ?? 90 4C 8B C8 41 B8 FF FF FF FF 48 8B D5 48 8B CF E8 ?? ?? ?? ?? 90 48 8B 4C 24 28";
// dropdown_select: dropdown: select the row with this value, update its label (list, context, value). Matches per build: [1, 1, 1, 1, 1]
inline constexpr const char* dropdown_select =
    "48 89 5C 24 18 55 48 83 EC 20 8B 99 B0 00 00 00 45 33 C9 48 8B EA 85 DB 74 7F 44 8B 91 AC 00 00 00 48 89 74 24 30 48 8B B1 A0 00 00 00 48 89 7C 24 38 8B B9 A8 00 00 00 0F 1F 84 00 00 00 00 00";
// group_remove: groups ring: remove entry i, freeing it (ring, i). Matches per build: [1, 1, 1, 1, 1]
inline constexpr const char* group_remove =
    "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 8B FA 48 8B D9 8B 41 0C 03 C2 33 D2 F7 71 08 48 8D 0C 92 48 8B 03 48 8D 34 C8 48 89 74 24 30 48 8D 4E 10 E8 ?? ?? ?? ?? 90 48 8B 0E 33 ED 48 85 C9 74 09 E8 ?? ?? ?? ?? 48 89 6E 08 8B 4B 10 8D 41 FF 3B F8 73 59 66 0F 1F 44 00 00";
// name_remove: string ring: remove entry i, freeing it (ring, i). Matches per build: [1, 1, 1, 1, 1]
inline constexpr const char* name_remove =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 8B 41 0C 8B FA 44 8B 41 08 03 C2 33 D2 48 8B D9 41 F7 F0 33 ED 8B F2 48 C1 E6 04 48 03 31 48 8B 0E 48 85 C9 74 0D E8 ?? ?? ?? ?? 48 89 6E 08 44 8B 43 08 8B 4B 10 8D 41 FF 3B F8 73 3C 8B 4B 0C 33 D2 4C 8B 13 03 CF FF C7 8D 41 01";
inline constexpr const char* group_append_site =
    "66 66 0F 1F 84 00 00 00 00 00 0F B6 0C 02 38 08 0F 85 ?? ?? ?? ?? 48 FF C0 49 3B C0 72 EC 4C 8B BC 24 A8 00 00 00 0F 1F 40 00 49 8B CF E8 ?? ?? ?? ?? 4C 8B F0 48 89 5C 24 30 48 89 5C 24 38 89 5C 24 38 BA 01 00 00 00";
inline constexpr int group_append_call = 0x2d;
inline constexpr const char* name_append_site =
    "66 66 0F 1F 84 00 00 00 00 00 0F B6 0C 02 38 08 0F 85 ?? ?? ?? ?? 48 FF C0 49 3B C0 72 EC 4C 8B BC 24 90 00 00 00 0F 1F 40 00 49 8B CF E8 ?? ?? ?? ?? 48 8B D8 48 89 7C 24 30 48 89 7C 24 38 89 7C 24 38 BA 01 00 00 00";
inline constexpr int name_append_call = 0x2d;
inline constexpr const char* new_card_rect_site =
    "89 44 24 40 8B 45 7F 89 44 24 38 89 4C 24 30 44 89 64 24 28 F3 0F 11 74 24 20 41 0F 28 D8 F3 0F 10 3D ?? ?? ?? ?? 0F 28 D7 41 0F 28 CA 48 8B CA E8 ?? ?? ?? ?? 48 8B F8 41 8B 4E 40 45 8B 46 38 41 3B C8 75 1F 43 8D 14 00";
inline constexpr int rect_ctor_call = 0x30;
inline constexpr const char* new_card_icon_site =
    "0F 28 C8 F3 41 0F 58 CA F3 0F 5C C8 C7 44 24 40 01 00 00 00 8B 45 67 89 44 24 38 8B 45 77 89 44 24 30 48 8D 45 BF 48 89 44 24 28 44 89 64 24 20 41 0F 28 D8 0F 28 D7 48 8B CB E8 ?? ?? ?? ?? 90 4C 8B C0 49 8B D7 49 8B CE E8 ?? ?? ?? ?? 49 89 46 78 4C 8D 9C 24 F0 00 00 00 41 0F 28 73 F0";
inline constexpr int icon_ctor_call = 0x3a;
inline constexpr int add_child_call = 0x49;
inline constexpr const char* action_dispatch =
    "8B 85 B8 03 00 00 83 C0 FE 3D 8F 00 00 00 0F 87 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 8B 8C 82 ?? ?? ?? ?? 48 03 CA FF E1";
inline constexpr const char* sort_button =
    "48 8B C4 4C 89 48 20 4C 89 40 18 48 89 48 08 55 53 56 57 41 54 41 56 41 57 48 8D 68 A9 48 81 EC B0 00 00 00 "
    "0F 29 70 B8 4D 8B F1 4D 8B F8 48 8B F2 B9 A8 00 00 00 E8 ?? ?? ?? ?? 48 89 45 CF C7 45 5F C0 78 56 FF";
inline constexpr const char* tooltip_show =
    "80 B9 A0 00 00 00 00 75 71 8B 81 9C 00 00 00 BA FF FF FF FF C6 81 A0 00 00 00 01 C6 41 1C 01 44 8D 42 02 41 3B C0 "
    "77 08 85 C0 41 0F 44 D0 EB 0A 83 F8 02 44 0F 44 C2 41 8B D0 0F B6 81 90 00 00 00 45 33 C0 66 0F 6E C2 0F 5B C0 88 "
    "41 72 0F B6 41 71 C6 41 70 01 48 C7 81 80 00 00 00 0F 00 00 00 88 41 73";
inline constexpr const char* hover_on = "80 B9 A0 00 00 00 00 74 0F C7 81 A4 00 00 00 01 00 00 00 E9";
inline constexpr const char* hover_off = "C7 81 A4 00 00 00 00 00 00 00 E9";

} // namespace save_folders::patterns

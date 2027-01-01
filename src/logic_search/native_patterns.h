#pragma once
namespace logic_search::patterns {
inline constexpr const char* canvas_entry =
    "40 55 57 48 8D AC 24 D8 FC FF FF 48 81 EC 28 04 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 50 02 00 00 44 8B 8A "
    "?? ?? 00 00 48 8B FA 44 8B 82 ?? ?? 00 00 48 89 55 C0 33 D2 4C 89 AC 24 10 04 00 00 4C 8B E9 33 C9 FF 15 ?? ?? ?? "
    "?? C7 44 24 44 68 BA C8 FF 8B 54 24 44 E8 ?? ?? ?? ?? 41 83 BD ?? ?? 00 00 13 0F 85 ?? ?? ?? ??";
inline constexpr const char* canvas_state =
    "49 8B 85 ?? ?? 00 00 45 33 FF 49 8B 9D ?? ?? 00 00 4D 8B B5 ?? ?? 00 00 49 8B B5 ?? ?? 00 00 49 8B BD ?? ?? 00 00 "
    "48 89 45 A0 B8 01 00 00 00 89 44 24 7C 44 89 7D 98";
inline constexpr const char* block_loop =
    "41 8B 85 ?? ?? 00 00 33 D2 03 C1 41 8B FE 41 F7 B5 ?? ?? 00 00 49 8B 85 ?? ?? 00 00 45 8B C6 4C 8B 3C D0 45 8B 4F "
    "48 45 85 C9 74 35 45 8B 57 44 45 8B 5F 40 49 8B 77 38 0F 1F 84 00 00 00 00 00 33 D2 43 8D 04 02 41 F7 F3 8D 4F 01 "
    "48 8B 04 D6 80 78 20 00 0F 45 CF 41 FF C0 8B F9 45 3B C1 72 DF 49 8B 07 49 8B CF 41 8B 77 30 FF 50 08 0F 28 05 ?? "
    "?? ?? ?? 3B FE 0F 28 0D ?? ?? ?? ?? B8 01 00 00 00 0F 47 F7 0F 29 45 50 0F 28 05 ?? ?? ?? ?? 83 FE 01 0F 29 4D 60 "
    "0F 28 0D ?? ?? ?? ?? 0F 42 F0 0F 29 8D 80 00 00 00 FF C6 0F 29 45 70 83 FE 3F F3 41 0F 10 47 0C B8 3F 00 00 00 0F "
    "47 F0 F3 0F 11 85 80 00 00 00 F3 41 0F 10 4F 10 89 74 24 78 F3 0F 11 8D 84 00 00 00 4C 39 7D 90 75 0D 48 83 7C 24 "
    "70 00 75 05 40 B7 01 EB 03 40 32 FF 80 7C 24 38 00 74 13 49 8B D7 49 8B CD E8 ?? ?? ?? ?? 84 C0 74 04 B0 01 EB 02 "
    "32 C0";
inline constexpr const char* plate =
    "4D 8B 85 ?? ?? 00 00 8D 46 FF 48 8D 04 C0 F3 44 0F 11 44 24 28 49 8D 95 ?? ?? 00 00 48 8D 14 C2 48 8D 44 24 30 4C "
    "8D 4D 50 48 89 44 24 20 49 8D 8D ?? ?? 00 00 E8 ?? ?? ?? ?? F3 41 0F 10 95 ?? ?? 00 00";
inline constexpr const char* block_text =
    "49 8B 57 18 48 8D 4C 24 68 4D 8B 85 ?? ?? 00 00 4C 8B C8 F3 0F 11 74 24 28 48 89 4C 24 20 49 8D 8D ?? ?? 00 00 48 "
    "8B 52 28 4D 8B 80 ?? ?? 00 00 E8 ?? ?? ?? ??";
inline constexpr const char* node_loop =
    "41 8B 85 ?? ?? 00 00 33 D2 03 C1 41 F7 B5 ?? ?? 00 00 49 8B 85 ?? ?? 00 00 48 8B 14 D0 4C 8B 7A 48 4D 85 FF 0F 84 "
    "?? ?? ?? ?? 45 8B 4F 48 33 C0 44 8B 72 30 8B F8 44 89 74 24 78";
inline constexpr const char* wire_input =
    "F7 76 40 48 8B 46 38 4C 8B 34 D0 49 8B CE 49 8B 06 FF 10 48 85 C0 74 0E 49 8B 06 49 8B CE FF 10 80 78 20 00 75 41";
inline constexpr const char* wire_source =
    "8B 46 44 33 D2 41 03 C7 F7 76 40 48 8B 46 38 48 8B 0C D0 48 8B 01 FF 50 48 4C 8B E0 48 85 C0 0F 84 ?? ?? ?? ?? 4C "
    "39 70 08 0F 84 ?? ?? ?? ?? 4C 8B 4C 24 48";
inline constexpr const char* wire_type =
    "45 84 C0 75 17 84 C0 75 13 48 8B 01 FF 50 10 8B D0 48 8D 4D 9C E8 ?? ?? ?? ?? EB 0D C7 44 24 3A FF FF FF FF 48 8D "
    "44 24 3A 49 8B 5C 24 08 45 33 C0 8B 00 89 44 24 78";
inline constexpr const char* wire_index =
    "45 85 DB 74 34 45 8B 54 24 10 45 3B C2 74 2A 8B 43 44 33 D2 41 03 C0 41 FF C0 F7 73 40 48 8B 43 38 48 8B 0C D0 41 "
    "8D 41 01 44 38 71 20 41 0F 45 C1 44 8B C8 45 3B C3";
inline constexpr const char* wire_draw =
    "F3 0F 10 46 0C 4C 8D 4C 24 78 F3 0F 58 76 10 F3 0F 58 53 0C F3 0F 58 4B 10 F3 41 0F 58 C2 49 8B CD 4C 8D 45 90 48 "
    "8D 55 80 F3 0F 11 75 94 F3 0F 11 55 80 F3 0F 11 4D 84 F3 0F 11 45 90 E8 ?? ?? ?? ??";
inline constexpr const char* bridge_loop =
    "41 8B 85 ?? ?? 00 00 33 D2 41 03 C4 33 DB 41 F7 B5 ?? ?? 00 00 49 8B 85 ?? ?? 00 00 45 33 C0 4C 8B 34 D0 45 8B 4E "
    "48 45 85 C9 74 35 45 8B 56 44";
inline constexpr const char* catalogue =
    "49 8B 07 49 8B CF FF 50 08 84 C0 0F 85 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B D8 49 8B 17 49 8B CF FF 12 8B F8 48 C1 E7 "
    "07 48 03 3B 4C 89 6C 24 28 4C 89 6C 24 30 8B 57 28 89 54 24 30 FF C2 48 8D 4C 24 28";
inline constexpr const char* visitor =
    "48 89 74 24 20 57 41 54 41 57 48 83 EC 20 8B 41 20 49 8B F1 49 8B F8 4C 8B E2 4C 8B F9 85 C0 0F 85 ?? ?? ?? ?? 4C "
    "89 74 24 50 38 41 24 0F 85 ?? ?? ?? ?? 4D 85 C9 74 78 4D 8B D1 41 38 01 74 09 49 FF C2 41 80 3A 00 75 F7 4D 8B 48 "
    "30 4C 2B D6 4D 85 C9 0F 84 ?? ?? ?? ?? 45 33 F6 4C 8D 1D ?? ?? ?? ?? 49 8B 01 48 85 C0 74 06 49 8B 49 10 EB 06 49 "
    "8B CE 49 8B C3 49 3B CA 75 26 4C 8D 04 01 49 3B C0 73 2F 48 8B D6 48 2B D0 0F 1F 44 00 00 0F B6 0C 02 38 08 75 0A "
    "48 FF C0 49 3B C0 72 F0 EB 12 4D 8B 49 58 4D 85 C9 75 B8 E9 ?? ?? ?? ?? 4D 8B 48 30 4D 85 C9 0F 84 ?? ?? ?? ?? 48 "
    "8B 4C 24 60 4D 8B C7 49 8B D4 48 8B 01 FF 50 28";
inline constexpr const char* mouse_over_ui =
    "40 57 48 83 EC 20 83 B9 ?? ?? 00 00 13 66 49 0F 6E C0 48 89 5C 24 30 48 8B D9 75 1D 48 8B 81 ?? ?? 00 00 4C 8B 80 "
    "?? ?? 00 00 41 80 B8 88 00 00 00 00 74 05 40 B7 01 EB 03 40 32 FF 48 8B 89 ?? ?? 00 00 80 79 60 00 74 12";
inline constexpr const char* prim_mesh =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48 8B 41 30 49 8B D8 45 33 C0 48 8B F2 48 8B F9 8B 48 08 41 8D 50 01 "
    "FF 15 ?? ?? ?? ?? 48 8B 47 40 F3 0F 10 4C 24 68 8B 48 08 FF 15 ?? ?? ?? ?? 4C 8B 4C 24 60 F3 0F 10 25 ?? ?? ?? ??";
inline constexpr int canvas_state_mode = 97, canvas_selected = 3, canvas_pulled = 13;
inline constexpr int blocks_head = 3, blocks_capacity = 17, blocks_data = 24;
inline constexpr int plate_meshes = 24, plate_renderer = 49, plate_call = 53;
inline constexpr int block_text_call = 48;
inline constexpr int box_selected_call = 253;
inline constexpr int nodes_head = 3, nodes_capacity = 14, nodes_data = 21;
inline constexpr int wire_draw_call = 61;
inline constexpr int bridges_head = 3, bridges_capacity = 17, bridges_data = 24;
inline constexpr int catalogue_call = 17;
inline constexpr int ui_state = 8, ui_interface = 31, ui_inventory = 38, ui_inventory_open = 45, ui_properties = 63, ui_properties_shown = 69;
} // namespace logic_search::patterns

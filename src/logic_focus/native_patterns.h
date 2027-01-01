#pragma once
namespace logic_focus::patterns {
inline constexpr const char* link_hover =
    "4D 8B 87 ?? ?? 00 00 4D 85 C0 74 20 41 3B 87 ?? ?? 00 00 75 17 41 3B 8F ?? ?? 00 00 75 0E 41 3B 97 ?? ?? 00 00 "
    "75 05 41 B5 01 EB 08 45 32 ED 4D 85 C0 74 20 45 3B 8F ?? ?? 00 00 75 17 45 3B 97 ?? ?? 00 00 75 0E 45 3B 9F ?? "
    "?? 00 00 75 05 41 B4 01 EB 03 45 32 E4";
inline constexpr int link_hover_hovered = 3, link_hover_x = 15, link_hover_y = 24, link_hover_z = 33;
inline constexpr const char* link_color =
    "8B 56 28 83 FA 08 74 0A F3 0F 10 35 ?? ?? ?? ?? EB 08 F3 0F 10 35 ?? ?? ?? ?? 48 8D 8D AC 01 00 00 E8 ?? ?? ?? ?? "
    "8B 00 4C 8B 6C 24 70 41 0F 10 45 00 0F 11 85 28 02 00 00 F2 41 0F 10 4D 10 F2 0F 11 8D 38 02 00 00 0F 10 45 C0 "
    "0F 29 85 C0 00 00 00 F2 0F 10 4D D0 F2 0F 11 8D D0 00 00 00 0F 10 45 F0 0F 29 85 A0 00 00 00 F2 0F 10 4D 00 "
    "F2 0F 11 8D B0 00 00 00 F3 0F 11 74 24 50 F3 0F 10 44 24 7C F3 0F 11 44 24 48 F3 0F 10 44 24 60 F3 0F 11 44 24 "
    "40 89 44 24 30 48 8D 85 C0 00 00 00 48 89 44 24 28 48 8D 85 A0 00 00 00 48 89 44 24 20 4C 8D 8D 28 02 00 00 "
    "4C 8D 85 D0 10 00 00 49 8B CF E8 ?? ?? ?? ??";
inline constexpr int link_color_hook = 177;
inline constexpr unsigned char link_color_expected[] = {0x4C, 0x8D, 0x8D, 0x28, 0x02, 0x00, 0x00,
                                                        0x4C, 0x8D, 0x85, 0xD0, 0x10, 0x00, 0x00};
inline constexpr int link_color_from = 176, link_color_to = 164, link_color_colour = 152, link_color_near = 148,
                     link_color_far = 136;
inline constexpr int link_color_entry_size = 0x2c; // the link's two voxels and type, read as its identity
inline constexpr const char* shader_camera =
    "F2 0F 10 5D 78 F2 0F 10 55 70 F2 0F 10 4D 68 48 8B 46 38 66 0F 5A DB 8B 48 08 66 0F 5A D2 66 0F 5A C9";
inline constexpr int shader_camera_x = 14, shader_camera_y = 9, shader_camera_z = 4;
inline constexpr const char* node_size =
    "83 F8 02 76 2A 83 FA 08 74 25 45 85 E4 74 10 F3 41 0F 10 9F ?? ?? 00 00 F3 0F 11 5D 14 EB 1E F3 41 0F 10 9F ?? "
    "?? 00 00 F3 0F 11 5D 14 EB 0E F3 41 0F 10 87 ?? ?? 00 00 F3 0F 11 45 14";
inline constexpr int node_size_a = 20, node_size_b = 36, node_size_c = 52;
inline constexpr int node_size_radius = 28;
inline constexpr const char* node_small =
    "80 7C 24 79 00 74 0B F3 41 0F 10 B7 ?? ?? 00 00 EB 05 F3 0F 10 75 14";
inline constexpr int node_small_size = 12;
inline constexpr int node_small_hook = 0, node_small_radius = 22;
inline constexpr unsigned char node_small_expected[] = {0x80, 0x7C, 0x24, 0x79, 0x00};
inline constexpr const char* node_hover =
    "49 8B 87 ?? ?? 00 00 44 8B 8D 18 01 00 00 44 8B 85 14 01 00 00 8B 95 10 01 00 00 4C 8B 9D E0 00 00 00 48 8B B5 "
    "F8 00 00 00 48 85 C0 74 36 49 3B C3 75 31 49 39 B7 ?? ?? 00 00 75 28 41 3B 97 ?? ?? 00 00 75 1F BF 01 00 00 00 "
    "45 3B 87 ?? ?? 00 00 75 16 45 0F B6 D2 45 3B 8F ?? ?? 00 00 44 0F 44 D7 EB 05 BF 01 00 00 00 49 8B 87 ?? ?? 00 "
    "00 48 85 C0 74 2F 49 3B C3 75 2A 49 39 B7 ?? ?? 00 00 75 21 41 3B 97 ?? ?? 00 00 75 18 45 3B 87 ?? ?? 00 00 75 "
    "0F 45 0F B6 D2 45 3B 8F ?? ?? 00 00";
inline constexpr int node_hover_length = 160; // node_queue follows right after
inline constexpr int node_hover_hovered = 3, node_hover_drag = 108;
inline constexpr int node_hover_x = 23, node_hover_y = 17, node_hover_z = 10, node_hover_node = 30;
inline constexpr int node_hover_hovered_body = 54, node_hover_hovered_x = 63, node_hover_hovered_y = 77,
                     node_hover_hovered_z = 90, node_hover_body = 37;
inline constexpr const char* node_queue =
    "44 0F 44 D7 80 7C 24 68 00 0F 85 ?? ?? ?? ?? 45 84 D2 0F 84 ?? ?? ?? ?? 8B 8D 80 00 00 00 44 8B 45 78 41 3B C8";
inline constexpr int node_queue_hook = 24;
inline constexpr unsigned char node_queue_expected[] = {0x8B, 0x8D, 0x80, 0x00, 0x00, 0x00};
inline constexpr int node_group_hook = 4, node_group_test = 15;
inline constexpr unsigned char node_group_expected[] = {0x80, 0x7C, 0x24, 0x68, 0x00};
inline constexpr unsigned char node_group_test_bytes[] = {0x45, 0x84, 0xD2, 0x0F, 0x84};
inline constexpr const char* node_part =
    "48 89 B5 ?? ?? 00 00 48 8B 06 48 8B CE FF 90 ?? ?? 00 00 48 85 C0 74 09 4C 8D B0 ?? ?? 00 00 EB 08 "
    "4C 8B 76 ?? 49 83 C6 ?? 4C 89 75 ?? 45 33 DB 41 8B CB 89 4D ?? 45 39 5E 10 0F 86 ?? ?? ?? ?? "
    "66 0F 1F 44 00 00 41 8B 46 0C 03 C1 33 D2 41 F7 76 08 8B CA 48 C1 E1 06 4D 8B 36 4C 03 F1 4C 89 B5 ?? ?? 00 00";
inline constexpr int node_part_part = 3, node_part_node = 97;
inline constexpr int link_ends_hook = 0, link_ends_size = 7;

inline constexpr int skip_type = 2;
inline constexpr const char* node_type =
    "4C 89 B5 ?? ?? 00 00 41 8B 4E 34 41 8B D4 D3 E2 8D 41 FE 83 F8 01 0F 97 C0 23 D3 0F 84 ?? ?? ?? ?? 84 C0 0F 84 "
    "?? ?? ?? ?? 0F 10 4E 18 0F 11 8D ?? ?? 00 00 F2 0F 10 46 28 F2 0F 11 85 ?? ?? 00 00 45 8B 56 28 45 8B 46 24 45 "
    "8B 4E 20 41 8B D0 0F AF 56 3C 41 8B C2 0F AF 46 48 03 D0 45 8B D9 44 0F AF 5E 30 66 0F 7E C8 44 03 D8 44 03 DA "
    "44 89 9D ?? ?? 00 00 41 8B C9 0F AF 4E 34 41 8B C0 0F AF 46 40 03 C8 41 8B FA 0F AF 7E 4C 03 BD ?? ?? 00 00 03 "
    "F9 89 BD ?? ?? 00 00 44 0F AF 4E 38 44 0F AF 46 44 45 03 C8 44 0F AF 56 50 44 03 95 ?? ?? 00 00 45 03 D1 44 89 "
    "95 ?? ?? 00 00";
inline constexpr int node_type_at_part = 94, node_type_hook = 0, node_type_size = 11, node_type_node = 3;
inline constexpr int node_type_x = 114, node_type_y = 151, node_type_z = 186;
inline constexpr int part_origin = 0x18, part_rotation = 0x30, record_position = 0x20; // rotation: 9 ints, see above
inline constexpr const char* link_type =
    "45 32 E4 44 8B 76 28 41 8B CE BA 01 00 00 00 D3 E2 41 8D 46 FE 83 F8 01 0F 97 C0 23 D3 0F 84 ?? ?? ?? ?? 84 C0 "
    "0F 84 ?? ?? ?? ??";
inline constexpr int link_type_at_hover = 84, link_type_hook = 3;
inline constexpr unsigned char link_type_expected[] = {0x44, 0x8B, 0x76, 0x28, 0x41, 0x8B, 0xCE};
inline constexpr const char* hover_part =
    "49 8B 07 49 8B CF FF 90 ?? ?? 00 00 48 85 C0 74 09 4C 8D A8 ?? ?? 00 00 EB 08 4D 8B 6F ?? 49 83 C5 ??";
inline constexpr const char* hover_type =
    "41 8B 45 0C 41 03 C4 33 D2 41 F7 75 08 8B F2 48 C1 E6 06 49 03 75 00 44 8B 5E 34 41 8B CB 8B D7 D3 E2 41 8D 43 "
    "FE 83 F8 01 0F 97 C0 23 D3 0F 84 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 41 0F 10 47 18";
inline constexpr int hover_type_hook = 23, hover_type_min = 0x30, hover_type_max = 0x40;
inline constexpr unsigned char hover_type_expected[] = {0x44, 0x8B, 0x5E, 0x34, 0x41, 0x8B, 0xCB};
inline constexpr const char* node_draw =
    "F3 44 0F 10 44 24 7C F3 44 0F 11 44 24 40 F3 44 0F 10 4C 24 60 F3 44 0F 11 4C 24 38 C6 44 24 30 01 48 8D 4C 24 "
    "64 48 89 4C 24 28 48 89 44 24 20 4C 8B CF 4C 8D 85 D0 10 00 00 49 8B CF E8 ?? ?? ?? ?? 0F 5A CE F2 0F 11 8D 80 "
    "06 00 00 44 0F 11 AD 88 06 00 00 F2 44 0F 11 AD A0 06 00 00 F2 0F 11 8D A8 06 00 00 F2 44 0F 11 AD B0 06 00 00 "
    "0F 57 C0 0F 29 85 C0 06 00 00 F2 0F 11 8D D0 06 00 00 4C 8D 85 80 06 00 00 48 8D 95 50 15 00 00 48 8D 8D 40 1D "
    "00 00 E8 ?? ?? ?? ?? F3 44 0F 11 44 24 40 F3 44 0F 11 4C 24 38 C6 44 24 30 01 48 8D 4D 9C 48 89 4C 24 28 48 89 "
    "44 24 20 4C 8B CF 4C 8D 85 D0 10 00 00 49 8B CF E8 ?? ?? ?? ??";
inline constexpr int node_ring_hook = 48, node_ring_colour = 37, node_fill_hook = 188, node_fill_colour = 177;
inline constexpr int node_near = 27, node_far = 13;
inline constexpr unsigned char node_draw_expected[] = {0x4C, 0x8B, 0xCF, 0x4C, 0x8D, 0x85, 0xD0, 0x10, 0x00, 0x00};
} // namespace logic_focus::patterns

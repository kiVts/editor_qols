#pragma once
namespace logic_focus::patterns {
// Link pass: is the link's start or end the hovered node? r15 = editor; [r15+disp] at +3 = hovered node (0 if none),
// the three dwords after the hovered node's voxel.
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
inline constexpr int node_size_radius = 28; // the chosen radius goes to [rbp+disp8]: drawn, and kept for a highlight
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

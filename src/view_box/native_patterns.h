#pragma once
namespace view_box::patterns {

inline constexpr const char* inside =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 83 EC 30 48 8B 02 4C 8B F2 48 8D 54 24 "
    "20 49 8B CE 4D 8B F9 49 8B E8 FF 90 88 02 00 00 48 8D 54 24 20 8B 48 08 44 8B 48 04 41 8B D9 8B 38 8B F7 41 0F AF "
    "76 30 41 8B C1 41 0F AF 46 3C 41 0F AF 5E 40 45 0F AF 4E 44 03 F0 8B C1 41 0F AF 46 48 03 F0 8B C7 41 0F AF 46 34 "
    "41 0F AF 7E 38 03 D8";

inline constexpr const char* partners =
    "0F B6 F8 48 8B 13 48 8B CB FF 52 ?? 48 85 C0 0F 84 ?? ?? ?? ?? 48 8B 13 48 8B CB FF 52 ?? 48 83 B8 ?? ?? 00 00 00 "
    "74 ?? 40 84 FF 74 ?? 48 8B 03 48 8B CB FF 50 ?? 4D 8D 8F ?? ?? 00 00 4D 8D 87 ?? ?? 00 00 48 8B 90 ?? ?? 00 00 E8 "
    "?? ?? ?? ?? 84 C0 74 05 40 B7 01 EB 03 40 32 FF 48 8B 03 48 8B CB FF 50 ?? 48 83 B8 ?? ?? 00 00 00";
inline constexpr int partners_slot = 11, partners_slot2 = 29, partners_slot3 = 53, partners_slot4 = 100,
                     partners_first = 33, partners_first2 = 71, partners_call = 75, partners_second = 104;

// The editor's dashed line (editor, scene, unused, double from[3], double to[3], colour, float time, flag): one dash of
// a quarter metre every half metre, the first starting at the dash phase of `time` (0: at `from`), each the editor's
// line mesh 1/32 m thick submitted to the scene's opaque queue in a forced colour, within 75 m of the camera. The
// Selection Grid's edges.
inline constexpr const char* line =
    "48 8B C4 48 89 58 08 48 89 70 18 48 89 78 20 55 41 56 41 57 48 8D A8 B8 FC FF FF 48 81 EC 40 04 00 00 0F 29 70 D8 "
    "0F 29 78 C8 44 0F 29 40 B8 44 0F 29 48 A8 44 0F 29 50 98 44 0F 29 A0 78 FF FF FF 44 0F 29 A8 68 FF FF FF 44 0F 29 "
    "B0 58 FF FF FF 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 80 02 00 00 48 8B 85 70 03 00 00 49 8B F9 F2 45 0F 10 09 4C "
    "8B FA F2 44 0F 11 4D A0";

inline constexpr const char* ray_clip =
    "40 53 48 81 EC 80 00 00 00 83 B9 ?? ?? 00 00 00 49 8B D8 44 0F 29 44 24 70 4C 8B D2 44 0F 29 4C 24 60 44 0F 29 54 "
    "24 50 44 0F 29 6C 24 40 0F 84 ?? ?? ?? ?? 48 8D 54 24 20 E8 ?? ?? ?? ?? F3 0F 10 6C 24 28 F3 0F 10 44 24 2C F3 0F "
    "10 4C 24 30 F2 45 0F 10 42 08 F2 45 0F 10 0A F2 45 0F 10 52 10 F2 0F 10 64 24 20 0F 5A C0 0F 5A C9 F2 41 0F 59 C0 "
    "F2 41 0F 59 CA 0F 5A DD";

inline constexpr const char* plane =
    "48 8B C4 48 81 EC 98 00 00 00 4C 8B 89 ?? ?? 00 00 0F 57 C0 F3 0F 2A 81 ?? ?? 00 00 4C 8B C1 0F 29 70 E8 0F 29 78 "
    "D8 0F 57 FF 44 0F 29 40 C8 44 0F 29 48 B8 44 0F 29 50 A8 44 0F 29 58 98 F3 44 0F 10 1D ?? ?? ?? ?? F3 41 0F 59 C3 "
    "44 0F 29 60 88 44 0F 29 6C 24 10 44 0F 5A E0 0F 57 C0 F3 0F 2A 81 ?? ?? 00 00 F2 45 0F 58 A1 ?? ?? 00 00 F3 41 0F "
    "59 C3 44 0F 5A C0";
inline constexpr int plane_vehicle = 13, plane_translation = 107, plane_rotation_at = 0xe7;
inline constexpr const char* plane_rotation =
    "0F 28 C6 F2 41 0F 59 81 ?? ?? 00 00 0F 28 D4 F2 41 0F 59 91 ?? ?? 00 00 0F 28 CD F2 41 0F 59 89 ?? ?? 00 00";
inline constexpr int plane_rotation_x = 8, plane_rotation_y = 20, plane_rotation_z = 32;

inline constexpr const char* unproject =
    "49 8B 46 78 F3 0F 10 9E ?? ?? ?? ?? 4C 8D 45 C0 49 8D 96 ?? ?? 00 00 49 8D 4E 78 FF 50 08";
inline constexpr int unproject_aspect = 8, unproject_mouse = 19, kCamera = 0x78;

inline constexpr const char* pick_hits =
    "4C 8D 45 98 48 8D 95 C0 03 00 00 49 8B 8E ?? ?? 00 00 E8 ?? ?? ?? ?? 8B 4D A0 89 4C 24 34 4C 8B 65 98 4C 89 65 E8 "
    "8B 55 A8 44 8B 4D A4 33 C0 89 45 90 85 D2 0F 84 ?? ?? ?? ?? F3 0F 10 35 ?? ?? ?? ?? 41 BA 05 00 00 00 45 8D 42 FC "
    "41 03 C1 33 D2 F7 F1 4C 8D 2C D2 F2 44 0F 11 5C 24 70 F2 44 0F 11 5D B8 F2 44 0F 11 5D B0 4B 8B 74 EC 30 43 8B 54 "
    "EC ?? 43 2B 54 EC 08 43 8B 44 EC ?? 43 2B 44 EC 04 43 8B 4C EC ?? 43 2B 0C EC";
inline constexpr int pick_hits_vehicle = 14, pick_hits_call = 18, pick_hits_stride = 83, pick_hits_part = 110;
inline constexpr int pick_hits_adjacent_x = 135, pick_hits_adjacent_y = 125, pick_hits_adjacent_z = 115;
inline constexpr int kHitRecord = 0x48;

inline constexpr const char* placements =
    "8B 86 ?? ?? 00 00 41 03 C6 33 D2 F7 B6 ?? ?? 00 00 48 8D 0C 92 48 8B 86 ?? ?? 00 00 0F 10 04 C8";
inline constexpr int placements_head = 2, placements_capacity = 13, placements_data = 24;
inline constexpr int kPlacementRecord = 0x28, kPlacementVoxel = 0;
inline constexpr const char* label_body = "4B 8D 04 89 49 8B 5C C2 ?? 48 89 5D F0";
inline constexpr int label_body_at = 8;
inline constexpr int kInputSpan = 0x10000; // the window lies within this many bytes of the input slot's entry

inline constexpr const char* palette_hover = "E8 ?? ?? ?? ?? 48 8B 10 8B 7A 44 E8";
inline constexpr const char* palette_active = "8B 72 48";
inline constexpr const char* palette_idle = "48 8B 08 8B 59 40";
inline constexpr int kPaletteScan = 0x300, kPaletteIdle = 0x40, kPaletteHover = 0x44, kPaletteActive = 0x48;
inline constexpr const char* palette_move =
    "E8 ?? ?? ?? ?? 48 8B 08 8B 79 34 E8 ?? ?? ?? ?? 48 8B 08 8B 71 38 E8 ?? ?? ?? ?? 48 8B 08 44 8B 71 3C E8 ?? ?? ?? ?? "
    "48 8B 08 8B 59 4C E8 ?? ?? ?? ?? 41 80 7D ?? 00 48 8B 08 8B 41 50";
inline constexpr unsigned char palette_move_calls[5] = {0, 11, 22, 34, 45}; // the getter calls in it
inline constexpr int kPaletteAxis = 0x34, kPaletteMoveActive = 0x4c, kPaletteMoveHover = 0x50;

inline constexpr const char* ui_blocks =
    "40 53 48 83 EC 20 83 B9 ?? ?? 00 00 02 48 8B D9 75 1B 48 8B 89 ?? ?? 00 00 80 79 60 00 74 0E E8 ?? ?? ?? ?? 84 C0 "
    "74 05 41 B0 01 EB 03 45 32 C0 83 BB ?? ?? 00 00 00 75 1B 48 8B 8B ?? ?? 00 00 48 8B 81 50 01 00 00 80 B8 88 00 00 "
    "00 00 74 04 B2 01 EB 09 48 8B 8B ?? ?? 00 00 32 D2 48 63 49 58 83 F9 ?? 77 10 49 B9 ?? ?? ?? ?? ?? ?? ?? ?? 49 0F "
    "A3 C9 72 15 83 F9 ?? 77 14 49 B9 ?? ?? ?? ?? ?? ?? ?? ?? 49 0F A3 C9 73 04 B0 01 EB 02 32 C0 45 84 C0 75 13 84 D2 "
    "75 0F 83 F9 01 75 0A 84 C0 75 06 48 83 C4 20 5B C3 B0 01";
inline constexpr int ui_blocks_mode = 8;

inline constexpr const char* draw =
    "48 89 74 24 10 57 48 83 EC 30 83 B9 ?? ?? 00 00 09 48 8B F2 48 8B F9 75 16 48 81 C1 ?? ?? 00 00 48 8B 74 24 48 48 "
    "83 C4 30 5F E9 ?? ?? ?? ?? 48 89 5C 24 40 49 8D 59 08 48 89 5C 24 20 E8 ?? ?? ?? ?? 4C 8B 8F ?? ?? 00 00 48 8B D6 "
    "4C 8B 44 24 60 48 8B CF 48 89 5C 24 60 48 8B 5C 24 40 48 8B 74 24 48 48 83 C4 30 5F E9 ?? ?? ?? ??";
inline constexpr int draw_mode = 12, draw_vehicle_call = 61, draw_scene = 69, draw_overlay_jump = 104;
inline constexpr const char* overlay =
    "40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 08 CC FF FF B8 F8 34 00 00 E8 ?? ?? ?? ?? 48 2B E0 0F 29 B4 24 "
    "E0 34 00 00 0F 29 BC 24 D0 34 00 00 44 0F 29 84 24 C0 34 00 00";

inline constexpr const char* shelf_open =
    "88 51 74 45 84 C0 74 6D 44 8B 41 68 0F 57 C0 0F 57 C9 45 85 C0 74 41 41 83 E8 01 74 29 41 83 E8 01 74 11 41 83 F8 "
    "01 75 38 84 D2 75 34 F3 0F 10 41 10 EB 2D 84 D2 75 29 F3 0F 10 41 10 0F 57 05 ?? ?? ?? ?? EB 1B 84 D2 75 17 F3 0F "
    "10 49 14 0F 57 0D ?? ?? ?? ?? EB 09 84 D2 75 05 F3 0F 10 49 14 48 8B 01 F3 0F 11 41 6C F3 0F 11 49 70 48 FF A0 28 "
    "01 00 00 C3";
inline constexpr const char* shelf_fit =
    "48 8B 41 60 4C 8B C1 F3 0F 10 50 10 F3 0F 58 15 ?? ?? ?? ?? F3 41 0F 10 58 14 F3 0F 11 51 10 48 8B 49 58 48 8B 01 "
    "48 FF A0 10 01 00 00";
inline constexpr int kShelfSlotOpen = 38, kShelfSlotFit = 39;

inline constexpr const char* slide =
    "80 79 58 00 74 05 0F 57 C0 EB 08 F3 0F 10 05 ?? ?? ?? ?? 48 8B 41 60 F3 0F 5C 40 08 F3 0F 59 05 ?? ?? ?? ?? F3 0F "
    "58 41 5C F3 0F 11 41 5C F3 0F 11 40 08 48 8B 41 60 F3 0F 10 41 5C F3 0F 5C 40 10 48 8B 41 68 F3 0F 11 40 08";

inline constexpr const char* paint_colour =
    "89 54 24 10 57 48 83 EC 20 89 91 ?? ?? 00 00 45 0F B6 D0 89 91 ?? ?? 00 00 48 8B F9 45 84 C9 74 07 C6 81 ?? ?? 00 "
    "00 00 48 8B 81 ?? ?? 00 00";
inline constexpr int paint_colour_first = 11, paint_colour_second = 21;

} // namespace view_box::patterns

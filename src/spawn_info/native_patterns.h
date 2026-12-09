#pragma once
namespace spawn_info::patterns {
inline constexpr const char* geometry_getter =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 60 BA 04 00 00 00 65 48 8B 04 25 58 00 00 00 "
    "48 8B 08 8B 04 0A 39 05 ?? ?? ?? ??";
inline constexpr const char* surface_source =
    "48 8B 07 48 8B CF FF 90 20 01 00 00 4C 8B E0 48 85 C0 74 09 48 8D B0 00 03 00 00 EB 08 48 8B 77 58 "
    "48 83 C6 60 33 DB 44 8B 76 10";
inline constexpr const char* mask_source =
    "4D 85 E4 74 09 49 81 C4 18 03 00 00 EB 0B 4C 8B 67 58 49 81 C4 A8 00 00 00";
inline constexpr const char* tank_capacity =
    "8B 87 B8 00 00 00 0F 57 C0 F3 48 0F 2A C0 F3 0F 59 05 ?? ?? ?? ?? F3 0F 59 05 ?? ?? ?? ?? "
    "F3 0F 11 83 A0 05 00 00";
inline constexpr const char* door_kind =
    "48 8B 4A 58 4D 8B F1 4D 8B F8 48 8B EA 8B 81 08 0E 00 00 83 F8 01 0F 85 ?? ?? ?? ??";
inline constexpr const char* door_base =
    "48 8B 85 F0 01 00 00 48 8B 50 58 44 0F B6 42 40 41 8B C0 F7 D0 83 E0 01 44 8D 1C 45 FF FF FF FF "
    "44 0F AF 9A 38 0E 00 00 44 8B 92 3C 0E 00 00 41 8B C8 41 8B C2 F7 D8 80 E1 02 44 0F 45 D0 "
    "44 8B 8A 40 0E 00 00 41 8B C1 F7 D8 41 80 E0 04";
inline constexpr const char* door_size =
    "48 8B 42 58 8B 88 30 0E 00 00 89 4B 54 48 8B 42 58 8B 88 34 0E 00 00 89 4B 58 C6 43 78 00";
inline constexpr const char* door_dynamic =
    "FF 52 60 48 85 C0 0F 84 ?? ?? ?? ?? 48 8B 43 58 83 B8 08 0E 00 00 05 0F 85 ?? ?? ?? ?? "
    "F6 80 B8 02 00 00 40 0F 86 ?? ?? ?? ?? 48 8B 03 48 8B CB FF 50 60";
inline constexpr const char* body_gravity =
    "F3 0F 10 92 ?? ?? 00 00 0F 28 C2 F3 41 0F 59 C0 41 0F 28 C8 F3 0F 59 CB F3 0F 5F C8 41 0F 2F C9 76 06 F3 0F 5E "
    "D1 EB 04 41 0F 28 D2 F3 0F 11 8A ?? ?? 00 00 8B 46 0C 41 03 C1 33 D2 F7 76 08 F3 41 0F 59 D3 48 8B 06 48 8B 0C "
    "D0 F3 0F 11 91 ?? ?? 00 00 8B 46 0C 41 03 C1 33 D2 F7 76 08 48 8B 06 48 8B 0C D0 F3 0F 10 81 ?? ?? 00 00 F3 0F "
    "58 83 ?? ?? 00 00 F3 0F 11 83 ?? ?? 00 00";
inline constexpr int body_mass_read = 4, body_mass_write = 48, body_gravity_write = 79, body_mass_again = 105,
                     vehicle_mass_add = 113, vehicle_mass_store = 121;
inline constexpr const char* mass_site =
    "49 8B 85 ?? ?? 00 00 F3 0F 10 B0 ?? ?? 00 00 4C 89 75 CF 4C 89 75 D7 48 8D 4D CF E8 ?? ?? ?? ?? "
    "C7 45 87 1C 00 00 00 4C 8D 05 ?? ?? ?? ?? 0F 28 CE 48 8D 4D CF E8 ?? ?? ?? ?? 90 4C 89 75 DF";
inline constexpr int mass_hook_offset = 58, mass_site_vehicle = 3, mass_site_empty = 11;
inline constexpr const char* cost_site =
    "41 8B 9D B0 03 00 00 33 FF 48 89 7D EF 48 89 7D F7 48 8D 4D EF E8 ?? ?? ?? ?? 41 0F BA EE 09 44 89 75 87 "
    "4C 8D 05 ?? ?? ?? ?? 8B D3 48 8D 4D EF E8 ?? ?? ?? ?? 90 48 89 7D 9F";
inline constexpr int cost_hook_offset = 53;
inline constexpr const char* parts_loop =
    "4C 8B A9 ?? ?? 00 00 45 33 F6 41 8B 45 10 89 45 8F 44 3B F0 74 5E 41 8B 45 0C 41 03 C6 33 D2 41 F7 75 08 "
    "49 8B 45 00 48 8B 3C D0 33 DB 8B B7 ?? ?? 00 00 0F 1F 80 00 00 00 00 3B DE 74 2E 8B 87 ?? ?? 00 00 03 C3 "
    "33 D2 F7 B7 ?? ?? 00 00 48 8B 87 ?? ?? 00 00 48 8B 0C D0 48 8B 01 4D 8B C7 49 8B D4 FF 90 50 02 00 00";
inline constexpr int parts_loop_vehicle = 3, parts_loop_count = 47, parts_loop_head = 64, parts_loop_cap = 74,
                     parts_loop_data = 81;
inline constexpr const char* settings =
    "E8 ?? ?? ?? ?? F3 44 0F 10 A8 C8 00 00 00 E8 ?? ?? ?? ?? F3 44 0F 10 B8 A4 00 00 00 E8 ?? ?? ?? ?? "
    "F3 44 0F 10 80 A8 00 00 00 E8 ?? ?? ?? ?? F3 0F 10 B8 AC 00 00 00 E8 ?? ?? ?? ?? F3 0F 10 B0 B0 00 00 00 "
    "E8 ?? ?? ?? ?? F3 0F 10 86 48 09 00 00 45 0F 57 DB F3 44 0F 10 25 ?? ?? ?? ?? F3 0F 5C C7 "
    "F3 0F 10 88 B4 00 00 00 F3 0F 5E C6 F3 41 0F 5F C3 F3 41 0F 5D C4";
inline constexpr const char* formula =
    "E8 ?? ?? ?? ?? F3 0F 10 B8 CC 00 00 00 45 0F 57 C0 8B 86 54 08 00 00 F3 45 0F 5A C7 33 D2 41 03 C6 "
    "F7 B6 50 08 00 00 48 8B 86 48 08 00 00 4C 8B 14 D0 49 8D 4A 30 E8 ?? ?? ?? ?? F3 41 0F 10 52 38 0F 28 F0 "
    "F3 0F 5E 15 ?? ?? ?? ?? F3 0F 5C F2 E8 ?? ?? ?? ?? 0F 57 D2 F3 41 0F 59 FD 0F 57 C0 F3 41 0F 5F F3 "
    "41 0F 28 CD F3 0F 59 88 D0 00 00 00 F3 0F 5A C6 F3 0F 5A D1 F2 41 0F 59 D2 F2 0F 59 D0 0F 5A C7 "
    "F2 41 0F 59 D6 F2 41 0F 59 C2 F2 41 0F 5E D0 F2 41 0F 59 C1 F2 41 0F 59 C6 F2 41 0F 5E C0 F2 0F 58 D0 "
    "66 0F 5A E2 44 0F 2F DC 0F 86 ?? ?? ?? ?? 8B 86 54 08 00 00 48 8D BE B8 0A 00 00 8B 4F 10 F3 0F 58 E4";
// The two hull task windows above as Stormworks v1.15.28 builds them: the same settings and the same formula (the
// divisor finished with its pow term, the gravity sign flip and the liquid read included), other registers and the
// compartment record's contents further on. Tried first; the forms above are for earlier builds.
inline constexpr const char* settings_1_15_28 =
    "E8 ?? ?? ?? ?? F3 44 0F 10 B8 C8 00 00 00 E8 ?? ?? ?? ?? F3 44 0F 10 98 A4 00 00 00 E8 ?? ?? ?? ?? F3 44 0F 10 "
    "80 A8 00 00 00 E8 ?? ?? ?? ?? F3 0F 10 B8 AC 00 00 00 E8 ?? ?? ?? ?? F3 0F 10 B0 B0 00 00 00 E8 ?? ?? ?? ?? F3 "
    "0F 10 86 48 09 00 00 45 0F 57 ED F3 44 0F 10 25 ?? ?? ?? ?? F3 0F 5C C7 F3 0F 5E C6 41 0F 2F C5 77 05 0F 57 C0 "
    "EB 0A 44 0F 2F E0 77 04 41 0F 28 C4 F3 0F 10 88 B4 00 00 00 48 89 9C 24 60 03 00 00 4C 89 A4 24 50 03 00 00 44 "
    "0F 29 8C 24 F0 02 00 00 44 0F 29 94 24 E0 02 00 00 E8 ?? ?? ?? ?? F3 44 0F 10 35 ?? ?? ?? ?? 45 33 DB 0F 57 F6 "
    "F3 41 0F 59 C0 F2 0F 11 75 F8 45 8D 7B 20 F3 44 0F 58 D8";
inline constexpr const char* formula_1_15_28 =
    "F3 0F 10 86 4C 09 00 00 41 03 C6 F7 B6 50 08 00 00 48 8B 86 48 08 00 00 41 0F 57 C0 F3 44 0F 5A D0 48 8B 0C D0 "
    "48 83 C1 44 E8 ?? ?? ?? ?? 45 0F 57 C9 F3 44 0F 5A C8 E8 ?? ?? ?? ?? F3 0F 10 B8 CC 00 00 00 45 0F 57 C0 8B 86 "
    "54 08 00 00 F3 45 0F 5A C3 33 D2 41 03 C6 F7 B6 50 08 00 00 48 8B 86 48 08 00 00 4C 8B 14 D0 49 8D 4A 44 E8 ?? "
    "?? ?? ?? F3 41 0F 10 52 4C 0F 28 F0 F3 0F 5E 15 ?? ?? ?? ?? F3 0F 5C F2 E8 ?? ?? ?? ?? 0F 57 D2 F3 41 0F 59 FF "
    "0F 57 C0 F3 41 0F 5F F5 41 0F 28 CF F3 0F 59 88 D0 00 00 00 F3 0F 5A C6 F3 0F 5A D1 F2 41 0F 59 D2 F2 0F 59 D0 "
    "0F 5A C7 F2 41 0F 59 D6 F2 41 0F 59 C2 F2 41 0F 5E D0 F2 41 0F 59 C1 F2 41 0F 59 C6 F2 41 0F 5E C0 F2 0F 58 D0 "
    "66 0F 5A E2 44 0F 2F EC 0F 86 ?? ?? ?? ?? 8B 86 54 08 00 00 48 8D 9E B8 0A 00 00 8B 4B 10 F3 0F 58 E4";
inline constexpr const char* part_transform =
    "41 0F AF 4D 48 41 8B F0 41 0F AF 75 3C 41 8B C0 45 0F AF 75 34 45 33 FF 41 0F AF 45 40 45 0F AF 45 44 03 F1 "
    "41 8B CA 45 0F AF 55 38 41 0F AF 4D 30 44 03 F0 41 8B C1 45 0F AF 4D 50 41 0F AF 45 4C 03 F1 41 03 75 18 "
    "44 03 F0 89 74 24 50 45 03 75 1C 43 8D 1C 10 41 03 D9 44 89 74 24 54 41 03 5D 20";
inline constexpr const char* water_type =
    "83 BE 88 05 00 00 01 74 5C 48 8B 4B 18 4C 8D 8E 88 05 00 00 4C 8D 05 ?? ?? ?? ??";
inline constexpr const char* water_fill =
    "8B 43 20 4C 8D B6 90 05 00 00 F3 0F 10 35 ?? ?? ?? ?? 85 C0 75 30 80 7B 24 01 75 0C F3 41 0F 10 06";
inline constexpr const char* water_kind = "48 8B 46 58 83 B8 CC 0E 00 00 07 0F 85 ?? ?? ?? ??";
inline constexpr const char* tooltip_styles =
    "C7 45 ?? DC 00 00 FF 8B 45 ?? 89 83 B5 00 00 00 44 88 BB B9 00 00 00 4D 8D 86 80 00 00 00 48 8B D6 "
    "49 8B 4E 68 E8";
inline constexpr size_t tooltip_styles_hook_offset = 16;
inline constexpr size_t kStyleRecords = 0xb0, kStyleStride = 5, kTooltipText = 0x80;
} // namespace spawn_info::patterns

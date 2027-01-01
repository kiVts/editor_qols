#pragma once
namespace xray::patterns {

inline constexpr const char* build_entry =
    "48 8B C4 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 48 FE FF FF 48 81 EC 78 02 00 00 0F 29 70 A8 0F 29 78 98 "
    "44 0F 29 40 88 44 0F 29 88 78 FF FF FF 44 0F 29 90 68 FF FF FF 44 0F 29 98 58 FF FF FF 44 0F 29 A0 48 FF FF FF "
    "44 0F 29 A8 38 FF FF FF 44 0F 29 B0 28 FF FF FF 44 0F 29 B8 18 FF FF FF 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 "
    "C0 00 00 00 44 88 4C 24 21 4C 8B F2 48 89 54 24 50 48 8B D9 48 89 4D E8 49 8D 70 10 48 89 74 24 78 48 8B CE E8 "
    "?? ?? ?? ?? 48 8B CE E8 ?? ?? ?? ?? 48 8B F8";
inline constexpr int build_entry_ring = 0x8a, build_entry_clear_call = 0x93, build_entry_append_call = 0x9b;
// The submesh append (the call at build_entry + 0x9b): {data, capacity, head, count} ring of 0x90-byte submeshes.
inline constexpr const char* submesh_append =
    "40 53 48 83 EC 20 48 8B D9 8B 49 10 44 8B 43 08 41 3B C8 75 ?? 43 8D 14 00 B8 20 00 00 00 3B D0 0F 42 D0 48 8B "
    "CB E8 ?? ?? ?? ?? 8B 4B 10 44 8B 43 08 FF C1 89 4B 10 8B 43 0C FF C8 03 C1 33 D2 41 F7 F0 48 8D 04 D2 48 C1 E0 "
    "04 48 03 03";
inline constexpr const char* build_parts =
    "45 33 ED 4C 89 6C 24 60 4C 89 6C 24 68 44 89 6C 24 70 48 8D 8B 50 03 00 00 F2 41 0F 10 46 0C F2 0F 11 45 A0 41 "
    "8B 56 14 89 55 A8 F2 41 0F 10 06 F2 0F 11 45 C0 41 8B 46 08 89 45 C8 4C 8D 4D A0 4C 8D 45 C0 48 8D 54 24 60 E8 "
    "?? ?? ?? ?? 41 8B CD 48 89 4D 80 41 8B C5 89 45 88 4C 89 6D 8C 41 8B DD 44 39 6C 24 70 0F 86 ?? ?? ?? ?? 8B 44 "
    "24 6C 03 C3 33 D2 F7 74 24 68 48 8B 44 24 60 48 8B 14 D0 48 8B 12 48 8D 4D 80 E8 ?? ?? ?? ?? FF C3 3B 5C 24 70 "
    "72 ?? 8B 4D 90 89 4D B0 85 C9 0F 84 ?? ?? ?? ?? 41 8B C5 89 44 24 58 8B 55 8C 89 55 B4 8B 4D 88 89 4C 24 5C 4C "
    "8B 45 80 4C 89 45 C0";
inline constexpr int build_parts_at = 0xa3, build_parts_hook = 0x96, build_parts_list = -0x80;
inline constexpr unsigned char build_parts_expected[] = {0x8B, 0x4D, 0x90, 0x89, 0x4D, 0xB0};
inline constexpr const char* build_loop =
    "03 C2 33 D2 F7 F1 4D 8B 3C D0 4C 89 7D D8 0F 28 05 ?? ?? ?? ?? 0F 29 45 00 0F 28 0D ?? ?? ?? ?? 0F 29 4D 10 0F "
    "28 05 ?? ?? ?? ?? 0F 29 45 20 0F 28 0D ?? ?? ?? ?? 0F 29 4D 30 4D 8D 67 30 48 8D 95 80 00 00 00 49 8B CC E8 ?? "
    "?? ?? ?? F3 0F 10 00 F3 0F 11 45 00 F3 0F 10 48 04 F3 0F 11 4D 04 F3 0F 10 40 08 F3 0F 11 45 08 F3 0F 10 48 0C "
    "F3 0F 11 4D 10 F3 0F 10 40 10 F3 0F 11 45 14 F3 0F 10 48 14 F3 0F 11 4D 18 F3 0F 10 40 18 F3 0F 11 45 20 F3 0F "
    "10 48 1C F3 0F 11 4D 24 F3 0F 10 40 20 F3 0F 11 45 28 66 41 0F 6E 57 20 0F 5B D2 66 41 0F 6E 4F 1C 0F 5B C9 F3 "
    "0F 59 D7 F3 0F 59 CF F3 0F 5C D6 F3 0F 5C CE 66 41 0F 6E 47 18 0F 5B C0 F3 0F 59 C7 F3 0F 5C C6 F3 0F 11 45 30 "
    "F3 0F 11 4D 34 F3 0F 11 55 38 49 8B 5F ?? 48 89 5D D0 49 8B 07 49 8B CF FF 90 20 01 00 00 48 85 C0 0F 95 44 24 "
    "20 48 85 C0 48 8D 88 E8 02 00 00 75 ?? 48 8D 4B 48";
inline constexpr int build_loop_at = 0x180, build_loop_hook = 6, build_loop_definition = 0xeb;
inline constexpr unsigned char build_loop_expected[] = {0x4D, 0x8B, 0x3C, 0xD0, 0x4C, 0x89, 0x7D, 0xD8};

inline constexpr const char* surface_cull =
    "48 8D 55 A0 48 8B 4D E8 E8 ?? ?? ?? ?? 48 85 C0 74 27 4C 8B 08 4D 85 C9 74 1F 48 8B 5C 24 28 4D 3B CF 74 1A 4D "
    "8B C7 48 8B D3 E8 ?? ?? ?? ?? 84 C0 0F 85 ?? ?? ?? ?? EB 05 48 8B 5C 24 28 80 7C 24 21 00";
inline constexpr int surface_cull_call = 0x2a, surface_cull_skip = 0x33;
inline constexpr const char* cull_entry =
    "48 8B C4 48 89 58 08 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 50 01 00 00 0F 29 70 B8 0F 29 78 A8 44 0F 29 40 "
    "98 44 0F 29 48 88 44 0F 29 90 78 FF FF FF 44 0F 29 98 68 FF FF FF 44 0F 29 A0 58 FF FF FF 44 0F 29 A8 48 FF FF "
    "FF 44 0F 29 B0 38 FF FF FF 44 0F 29 B8 28 FF FF FF 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 A0 00 00 00 49 8B "
    "01 49 8B C9 49 8B D9 4C 89 44 24 38 49 8B F8 48 89 54 24 40 48 8B F2 FF 90 80 02 00 00 85 C0 0F 84";
inline constexpr const char* surface_next =
    "44 8B 6C 24 24 4C 8B 74 24 50 4D 8D 67 30 41 FF C5 44 89 6C 24 24 48 8B 4D B8 44 3B 69 10 F3 0F 10 3D ?? ?? ?? "
    "?? 0F 82 ?? ?? ?? ??";
inline constexpr int surface_next_hook = 0xe;
inline constexpr unsigned char surface_next_expected[] = {0x41, 0xFF, 0xC5, 0x44, 0x89, 0x6C, 0x24, 0x24};
inline constexpr int build_size = 0x2000; // both windows lie within this of build_entry

inline constexpr const char* upload_entry =
    "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 4C 89 64 24 20 55 41 56 41 57 48 8B EC 48 83 EC 50 49 8B F0 4C 8B "
    "F2 4C 8B F9 41 83 78 ?? 00 0F 84 ?? ?? ?? ?? 41 83 78 ?? 00 0F 84 ?? ?? ?? ?? 48 8B D1 49 8B CE";
inline constexpr int upload_entry_indices = 0x2c, upload_entry_vertices = 0x37;
inline constexpr const char* upload_stream1 =
    "83 7E ?? 00 0F 84 ?? ?? ?? ?? 83 7E ?? 00 0F 84 ?? ?? ?? ?? 49 8D 57 ?? 49 8B CE";
inline constexpr int upload_stream1_indices = 2, upload_stream1_vertices = 0xc, upload_stream1_slot = 0x17;
inline constexpr int upload_stream1_range = 0x200;
inline constexpr const char* upload_vertex_copy = "4C 6B C0 ?? 8B C2 48 6B D0 ?? 48 03 16";
inline constexpr int upload_vertex_size_a = 3, upload_vertex_size_b = 9;

inline constexpr const char* release =
    "40 53 41 57 48 83 EC 28 48 89 6C 24 40 45 33 FF 8B 69 10 48 8B D9 48 89 74 24 48 41 8B F7 4C 89 74 24 20 4C 8B "
    "F2 48 89 7C 24 50 0F 1F 44 00 00 3B F5 74 ?? 8B 43 0C 33 D2 03 C6 49 8B CE F7 73 08 48 8D 3C 52 48 C1 E7 05 48 "
    "03 3B 48 8B D7 E8 ?? ?? ?? ?? 48 8D 57 10 49 8B CE E8 ?? ?? ?? ?? 48 8D 57 20 49 8B CE E8 ?? ?? ?? ?? FF C6 EB "
    "??";
// Its three per-resource calls (one function: (resource context, slot), a destroy event and the slot cleared).
inline constexpr int release_slot_call_a = 79, release_slot_call_b = 91, release_slot_call_c = 103;

inline constexpr const char* mesh_loop =
    "41 8B 46 0C 03 C7 33 D2 41 F7 76 08 48 8D 34 52 48 C1 E6 05 49 03 36 4C 8D 46 30 48 8D 95 50 09 00 00 48 8D 8D "
    "B0 00 00 00 E8 ?? ?? ?? ?? 45 33 C9 49 8B CF 44 38 4D 8C 0F 84 ?? ?? ?? ?? 4C 8B 06 49 8B D4 45 84 ED 74 ?? 44 "
    "88 4C 24 58 48 8D 45 48 48 89 44 24 50 89 5C 24 48 F3 0F 11 74 24 40 48 8D 85 B0 00 00 00 48 89 44 24 38 48 8D "
    "85 00 08 00 00 48 89 44 24 30 48 8D 85 50 09 00 00 48 89 44 24 28 44 89 4C 24 20 E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? "
    "C6 44 24 50 00 89 5C 24 48 F3 0F 11 74 24 40 48 8D 85 B0 00 00 00 48 89 44 24 38 48 8D 85 00 08 00 00 48 89 44 "
    "24 30 48 8D 85 50 09 00 00 48 89 44 24 28 C7 44 24 20 00 00 00 00 E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? 45 33 C0 48 8B "
    "16 45 84 ED 0F 84 ?? ?? ?? ?? C7 45 28 00 00 00 FF C6 44 24 70 01 C6 44 24 68 01 48 8D 45 48 48 89 44 24 60 C6 "
    "44 24 58 01 C6 44 24 50 01 44 88 44 24 48 8B 45 28 89 44 24 40 F3 0F 11 74 24 38 48 8D 85 B0 00 00 00 48 89 44 "
    "24 30 48 8D 85 00 08 00 00 48 89 44 24 28 48 8D 85 50 09 00 00 48 89 44 24 20 E8 ?? ?? ?? ?? C6 44 24 70 01 C6 "
    "44 24 68 00 48 8D 45 48 48 89 44 24 60 C6 44 24 58 00 0F B6 45 80 88 44 24 50 C6 44 24 48 00 89 5C 24 40 F3 0F "
    "11 74 24 38 48 8D 85 B0 00 00 00 48 89 44 24 30 48 8D 85 00 08 00 00 48 89 44 24 28 48 8D 85 50 09 00 00 48 89 "
    "44 24 20 45 33 C9 45 33 C0 48 8B 16 49 8B CF E8 ?? ?? ?? ?? EB ?? C6 84 24 80 00 00 00 00 C6 44 24 78 01 C6 44 "
    "24 70 00 C6 44 24 68 00 0F B6 45 80 88 44 24 60 C6 44 24 58 00 89 5C 24 50 89 5C 24 48 89 5C 24 40 F3 0F 11 74 "
    "24 38 48 8D 85 B0 00 00 00 48 89 44 24 30 48 8D 85 00 08 00 00 48 89 44 24 28 48 8D 85 50 09 00 00 48 89 44 24 "
    "20 E8 ?? ?? ?? ?? F2 0F 10 56 38 F2 44 0F 10 6E 30 F2 0F 10 5E 40 41 0F 28 ED F2 0F 59 AD 50 09 00 00 0F 28 C2 "
    "F2 0F 59 85 70 09 00 00 F2 0F 58 E8 0F 28 CB F2 0F 59 8D 90 09 00 00 F2 0F 58 E9 F2 0F 58 AD B0 09 00 00 F2 0F "
    "11 6D E8 41 0F 28 ED F2 0F 59 AD 58 09 00 00 0F 28 C2 F2 0F 59 85 78 09 00 00 F2 0F 58 E8 0F 28 CB F2 0F 59 8D "
    "98 09 00 00 F2 0F 58 E9 F2 0F 58 AD B8 09 00 00 F2 0F 11 6D D0 F2 44 0F 59 AD 60 09 00 00 F2 0F 59 95 80 09 00 "
    "00 F2 44 0F 58 EA F2 0F 59 9D A0 09 00 00 F2 44 0F 58 EB F2 44 0F 58 AD C0 09 00 00 F2 44 0F 11 6D C0 F2 0F 10 "
    "56 50 F2 44 0F 10 6E 48 F2 44 0F 11 AD 80 00 00 00 F2 0F 10 5E 58 F2 44 0F 59 AD 50 09 00 00 0F 28 C2 F2 0F 59 "
    "85 70 09 00 00 F2 44 0F 58 E8 0F 28 CB F2 0F 59 8D 90 09 00 00 F2 44 0F 58 E9 F2 44 0F 58 AD B0 09 00 00 F2 44 "
    "0F 10 B5 80 00 00 00 41 0F 28 E6 F2 0F 59 A5 58 09 00 00 0F 28 C2 F2 0F 59 85 78 09 00 00 F2 0F 58 E0 0F 28 CB "
    "F2 0F 59 8D 98 09 00 00 F2 0F 58 E1 F2 0F 58 A5 B8 09 00 00 F2 44 0F 59 B5 60 09 00 00 F2 0F 59 95 80 09 00 00 "
    "F2 44 0F 58 F2 F2 0F 59 9D A0 09 00 00 F2 44 0F 58 F3 F2 44 0F 58 B5 C0 09 00 00 F2 0F 10 6D E8 0F 28 D5 F2 41 "
    "0F 5D D5 F2 0F 10 5D D0 0F 28 CB F2 0F 5D CC F2 0F 10 75 C0 0F 28 C6 F2 41 0F 5D C6 F2 0F 11 95 20 03 00 00 F2 "
    "0F 11 8D 28 03 00 00 F2 0F 11 85 30 03 00 00 F2 41 0F 5F ED F2 0F 5F DC F2 41 0F 5F F6 F2 0F 11 AD 38 03 00 00 "
    "F2 0F 11 9D 40 03 00 00 F2 0F 11 B5 48 03 00 00";
// The rest of the loop, right after mesh_loop.
inline constexpr const char* mesh_loop_tail =
    "C6 44 24 40 00 C6 44 24 38 00 48 8D 85 20 03 00 00 48 89 44 24 30 48 8D 85 50 09 00 00 48 89 44 24 28 48 8D 85 "
    "50 09 00 00 48 89 44 24 20 45 33 C9 45 33 C0 48 8B 16 49 8B CF E8 ?? ?? ?? ?? 4C 8B 46 10 0F B6 45 8C 4D 85 C0 "
    "0F 84 ?? ?? ?? ?? 84 C0 0F 85 ?? ?? ?? ?? F3 0F 10 75 90 45 33 C9 49 8B D4 49 8B CF 45 84 ED 74 ?? C7 45 2C 00 "
    "00 00 7F 44 88 4C 24 58 48 8D 45 48 48 89 44 24 50 8B 45 2C 89 44 24 48 F3 0F 11 74 24 40 48 8D 85 20 03 00 00 "
    "48 89 44 24 38 48 8D 85 00 08 00 00 48 89 44 24 30 48 8D 85 50 09 00 00 48 89 44 24 28 44 89 4C 24 20 E8 ?? ?? "
    "?? ?? 0F B6 45 8C EB ?? C7 45 30 00 00 00 7F C6 44 24 50 00 8B 45 30 89 44 24 48 F3 0F 11 74 24 40 48 8D 85 20 "
    "03 00 00 48 89 44 24 38 48 8D 85 00 08 00 00 48 89 44 24 30 48 8D 85 50 09 00 00 48 89 44 24 28 C7 44 24 20 00 "
    "00 00 00 E8 ?? ?? ?? ?? 0F B6 45 8C EB ?? F3 0F 10 75 90 80 7D 80 00 0F 85 ?? ?? ?? ?? 84 C0 0F 85 ?? ?? ?? ?? "
    "4C 8B 46 20 4D 85 C0 0F 84 ?? ?? ?? ?? F3 0F 10 05 ?? ?? ?? ?? 45 33 C9 49 8B D4 49 8B CF 45 84 ED 74 ?? C6 44 "
    "24 68 01 44 88 4C 24 60 48 8D 45 48 48 89 44 24 58 F3 0F 11 44 24 50 89 5C 24 48 F3 0F 11 74 24 40 48 8D 85 20 "
    "03 00 00 48 89 44 24 38 48 8D 85 00 08 00 00 48 89 44 24 30 48 8D 85 50 09 00 00 48 89 44 24 28 44 89 4C 24 20 "
    "E8 ?? ?? ?? ?? FF C7 8B 45 E0 E9 ?? ?? ?? ?? C6 44 24 60 01 C6 44 24 58 00 F3 0F 11 44 24 50 89 5C 24 48 F3 0F "
    "11 74 24 40 48 8D 85 20 03 00 00 48 89 44 24 38 48 8D 85 00 08 00 00 48 89 44 24 30 48 8D 85 50 09 00 00 48 89 "
    "44 24 28 C7 44 24 20 00 00 00 00 E8 ?? ?? ?? ?? FF C7 8B 45 E0 E9 ?? ?? ?? ??";
inline constexpr int mesh_loop_tail_at = 0x3d2;
inline constexpr int site_ghost_clip = 0x8a, site_ghost = 0xcf, site_clip_cap = 0x142, site_clip = 0x1a6,
                     site_opaque = 0x207, site_depth = 0x40c, site_glass_clip = 0x488, site_glass = 0x4d8,
                     site_additive_clip = 0x569, site_additive = 0x5be;
inline constexpr int mesh_loop_bounds_call = 0x29;
inline constexpr int frame_bounds = 0xb0, frame_corners = 0x320, frame_matrix = 0x950, record_bounds = 0x30;
inline constexpr const char* transform_box =
    "48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 56 41 57 48 8D A8 58 FF FF FF 48 81 EC 90 01 00 00 0F 29 70 D8 "
    "0F 29 78 C8 44 0F 29 40 B8 44 0F 29 48 A8 44 0F 29 50 98 44 0F 29 58 88 44 0F 29 A0 78 FF FF FF 44 0F 29 A8 68 FF "
    "FF FF 44 0F 29 B0 58 FF FF FF 44 0F 29 B8 48 FF FF FF 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 E0 33 C0 48 8D 5C 24 "
    "20 4D 8B F8 48 89 01 4C 8B F2 48 89 41 08 48 8B F1 48 89 41 10 8D 78 08 48 89 41 18 48 89 41 20 48 89 41 28 48 8B "
    "CB";

// The functions those calls reach, up to their queue in the render scene (each appends one draw item: the geometry
// resource, first index, index count, then its matrices and flags).
inline constexpr const char* submit_opaque =
    "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8D 6C 24 F9 48 81 EC F0 00 00 00 48 "
    "8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 F7 4C 8B 75 67 48 8D B9 68 01 00 00";
inline constexpr const char* submit_clip =
    "48 89 5C 24 10 48 89 74 24 18 55 57 41 54 41 56 41 57 48 8D 6C 24 F9 48 81 EC F0 00 00 00 48 8B 05 ?? ?? ?? ?? "
    "48 33 C4 48 89 45 F7 4C 8B 75 67 4C 8B F9 48 81 C1 98 01 00 00";
inline constexpr const char* submit_depth =
    "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8D 6C 24 F1 48 81 EC F0 00 00 00 48 "
    "8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 FF 4C 8B 75 6F 48 8D B9 18 03 00 00";
inline constexpr const char* submit_glass =
    "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8D 6C 24 F9 48 81 EC F0 00 00 00 48 "
    "8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 F7 4C 8B 7D 6F 48 8D 99 28 02 00 00";
inline constexpr const char* submit_glass_clip =
    "48 89 5C 24 10 48 89 74 24 18 55 57 41 54 41 56 41 57 48 8D 6C 24 F9 48 81 EC F0 00 00 00 48 8B 05 ?? ?? ?? ?? "
    "48 33 C4 48 89 45 F7 48 8B 75 6F 4C 8B F1 48 81 C1 88 02 00 00";
inline constexpr const char* submit_additive =
    "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8D 6C 24 F9 48 81 EC F0 00 00 00 48 "
    "8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 F7 4C 8B 7D 6F 48 8D 99 58 02 00 00";
inline constexpr const char* submit_additive_clip =
    "48 89 5C 24 10 48 89 74 24 18 55 57 41 54 41 56 41 57 48 8D 6C 24 F9 48 81 EC F0 00 00 00 48 8B 05 ?? ?? ?? ?? "
    "48 33 C4 48 89 45 F7 48 8B 75 6F 4C 8B F1 48 81 C1 A0 02 00 00";

// ---- the editor's own vehicle (X-ray records nothing for any other) --------------------------------------------------
// The editor's builds of its vehicle, called only by vehicle editor code; each names the vehicle's bodies ring and runs
// the chunk builds and uploads inside: the whole vehicle (vehicle, resource context, flag); a fresh one-block vehicle
// (vehicle, ..., one stack argument); the chunks an edit touched (resource context, chunks, bodies, flag).
inline constexpr const char* editor_build =
    "44 88 44 24 18 48 89 54 24 10 48 89 4C 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 68 41 0F B6 "
    "F0 48 8B FA 4C 8B C1 45 33 FF 45 8B EF 8B 41 10 89 45 60 0F 1F 84 00 00 00 00 00 44 3B E8 0F 84 ?? ?? ?? ?? 41 "
    "8B 40 0C 41 03 C5 33 D2 41 F7 70 08 49 8B 00 48 8B 1C D0";
inline constexpr const char* editor_reset =
    "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 41 54 41 55 41 56 41 57 48 8D 6C 24 D1 48 81 EC 90 00 00 00 4D "
    "8B F9 49 8B D8 4C 8B E2 48 8B F9";
inline constexpr const char* editor_rebuild =
    "40 53 41 54 41 55 41 56 41 57 48 83 EC 30 33 DB 45 0F B6 E1 4D 8B F8 4C 8B F2 4C 8B E9 39 5A 10 0F 86 ?? ?? ?? ?? "
    "48 89 6C 24 60 48 89 74 24 68";

inline constexpr const char* items_a =
    "89 5C 24 48 0F B6 75 80 40 88 74 24 40 C6 44 24 38 00 C6 44 24 30 01 0F B6 45 8D 88 44 24 28 C6 44 24 20 01 4C "
    "8D 8D 50 09 00 00 4C 8D 85 50 09 00 00 48 8D 95 50 02 00 00 48 8B 4D F8 E8 ?? ?? ?? ?? 4C 8B 75 68 49 8B 86 80 "
    "0E 00 00 80 38 00 74 ?? 49 8B 8E A8 08 00 00 48 8B 81 50 01 00 00 80 B8 88 00 00 00 00 75 ?? 41 F7 86 B4 0E 00 "
    "00 FB FF FF FF 75 ?? 83 79 58 01 75 ?? 41 B4 01 EB ?? 45 32 E4 4D 8B BE B8 0B 00 00 33 DB 48 8B 7D F8 8B B7 C0 "
    "03 00 00 3B DE 0F 84 ?? ?? ?? ?? 8B 87 BC 03 00 00 03 C3 33 D2 F7 B7 B8 03 00 00 48 8B 87 B0 03 00 00 4C 8B 04 "
    "D0 4C 89 45 C0 4D 85 C0 0F 84 ?? ?? ?? ?? 49 8B 00 4C 8B 90 48 02 00 00 48 8D 95 50 09 00 00 48 8D 8D 40 11 00 "
    "00 E8 ?? ?? ?? ?? 0F 57 E4 F3 41 0F 2A 60 18 0F 57 F6 F3 41 0F 2A 70 1C 0F 57 ED F3 41 0F 2A 68 20 F3 0F 10 05 "
    "?? ?? ?? ?? F3 0F 59 E0 F3 0F 59 F0 F3 0F 59 E8 0F 57 C0 F3 0F 5C E0 F3 0F 5C F0 F3 0F 5C E8 0F 28 DE F3 0F 59 "
    "58 10 0F 28 C4 F3 0F 59 00 F3 0F 58 D8 0F 28 CD F3 0F 59 48 20 F3 0F 58 D9 F3 0F 58 58 30 0F 28 D6 F3 0F 59 50 "
    "14 0F 28 C4 F3 0F 59 40 04 F3 0F 58 D0 0F 28 CD F3 0F 59 48 24 F3 0F 58 D1 F3 0F 58 50 34 F3 0F 59 70 18 F3 0F "
    "59 60 08 F3 0F 58 F4 F3 0F 59 68 28 F3 0F 58 F5 F3 0F 58 70 38 0F 5A C3 F2 0F 11 85 C0 04 00 00 0F 5A CA F2 0F "
    "11 8D C8 04 00 00 0F 5A C6 F2 0F 11 85 D0 04 00 00 4D 3B F8 0F 94 C0 49 8D 56 78 4D 8D 86 F8 03 00 00 44 88 64 "
    "24 30 88 44 24 28 48 89 54 24 20 4C 8D 8D C0 04 00 00 48 8B 55 70 48 8B 4D C0 41 FF D2 FF C3 E9 ?? ?? ?? ?? 33 "
    "C9 8B 85 68 02 00 00 89 45 B0 F3 0F 10 75 90 8B 7D 9C 4C 8B BD A0 00 00 00 4C 8B A5 E0 00 00 00 0F B6 75 80 44 "
    "0F B6 75 8C";
inline constexpr const char* items_b =
    "89 4D 84 3B C8 0F 84 ?? ?? ?? ?? 8B 85 64 02 00 00 03 C1 33 D2 F7 B5 60 02 00 00 8B CA 48 69 D9 60 01 00 00 48 "
    "03 9D 58 02 00 00 48 8B 03 4C 8B 18 4D 85 DB 0F 84 ?? ?? ?? ?? 8B 8B 0C 01 00 00 45 84 F6 0F 84 ?? ?? ?? ?? 85 "
    "C9 0F 85 ?? ?? ?? ?? 48 8D 93 28 01 00 00 48 8D 4B 08 0F B6 83 1E 01 00 00 44 0F B7 83 0A 01 00 00 44 0F B7 8B "
    "08 01 00 00 45 84 ED 74 ?? C7 45 34 00 00 00 7F 88 44 24 58 48 8D 45 48 48 89 44 24 50 8B 45 34 89 44 24 48 F3 "
    "0F 11 74 24 40 48 89 54 24 38 48 89 4C 24 30 48 89 4C 24 28 44 89 44 24 20 4D 8B C3 49 8B D4 49 8B CF E8 ?? ?? "
    "?? ?? 8B 4D 84 FF C1 8B 45 B0 E9 ?? ?? ?? ?? C7 45 38 00 00 00 7F 88 44 24 50 8B 45 38 89 44 24 48 F3 0F 11 74 "
    "24 40 48 89 54 24 38 48 89 4C 24 30 48 89 4C 24 28 44 89 44 24 20 4D 8B C3 49 8B D4 49 8B CF E8 ?? ?? ?? ?? 8B "
    "4D 84 FF C1 8B 45 B0 E9 ?? ?? ?? ?? 85 C9 0F 84 ?? ?? ?? ?? 83 E9 01 0F 84 ?? ?? ?? ?? 83 F9 01 0F 85 ?? ?? ?? "
    "?? 8B 83 10 01 00 00 4C 8D 53 08 48 8D 93 28 01 00 00 44 0F B7 83 0A 01 00 00 44 0F B7 8B 08 01 00 00 0F B6 8B "
    "20 01 00 00 F3 0F 10 83 58 01 00 00 45 84 ED 74 ?? 88 4C 24 68 0F B6 8B 1E 01 00 00 88 4C 24 60 48 8D 4D 48 48 "
    "89 4C 24 58 F3 0F 11 44 24 50 89 44 24 48 F3 0F 11 74 24 40 48 89 54 24 38 4C 89 54 24 30 4C 89 54 24 28 44 89 "
    "44 24 20 4D 8B C3 49 8B D4 49 8B CF E8 ?? ?? ?? ?? 8B 4D 84 FF C1 8B 45 B0 E9 ?? ?? ?? ?? 88 4C 24 60 0F B6 8B "
    "1E 01 00 00 88 4C 24 58 F3 0F 11 44 24 50 89 44 24 48 F3 0F 11 74 24 40 48 89 54 24 38 4C 89 54 24 30 4C 89 54 "
    "24 28 44 89 44 24 20 4D 8B C3 49 8B D4 49 8B CF E8 ?? ?? ?? ?? 8B 4D 84 FF C1 8B 45 B0 E9 ?? ?? ?? ?? 4C 8D 43 "
    "08 48 8D 8B 28 01 00 00 0F B7 93 0A 01 00 00 44 0F B7 8B 08 01 00 00 0F B6 83 1E 01 00 00 45 84 ED 74 ?? C7 85 "
    "90 00 00 00 00 00 00 7F 88 44 24 58 48 8D 45 48 48 89 44 24 50 8B 85 90 00 00 00 89 44 24 48 F3 0F 11 74 24 40 "
    "48 89 4C 24 38 4C 89 44 24 30 4C 89 44 24 28 89 54 24 20 4D 8B C3 49 8B D4 49 8B CF E8 ?? ?? ?? ?? 8B 4D 84 FF "
    "C1 8B 45 B0 E9 ?? ?? ?? ?? C7 45 A0 00 00 00 7F 88 44 24 50 8B 45 A0 89 44 24 48 F3 0F 11 74 24 40 48 89 4C 24 "
    "38 4C 89 44 24 30 4C 89 44 24 28 89 54 24 20 4D 8B C3 49 8B D4 49 8B CF E8 ?? ?? ?? ?? 8B 4D 84 FF C1 8B 45 B0 "
    "E9 ?? ?? ?? ??";
inline constexpr const char* items_c =
    "0F B6 93 1E 01 00 00 45 84 ED 0F 84 ?? ?? ?? ?? 40 84 F6 74 ?? 80 BB 1C 01 00 00 00 74 ?? B0 01 EB ?? 33 C0 48 "
    "8D 8B 28 01 00 00 48 8D 73 08 44 0F B7 8B 0A 01 00 00 44 0F B7 83 08 01 00 00 C6 44 24 70 00 88 54 24 68 48 8D "
    "55 48 48 89 54 24 60 C6 44 24 58 00 88 44 24 50 0F B6 83 1D 01 00 00 88 44 24 48 8B 83 10 01 00 00 89 44 24 40 "
    "F3 0F 11 74 24 38 48 89 4C 24 30 48 89 74 24 28 48 89 74 24 20 49 8B D3 49 8B CF E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? "
    "40 84 F6 74 ?? 80 BB 1C 01 00 00 00 74 ?? B0 01 EB ?? 33 C0 48 8D 8B 28 01 00 00 48 8D 73 08 44 0F B7 8B 0A 01 "
    "00 00 44 0F B7 83 08 01 00 00 C6 84 24 80 00 00 00 00 C6 44 24 78 00 88 54 24 70 C6 44 24 68 00 88 44 24 60 0F "
    "B6 83 1D 01 00 00 88 44 24 58 8B 83 18 01 00 00 89 44 24 50 8B 83 14 01 00 00 89 44 24 48 8B 83 10 01 00 00 89 "
    "44 24 40 F3 0F 11 74 24 38 48 89 4C 24 30 48 89 74 24 28 48 89 74 24 20 49 8B D3 49 8B CF E8 ?? ?? ?? ?? 44 0F "
    "B7 8B 0A 01 00 00 44 0F B7 83 08 01 00 00 48 8B 13 C6 44 24 40 00 0F B6 83 1E 01 00 00 88 44 24 38 48 8D 83 28 "
    "01 00 00 48 89 44 24 30 48 89 74 24 28 48 89 74 24 20 48 8B 12 49 8B CF E8 ?? ?? ?? ?? 0F B6 75 80 8B 4D 84 FF "
    "C1 8B 45 B0 E9 ?? ?? ?? ?? 33 DB 8B B5 C8 02 00 00 4C 8B 75 68 3B DE 0F 84 ?? ?? ?? ?? 8B 85 C4 02 00 00 03 C3 "
    "33 D2 F7 B5 C0 02 00 00 8B CA 48 69 D1 98 01 00 00 48 03 95 B8 02 00 00 48 8D 82 94 01 00 00 48 8D 8A 4C 01 00 "
    "00 4C 8D 92 30 01 00 00 4C 8D 8A 00 01 00 00 4C 8D 82 80 00 00 00 F3 0F 10 82 48 01 00 00 44 0F B6 9A 44 01 00 "
    "00 F3 0F 10 8A 40 01 00 00 45 84 ED 74 ?? 4C 8D 65 48 4C 89 64 24 50 48 89 44 24 48 48 89 4C 24 40 F3 0F 11 44 "
    "24 38 44 88 5C 24 30 F3 0F 11 4C 24 28 4C 89 54 24 20 49 8B CF E8 ?? ?? ?? ?? FF C3 E9 ?? ?? ?? ?? 48 89 44 24 "
    "48 48 89 4C 24 40 F3 0F 11 44 24 38 44 88 5C 24 30 F3 0F 11 4C 24 28 4C 89 54 24 20 49 8B CF E8 ?? ?? ?? ?? FF "
    "C3 E9 ?? ?? ?? ??";
inline constexpr int items_at = 0x680, items_b_at = 0x20a, items_c_at = 0x4ce;
inline constexpr int item_collect = 0x3d, item_ghost_clip = 0x2c0, item_ghost = 0x307, item_additive_clip = 0x3ad,
                     item_additive = 0x3fb, item_glass_clip = 0x476, item_glass = 0x4bc, item_clip = 0x558,
                     item_opaque = 0x5ef, item_depth = 0x633, item_anim_clip = 0x6e9, item_anim = 0x718;
inline constexpr int item_list_a = 0x08, item_size_a = 0x160, item_list_b = 0x68, item_size_b = 0x198;
inline constexpr int item_warning_hook = 0x1c7, item_warning_call = 0x1d6;
inline constexpr unsigned char item_warning_expected[] = {0x4C, 0x8D, 0x8D, 0xC0, 0x04, 0x00, 0x00, 0x48,
                                                          0x8B, 0x55, 0x70, 0x48, 0x8B, 0x4D, 0xC0};
inline constexpr const char* collector =
    "48 8B C4 55 53 56 41 54 41 55 41 56 41 57 48 8D A8 48 FE FF FF 48 81 EC 80 02 00 00 0F 29 70 A8 0F 29 78 98 48 "
    "8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 40 01 00 00 4C 89 4C 24 58 4D 8B E8 4C 8B FA 4C 8B F1 E8 ?? ?? ?? ?? 41 8B "
    "86 C0 03 00 00 33 F6 8B 9D 08 02 00 00 0F 57 FF 44 0F B6 A5 F0 01 00 00 F3 0F 10 35 ?? ?? ?? ?? 89 44 24 50 48 "
    "89 BC 24 78 02 00 00 3B F0 0F 84 ?? ?? ?? ?? 41 8B 86 BC 03 00 00 33 D2 03 C6 41 F7 B6 B8 03 00 00 49 8B 86 B0 "
    "03 00 00 48 8B 3C D0 48 8B CF 48 8B 07 FF 90 50 04 00 00 84 C0 0F 84 ?? ?? ?? ??";
inline constexpr int collector_hook = 0x97;
inline constexpr unsigned char collector_expected[] = {0x48, 0x8B, 0x3C, 0xD0, 0x48, 0x8B, 0xCF};

inline constexpr const char* select_parts =
    "4C 89 45 C0 33 C9 41 8B 80 C0 03 00 00 89 45 B0 89 4D A8 3B C8 0F 84 ?? ?? ?? ?? 41 8B 80 BC 03 00 00 03 C1 33 "
    "D2 41 F7 B0 B8 03 00 00 49 8B 80 B0 03 00 00 4C 8B 34 D0 49 8B 06 49 8B CE FF 50 28 84 C0 0F 84 ?? ?? ?? ?? 49 "
    "8B 06 49 8B CE FF 90 20 01 00 00 49 8B 4E 58 83 B9 A8 02 00 00 05 75 ?? 48 85 C0 74 ?? 41 B4 01 EB ??";
inline constexpr int select_parts_hook = 0x34;
inline constexpr unsigned char select_parts_expected[] = {0x4C, 0x8B, 0x34, 0xD0, 0x49, 0x8B, 0x06, 0x49, 0x8B, 0xCE};
inline constexpr const char* logic_items =
    "33 F6 44 8B 75 38 48 8B 7D D8 41 3B F6 0F 84 ?? ?? ?? ?? 8B 45 34 03 C6 33 D2 F7 75 30 8B CA 48 69 D1 60 01 00 "
    "00 48 03 55 28 83 BA 0C 01 00 00 00 0F 85 ?? ?? ?? ?? 44 0F B6 9A 1E 01 00 00 45 84 E4 74 ?? 80 BA 1F 01 00 00 "
    "00 75 ?? 33 C0 EB ?? B0 01 4C 8D 52 08 48 8D 8A 28 01 00 00 44 0F B7 8A 0A 01 00 00 44 0F B7 82 08 01 00 00 48 "
    "8B 12 C6 84 24 80 00 00 00 00 C6 44 24 78 00 44 88 5C 24 70 C6 44 24 68 01 88 44 24 60 C6 44 24 58 00 41 8B 47 "
    "68 89 44 24 50 41 8B 47 64 89 44 24 48 89 5C 24 40 F3 44 0F 11 4C 24 38 48 89 4C 24 30 4C 89 54 24 28 4C 89 54 "
    "24 20 48 8B 12 48 8B CF E8 ?? ?? ?? ?? FF C6 E9 ?? ?? ?? ??";
inline constexpr int logic_items_call = 0xc1;

inline constexpr const char* gl_count =
    "85 FF 75 ?? 8B 55 ?? 48 03 DB B9 04 00 00 00 4C 8B CB 41 B8 03 14 00 00 FF 15 ?? ?? ?? ??";
inline constexpr int gl_count_offset = 6;
inline constexpr const char* type_switch =
    "48 63 81 ?? ?? 00 00 83 F8 ?? 0F 87 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? 44 8B 8C 81 ?? ?? ?? ?? 4C 03 C9 41 FF E1";
inline constexpr int type_switch_offset = 3;
} // namespace xray::patterns

#pragma once
namespace part_search::patterns {
inline constexpr const char* node_list =
    "48 89 B5 ?? ?? 00 00 48 8B 06 48 8B CE FF 90 ?? ?? 00 00 48 85 C0 74 09 4C 8D B0 ?? ?? 00 00 EB 08 "
    "4C 8B 76 ?? 49 83 C6 ?? 4C 89 75 ?? 45 33 DB 41 8B CB 89 4D ?? 45 39 5E 10 0F 86 ?? ?? ?? ?? "
    "66 0F 1F 44 00 00 41 8B 46 0C 03 C1 33 D2 41 F7 76 08 8B CA 48 C1 E1 06 4D 8B 36 4C 03 F1 4C 89 B5 ?? ?? 00 00";
inline constexpr int node_list_slot = 15, node_list_mc_nodes = 27, node_list_definition = 36, node_list_def_nodes = 40;
// Its last instruction (token 94, 7 bytes) is where Logic Focus's node-type mid-hook goes: matched as wildcards.
inline constexpr int node_list_patched = 94;
inline constexpr unsigned char slot_mc[] = {0x48, 0x8B, 0xC1, 0xC3};
inline constexpr unsigned char slot_other[] = {0x33, 0xC0, 0xC3};
inline constexpr const char* mc_rebuild =
    "E8 ?? ?? ?? ?? 48 8D AF ?? ?? 00 00 48 8B CD E8 ?? ?? ?? ?? 45 33 FF 45 8B F7 44 39 7F ?? 0F 86 ?? ?? ?? ?? "
    "4C 89 64 24 ?? 45 8D 67 20 90 8B 47 ?? 33 D2 41 03 C6 48 8B CF F7 77 ?? 48 8B 47 ?? 48 8B 1C D0";
inline constexpr int mc_rebuild_nodes = 8;
inline constexpr const char* mc_serializer =
    "F6 42 10 01 0F 86 ?? ?? ?? ?? 45 33 E4 4C 89 64 24 30 4C 89 64 24 38 48 8D 4C 24 30 E8 ?? ?? ?? ?? 90 "
    "4C 8D 4D ?? 48 8D 44 24 30 48 89 44 24 20 4C 8D 05 ?? ?? ?? ?? 49 8B D6 48 8B CB E8 ?? ?? ?? ?? 90 "
    "48 8B 4C 24 30 48 85 C9 74 0A E8 ?? ?? ?? ?? 4C 89 64 24 38 4C 89 64 24 30 4C 89 64 24 38 "
    "48 8D 4C 24 30 E8 ?? ?? ?? ?? 90 4C 8D 4D ?? 48 8D 44 24 30 48 89 44 24 20 4C 8D 05";
inline constexpr int mc_serializer_name = 37, mc_serializer_name_string = 51, mc_serializer_description = 111,
                     mc_serializer_description_string = 125;
inline constexpr int custom_name_slot = 76;
inline constexpr const char* definition_name =
    "4C 89 65 C0 4C 89 65 C8 44 89 65 C8 41 8D 54 24 01 48 8D 4D C0 E8 ?? ?? ?? ?? 44 8B 45 C8 49 FF C0 48 8D 15 ?? ?? "
    "?? ?? 4C 8B 75 C0 49 8B CE E8 ?? ?? ?? ?? 90 4C 8D 8E ?? ?? 00 00 48 8D 45 C0 48 89 44 24 20 4C 8D 05 ?? ?? ?? ?? "
    "48 8B D3 48 8B CF E8 ?? ?? ?? ?? 90 4D 85 F6 74 0C 49 8B CE E8 ?? ?? ?? ?? 4C 89 65 C8 4C 8D 8E ?? ?? 00 00";
inline constexpr int definition_name_field = 56, definition_name_string = 72, definition_name_next = 108;
} // namespace part_search::patterns

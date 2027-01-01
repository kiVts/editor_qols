#pragma once
namespace hotbars::patterns {
// A dragged part is let go (hotbar, input, context, name list*, entry, cursor): puts it into the slot under the cursor, if there is one.
inline constexpr const char* drop =
    "48 8B C4 57 41 54 41 55 41 56 41 57 48 83 EC 40 4C 8B B4 24 90 00 00 00 4D 8B E1 4D 8B E8 4C 8B FA 48 8B F9 4D 85 F6 0F 84 ?? ?? ?? ?? "
    "48 89 58 08 33 DB 48 89 68 10 8B 69 78 0F 29 70 C8 F2 0F 10 B4 24 98 00 00 00 48 89 70 18 0F 1F 44 00 00 3B DD 74 62 8B 47 74 33 D2 03 C3 "
    "66 49 0F 7E F0 F7 77 70 48 8B 47 68 48 8B 34 D0 49 8B D7 48 8B CE E8 ?? ?? ?? ?? 84 C0 75 04 FF C3 EB D2 48 89 74 24 28 4D 8B CC 4D 8B C5 "
    "4C 89 74 24 20 48 8B CF E8 ?? ?? ?? ?? 48 8B 47 60 48 85 C0 74 17 C6 80 04 01 00 00 00 48 89 77 60 48 85 F6 74 07 C6 86 04 01 00 00 01";
inline constexpr int drop_assign_call = 0x91; // the call of the function that fills a slot and writes its name into the list
// Its part names (definition: name data, length, capacity) and, further down, a file's name and a logic block's number.
inline constexpr const char* assign_name =
    "8B 93 ?? ?? 00 00 48 8B CF E8 ?? ?? ?? ?? 83 BB ?? ?? 00 00 00 74 19 44 8B 83 ?? ?? 00 00 41 FF C0 48 8B 93 ?? ?? 00 00 48 8B 0F E8 ?? ?? ?? ?? "
    "8B 83 ?? ?? 00 00 89 47 08";
inline constexpr int assign_name_length = 0x1a, assign_name_data = 0x24;
inline constexpr const char* assign_file = "83 F8 02 75 50 48 8B 5E 38 48 85 DB";
inline constexpr const char* assign_logic = "48 83 7E 18 00 0F 84 ?? ?? ?? ?? 8B 5E 20";
// A slot shows its entry (slot, context): picture and tooltip.
inline constexpr const char* refresh =
    "4C 8B DC 53 55 56 57 41 56 48 83 EC 50 48 8B EA 48 8B F1 33 FF 48 39 B9 88 00 00 00 0F 84 ?? ?? ?? ?? 48 8B 59 70 49 8D 43 C8 49 89 43 08 "
    "49 89 7B C8 49 89 7B D0 8D 57 01 49 8D 4B C8 E8 ?? ?? ?? ?? 44 8B 44 24 48 49 FF C0 48 8D 15 ?? ?? ?? ?? 48 8B 4C 24 40 E8 ?? ?? ?? ?? 90 "
    "4C 8D 44 24 40 48 8B D5 48 8B CB E8 ?? ?? ?? ?? 4C 8B B6 88 00 00 00 41 8B 06 85 C0 75 18";
inline constexpr const char* fill =
    "41 8B 41 6C 41 03 C0 33 D2 41 F7 71 68 49 8B 41 60 48 8B 1C D0 48 8B 43 08 49 3B C2 74 05 41 FF C0 EB D4 8B 0B 85 C9 75 2D 38 4B 14 0F 85 ?? ?? ?? ?? "
    "48 85 C0 0F 84 ?? ?? ?? ?? 38 88 ?? ?? 00 00 75 7B 38 88 ?? ?? 00 00 75 39 E8 ?? ?? ?? ?? 80 78 31 00 EB 2C 83 F9 01 75 17 80 7B 14 00 75 5D "
    "48 8B 43 18 48 85 C0 74 54 80 78 78 00 75 4E EB 12 83 F9 02 75 0D 80 7B 14 00 75 41 48 83 7B 38 00 74 3A";
inline constexpr int fill_hidden = 0x3d, fill_dlc = 0x45, fill_dlc_call = 0x4b;
inline constexpr const char* entry_type_hidden = "80 78 78 00";

// Inside functions found by class and slot.
inline constexpr const char* hotbar_pressed = "4C 89 41 58 C3";
inline constexpr const char* hotbar_slot_size = "B9 08 01 00 00 E8";
inline constexpr const char* hotbar_slot_index = "89 AF F0 00 00 00";
inline constexpr const char* hotbar_size = "41 C7 47 10 33 33 B3 3F 41 C7 47 14 29 5C 0F 3E"; // 1.4 x 0.14
inline constexpr const char* slot_click = "C7 44 24 30 64 00 00 00";
inline constexpr const char* slot_press = "C7 83 84 00 00 00 63 00 00 00";
inline constexpr const char* slot_double = "C7 80 88 00 00 00 65 00 00 00";
inline constexpr const char* chooser_open = "0F B6 81 ?? ?? 00 00";
inline constexpr const char* game_state_mode = "83 B9 ?? ?? 00 00 09"; // the vehicle editor's state: 9 = the MC editor is open
inline constexpr const char* list_argument = "4D 8D 88 ?? ?? 00 00";
inline constexpr const char* hotbar_argument = "48 8B 89 ?? ?? 00 00";
inline constexpr const char* view_open = "80 BB ?? ?? 00 00 00";
inline constexpr const char* pause_page = "83 79 ?? 00";

inline constexpr int state_mouse_move = 11, state_mouse_button = 12, state_event = 20;
inline constexpr int event_inventory_double = 98, event_slot_press = 99, event_slot_click = 100;
} // namespace hotbars::patterns

#pragma once
namespace editor_chat::patterns {
inline constexpr const char* frame_ui =
    "48 8B C4 48 89 58 18 55 56 57 41 54 41 55 41 56 41 57 48 8D 68 B8 48 81 EC 10 01 00 00 0F 29 70 B8 0F 29 78 A8 "
    "44 0F 29 40 98 44 0F 29 48 88 44 0F 29 90 78 FF FF FF 44 0F 29 98 68 FF FF FF 4D 8B E8 48 8B FA 4C 8B F1 45 33 E4 "
    "44 89 64 24 50 48 8B 81 ?? ?? ?? ?? 48 8B 48 68 48 8B 91 ?? ?? ?? ??";
inline constexpr int frame_ui_pause = 83, frame_ui_chat_box = 94;
inline constexpr const char* frame_ui_action_site = "44 8B 0C 90 4D 8B C5 48 8B D7 49 8B CE E8";
inline constexpr int frame_ui_action_call = 13;
inline constexpr const char* action_switch =
    "41 8D 41 FF 83 F8 ?? 0F 87 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? 8B 94 81 ?? ?? ?? ?? 48 03 D1 FF E2";
inline constexpr int action_switch_count = 6, action_switch_base = 16, action_switch_table = 23;
inline constexpr int action_send_chat = 0x15; // the pause menu chat's Send
inline constexpr const char* send_chat =
    "49 8B 86 ?? ?? ?? ?? 48 8B 48 68 48 8B 81 ?? ?? ?? ?? 48 8B 48 70 48 8B 59 78 41 BF ?? ?? ?? ??";
inline constexpr int send_chat_pause = 3, send_chat_box = 14, send_chat_text = 28;
inline constexpr const char* send_chat_clear = "49 8D 96 ?? ?? ?? ?? 4C 8D 44 24 ?? 48 8B CB E8";
inline constexpr int send_chat_clear_context = 3;
// The chat box's line adder: (chat box, ui, name, message); takes both strings (frees them). Keeps at most 0x80 lines.
inline constexpr const char* line_add =
    "48 89 5C 24 08 4C 89 4C 24 20 4C 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 80 00 00 00 49 8B F1 "
    "4D 8B F0 48 8B EA 4C 8B E9 49 8B C8 E8 ?? ?? ?? ?? 45 33 E4 84 C0 0F 84 ?? ?? ?? ?? 48 8B CE E8 ?? ?? ?? ?? 84 C0 "
    "0F 84 ?? ?? ?? ?? 49 8B 4D 60 81 79 68 80 00 00 00";
inline constexpr const char* chat_box_make =
    "B9 80 00 00 00 E8 ?? ?? ?? ?? 48 8B D8 48 89 45 ?? 41 8B 4F ?? C7 85 ?? ?? ?? ?? 00 00 00 00 48 89 30 C7 40 08 CD "
    "CC 4C 3D C7 40 0C 29 5C 0F 3E C7 40 10 0B D7 A3 3F C7 40 14 9A 99 19 3F C7 40 18 06 00 00 00 66 C7 40 1C 01 00 C6 "
    "40 1E 00 4C 89 70 20 C7 40 28 00 00 80 3F 48 8D 3D ?? ?? ?? ?? 48 89 38 48 83 C0 30 48 89 45 ?? 4C 89 30 4C 89 70 "
    "08 44 89 70 10 66 C7 43 48 00 00 8B 85 ?? ?? ?? ?? 89 43 4A 48 8D 05 ?? ?? ?? ?? 48 89 03 4C 89 73 50 48 8D 05 ?? "
    "?? ?? ?? 48 89 03 89 4B 68 C6 43 78 00";
inline constexpr int chat_box_make_vtable = 151;

inline constexpr const char* chat_alpha =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B D9 41 0F B6 F8 48 8B 49 70 48 8B F2 48 8B 01 FF 90 F0 00 00 00 "
    "48 8B 4B 60 44 0F B6 C7 48 8B D6 48 8B 01 FF 90 F0 00 00 00 48 8B 4B 58 44 0F B6 C7 48 8B D6 48 8B 01";
inline constexpr int chat_alpha_slot = 30;

inline constexpr const char* key_enter = "83 FF 3D 74 ?? 83 FF 5E";
inline constexpr int key_slot = 20;
inline constexpr int interface_update_slot = 3;
} // namespace editor_chat::patterns

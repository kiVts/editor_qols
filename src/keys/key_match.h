#pragma once
#include "input_bindings.h"
#include <cstdint>

namespace editor_keys {
constexpr uint32_t kNoGameKey = 0x6a;

// Windows virtual key -> the game's key code (sdk/keynames.h order); kNoGameKey for mouse buttons and keys it doesn't have.
inline uint32_t game_key(uint32_t vk) {
    if (vk >= '0' && vk <= '9') return 0x0c + (vk - '0');
    if (vk >= 'A' && vk <= 'Z') return 0x16 + (vk - 'A');
    if (vk >= 112 && vk <= 123) return 0x30 + (vk - 112); // F1..F12
    if (vk >= 96 && vk <= 105) return 0x4f + (vk - 96);   // num 0..9
    constexpr struct { uint8_t vk, code; } others[] = {
        {32, 0x00}, {222, 0x01}, {188, 0x02}, {189, 0x03}, {190, 0x04}, {191, 0x05}, {186, 0x06}, {187, 0x07}, {219, 0x08},
        {220, 0x09}, {221, 0x0a}, {192, 0x0b}, {27, 0x3c}, {13, 0x3d}, {9, 0x3e}, {8, 0x3f}, {45, 0x40}, {46, 0x41},
        {37, 0x42}, {39, 0x43}, {40, 0x44}, {38, 0x45}, {34, 0x46}, {33, 0x47}, {36, 0x48}, {35, 0x49}, {20, 0x4a},
        {145, 0x4b}, {144, 0x4c}, {44, 0x4d}, {19, 0x4e}, {110, 0x59}, {111, 0x5a}, {106, 0x5b}, {109, 0x5c}, {107, 0x5d},
        {160, 0x60}, {162, 0x61}, {164, 0x62}, {91, 0x63}, {161, 0x64}, {163, 0x65}, {165, 0x66}, {92, 0x67}, {93, 0x68}};
    for (const auto& o : others) if (o.vk == vk) return o.code;
    return kNoGameKey;
}
// Windows virtual key -> the game's mouse button (lmb rmb mmb mb4 mb5); 9 for none, as the game.
inline uint32_t game_mouse(uint32_t vk) { return vk == 1 ? 0u : vk == 2 ? 1u : vk >= 4 && vk <= 6 ? vk - 2 : 9u; }
// Held modifiers (SWML_KEY_* bits) that belong to the key itself: a binding on Ctrl alone is pressed with Ctrl down.
inline uint32_t own_modifier(uint32_t vk) {
    return vk == 162 || vk == 163 ? 1u : vk == 160 || vk == 161 ? 2u : vk == 164 || vk == 165 ? 4u : vk == 91 || vk == 92 ? 8u : 0u;
}
inline bool matches(swml_input::Binding binding, uint32_t key, uint32_t held) {
    return binding.key && game_key(binding.key) == key && key != kNoGameKey && (held & ~own_modifier(binding.key)) == binding.modifiers;
}
inline bool matches_mouse(swml_input::Binding binding, uint32_t button, uint32_t held) {
    return game_mouse(binding.key) == button && button != 9 && held == binding.modifiers;
}
// Pressing it in a text box types or edits nothing: only then may it work there.
inline bool works_while_typing(swml_input::Binding binding) {
    return (binding.modifiers & 5u) || (binding.key >= 112 && binding.key <= 135);
}
} // namespace editor_keys

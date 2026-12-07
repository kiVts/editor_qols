#pragma once
// Smart Piping's check of the game's code before it hooks (native_adapter.cpp), apart so it can be tested.
//
// swQolSuite (an injector, not a SWML mod) has an editor tweak, "Disable Placement Support Check", on by default: it
// overwrites the first three bytes of the placement support check (the "attach" binding) with mov al,1 / ret, so every
// placement counts as supported. With that patch in place the rest of the function is the game's own code. Smart
// Piping then leaves that function alone (no hook over the patch: swQolSuite writes the original bytes back when its
// tweak is turned off, which would cut into a hook) and still connects pipes through its other hooks.
#include <cstddef>
#include <cstdint>

namespace smart_piping {
enum class CodeMatch {
    same,          // the game's code, as the signature has it
    returns_true,  // the start is mov al,1 / ret and the rest is the game's code
    changed,       // anything else: switch off
};

inline constexpr uint8_t kReturnTrue[] = {0xB0, 0x01, 0xC3};

// bytes: the live code; pattern: "XX XX ..." upper-case hex as in native_signatures.h. allow_return_true: whether the
// returns_true patch is accepted for this binding.
inline CodeMatch match_code(const uint8_t* bytes, const char* pattern, bool allow_return_true) {
    auto hex = [](char c) { return c <= '9' ? c - '0' : c - 'A' + 10; };
    bool same = true, rest_same = true;
    size_t i = 0;
    for (const char* p = pattern; *p; ++i) {
        const uint8_t want = uint8_t(hex(p[0]) * 16 + hex(p[1]));
        if (bytes[i] != want) {
            same = false;
            if (i >= sizeof kReturnTrue) rest_same = false;
        }
        p += 2;
        if (*p == ' ') ++p;
    }
    if (same) return CodeMatch::same;
    if (allow_return_true && rest_same && i > sizeof kReturnTrue) {
        for (size_t k = 0; k < sizeof kReturnTrue; ++k)
            if (bytes[k] != kReturnTrue[k]) return CodeMatch::changed;
        return CodeMatch::returns_true;
    }
    return CodeMatch::changed;
}
} // namespace smart_piping

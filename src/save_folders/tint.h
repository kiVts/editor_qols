#pragma once
#include <cstddef>
#include <cstdint>

namespace save_folders {

inline constexpr uint8_t kChevronGrey = 30;
inline constexpr uint8_t kChevronRed = 46, kChevronGreen = 41, kChevronBlue = 22;

// pixels: BGRA, 4 bytes each. Returns how many changed.
inline size_t tint_chevrons(uint8_t* bgra, size_t pixels) {
    size_t changed = 0;
    for (size_t i = 0; i < pixels; ++i) {
        uint8_t* p = bgra + i * 4;
        if (p[0] == kChevronGrey && p[1] == kChevronGrey && p[2] == kChevronGrey) {
            p[0] = kChevronBlue;
            p[1] = kChevronGreen;
            p[2] = kChevronRed;
            ++changed;
        }
    }
    return changed;
}

} // namespace save_folders

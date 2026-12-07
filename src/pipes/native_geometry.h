#pragma once
#include "pipe_catalog.h"
#include <cstring>

namespace smart_piping {
using Rotation = std::array<int32_t, 9>;
inline Rotation mirror_local(Rotation rotation, unsigned mirror) {
    for (unsigned column = 0; column < 3; ++column)
        if (mirror & (1u << column))
            for (unsigned row = 0; row < 3; ++row) rotation[column * 3 + row] *= -1;
    return rotation;
}
inline std::vector<Rotation> native_rotations() {
    std::vector<Rotation> out;
    std::array<unsigned, 3> axes{0, 1, 2};
    do {
        for (unsigned signs = 0; signs < 8; ++signs) {
            Rotation r{};
            for (unsigned column = 0; column < 3; ++column)
                r[column * 3 + axes[column]] = signs & (1u << column) ? -1 : 1;
            out.push_back(r);
        }
    } while (std::next_permutation(axes.begin(), axes.end()));
    return out;
}
inline std::optional<Orientation> native_orientation(const Rotation& r, uint64_t token) {
    Orientation out{token};
    Ports seen = 0;
    for (unsigned face = 0; face < 6; ++face) {
        const unsigned column = face / 2;
        int axis = -1, sign = 0;
        for (unsigned row = 0; row < 3; ++row) {
            int value = r[column * 3 + row];
            if (!value) continue;
            if (axis >= 0 || (value != 1 && value != -1)) return std::nullopt;
            axis = int(row); sign = value * (face & 1 ? -1 : 1);
        }
        if (axis < 0) return std::nullopt;
        unsigned direction = unsigned(axis) * 2 + (sign < 0 ? 1 : 0);
        if (seen & bit(direction)) return std::nullopt;
        seen |= bit(direction);
        out.face_to_grid[face] = uint8_t(direction);
    }
    return out;
}
struct Surface {
    unsigned face = 0;
    unsigned type = 0;
};
inline std::optional<std::vector<uint32_t>> transfer_paint(
    const std::vector<Surface>& before, const Orientation& old_rotation,
    const std::vector<uint32_t>& colors, const std::vector<Surface>& after,
    const Orientation& new_rotation, uint32_t base) {
    if (before.size() != colors.size()) return std::nullopt;
    std::vector<uint32_t> result(after.size(), base);
    for (size_t i = 0; i < after.size(); ++i) {
        if (after[i].face >= 6) return std::nullopt;
        bool found = false;
        for (size_t j = 0; j < before.size(); ++j) {
            if (before[j].face >= 6) return std::nullopt;
            if (old_rotation.face_to_grid[before[j].face] != new_rotation.face_to_grid[after[i].face]) continue;
            if (found) return std::nullopt;
            result[i] = colors[j]; found = true;
        }
    }
    return result;
}
}

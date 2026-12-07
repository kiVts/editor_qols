#pragma once
// Build Outside Bench: the size limits, kept free of game code so the tests can check them.
//
// The editor keeps the workbench size in blocks (x, y, z floats). A part fits when every side of its voxel box, moved by
// the vehicle's place on the bench, is strictly inside +-(size - 2) / 2: with an integer half-width K = (size - 2) / 2
// the voxels may reach -(K - 1) .. K - 1. Every body's voxel octree covers -256..255 in vehicle-grid coordinates;
// voxels past that share the outermost leaves (wrong part lookups, links and physics). The hard limit is a 512-block
// box: K = 255, voxels -254..254, so one block stays free at each edge. It is checked twice while it is on: on the
// workbench (as the game does) and around the vehicle's own grid origin, since the Move tool can shift the vehicle.
#include <cmath>
#include <cstdint>

namespace build_area {
inline constexpr float kHardBlocks = 512.f;
inline constexpr float kMetresPerBlock = 0.25f;

struct Size3 {
    float x = 0, y = 0, z = 0;
    float operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
};
inline constexpr Size3 kHard{kHardBlocks, kHardBlocks, kHardBlocks};

inline bool same(const Size3& a, const Size3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

// A workbench size the game could have copied (the largest stock bench axis is 229 blocks).
inline bool plausible_bench(const Size3& s) {
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(s[i]) || s[i] < 3.f || s[i] >= kHardBlocks) return false;
    return true;
}

// The native fit test on one axis: voxels lo..hi (grid units, inclusive) at offset (blocks) inside size (blocks).
inline bool native_fits(int lo, int hi, double offset, float size) {
    const double half = double((size - 2.f) * 0.5f);
    return double(hi) + offset + 0.5 < half && double(lo) + offset - 0.5 > -half;
}

// The editor's own "too big for this workbench" test at enter and load: a side of the vehicle's box (metres) of at
// least the bench size in blocks. bounds: min x, y, z, max x, y, z.
inline bool exceeds(const double bounds[6], const Size3& blocks) {
    for (int i = 0; i < 3; ++i) {
        const double side = (bounds[i + 3] - bounds[i]) / kMetresPerBlock;
        if (!(side < double(blocks[i]))) return true; // NaN counts as too big
    }
    return false;
}

// A vehicle box worth measuring: finite, min <= max (an empty vehicle leaves the zeros it was given).
inline bool valid_bounds(const double bounds[6]) {
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(bounds[i]) || !std::isfinite(bounds[i + 3]) || bounds[i] > bounds[i + 3]) return false;
    return true;
}

// The workbench outline's size argument for a bench of `blocks`: (blocks - 2) / 4 metres, as the editor draws it.
inline Size3 outline_metres(const Size3& blocks) {
    return {(blocks.x - 2.f) * kMetresPerBlock, (blocks.y - 2.f) * kMetresPerBlock, (blocks.z - 2.f) * kMetresPerBlock};
}

// What a press of the button does: on turns off unless the vehicle is bigger than the workbench (then it stays on).
inline bool after_press(bool on, bool bigger_than_bench) { return on ? bigger_than_bench : true; }
} // namespace build_area

#pragma once
// Spawn tooltip numbers: vehicle bounds from parts, the game's fluid weight rule, and the text. Pure functions, no
// game access, so they're unit-tested.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace spawn_info {

// A part covers its definition's voxel box (def min..max) rotated by its 3x3 int matrix (column-major as the game
// stores it: x = s.x*m[0] + s.y*m[3] + s.z*m[6]) and moved to its voxel position.
struct Bounds {
    std::array<int, 3> lo{INT32_MAX, INT32_MAX, INT32_MAX}, hi{INT32_MIN, INT32_MIN, INT32_MIN};
    bool empty() const { return lo[0] > hi[0]; }
    // The extreme corners per axis: each matrix term is separable, so the lowest corner takes the smaller of
    // rot*dmin and rot*dmax per column (same result as visiting all 8 corners).
    bool add_part(const int pos[3], const int rot[9], const int dmin[3], const int dmax[3]) {
        auto next_lo=lo,next_hi=hi;
        for (int axis = 0; axis < 3; ++axis) {
            int64_t low = pos[axis], high = pos[axis];
            for (int column = 0; column < 3; ++column) {
                const int64_t r = rot[axis + 3 * column], a = r * dmin[column], b = r * dmax[column];
                low += std::min(a, b);
                high += std::max(a, b);
            }
            if(low<INT32_MIN || high>INT32_MAX) return false;
            next_lo[axis] = std::min(next_lo[axis], int(low));
            next_hi[axis] = std::max(next_hi[axis], int(high));
        }
        return commit(next_lo, next_hi);
    }
    bool merge(const Bounds& other) {
        if (other.empty()) return true;
        auto next_lo=lo,next_hi=hi;
        for (int axis = 0; axis < 3; ++axis) {
            next_lo[axis] = std::min(next_lo[axis], other.lo[axis]);
            next_hi[axis] = std::max(next_hi[axis], other.hi[axis]);
        }
        return commit(next_lo, next_hi);
    }
    int size(int axis) const { return empty() ? 0 : hi[axis] - lo[axis] + 1; }
private:
    bool commit(const std::array<int, 3>& next_lo, const std::array<int, 3>& next_hi) {
        for(int axis=0;axis<3;++axis) if(int64_t(next_hi[axis])-next_lo[axis]>=INT32_MAX) return false;
        lo=next_lo; hi=next_hi; return true;
    }
};

// The game's weight constants (global settings struct, read where its hull code reads them).
struct WeightRule {
    float water_density = 1000, liquid_factor = 1, gas_factor = 1, divisor_base = 10, divisor_range = 10;
    float heavy_from = 2000, heavy_span = 23000, heavy_exponent = 1;
};

// Weight equivalent at standard gravity (10) per 10-litre unit. The hull task uses each body's redistributed
// mass and compensating gravity; normalize its force by 10 to combine it with the vehicle's empty mass.
inline double liquid_mass_per_unit(const WeightRule& r, double body_mass, double body_gravity=10.0) {
    double t = r.heavy_span > 0 ? (body_mass - r.heavy_from) / r.heavy_span : 0;
    t = std::clamp(t, 0.0, 1.0);
    const double d = r.divisor_base + std::pow(t, double(r.heavy_exponent)) * r.divisor_range;
    if (d <= 0) return 0;
    return 2.0 * r.water_density * r.liquid_factor * 0.01 / d * (body_gravity/10.0);
}

inline std::string mass_text(double total, double empty, bool has_fluid, bool uncounted_spawners) {
    char buf[128];
    if (uncounted_spawners)
        std::snprintf(buf, sizeof buf, "%.2f Empty (fluid mass unavailable)", empty);
    else if (has_fluid)
        std::snprintf(buf, sizeof buf, "%.2f (%.2f Empty)", total, empty);
    else
        std::snprintf(buf, sizeof buf, "%.2f", empty);
    std::string s = buf;
    return s;
}

// "0.25m", "3.5m", "2m": metres with at most two decimals, trailing zeros dropped.
inline std::string metres(int voxels) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", voxels * 0.25);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s + "m";
}

// While a fluid spawner's compartment is still being filled in the background.
inline std::string pending_mass_text(double empty) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "calculating... (%.2f Empty)", empty);
    return buf;
}

// The editor's axis colours (its rotation hints: x red, y green, z blue), lightened to read as text on the tooltip.
// Native AABBGGRR, for the tooltip text's markup styles <1>..<3>.
inline constexpr uint32_t kAxisColour[3] = {0xff5a5ae6u, 0xff6ed26eu, 0xfff0a064u};

// "Dimensions: 53 x 24 x 69" and "(13.25m x 6m x 17.25m)". coloured: each axis's numbers in native markup style
// <1>/<2>/<3> (x/y/z), back to the text's own style with <0>.
inline std::string dimensions_text(const Bounds& b, bool coloured = false) {
    if (b.empty()) return {};
    auto wrap = [&](int axis, const std::string& value) {
        return coloured ? "<" + std::to_string(axis + 1) + ">" + value + "<0>" : value;
    };
    std::string s = "\nDimensions: ";
    for (int axis = 0; axis < 3; ++axis) {
        if (axis) s += " x ";
        s += wrap(axis, std::to_string(b.size(axis)));
    }
    s += "\n(";
    for (int axis=0;axis<3;++axis) { if(axis) s+=" x "; s+=wrap(axis, metres(b.size(axis))); }
    s += ")";
    return s;
}

} // namespace spawn_info

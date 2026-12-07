#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace smart_piping {
using Ports = uint8_t;
enum class Family : uint8_t { ordinary, enclosed };
// Grid directions, deliberately independent of the game's XML orientation IDs.
enum Direction : uint8_t { px, nx, py, ny, pz, nz };
constexpr Ports bit(unsigned direction) { return Ports(1u << direction); }
constexpr unsigned opposite(unsigned direction) { return direction ^ 1u; }

struct Definition {
    std::string id;
    uint32_t component_type = 0;
    Ports local_ports = 0; // bits are native surface orientation IDs, not grid axes
    bool single_cell = false;
};
struct Orientation {
    uint64_t token = 0; // native-provider-owned rotation/reflection identity
    std::array<uint8_t, 6> face_to_grid{};
    bool operator==(const Orientation&) const = default;
};
// True for a reflection (determinant -1). The game mirrors parts through
// separate definition variants, never through the rotation matrix, so a
// reflected matrix renders the mesh inside out (back faces visible).
inline bool reflected(const Orientation& o) {
    unsigned axis[3]{}, negative = 0;
    for (unsigned i = 0; i < 3; ++i) {
        axis[i] = o.face_to_grid[i * 2] / 2u;
        negative += o.face_to_grid[i * 2] & 1u;
    }
    unsigned inversions = (axis[0] > axis[1]) + (axis[0] > axis[2]) + (axis[1] > axis[2]);
    return ((inversions + negative) & 1u) != 0;
}
struct Variant {
    std::string id;
    Family family{};
    uint64_t orientation = 0;
    Ports ports = 0;
    bool operator==(const Variant&) const = default;
};
struct Allowed {
    std::string_view id;
    Family family;
    Ports local_ports;
};
inline constexpr std::array<Allowed, 16> allowed{{
    {"trans_straight", Family::ordinary, 3},
    {"trans_angle", Family::ordinary, 6},
    {"trans_corner", Family::ordinary, 22},
    {"trans_t", Family::ordinary, 14},
    {"trans_t_corner", Family::ordinary, 30},
    {"trans_cross", Family::ordinary, 15},
    {"trans_cross_corner", Family::ordinary, 31},
    {"trans_omni", Family::ordinary, 63},
    {"trans_block_straight", Family::enclosed, 3},
    {"trans_block_angle", Family::enclosed, 6},
    {"trans_block_corner", Family::enclosed, 22},
    {"trans_block_t", Family::enclosed, 14},
    {"trans_block_t_corner", Family::enclosed, 30},
    {"trans_block_cross", Family::enclosed, 15},
    {"trans_block_cross_corner", Family::enclosed, 31},
    {"trans_block_omni", Family::enclosed, 63},
}};
inline const Allowed* eligibility(std::string_view id) {
    auto it = std::find_if(allowed.begin(), allowed.end(), [&](auto& item) { return item.id == id; });
    return it == allowed.end() ? nullptr : &*it;
}

class Catalog {
    std::array<bool, 2> enabled_{};
    std::array<std::array<std::vector<Variant>, 64>, 2> variants_{};
    std::vector<std::pair<uint64_t, bool>> reflected_;
    static bool valid(const Orientation& orientation) {
        Ports seen = 0;
        for (auto direction : orientation.face_to_grid) {
            if (direction >= 6 || (seen & bit(direction))) return false;
            seen |= bit(direction);
        }
        return seen == 63;
    }
public:
    // Both inputs must come from the verified native provider. No default
    // native-face-to-XYZ mapping, rotation IDs or disk-definition fallback.
    bool load(const std::vector<Definition>& definitions, std::vector<Orientation> orientations) {
        *this = Catalog{};
        if (orientations.empty()) return false;
        std::sort(orientations.begin(), orientations.end(), [](auto& a, auto& b) { return a.token < b.token; });
        for (size_t i = 0; i < orientations.size(); ++i) {
            if (!valid(orientations[i]) || (i && orientations[i - 1].token == orientations[i].token)) return false;
            // Each native transform must preserve the same opposite face pairs.
            for (unsigned a = 0; a < 6; ++a)
                for (unsigned b = 0; b < 6; ++b)
                    if ((opposite(orientations[0].face_to_grid[a]) == orientations[0].face_to_grid[b]) !=
                        (opposite(orientations[i].face_to_grid[a]) == orientations[i].face_to_grid[b])) return false;
        }
        for (auto& orientation : orientations) reflected_.push_back({orientation.token, reflected(orientation)});
        for (auto family : {Family::ordinary, Family::enclosed}) {
            const auto f = size_t(family);
            bool matched = true;
            for (auto& item : allowed) {
                if (item.family != family) continue;
                const Definition* definition = nullptr;
                size_t count = 0;
                for (auto& candidate : definitions) if (candidate.id == item.id) { definition = &candidate; ++count; }
                if (count != 1 || definition->component_type != 6 || !definition->single_cell ||
                    definition->local_ports != item.local_ports) { matched = false; break; }
            }
            if (!matched) continue;
            enabled_[f] = true;
            for (auto& item : allowed) {
                if (item.family != family) continue;
                for (auto& orientation : orientations) {
                    Ports ports = 0;
                    for (unsigned face = 0; face < 6; ++face)
                        if (item.local_ports & bit(face)) ports |= bit(orientation.face_to_grid[face]);
                    variants_[f][ports].push_back({std::string(item.id), family, orientation.token, ports});
                }
            }
        }
        return enabled_[0] || enabled_[1];
    }
    bool is_reflected(uint64_t token) const {
        for (auto& [t, r] : reflected_) if (t == token) return r;
        return false;
    }
    bool enabled(Family family) const { return size_t(family) < enabled_.size() && enabled_[size_t(family)]; }
    bool contains(const Variant& variant) const {
        if (variant.ports >= 64 || size_t(variant.family) >= enabled_.size()) return false;
        auto& candidates = variants_[size_t(variant.family)][variant.ports];
        return std::find(candidates.begin(), candidates.end(), variant) != candidates.end();
    }
    std::optional<Variant> exact(const Variant& old, Ports requested) const {
        if (!contains(old) || requested >= 64) return std::nullopt;
        if (requested == old.ports) return old;
        auto& candidates = variants_[size_t(old.family)][requested];
        if (candidates.empty()) return std::nullopt;
        // Native inventory order is irrelevant. Keep the old handedness first
        // (a reflected matrix renders inside out), then prefer the old
        // orientation, the old definition, allowlist order and native token.
        const bool old_reflected = is_reflected(old.orientation);
        auto score = [&](const Variant& variant) {
            return std::array<uint64_t, 5>{is_reflected(variant.orientation) != old_reflected,
                variant.orientation != old.orientation, variant.id != old.id,
                uint64_t(eligibility(variant.id) - allowed.data()), variant.orientation};
        };
        return *std::min_element(candidates.begin(), candidates.end(), [&](auto& a, auto& b) { return score(a) < score(b); });
    }
};
}

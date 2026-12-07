#pragma once
#include "pipe_catalog.h"
#include <compare>
#include <limits>
#include <map>
#include <set>
#include <span>

namespace smart_piping {
struct Cell {
    uint64_t body = 0; // native body identity, never a world-space approximation
    int32_t x = 0, y = 0, z = 0;
    auto operator<=>(const Cell&) const = default;
};
struct Part {
    Cell cell;
    uint64_t identity = 0;
    Variant variant;
    bool operator==(const Part&) const = default;
};
struct Replacement { Part before; Variant after; };
enum class SkipReason { no_exact_variant, invalid_neighbor };
struct Skipped { Cell cell; SkipReason reason; };
struct Plan {
    bool valid = true;
    size_t lookups = 0;
    std::vector<Replacement> replacements;
    std::vector<Skipped> skipped;
};
inline std::optional<Cell> adjacent(Cell cell, unsigned direction) {
    auto* axis = direction < 2 ? &cell.x : direction < 4 ? &cell.y : &cell.z;
    if (direction >= 6 || (!(direction & 1) && *axis == std::numeric_limits<int32_t>::max()) ||
        ((direction & 1) && *axis == std::numeric_limits<int32_t>::min())) return std::nullopt;
    *axis += direction & 1 ? -1 : 1;
    return cell;
}

// Lookup returns the occupant in this exact body/cell. The caller supplies
// successful creations from one supported native placement action only.
// This is a preview/planning operation: no component state or paint is copied.
template<class Lookup>
Plan plan(const Catalog& catalog, std::span<const Part> placed, Lookup lookup, bool enabled = true, bool bypass = false) {
    Plan result;
    if (!enabled || bypass || placed.empty()) return result;
    std::map<Cell, Part> batch;
    for (auto& part : placed) {
        if (!part.cell.body || !part.identity || !catalog.contains(part.variant)) { result.valid = false; return result; }
        auto [it, inserted] = batch.emplace(part.cell, part);
        if (!inserted && it->second != part) { result.valid = false; return result; }
    }
    // Build the bounded request set before reading any neighbors. Repeated
    // requests from symmetry copies are combined without repeated lookup.
    std::map<Cell, Ports> requests;
    for (auto& [cell, part] : batch)
        for (unsigned direction = 0; direction < 6; ++direction) {
            if (!(part.variant.ports & bit(direction))) continue;
            auto neighbor = adjacent(cell, direction);
            if (neighbor && !batch.contains(*neighbor)) requests[*neighbor] |= bit(opposite(direction));
        }
    for (auto& [cell, requested] : requests) {
        ++result.lookups;
        std::optional<Part> old = lookup(cell);
        if (!old) continue;
        // Pumps, valves and every non-allowlisted component are ignored.
        if (!eligibility(old->variant.id)) continue;
        if (old->cell != cell || !old->identity || !catalog.contains(old->variant)) {
            result.skipped.push_back({cell, SkipReason::invalid_neighbor}); continue;
        }
        const Ports wanted = old->variant.ports | requested;
        if (wanted == old->variant.ports) continue;
        auto next = catalog.exact(old->variant, wanted);
        if (!next) { result.skipped.push_back({cell, SkipReason::no_exact_variant}); continue; }
        result.replacements.push_back({*old, *next});
    }
    return result;
}
}

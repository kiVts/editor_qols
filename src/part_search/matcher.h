#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace part_search {

// What a search field takes: the game's own choice has no point, minus or bracket. (The game compares single bytes, so
// letters outside of ASCII can't be let in.)
constexpr const char* kLetters = " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~";
constexpr size_t kMaxQuery = 64; // bytes of the typed text that are searched for

// The typed text as it is searched for: lower case (ASCII), spaces at either end dropped, runs of spaces (and tabs)
// one space, at most kMaxQuery bytes. Empty: no search.
std::string fold(std::string_view typed);
// Whether `text` contains `folded` (a fold() result), ignoring ASCII case and treating runs of spaces as one. An empty
// `folded` matches nothing.
bool contains(std::string_view text, std::string_view folded);

// One logic node on one part (a definition's node record is shared by every part of that definition).
struct NodeKey {
    uintptr_t part = 0, record = 0;
    bool operator==(const NodeKey&) const = default;
};
struct NodeKeyHash {
    size_t operator()(const NodeKey& k) const {
        return std::hash<uintptr_t>{}(k.part) ^ (std::hash<uintptr_t>{}(k.record) * 0x9e3779b97f4a7c15ull);
    }
};

// What one search found. Filled part by part (each part once, in walk order).
class Result {
public:
    // A part with its matches: `named` its own name, part type name or microcontroller name; `records` its matching
    // logic node records. A part with neither isn't kept.
    void add(uintptr_t part, bool named, const std::vector<uintptr_t>& records);
    bool node(uintptr_t part, uintptr_t record) const { return nodes_.count({part, record}) != 0; }
    bool named(uintptr_t part) const { return named_.count(part) != 0; }
    const std::vector<uintptr_t>& parts() const { return parts_; } // every part with a match, for X-ray
    size_t node_count() const { return nodes_.size(); }
    size_t named_count() const { return named_.size(); }
    bool empty() const { return parts_.empty(); }
    bool operator==(const Result& o) const { return parts_ == o.parts_ && named_ == o.named_ && nodes_ == o.nodes_; }

private:
    std::vector<uintptr_t> parts_;
    std::unordered_set<uintptr_t> named_;
    std::unordered_set<NodeKey, NodeKeyHash> nodes_;
};

// The count line under the field: "No matches", "1 part", "4 parts (2 logic nodes)".
std::string summary(const Result& result);

} // namespace part_search

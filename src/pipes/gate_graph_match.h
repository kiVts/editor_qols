#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace pipes_graph {
struct Span { uint16_t off, len; };
// kind 0 rel32 / 1 rel8 branch or call, 2 lea of a code address: a = target node, b = offset in it;
// kind 3 data: a = bytes, b = low 32 bits of their FNV-1a
struct Edge { uint16_t field; uint8_t len, kind; uint16_t a; uint32_t b; };
struct Node {
    uint32_t size, span_begin, edge_begin;
    uint16_t span_count, edge_count;
    uint64_t hash, after_jump, head, lead; // masked FNV-1a of all, of all from +5; the first 8 masked bytes; masked
                                           // FNV-1a of bytes 5..63 (or to the end)
};
inline constexpr uint32_t kLeadEnd = 64;
struct Root { const char* name; uint32_t node; };
struct Graph {
    uint32_t build;
    const Node* nodes;
    size_t node_count;
    const Span* spans;
    const Edge* edges;
    const Root* roots;
    size_t root_count;
};
enum : uint8_t { kRel32 = 0, kRel8 = 1, kCodeLea = 2, kData = 3 };

// The image as mapped: base, size, and its .text range (rvas).
struct Image { const uint8_t* base; size_t size; uint32_t text_begin, text_end; };

inline uint64_t masked_fnv(const uint8_t* p, size_t n, const Span* spans, size_t count, size_t from) {
    uint64_t h = 14695981039346656037ull;
    size_t s = 0;
    for (size_t i = from; i < n; ++i) {
        while (s < count && size_t(spans[s].off) + spans[s].len <= i) ++s;
        uint8_t b = p[i];
        for (size_t k = s; k < count && spans[k].off <= i; ++k)
            if (i < size_t(spans[k].off) + spans[k].len) { b = 0; break; }
        h = (h ^ b) * 1099511628211ull;
    }
    return h;
}
inline uint64_t fnv(const uint8_t* p, size_t n) {
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

// How a node's start is found on the live code.
enum class Start : uint8_t { none, same, jump, returns_true };

class Matcher {
public:
    Matcher(const Graph& g, const Image& img) : g_(g), img_(img), place_(g.node_count, 0), start_(g.node_count, Start::none) {}

    // A node's code at rva: as audited (masked), or a 5-byte jump (another mod's detour) then the rest as audited, or,
    // where allowed, mov al,1 / ret then the rest (swQolSuite's always-supported patch on the placement support check).
    Start node_at(uint32_t i, uint32_t rva, bool allow_returns_true) const {
        const Node& n = g_.nodes[i];
        if (rva < img_.text_begin || rva >= img_.text_end || n.size > img_.text_end - rva) return Start::none;
        const uint8_t* p = img_.base + rva;
        const Span* sp = g_.spans + n.span_begin;
        if (masked_fnv(p, n.size, sp, n.span_count, 0) == n.hash) return Start::same;
        if (n.size <= 5 || masked_fnv(p, n.size, sp, n.span_count, 5) != n.after_jump) return Start::none;
        if (p[0] == 0xE9) return Start::jump;
        if (allow_returns_true && p[0] == 0xB0 && p[1] == 0x01 && p[2] == 0xC3 &&
            masked_byte(i, p, 3) == uint8_t(n.head >> 24) && masked_byte(i, p, 4) == uint8_t(n.head >> 32))
            return Start::returns_true;
        return Start::none;
    }

    // Places node i at rva and everything it reaches; false (and nothing placed) on the first difference.
    bool walk(uint32_t root, uint32_t rva, bool allow_returns_true) {
        std::vector<uint32_t> added;
        std::vector<std::pair<uint32_t, uint32_t>> stack{{root, rva}};
        bool ok = true;
        while (ok && !stack.empty()) {
            auto [i, at] = stack.back();
            stack.pop_back();
            if (place_[i]) { ok = place_[i] == at; continue; }
            const Start s = node_at(i, at, allow_returns_true && i == root);
            if (s == Start::none) { ok = false; break; }
            place_[i] = at;
            start_[i] = s;
            added.push_back(i);
            const Node& n = g_.nodes[i];
            for (uint32_t e = 0; e < n.edge_count && ok; ++e) {
                const Edge& x = g_.edges[n.edge_begin + e];
                if (s != Start::same && x.field < 5) continue; // overwritten by the jump / patch
                const uint8_t* f = img_.base + at + x.field;
                const int64_t rel = x.kind == kRel8 ? int64_t(int8_t(f[0])) : int64_t(int32_t(load32(f)));
                const int64_t t = int64_t(at) + x.field + x.len + rel;
                if (x.kind == kData) {
                    ok = t > 0 && uint64_t(t) + x.a <= img_.size && uint32_t(fnv(img_.base + t, x.a)) == x.b;
                    continue;
                }
                const int64_t start = t - int64_t(x.b);
                if (start <= 0 || start >= int64_t(img_.size) || x.a >= g_.node_count) { ok = false; break; }
                stack.push_back({x.a, uint32_t(start)});
            }
        }
        if (!ok) for (auto i : added) { place_[i] = 0; start_[i] = Start::none; }
        return ok;
    }

    // Finds every root: unique where `unique(name)`, else the first place that holds. found: the rva per root;
    // returns the root that failed first (nullptr when all hold).
    template<class Unique>
    const char* match(Unique unique, std::vector<uint32_t>& found) {
        found.assign(g_.root_count, 0);
        for (size_t r = 0; r < g_.root_count; ++r) {
            const Root& root = g_.roots[r];
            const bool attach = std::strcmp(root.name, "attach") == 0;
            if (place_[root.node]) { found[r] = place_[root.node]; continue; } // reached from a root before
            const Node& n = g_.nodes[root.node];
            const auto saved_place = place_;
            const auto saved_start = start_;
            std::vector<uint32_t> kept_place;
            std::vector<Start> kept_start;
            uint32_t hits = 0;
            for (uint32_t at = (img_.text_begin + 15) & ~15u; at + n.size <= img_.text_end; at += 16) {
                if (!lead_matches(root.node, at) || node_at(root.node, at, attach) == Start::none) continue;
                place_ = saved_place;
                start_ = saved_start;
                if (!walk(root.node, at, attach)) continue;
                if (++hits == 1) { found[r] = at; kept_place = place_; kept_start = start_; }
                if (!unique(root.name)) break;
                if (hits > 1) return root.name; // two places: which one the game uses is unknown
            }
            if (!hits) return root.name;
            place_ = std::move(kept_place);
            start_ = std::move(kept_start);
        }
        return nullptr;
    }
    Start start_of(uint32_t node) const { return start_[node]; }
    uint32_t place_of(uint32_t node) const { return place_[node]; }

private:
    static uint32_t load32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
    uint8_t masked_byte(uint32_t i, const uint8_t* p, uint32_t k) const {
        const Node& n = g_.nodes[i];
        for (uint32_t s = 0; s < n.span_count; ++s) {
            const Span& x = g_.spans[n.span_begin + s];
            if (x.off <= k && k < uint32_t(x.off) + x.len) return 0;
        }
        return p[k];
    }
    // bytes 5..63 as the audit has them, masked (a detour or patch may own 0..4): the cheap test before the whole code
    bool lead_matches(uint32_t i, uint32_t at) const {
        const Node& n = g_.nodes[i];
        const uint8_t* p = img_.base + at;
        for (uint32_t k = 5; k < 8 && k < n.size; ++k)
            if (masked_byte(i, p, k) != uint8_t(n.head >> (8 * k))) return false;
        const uint32_t end = n.size < kLeadEnd ? n.size : kLeadEnd;
        return masked_fnv(p, end, g_.spans + n.span_begin, n.span_count, 5) == n.lead;
    }

    const Graph& g_;
    Image img_;
    std::vector<uint32_t> place_;
    std::vector<Start> start_;
};
} // namespace pipes_graph

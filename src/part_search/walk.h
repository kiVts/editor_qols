#pragma once
#include "matcher.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace part_search {

using Ptr = uintptr_t;

struct Offsets {
    size_t body_parts = 0;  // body -> its parts ring
    size_t definition = 0;  // part -> definition
    size_t def_nodes = 0;   // definition -> logic node records ring
    size_t def_name = 0;    // definition -> name string
    size_t mc_nodes = 0;    // microcontroller -> its logic node records ring (what the logic view draws)
    size_t mc_name = 0;     // microcontroller -> its name string
    size_t custom_name = 0; // part -> its own name string (parts whose class has one)
};

enum Kind : uint8_t {
    kind_plain = 0,      // definition name and nodes
    kind_custom = 1,     // plus its own name
    kind_mc = 2,         // a microcontroller: its own name and nodes (plus its own custom name with kind_custom)
    kind_skip = 4,       // not a part this walk understands: nothing read
};

constexpr size_t kRecordSize = 0x40;
constexpr uint32_t kMaxRing = 1u << 22, kMaxBodies = 4096, kMaxNodes = 4096, kMaxName = 256;

struct Ring { Ptr data; uint32_t capacity, head, count; };
struct GameString { Ptr data; uint32_t length, capacity; };

inline uint64_t mix(uint64_t h, uint64_t v) { return h ^ (v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2)); }

// Memory: bool read(void* out, Ptr from, size_t size) (false: unreadable) and uint8_t kind(Ptr part).
template <class Memory> class Walk {
public:
    Walk(Memory& memory, const Offsets& offsets) : m_(memory), o_(offsets) {}

    template <class T> bool rd(Ptr at, T& out) { return at && m_.read(&out, at, sizeof(T)); }
    bool ring(Ptr at, Ring& r, uint32_t limit = kMaxRing) {
        return rd(at, r) && r.count <= r.capacity && r.capacity <= limit && (r.count == 0 || r.data);
    }
    Ptr element(const Ring& r, uint32_t i, size_t size) { return r.data + (uint64_t(r.head) + i) % r.capacity * size; }
    Ptr pointer(const Ring& r, uint32_t i) {
        Ptr p = 0;
        return rd(element(r, i, sizeof(Ptr)), p) ? p : 0;
    }
    // A string's text (at most kMaxName bytes); false when it isn't one.
    bool text(Ptr at, std::string& out) {
        GameString s{};
        out.clear();
        if (!rd(at, s)) return false;
        if (!s.length) return true;
        if (!s.data || s.length >= s.capacity || s.capacity > (1u << 20)) return false;
        out.resize(s.length < kMaxName ? s.length : kMaxName);
        return m_.read(out.data(), s.data, out.size());
    }
    bool matches(Ptr at) {
        std::string t;
        return text(at, t) && contains(t, query_);
    }
    // The matching node records of a ring.
    void nodes(Ptr ring_at, std::vector<Ptr>& out) {
        Ring r{};
        if (!ring(ring_at, r, kMaxNodes)) return;
        for (uint32_t i = 0; i < r.count; ++i)
            if (const Ptr record = element(r, i, kRecordSize); matches(record)) out.push_back(record);
    }

    // The vehicle's shape: its bodies and each body's parts ring (where they are and how many). Cheap; a change means
    // parts were added, removed or rebuilt.
    uint64_t fingerprint(Ptr vehicle) {
        Ring bodies{};
        uint64_t h = mix(0x50415254, vehicle);
        if (!vehicle || !ring(vehicle, bodies, kMaxBodies)) return h;
        h = mix(mix(mix(h, bodies.data), bodies.count), bodies.head);
        for (uint32_t b = 0; b < bodies.count; ++b) {
            const Ptr body = pointer(bodies, b);
            Ring parts{};
            h = mix(h, body);
            if (body && ring(body + o_.body_parts, parts)) h = mix(mix(mix(h, parts.data), parts.count), parts.head);
        }
        return h;
    }

    // Starts over for `vehicle` and the folded text `query`.
    void begin(Ptr vehicle, std::string query) {
        query_ = std::move(query);
        result_ = {};
        definitions_.clear();
        bodies_.clear();
        body_ = 0, part_ = 0;
        done_ = query_.empty();
        Ring r{};
        if (done_ || !vehicle || !ring(vehicle, r, kMaxBodies)) { done_ = true; return; }
        for (uint32_t b = 0; b < r.count; ++b)
            if (const Ptr body = pointer(r, b)) bodies_.push_back(body);
    }
    // Looks at up to `budget` parts; true once the whole vehicle has been looked at (result() is then complete).
    bool step(size_t budget) {
        while (!done_ && budget) {
            if (body_ >= bodies_.size()) { done_ = true; break; }
            Ring parts{};
            if (!ring(bodies_[body_] + o_.body_parts, parts) || part_ >= parts.count) {
                ++body_, part_ = 0;
                continue;
            }
            for (; part_ < parts.count && budget; ++part_, --budget)
                look(pointer(parts, part_));
        }
        return done_;
    }
    bool done() const { return done_; }
    const Result& result() const { return result_; }
    Result take() { return std::move(result_); }

private:
    struct Definition { bool named = false; std::vector<Ptr> records; };

    const Definition& definition(Ptr def) {
        auto [it, fresh] = definitions_.try_emplace(def);
        if (fresh) {
            it->second.named = matches(def + o_.def_name);
            nodes(def + o_.def_nodes, it->second.records);
        }
        return it->second;
    }
    void look(Ptr part) {
        if (!part) return;
        const uint8_t kind = m_.kind(part);
        if (kind & kind_skip) return;
        bool named = (kind & kind_custom) && o_.custom_name && matches(part + o_.custom_name);
        std::vector<Ptr> records;
        if (kind & kind_mc) {
            named = named || matches(part + o_.mc_name);
            nodes(part + o_.mc_nodes, records);
        }
        Ptr def = 0;
        if (rd(part + o_.definition, def) && def) {
            const Definition& d = definition(def);
            named = named || d.named;
            if (!(kind & kind_mc)) records = d.records; // a microcontroller draws its own nodes, not its definition's
        }
        result_.add(part, named, records);
    }

    Memory& m_;
    Offsets o_;
    std::string query_;
    Result result_;
    std::unordered_map<Ptr, Definition> definitions_;
    std::vector<Ptr> bodies_;
    size_t body_ = 0;
    uint32_t part_ = 0;
    bool done_ = true;
};

} // namespace part_search

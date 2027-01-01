#pragma once
#include "box_logic.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace view_box {

using Ptr = uintptr_t;
constexpr uint32_t kMaxBodies = 4096, kMaxParts = 1u << 22;

struct WalkRing { Ptr data; uint32_t capacity, head, count; };

inline uint64_t mix(uint64_t h, uint64_t v) { return h ^ (v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2)); }

// Memory: bool read(void* out, Ptr from, size_t size); bool inside(Ptr part, const Box&) (the game's test, false when
// it can't be asked); void partners(Ptr part, Ptr out[2]) (the linked parts, 0 for none).
template <class Memory> class InsideWalk {
public:
    InsideWalk(Memory& memory, size_t body_parts) : m_(memory), body_parts_(body_parts) {}

    template <class T> bool rd(Ptr at, T& out) { return at && m_.read(&out, at, sizeof(T)); }
    bool ring(Ptr at, WalkRing& r, uint32_t limit) {
        return rd(at, r) && r.count <= r.capacity && r.capacity <= limit && (r.count == 0 || r.data);
    }
    Ptr pointer(const WalkRing& r, uint32_t i) {
        Ptr p = 0;
        return rd(r.data + (uint64_t(r.head) + i) % r.capacity * sizeof(Ptr), p) ? p : 0;
    }

    // The vehicle's shape (its bodies and each body's parts ring): a change means parts were added, removed or rebuilt.
    uint64_t fingerprint(Ptr vehicle) {
        WalkRing bodies{};
        uint64_t h = mix(0x56424f58, vehicle);
        if (!vehicle || !ring(vehicle, bodies, kMaxBodies)) return h;
        h = mix(mix(mix(h, bodies.data), bodies.count), bodies.head);
        for (uint32_t b = 0; b < bodies.count; ++b) {
            const Ptr body = pointer(bodies, b);
            WalkRing parts{};
            h = mix(h, body);
            if (body && ring(body + body_parts_, parts, kMaxParts)) h = mix(mix(mix(h, parts.data), parts.count), parts.head);
        }
        return h;
    }

    enum class Step { working, done, stale };

    // Starts a walk of `vehicle` for `box`; false when the vehicle can't be read now. With `remembered`, a part already
    // answered for this box keeps its answer (only new parts are asked): after an edit the walk is redone at once, and
    // only the part placed is new. Without it every part is asked again (the answers are kept for the next edit).
    bool begin(Ptr vehicle, const Box& box, bool remembered = false) {
        if (!remembered || !(box == known_box_) || known_.size() > kMaxParts) {
            known_.clear();
            known_box_ = box;
        }
        use_known_ = remembered;
        found_.clear();
        bodies_.clear();
        body_ = 0, part_ = 0;
        vehicle_ = vehicle, box_ = box, walking_ = false;
        WalkRing bodies{};
        if (!vehicle || !ring(vehicle, bodies, kMaxBodies)) return false;
        shape_ = fingerprint(vehicle);
        for (uint32_t b = 0; b < bodies.count; ++b)
            if (const Ptr body = pointer(bodies, b)) bodies_.push_back(body);
        walking_ = true;
        return true;
    }
    // Looks at up to `budget` parts. done: result() is every part wholly inside, sorted, no duplicates.
    Step step(size_t budget) {
        if (!walking_) return Step::stale;
        if (fingerprint(vehicle_) != shape_) { walking_ = false; return Step::stale; }
        while (body_ < bodies_.size()) {
            WalkRing parts{};
            if (!ring(bodies_[body_] + body_parts_, parts, kMaxParts) || part_ >= parts.count) {
                ++body_, part_ = 0;
                continue;
            }
            if (!budget) break;
            for (; part_ < parts.count && budget; ++part_, --budget) {
                const Ptr part = pointer(parts, part_);
                if (part && counts(part, box_)) found_.push_back(part);
            }
        }
        if (body_ < bodies_.size()) return Step::working;
        walking_ = false;
        std::sort(found_.begin(), found_.end());
        found_.erase(std::unique(found_.begin(), found_.end()), found_.end());
        return Step::done;
    }
    bool walking() const { return walking_; }
    const Box& box() const { return box_; }
    uint64_t shape() const { return shape_; }
    std::vector<Ptr> take() { return std::move(found_); }

    // The whole walk at once (tests). false when the vehicle couldn't be read (out then empty).
    bool inside(Ptr vehicle, const Box& box, std::vector<Ptr>& out) {
        out.clear();
        if (!begin(vehicle, box)) return false;
        if (step(~size_t(0)) != Step::done) return false;
        out = take();
        return true;
    }

private:
    bool counts(Ptr part, const Box& box) {
        if (use_known_) {
            const auto it = known_.find(part);
            if (it != known_.end()) return it->second;
        }
        bool in = m_.inside(part, box);
        if (in) {
            Ptr linked[2] = {0, 0};
            m_.partners(part, linked);
            for (Ptr p : linked)
                if (p && p != part && !m_.inside(p, box)) in = false;
        }
        known_[part] = in;
        return in;
    }

    Memory& m_;
    size_t body_parts_;
    Ptr vehicle_ = 0;
    Box box_;
    uint64_t shape_ = 0;
    std::vector<Ptr> bodies_, found_;
    std::unordered_map<Ptr, bool> known_; // answers for known_box_
    Box known_box_;
    bool use_known_ = false;
    size_t body_ = 0;
    uint32_t part_ = 0;
    bool walking_ = false;
};

// Takes the records of a ring ({data, capacity, head, count} of `record`-byte records) that `keep(record bytes)` refuses
// out of it; the rest keep their order and the count is written to match. Memory: read as above, plus
// bool write(Ptr to, const void* from, size_t size). Returns the records left, or -1 when the ring can't be read or
// written: then the count is cut to the records already checked and kept (fail toward keeping nothing unchecked).
// Records up to kMaxRecord bytes (no allocation: the raycast hook runs inside game frames).
constexpr size_t kMaxRecord = 0x400;
template <class Memory, class Keep> int64_t compact_ring(Memory& m, Ptr ring_at, size_t record, Keep keep) {
    WalkRing r{};
    if (!ring_at || record == 0 || record > kMaxRecord || !m.read(&r, ring_at, sizeof r)) return -1;
    if (r.count == 0) return 0;
    if (r.count > r.capacity || r.capacity > (1u << 20) || !r.data) return -1;
    std::array<uint8_t, kMaxRecord> buffer{};
    uint32_t kept = 0;
    auto fail = [&] {
        m.write(ring_at + offsetof(WalkRing, count), &kept, sizeof kept);
        return int64_t(-1);
    };
    for (uint32_t i = 0; i < r.count; ++i) {
        const Ptr from = r.data + (uint64_t(r.head) + i) % r.capacity * record;
        if (!m.read(buffer.data(), from, record)) return fail();
        if (!keep(buffer.data())) continue;
        if (kept != i && !m.write(r.data + (uint64_t(r.head) + kept) % r.capacity * record, buffer.data(), record))
            return fail();
        ++kept;
    }
    if (kept != r.count && !m.write(ring_at + offsetof(WalkRing, count), &kept, sizeof kept)) return -1;
    return kept;
}

// The parts of a raycast's hit ring (`record`-byte hits, the part hit at `part_at`) that aren't in `keep` (sorted): the
// hidden parts the ray passed through, in the ring's order (nearest first), at most `max`, no duplicates. Reads only.
template <class Memory>
void hidden_hits(Memory& m, Ptr ring_at, size_t record, size_t part_at, const std::vector<Ptr>& keep,
                 std::vector<Ptr>& out, size_t max) {
    out.clear();
    WalkRing r{};
    if (!ring_at || record == 0 || record > kMaxRecord || part_at + sizeof(Ptr) > record || !m.read(&r, ring_at, sizeof r))
        return;
    if (r.count == 0 || r.count > r.capacity || r.capacity > (1u << 20) || !r.data) return;
    for (uint32_t i = 0; i < r.count && out.size() < max; ++i) {
        Ptr part = 0;
        if (!m.read(&part, r.data + (uint64_t(r.head) + i) % r.capacity * record + part_at, sizeof part)) return;
        if (part && !std::binary_search(keep.begin(), keep.end(), part) &&
            std::find(out.begin(), out.end(), part) == out.end())
            out.push_back(part);
    }
}

// A raycast's hit ring (`record`-byte hits, the part hit at `part_at`): the hits on parts not in `keep` (sorted) are
// taken out, the rest keep their order. compact_ring's result.
template <class Memory>
int64_t drop_hits(Memory& m, Ptr ring_at, size_t record, size_t part_at, const std::vector<Ptr>& keep) {
    if (part_at + sizeof(Ptr) > record) return -1;
    return compact_ring(m, ring_at, record, [&](const uint8_t* rec) {
        Ptr part = 0;
        std::memcpy(&part, rec + part_at, sizeof part);
        return std::binary_search(keep.begin(), keep.end(), part);
    });
}

// The editor's placements (what the ghost shows and a release places: `record`-byte entries, the part's voxel int[3] at
// `voxel_at`): the ones whose voxel is outside the box are taken out (the space outside the box isn't there), the rest
// keep their order. compact_ring's result; on -1 the caller empties the ring (nothing placed unchecked).
template <class Memory>
int64_t keep_placements_inside(Memory& m, Ptr ring_at, size_t record, size_t voxel_at, const Box& box) {
    if (voxel_at + 12 > record) return -1;
    return compact_ring(m, ring_at, record, [&](const uint8_t* rec) {
        int32_t v[3];
        std::memcpy(v, rec + voxel_at, sizeof v);
        return voxel_inside(box, v);
    });
}
// The placements without a body (pointer at `body_at`) are taken out: the game builds such a line when the mouse button
// went down beside the vehicle before any press on it, and then reads the missing body. compact_ring's result.
template <class Memory> int64_t drop_bodyless(Memory& m, Ptr ring_at, size_t record, size_t body_at) {
    if (body_at + sizeof(Ptr) > record) return -1;
    return compact_ring(m, ring_at, record, [&](const uint8_t* rec) {
        Ptr body = 0;
        std::memcpy(&body, rec + body_at, sizeof body);
        return body != 0;
    });
}
// Placing without the placements ring: a part goes into the voxel in front of the face the first hit is on (the record's
// second voxel, int[3] at `adjacent_at`). When that voxel is outside the box every hit is taken out (count 0). Returns
// the hits left (0 or the count), -1 when the ring can't be read or written.
template <class Memory>
int64_t keep_placement_inside(Memory& m, Ptr ring_at, size_t record, size_t adjacent_at, const Box& box) {
    WalkRing r{};
    if (!ring_at || record == 0 || record > kMaxRecord || adjacent_at + 12 > record || !m.read(&r, ring_at, sizeof r))
        return -1;
    if (r.count == 0) return 0;
    if (r.count > r.capacity || r.capacity > (1u << 20) || !r.data) return -1;
    int32_t v[3] = {};
    const Ptr first = r.data + uint64_t(r.head) % r.capacity * record;
    const bool readable = m.read(v, first + adjacent_at, sizeof v);
    if (readable && voxel_inside(box, v)) return r.count;
    const uint32_t none = 0;
    if (!m.write(ring_at + offsetof(WalkRing, count), &none, sizeof none)) return -1;
    return readable ? 0 : -1;
}

// Empties a ring (count 0); false when it can't be written.
template <class Memory> bool clear_ring(Memory& m, Ptr ring_at) {
    const uint32_t none = 0;
    return ring_at && m.write(ring_at + offsetof(WalkRing, count), &none, sizeof none);
}

} // namespace view_box

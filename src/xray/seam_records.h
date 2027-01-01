#pragma once
#include "seam_capture.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace xray::seams {

// A record of X-ray's (its memory X-ray's, its resources the game's resource manager's) and the resource context its
// resources were made in.
struct Private {
    Ptr record = 0, context = 0;
};
struct RecordLayout {
    int32_t slots[kStreams] = {0x00, 0x10, 0x20}; // a mesh record's geometry resource slots
    int32_t record_size = 0x60, submesh_size = 0x90;
};

// Game: Ptr allocate(size_t size) (zeroed, 16-byte aligned; 0 when out of memory), void free(Ptr), void upload(Ptr
// record, Ptr context, Ptr submesh) (the game's upload: makes a slot's resource when the slot is empty, then fills
// it), void release_slot(Ptr context, Ptr slot) (a destroy event for the slot's resource, the slot cleared; nothing
// for an empty slot), bool read(void*, Ptr, size_t).
//
// A store uploaded into a new record; `made` gets each slot's resource (0: none). {0, 0} when out of memory.
template <class Game>
Private make(Game& g, Ptr context, const Store& store, const Layout& l, const RecordLayout& r, Ptr (&made)[kStreams]) {
    for (Ptr& m : made) m = 0;
    const Private p{g.allocate(size_t(r.record_size)), context};
    if (!p.record) return {};
    alignas(16) uint8_t fake[0x100];
    if (size_t(r.submesh_size) > sizeof fake) {
        g.free(p.record);
        return {};
    }
    fake_submesh(store, l, fake, size_t(r.submesh_size));
    g.upload(p.record, context, reinterpret_cast<Ptr>(fake));
    for (int s = 0; s < kStreams; ++s) g.read(&made[s], p.record + Ptr(r.slots[s]), sizeof(Ptr));
    return p;
}

// Its resources back to the resource manager, slot by slot, then its memory.
template <class Game> void destroy(Game& g, const Private& p, const RecordLayout& r) {
    if (!p.record) return;
    for (int s = 0; s < kStreams; ++s) g.release_slot(p.context, p.record + Ptr(r.slots[s]));
    g.free(p.record);
}

// The records, by the game record's stream 0 resource. Not locked: the caller's lock.
class Records {
public:
    // false: there is one for that resource already, or out of memory (the caller destroys `p`).
    bool attach(Ptr resource0, const Private& p) {
        try {
            return map_.emplace(resource0, p).second;
        } catch (...) {
            return false;
        }
    }
    // The resource's record, taken out (the caller destroys it); false when it has none.
    bool take(Ptr resource0, Private& out) {
        const auto it = map_.find(resource0);
        if (it == map_.end()) return false;
        out = it->second;
        map_.erase(it);
        return true;
    }
    bool has(Ptr resource0) const { return map_.count(resource0) != 0; }
    size_t size() const { return map_.size(); }

private:
    std::unordered_map<Ptr, Private> map_;
};

// Which geometry resources X-ray may have a record for, without a lock: a counter per hash bucket, raised when a
// resource is recorded and lowered when its record goes (both under the caller's lock). A zero bucket means certainly
// not recorded, so the hooks pass any game upload or release of other geometry (gameplay vehicles, the damage
// overlay) straight on; a non-zero one (recorded, or a neighbour in the bucket) takes the lock and looks.
class AddressFilter {
public:
    void add(Ptr p) { counts_[slot(p)].fetch_add(1, std::memory_order_relaxed); }
    void remove(Ptr p) { counts_[slot(p)].fetch_sub(1, std::memory_order_relaxed); }
    bool maybe(Ptr p) const { return p && counts_[slot(p)].load(std::memory_order_relaxed) != 0; }
    void clear() {
        for (auto& c : counts_) c.store(0, std::memory_order_relaxed);
    }

private:
    static constexpr size_t kSlots = 4096;
    static size_t slot(Ptr p) { return size_t((p >> 4) * 0x9e3779b97f4a7c15ull >> 52) % kSlots; }
    std::atomic<uint32_t> counts_[kSlots] = {};
};

} // namespace xray::seams

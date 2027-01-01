#pragma once
// Part Search in the logic view, kept apart from the game hooks so it can be tested. While a search is active the
// matching nodes go to the game's highlight pass (drawn white, on top, like the hovered node), grown like the hovered
// group; every link of a matching node is drawn white and the node at its other end is highlighted too (what the match
// is wired to); every other node and link fades, further than Logic Focus's hover fade (search_dim). A hovered node keeps the game's own highlight (its links and the nodes linked to it); while a link is
// being dragged the matches stay in their own colour (the game's drag cues stay), unfaded, and the rest fades.
#include <cstddef>
#include <cstdint>
#include <unordered_set>

namespace logic_focus::search {

struct Voxel {
    int32_t x = 0, y = 0, z = 0;
    bool operator==(const Voxel&) const = default;
};
struct VoxelHash {
    size_t operator()(const Voxel& v) const noexcept {
        uint64_t h = uint32_t(v.x) * 0x9e3779b97f4a7c15ull;
        h ^= uint32_t(v.y) + 0x632be59bd9b4e019ull + (h << 6) + (h >> 2);
        h ^= uint32_t(v.z) + 0x85ebca6b2c9a3e5full + (h << 6) + (h >> 2);
        return size_t(h);
    }
};

// The voxels of the matching nodes, for the links (and, in a second set, those of hidden parts' nodes). A frame draws the links before the nodes, so a link uses the
// voxels the previous frame's node pass collected: the first link after a node pass publishes them. A new search
// result (version) drops both sets, so no link is lit by an old result (it is lit one frame late instead).
class MatchedVoxels {
public:
    void node(uint64_t version, const Voxel& v, bool matched) {
        sync(version);
        if (!in_nodes_) { // a node pass starts: the ends the links just before it lit
            ends_.swap(ends_building_);
            ends_building_.clear();
        }
        in_nodes_ = true;
        if (!matched) return;
        if (building_.size() >= kMax) building_.clear(); // a view without links never publishes: keep it bounded
        building_.insert(v);
    }
    void link_pass(uint64_t version) {
        sync(version);
        if (!in_nodes_) return;
        ready_.swap(building_);
        building_.clear();
        in_nodes_ = false;
    }
    bool link(const Voxel& from, const Voxel& to) const { return ready_.count(from) && ready_.count(to); }
    bool touches(const Voxel& from, const Voxel& to) const { return ready_.count(from) || ready_.count(to); }
    // A link of a matching node: lit, and both its ends lit in the node pass that follows (the frame's links come
    // before its nodes).
    bool lit_link(const Voxel& from, const Voxel& to) {
        if (!touches(from, to)) return false;
        if (ends_building_.size() < kMax) ends_building_.insert(from), ends_building_.insert(to);
        return true;
    }
    // A node at the end of a lit link (asked after node() for it).
    bool lit_end(const Voxel& v) const { return ends_.count(v) != 0; }
    size_t ready_size() const { return ready_.size(); }
    void clear() {
        building_.clear();
        ready_.clear();
        ends_.clear();
        ends_building_.clear();
        in_nodes_ = false;
    }

private:
    static constexpr size_t kMax = 1 << 16;
    void sync(uint64_t version) {
        if (version == version_) return;
        version_ = version;
        clear();
    }
    std::unordered_set<Voxel, VoxelHash> building_, ready_, ends_, ends_building_;
    bool in_nodes_ = false;
    uint64_t version_ = 0;
};

// How a node is drawn.
//   search:   a search with matches is active        matched: this node matches it
//   group:    the game highlights it (the hovered node, the nodes linked to it, the drag start)
//   dragging: a link is being dragged                 hover: Logic Focus's hover fade is due (hovered long enough)
//   focus:    Logic Focus's hover fade is on in its settings
struct NodeLook {
    bool queue = false; // drawn in the game's highlight pass
    bool dim = false;   // faded (only for a node drawn in its own colour)
    bool grow = false;  // grown to the hovered node size
};
inline NodeLook node_look(bool search, bool matched, bool group, bool dragging, bool hover, bool focus) {
    if (!search) return {group, focus && hover, group && hover};
    return {group || (matched && !dragging), !matched, matched || (group && hover)};
}

// How a link drawn in its type colour is drawn (the hovered node's links are the game's, white).
struct LinkLook {
    bool dim = false;
    bool white = false;
};
inline LinkLook link_look(bool search, bool matched, bool hover, bool focus) {
    if (!search) return {focus && hover, false};
    return {!matched, matched};
}

inline Voxel node_voxel(const int32_t origin[3], const int32_t rotation[9], const int32_t position[3]) {
    int32_t out[3];
    for (int i = 0; i < 3; ++i) {
        uint32_t v = uint32_t(origin[i]);
        for (int k = 0; k < 3; ++k) v += uint32_t(position[k]) * uint32_t(rotation[k * 3 + i]);
        out[i] = int32_t(v);
    }
    return {out[0], out[1], out[2]};
}

// The faded opacity while searching: well out of the way (15%), or Logic Focus's own when that is fainter still.
constexpr float kSearchDim = 0.15f;
inline float search_dim(float focus_dim) { return focus_dim < kSearchDim ? focus_dim : kSearchDim; }

} // namespace logic_focus::search

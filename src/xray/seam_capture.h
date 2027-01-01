#pragma once
#include "xray_logic.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace xray::seams {
using Ptr = uintptr_t;
using logic::kStreams;
using logic::Span;

struct Layout {
    int32_t vertices[kStreams] = {0x00, 0x18, 0x30};
    int32_t indices[kStreams] = {0x48, 0x60, 0x78};
    uint32_t vertex_size = 0x1c;
};
struct Counts {
    std::array<uint32_t, kStreams> vertices{}, indices{};
};

// One game submesh's seams: per stream its vertices (as the game wrote them), indices into those, and spans (part,
// neighbour) over the indices.
struct Store {
    std::array<std::vector<uint8_t>, kStreams> vertices;
    std::array<std::vector<uint16_t>, kStreams> indices;
    std::array<std::vector<Span>, kStreams> spans;
    bool empty() const {
        for (const auto& i : indices)
            if (!i.empty()) return false;
        return true;
    }
    uint32_t vertex_count(int s, uint32_t vertex_size) const { return uint32_t(vertices[s].size() / vertex_size); }
};

struct Ring {
    Ptr data = 0;
    uint32_t capacity = 0, head = 0, count = 0;
    Ptr at(uint32_t i, uint32_t stride) const { return data + Ptr((uint64_t(head) + i) % capacity) * stride; }
};

// Mem: bool read(void* out, Ptr from, size_t size), bool write(Ptr to, const void* from, size_t size).
template <class Mem> bool read_ring(Mem& m, Ptr at, Ring& r) {
    if (!m.read(&r.data, at, 8) || !m.read(&r.capacity, at + 8, 4) || !m.read(&r.head, at + 0xc, 4) ||
        !m.read(&r.count, at + 0x10, 4))
        return false;
    return r.count == 0 || (r.data && r.capacity && r.count <= r.capacity);
}
template <class Mem> bool read_counts(Mem& m, Ptr submesh, const Layout& l, Counts& out) {
    for (int s = 0; s < kStreams; ++s)
        if (!m.read(&out.vertices[s], submesh + Ptr(l.vertices[s]) + 0x10, 4) ||
            !m.read(&out.indices[s], submesh + Ptr(l.indices[s]) + 0x10, 4))
            return false;
    return true;
}

// Room for `extra` more, growing geometrically: reserve(size + extra) alone reallocates and copies the whole vector for
// every face (a whole rebuild was quadratic in a chunk's seams).
template <class V> void grow(V& v, size_t extra) {
    const size_t need = v.size() + extra;
    if (need > v.capacity()) v.reserve(std::max(need, v.capacity() * 2));
}

enum class Capture {
    kept,    // copied into the store, the submesh put back
    dropped, // the submesh put back, the face not kept (not whole triangles, an index outside the face's vertices,
             // the store's 16-bit limit, memory): the part stays open there, as without seams
    failed,  // the submesh couldn't be put back (it holds the face)
};

// The face written into `submesh` since `start` (its counts when the cull test answered), for `part` against
// `against` (both tagged).
template <class Mem>
Capture capture(Mem& m, Ptr submesh, const Layout& l, const Counts& start, uintptr_t part, uintptr_t against,
                Store& store) {
    Counts now;
    if (!read_counts(m, submesh, l, now)) return Capture::failed;
    for (int s = 0; s < kStreams; ++s)
        if (now.vertices[s] < start.vertices[s] || now.indices[s] < start.indices[s]) return Capture::failed;
    // The face's copy, reused from face to face (its room stays).
    static thread_local std::array<std::vector<uint8_t>, kStreams> vertices;
    static thread_local std::array<std::vector<uint16_t>, kStreams> indices;
    for (int s = 0; s < kStreams; ++s) vertices[s].clear(), indices[s].clear();
    bool keep = true;
    try {
        for (int s = 0; s < kStreams && keep; ++s) {
            const uint32_t v0 = start.vertices[s], v1 = now.vertices[s], i0 = start.indices[s], i1 = now.indices[s];
            if (v0 == v1 && i0 == i1) continue;
            Ring vr, ir;
            const uint32_t base = store.vertex_count(s, l.vertex_size);
            if ((i1 - i0) % 3 || !read_ring(m, submesh + Ptr(l.vertices[s]), vr) ||
                !read_ring(m, submesh + Ptr(l.indices[s]), ir) || uint64_t(base) + (v1 - v0) > 0xfffe) {
                keep = false;
                break;
            }
            vertices[s].resize(size_t(v1 - v0) * l.vertex_size);
            for (uint32_t k = v0; k < v1 && keep; ++k)
                keep = m.read(vertices[s].data() + size_t(k - v0) * l.vertex_size, vr.at(k, l.vertex_size), l.vertex_size);
            indices[s].resize(i1 - i0);
            for (uint32_t k = i0; k < i1 && keep; ++k) {
                uint16_t index = 0;
                keep = m.read(&index, ir.at(k, 2), 2) && index >= v0 && index < v1; // the face's own vertices only
                indices[s][k - i0] = uint16_t(index - v0 + base);
            }
        }
    } catch (...) {
        keep = false;
    }
    // Back to what the game had before the face, kept or not.
    for (int s = 0; s < kStreams; ++s) {
        if (now.vertices[s] != start.vertices[s] &&
            !m.write(submesh + Ptr(l.vertices[s]) + 0x10, &start.vertices[s], 4))
            return Capture::failed;
        if (now.indices[s] != start.indices[s] && !m.write(submesh + Ptr(l.indices[s]) + 0x10, &start.indices[s], 4))
            return Capture::failed;
    }
    if (!keep) return Capture::dropped;
    try { // room first, so a store is never left half appended
        for (int s = 0; s < kStreams; ++s) {
            grow(store.vertices[s], vertices[s].size());
            grow(store.indices[s], indices[s].size());
            grow(store.spans[s], 1);
        }
    } catch (...) {
        return Capture::dropped;
    }
    for (int s = 0; s < kStreams; ++s) {
        if (indices[s].empty() && vertices[s].empty()) continue;
        const uint32_t first = uint32_t(store.indices[s].size()), count = uint32_t(indices[s].size());
        store.vertices[s].insert(store.vertices[s].end(), vertices[s].begin(), vertices[s].end());
        store.indices[s].insert(store.indices[s].end(), indices[s].begin(), indices[s].end());
        if (!count) continue;
        store.spans[s].push_back({part, first, count, against}); // one span a face: group() sorts faces
    }
    return Capture::kept;
}

// `from` appended to `into` (indices rebased past `into`'s vertices): false (both unchanged) when the result would pass
// the 16-bit limit or memory runs out. For a face that started a submesh the game left empty (never uploaded): it is
// drawn with the submesh before it instead, which has the same body, chunk and matrix.
inline bool merge(Store& into, const Store& from, uint32_t vertex_size) {
    for (int s = 0; s < kStreams; ++s)
        if (uint64_t(into.vertex_count(s, vertex_size)) + from.vertex_count(s, vertex_size) > 0xfffe) return false;
    try {
        for (int s = 0; s < kStreams; ++s) {
            into.vertices[s].reserve(into.vertices[s].size() + from.vertices[s].size());
            into.indices[s].reserve(into.indices[s].size() + from.indices[s].size());
            into.spans[s].reserve(into.spans[s].size() + from.spans[s].size());
        }
    } catch (...) {
        return false;
    }
    for (int s = 0; s < kStreams; ++s) {
        const uint16_t base = uint16_t(into.vertex_count(s, vertex_size));
        const uint32_t first = uint32_t(into.indices[s].size());
        into.vertices[s].insert(into.vertices[s].end(), from.vertices[s].begin(), from.vertices[s].end());
        for (uint16_t i : from.indices[s]) into.indices[s].push_back(uint16_t(i + base));
        for (Span sp : from.spans[s]) {
            sp.first += first;
            into.spans[s].push_back(sp);
        }
    }
    return true;
}

// A seam's draw class: 0 for a seam of a part that isn't a plain block against a plain block (the only seams Hide
// blocks draws), 1 for the rest.
inline int seam_class(const Span& sp) {
    return logic::plain_block(sp.part) || !sp.against || !logic::plain_block(sp.against) ? 1 : 0;
}
struct FaceKey {
    int cls = 1, axis = 3, plane = 0, facing = 0, u = 0, v = 0;
    bool operator<(const FaceKey& o) const {
        if (cls != o.cls) return cls < o.cls;
        if (axis != o.axis) return axis < o.axis;
        if (plane != o.plane) return plane < o.plane;
        if (facing != o.facing) return facing < o.facing;
        if (u != o.u) return u < o.u;
        return v < o.v;
    }
};
inline FaceKey face_key(const Store& store, int s, const Span& sp, uint32_t vertex_size) {
    FaceKey k;
    k.cls = seam_class(sp);
    if (vertex_size < 0x1c || sp.first >= store.indices[s].size()) return k;
    const size_t at = size_t(store.indices[s][sp.first]) * vertex_size;
    if (at + 0x1c > store.vertices[s].size()) return k;
    float pos[3], normal[3];
    std::memcpy(pos, store.vertices[s].data() + at, sizeof pos);
    std::memcpy(normal, store.vertices[s].data() + at + 0x10, sizeof normal);
    int axis = 0;
    for (int a = 1; a < 3; ++a)
        if (std::fabs(normal[a]) > std::fabs(normal[axis])) axis = a;
    auto eighths = [](float m) { return std::isfinite(m) ? int(std::lround(double(m) * 8)) : 0; };
    k.axis = axis;
    k.plane = eighths(pos[axis]);
    k.facing = normal[axis] < 0 ? 0 : 1;
    k.u = eighths(pos[(axis + 1) % 3]);
    k.v = eighths(pos[(axis + 2) % 3]);
    return k;
}
// A store's seams sorted by FaceKey (indices moved with their spans; vertices stay), then neighbouring spans of the
// same part and neighbour merged. Seams in build order put the ones a filter draws among the ones it doesn't, one draw
// per switch (tens of thousands a frame on a big vehicle): sorted, the ones Hide blocks draws are one run, and the
// faces along a View Box cut (all in the box's planes) are a few runs per plane. false (store unchanged) when the
// spans don't cover the indices exactly or memory runs out.
inline bool group(Store& store, uint32_t vertex_size = 0x1c) {
    try {
        for (int s = 0; s < kStreams; ++s) {
            std::vector<Span>& spans = store.spans[s];
            if (spans.size() < 2) continue;
            std::vector<std::pair<FaceKey, uint32_t>> keys;
            keys.reserve(spans.size());
            for (uint32_t i = 0; i < spans.size(); ++i) keys.push_back({face_key(store, s, spans[i], vertex_size), i});
            std::stable_sort(keys.begin(), keys.end(),
                             [](const auto& a, const auto& b) { return a.first < b.first; });
            const std::vector<uint16_t>& from = store.indices[s];
            std::vector<uint16_t> to;
            to.reserve(from.size());
            std::vector<Span> order;
            order.reserve(spans.size());
            for (const auto& key : keys) {
                Span sp = spans[key.second];
                if (uint64_t(sp.first) + sp.count > from.size()) return false;
                const uint32_t first = uint32_t(to.size());
                to.insert(to.end(), from.begin() + sp.first, from.begin() + sp.first + sp.count);
                if (!order.empty() && order.back().part == sp.part && order.back().against == sp.against &&
                    order.back().first + order.back().count == first)
                    order.back().count += sp.count;
                else
                    order.push_back({sp.part, first, sp.count, sp.against});
            }
            if (to.size() != from.size()) return false;
            store.indices[s] = std::move(to);
            spans = std::move(order);
        }
    } catch (...) {
        return false;
    }
    return true;
}

inline void fake_submesh(const Store& store, const Layout& l, uint8_t* out, size_t size) {
    std::memset(out, 0, size);
    auto put = [&](int32_t at, const void* data, uint32_t count) {
        const Ptr p = count ? reinterpret_cast<Ptr>(data) : 0;
        std::memcpy(out + at, &p, 8);
        std::memcpy(out + at + 8, &count, 4);
        std::memcpy(out + at + 0x10, &count, 4);
    };
    for (int s = 0; s < kStreams; ++s) {
        put(l.vertices[s], store.vertices[s].data(), store.vertex_count(s, l.vertex_size));
        put(l.indices[s], store.indices[s].data(), uint32_t(store.indices[s].size()));
    }
}

} // namespace xray::seams

#pragma once
// Logic Focus fades, kept apart from the game hooks so they can be tested.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace logic_focus {

struct FadeConfig {
    float dim = 0.5f;          // opacity of a node or link outside the hovered node's group
    float seconds = 0.15f;     // time to fade between 1 and dim
    uint64_t gap_us = 250000;  // not drawn in its own colour for this long: it was highlighted (or hidden)
};

struct Fade {
    float opacity = 1;
    uint64_t seen_us = 0;
};

// One element drawn in its own colour now. An element that wasn't drawn that way for a while was drawn highlighted
// by the game (or not at all), so it starts from full opacity and fades from there.
inline float step(Fade& f, uint64_t now_us, bool dim, const FadeConfig& c) {
    if (!f.seen_us || now_us < f.seen_us || now_us - f.seen_us > c.gap_us) {
        f.opacity = 1;
    } else {
        const float target = dim ? c.dim : 1.f;
        const float span = std::max(1.f - c.dim, 1e-3f);
        const float move = c.seconds > 0 ? span * float(now_us - f.seen_us) * 1e-6f / c.seconds : 1.f;
        f.opacity = f.opacity < target ? std::min(target, f.opacity + move) : std::max(target, f.opacity - move);
    }
    f.seen_us = now_us;
    return f.opacity;
}

// Node size while hovering: the hovered node and the nodes linked to it grow to `target`, everything else (and they,
// once the hover ends) goes back to 1, at the fade's pace. A node is drawn every frame, highlighted or not, so a gap
// only means it was hidden: it starts again from 1.
struct Grow {
    float scale = 1;
    uint64_t seen_us = 0;
};
inline float grow(Grow& g, uint64_t now_us, float target, float full, const FadeConfig& c) {
    if (!g.seen_us || now_us < g.seen_us || now_us - g.seen_us > c.gap_us) {
        g.scale = 1;
    } else {
        const float span = std::max(full - 1.f, 1e-3f);
        const float move = c.seconds > 0 ? span * float(now_us - g.seen_us) * 1e-6f / c.seconds : span;
        g.scale = g.scale < target ? std::min(target, g.scale + move) : std::max(target, g.scale - move);
    }
    g.seen_us = now_us;
    return g.scale;
}

// A node is two draws, a darker ring and the fill over it. With both at this alpha the fill area shows at `opacity`
// over what's behind it: 1 - (1 - a)^2 = opacity.
inline float layer_alpha(float opacity) {
    opacity = std::clamp(opacity, 0.f, 1.f);
    return 1.f - std::sqrt(1.f - opacity);
}
inline float coverage(float layer) { return 1.f - (1.f - layer) * (1.f - layer); }

// The game's logic view shader (opaque_solid_color.glslf) fades with the distance from the camera: nearest node 1,
// down to 0.4 at the far distance. But a colour alpha below 0.9999 replaces that fade, so a faded element has to be
// given its own distance alpha times the fade.
inline float distance_alpha(double distance, float near_distance, float far_distance) {
    if (!(far_distance > near_distance) || !std::isfinite(distance)) return 1.f;
    const float d = std::min(float(distance), far_distance);
    // Nearer than near comes out above 1, which blending takes as 1.
    return std::clamp(1.f - (d - near_distance) / (far_distance - near_distance), 0.4f, 1.f);
}
// The colour alpha byte that shows `alpha` (always below 0.9999, so the shader uses it).
inline uint8_t alpha_byte(float alpha) { return uint8_t(std::clamp(std::lround(alpha * 255.f), 0l, 254l)); }

inline uint8_t scale_alpha(uint8_t alpha, float factor) {
    return uint8_t(std::lround(float(alpha) * std::clamp(factor, 0.f, 1.f)));
}

// Per element key; entries not drawn for a while are dropped now and then.
template <class Entry> class Table {
public:
    Entry& at(uint64_t key, uint64_t now_us) {
        if (now_us - last_prune_us_ > 2000000) prune(now_us);
        return entries_[key];
    }
    size_t size() const { return entries_.size(); }
    void prune(uint64_t now_us) {
        last_prune_us_ = now_us;
        std::erase_if(entries_, [&](const auto& e) { return now_us - e.second.seen_us > 2000000; });
    }

private:
    std::unordered_map<uint64_t, Entry> entries_;
    uint64_t last_prune_us_ = 0;
};
class FadeTable : public Table<Fade> {
public:
    float opacity(uint64_t key, uint64_t now_us, bool dim, const FadeConfig& c) {
        return step(at(key, now_us), now_us, dim, c);
    }
};
class GrowTable : public Table<Grow> {
public:
    float scale(uint64_t key, uint64_t now_us, float target, float full, const FadeConfig& c) {
        return grow(at(key, now_us), now_us, target, full, c);
    }
};

inline uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h;
}

} // namespace logic_focus

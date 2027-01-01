#pragma once
#include "xray.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace xray::logic {

constexpr int kStreams = 3; // a chunk mesh has three: opaque, glass, additive

// A part as recorded: its pointer, bit 0 set for a plain building block (pointers are 8-byte aligned).
inline uintptr_t tag(uintptr_t part, bool plain_block) { return part | (plain_block ? 1u : 0u); }
inline uintptr_t part_of(uintptr_t tagged) { return tagged & ~uintptr_t(7); }
inline bool plain_block(uintptr_t tagged) { return (tagged & 1) != 0; }

// The build of one chunk writes part after part into its current submesh (the last one), starting a new submesh when
// the current one would pass the 16-bit index limit, also in the middle of a part. A boundary is the state when a part
// starts: the current submesh and its index count per stream.
//
// Seams: a face of a part that touches another part is left out by the game when the neighbour covers it. Between a
// part and a neighbour that aren't both plain building blocks, X-ray has the game write it all the same, then copies
// it out of the game's submesh into one of its own and puts the game's counts back (seam_capture.h): the game's mesh
// stays as the game builds it, and X-ray's seam mesh is drawn only while a seam's neighbour isn't (seam_look),
// closing the part as it would look alone.
struct Boundary {
    uintptr_t part = 0; // tagged
    uint32_t submesh = 0;
    std::array<uint32_t, kStreams> at{};
};
struct Span {
    uintptr_t part = 0; // tagged
    uint32_t first = 0, count = 0;
    uintptr_t against = 0; // a seam: the neighbour (tagged)
};
using Totals = std::array<uint32_t, kStreams>; // a submesh's final index count per stream
struct SubmeshSpans {
    std::array<std::vector<Span>, kStreams> stream;
};

// Each part covers the indices from its boundary to the next part's (the last part: to the end of the last submesh).
// false when the boundaries can't describe the submeshes (something written before the first part, counts going back,
// a submesh out of range): then nothing is recorded for the chunk and it is drawn whole.
inline bool split(const std::vector<Boundary>& bounds, const std::vector<Totals>& totals, std::vector<SubmeshSpans>& out) {
    out.assign(totals.size(), {});
    if (totals.empty()) return bounds.empty();
    if (bounds.empty()) {
        for (const Totals& t : totals)
            for (uint32_t n : t)
                if (n) return false;
        return true;
    }
    // Parts start at the beginning, in order, inside the submeshes: then the ranges below tile every stream exactly.
    if (bounds.front().submesh != 0 || bounds.front().at != Totals{}) return false;
    for (size_t i = 0; i < bounds.size(); ++i) {
        const Boundary& b = bounds[i];
        if (b.submesh >= totals.size()) return false;
        for (int s = 0; s < kStreams; ++s)
            if (b.at[s] > totals[b.submesh][s]) return false;
        if (i && b.submesh < bounds[i - 1].submesh) return false;
        if (i && b.submesh == bounds[i - 1].submesh)
            for (int s = 0; s < kStreams; ++s)
                if (b.at[s] < bounds[i - 1].at[s]) return false;
    }
    Boundary end;
    end.submesh = uint32_t(totals.size() - 1);
    end.at = totals.back();
    for (size_t i = 0; i < bounds.size(); ++i) {
        const Boundary& from = bounds[i];
        const Boundary& to = i + 1 < bounds.size() ? bounds[i + 1] : end;
        for (uint32_t m = from.submesh; m <= to.submesh; ++m)
            for (int s = 0; s < kStreams; ++s) {
                const uint32_t begin = m == from.submesh ? from.at[s] : 0;
                const uint32_t stop = m == to.submesh ? to.at[s] : totals[m][s];
                if (stop <= begin) continue;
                std::vector<Span>& list = out[m].stream[s];
                if (!list.empty() && list.back().part == from.part && list.back().first + list.back().count == begin)
                    list.back().count += stop - begin; // the same part twice in a row
                else
                    list.push_back({from.part, begin, stop - begin});
            }
    }
    return true;
}

// Plain building blocks: the structure, hidden in hide-blocks mode. Definition component types 0 (blocks, wedges,
// pyramids), 9 (windows, railings, stairs, tyres; not its category 2, the linear track extensions, which move with
// their track) and 19 (ladders). category < 0: unknown (then type 9 doesn't count).
inline bool plain_type(int32_t type, int32_t category) {
    return type == 0 || type == 19 || (type == 9 && category >= 0 && category != 2);
}

// ---- drawing -------------------------------------------------------------------------------------------------------
enum class Look : uint8_t {
    normal,     // as the game draws it (search matches too: they keep their own colours)
    hidden,     // not drawn
    ghost,      // see-through, the game's own ghosted look
    solid_only, // a seam of a part drawn normally against a ghosted neighbour: drawn where the part is drawn solid, not
                // in the game's ghosted modes (there both are ghosted, as the game draws them)
    flash,      // now in red, now as the game draws it (Filter::flash)
};

// Matches are drawn as the game draws them; what makes them stand out is what happens to the rest.
inline Look look_of(Mode mode, bool match, bool plain) {
    switch (mode) {
    case Mode::highlight: return match ? Look::normal : Look::ghost;
    // Plain blocks ghosted, not gone: you keep building against them (after the first in-game test).
    case Mode::hide_blocks: return match || !plain ? Look::normal : Look::ghost;
    case Mode::only_matches: return match ? Look::normal : Look::hidden;
    default: return Look::normal;
    }
}

// What is shown: the search mode with its matches, and the view box (while on, only the parts inside it are drawn;
// a part is drawn only if both allow it). Both lists sorted.
struct Filter {
    Mode mode = Mode::off;
    std::vector<uintptr_t> matches;
    bool box = false;
    std::vector<uintptr_t> inside;
    std::vector<uintptr_t> flash; // not empty: these flash and all else is ghosted, before anything above
    bool active() const { return mode != Mode::off || box || !flash.empty(); }
};

inline bool contains(const std::vector<uintptr_t>& sorted, uintptr_t part) {
    return std::binary_search(sorted.begin(), sorted.end(), part);
}

// `tagged`: a part as recorded (plain building block in bit 0).
inline Look look_of(const Filter& f, uintptr_t tagged) {
    const uintptr_t part = part_of(tagged);
    if (!f.flash.empty()) return contains(f.flash, part) ? Look::flash : Look::ghost;
    if (f.box && !contains(f.inside, part)) return Look::hidden;
    return look_of(f.mode, contains(f.matches, part), plain_block(tagged));
}

// A seam of a part whose look is `own` against a neighbour whose look is `neighbour`: drawn as the part is when the
// neighbour isn't drawn, left out when the neighbour is drawn like the part (the game's own geometry covers it then).
inline Look seam_look(Look own, Look neighbour) {
    if (own == Look::hidden || neighbour == own) return Look::hidden;
    if (neighbour == Look::hidden || own == Look::flash) return own; // (a flashing part is closed all round)
    return own == Look::normal ? Look::solid_only : Look::hidden; // normal part, ghosted neighbour
}
inline Look look_of(const Filter& f, const Span& sp) {
    const Look own = look_of(f, sp.part);
    return sp.against ? seam_look(own, look_of(f, sp.against)) : own;
}

struct Run {
    uint32_t first = 0, count = 0;
    Look look = Look::normal;
};

// Adjacent spans with the same look merge into one run.
inline void make_runs(const std::vector<Span>& spans, const Filter& f, std::vector<Run>& out) {
    out.clear();
    for (const Span& sp : spans) {
        const Look look = look_of(f, sp);
        if (!out.empty() && out.back().look == look && out.back().first + out.back().count == sp.first)
            out.back().count += sp.count;
        else
            out.push_back({sp.first, sp.count, look});
    }
}
inline void make_runs(const std::vector<Span>& spans, Mode mode, const std::vector<uintptr_t>& matches, std::vector<Run>& out) {
    Filter f;
    f.mode = mode;
    f.matches = matches;
    make_runs(spans, f, out);
}

// Neighbouring runs of one look become one (runs tile their mesh in order).
inline void merge_runs(std::vector<Run>& runs) {
    size_t n = 0;
    for (size_t i = 0; i < runs.size(); ++i) {
        if (n && runs[n - 1].look == runs[i].look && runs[n - 1].first + runs[n - 1].count == runs[i].first)
            runs[n - 1].count += runs[i].count;
        else
            runs[n++] = runs[i];
    }
    runs.resize(n);
}
// A draw budget per mesh: every run is a draw of its own (and a cap for a solid one), so a search matching thousands
// of scattered parts made tens of thousands of draws a frame. Past `max` runs, the shortest ghosted stretches between
// the rest are drawn as the game draws them (a crowded mesh ghosts less); hidden ones (the View Box) never change.
// true when it changed anything.
inline bool coarsen(std::vector<Run>& runs, size_t max) {
    if (runs.size() <= max) return false;
    for (uint64_t shorter = 6; runs.size() > max; shorter *= 2) {
        bool ghost_left = false;
        for (Run& r : runs)
            if (r.look == Look::ghost) {
                if (r.count < shorter) r.look = Look::normal;
                else ghost_left = true;
            }
        merge_runs(runs);
        if (!ghost_left) break;
    }
    return true;
}
// The same for a seam mesh's runs: past `max` drawn ones, the shortest are left out (seams only close faces).
inline bool thin_seams(std::vector<Run>& runs, size_t max) {
    auto drawn = [&] {
        size_t n = 0;
        for (const Run& r : runs) n += r.look != Look::hidden;
        return n;
    };
    if (drawn() <= max) return false;
    for (uint64_t shorter = 6; drawn() > max; shorter *= 2) {
        for (Run& r : runs)
            if (r.look != Look::hidden && r.count < shorter) r.look = Look::hidden;
        merge_runs(runs);
    }
    return true;
}

inline bool all_normal(const std::vector<Run>& runs) {
    for (const Run& r : runs)
        if (r.look != Look::normal) return false;
    return true;
}

// The editor's submits of one chunk mesh stream, by what they draw.
enum class Site : uint8_t {
    opaque,      // stream 0, the normal pass
    clip_cap,    // stream 0, section plane: the back faces in black (holes read as solid)
    clip,        // stream 0, section plane: the normal pass
    ghost,       // stream 0 in the game's ghosted editor modes (with or without the section plane)
    depth,       // stream 0, the depth pass (shadows)
    other,       // streams 1 and 2: glass and additive
};
enum class Call : uint8_t {
    as_is, // the game's own submit, for this range
    cap,   // back faces only, black (as the section plane's cap)
    ghost, // the game's ghosted look
    flash, // in red, or as the game draws it, by the clock
};
struct Draw {
    Call call = Call::as_is;
    uint32_t first = 0, count = 0;
    bool seam = false; // drawn from X-ray's seam mesh of the submit's geometry, not the geometry itself
};

// Only the editor's whole-mesh submits (first index 0, count 0) are drawn by range; anything else goes on as asked.
inline bool whole_mesh_submit(uint64_t first, uint64_t count) { return first == 0 && count == 0; }


// What one submit of a whole mesh becomes. A part drawn solid next to hidden or ghosted parts is open where its
// neighbours' faces were (the build leaves out faces between parts), so solid runs get the back-face cap first.
// closed: a part's own closed mesh (its render items): no cap.
inline void plan(Site site, const std::vector<Run>& runs, std::vector<Draw>& out, bool closed = false) {
    out.clear();
    auto add = [&](Call call, const Run& r) {
        if (!out.empty() && out.back().call == call && out.back().first + out.back().count == r.first)
            out.back().count += r.count;
        else
            out.push_back({call, r.first, r.count});
    };
    switch (site) {
    case Site::depth: // ghosted parts keep their shadows, as in the game's own ghosted modes
        for (const Run& r : runs)
            if (r.look != Look::hidden) add(Call::as_is, r);
        return;
    case Site::other:    // glass and additive: the game's ghosted modes leave them out, so ghosted parts lose them too
    case Site::clip_cap: // the section plane's own back-face pass, for the parts drawn solid
        for (const Run& r : runs)
            if (r.look == Look::normal || r.look == Look::solid_only || r.look == Look::flash) add(Call::as_is, r);
        return;
    case Site::opaque:
        if (!closed)
            for (const Run& r : runs)
                if (r.look == Look::normal) add(Call::cap, r);
        [[fallthrough]];
    case Site::clip: // with the section plane the cap comes from the game's own cap submit (clip_cap)
        for (const Run& r : runs)
            if (r.look == Look::normal || r.look == Look::solid_only) add(Call::as_is, r);
            else if (r.look == Look::ghost) add(Call::ghost, r);
            else if (r.look == Look::flash) add(Call::flash, r);
        return;
    case Site::ghost: // the game ghosts everything here, matches too (the logic view shows them by their nodes)
        for (const Run& r : runs)
            if (r.look == Look::normal || r.look == Look::ghost) add(Call::as_is, r);
            else if (r.look == Look::flash) add(Call::flash, r);
        return;
    }
}

// The editor's depth, glass and additive bounds of a mesh record, as its draw computes them inline: the record's two
// corners (box: min x, y, z, max x, y, z) times the body's matrix (16 doubles, row-major as the game's: a point's x' =
// x*m[0] + y*m[4] + z*m[8] + m[12]), then their min and max.
inline void corner_bounds(const double m[16], const double box[6], double out[6]) {
    double p[2][3];
    for (int c = 0; c < 2; ++c)
        for (int k = 0; k < 3; ++k)
            p[c][k] = box[3 * c] * m[k] + box[3 * c + 1] * m[4 + k] + box[3 * c + 2] * m[8 + k] + m[12 + k];
    for (int k = 0; k < 3; ++k) {
        out[k] = std::min(p[0][k], p[1][k]);
        out[3 + k] = std::max(p[0][k], p[1][k]);
    }
}

// One submit of a chunk mesh with a seam mesh: the mesh's draws, then the seam mesh's (a seam is part of its part's
// closed surface: never capped). `scratch` is reused storage.
inline void plan_with_seams(Site site, const std::vector<Run>& runs, const std::vector<Run>& seams,
                            std::vector<Draw>& out, std::vector<Draw>& scratch) {
    plan(site, runs, out);
    if (seams.empty()) return;
    plan(site, seams, scratch, true);
    for (Draw d : scratch) {
        d.seam = true;
        out.push_back(d);
    }
}

} // namespace xray::logic

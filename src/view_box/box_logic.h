#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace view_box {

constexpr double kVoxel = 0.25;
constexpr int kLimit = 1 << 16; // voxels from the vehicle's origin a face may go (far past any workbench)

struct Vec {
    double x = 0, y = 0, z = 0;
    double& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
    double operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
};
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(Vec a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double length(Vec a) { return std::sqrt(dot(a, a)); }
inline Vec axis_vec(int axis, double s = 1) {
    Vec v;
    v[axis] = s;
    return v;
}

struct Box {
    int lo[3] = {0, 0, 0}, hi[3] = {1, 1, 1};
    bool operator==(const Box&) const = default;
    double face(int axis, bool high) const { return (high ? hi[axis] : lo[axis]) * kVoxel - kVoxel / 2; }
    Vec min() const { return {face(0, false), face(1, false), face(2, false)}; }
    Vec max() const { return {face(0, true), face(1, true), face(2, true)}; }
    Vec centre() const { return (min() + max()) * 0.5; }
    bool valid() const {
        for (int a = 0; a < 3; ++a)
            if (lo[a] >= hi[a] || lo[a] < -kLimit || hi[a] > kLimit) return false;
        return true;
    }
};

// The box around a vehicle box in metres (min x, y, z, max x, y, z as the game measures it), a voxel to spare on every
// side; `fallback` when the measure is missing or absurd.
inline Box box_around(const double m[6], const Box& fallback) {
    Box b;
    for (int a = 0; a < 3; ++a) {
        const double lo = m[a], hi = m[a + 3];
        if (!std::isfinite(lo) || !std::isfinite(hi) || lo > hi || lo < -kLimit * kVoxel || hi > kLimit * kVoxel)
            return fallback;
        b.lo[a] = int(std::floor(lo / kVoxel + 0.5)) - 1;
        b.hi[a] = int(std::floor(hi / kVoxel + 0.5)) + 2;
    }
    return b.valid() ? b : fallback;
}

// ---- the toggles: Enable, Move, Resize (Move and Resize exclude each other; both need Enable) -------------------------
enum class Tool : uint8_t { none, move, resize };
struct Toggles {
    bool enabled = false;
    Tool tool = Tool::none;
    // A press of each button. Enable turns Resize on with the box (its handles ready at once; after the in-game test);
    // Move or Resize while off turns the box on too; Enable off ends both.
    void press_enable() {
        enabled = !enabled;
        tool = enabled ? Tool::resize : Tool::none;
    }
    void press_tool(Tool t) {
        if (t == Tool::none) return;
        if (tool == t) { tool = Tool::none; return; }
        tool = t;
        enabled = true;
    }
    bool move() const { return enabled && tool == Tool::move; }
    bool resize() const { return enabled && tool == Tool::resize; }
};

// ---- the vehicle's placement: world = rotation * local + translation (the game's column-major 4x4 doubles) ----------
struct Frame {
    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    double inv[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; // inverse of the 3x3 part (row-major)
    bool ok = true;

    // From the game's matrix; false when it holds no usable placement.
    bool set(const double* mat) {
        for (int i = 0; i < 16; ++i) {
            if (!std::isfinite(mat[i])) return ok = false;
            m[i] = mat[i];
        }
        const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], k = m[10];
        const double det = a * (e * k - f * h) - b * (d * k - f * g) + c * (d * h - e * g);
        if (!std::isfinite(det) || std::fabs(det) < 1e-9) return ok = false;
        const double r = 1 / det;
        const double v[9] = {(e * k - f * h) * r, (c * h - b * k) * r, (b * f - c * e) * r,
                             (f * g - d * k) * r, (a * k - c * g) * r, (c * d - a * f) * r,
                             (d * h - e * g) * r, (b * g - a * h) * r, (a * e - b * d) * r};
        std::copy(v, v + 9, inv);
        return ok = true;
    }
    Vec rotate(Vec p) const {
        return {m[0] * p.x + m[4] * p.y + m[8] * p.z, m[1] * p.x + m[5] * p.y + m[9] * p.z,
                m[2] * p.x + m[6] * p.y + m[10] * p.z};
    }
    Vec to_world(Vec p) const { return rotate(p) + Vec{m[12], m[13], m[14]}; }
    Vec unrotate(Vec p) const {
        return {inv[0] * p.x + inv[1] * p.y + inv[2] * p.z, inv[3] * p.x + inv[4] * p.y + inv[5] * p.z,
                inv[6] * p.x + inv[7] * p.y + inv[8] * p.z};
    }
    Vec to_local(Vec w) const { return unrotate(w - Vec{m[12], m[13], m[14]}); }
};

struct Ray {
    Vec origin, dir; // dir not necessarily unit
};
inline Ray to_local(const Frame& f, const Ray& world) { return {f.to_local(world.origin), f.unrotate(world.dir)}; }

// The part of a ray inside the box: [t_in, t_out] in units of |dir| (t_in may be < 0 when the origin is inside). false
// when the ray misses it.
inline bool clip(const Box& box, const Ray& r, double& t_in, double& t_out) {
    const Vec lo = box.min(), hi = box.max();
    t_in = -1e300, t_out = 1e300;
    for (int a = 0; a < 3; ++a) {
        const double o = r.origin[a], d = r.dir[a];
        if (std::fabs(d) < 1e-12) {
            if (o < lo[a] || o > hi[a]) return false;
            continue;
        }
        double t0 = (lo[a] - o) / d, t1 = (hi[a] - o) / d;
        if (t0 > t1) std::swap(t0, t1);
        t_in = std::max(t_in, t0);
        t_out = std::min(t_out, t1);
    }
    return t_in <= t_out && t_out >= 0;
}

// The game's ray cut to the box, the way it cuts a ray at the section plane: the start moved up to where the ray enters
// the box (when it starts outside) and the length (from the new start, in metres along a unit direction) cut where it
// leaves. false: the ray never enters the box (nothing under the mouse). `reach` in and out.
inline bool cut_ray(const Box& box, const Frame& f, Vec& origin_world, const Vec& dir_world, float& reach) {
    const double n = length(dir_world);
    if (!(n > 1e-9) || !std::isfinite(reach)) return false;
    const Vec unit = dir_world * (1 / n);
    double t_in = 0, t_out = 0;
    if (!clip(box, to_local(f, {origin_world, unit}), t_in, t_out)) return false;
    if (t_in > double(reach)) return false; // enters beyond the game's own reach
    const double start = std::max(0.0, t_in);
    origin_world = origin_world + unit * start;
    reach = float(std::max(0.0, std::min(double(reach) - start, t_out - start)));
    return true;
}

// ---- what is drawn: the box's 12 edges and the handles ---------------------------------------------------------------
struct Segment {
    Vec a, b;
};
// The 12 edges, whole: 4 along each axis (the outline the Selection Grid draws around its box).
// The box's 12 edges, pushed out by `grow` metres on every side (an outline drawn on the faces of blocks next to it
// would fight with them for the same pixels).
inline std::array<Segment, 12> box_edges(const Box& box, double grow = 0) {
    std::array<Segment, 12> out{};
    Vec lo = box.min(), hi = box.max();
    for (int a = 0; a < 3; ++a) lo[a] -= grow, hi[a] += grow;
    int n = 0;
    for (int a = 0; a < 3; ++a) {
        const int u = (a + 1) % 3, w = (a + 2) % 3;
        for (int c = 0; c < 4; ++c) {
            Vec p;
            p[u] = c & 1 ? hi[u] : lo[u];
            p[w] = c & 2 ? hi[w] : lo[w];
            Vec q = p;
            p[a] = lo[a];
            q[a] = hi[a];
            out[n++] = {p, q};
        }
    }
    return out;
}

// The game's line (the Selection Grid's edge) draws a quarter-metre dash every half metre, starting at the dash phase of
// its time: time 0 gives [0, 0.25], [0.5, 0.75]...; time 0.25 gives [0.25, 0.5], [0.75, 1]... A segment drawn with
// both is solid end to end; one up to a quarter metre long needs only the first. How many line calls a solid segment
// takes (0 for nothing to draw).
constexpr double kDash = 0.25;
inline int solid_calls(const Segment& s) {
    const double len = length(s.b - s.a);
    if (!std::isfinite(len) || len <= 1e-4) return 0;
    return len <= kDash + 1e-9 ? 1 : 2;
}
// The dash phase (the line's time) of call i of a solid segment.
inline float solid_phase(int i) { return i ? float(kDash) : 0.f; }
// The part of a segment within `radius` of `centre` (the game's line draws a dash only within 75 m of the camera, and
// loops over every half metre of what it is given: a face dragged far away would cost a dash call per half metre).
// false when none of it is that near.
inline bool clip_to_sphere(Segment& s, const Vec& centre, double radius) {
    const Vec d = s.b - s.a, w = s.a - centre;
    const double a = dot(d, d), b = 2 * dot(d, w), c = dot(w, w) - radius * radius;
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c)) return false;
    if (a < 1e-18) return c <= 0;
    const double disc = b * b - 4 * a * c;
    if (disc < 0) return false;
    const double root = std::sqrt(disc);
    const double t0 = std::max(0.0, (-b - root) / (2 * a)), t1 = std::min(1.0, (-b + root) / (2 * a));
    if (t0 > t1) return false;
    const Vec from = s.a + d * t0, to = s.a + d * t1;
    s = {from, to};
    return true;
}

inline int handle_axis(int k) { return k / 2; }
inline double handle_side(int k) { return k % 2 ? 1.0 : -1.0; }
inline Vec handle_base(const Box& box, int k) {
    Vec p = box.centre();
    p[handle_axis(k)] = box.face(handle_axis(k), k % 2);
    return p;
}
// Handle length from the camera's distance to the box centre: about the same size on screen, within limits.
inline double handle_length(double camera_distance) { return std::clamp(camera_distance * 0.07, 0.5, 3.0); }
inline double pick_radius(double camera_distance) { return std::max(0.12, camera_distance * 0.015); }
inline Vec handle_tip(const Box& box, int k, double len) {
    return handle_base(box, k) + axis_vec(handle_axis(k), handle_side(k) * len);
}
// The lines of Move handle k: shaft and two arrowhead strokes.
inline std::vector<Segment> handle_lines(const Box& box, int k, double len) {
    const int a = handle_axis(k), u = (a + 1) % 3;
    const double s = handle_side(k);
    const Vec base = handle_base(box, k), tip = handle_tip(box, k, len);
    std::vector<Segment> out{{base, tip}};
    const double h = len * 0.25;
    const Vec back = tip - axis_vec(a, s * h);
    out.push_back({tip, back + axis_vec(u, h * 0.5)});
    out.push_back({tip, back - axis_vec(u, h * 0.5)});
    return out;
}

constexpr double kResizeStem = 0.5, kResizeStemWidth = 1.0 / 32, kResizeCube = 0.125;
// The game's line is 1/32 m thick; the stem is a bundle of lines, the cube a grid of lines along the axis.
constexpr int kCubeLines = 4;
// How many times the game's size the handles are drawn: at least twice (the game's own read as too small), growing with
// the camera's distance so they keep a size on screen, at most six times.
inline double resize_scale(double camera_distance) { return std::clamp(camera_distance / 8.0, 2.0, 6.0); }
inline std::vector<Segment> resize_lines(const Box& box, int k, double scale = 1) {
    const int a = handle_axis(k), u = (a + 1) % 3, w = (a + 2) % 3;
    const Vec n = axis_vec(a, handle_side(k));
    const Vec base = handle_base(box, k);
    const double stem = kResizeStem * scale, cube = kResizeCube * scale;
    // Stem: lines 1/32 m apart, about scale/2 across (one at the game's size).
    const int stem_lines = std::max(1, int(std::lround(scale / 2)));
    // Cube: four lines a side at the game's size, more as it grows (at most 8 x 8; then it reads as a lattice).
    const int cube_lines = std::clamp(int(std::lround(kCubeLines * scale / 2)), kCubeLines, 8);
    std::vector<Segment> out;
    for (int i = 0; i < stem_lines; ++i)
        for (int j = 0; j < stem_lines; ++j) {
            const Vec off = axis_vec(u, (i - (stem_lines - 1) / 2.0) * kResizeStemWidth) +
                axis_vec(w, (j - (stem_lines - 1) / 2.0) * kResizeStemWidth);
            out.push_back({base + off, base + off + n * stem});
        }
    const Vec near_face = base + n * (stem - cube / 2), far_face = base + n * (stem + cube / 2);
    const double step = cube / cube_lines;
    for (int i = 0; i < cube_lines; ++i)
        for (int j = 0; j < cube_lines; ++j) {
            const Vec off = axis_vec(u, (i + 0.5) * step - cube / 2) + axis_vec(w, (j + 0.5) * step - cube / 2);
            out.push_back({near_face + off, far_face + off});
        }
    return out;
}
// The box the mouse takes resize handle k in (the game's: the cube across, from the face out to the cube's far side).
inline void resize_volume(const Box& box, int k, Vec& lo, Vec& hi, double scale = 1) {
    const int a = handle_axis(k);
    const Vec base = handle_base(box, k);
    const double stem = kResizeStem * scale, cube = kResizeCube * scale;
    for (int i = 0; i < 3; ++i) lo[i] = base[i] - cube / 2, hi[i] = base[i] + cube / 2;
    const double out = base[a] + handle_side(k) * (stem + cube / 2);
    lo[a] = std::min(base[a], out);
    hi[a] = std::max(base[a], out);
}
// Where a ray enters an axis-aligned box (its parameter, >= 0; the start when it begins inside); false when it misses.
inline bool ray_box(const Ray& r, const Vec& lo, const Vec& hi, double& t) {
    double t0 = 0, t1 = 1e300;
    for (int a = 0; a < 3; ++a) {
        const double o = r.origin[a], d = r.dir[a];
        if (std::fabs(d) < 1e-12) {
            if (o < lo[a] || o > hi[a]) return false;
            continue;
        }
        double e0 = (lo[a] - o) / d, e1 = (hi[a] - o) / d;
        if (e0 > e1) std::swap(e0, e1);
        t0 = std::max(t0, e0);
        t1 = std::min(t1, e1);
        if (t0 > t1) return false;
    }
    t = t0;
    return true;
}
// The resize handle under the mouse (local ray), -1 for none: the first the ray enters, as the game picks its own.
inline int hovered_resize(const Box& box, const Ray& r, double scale = 1) {
    int best = -1;
    double best_t = 1e300;
    for (int k = 0; k < 6; ++k) {
        Vec lo, hi;
        resize_volume(box, k, lo, hi, scale);
        double t = 0;
        if (ray_box(r, lo, hi, t) && t < best_t) best = k, best_t = t;
    }
    return best;
}

// Closest approach of a ray (o, d) and a segment (a, b): the distance, and the ray's parameter there (>= 0).
inline double ray_segment_distance(const Ray& r, const Segment& s, double* ray_t = nullptr) {
    const Vec d1 = r.dir, d2 = s.b - s.a, w = r.origin - s.a;
    const double a = dot(d1, d1), b = dot(d1, d2), c = dot(d2, d2), d = dot(d1, w), e = dot(d2, w);
    const double den = a * c - b * b;
    double t = 0, u = 0;
    if (a < 1e-18) return length(w);
    if (c < 1e-18) { // a point
        t = std::max(0.0, -d / a);
    } else if (den > 1e-12 * a * c) {
        t = (b * e - c * d) / den;
        u = (a * e - b * d) / den;
        u = std::clamp(u, 0.0, 1.0);
        t = std::max(0.0, (b * u - d) / a);
        u = std::clamp((b * t + e) / c, 0.0, 1.0);
    } else { // parallel
        u = std::clamp(e / c, 0.0, 1.0);
        t = std::max(0.0, (b * u - d) / a);
    }
    if (ray_t) *ray_t = t;
    return length((r.origin + d1 * t) - (s.a + d2 * u));
}

// The Move handle under the mouse (local ray), -1 for none: the nearest within the pick radius, nearer to the camera
// first.
inline int hovered_handle(const Box& box, const Ray& r, double len, double radius) {
    int best = -1;
    double best_t = 1e300;
    for (int k = 0; k < 6; ++k) {
        for (const Segment& s : handle_lines(box, k, len)) {
            double t = 0;
            if (ray_segment_distance(r, s, &t) <= radius && t < best_t) best = k, best_t = t;
        }
    }
    return best;
}

// Where along a line (point p, unit axis u) a ray passes closest: the line's parameter. false when they're about
// parallel (the drag holds still).
inline bool line_param(const Ray& r, Vec p, Vec u, double& s) {
    const double a = dot(r.dir, r.dir), b = dot(r.dir, u), c = dot(u, u);
    const Vec w = r.origin - p;
    const double d = dot(r.dir, w), e = dot(u, w);
    const double den = a * c - b * b;
    if (a < 1e-18 || den < 1e-6 * a * c) return false;
    s = (a * e - b * d) / den;
    return std::isfinite(s);
}

// A drag of handle k: started with the box and the mouse's place along the handle's axis; each mouse move gives the box
// it makes, in whole voxels.
struct Drag {
    int handle = -1;
    bool move = true;
    Box start;
    double grab = 0; // metres along the axis where the press was
    bool active() const { return handle >= 0; }
};
inline bool begin_drag(Drag& g, const Box& box, int k, bool move, const Ray& r) {
    double s = 0;
    if (k < 0 || k > 5 || !line_param(r, handle_base(box, k), axis_vec(handle_axis(k)), s)) return false;
    g = {k, move, box, s};
    return true;
}
inline Box drag_box(const Drag& g, const Ray& r) {
    if (!g.active()) return g.start;
    const int a = handle_axis(g.handle);
    double s = 0;
    if (!line_param(r, handle_base(g.start, g.handle), axis_vec(a), s)) return g.start;
    const double steps_d = std::round((s - g.grab) / kVoxel);
    const int steps = int(std::clamp(steps_d, double(-2 * kLimit), double(2 * kLimit)));
    Box b = g.start;
    if (g.move) {
        const int size = b.hi[a] - b.lo[a];
        b.lo[a] = std::clamp(b.lo[a] + steps, -kLimit, kLimit - size);
        b.hi[a] = b.lo[a] + size;
    } else if (g.handle % 2) {
        b.hi[a] = std::clamp(b.hi[a] + steps, b.lo[a] + 1, kLimit);
    } else {
        b.lo[a] = std::clamp(b.lo[a] + steps, -kLimit, b.hi[a] - 1);
    }
    return b;
}

// A voxel is inside the box when lo <= v < hi on every axis (the Selection Grid's rule).
inline bool voxel_inside(const Box& box, const int32_t v[3]) {
    for (int a = 0; a < 3; ++a)
        if (v[a] < box.lo[a] || v[a] >= box.hi[a]) return false;
    return true;
}

// A part's voxel box (lo <= v < hi), found with nothing but the Selection Grid's own test: `fits(lo, hi)` says whether the
// part lies wholly in lo <= v < hi. Holding the other axes wide open, a binary search per face finds the tightest bound
// the test accepts (the test is monotonic: widening a range never makes a fitting part stop fitting). false when the
// part doesn't fit even the widest range (the test can't be asked, or the part is beyond the limits).
template <class Fits> bool part_bounds(Fits fits, Box& out) {
    int lo[3] = {-kLimit, -kLimit, -kLimit}, hi[3] = {kLimit, kLimit, kLimit};
    if (!fits(lo, hi)) return false;
    for (int a = 0; a < 3; ++a) {
        // the largest lo[a] that still fits: in [-kLimit, kLimit)
        int good = -kLimit, bad = kLimit;
        while (bad - good > 1) {
            const int mid = good + (bad - good) / 2;
            int l[3] = {lo[0], lo[1], lo[2]};
            l[a] = mid;
            if (fits(l, hi)) good = mid; else bad = mid;
        }
        out.lo[a] = good;
        // the smallest hi[a] that still fits: in (good, kLimit]
        int fit = kLimit, miss = good;
        while (fit - miss > 1) {
            const int mid = miss + (fit - miss) / 2;
            int h[3] = {hi[0], hi[1], hi[2]};
            h[a] = mid;
            if (fits(lo, h)) fit = mid; else miss = mid;
        }
        out.hi[a] = fit;
    }
    return out.valid();
}

inline uint32_t blocked_tint(uint32_t paint) {
    uint32_t out = paint & 0xff000000u;
    const uint32_t red[3] = {0xff, 0x00, 0x00};
    for (int c = 0; c < 3; ++c) {
        const uint32_t under = (paint >> (8 * c)) & 0xff;
        out |= uint32_t((under * 155 + red[c] * 100 + 127) / 255) << (8 * c);
    }
    return out;
}

// What a placement can't do in the box: go outside it, or into a hidden part's space (`hidden`: the voxel boxes of the
// hidden parts the mouse ray passed through). -1: it can go; else -2 for outside, or the index into `hidden`.
inline int placement_blocked(const Box& box, const int32_t v[3], const std::vector<Box>& hidden) {
    if (!voxel_inside(box, v)) return -2;
    for (size_t i = 0; i < hidden.size(); ++i)
        if (voxel_inside(hidden[i], v)) return int(i);
    return -1;
}

} // namespace view_box

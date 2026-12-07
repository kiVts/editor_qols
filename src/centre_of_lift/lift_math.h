#pragma once
// Centre of lift of the vehicle in the editor, from the game's own air forces at a reference flight: level at
// kSpeed, nose kAlpha above the path, sea level, no wind. It is the point the summed vertical air force acts through
// (sum of lift x position / sum of lift), so a builder can put it against the centre of mass.
//
// The game's air forces (every body, every tick):
// - Every exposed voxel face of every body (exposure counted per body), area 0.0625 m2, e = speed - 15:
//     moving into the air (c = v.n > 0): -n * c^0.6 * (0.1 e^2 + 0.05 e) * A
//     trailing (c <= 0):                 -n * |c|^0.4 * (0.05 e^2 + 0.025 e) * A   (the game's sign: it pushes in)
//     "deck lift":                       +n * (1 - |c|) * clamp(n.up, 0, 1) * min(e^2, 2500) * A * 0.25
//     skin friction:                     -v * 0.25 * 1.225 * 0.2 * 1.5 * 0.00075 * A * e^2 * (1 + 8 max(speed - 50, 0))
//   Deck lift is why a vehicle flies without wing parts: every upward face is pulled up while air runs across it.
// - Every wing / fin / rudder part (class c_scene_vehicle_component_rudder), at its position + 0.5 m along its local
//   y (mirrored with it), n its rotated surface normal, k = min(body mass * 3e-5, 0.2):
//     plate:           -n * (v.n) * k * e
//     aerofoil (wings, rudder type 1, when cos t = -(v.c) > 0, c the mirrored, rotated chord axis):
//                      -n * cos^5 t * e * 3 * clamp(e / 25, 0, 1) * k
//     sum * area * 24, capped at 5 m/s2 x the vehicle's mass.
//
// Frame: the vehicle's (y up, z forward), metres; a part's cell (x, y, z) is at (x, y, z) * 0.25 in its body.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace centre_of_lift {

constexpr double kSpeed = 50, kAlpha = 5 * 3.14159265358979323846 / 180, kFace = 0.0625;

struct Vec {
    double x = 0, y = 0, z = 0;
};
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(Vec a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct Part {
    int pos[3] = {};
    int rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; // column-major, as the game keeps it
    int vmin[3] = {}, vmax[3] = {};            // definition voxel bounds, part frame
    uint8_t mirror = 0;                        // definition flag bits 1 / 2 / 4: mirror local x / y / z
    float mass = 0;                            // definition mass
    bool surface = false;                      // a wing, fin or rudder (rudder component)
    bool aerofoil = false;                     // rudder type 1 (wing)
    float area = 0;                            // definition surface area
    float side[3] = {};                        // definition surface normal, part frame
    float chord[3] = {};                       // definition rotation axis (the aerofoil's chord axis), part frame
};

struct Body {
    float transform[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // column-major (the game's body + 0x2c8)
    std::vector<Part> parts;
};

// Sign-normalised rotation: larger magnitudes are flags; a column that isn't one signed axis (microcontrollers keep
// other data there) makes it the identity. False for values no placed part has.
inline bool normalise(int rot[9])
{
    for (int c = 0; c < 3; c++) {
        int nonzero = 0;
        for (int i = 0; i < 3; i++) {
            int& v = rot[c * 3 + i];
            if (v < -64 || v > 64) return false;
            if (v) nonzero++, v = v > 0 ? 1 : -1;
        }
        if (nonzero != 1) {
            static const int id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            for (int i = 0; i < 9; i++) rot[i] = id[i];
            return true;
        }
    }
    return true;
}

// What the air pushes on, in the vehicle's frame.
struct Face {
    Vec at, normal;
};
struct Surface {
    Vec at, normal, chord;
    double area = 0, k = 0;
    bool aerofoil = false;
};
struct Shape {
    std::vector<Face> faces;
    std::vector<Surface> surfaces;
    double mass = 0;
};

// False when a body is too large for its voxel grid.
inline bool build(const std::vector<Body>& bodies, Shape& out)
{
    out = Shape{};
    for (const Body& body : bodies) {
        const float* m = body.transform;
        auto point = [&](Vec p) {
            return Vec{m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                       m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
        };
        auto turn = [&](Vec p) {
            return Vec{m[0] * p.x + m[4] * p.y + m[8] * p.z, m[1] * p.x + m[5] * p.y + m[9] * p.z, m[2] * p.x + m[6] * p.y + m[10] * p.z};
        };
        // The body's cells, from each part's voxel bounds placed by its position, rotation and mirror flags.
        struct Cell { int x, y, z; };
        std::vector<Cell> cells;
        double body_mass = 0;
        int lo[3] = {1 << 30, 1 << 30, 1 << 30}, hi[3] = {-(1 << 30), -(1 << 30), -(1 << 30)};
        for (const Part& p : body.parts) {
            if (std::isfinite(p.mass) && p.mass > 0 && p.mass < 1e7) body_mass += p.mass;
            bool sane = true;
            for (int k = 0; k < 3; k++) sane = sane && p.vmin[k] <= p.vmax[k] && p.vmin[k] >= -64 && p.vmax[k] <= 64;
            if (!sane) continue;
            for (int lx = p.vmin[0]; lx <= p.vmax[0]; lx++)
                for (int ly = p.vmin[1]; ly <= p.vmax[1]; ly++)
                    for (int lz = p.vmin[2]; lz <= p.vmax[2]; lz++) {
                        const int l[3] = {p.mirror & 1 ? -lx : lx, p.mirror & 2 ? -ly : ly, p.mirror & 4 ? -lz : lz};
                        int c[3];
                        for (int k = 0; k < 3; k++) {
                            c[k] = p.pos[k] + p.rot[k] * l[0] + p.rot[3 + k] * l[1] + p.rot[6 + k] * l[2];
                            lo[k] = (std::min)(lo[k], c[k]), hi[k] = (std::max)(hi[k], c[k]);
                        }
                        cells.push_back({c[0], c[1], c[2]});
                    }
        }
        out.mass += body_mass;
        if (!cells.empty()) {
            const int nx = hi[0] - lo[0] + 1, ny = hi[1] - lo[1] + 1, nz = hi[2] - lo[2] + 1;
            if (size_t(nx) * ny * nz > 64u * 1024 * 1024) return false;
            std::vector<uint8_t> solid(size_t(nx) * ny * nz, 0);
            auto at = [&](int x, int y, int z) -> uint8_t {
                if (x < lo[0] || y < lo[1] || z < lo[2] || x > hi[0] || y > hi[1] || z > hi[2]) return 0;
                return solid[(size_t(z - lo[2]) * ny + (y - lo[1])) * nx + (x - lo[0])];
            };
            for (const Cell& c : cells) solid[(size_t(c.z - lo[2]) * ny + (c.y - lo[1])) * nx + (c.x - lo[0])] = 1;
            static const int dirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
            for (int z = lo[2]; z <= hi[2]; z++)
                for (int y = lo[1]; y <= hi[1]; y++)
                    for (int x = lo[0]; x <= hi[0]; x++) {
                        if (!at(x, y, z)) continue;
                        for (const auto& d : dirs) {
                            if (at(x + d[0], y + d[1], z + d[2])) continue;
                            const Vec n{double(d[0]), double(d[1]), double(d[2])};
                            out.faces.push_back({point(Vec{x * 0.25, y * 0.25, z * 0.25} + n * 0.125), turn(n)});
                        }
                    }
        }
        const double k = (std::min)(body_mass * 3e-5, 0.2);
        for (const Part& p : body.parts) {
            if (!p.surface || !std::isfinite(p.area) || p.area <= 0 || p.area > 1e5) continue;
            auto rotate = [&](Vec v) {
                const int* r = p.rot;
                return Vec{r[0] * v.x + r[3] * v.y + r[6] * v.z, r[1] * v.x + r[4] * v.y + r[7] * v.z, r[2] * v.x + r[5] * v.y + r[8] * v.z};
            };
            Surface s;
            const double half = p.mirror & 2 ? -0.5 : 0.5;
            s.at = point(Vec{p.pos[0] * 0.25 + half * p.rot[3], p.pos[1] * 0.25 + half * p.rot[4], p.pos[2] * 0.25 + half * p.rot[5]});
            s.normal = turn(rotate({p.side[0], p.side[1], p.side[2]}));
            s.chord = turn(rotate({p.mirror & 1 ? -p.chord[0] : p.chord[0], p.mirror & 2 ? -p.chord[1] : p.chord[1],
                                   p.mirror & 4 ? -p.chord[2] : p.chord[2]}));
            s.area = p.area, s.k = k, s.aerofoil = p.aerofoil;
            out.surfaces.push_back(s);
        }
    }
    return true;
}

struct Lift {
    double total = 0;      // N, vertical
    double wings = 0;      // N of it from wing / fin parts
    Vec centre;            // where it acts
    bool ok = false;       // enough lift to place
};

inline Lift lift(const Shape& shape, double speed = kSpeed, double alpha = kAlpha)
{
    // The vehicle flies level, nose alpha above its path: in its own frame the path and world up are tilted.
    const Vec path{0, -std::sin(alpha), std::cos(alpha)}, up{0, std::cos(alpha), -std::sin(alpha)};
    const Vec v = path * speed;
    const double e = (std::max)(speed - 15, 0.0), e2 = e * e;
    Lift out;
    Vec moment;
    double magnitude = 0;
    for (const Face& f : shape.faces) {
        const double c = dot(path, f.normal);
        Vec force = c > 0 ? f.normal * (-std::pow(c, 0.6) * (0.1 * e2 + 0.05 * e) * kFace)
                          : f.normal * (-std::pow(-c, 0.4) * (0.05 * e2 + 0.025 * e) * kFace);
        force = force + f.normal * ((1 - std::abs(c)) * std::clamp(dot(f.normal, up), 0.0, 1.0) * (std::min)(e2, 2500.0) * kFace * 0.25);
        force = force + path * (-0.25 * 1.225 * 0.2 * 1.5 * 0.00075 * kFace * e2 * (1 + 8 * (std::max)(speed - 50, 0.0)));
        const double l = dot(force, up);
        out.total += l, moment = moment + f.at * l, magnitude += std::abs(l);
    }
    const double cap = 5 * shape.mass;
    for (const Surface& s : shape.surfaces) {
        const double len = std::sqrt(dot(s.normal, s.normal));
        if (!(len > 1e-9)) continue;
        Vec force = s.normal * (-dot(v, s.normal) * s.k * e);
        if (s.aerofoil) {
            const double clen = std::sqrt(dot(s.chord, s.chord));
            const double cos_t = clen > 1e-9 ? -dot(path, s.chord) / clen : 0;
            if (cos_t > 0) force = force + s.normal * (-std::pow(cos_t, 5) * e * 3 * std::clamp(e / 25, 0.0, 1.0) * s.k);
        }
        force = force * (s.area * 24);
        const double size = std::sqrt(dot(force, force));
        if (size > cap && size > 0) force = force * (cap / size);
        const double l = dot(force, up);
        out.total += l, out.wings += l, moment = moment + s.at * l, magnitude += std::abs(l);
    }
    // A centre needs lift that doesn't nearly cancel out.
    out.ok = out.total > 1 && out.total > 0.05 * magnitude;
    if (out.ok) out.centre = moment * (1 / out.total);
    return out;
}

} // namespace centre_of_lift

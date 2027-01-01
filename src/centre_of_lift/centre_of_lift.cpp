#include "centre_of_lift.h"
#include "lift_math.h"
#include "qol_status.h"
#include "spawn_info/native_patterns.h"
#include "tooltip_fit/tooltip_fit.h"

#include "game.h"
#include "hooks.h"
#include "live_settings.h"
#include "log.h"
#include "resolve.h"
#include "sdk_v3.hpp"

#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace centre_of_lift {
namespace {
using Ptr = uintptr_t;
constexpr size_t kPartPos = 0x18, kPartRot = 0x30, kPartDef = 0x58;
constexpr size_t kRudderForceSize = 0x1600, kMonitorSizeSize = 0x100, kMaxSlots = 300;
// Read out of the game's code at install (see the top of this file).
size_t g_com_preference = 0, g_vehicle = 0, g_vehicle_transform = 0, g_body_transform = 0, g_body_parts = 0;
constexpr uint32_t kMaxBodies = 1024, kMaxParts = 400000;
constexpr uint32_t kComColour = 0xe840da, kLiftColour = 0xffbf59; // native ABGR: purple, blue
constexpr const char* kTitle = "VEHICLE CENTRES";
// The reference flight from the settings, which can change while the game runs.
struct Flight {
    int speed = 50, angle = 5; // m/s; degrees
    double alpha() const { return angle * 3.14159265358979323846 / 180; }
    bool operator==(const Flight&) const = default;
};
std::atomic<Flight> g_flight{Flight{}};
std::string tooltip_text()
{
    const Flight f = g_flight.load(std::memory_order_relaxed);
    return "Toggle visibility of the vehicle's centre of mass (purple) and centre of lift (blue).\n"
           "The centre of lift is where the game's air lift acts in level flight at " + std::to_string(f.speed) +
           " m/s, nose " + std::to_string(f.angle) + " degrees up: on every upward-facing block and on wings and fins. "
           "Keep it near or just behind the centre of mass.";
}

using ComFn = float*(__fastcall*)(Ptr vehicle, float* out); // the game's centre of mass, world, as its draw calls it
ComFn g_com = nullptr;
Ptr g_editor_vtable = 0, g_rudder_vtable = 0, g_image_lo = 0, g_image_hi = 0;
uint32_t g_def_mirror = 0, g_def_side = 0, g_def_area = 0; // read from the rudder's force code
uint32_t g_def_vmin = 0, g_def_vmax = 0;                     // read from the monitor's resize code
size_t g_def_mass = 0, g_def_chord = 0, g_def_kind = 0;

// Realistic Aero draws its own centres with the same button (and its own tooltip text): leave those to it.
bool realistic_aero_loaded()
{
    static uint64_t checked = 0;
    static bool loaded = false;
    const uint64_t now = GetTickCount64();
    if (now - checked > 2000) checked = now, loaded = GetModuleHandleW(L"realistic_aero.dll") != nullptr;
    return loaded;
}

// --- the rudder's own field reads -----------------------------------------------------------------------------------
// Exactly one match of a masked byte pattern in [code, code + size); -1 for none or more.
long find_once(const uint8_t* code, size_t size, const char* pattern)
{
    uint8_t bytes[64];
    bool any[64];
    size_t n = 0;
    for (const char* p = pattern; *p && n < 64;) {
        if (*p == ' ') { p++; continue; }
        if (p[0] == '?') any[n] = true, bytes[n++] = 0, p += 2;
        else any[n] = false, bytes[n++] = uint8_t(std::strtoul(std::string(p, 2).c_str(), nullptr, 16)), p += 2;
    }
    long found = -1;
    for (size_t i = 0; i + n <= size; i++) {
        size_t k = 0;
        while (k < n && (any[k] || code[i + k] == bytes[k])) k++;
        if (k < n) continue;
        if (found >= 0) return -1;
        found = long(i);
    }
    return found;
}
uint32_t disp32(const uint8_t* at) { uint32_t v; std::memcpy(&v, at, 4); return v; }

// The force method: area x 60 for the water part and area x 24 for the air part; the normal's x then z; the mirror
// flags tested for bit 2 before the force point's 0.5 m along the local y axis. Each pattern once in its code.
struct RudderForce {
    long water = -1, air = -1, side = -1, side_z = -1, mirror = -1;
    explicit RudderForce(const uint8_t* code, size_t size)
    {
        water = find_once(code, size, "F3 0F 10 A8 ?? ?? ?? ?? F3 0F 59 2D ?? ?? ?? ?? F3 0F 5D D8");
        air = find_once(code, size, "F3 0F 10 88 ?? ?? ?? ?? F3 0F 59 0D ?? ?? ?? ?? F3 41 0F 59");
        side = find_once(code, size, "F3 0F 10 B3 ?? ?? ?? ?? F3 0F 10 A3 ?? ?? ?? ?? 0F 28 D6");
        side_z = find_once(code, size, "F3 0F 10 AB ?? ?? ?? ?? 0F 28 DC");
        mirror = find_once(code, size, "44 0F B6 4B ?? 41 83 E1 02 0F 45 C8");
    }
    bool found() const { return water >= 0 && air >= 0 && side >= 0 && side_z >= 0 && mirror >= 0; }
};

bool rudder_fields(const uint8_t* code, size_t size)
{
    const RudderForce f(code, size);
    if (!f.found()) return false;
    const uint32_t area = disp32(code + f.water + 4), x = disp32(code + f.side + 4);
    if (disp32(code + f.air + 4) != area || disp32(code + f.side + 12) != x + 4 || disp32(code + f.side_z + 4) != x + 8)
        return false;
    if (area < 0x100 || area > 0x10000 || x < 0x100 || x > 0x10000) return false;
    g_def_area = area, g_def_side = x, g_def_mirror = code[f.mirror + 4];
    return true;
}

long bounds_code(const uint8_t* code, size_t size)
{
    return find_once(code, size, "48 8B 41 58 8B 88 ?? ?? ?? ?? 44 8B 80 ?? ?? ?? ?? 8B 90 ?? ?? ?? ?? 44 2B C1 2B 90 ?? ?? ?? ??");
}

bool voxel_bounds(const uint8_t* code, size_t size)
{
    const long at = bounds_code(code, size);
    if (at < 0 || kPartDef != 0x58) return false;
    const uint32_t min_z = disp32(code + at + 6), max_z = disp32(code + at + 13), max_x = disp32(code + at + 19),
                   min_x = disp32(code + at + 28);
    if (min_z != min_x + 8 || max_z != max_x + 8 || max_x != min_x + 12 || min_x < 0x40 || min_x > 0x1000) return false;
    g_def_vmin = min_x, g_def_vmax = max_x;
    return true;
}

Ptr g_text_lo = 0, g_text_hi = 0;
template <class F> const uint8_t* method_with(Ptr vtable, size_t cap, size_t* size, F&& holds)
{
    const uint8_t* hit = nullptr;
    for (size_t slot = 0; slot < kMaxSlots && vtable + slot * 8 + 8 <= g_image_hi; slot++) {
        const Ptr fn = *reinterpret_cast<const Ptr*>(vtable + slot * 8);
        if (fn < g_text_lo || fn >= g_text_hi) break;
        Ptr begin = 0, end = 0;
        if (!native_function_bounds(fn, &begin, &end) || begin != fn || end <= begin) continue;
        const size_t n = end - begin < cap ? end - begin : cap;
        if (!holds(reinterpret_cast<const uint8_t*>(fn), n)) continue;
        if (hit) return nullptr;
        hit = reinterpret_cast<const uint8_t*>(fn), *size = n;
    }
    return hit;
}

// The vehicle's field offsets: the centre of mass draw names the preference, the vehicle and its transform; the centre
// of mass function it calls reads each body's transform (column by column, 16 floats); the spawn tooltip's part walk
// names the same vehicle field and the bodies' parts ring.
bool vehicle_fields(Ptr com_draw, Ptr com_fn)
{
    auto at = [](Ptr p, size_t off) { return size_t(disp32(reinterpret_cast<const uint8_t*>(p + off))); };
    g_com_preference = at(com_draw, 3), g_vehicle = at(com_draw, 42), g_vehicle_transform = at(com_draw, 49);
    if (at(com_draw, 95) != g_vehicle) return false;
    const auto* code = reinterpret_cast<const uint8_t*>(com_fn);
    const long t = find_once(code, 0x200,
        "F3 0F 59 93 ?? ?? 00 00 0F 28 C5 F3 0F 59 83 ?? ?? 00 00 F3 0F 10 5C 24 28 0F 28 CB F3 0F 59 8B ?? ?? 00 00 "
        "F3 0F 58 D0 0F 28 C4 F3 0F 59 A3 ?? ?? 00 00 F3 0F 59 83 ?? ?? 00 00 F3 0F 58 D1 0F 28 CB F3 0F 59 8B ?? ?? 00 00 "
        "F3 0F 59 9B ?? ?? 00 00 F3 0F 58 93 ?? ?? 00 00");
    if (t < 0) return false;
    g_body_transform = disp32(code + t + 4);
    const size_t m = g_body_transform;
    if (disp32(code + t + 15) != m + 0x10 || disp32(code + t + 32) != m + 0x20 || disp32(code + t + 47) != m + 8 ||
        disp32(code + t + 55) != m + 4 || disp32(code + t + 70) != m + 0x24 || disp32(code + t + 78) != m + 0x28 ||
        disp32(code + t + 86) != m + 0x30)
        return false;
    namespace sp = spawn_info::patterns;
    const Ptr walk = native_find_pattern(sp::parts_loop);
    if (!walk || at(walk, sp::parts_loop_vehicle) != g_vehicle) return false;
    g_body_parts = at(walk, sp::parts_loop_data);
    if (at(walk, sp::parts_loop_cap) != g_body_parts + 8 || at(walk, sp::parts_loop_head) != g_body_parts + 0xc ||
        at(walk, sp::parts_loop_count) != g_body_parts + 0x10)
        return false;
    for (size_t v : {g_com_preference, g_vehicle, g_vehicle_transform, g_body_transform, g_body_parts})
        if (v < 8 || v >= 0x10000 || v % 8) return false;
    return true;
}

// --- the vehicle --------------------------------------------------------------------------------------------------
bool editor_state(Ptr editor, bool& shown, Ptr& vehicle)
{
    __try {
        if (*reinterpret_cast<const Ptr*>(editor) != g_editor_vtable) return false;
        auto preference = *reinterpret_cast<const uint8_t* const*>(editor + g_com_preference);
        shown = preference && *preference != 0;
        vehicle = *reinterpret_cast<const Ptr*>(editor + g_vehicle);
        return vehicle != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// One part of the editor's vehicle; false for one that can't be a placed part.
bool read_part(Ptr comp, Part& p)
{
    const Ptr vt = *reinterpret_cast<const Ptr*>(comp);
    if (vt < g_image_lo || vt >= g_image_hi) return false;
    const Ptr def = *reinterpret_cast<const Ptr*>(comp + kPartDef);
    if (!def) return false;
    for (int i = 0; i < 3; i++) {
        p.pos[i] = *reinterpret_cast<const int*>(comp + kPartPos + 4 * i);
        p.vmin[i] = *reinterpret_cast<const int*>(def + g_def_vmin + 4 * i);
        p.vmax[i] = *reinterpret_cast<const int*>(def + g_def_vmax + 4 * i);
    }
    for (int i = 0; i < 9; i++) p.rot[i] = *reinterpret_cast<const int*>(comp + kPartRot + 4 * i);
    for (int pos : p.pos) if (pos < -100000 || pos > 100000) return false;
    if (!normalise(p.rot)) return false;
    p.mirror = *reinterpret_cast<const uint8_t*>(def + g_def_mirror) & 7;
    p.mass = *reinterpret_cast<const float*>(def + g_def_mass);
    p.surface = vt == g_rudder_vtable;
    if (p.surface) {
        for (int i = 0; i < 3; i++) {
            p.side[i] = *reinterpret_cast<const float*>(def + g_def_side + 4 * i);
            p.chord[i] = *reinterpret_cast<const float*>(def + g_def_chord + 4 * i);
        }
        p.area = *reinterpret_cast<const float*>(def + g_def_area);
        p.aerofoil = *reinterpret_cast<const int*>(def + g_def_kind) == 1;
    }
    return true;
}

// Every part of every body; signature: what they are and where, to see whether anything changed.
bool gather(Ptr vehicle, std::vector<Body>& bodies, uint64_t& signature)
{
    __try {
        const Ptr ring = *reinterpret_cast<const Ptr*>(vehicle);
        const uint32_t bcap = *reinterpret_cast<const uint32_t*>(vehicle + 8), bhead = *reinterpret_cast<const uint32_t*>(vehicle + 0xc),
                       bcount = *reinterpret_cast<const uint32_t*>(vehicle + 0x10);
        if (!bcount || !ring || !bcap || bcount > bcap || bcount > kMaxBodies) return false;
        uint64_t sig = 1469598103934665603ull ^ bcount;
        auto mix = [&](uint64_t x) { sig = (sig ^ x) * 1099511628211ull; };
        bodies.resize(bcount);
        for (uint32_t b = 0; b < bcount; b++) {
            Body& out = bodies[b];
            out.parts.clear();
            const Ptr body = *reinterpret_cast<const Ptr*>(ring + size_t((bhead + b) % bcap) * 8);
            if (!body) continue;
            for (int i = 0; i < 16; i++) {
                out.transform[i] = *reinterpret_cast<const float*>(body + g_body_transform + 4 * i);
                if (!std::isfinite(out.transform[i])) return false;
                uint32_t bits;
                std::memcpy(&bits, &out.transform[i], 4);
                mix(bits);
            }
            const Ptr q = body + g_body_parts;
            const Ptr parts = *reinterpret_cast<const Ptr*>(q);
            const uint32_t cap = *reinterpret_cast<const uint32_t*>(q + 8), head = *reinterpret_cast<const uint32_t*>(q + 0xc),
                           count = *reinterpret_cast<const uint32_t*>(q + 0x10);
            mix(count);
            if (!count) continue;
            if (!parts || !cap || count > cap || count > kMaxParts) return false;
            out.parts.reserve(count);
            for (uint32_t i = 0; i < count; i++) {
                const Ptr comp = *reinterpret_cast<const Ptr*>(parts + size_t((head + i) % cap) * 8);
                Part p;
                if (!comp || !read_part(comp, p)) continue;
                mix(comp ^ *reinterpret_cast<const Ptr*>(comp + kPartDef));
                for (int v : p.pos) mix(uint32_t(v));
                for (int v : p.rot) mix(uint32_t(v));
                out.parts.push_back(p);
            }
        }
        signature = sig;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The centre of lift and centre of mass in the world: the game's centre of mass and vehicle transform this frame.
bool world_centres(Ptr vehicle, const Vec& lift, Vec& lift_world, Vec& mass_world)
{
    __try {
        float com[3] = {};
        if (g_com(vehicle, com) != com) return false;
        const auto* v = reinterpret_cast<const double*>(vehicle + g_vehicle_transform);
        lift_world = {v[0] * lift.x + v[4] * lift.y + v[8] * lift.z + v[12], v[1] * lift.x + v[5] * lift.y + v[9] * lift.z + v[13],
                      v[2] * lift.x + v[6] * lift.y + v[10] * lift.z + v[14]};
        mass_world = {com[0], com[1], com[2]};
        return std::isfinite(lift_world.x + lift_world.y + lift_world.z + mass_world.x + mass_world.y + mass_world.z);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Both draw passes of a frame share one result; the parts are read again a few times a second, and the air forces
// worked out again when they changed.
struct Result {
    Ptr vehicle = 0;
    uint64_t ms = 0, signature = 0;
    bool read = false;
    Lift lift;
    size_t faces = 0, surfaces = 0;
    Flight flight;
};
Result g_result;

bool parts_read(Ptr vehicle, std::vector<Body>& bodies, uint64_t& signature) { return gather(vehicle, bodies, signature); }

const Result& centre(Ptr vehicle)
{
    const uint64_t now = GetTickCount64();
    if (g_result.vehicle == vehicle && now - g_result.ms < 250) return g_result;
    g_result.ms = now;
    static std::vector<Body> bodies;
    uint64_t signature = 0;
    if (!parts_read(vehicle, bodies, signature)) {
        g_result.vehicle = vehicle, g_result.read = false, g_result.lift = Lift{};
        return g_result;
    }
    const Flight flight = g_flight.load(std::memory_order_relaxed);
    if (g_result.vehicle == vehicle && g_result.read && signature == g_result.signature && flight == g_result.flight) return g_result;
    Shape shape;
    Lift lift;
    try {
        if (build(bodies, shape)) lift = centre_of_lift::lift(shape, flight.speed, flight.alpha());
    } catch (...) {
        lift = Lift{};
    }
    g_result.vehicle = vehicle, g_result.signature = signature, g_result.flight = flight, g_result.read = true, g_result.lift = lift;
    g_result.faces = shape.faces.size(), g_result.surfaces = shape.surfaces.size();
    swlog("centre of lift: %zu air faces, %zu wing / fin parts, %.0f N at %.0f m/s (%.0f N from wing parts), at %.2f %.2f %.2f m%s",
          g_result.faces, g_result.surfaces, lift.total, double(flight.speed), lift.wings, lift.centre.x, lift.centre.y, lift.centre.z,
          lift.ok ? "" : " (not shown: too little lift)");
    return g_result;
}

// --- the marker ---------------------------------------------------------------------------------------------------
using Marker = void(__fastcall*)(void*, Ptr, const void*, void*, const double*, const uint32_t*);
Marker g_marker = nullptr;

void __fastcall marker_detour(void* self, Ptr renderer, const void* camera, void* mesh, const double* model, const uint32_t* colour)
{
    g_marker(self, renderer, camera, mesh, model, colour);
    if (!colour || !model || (*colour & 0xffffffu) != kComColour || realistic_aero_loaded()) return;
    bool shown = false;
    Ptr vehicle = 0;
    if (!editor_state(reinterpret_cast<Ptr>(self), shown, vehicle) || !shown) return;
    const Result& r = centre(vehicle);
    Vec lift, mass;
    if (!r.lift.ok || !world_centres(vehicle, r.lift.centre, lift, mass)) return;
    // The model matrix's translation is the centre of mass less the render origin (plus the translucent pass's
    // offset): move it by the world offset from the centre of mass to the centre of lift.
    double moved[16];
    std::memcpy(moved, model, sizeof moved);
    moved[12] += lift.x - mass.x, moved[13] += lift.y - mass.y, moved[14] += lift.z - mass.z;
    const uint32_t tint = (*colour & 0xff000000u) | kLiftColour;
    g_marker(self, renderer, camera, mesh, moved, &tint);
}

// --- the tooltip --------------------------------------------------------------------------------------------------
// The Centre of Mass button's tooltip (its title "CENTRE OF MASS", or Realistic Aero's "VEHICLE CENTRES"), fitted by
// tooltip_fit. Realistic Aero writes its own text into it; then only the panel is fitted.
bool tooltip_rule(const std::string& title, const std::string& body, std::string& new_title, std::string& new_body)
{
    const std::string text = tooltip_text();
    const bool ours = title == "CENTRE OF MASS" || title == kTitle || body == text ||
                      (body.find("Toggle visibility of the vehicle") != std::string::npos && body.find("centre of mass") != std::string::npos);
    if (!ours) return false;
    if (!realistic_aero_loaded()) new_title = kTitle, new_body = text;
    return true;
}
} // namespace

// Switched off at start-up: the status line and the log say why.
bool off(const char* why)
{
    qol::status(qol::centre_of_lift, "unavailable: %s", why);
    swlog("centre of lift: off: %s", why);
    return false;
}

Flight setting()
{
    return {int(swml2::integer(L"general", L"centre_of_lift_speed", 50, 20, 150)), int(swml2::integer(L"general", L"centre_of_lift_angle", 5, 0, 20))};
}
void read_live()
{
    const Flight now = setting();
    if (g_flight.exchange(now) != now) swlog("centre of lift: level flight at %d m/s, nose %d degrees up now (settings)", now.speed, now.angle);
}

bool install()
{
    const auto [speed, angle] = setting();
    g_flight = Flight{speed, angle};
    if (!resolve(kResolveEditor) || !addrs().editor_ok) {
        return off("editor code not recognised");
    }
    g_editor_vtable = addrs().editor_vtable;
    HMODULE exe = GetModuleHandleW(nullptr);
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    g_image_lo = reinterpret_cast<Ptr>(exe), g_image_hi = g_image_lo + nt->OptionalHeader.SizeOfImage;
    const auto* sec = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; i++)
        if (!std::memcmp(sec[i].Name, ".text", 6))
            g_text_lo = g_image_lo + sec[i].VirtualAddress, g_text_hi = g_text_lo + sec[i].Misc.VirtualSize;
    if (!g_text_lo) return off("the game's code section was not found");
    g_rudder_vtable = native_find_vtable("c_scene_vehicle_component_rudder");
    size_t size = 0;
    const uint8_t* force = g_rudder_vtable ? method_with(g_rudder_vtable, kRudderForceSize, &size,
        [](const uint8_t* code, size_t n) { return RudderForce(code, n).found(); }) : nullptr;
    if (!force || !rudder_fields(force, size)) {
        return off("the game's wing code differs from the supported version");
    }
    const Ptr monitor = native_find_vtable("c_scene_vehicle_component_monitor");
    const uint8_t* resize = monitor ? method_with(monitor, kMonitorSizeSize, &size,
        [](const uint8_t* code, size_t n) { return bounds_code(code, n) >= 0; }) : nullptr;
    if (!resize || !voxel_bounds(resize, size)) {
        return off("the game's part size code differs from the supported version");
    }
    g_def_mass = game_field("definition", 0x2b0);
    g_def_chord = game_field("definition", 0xe50);
    g_def_kind = game_field("definition", 0x2cd4);
    // The chord axis sits right before the normal the force code reads.
    if (!g_def_mass || !g_def_chord || !g_def_kind || g_def_chord + 12 != g_def_side) {
        return off("the game's part data differs from the supported version");
    }
    // The centre of mass draw: its preference, its colour, the vehicle, its transform and the call to the centre of
    // mass function with the vehicle. The field displacements are left open and read by vehicle_fields().
    constexpr const char* kComDraw =
        "49 8B 87 ?? ?? 00 00 80 38 00 0F 84 ?? ?? ?? ?? C6 44 24 ?? FF 41 B1 E8 41 B0 40 B2 DA 48 8D 4C 24 ?? E8 ?? ?? ?? ?? "
        "49 8B 97 ?? ?? 00 00 48 81 C2 ?? ?? 00 00 48 8D 8D ?? ?? ?? ?? E8 ?? ?? ?? ?? F2 0F 10 0D ?? ?? ?? ?? "
        "48 8D 8D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 95 ?? ?? ?? ?? 49 8B 8F ?? ?? 00 00 E8";
    const Ptr com_draw = native_find_pattern(kComDraw);
    // The six-argument mesh helper, its whole body with only the call displacement masked.
    const Ptr marker = native_find_pattern(
        "48 83 EC 58 48 8B 84 24 88 00 00 00 0F 57 C0 F3 0F 11 44 24 40 F3 0F 11 44 24 38 C6 44 24 30 00 48 89 44 24 28 "
        "48 8B 84 24 80 00 00 00 48 89 44 24 20 E8 ?? ?? ?? ?? 48 83 C4 58 C3");
    if (!com_draw || !marker) {
        return off("the game's centre of mass draw differs from the supported version");
    }
    size_t call = 0;
    for (const char* p = kComDraw; *p; p++) if (*p != ' ' && (p[1] == ' ' || !p[1])) call++;
    const Ptr after = com_draw + call + 4;
    int32_t rel;
    std::memcpy(&rel, reinterpret_cast<const void*>(com_draw + call), 4);
    g_com = reinterpret_cast<ComFn>(after + rel);
    if (!vehicle_fields(com_draw, reinterpret_cast<Ptr>(g_com))) {
        return off("the game's vehicle data differs from the supported version");
    }
    if (!hook_address(marker, reinterpret_cast<void*>(&marker_detour), reinterpret_cast<void**>(&g_marker))) {
        return off("could not hook the centre of mass draw");
    }
    tooltip_fit::add(&tooltip_rule);
    settings_follow(&read_live);
    qol::status(qol::centre_of_lift, "on");
    swlog("centre of lift: blue marker with the Centre of Mass button, level flight at %d m/s, nose %d degrees up (wing area +0x%x, "
          "normal +0x%x, flags +0x%x)", speed, angle, g_def_area, g_def_side, g_def_mirror);
    return true;
}
} // namespace centre_of_lift

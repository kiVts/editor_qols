#include "build_area.h"
#include "area_limits.h"
#include "native_patterns.h"
#include "column/editor_column.h"
#include "qol_status.h"
#include "build_time/native_patterns.h"
#include "spawn_info/native_patterns.h"
#include "preserving_thunk.h"
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "resolve.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <string>

// Build Outside Bench. A toggle under Editor Warnings in the editor's right-hand column. On, the editor's workbench
// size (the box every placement, paste, Move tool and symmetry plane is held in) becomes the 512-block hard limit
// (limits.h), the fit tests also hold every voxel inside the vehicle's own voxel octree, the camera may go as far,
// and the workbench outline is drawn as well as the limit. Off is the game's own workbench.
// A vehicle bigger than the workbench, loaded or taken back to the workbench, turns it on instead of being thrown
// away. A press doesn't turn it off while the vehicle is bigger than the workbench or any part is outside
// it: the game's own part fit test, run on every part with the workbench's size.
namespace build_area {
namespace {
using Ptr = uintptr_t;

// Editor fields, read out of the patterns at install (see native_patterns.h).
size_t f_bench_blocks = 0; // float x, y, z: workbench size in blocks
size_t f_offset = 0;      // double x, y, z: the vehicle's place on the bench, metres
size_t f_vehicle = 0;
size_t f_body_parts = 0;
constexpr size_t kPartPosition = 0x18;
constexpr uint32_t kMaxBodies = 1024, kMaxParts = 400000;
constexpr const char* kTitle = "BUILD OUTSIDE BENCH";
constexpr const char* kBody = "Build past the edges of the workbench, up to 254 blocks from the middle in every direction.";

using FitComponent = uint64_t (*)(Ptr editor, Ptr part, Ptr position);
using EditRequest = void (*)(Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr);
using BoundsBlocks = void (*)(Ptr vehicle, double* out);
using FitVoxel = uint64_t (*)(Ptr editor, Ptr voxel);
using EnterBoundsDone = void (*)(Ptr editor);
using VehicleBounds = void (*)(Ptr vehicle, double* out);
using BenchOutline = void (*)(Ptr editor, Ptr draw, Ptr centre, const float* size);
using CameraClamp = void (*)(Ptr editor, Ptr input, Ptr scene);
using Load = uint64_t (*)(Ptr editor, Ptr app, Ptr state, Ptr path, uint64_t kind);

struct Natives {
    VehicleBounds vehicle_bounds{};
} g;
FitComponent original_fit_component{};
EditRequest original_edit_request{};
BoundsBlocks original_bounds_blocks{};
thread_local bool in_edit_request = false;
FitVoxel original_fit_voxel{};
EnterBoundsDone original_enter_bounds_done{};
BenchOutline original_bench_outline{};
CameraClamp original_camera_clamp{};
Load original_load{};

Ptr image_begin = 0, image_end = 0;
Ptr vt_editor = 0;
int32_t scene_grid = 0, grid_size = 0; // from camera_grid

// State. Every hook runs on the game's main thread; the button press only sets a flag for the editor's frame.
std::atomic<bool> on{false}, want_press{false}, faulted{false};
Size3 bench{};          // the workbench size the editor copied at its last enter
Ptr bench_editor = 0;   // which editor that was

// ---- guarded memory ------------------------------------------------------------------------------
bool read_raw(void* out, Ptr from, size_t size) {
    if (!from) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(from), size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool rd(Ptr at, T& out) { return read_raw(&out, at, sizeof(T)); }
template <class T> T rd_or(Ptr at, T fallback = {}) { T v{}; return rd(at, v) ? v : fallback; }
bool in_image(Ptr p) { return p >= image_begin && p < image_end; }

Ptr find(const char* name) { // the first form that matches (a name can have two)
    for (const auto& p : patterns::all)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = native_find_pattern(p.bytes)) return at;
    swlog("build outside bench: game code \"%s\" not found (game updated?)", name);
    return 0;
}

// ---- the editor's limit --------------------------------------------------------------------------
Size3 read_size(Ptr editor) {
    Size3 s{};
    rd(editor + f_bench_blocks, s);
    return s;
}
void write_size(Ptr editor, const Size3& s) { std::memcpy(reinterpret_cast<void*>(editor + f_bench_blocks), &s, sizeof s); }
bool is_editor(Ptr editor) { return editor && rd_or<Ptr>(editor) == vt_editor; }

// The vehicle's box in metres; false without a vehicle or bodies.
bool measure(Ptr editor, double bounds[6]) {
    const Ptr vehicle = rd_or<Ptr>(editor + f_vehicle);
    std::memset(bounds, 0, 6 * sizeof(double));
    if (!vehicle) return false;
    g.vehicle_bounds(vehicle, bounds);
    return valid_bounds(bounds) && !(bounds[0] == 0 && bounds[3] == 0 && bounds[1] == 0 && bounds[4] == 0);
}
// Any part outside the workbench: the game's fit test for each part at its own place, with the workbench's size (the
// editor's size swapped for the test, as the fit hooks do). 1 outside, 0 all inside, -1 a fault.
int scan_parts(Ptr editor, Ptr vehicle) {
    __try {
        const Ptr bodies = *reinterpret_cast<const Ptr*>(vehicle);
        const uint32_t bcap = *reinterpret_cast<const uint32_t*>(vehicle + 8), bhead = *reinterpret_cast<const uint32_t*>(vehicle + 0xc),
                       bcount = *reinterpret_cast<const uint32_t*>(vehicle + 0x10);
        if (!bcount) return 0;
        if (!bodies || !bcap || bcount > bcap || bcount > kMaxBodies) return -1;
        for (uint32_t b = 0; b < bcount; b++) {
            const Ptr body = *reinterpret_cast<const Ptr*>(bodies + size_t((bhead + b) % bcap) * 8);
            if (!body) continue;
            const Ptr q = body + f_body_parts;
            const Ptr parts = *reinterpret_cast<const Ptr*>(q);
            const uint32_t cap = *reinterpret_cast<const uint32_t*>(q + 8), head = *reinterpret_cast<const uint32_t*>(q + 0xc),
                           count = *reinterpret_cast<const uint32_t*>(q + 0x10);
            if (!count) continue;
            if (!parts || !cap || count > cap || count > kMaxParts) return -1;
            for (uint32_t i = 0; i < count; i++) {
                const Ptr part = *reinterpret_cast<const Ptr*>(parts + size_t((head + i) % cap) * 8);
                if (part && in_image(*reinterpret_cast<const Ptr*>(part)) &&
                    !(original_fit_component(editor, part, part + kPartPosition) & 0xff)) return 1;
            }
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool parts_outside_bench(Ptr editor) {
    const Ptr vehicle = rd_or<Ptr>(editor + f_vehicle);
    if (editor != bench_editor || !vehicle || !plausible_bench(bench)) return false;
    const Size3 size = read_size(editor);
    write_size(editor, bench);
    const int outside = scan_parts(editor, vehicle);
    write_size(editor, size);
    return outside != 0; // a fault counts as outside: never shrink the limit under parts it can't check
}
bool must_stay_on(Ptr editor) { return parts_outside_bench(editor); }

// The editor's limit follows the toggle.
void sync(Ptr editor) {
    if (editor != bench_editor) return;
    const Size3 want = on ? kHard : bench;
    if (!same(read_size(editor), want)) write_size(editor, want);
}
// A vehicle bigger than the workbench (but inside the hard limit) turns the toggle on, so the game keeps it.
void follow_vehicle(Ptr editor, const char* when) {
    if (on || editor != bench_editor) return;
    double bounds[6];
    if (!measure(editor, bounds) || !exceeds(bounds, bench) || exceeds(bounds, kHard)) return;
    on = true;
    swlog("build outside bench: on (%s a vehicle of %.0f x %.0f x %.0f blocks, bigger than the %.0f x %.0f x %.0f "
          "workbench)", when, (bounds[3] - bounds[0]) * 4, (bounds[4] - bounds[1]) * 4, (bounds[5] - bounds[2]) * 4,
          bench.x, bench.y, bench.z);
}

// ---- fit tests -----------------------------------------------------------------------------------
// While on (the limit is the hard box), a fit also needs the voxels inside the hard box around the vehicle's own grid
// origin: the same native test with the vehicle's place on the bench taken as zero.
template <class F> uint64_t in_vehicle_grid(Ptr editor, F test) {
    double offset[3]{};
    rd(editor + f_offset, offset);
    if (offset[0] == 0 && offset[1] == 0 && offset[2] == 0) return 1;
    auto* at = reinterpret_cast<double*>(editor + f_offset);
    const Size3 size = read_size(editor);
    at[0] = at[1] = at[2] = 0;
    write_size(editor, kHard);
    const uint64_t fits = test();
    std::memcpy(at, offset, sizeof offset);
    write_size(editor, size);
    return fits;
}
uint64_t fit_component_hook(Ptr editor, Ptr part, Ptr position) {
    const uint64_t fits = original_fit_component(editor, part, position);
    if (!on || !(fits & 0xff) || !is_editor(editor)) return fits;
    return in_vehicle_grid(editor, [&] { return original_fit_component(editor, part, position); });
}
uint64_t fit_voxel_impl(Ptr editor, Ptr voxel) { // behind the register-preserving thunk
    const uint64_t fits = original_fit_voxel(editor, voxel);
    if (!on || !(fits & 0xff) || !is_editor(editor)) return fits;
    return in_vehicle_grid(editor, [&] { return original_fit_voxel(editor, voxel); });
}

void enter_bounds_done_hook(Ptr editor) {
    original_enter_bounds_done(editor);
    if (faulted || !is_editor(editor)) return;
    const Size3 now = read_size(editor);
    if (!same(now, kHard) && plausible_bench(now) && (editor != bench_editor || !same(now, bench))) {
        bench = now;
        bench_editor = editor;
        swlog("build outside bench: workbench %.0f x %.0f x %.0f blocks", bench.x, bench.y, bench.z);
    }
    follow_vehicle(editor, "editing");
    sync(editor);
}
uint64_t load_hook(Ptr editor, Ptr app, Ptr state, Ptr path, uint64_t kind) {
    const bool ours = !faulted && is_editor(editor) && editor == bench_editor;
    const bool was_on = on;
    if (ours && !was_on) write_size(editor, kHard); // let the game's size test take a vehicle up to the hard limit
    const uint64_t result = original_load(editor, app, state, path, kind);
    if (ours) {
        const uint32_t code = uint32_t(result);
        if (!was_on && (code == 0 || code == 3)) follow_vehicle(editor, "loaded");
        sync(editor);
    }
    return result;
}
void camera_clamp_hook(Ptr editor, Ptr input, Ptr scene) {
    if (faulted || !is_editor(editor) || editor != bench_editor) return original_camera_clamp(editor, input, scene);
    if (want_press.exchange(false)) {
        const bool stay = on && must_stay_on(editor);
        on = after_press(on, stay);
        swlog("build outside bench: %s", on ? (stay ? "stays on (locked: the vehicle doesn't fit the workbench)" : "on")
                                             : "off");
    }
    sync(editor);
    const Ptr grid = on ? rd_or<Ptr>(scene + scene_grid) : 0;
    float saved[3]{};
    if (!grid || !rd(grid + grid_size, saved)) return original_camera_clamp(editor, input, scene);
    const float hard[3] = {kHardBlocks * kMetresPerBlock, kHardBlocks * kMetresPerBlock, kHardBlocks * kMetresPerBlock};
    std::memcpy(reinterpret_cast<void*>(grid + grid_size), hard, sizeof hard); // the camera may go as far as the limit
    original_camera_clamp(editor, input, scene);
    std::memcpy(reinterpret_cast<void*>(grid + grid_size), saved, sizeof saved);
}
void bench_outline_hook(Ptr editor, Ptr draw, Ptr centre, const float* size) {
    original_bench_outline(editor, draw, centre, size);
    if (on && !faulted && editor == bench_editor && same(read_size(editor), kHard)) {
        const Size3 outline = outline_metres(bench);
        original_bench_outline(editor, draw, centre, &outline.x); // the workbench itself, inside the limit
    }
}

// Taking a vehicle back to its workbench (B): the server does nothing for a vehicle with a side as big as the
// workbench or bigger. Inside that request the vehicle's box is only used for that refusal: a vehicle inside the hard
// limit is reported as a point, so it goes back to the workbench (the editor then keeps it, see follow_vehicle);
// one past the hard limit keeps its box and stays refused, as before.
void edit_request_hook(Ptr a1, Ptr a2, Ptr a3, Ptr a4, Ptr a5, Ptr a6, Ptr a7, Ptr a8, Ptr a9, Ptr a10, Ptr a11, Ptr a12) {
    in_edit_request = true;
    original_edit_request(a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
    in_edit_request = false;
}
void bounds_blocks_hook(Ptr vehicle, double* out) {
    original_bounds_blocks(vehicle, out);
    if (!in_edit_request || faulted || !out) return;
    for (int i = 0; i < 3; ++i)
        if (!(out[i] <= out[i + 3]) || !(out[i + 3] - out[i] < double(kHardBlocks) - 3)) return; // empty, or past the limit
    for (int i = 0; i < 3; ++i) out[i + 3] = out[i];
}

// The editor and vehicle fields, out of the patterns: the fit tests must read the same workbench size (x, y, z side by
// side) and the same place on the bench (3 doubles); the part walk names the vehicle editor enter's rebuild reads.
bool editor_fields(Ptr fit_component, Ptr fit_voxel, Ptr enter_bounds_done) {
    namespace sp = spawn_info::patterns;
    auto at = [](Ptr p, int off) { return size_t(rd_or<uint32_t>(p + off)); };
    const size_t size = at(fit_component, patterns::kFitSizeX), offset = at(fit_component, patterns::kFitOffsetX);
    const size_t vehicle = at(enter_bounds_done, patterns::kEnterVehicle);
    const Ptr walk = native_find_pattern(sp::parts_loop);
    if (!walk) return false;
    const size_t parts = at(walk, sp::parts_loop_data);
    const bool ok = at(fit_component, patterns::kFitSizeY) == size + 4 && at(fit_component, patterns::kFitSizeZ) == size + 8 &&
        at(fit_component, patterns::kFitOffsetY) == offset + 8 && at(fit_component, patterns::kFitOffsetZ) == offset + 16 &&
        at(fit_voxel, patterns::kVoxelSizeX) == size && at(fit_voxel, patterns::kVoxelSizeY) == size + 4 &&
        at(fit_voxel, patterns::kVoxelSizeZ) == size + 8 && at(fit_voxel, patterns::kVoxelOffsetX) == offset &&
        at(walk, sp::parts_loop_vehicle) == vehicle && at(walk, sp::parts_loop_cap) == parts + 8 &&
        at(walk, sp::parts_loop_head) == parts + 0xc && at(walk, sp::parts_loop_count) == parts + 0x10;
    for (size_t v : {size, offset, vehicle, parts})
        if (v < 8 || v >= 0x10000 || v % 4) return false;
    if (!ok) return false;
    f_bench_blocks = size, f_offset = offset, f_vehicle = vehicle, f_body_parts = parts;
    return true;
}

template <class F> bool detour(Ptr at, F hook, F& original) {
    return hook_address(at, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(&original));
}
} // namespace

bool install() {
    if (dedicated_server()) {
        qol::status(qol::build_area, "not on a dedicated server");
        return false;
    }
    image_begin = game_base();
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image_begin);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image_begin + dos->e_lfanew);
    image_end = image_begin + nt->OptionalHeader.SizeOfImage;

    const Ptr fit_component = find("fit_component"), fit_voxel = find("fit_voxel");
    const Ptr enter_bounds_done = find("enter_bounds_done"), outline = find("bench_outline");
    const Ptr camera = find("camera_clamp"), camera_grid = find("camera_grid");
    Ptr load = native_find_pattern(build_time::patterns::editor_load_1_15_28); // Build Time hooks it too (chained)
    if (!load) load = native_find_pattern(build_time::patterns::editor_load);
    const Ptr edit_request = find("edit_request"), bounds_blocks = find("bounds_blocks");
    g.vehicle_bounds = reinterpret_cast<VehicleBounds>(find("vehicle_bounds"));
    vt_editor = native_find_vtable("c_game_state_vehicle_editor");
    if (!fit_component || !fit_voxel || !enter_bounds_done || !outline || !camera || !camera_grid || !load ||
        !g.vehicle_bounds || !vt_editor) {
        qol::status(qol::build_area, "unavailable: the game's editor code differs from the supported version");
        return false;
    }
    // The camera's workbench read must sit in the camera function where the patterns' builds have it.
    int32_t scene_disp = 0, size_disp = 0;
    const bool grid_ok = camera_grid == camera + patterns::kCameraGridAt &&
        rd(camera_grid + patterns::kCameraGridScene, scene_disp) && rd(camera_grid + patterns::kCameraGridSize, size_disp) &&
        scene_disp > 0 && scene_disp < 0x100000 && size_disp > 0 && size_disp < 0x1000;
    const bool fields_ok = editor_fields(fit_component, fit_voxel, enter_bounds_done);
    if (!grid_ok || !fields_ok) {
        swlog("build outside bench: camera read %d, editor fields %d", grid_ok, fields_ok);
        qol::status(qol::build_area, "unavailable: the game's editor code differs from the supported version");
        return false;
    }
    scene_grid = scene_disp;
    grid_size = size_disp;
    // Its button in the editor's right-hand column (editor_column).
    if (!editor_column::install("build outside bench")) {
        qol::status(qol::build_area, "unavailable: the game's editor column differs from the supported version");
        return false;
    }
    void* voxel_thunk = preserving_thunk::build(reinterpret_cast<const void*>(&fit_voxel_impl));
    if (!voxel_thunk) {
        qol::status(qol::build_area, "unavailable: no memory for its hooks");
        return false;
    }
    if (!detour(fit_component, &fit_component_hook, original_fit_component) ||
        !hook_address(fit_voxel, voxel_thunk, reinterpret_cast<void**>(&original_fit_voxel)) ||
        !detour(enter_bounds_done, &enter_bounds_done_hook, original_enter_bounds_done) ||
        !detour(load, &load_hook, original_load) || !detour(camera, &camera_clamp_hook, original_camera_clamp) ||
        !detour(outline, &bench_outline_hook, original_bench_outline)) {
        faulted = true; // hooks already made stay in place and pass every call on
        qol::status(qol::build_area, "unavailable: could not hook the editor");
        return false;
    }
    editor_column::Row row;
    row.icon = "resize"; // the game's icon of the selection tool's Resize Grid
    row.title = kTitle;
    row.body = kBody;
    row.pressed = [] { want_press = true; };
    row.lit = [] { return on.load(); };
    row.failed = [] {
        faulted = true;
        on = false;
        sync(bench_editor);
        qol::status(qol::build_area, "unavailable: the game's editor buttons differ from the supported version");
    };
    editor_column::add(row);
    // Taking a big vehicle back to the workbench: optional, the rest works without it.
    const bool returns = edit_request && bounds_blocks && detour(edit_request, &edit_request_hook, original_edit_request) &&
                         detour(bounds_blocks, &bounds_blocks_hook, original_bounds_blocks);
    if (!returns) swlog("build outside bench: taking a vehicle bigger than the workbench back to it stays off");
    swlog("build outside bench: ready (hard limit %.0f blocks, scene workbench +%#x, size +%#x, big vehicles back to the "
          "workbench %s)", kHardBlocks, scene_grid, grid_size, returns ? "on" : "off");
    qol::status(qol::build_area, "on");
    return true;
}
} // namespace build_area

#include "build_area.h"
#include "area_limits.h"
#include "native_patterns.h"
#include "qol_status.h"
#include "settings_copy/native_patterns.h"
#include "build_time/native_patterns.h"
#include "spawn_info/native_patterns.h"
#include "native_ui_signatures.h"
#include "preserving_thunk.h"
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "resolve.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <cstring>
#include <string>
#include <unordered_map>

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
constexpr size_t kY = 0x0c, kWidth = 0x10, kHeight = 0x14, kVisible = 0x1c, kChildren = 0x30;
constexpr size_t kBoxColumn = 0x60, kColumnBackground = 0x58, kColumnLast = 0xa8;
constexpr float kPitch = 0.14f;
constexpr size_t kEnabled = 0xa0, kHovered = 0x1d, kToggleState = 0x100;
constexpr size_t kSlotRelease = 18, kSlotRoundedResize = 34, kSlotUpdate = 3, kVtableCopySlots = 64;
constexpr uint32_t kTooltipColor = 0xff27292a;

struct GameString { char* data; uint32_t len, cap; };
struct Ring { Ptr data; uint32_t capacity, head, count; };

using FitComponent = uint64_t (*)(Ptr editor, Ptr part, Ptr position);
using EditRequest = void (*)(Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr);
using BoundsBlocks = void (*)(Ptr vehicle, double* out);
using FitVoxel = uint64_t (*)(Ptr editor, Ptr voxel);
using EnterBoundsDone = void (*)(Ptr editor);
using VehicleBounds = void (*)(Ptr vehicle, double* out);
using BenchOutline = void (*)(Ptr editor, Ptr draw, Ptr centre, const float* size);
using CameraClamp = void (*)(Ptr editor, Ptr input, Ptr scene);
using Load = uint64_t (*)(Ptr editor, Ptr app, Ptr state, Ptr path, uint64_t kind);
using ToggleButton = Ptr (*)(Ptr unused, float x, float y, uint32_t anchor, GameString* icon, uint32_t event,
                             uint32_t kind, Ptr bound);
using AddChild = Ptr (*)(Ptr parent, Ptr context, Ptr child);
using Release = void (*)(Ptr self, Ptr input, Ptr context, Ptr events);
using BoxUpdate = void (*)(Ptr box, Ptr traversal, Ptr context, Ptr extra);
using RoundedResize = void (*)(Ptr self, Ptr context, float width, float height);
using Reserve = void (*)(GameString*, uint32_t);
using GameNew = Ptr (*)(size_t);
using CapsuleTooltip = Ptr (*)(Ptr self, float, float, float, float, uint32_t color, int32_t style);
using AttachTooltip = Ptr (*)(Ptr button, Ptr context, Ptr capsule);
using ToolTooltip = Ptr (*)(Ptr self, GameString* title, GameString* body, float width);
using TooltipContent = void (*)(Ptr capsule, Ptr context, Ptr content);
using StateSet = void (*)(Ptr state, uint8_t on);
using StateGet = uint8_t (*)(Ptr state);

struct Natives {
    VehicleBounds vehicle_bounds{};
    ToggleButton toggle_button{};
    AddChild add_child{};
    RoundedResize rounded_resize{};
    Reserve reserve{};
    GameNew game_new{};
    CapsuleTooltip capsule_tooltip{};
    AttachTooltip attach_tooltip{};
    ToolTooltip tool_tooltip{};
    TooltipContent tooltip_content{};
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
BoxUpdate original_box_update{};
Release original_release{};

Ptr image_begin = 0, image_end = 0;
Ptr vt_editor = 0, vt_toggle = 0, vt_rounded = 0;
int32_t scene_grid = 0, grid_size = 0; // from camera_grid

// State. Every hook runs on the game's main thread; the button press only sets a flag for the editor's frame.
std::atomic<bool> on{false}, want_press{false}, faulted{false};
Size3 bench{};          // the workbench size the editor copied at its last enter
Ptr bench_editor = 0;   // which editor that was
float column_pad = -1;  // the column's height under its last toggle (0.165 on the stock layout)
std::unordered_map<Ptr, float> box_base_y; // each settings box's own y, before the column moved up

struct VtableCopy {
    std::array<Ptr, kVtableCopySlots + 1> slots{};
    Ptr table() { return reinterpret_cast<Ptr>(&slots[1]); }
} button_table;
bool button_table_ready = false;

// ---- guarded memory ------------------------------------------------------------------------------
bool read_raw(void* out, Ptr from, size_t size) {
    if (!from) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(from), size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool rd(Ptr at, T& out) { return read_raw(&out, at, sizeof(T)); }
template <class T> T rd_or(Ptr at, T fallback = {}) { T v{}; return rd(at, v) ? v : fallback; }
bool in_image(Ptr p) { return p >= image_begin && p < image_end; }

std::string type_name(Ptr table) {
    if (!in_image(table)) return {};
    Ptr col = rd_or<Ptr>(table - 8);
    uint32_t signature = 0, type_rva = 0, self_rva = 0;
    if (!in_image(col) || !rd(col, signature) || signature != 1 || !rd(col + 12, type_rva) || !rd(col + 20, self_rva) ||
        image_begin + self_rva != col) return {};
    char buffer[160]{};
    if (!read_raw(buffer, image_begin + type_rva + 0x10, sizeof buffer - 1)) return {};
    return buffer;
}
bool is_column(Ptr object) {
    static Ptr known = 0;
    const Ptr table = rd_or<Ptr>(object);
    if (!table) return false;
    if (table == known) return true;
    const std::string name = type_name(table);
    if (name != ".?AUsettings_box@c_ui_vehicle_editor_settings_box@@" &&
        name != ".?AVsettings_box@c_ui_vehicle_editor_settings_box@@") return false;
    known = table;
    return true;
}

Ptr find(const char* name) { // the first form that matches (a name can have two)
    for (const auto& p : patterns::all)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = native_find_pattern(p.bytes)) return at;
    swlog("build outside bench: game code \"%s\" not found (game updated?)", name);
    return 0;
}
Ptr shared(const char* name) {
    for (const auto& p : esc::patterns::all) // the first form that matches (a name can have two)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = native_find_pattern(p.bytes)) return at;
    for (const auto& p : esc::patterns::all)
        if (!std::strcmp(p.name, name)) {
            const Ptr at = native_find_pattern(p.bytes);
            if (!at) swlog("build outside bench: game code \"%s\" not found (game updated?)", name);
            return at;
        }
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

bool state_interface_ok(Ptr secondary_table) {
    uint8_t set[4]{}, get[5]{};
    return read_raw(set, rd_or<Ptr>(secondary_table), 4) && read_raw(get, rd_or<Ptr>(secondary_table + 8), 5) &&
        !std::memcmp(set, "\x88\x51\x28\xC3", 4) &&
        (!std::memcmp(get, "\x0F\xB6\x41\x28\xC3", 5) || !std::memcmp(get, "\x8A\x41\x28\xC3", 4));
}
// ---- the button ----------------------------------------------------------------------------------
GameString make_string(const char* text) {
    GameString s{};
    const auto n = uint32_t(std::strlen(text));
    g.reserve(&s, n + 1);
    if (!s.data || s.cap < n + 1) return {};
    std::memcpy(s.data, text, n + 1);
    s.len = n;
    return s;
}
Ptr child_with_table(Ptr parent, Ptr table) {
    Ring ring{};
    if (!rd(parent + kChildren, ring) || ring.count > ring.capacity || ring.count > 4096 || (ring.count && !ring.data))
        return 0;
    for (uint32_t i = 0; i < ring.count; ++i) {
        const Ptr child = rd_or<Ptr>(ring.data + (uint64_t(ring.head) + i) % ring.capacity * 8);
        if (child && rd_or<Ptr>(child) == table) return child;
    }
    return 0;
}
// The button's own release: the native one flips a toggle only for buttons with an editor event, and this one has
// none (it isn't the editor's), so a click is the same test made here.
void release_hook(Ptr self, Ptr input, Ptr context, Ptr events) {
    const bool click = rd_or<uint8_t>(self + kEnabled) && rd_or<uint8_t>(self + kHovered);
    original_release(self, input, context, events);
    if (click) want_press = true;
}
bool prepare_table() {
    if (button_table_ready) return true;
    for (size_t i = 0; i <= kVtableCopySlots; ++i)
        if (!rd(vt_toggle - 8 + i * 8, button_table.slots[i])) return false;
    button_table.slots[1 + kSlotRelease] = reinterpret_cast<Ptr>(&release_hook);
    return button_table_ready = true;
}
Ptr make_button(Ptr column, Ptr context, float y) {
    auto icon = make_string("resize"); // the game's icon of the selection tool's Resize Grid
    if (!icon.data) return 0;
    const Ptr button = g.toggle_button(0, 0.f, y, 2 /*top right, as the column's own*/, &icon, 0 /*no editor event*/,
                                       3, 0);
    if (!button || rd_or<Ptr>(button) != vt_toggle) return 0;
    g.add_child(column, context, button);
    // A tooltip to the left, made as the column makes its own.
    const Ptr capsule = g.game_new(0xa8);
    g.capsule_tooltip(capsule, 0.021f, -0.07f, 0.f, 0.f, kTooltipColor, 2);
    const Ptr tooltip = g.attach_tooltip(button, context, capsule);
    const Ptr content = g.game_new(0xa0);
    auto title = make_string(kTitle);
    auto body = make_string(kBody);
    g.tool_tooltip(content, &title, &body, 0.56f);
    g.tooltip_content(tooltip, context, content);
    *reinterpret_cast<Ptr*>(button) = button_table.table();
    swlog("build outside bench: button added at y %.3f", y);
    return button;
}
void set_float(Ptr at, float value) {
    if (rd_or<float>(at) != value) *reinterpret_cast<float*>(at) = value;
}
// The column gets one more row: it grows by one pitch (its background with it, through the rounded rectangle's own
// size method so the drawn shape follows) and the settings box, centred on the right edge, moves up by half a pitch,
// so the column's bottom stays where it was. Absolute values, every update.
void update_column(Ptr box, Ptr context) {
    const Ptr column = rd_or<Ptr>(box + kBoxColumn);
    if (!column || !is_column(column)) return;
    const Ptr last = rd_or<Ptr>(column + kColumnLast), background = rd_or<Ptr>(column + kColumnBackground);
    if (!last || rd_or<Ptr>(last) != vt_toggle || !background || rd_or<Ptr>(background) != vt_rounded) return;
    Ptr button = child_with_table(column, button_table.table());
    if (!button) {
        const float last_y = rd_or<float>(last + kY), height = rd_or<float>(column + kHeight);
        if (column_pad < 0) column_pad = height + last_y; // 1.45 - 1.285 on the stock layout
        if (!(column_pad > 0.f && column_pad < 0.5f)) return;
        box_base_y[box] = rd_or<float>(box + kY);
        button = make_button(column, context, last_y - kPitch);
        if (!button || !state_interface_ok(rd_or<Ptr>(button + kToggleState))) {
            if (button) *reinterpret_cast<uint8_t*>(button + kVisible) = 0; // no dead button on screen
            faulted = true;
            on = false;
            sync(bench_editor);
            qol::status(qol::build_area, "unavailable: the game's editor buttons differ from the supported version");
            return;
        }
    }
    const float height = -rd_or<float>(button + kY) + column_pad;
    if (rd_or<float>(background + kHeight) != height)
        g.rounded_resize(background, context, rd_or<float>(background + kWidth), height);
    set_float(column + kHeight, height);
    set_float(box + kHeight, height);
    if (auto base = box_base_y.find(box); base != box_base_y.end()) set_float(box + kY, base->second + kPitch / 2);
    const Ptr state = button + kToggleState;
    const Ptr state_table = rd_or<Ptr>(state);
    auto get = reinterpret_cast<StateGet>(rd_or<Ptr>(state_table + 8));
    auto set = reinterpret_cast<StateSet>(rd_or<Ptr>(state_table));
    if (in_image(reinterpret_cast<Ptr>(get)) && in_image(reinterpret_cast<Ptr>(set)) && (get(state) != 0) != on)
        set(state, on ? 1 : 0);
}
void box_update_hook(Ptr box, Ptr traversal, Ptr context, Ptr extra) {
    if (!faulted) update_column(box, context);
    original_box_update(box, traversal, context, extra);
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
    const Ptr release = find("toggle_release"), box_update = find("box_update");
    Ptr load = native_find_pattern(build_time::patterns::editor_load_1_15_28); // Build Time hooks it too (chained)
    if (!load) load = native_find_pattern(build_time::patterns::editor_load);
    const Ptr edit_request = find("edit_request"), bounds_blocks = find("bounds_blocks");
    g.vehicle_bounds = reinterpret_cast<VehicleBounds>(find("vehicle_bounds"));
    g.toggle_button = reinterpret_cast<ToggleButton>(find("toggle_button"));
    g.add_child = reinterpret_cast<AddChild>(find("add_child"));
    g.reserve = reinterpret_cast<Reserve>(shared("string_reserve"));
    g.game_new = reinterpret_cast<GameNew>(shared("game_new"));
    g.capsule_tooltip = reinterpret_cast<CapsuleTooltip>(shared("capsule_tooltip"));
    g.attach_tooltip = reinterpret_cast<AttachTooltip>(shared("attach_tooltip"));
    g.tool_tooltip = reinterpret_cast<ToolTooltip>(shared("tool_tooltip"));
    g.tooltip_content = reinterpret_cast<TooltipContent>(shared("tooltip_content"));
    Ptr rounded_resize = 0;
    for (const auto& s : kNativeUiSignatures)
        if (!std::strcmp(s.name, "rounded_resize")) rounded_resize = native_find_pattern(s.pattern);
    vt_editor = native_find_vtable("c_game_state_vehicle_editor");
    vt_toggle = native_find_vtable("c_ui_element_point_button_toggle");
    vt_rounded = native_find_vtable("c_ui_element_rounded_rectangle");
    const Ptr vt_box = native_find_vtable("c_ui_vehicle_editor_settings_box");
    if (!fit_component || !fit_voxel || !enter_bounds_done || !outline || !camera || !camera_grid || !release ||
        !box_update || !load || !g.vehicle_bounds || !g.toggle_button || !g.add_child || !g.reserve || !g.game_new ||
        !g.capsule_tooltip || !g.attach_tooltip || !g.tool_tooltip || !g.tooltip_content || !rounded_resize ||
        !vt_editor || !vt_toggle || !vt_rounded || !vt_box) {
        qol::status(qol::build_area, "unavailable: the game's editor code differs from the supported version");
        return false;
    }
    // The classes' own slots must be the functions the patterns found, and the camera's workbench read must sit in
    // the camera function where the patterns' builds have it.
    int32_t scene_disp = 0, size_disp = 0;
    const bool release_ok = rd_or<Ptr>(vt_toggle + kSlotRelease * 8) == release;
    const bool update_ok = rd_or<Ptr>(vt_box + kSlotUpdate * 8) == box_update;
    const bool resize_ok = rd_or<Ptr>(vt_rounded + kSlotRoundedResize * 8) == rounded_resize;
    const bool grid_ok = camera_grid == camera + patterns::kCameraGridAt &&
        rd(camera_grid + patterns::kCameraGridScene, scene_disp) && rd(camera_grid + patterns::kCameraGridSize, size_disp) &&
        scene_disp > 0 && scene_disp < 0x100000 && size_disp > 0 && size_disp < 0x1000;
    const bool fields_ok = editor_fields(fit_component, fit_voxel, enter_bounds_done);
    if (!release_ok || !update_ok || !resize_ok || !grid_ok || !fields_ok) {
        swlog("build outside bench: slots %d %d %d, camera read %d, editor fields %d", release_ok, update_ok, resize_ok,
              grid_ok, fields_ok);
        qol::status(qol::build_area, "unavailable: the game's editor code differs from the supported version");
        return false;
    }
    scene_grid = scene_disp;
    grid_size = size_disp;
    g.rounded_resize = reinterpret_cast<RoundedResize>(rounded_resize);
    original_release = reinterpret_cast<Release>(release);
    void* voxel_thunk = preserving_thunk::build(reinterpret_cast<const void*>(&fit_voxel_impl));
    if (!voxel_thunk || !prepare_table()) {
        qol::status(qol::build_area, "unavailable: no memory for its hooks");
        return false;
    }
    if (!detour(fit_component, &fit_component_hook, original_fit_component) ||
        !hook_address(fit_voxel, voxel_thunk, reinterpret_cast<void**>(&original_fit_voxel)) ||
        !detour(enter_bounds_done, &enter_bounds_done_hook, original_enter_bounds_done) ||
        !detour(load, &load_hook, original_load) || !detour(camera, &camera_clamp_hook, original_camera_clamp) ||
        !detour(outline, &bench_outline_hook, original_bench_outline) ||
        !detour(box_update, &box_update_hook, original_box_update)) {
        faulted = true; // hooks already made stay in place and pass every call on
        qol::status(qol::build_area, "unavailable: could not hook the editor");
        return false;
    }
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

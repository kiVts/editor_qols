#include "view_box.h"
#include "box_logic.h"
#include "inside_walk.h"
#include "native_patterns.h"
#include "build_area/native_patterns.h"
#include "settings_copy/native_patterns.h"
#include "spawn_info/native_patterns.h"
#include "native_edit/native_edit.h"
#include "xray/view_box_filter.h"
#include "xray/xray.h"
#include "qol_status.h"

#include "sdk_v3.hpp"
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "resolve.h"

#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace view_box {
namespace {
using U = uint64_t;
struct GameString { char* data; uint32_t len, cap; };

// ---- game functions ---------------------------------------------------------------------------------------------------
using InsideFn = uint8_t (*)(Ptr unused, Ptr part, const int32_t* lo, const int32_t* hi);
using PartnerHost = Ptr (*)(Ptr part);
using LineFn = void (*)(Ptr editor, Ptr scene, Ptr unused, const double* from, const double* to, uint32_t colour,
                        float time, uint32_t flag);
using RayClipFn = uint8_t (*)(Ptr editor, Ptr ray, float* reach);
using RaycastFn = U (*)(U vehicle, U segment, U hits, U a3, U a4, U a5);
using OverlayFn = void (*)(U, U, U, U, U, U);
using InputFn = void (*)(U, U, U, U, U, U, U, U);
using UnprojectFn = void (*)(Ptr camera, Ptr mouse, void* ray, float aspect);
using UiBlocksFn = uint8_t (*)(Ptr editor);
using PaletteFn = Ptr (*)();
using VehicleBounds = void (*)(Ptr vehicle, double* out);
using BoxUpdate = void (*)(Ptr box, Ptr traversal, Ptr context, Ptr extra);
using ToggleButton = Ptr (*)(Ptr unused, float x, float y, uint32_t anchor, GameString* icon, uint32_t event,
                             uint32_t kind, Ptr bound);
using AddChild = Ptr (*)(Ptr parent, Ptr context, Ptr child);
using Release = void (*)(Ptr self, Ptr input, Ptr context, Ptr events);
using Reserve = void (*)(GameString*, uint32_t);
using GameNew = Ptr (*)(size_t);
using CapsuleTooltip = Ptr (*)(Ptr self, float, float, float, float, uint32_t color, int32_t style);
using AttachTooltip = Ptr (*)(Ptr button, Ptr context, Ptr capsule);
using ToolTooltip = Ptr (*)(Ptr self, GameString* title, GameString* body, float width);
using TooltipContent = void (*)(Ptr capsule, Ptr context, Ptr content);
using ShelfOpen = void (*)(Ptr self, uint8_t open, uint8_t now);
using ShelfFit = void (*)(Ptr self, Ptr context);
using StateSet = void (*)(Ptr state, uint8_t on);
using StateGet = uint8_t (*)(Ptr state);

constexpr size_t kX = 0x08, kY = 0x0c, kWidth = 0x10, kHeight = 0x14, kAnchor = 0x18, kVisible = 0x1c, kChildren = 0x30;
constexpr size_t kEditorFromContext = 0x448; // the editor's UI context (Editor Settings Copy, Part Search)
constexpr size_t kBoxSection = 0x70, kShelfRow = 0x60, kRowRunning = 0x58, kShelfOpen = 0x74;
constexpr size_t kBoxColumn = 0x60;
constexpr uint32_t kMiddleRight = 5, kTopRight = 2;
constexpr float kGroupGap = 0.03f; // between the plane's buttons and the box's
constexpr size_t kEnabled = 0xa0, kHovered = 0x1d, kToggleState = 0x100;
constexpr size_t kSlotRelease = 18, kSlotUpdate = 3, kSlotInput = 12, kSlotDraw = 7, kVtableCopySlots = 64;
constexpr size_t kBoxUpdateTail = 0x16; // the settings box update's tail jump to the slide layout
constexpr uint32_t kTooltipColor = 0xff27292a;
constexpr uint32_t kToggleUnderline = 1;
constexpr int32_t kTooltipAbove = 0;

// Colours (RGBA bytes, as the game's line takes them): the outline slightly dark grey-white, white while Move or Resize
// is on. The handles in the game's own colours from its colour theme (so a colour-blind theme applies): Move's arrows as
// its move gizmo (the axis colours; under the mouse, dragged), Resize's as the Selection Grid's handles (idle, under the
// mouse, dragged). These are the Classic theme's, used when the theme can't be read.
constexpr uint32_t kOutlineIdle = 0xffa0a0a0u, kOutlineActive = 0xffffffffu;
constexpr uint32_t kBlocked = 0xff2121b2u;
constexpr double kOutlineGrow = 0.03;
constexpr size_t kRayHiddenMax = 8;
// The editor casts more than one ray a frame and not all of them pass through the same hidden parts: a hidden part
// counts as in the way while any ray met it in the last kRecentMs (one ray alone made the red ghost flicker frame to
// frame). The red ghost and the outline blink on a steady clock: shown kBlinkOnMs of every kBlinkMs.
constexpr size_t kRecentMax = 16;
constexpr uint64_t kRecentMs = 400, kBlinkMs = 1000, kBlinkOnMs = 500;
struct Theme {
    uint32_t axis[3] = {0xff0000ffu, 0xff00ff00u, 0xffff0000u};
    uint32_t move_hover = 0xff00ffffu, move_active = 0xffffffffu;
    uint32_t resize_idle = 0xffff7f7fu, resize_hover = 0xff00ffffu, resize_active = 0xffffffffu;
};

constexpr int kModePlace = 0, kModeSelectionGrid = 8, kModeMicroprocessor = 9;
constexpr size_t kWalkBudget = 15000;  // parts looked at per frame (a big vehicle's list is spread over frames)
constexpr uint64_t kRefreshMs = 2000;  // a finished list is redone this often anyway (a part swapped in one frame)

struct Natives {
    Ptr image_begin = 0, image_end = 0, vt_editor = 0, vt_toggle = 0, vt_shelf = 0;
    InsideFn inside{};
    size_t partner_slot = 0, partner_first = 0, partner_second = 0;
    LineFn line{};
    VehicleBounds bounds{};
    size_t vehicle = 0, rotation = 0, mode = 0, mouse = 0, aspect = 0, body_parts = 0, hit_part = 0, hit_adjacent = 0,
           scene = 0;
    size_t placement_body = 0; // the body pointer in a placement (0: unknown, nothing is taken out for it)
    size_t placements = 0; // the editor's placements ring (0: unknown; then placing is refused through the hits instead)
    size_t paint = 0;      // the editor's paint colour (two copies, +0 and +4): the ghost's tint (0: unknown, no red)
    Ptr palette = 0;          // the colour theme getter (0: the Classic colours)
    bool move_palette = false; // the move gizmo's colours are at the theme offsets the patterns name
    ToggleButton toggle_button{};
    AddChild add_child{};
    Reserve reserve{};
    GameNew game_new{};
    CapsuleTooltip capsule_tooltip{};
    AttachTooltip attach_tooltip{};
    ToolTooltip tool_tooltip{};
    TooltipContent tooltip_content{};
    Release release{};
    UiBlocksFn ui_blocks{};
} g;
RayClipFn original_ray_clip{};
RaycastFn original_raycast{};
// The editor vehicle whose raycasts are filtered (0: none). Set with the inside list X-ray was given, cleared when the
// filter stops or the editor's interface goes (the vehicle may be freed and its address reused by a world vehicle).
std::atomic<Ptr> filtered{0};
// The game thread the editor's interface updates on (the editor's update, input and drawing run there too); raycasts of
// other threads are never filtered.
std::atomic<DWORD> ui_thread{0};
OverlayFn original_overlay{};
OverlayFn original_draw{}; // the editor's draw slot: (editor, view, ...), the vehicle draw then the overlay
InputFn original_input{};
BoxUpdate original_box_update{};
std::atomic<bool> on{false};

// ---- guarded memory ---------------------------------------------------------------------------------------------------
bool read_raw(void* out, Ptr from, size_t size) {
    if (!from) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(from), size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool write_raw(Ptr to, const void* from, size_t size) {
    if (!to) return false;
    __try { std::memcpy(reinterpret_cast<void*>(to), from, size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool rd(Ptr at, T& out) { return read_raw(&out, at, sizeof(T)); }
template <class T> T rd_or(Ptr at, T fallback = {}) { T v{}; return rd(at, v) ? v : fallback; }
bool in_image(Ptr p) { return p >= g.image_begin && p < g.image_end; }
void set_float(Ptr at, float v) {
    if (rd_or<float>(at) != v) write_raw(at, &v, sizeof v);
}
void set_visible(Ptr element, bool shown) {
    const uint8_t v = shown ? 1 : 0;
    if (element && rd_or<uint8_t>(element + kVisible) != v) write_raw(element + kVisible, &v, 1);
}

// The Selection Grid's test on one part; false when it faults (a part being torn down).
bool inside_raw(InsideFn fn, Ptr part, const int32_t* lo, const int32_t* hi, bool& faulted) {
    __try { return fn(0, part, lo, hi) != 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { faulted = true; return false; }
}
Ptr partner_host_raw(Ptr fn, Ptr part, bool& faulted) {
    __try { return reinterpret_cast<PartnerHost>(fn)(part); }
    __except (EXCEPTION_EXECUTE_HANDLER) { faulted = true; return 0; }
}
bool unproject_raw(Ptr fn, Ptr camera, Ptr mouse, void* out, float aspect) {
    __try { reinterpret_cast<UnprojectFn>(fn)(camera, mouse, out, aspect); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool bounds_raw(VehicleBounds fn, Ptr vehicle, double* out) {
    __try { fn(vehicle, out); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool palette_raw(Ptr fn, Ptr& out) {
    __try { out = reinterpret_cast<PaletteFn>(fn)(); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The code at `at` matches a masked pattern; with allow_jump also when another hook's 5-byte jump replaced its first
// instructions (then the bytes from +8 on must still match).
bool code_at(Ptr at, const char* pattern, bool allow_jump) {
    if (!at || !pattern) return false;
    const bool jumped = allow_jump && rd_or<uint8_t>(at) == 0xE9;
    size_t i = 0;
    for (const char* p = pattern; *p;) {
        if (*p == ' ') { ++p; continue; }
        if (p[0] == '?') {
            p += p[1] == '?' ? 2 : 1;
        } else {
            auto nibble = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
            const uint8_t want = uint8_t(nibble(p[0]) << 4 | nibble(p[1]));
            uint8_t have = 0;
            if (!(jumped && i < 8) && (!rd(at + i, have) || have != want)) return false;
            p += 2;
        }
        ++i;
    }
    return i > 0;
}
Ptr rel_target(Ptr at) { // rel32 call or jump at `at`
    const uint8_t op = rd_or<uint8_t>(at);
    int32_t rel = 0;
    if ((op != 0xE8 && op != 0xE9) || !rd(at + 1, rel)) return 0;
    return at + 5 + Ptr(intptr_t(rel));
}
Ptr slot(Ptr vtable, size_t index) { return vtable ? rd_or<Ptr>(vtable + index * 8) : 0; }
std::vector<Ptr> children(Ptr parent) {
    std::vector<Ptr> out;
    WalkRing r{};
    if (!parent || !rd(parent + kChildren, r) || !r.capacity || r.count > r.capacity || r.count > 4096 || !r.data) return out;
    for (uint32_t i = 0; i < r.count; ++i)
        if (const Ptr c = rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8)) out.push_back(c);
    return out;
}
bool has_child(Ptr parent, Ptr object) {
    if (!object) return false;
    const auto all = children(parent);
    return std::find(all.begin(), all.end(), object) != all.end();
}

// ---- the state (the game's main thread; the lock only guards against surprises) -----------------------------------------
struct Memory {
    bool faulted = false;
    bool read(void* out, Ptr from, size_t size) { return read_raw(out, from, size); }
    bool inside(Ptr part, const Box& b) {
        if (!in_image(rd_or<Ptr>(part))) return false;
        return inside_raw(g.inside, part, b.lo, b.hi, faulted);
    }
    void partners(Ptr part, Ptr out[2]) {
        if (!g.partner_slot) return;
        const Ptr fn = slot(rd_or<Ptr>(part), g.partner_slot / 8);
        if (!in_image(fn)) return;
        const Ptr host = partner_host_raw(fn, part, faulted);
        if (!host) return;
        out[0] = rd_or<Ptr>(host + g.partner_first);
        out[1] = rd_or<Ptr>(host + g.partner_second);
    }
};

struct State {
    Ptr editor = 0;
    Toggles toggles;
    Box box;
    bool box_set = false;
    Drag drag;
    int hovered = -1;
    bool pressed = false; // a left press went to a handle: its release stays with us too
    // what X-ray was told: the last complete list for `vehicle` (picks on it are filtered with the same list)
    bool sent_on = false;
    Ptr vehicle = 0;
    std::vector<Ptr> sent;
    uint64_t fingerprint = 0, walked_ms = 0;
    Box walked;
    bool walked_valid = false;
    // the Section Plane shelf and the buttons in it
    Ptr settings_box = 0, shelf = 0;
    std::array<Ptr, 3> buttons{};
    int pending[3] = {};
    // placing: the hidden parts the editor's last raycast passed through (nearest first), their voxel boxes (by part,
    // for the vehicle shape `bounds_for`), and the hidden part in the way of this frame's placement (0: none)
    std::vector<Ptr> ray_hidden;
    struct Seen { Ptr part = 0; uint64_t ms = 0; };
    std::array<Seen, kRecentMax> recent{};
    std::unordered_map<Ptr, Box> bounds;
    uint64_t bounds_for = 0;
    Ptr blocker = 0;
    Box blocker_box;
};
std::recursive_mutex lock;
State s;
Memory walk_memory;
std::unique_ptr<InsideWalk<Memory>> walker; // the walk in progress (its own state; reset with the editor)

int editor_mode(Ptr editor) { return rd_or<int32_t>(editor + g.mode, -1); }
Ptr vehicle_of(Ptr editor) { return rd_or<Ptr>(editor + g.vehicle); }
bool frame_of(Ptr editor, Frame& f) {
    double m[16];
    const Ptr vehicle = vehicle_of(editor);
    return vehicle && read_raw(m, vehicle + g.rotation, sizeof m) && f.set(m);
}
bool active(Ptr editor) { // the box filters this editor
    return on.load(std::memory_order_relaxed) && editor && s.editor == editor && s.toggles.enabled && s.box_set;
}
bool handles_on(Ptr editor) {
    const int mode = editor_mode(editor);
    return active(editor) && (s.toggles.move() || s.toggles.resize()) && mode != kModeSelectionGrid &&
           mode != kModeMicroprocessor;
}

// The mouse ray in world space, as the editor's pick makes it: its camera's unproject with the editor's mouse position
// and the view's aspect ratio.
bool mouse_ray(Ptr editor, Ptr view, Ray& out) {
    float aspect = 0;
    if (!view || !rd(view + g.aspect, aspect) || !std::isfinite(aspect) || aspect < 0.05f || aspect > 20.f) return false;
    const Ptr camera = editor + patterns::kCamera;
    const Ptr fn = slot(rd_or<Ptr>(camera), 1);
    if (!in_image(fn)) return false;
    struct alignas(16) Raw {
        double origin[3];
        float dir[3];
        float spare[11];
    } r{{0, 0, 0}, {1, 0, 0}, {}};
    if (!unproject_raw(fn, camera, editor + g.mouse, &r, aspect)) return false;
    out.origin = {r.origin[0], r.origin[1], r.origin[2]};
    out.dir = {r.dir[0], r.dir[1], r.dir[2]};
    const double n = length(out.dir);
    if (!std::isfinite(n) || n < 1e-6 || !std::isfinite(length(out.origin))) return false;
    out.dir = out.dir * (1 / n);
    return true;
}

void end_drag() {
    s.drag = {};
    s.hovered = -1;
}
bool button_held() {
    // GetAsyncKeyState reads the physical buttons: with the buttons swapped a logical left press is the right one.
    const int vk = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

// ---- the inside list for X-ray ------------------------------------------------------------------------------------------
void tell_xray(bool show, std::vector<Ptr> parts) {
    try {
        xray::show_box(show, std::move(parts));
    } catch (...) {}
}
void stop_filter() {
    filtered = 0;
    if (walker) walker->begin(0, s.box); // stops a walk in progress
    if (s.sent_on) tell_xray(false, {});
    s.sent_on = false;
    s.vehicle = 0;
    s.sent.clear();
    s.walked_valid = false;
}
// The editor's interface went (UNMOUNT: the editor closed, or the vehicle spawned): its vehicle and parts may be freed
// and their addresses reused by world vehicles. Everything that names them is dropped; nothing reads the old editor.
void forget_editor() {
    filtered = 0;
    walker.reset();
    s = State{};
    tell_xray(false, {});
}
// The inside list, a part budget a frame; the last complete list stays shown (and filters picks) until the next one is.
// A walk finishes for the box it started with; a box moved meanwhile starts the next one.
void update_filter() {
    if (!active(s.editor)) { stop_filter(); return; }
    const Ptr vehicle = vehicle_of(s.editor);
    if (vehicle != s.vehicle) filtered = 0; // another vehicle now (spawned, loaded): nothing filtered until its list is done
    if (!walker) walker = std::make_unique<InsideWalk<Memory>>(walk_memory, g.body_parts);
    // An edit (the same vehicle and box, its shape changed): the walk is redone in this frame with the answers it
    // already has, so the part just placed isn't hidden (and the mouse doesn't go through it) while a whole walk runs
    // over several frames.
    bool at_once = false;
    if (!walker->walking()) {
        const uint64_t now = GetTickCount64();
        const bool edited = s.walked_valid && vehicle == s.vehicle && s.walked == s.box &&
                            walker->fingerprint(vehicle) != s.fingerprint;
        const bool due = edited || !s.walked_valid || vehicle != s.vehicle || !(s.walked == s.box) ||
                         now - s.walked_ms >= kRefreshMs;
        if (!due) return;
        walk_memory.faulted = false;
        if (!walker->begin(vehicle, s.box, edited)) return; // unreadable for now (loading): keep what is shown
        at_once = edited;
    }
    const auto step = walker->step(at_once ? ~size_t(0) : kWalkBudget);
    if (step != InsideWalk<Memory>::Step::done) return; // working, or the vehicle changed: start again next frame
    std::vector<Ptr> parts = walker->take();
    s.fingerprint = walker->shape(), s.walked = walker->box(), s.walked_ms = GetTickCount64();
    s.walked_valid = !walk_memory.faulted;
    if (s.sent_on && s.vehicle == vehicle && parts == s.sent) return;
    s.vehicle = vehicle;
    s.sent = parts;
    s.sent_on = true;
    filtered = vehicle;
    tell_xray(true, std::move(parts));
}

// The box a first Enable starts with: the vehicle's own box, a voxel to spare; an empty vehicle gets a 4 m cube.
Box first_box(Ptr editor) {
    Box fallback;
    for (int a = 0; a < 3; ++a) fallback.lo[a] = -8, fallback.hi[a] = 9;
    double m[6];
    for (double& v : m) v = std::nan("");
    const Ptr vehicle = vehicle_of(editor);
    if (vehicle && !bounds_raw(g.bounds, vehicle, m))
        for (double& v : m) v = std::nan("");
    return box_around(m, fallback);
}

// ---- the buttons --------------------------------------------------------------------------------------------------------
struct VtableCopy {
    std::array<Ptr, kVtableCopySlots + 1> slots{};
    Ptr table() { return reinterpret_cast<Ptr>(&slots[1]); }
} button_table;

constexpr const char* kIcons[3] = {"selection", "move_axis", "resize"};
constexpr const char* kTitles[3] = {"VIEW BOX", "MOVE BOX", "RESIZE BOX"};
constexpr const char* kBodies[3] = {
    "Hide everything outside the box. Parts crossing its edge are hidden too; everything inside works as usual.",
    "Drag an arrow to move the box.", "Drag a handle to move that side of the box."};

GameString make_string(const char* text) {
    GameString str{};
    const auto n = uint32_t(std::strlen(text));
    g.reserve(&str, n + 1);
    if (!str.data || str.cap < n + 1) return {};
    std::memcpy(str.data, text, n + 1);
    str.len = n;
    return str;
}
void release_hook(Ptr self, Ptr input, Ptr context, Ptr events) {
    const bool click = rd_or<uint8_t>(self + kEnabled) && rd_or<uint8_t>(self + kHovered);
    g.release(self, input, context, events);
    if (!click) return;
    std::lock_guard guard(lock);
    for (int i = 0; i < 3; ++i)
        if (s.buttons[i] == self) ++s.pending[i];
}
void show_lit(Ptr button, bool lit) {
    const Ptr state = button + kToggleState;
    const Ptr table = rd_or<Ptr>(state);
    auto get = reinterpret_cast<StateGet>(rd_or<Ptr>(table + 8));
    auto set = reinterpret_cast<StateSet>(rd_or<Ptr>(table));
    if (in_image(reinterpret_cast<Ptr>(get)) && in_image(reinterpret_cast<Ptr>(set)) && (get(state) != 0) != lit)
        set(state, lit ? 1 : 0);
}
bool state_interface_ok(Ptr secondary) {
    uint8_t set[4]{}, get[5]{};
    return read_raw(set, rd_or<Ptr>(secondary), 4) && read_raw(get, rd_or<Ptr>(secondary + 8), 5) &&
        !std::memcmp(set, "\x88\x51\x28\xC3", 4) &&
        (!std::memcmp(get, "\x0F\xB6\x41\x28\xC3", 5) || !std::memcmp(get, "\x8A\x41\x28\xC3", 4));
}
Ptr make_button(Ptr row, Ptr context, int i, Ptr like) {
    auto icon = make_string(kIcons[i]);
    if (!icon.data) return 0;
    const uint32_t anchor = like ? rd_or<uint32_t>(like + kAnchor) : 0;
    // Kind 1: lit, a line under the button (the Symmetry shelf's buttons); the column's own are kind 3 (a bar beside).
    const Ptr button = g.toggle_button(0, 0.f, 0.f, anchor, &icon, 0 /*no editor event*/, kToggleUnderline, 0);
    if (!button || rd_or<Ptr>(button) != g.vt_toggle || !state_interface_ok(rd_or<Ptr>(button + kToggleState))) {
        set_visible(button, false); // no dead button on screen
        return 0;
    }
    g.add_child(row, context, button);
    // Its tooltip above it, placed as the Symmetry shelf places its own (and the bottom toolbars theirs): style 0 at
    // (width / 2, -(width - 0.7 width) / 2); the shelf sits low in the column, a tooltip below would leave the screen.
    const float w = rd_or<float>(button + kWidth, 0.14f);
    const Ptr capsule = g.game_new(0xa8);
    g.capsule_tooltip(capsule, w * 0.5f, -(w - w * 0.7f) * 0.5f, 0.f, 0.f, kTooltipColor, kTooltipAbove);
    const Ptr tooltip = g.attach_tooltip(button, context, capsule);
    const Ptr content = g.game_new(0xa0);
    auto title = make_string(kTitles[i]);
    auto body = make_string(kBodies[i]);
    g.tool_tooltip(content, &title, &body, 0.56f);
    g.tooltip_content(tooltip, context, content);
    *reinterpret_cast<Ptr*>(button) = button_table.table();
    return button;
}

// Adds Enable, Move and Resize to the game's Section Plane shelf, after its own five buttons with a small gap. False when
// anything differs; then nothing of ours stays on screen and the shelf is as the game made it.
bool add_buttons(Ptr box, Ptr context, Ptr shelf) {
    if (!shelf || rd_or<Ptr>(shelf) != g.vt_shelf || !has_child(box, shelf)) return false;
    const Ptr row = rd_or<Ptr>(shelf + kShelfRow);
    if (!row || !has_child(shelf, row)) return false;
    const Ptr column = rd_or<Ptr>(box + kBoxColumn);
    if (!has_child(box, column) || rd_or<uint32_t>(box + kAnchor) != kMiddleRight ||
        rd_or<uint32_t>(column + kAnchor) != kTopRight || rd_or<uint32_t>(shelf + kAnchor) != kTopRight)
        return false;
    const auto there = children(row);
    if (there.empty() || rd_or<Ptr>(there.front()) != g.vt_toggle) return false;
    std::vector<Ptr> ours; // already added to this shelf (the editor was forgotten, its interface lived on)
    for (const Ptr b : there)
        if (rd_or<Ptr>(b) == button_table.table()) ours.push_back(b);
    if (ours.size() == s.buttons.size()) {
        std::copy(ours.begin(), ours.end(), s.buttons.begin());
        return true;
    }
    if (!ours.empty()) return false;
    std::array<Ptr, 3> made{};
    for (int i = 0; i < 3; ++i) {
        made[i] = make_button(row, context, i, there.front());
        if (made[i]) continue;
        for (const Ptr b : made) set_visible(b, false);
        return false;
    }
    // Laid out as the shelf lays out its own: left to right, the row growing with them.
    float running = rd_or<float>(row + kRowRunning) + kGroupGap, height = rd_or<float>(row + kHeight);
    for (const Ptr b : made) {
        set_float(b + kX, running);
        set_float(b + kY, rd_or<float>(there.front() + kY));
        running += rd_or<float>(b + kWidth);
        height = std::max(height, rd_or<float>(b + kHeight));
    }
    set_float(row + kRowRunning, running);
    set_float(row + kWidth, running);
    set_float(row + kHeight, height);
    reinterpret_cast<ShelfFit>(slot(g.vt_shelf, patterns::kShelfSlotFit))(shelf, context);
    // Room for the wider shelf: the box grows to the left, nothing in it moves.
    const float room = rd_or<float>(column + kWidth) + rd_or<float>(shelf + kWidth);
    if (rd_or<float>(box + kWidth) < room) set_float(box + kWidth, room);
    // Its slide offset follows its width: put it again where it is, open or closed.
    const uint8_t open = rd_or<uint8_t>(shelf + kShelfOpen) ? 1 : 0;
    reinterpret_cast<ShelfOpen>(slot(g.vt_shelf, patterns::kShelfSlotOpen))(shelf, open, 1);
    s.buttons = made;
    return true;
}

void apply_presses(Ptr editor) {
    for (int i = 0; i < 3; ++i) {
        for (; s.pending[i] > 0; --s.pending[i]) {
            const bool was = s.toggles.enabled;
            if (i == 0) s.toggles.press_enable();
            else s.toggles.press_tool(i == 1 ? Tool::move : Tool::resize);
            if (s.toggles.enabled && !was && !s.box_set) {
                s.box = first_box(editor);
                s.box_set = true;
            }
        }
    }
    if (!s.toggles.move() && !s.toggles.resize()) end_drag();
}

void ui_frame(Ptr box, Ptr context) {
    const Ptr editor = context - kEditorFromContext;
    if (rd_or<Ptr>(editor) != g.vt_editor) return;
    ui_thread = GetCurrentThreadId();
    const Ptr shelf = rd_or<Ptr>(box + kBoxSection), row = rd_or<Ptr>(shelf + kShelfRow);
    bool ours = editor == s.editor && box == s.settings_box && shelf == s.shelf;
    for (const Ptr b : s.buttons) ours = ours && has_child(row, b);
    // Another editor, or this editor's interface built anew (the editor entered again): a fresh box, nothing kept.
    if (!ours) {
        stop_filter();
        walker.reset();
        s = State{};
        s.editor = editor;
        s.settings_box = box;
        s.shelf = shelf;
        if (!add_buttons(box, context, shelf)) {
            on = false;
            swlog("view box: off, its buttons couldn't be added (the Section Plane shelf differs from the supported version)");
            qol::status(qol::view_box, "unavailable: the editor's Section Plane shelf differs from the supported version");
            return;
        }
    }
    apply_presses(editor);
    const int mode = editor_mode(editor);
    if (mode == kModeSelectionGrid || mode == kModeMicroprocessor) end_drag(); // the grid's own box takes the mouse there
    if (s.buttons[0]) show_lit(s.buttons[0], s.toggles.enabled);
    if (s.buttons[1]) show_lit(s.buttons[1], s.toggles.move());
    if (s.buttons[2]) show_lit(s.buttons[2], s.toggles.resize());
    update_filter();
}

// ---- hooks --------------------------------------------------------------------------------------------------------------
void switch_off(const char* why) {
    on = false;
    stop_filter();
    end_drag();
    swlog("view box: off, %s", why);
    qol::status(qol::view_box, "off: %s", why);
}

void box_update_hook(Ptr box, Ptr traversal, Ptr context, Ptr extra) {
    original_box_update(box, traversal, context, extra);
    if (!on.load(std::memory_order_relaxed)) return;
    std::lock_guard guard(lock);
    if (!xray::available()) { // it hides the parts: without it the box would only block clicks on parts that are drawn
        switch_off("X-ray switched itself off");
        return;
    }
    try {
        ui_frame(box, context);
    } catch (...) {
        switch_off("an error in its update");
    }
}

uint8_t ray_clip_hook(Ptr editor, Ptr ray, float* reach) {
    const uint8_t result = original_ray_clip(editor, ray, reach);
    if (!result || !on.load(std::memory_order_relaxed)) return result;
    std::lock_guard guard(lock);
    Frame f;
    if (!active(editor) || !frame_of(editor, f)) return result;
    double origin[3];
    float dir[3], reach_now = 0;
    if (!read_raw(origin, ray, sizeof origin) || !read_raw(dir, ray + 0x18, sizeof dir) || !rd(Ptr(reach), reach_now))
        return result;
    Vec o{origin[0], origin[1], origin[2]};
    if (!cut_ray(s.box, f, o, {dir[0], dir[1], dir[2]}, reach_now)) return 0; // nothing of the box under the mouse
    const double moved[3] = {o.x, o.y, o.z};
    write_raw(ray, moved, sizeof moved);
    write_raw(Ptr(reach), &reach_now, sizeof reach_now);
    return result;
}

// Every raycast of the editor vehicle while the box filters it (the editor's picks, hover, clicks and drag placing all
// cast through it, with or without the section plane), on the editor's own thread: hits on parts not in the inside
// list are taken out of its hit ring (the rest keep their order), as if those parts weren't there. Its result is
// "anything hit" (al = count != 0): with nothing left it says nothing was hit, as the callers that read the first hit
// without the count need. Any other vehicle's raycast (gameplay; a world vehicle that took a freed editor vehicle's
// address) and any other thread's passes untouched. Placing is kept inside the box through the placements ring
// (keep_placements); only without that ring known, a first hit whose free voxel is outside the box leaves nothing.
struct HitMemory {
    bool read(void* out, Ptr from, size_t size) { return read_raw(out, from, size); }
    bool write(Ptr to, const void* from, size_t size) { return write_raw(to, from, size); }
};
U raycast_hook(U vehicle, U segment, U hits, U a3, U a4, U a5) {
    const U result = original_raycast(vehicle, segment, hits, a3, a4, a5);
    if (!vehicle || Ptr(vehicle) != filtered.load() || !on.load(std::memory_order_relaxed) ||
        GetCurrentThreadId() != ui_thread.load())
        return result;
    try {
        std::lock_guard guard(lock);
        if (!s.sent_on || s.vehicle != Ptr(vehicle) || !active(s.editor) || vehicle_of(s.editor) != Ptr(vehicle))
            return result;
        HitMemory memory;
        if (editor_mode(s.editor) == kModePlace) {
            s.ray_hidden.reserve(kRayHiddenMax); // once: no allocation inside game frames afterwards
            hidden_hits(memory, Ptr(hits), patterns::kHitRecord, g.hit_part, s.sent, s.ray_hidden, kRayHiddenMax);
            const uint64_t now = GetTickCount64();
            for (const Ptr part : s.ray_hidden) { // refresh it, or take the oldest slot
                State::Seen* slot = &s.recent[0];
                for (State::Seen& seen : s.recent) {
                    if (seen.part == part) { slot = &seen; break; }
                    if (seen.ms < slot->ms) slot = &seen;
                }
                *slot = {part, now};
            }
        }
        int64_t left = drop_hits(memory, Ptr(hits), patterns::kHitRecord, g.hit_part, s.sent);
        if (left > 0 && !g.placements && editor_mode(s.editor) == kModePlace)
            left = keep_placement_inside(memory, Ptr(hits), patterns::kHitRecord, g.hit_adjacent, s.box);
        return left > 0 ? result : result & ~U(0xff);
    } catch (...) {
        return result;
    }
}

// Placing only inside the box: the editor's placements (the ghost, and what a release places) whose voxel is outside the
// box are taken out, before the overlay draws the ghost and before the input places. Place mode only; a ring that can't
// be read is emptied (nothing placed unchecked).
void keep_placements(Ptr editor) {
    if (!g.placements || !active(editor) || editor_mode(editor) != kModePlace) return;
    HitMemory memory;
    const Ptr ring = editor + g.placements;
    if (keep_placements_inside(memory, ring, patterns::kPlacementRecord, patterns::kPlacementVoxel, s.box) < 0)
        clear_ring(memory, ring);
}

// A dragged line whose start was never set (the button went down beside the vehicle, then the cursor moved onto it) has no
// body; the game's next update reads it for the line's size label and crashes. Taken out with the box on or off: before
// each draw (it runs between the hover update that builds the line and the next update) and before the input places.
void drop_startless_line(Ptr editor) {
    if (!g.placements || !g.placement_body || !editor) return;
    HitMemory memory;
    const Ptr ring = editor + g.placements;
    WalkRing before{};
    if (!memory.read(&before, ring, sizeof before) || before.count == 0) return;
    const int64_t left = drop_bodyless(memory, ring, patterns::kPlacementRecord, g.placement_body);
    static bool told = false;
    if (left >= 0 && left < int64_t(before.count) && !told) {
        told = true;
        swlog("view box: a dragged line without a start (%u placements) taken out; the game would crash on it", before.count);
    }
}

// What this frame's placements can do, before the editor's draw shows them (its vehicle draw draws the ghost from the
// placements ring, before the overlay). Each placement whose voxel is outside the box, or inside a hidden part the mouse
// ray passed through (found with the Selection Grid's own test, part_bounds), can't go. When some can, the others are
// taken out (the ghost shows what a release places); when none can, they stay and the ghost is tinted red for the draw
// (true: `saved` holds the paint colour to put back). The hidden part in the way is kept for its outline.
struct Tint {
    Ptr editor = 0;
    uint32_t saved[2] = {};
    // The placements as the game had them, put back after the draw: the game's next hover update compares its new
    // placements with these to see whether the placement changed (and restarts the ghost's appear effect when it did),
    // so a list left trimmed or empty made the ghost flicker frame to frame.
    Ptr ring_at = 0;
    WalkRing ring{};
    std::vector<uint8_t> entries; // ring.count records from ring.head, in order
};
// The ring's records as they are (at most a few hundred: a dragged line, symmetry copies), to put back after the draw.
bool save_ring(Ptr ring_at, const WalkRing& r, Tint& t) {
    if (r.count > 4096) return false;
    t.entries.resize(size_t(r.count) * patterns::kPlacementRecord);
    for (uint32_t i = 0; i < r.count; ++i)
        if (!read_raw(t.entries.data() + size_t(i) * patterns::kPlacementRecord,
                      r.data + (uint64_t(r.head) + i) % r.capacity * patterns::kPlacementRecord, patterns::kPlacementRecord))
            return false;
    t.ring_at = ring_at, t.ring = r;
    return true;
}
void restore_ring(const Tint& t) {
    if (!t.ring_at) return;
    WalkRing now{};
    if (!read_raw(&now, t.ring_at, sizeof now) || now.data != t.ring.data || now.capacity != t.ring.capacity) return;
    for (uint32_t i = 0; i < t.ring.count; ++i)
        write_raw(t.ring.data + (uint64_t(t.ring.head) + i) % t.ring.capacity * patterns::kPlacementRecord,
                  t.entries.data() + size_t(i) * patterns::kPlacementRecord, patterns::kPlacementRecord);
    write_raw(t.ring_at, &t.ring, sizeof t.ring);
}
bool before_draw(Ptr editor, Tint& t) {
    s.blocker = 0;
    if (!g.placements || !active(editor) || editor_mode(editor) != kModePlace) return false;
    if (s.bounds_for != s.fingerprint || s.bounds.size() > 4096) {
        if (s.bounds_for != s.fingerprint) s.recent = {}; // parts may have gone (their addresses reused)
        s.bounds.clear();
        s.bounds_for = s.fingerprint;
    }
    std::vector<Box> hidden;
    std::vector<Ptr> owners;
    const uint64_t now = GetTickCount64();
    for (const State::Seen& seen : s.recent) {
        if (!seen.part || now - seen.ms > kRecentMs) continue;
        const Ptr part = seen.part;
        auto it = s.bounds.find(part);
        if (it == s.bounds.end()) {
            Box b;
            bool faulted = false;
            const bool found = part_bounds(
                [&](const int* lo, const int* hi) { return !faulted && inside_raw(g.inside, part, lo, hi, faulted); }, b);
            if (!found || faulted) b = Box{{0, 0, 0}, {0, 0, 0}}; // not valid: holds no voxel
            it = s.bounds.emplace(part, b).first;
        }
        if (it->second.valid()) hidden.push_back(it->second), owners.push_back(part);
    }
    HitMemory memory;
    const Ptr ring = editor + g.placements;
    WalkRing r{};
    if (!memory.read(&r, ring, sizeof r) || r.count == 0 || r.count > r.capacity || r.capacity > (1u << 20) || !r.data)
        return false;
    uint32_t blocked = 0;
    for (uint32_t i = 0; i < r.count; ++i) {
        int32_t v[3] = {};
        const Ptr at = r.data + (uint64_t(r.head) + i) % r.capacity * patterns::kPlacementRecord + patterns::kPlacementVoxel;
        if (!read_raw(v, at, sizeof v)) return clear_ring(memory, ring), false;
        const int why = placement_blocked(s.box, v, hidden);
        if (why == -1) continue;
        ++blocked;
        if (why >= 0 && !s.blocker) s.blocker = owners[size_t(why)], s.blocker_box = hidden[size_t(why)];
    }
    if (!blocked) return false;
    if (!save_ring(ring, r, t)) return clear_ring(memory, ring), false; // can't put it back: nothing shown or placed
    if (blocked < r.count) {
        if (compact_ring(memory, ring, patterns::kPlacementRecord, [&](const uint8_t* rec) {
                int32_t v[3];
                std::memcpy(v, rec + patterns::kPlacementVoxel, sizeof v);
                return placement_blocked(s.box, v, hidden) == -1;
            }) < 0)
            clear_ring(memory, ring);
        return false;
    }
    // None can go: the ghost blinks red (shown half of every second, nothing the other half; nothing is placed either way:
    // the input's release takes what is outside the box out, the game refuses a placement into a part).
    if (now % kBlinkMs >= kBlinkOnMs) return clear_ring(memory, ring), false;
    if (!g.paint || !read_raw(t.saved, editor + g.paint, sizeof t.saved)) return false;
    const uint32_t red[2] = {blocked_tint(t.saved[0]), blocked_tint(t.saved[1])};
    if (!write_raw(editor + g.paint, red, sizeof red)) return false;
    t.editor = editor;
    return true;
}

// A segment drawn solid with the game's line (one or two dash phases, box_logic.h solid_calls), only its part within
// kDrawRadius of the camera (the line draws nothing farther than 75 m; this keeps a far-dragged face from costing a call
// per half metre), at most kMaxLineCalls calls a frame.
constexpr double kDrawRadius = 80;
constexpr int kMaxLineCalls = 1200; // the box (24), six resize handles drawn large (up to ~900), arrows
struct LineBudget {
    bool clip = false; // camera known: clip to it
    Vec camera;
    int calls = 0;
};
void draw_solid(Ptr editor, Ptr scene, const Frame& f, const Segment& seg, uint32_t colour, LineBudget& budget) {
    Segment w{f.to_world(seg.a), f.to_world(seg.b)};
    if (budget.clip && !clip_to_sphere(w, budget.camera, kDrawRadius)) return;
    const int n = solid_calls(w);
    const double from[3] = {w.a.x, w.a.y, w.a.z}, to[3] = {w.b.x, w.b.y, w.b.z};
    for (int i = 0; i < n && budget.calls < kMaxLineCalls; ++i, ++budget.calls)
        g.line(editor, scene, 0, from, to, colour, solid_phase(i), 0);
}

// The handle colours from the game's colour theme in use (the Classic ones where it can't be read).
Theme theme_colours() {
    namespace p = patterns;
    Theme t;
    Ptr palette = 0;
    if (!g.palette || !palette_raw(g.palette, palette) || !palette) return t;
    const Ptr theme = rd_or<Ptr>(palette);
    uint32_t v[3] = {};
    if (theme && rd(theme + p::kPaletteIdle, v[0]) && rd(theme + p::kPaletteHover, v[1]) && rd(theme + p::kPaletteActive, v[2]))
        t.resize_idle = v[0], t.resize_hover = v[1], t.resize_active = v[2];
    uint32_t axis[3] = {}, hover = 0, active = 0;
    if (theme && g.move_palette && read_raw(axis, theme + p::kPaletteAxis, sizeof axis) &&
        rd(theme + p::kPaletteMoveHover, hover) && rd(theme + p::kPaletteMoveActive, active)) {
        std::copy(axis, axis + 3, t.axis);
        t.move_hover = hover, t.move_active = active;
    }
    return t;
}

void overlay_frame(Ptr editor, Ptr view, Ptr scene) {
    if (s.pressed && !button_held()) s.pressed = false; // its release went elsewhere (over the interface)
    Frame f;
    if (!active(editor) || editor_mode(editor) == kModeMicroprocessor || !frame_of(editor, f)) return;
    if (!scene || rd_or<Ptr>(editor + g.scene) != scene) return; // not the editor's own render scene
    // (the placements are left as the game has them here: the draw hook trimmed them for the ghost and put them back)
    const bool tools = handles_on(editor);
    const bool move = s.toggles.move();
    double camera_distance = 10;
    Ray local{};
    Ray world{};
    LineBudget budget;
    budget.clip = mouse_ray(editor, view, world); // its origin is the camera
    budget.camera = world.origin;
    const bool have_ray = tools && budget.clip;
    if (have_ray) {
        local = to_local(f, world);
        camera_distance = length(s.box.centre() - local.origin);
    }
    const double len = handle_length(camera_distance);
    if (!tools) {
        end_drag();
    } else if (s.drag.active()) {
        if (!button_held()) end_drag(); // released where the game didn't pass it on (over its interface)
        else if (have_ray) s.box = drag_box(s.drag, local);
    } else if (!have_ray || g.ui_blocks(editor)) {
        s.hovered = -1; // the game's own check: the mouse is on its interface
    } else {
        s.hovered = move ? hovered_handle(s.box, local, len, pick_radius(camera_distance))
                         : hovered_resize(s.box, local, resize_scale(camera_distance));
    }
    const uint32_t outline = tools ? kOutlineActive : kOutlineIdle;
    for (const Segment& edge : box_edges(s.box)) draw_solid(editor, scene, f, edge, outline, budget);
    // The hidden part in the way of the placement, blinking with the red ghost.
    if (s.blocker && GetTickCount64() % kBlinkMs < kBlinkOnMs)
        for (const Segment& edge : box_edges(s.blocker_box, kOutlineGrow))
            draw_solid(editor, scene, f, edge, kBlocked, budget);
    if (!tools) return;
    const Theme theme = theme_colours();
    for (int k = 0; k < 6; ++k) {
        const bool dragged = s.drag.active() && s.drag.handle == k;
        const bool hot = !s.drag.active() && s.hovered == k;
        if (move) {
            const uint32_t colour = dragged ? theme.move_active : hot ? theme.move_hover : theme.axis[handle_axis(k)];
            for (const Segment& seg : handle_lines(s.box, k, len)) draw_solid(editor, scene, f, seg, colour, budget);
        } else {
            const uint32_t colour = dragged ? theme.resize_active : hot ? theme.resize_hover : theme.resize_idle;
            for (const Segment& seg : resize_lines(s.box, k, resize_scale(camera_distance)))
                draw_solid(editor, scene, f, seg, colour, budget);
        }
    }
}

void draw_hook(U editor, U view, U a2, U a3, U a4, U a5) {
    Tint t;
    drop_startless_line(Ptr(editor));
    if (on.load(std::memory_order_relaxed)) {
        std::lock_guard guard(lock);
        try {
            before_draw(Ptr(editor), t);
        } catch (...) {
            switch_off("an error in its drawing");
        }
    }
    original_draw(editor, view, a2, a3, a4, a5);
    if (t.editor) write_raw(t.editor + g.paint, t.saved, sizeof t.saved); // the player's paint colour back
    if (t.ring_at) {
        std::lock_guard guard(lock);
        restore_ring(t); // the game's own placements back, as its hover update left them
    }
}

void overlay_hook(U editor, U view, U renderer, U scene, U a4, U a5) {
    if (on.load(std::memory_order_relaxed)) {
        std::lock_guard guard(lock);
        try {
            overlay_frame(Ptr(editor), Ptr(view), Ptr(scene));
        } catch (...) {
            switch_off("an error in its drawing");
        }
    }
    original_overlay(editor, view, renderer, scene, a4, a5);
}

// A left press on a handle starts a drag and its release ends it; both stay out of the game (also when the drag can't
// start: looking straight along the handle).
bool take_button(Ptr editor, Ptr view, int button, int action) {
    if (!on.load(std::memory_order_relaxed)) return false;
    std::lock_guard guard(lock);
    keep_placements(editor); // a release places only what is inside the box
    if (button != 0) return false;
    if (action == 0 && (s.pressed || s.drag.active())) {
        s.pressed = false;
        end_drag();
        return true;
    }
    if (action != 1 || !handles_on(editor) || s.hovered < 0) return false;
    if (g.ui_blocks(editor)) return false; // over the game's interface (or a part dragged from it): the click is the game's
    Frame f;
    Ray world{};
    if (frame_of(editor, f) && mouse_ray(editor, view, world))
        begin_drag(s.drag, s.box, s.hovered, s.toggles.move(), to_local(f, world));
    s.pressed = true;
    return true;
}

void input_hook(U editor, U view, U a2, U a3, U a4, U a5, U button, U action) {
    bool taken = false;
    drop_startless_line(Ptr(editor));
    try {
        taken = take_button(Ptr(editor), Ptr(view), int(int32_t(button)), int(int32_t(action)));
    } catch (...) {
        try {
            std::lock_guard guard(lock);
            switch_off("an error in its input");
        } catch (...) {}
    }
    if (taken) return;
    original_input(editor, view, a2, a3, a4, a5, button, action);
}

// ---- install ------------------------------------------------------------------------------------------------------------
bool unavailable(const char* why) {
    swlog("view box: off, %s", why);
    qol::status(qol::view_box, "unavailable: %s", why);
    return false;
}
template <size_t N, class P> Ptr shared(const P (&all)[N], const char* name) { // the first form that matches
    for (const auto& p : all)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = native_find_pattern(p.bytes)) return at;
    return 0;
}
template <size_t N, class P> bool code_named(Ptr at, const P (&all)[N], const char* name, bool allow_jump) {
    for (const auto& p : all)
        if (!std::strcmp(p.name, name) && code_at(at, p.bytes, allow_jump)) return true;
    return false;
}
size_t disp32(Ptr at) { return size_t(rd_or<uint32_t>(at)); }
size_t disp8(Ptr at) { const int8_t v = rd_or<int8_t>(at); return v > 0 ? size_t(v) : 0; }

// Every editor offset the box uses, from the code that uses it; false on any mismatch.
bool bind_fields(Ptr plane, Ptr unproject, Ptr draw, Ptr partners, Ptr inside, Ptr hits) {
    namespace p = patterns;
    namespace sp = spawn_info::patterns;
    g.vehicle = disp32(plane + p::plane_vehicle);
    const size_t translation = disp32(plane + p::plane_translation);
    const Ptr rot = plane + p::plane_rotation_at;
    if (!code_at(rot, p::plane_rotation, false)) return false;
    g.rotation = disp32(rot + p::plane_rotation_x);
    const bool frame_ok = g.rotation && g.rotation % 8 == 0 && g.rotation < 0x10000 &&
                          disp32(rot + p::plane_rotation_y) == g.rotation + 0x20 &&
                          disp32(rot + p::plane_rotation_z) == g.rotation + 0x40 && translation == g.rotation + 0x60;
    // The vehicle and its bodies' parts rings, as Part Search reads them: the tooltip's part walk names the same field.
    const Ptr walk = native_find_pattern(sp::parts_loop);
    g.body_parts = walk ? disp32(walk + sp::parts_loop_data) : 0;
    const bool walk_ok = walk && disp32(walk + sp::parts_loop_vehicle) == g.vehicle &&
                         disp32(walk + sp::parts_loop_cap) == g.body_parts + 8 &&
                         disp32(walk + sp::parts_loop_head) == g.body_parts + 0xc &&
                         disp32(walk + sp::parts_loop_count) == g.body_parts + 0x10;
    g.mode = disp32(draw + p::draw_mode);
    g.scene = disp32(draw + p::draw_scene);
    // The pick's raycast: the same vehicle, 0x48-byte hit records, the part hit in each.
    g.hit_part = disp8(hits + p::pick_hits_part);
    g.hit_adjacent = disp8(hits + p::pick_hits_adjacent_x);
    const bool hits_ok = disp32(hits + p::pick_hits_vehicle) == g.vehicle && g.hit_part && g.hit_part % 8 == 0 &&
                         g.hit_part + 8 <= size_t(p::kHitRecord) &&
                         code_at(hits + p::pick_hits_stride, "4C 8D 2C D2", false) && g.hit_adjacent >= 12 &&
                         disp8(hits + p::pick_hits_adjacent_y) == g.hit_adjacent + 4 &&
                         disp8(hits + p::pick_hits_adjacent_z) == g.hit_adjacent + 8 &&
                         g.hit_adjacent + 12 <= g.hit_part;
    g.mouse = disp32(unproject + p::unproject_mouse);
    g.aspect = disp32(unproject + p::unproject_aspect);
    // The linked-parts rule: the grid's own code around its test (optional: without it every part counts on its own).
    if (partners && rel_target(partners + p::partners_call) == inside &&
        rd_or<uint8_t>(partners + p::partners_slot) == rd_or<uint8_t>(partners + p::partners_slot2) &&
        rd_or<uint8_t>(partners + p::partners_slot) == rd_or<uint8_t>(partners + p::partners_slot3) &&
        rd_or<uint8_t>(partners + p::partners_slot) == rd_or<uint8_t>(partners + p::partners_slot4) &&
        disp32(partners + p::partners_first) == disp32(partners + p::partners_first2)) {
        g.partner_slot = disp8(partners + p::partners_slot);
        g.partner_first = disp32(partners + p::partners_first);
        g.partner_second = disp32(partners + p::partners_second);
        if (g.partner_slot % 8 || g.partner_first % 8 || g.partner_second != g.partner_first + 8 ||
            g.partner_first > 0x10000)
            g.partner_slot = 0;
    }
    if (!g.partner_slot) swlog("view box: the grid's linked-part rule wasn't found; each part counts on its own");
    const bool ok = frame_ok && walk_ok && hits_ok && g.scene && g.scene % 8 == 0 && g.scene < 0x20000 &&
                    g.vehicle >= 8 && g.vehicle < 0x10000 && g.vehicle % 8 == 0 &&
                    g.body_parts && g.body_parts % 8 == 0 && g.body_parts < 0x10000 && g.mode && g.mode % 4 == 0 &&
                    g.mode < 0x10000 && g.mouse && g.mouse % 4 == 0 && g.mouse < 0x10000 && g.aspect &&
                    g.aspect % 4 == 0 && g.aspect < 0x10000;
    if (!ok)
        swlog("view box: fields vehicle +%#zx (walk %d, hits %d), placement +%#zx (frame %d), parts +%#zx, mode +%#zx, "
              "mouse +%#zx, aspect +%#zx, hit part +%#zx, free voxel +%#zx", g.vehicle, walk_ok, hits_ok, g.rotation,
              frame_ok, g.body_parts, g.mode, g.mouse, g.aspect, g.hit_part, g.hit_adjacent);
    return ok;
}

bool prepare_table() {
    for (size_t i = 0; i <= kVtableCopySlots; ++i)
        if (!rd(g.vt_toggle - 8 + i * 8, button_table.slots[i])) return false;
    button_table.slots[1 + kSlotRelease] = reinterpret_cast<Ptr>(&release_hook);
    return true;
}

// Where `pattern` matches in [from, from + size): the place when it matches exactly once, else 0.
Ptr once_in(Ptr from, size_t size, const char* pattern) {
    Ptr found = 0;
    for (size_t i = 0; i < size; ++i)
        if (code_at(from + i, pattern, false)) {
            if (found) return 0;
            found = from + i;
        }
    return found;
}

Ptr find_palette() {
    namespace p = patterns;
    const Ptr draw = slot(native_find_vtable("c_editor_box_widget"), 0);
    if (!in_image(draw)) return 0;
    const Ptr hover = once_in(draw, p::kPaletteScan, p::palette_hover);
    const Ptr getter = hover ? rel_target(hover) : 0;
    if (!in_image(getter) || !once_in(draw, p::kPaletteScan, p::palette_active) ||
        !once_in(draw, p::kPaletteScan, p::palette_idle))
        return 0;
    return getter;
}
bool find_move_palette(Ptr getter) {
    namespace p = patterns;
    const Ptr draw = slot(native_find_vtable("c_editor_widget_move"), 0);
    const Ptr at = in_image(draw) && getter ? once_in(draw, p::kPaletteScan, p::palette_move) : 0;
    if (!at) return false;
    for (const unsigned char call : p::palette_move_calls)
        if (rel_target(at + call) != getter) return false;
    return true;
}

// The editor's interface goes: forget the editor (UI thread).
void interface_event(const swml_ui_event* event, void*) {
    if (!event || event->kind != SWML_UI_UNMOUNT) return;
    std::lock_guard guard(lock);
    forget_editor();
}

template <class F> bool detour(Ptr at, F hook, F& original) {
    return hook_address(at, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(&original));
}
} // namespace

bool install() {
    if (dedicated_server()) {
        qol::status(qol::view_box, "not on a dedicated server");
        return false;
    }
    namespace p = patterns;
    namespace bp = build_area::patterns;
    namespace ep = esc::patterns;
    constexpr const char* kDiffers = "the game's editor code differs from the supported version";
    if (!xray::available()) return unavailable("it needs X-ray, which is unavailable");
    g.image_begin = game_base();
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g.image_begin);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(g.image_begin + dos->e_lfanew);
    g.image_end = g.image_begin + nt->OptionalHeader.SizeOfImage;

    const Ptr inside = native_find_pattern(p::inside), line = native_find_pattern(p::line);
    const Ptr ray_clip = qol_edit::find_quiet(p::ray_clip), plane = native_find_pattern(p::plane);
    const Ptr unproject = native_find_pattern(p::unproject), overlay = qol_edit::find_quiet(p::overlay);
    const Ptr partners = native_find_pattern(p::partners), slide = native_find_pattern(p::slide);
    const Ptr hits = native_find_pattern(p::pick_hits);
    const Ptr raycast = hits ? rel_target(hits + p::pick_hits_call) : 0;
    const Ptr ui_blocks = native_find_pattern(p::ui_blocks);
    g.vt_editor = native_find_vtable("c_game_state_vehicle_editor");
    g.vt_shelf = native_find_vtable("section_plane_toolshelf@c_ui_vehicle_editor_settings_box");
    g.vt_toggle = native_find_vtable("c_ui_element_point_button_toggle");
    const Ptr vt_box = native_find_vtable("c_ui_vehicle_editor_settings_box");
    const Ptr draw = slot(g.vt_editor, kSlotDraw), input = slot(g.vt_editor, kSlotInput);
    const Ptr box_update = slot(vt_box, kSlotUpdate);
    g.bounds = reinterpret_cast<VehicleBounds>(shared(bp::all, "vehicle_bounds"));
    if (!inside || !line || !ray_clip || !plane || !unproject || !overlay || !slide || !raycast || !ui_blocks || !g.vt_editor ||
        !g.vt_shelf || !g.vt_toggle || !vt_box || !g.bounds) {
        swlog("view box: inside %d line %d ray %d plane %d unproject %d overlay %d slide %d raycast %d vtables "
              "%d/%d/%d/%d bounds %d", !!inside, !!line, !!ray_clip, !!plane, !!unproject, !!overlay, !!slide,
              !!raycast,
              !!g.vt_editor, !!g.vt_shelf, !!g.vt_toggle, !!vt_box, !!g.bounds);
        return unavailable(kDiffers);
    }
    // The classes' own slots must be the code the patterns describe: the editor's draw tail-jumps to the overlay, its
    // input slot is code of the image, the settings box update (maybe already hooked by editor_column) ends in the slide
    // layout, the Section Plane shelf's open / fit slots.
    const bool slots_ok = code_at(draw, p::draw, false) && rel_target(draw + p::draw_overlay_jump) == overlay &&
                          in_image(input) && code_named(box_update, bp::all, "box_update", true) &&
                          rel_target(box_update + kBoxUpdateTail) == slide &&
                          code_at(slot(g.vt_shelf, p::kShelfSlotOpen), p::shelf_open, false) &&
                          code_at(slot(g.vt_shelf, p::kShelfSlotFit), p::shelf_fit, false);
    if (!slots_ok) return unavailable(kDiffers);
    if (!in_image(raycast) || !bind_fields(plane, unproject, draw, partners, inside, hits)) return unavailable(kDiffers);
    // The interface check names the same tool mode.
    if (disp32(ui_blocks + p::ui_blocks_mode) != g.mode)
        return unavailable(kDiffers);
    g.ui_blocks = reinterpret_cast<UiBlocksFn>(ui_blocks);
    // The placements ring, read where the input's release copies it (within the input slot's code); optional: without
    // it placing into the space outside the box is refused through the hits (a part on the box's surface then can't be
    // hovered from outside in place mode either).
    if (const Ptr at = native_find_pattern(p::placements); at && at >= input && at < input + p::kInputSpan) {
        const size_t data = disp32(at + p::placements_data);
        if (data && data % 8 == 0 && data < 0x10000 && disp32(at + p::placements_capacity) == data + 8 &&
            disp32(at + p::placements_head) == data + 0xc)
            g.placements = data;
    }
    if (const Ptr at = native_find_pattern(p::label_body)) {
        const size_t body = disp8(at + p::label_body_at);
        if (body && body % 8 == 0 && body + 8 <= size_t(p::kPlacementRecord)) g.placement_body = body;
    }
    if (!g.placement_body) swlog("view box: the size label of a dragged line wasn't found; lines without a start are left to the game");
    if (!g.placements) swlog("view box: the editor's placements weren't found; placing is kept inside the box by the hits");
    // The paint colour (the ghost's tint): optional, without it a placement that can't go just isn't shown.
    if (const Ptr at = native_find_pattern(p::paint_colour)) {
        const size_t first = disp32(at + p::paint_colour_first);
        if (first && first < 0x10000 && disp32(at + p::paint_colour_second) == first + 4) g.paint = first;
    }
    g.palette = find_palette();
    g.move_palette = find_move_palette(g.palette);
    if (!g.palette || !g.move_palette)
        swlog("view box: the game's colour theme for the %s wasn't found; Classic colours", !g.palette ? "handles" : "arrows");
    // Its interface going away (the editor closed or the vehicle spawned) must reach the box: without that it stays off.
    const auto* v3 = swml3::api();
    swml_handle watch = 0;
    if (!v3 || !(v3->capabilities() & SWML_V3_CAP_UI_APPLICATION_CONTEXT) ||
        swml3::ui::watch("c_ui_vehicle_editor_interface", &interface_event, nullptr, watch) != SWML_OK)
        return unavailable("the loader can't report the editor interface closing (update SWML)");
    g.inside = reinterpret_cast<InsideFn>(inside);
    g.line = reinterpret_cast<LineFn>(line);
    // The column's toggle buttons and tooltips, as editor_column makes them.
    g.toggle_button = reinterpret_cast<ToggleButton>(shared(bp::all, "toggle_button"));
    g.add_child = reinterpret_cast<AddChild>(shared(bp::all, "add_child"));
    g.reserve = reinterpret_cast<Reserve>(shared(ep::all, "string_reserve"));
    g.game_new = reinterpret_cast<GameNew>(shared(ep::all, "game_new"));
    g.capsule_tooltip = reinterpret_cast<CapsuleTooltip>(shared(ep::all, "capsule_tooltip"));
    g.attach_tooltip = reinterpret_cast<AttachTooltip>(shared(ep::all, "attach_tooltip"));
    g.tool_tooltip = reinterpret_cast<ToolTooltip>(shared(ep::all, "tool_tooltip"));
    g.tooltip_content = reinterpret_cast<TooltipContent>(shared(ep::all, "tooltip_content"));
    const Ptr release = slot(g.vt_toggle, kSlotRelease);
    g.release = code_named(release, bp::all, "toggle_release", true) ? reinterpret_cast<Release>(release) : nullptr;
    if (!g.toggle_button || !g.add_child || !g.reserve || !g.game_new || !g.capsule_tooltip || !g.attach_tooltip ||
        !g.tool_tooltip || !g.tooltip_content || !g.release || !prepare_table())
        return unavailable("the editor's buttons differ from the supported version");

    // Hooks pass everything on unchanged until `on` is set; one that went in stays (and passes on) if a later one fails.
    if (!detour(box_update, &box_update_hook, original_box_update) || !detour(ray_clip, &ray_clip_hook, original_ray_clip) ||
        !detour(overlay, &overlay_hook, original_overlay) || !detour(input, &input_hook, original_input) ||
        !detour(draw, &draw_hook, original_draw) ||
        !detour(raycast, &raycast_hook, original_raycast))
        return unavailable("could not hook the editor");
    on = true;
    swlog("view box: on (vehicle +%#zx, placement +%#zx, parts +%#zx, tool mode +%#zx, mouse +%#zx, view aspect +%#zx, "
          "hit part +%#zx, free voxel +%#zx, placements +%#zx, paint +%#zx, linked parts %s, theme %s)", g.vehicle,
          g.rotation, g.body_parts, g.mode, g.mouse, g.aspect, g.hit_part, g.hit_adjacent, g.placements, g.paint,
          g.partner_slot ? "on" : "off", g.palette ? "on" : "off");
    qol::status(qol::view_box, "on");
    return true;
}
} // namespace view_box

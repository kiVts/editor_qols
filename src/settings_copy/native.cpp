#include "native.h"
#include "qol_status.h"
#include "native_patterns.h"
#include "rows.h"
#include "sdk_v4.hpp"
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "resolve.h"
#include "input_bindings.h"
#include "keys/editor_keys.h"
#include "button_place.h"
#include "live_settings.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <stdexcept>
#include <unordered_map>

namespace esc {
namespace {
using Ptr = uintptr_t;

constexpr size_t kPanelTarget = 0x00, kPanelRows = 0x08, kPanelDrawer = 0x20;
constexpr size_t kDrawerOpen = 0x60;
constexpr size_t kRowBoundCandidates[] = {0x68, 0x78};
constexpr size_t kRowLabel = 0x08, kRowFlagBit = 0x08, kRowFlagLabel = 0x10;
constexpr size_t kRowRadarSecond = 0x18, kRowCallback = 0x28, kRowCallbackData = 0x30;
constexpr size_t kContainerRows = 0x70;
constexpr size_t kComponentDefinition = 0x58;
constexpr size_t kParent = 0x20, kVisible = 0x1c, kChildren = 0x30;
constexpr size_t kButtonEnabled = 0xa0;
constexpr size_t kContextHover = 0x188, kContextFocus = 0x190, kRootFromContext = 0x50;
constexpr size_t kSlotInit = 1, kSlotSetParent = 29, kSlotBuildPanel = 67, kSlotActivate = 17, kSlotSetEnabled = 37;
constexpr size_t kSlotHoverEnter = 15, kSlotHoverLeave = 16;
constexpr uint64_t kFlashMs = 150;
constexpr size_t kVtableCopySlots = 80;
constexpr uint32_t kTooltipColor = 0xff27292a;
constexpr float kButtonSize = 0.14f, kArrowSize = 0.04f, kScreenMargin = 0.01f;
constexpr size_t kButtonTooltip = 0x88, kX = 0x08, kY = 0x0c, kWidth = 0x10;
constexpr int kMaxRows = 512, kPastePasses = 3;
constexpr size_t kEditorFromContext = 0x448, kHistory = 0x370, kHistoryCursor = 0x18;
constexpr size_t kSerializer = 0x3b8, kSerializerMode = 0x3d8, kSnapshotSize = 200, kRecordSize = 0xe0;
constexpr int kRecordReplace = 4; // native "restore parts from snapshots" record (paint uses it too)
constexpr size_t kAppendEraseCall = 0x2a, kAppendGrowCall = 0x8d; // call sites inside the native append

struct GameString { char* data; uint32_t len, cap; };
struct Ring { Ptr data; uint32_t capacity, head, count; };

using RowUpdate = void (*)(Ptr panel, Ptr traversal, Ptr context, Ptr extra);
using PanelClear = void (*)(Ptr panel, Ptr context);
using PanelOpen = void (*)(Ptr panel, uint8_t open);
using Reserve = void (*)(GameString*, uint32_t);
using PointButton = Ptr (*)(Ptr, float x, float y, Ptr, GameString* icon, uint32_t event);
using ChildPush = Ptr (*)(Ptr ring, Ptr child);
using CapsuleTooltip = Ptr (*)(Ptr self, float, float, float, float, uint32_t color, int32_t style);
using AttachTooltip = Ptr (*)(Ptr button, Ptr context, Ptr capsule);
using ToolTooltip = Ptr (*)(Ptr self, GameString* title, GameString* body, float width);
using TooltipContent = void (*)(Ptr capsule, Ptr context, Ptr content);
using GameNew = Ptr (*)(size_t);
using Init = void (*)(Ptr self, Ptr context);
using SetParent = void (*)(Ptr self, Ptr parent);
using BuildPanel = void (*)(Ptr component, Ptr context, Ptr panel);
using Activate = void (*)(Ptr self, Ptr a, Ptr b, Ptr c);
using SetEnabled = void (*)(Ptr self, Ptr context, uint8_t enabled);
using ButtonState = void (*)(Ptr self);
using ChangeCallback = void (*)(Ptr context, Ptr data);
using Capture = Ptr (*)(Ptr out, Ptr component, Ptr serializer);
using RecordReplace = Ptr (*)(Ptr record, int kind, Ptr apply, const Ring* snapshots, Ptr editor);
using HistoryErase = void (*)(Ptr history, uint32_t index);
using RingGrow = void (*)(Ptr ring, uint32_t capacity);
using Destroy = Ptr (*)(Ptr self, uint64_t flags);

struct Natives {
    RowUpdate row_update{};
    PanelClear panel_clear{};
    PanelOpen panel_open{};
    Reserve string_reserve{};
    PointButton point_button{};
    ChildPush child_push{};
    CapsuleTooltip capsule_tooltip{};
    AttachTooltip attach_tooltip{};
    ToolTooltip tool_tooltip{};
    TooltipContent tooltip_content{};
    GameNew game_new{};
    Capture capture{};
    RecordReplace record_replace{};
    Ptr apply_replace = 0;
    HistoryErase history_erase{};
    Ptr history_append = 0;
    RingGrow ring_grow{};
} g;
bool undo_available = false;
RowUpdate original_row_update{};
Ptr image_begin = 0, image_end = 0;
Ptr vt_interface = 0, vt_toolbar = 0;

// ---- guarded memory --------------------------------------------------------------------------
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
template<class T> bool rd(Ptr at, T& out) { return read_raw(&out, at, sizeof(T)); }
template<class T> T rd_or(Ptr at, T fallback = {}) { T v{}; return rd(at, v) ? v : fallback; }
bool writable(Ptr at, size_t size) {
    MEMORY_BASIC_INFORMATION info{};
    if (!at || !VirtualQuery(reinterpret_cast<void*>(at), &info, sizeof info) || info.State != MEM_COMMIT) return false;
    if (!(info.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) || (info.Protect & PAGE_GUARD)) return false;
    return at + size <= reinterpret_cast<Ptr>(info.BaseAddress) + info.RegionSize;
}
bool in_image(Ptr p) { return p >= image_begin && p < image_end; }
template<class F> F slot(Ptr object, size_t index) {
    Ptr table = rd_or<Ptr>(object);
    Ptr fn = in_image(table) ? rd_or<Ptr>(table + index * 8) : 0;
    if (!in_image(fn)) throw std::runtime_error("bad native vtable");
    return reinterpret_cast<F>(fn);
}

std::string type_name(Ptr table) {
    if (!in_image(table)) return {};
    Ptr col = rd_or<Ptr>(table - 8);
    uint32_t signature = 0, type_rva = 0, self_rva = 0;
    if (!in_image(col) || !rd(col, signature) || signature != 1 || !rd(col + 12, type_rva) || !rd(col + 20, self_rva) ||
        image_begin + self_rva != col) return {};
    Ptr name = image_begin + type_rva + 0x10;
    char buffer[256]{};
    if (!in_image(name) || !read_raw(buffer, name, sizeof buffer - 1)) return {};
    buffer[sizeof buffer - 1] = 0;
    return buffer;
}

bool read_string(Ptr at, std::string& out) {
    GameString s{};
    if (!rd(at, s)) return false;
    out.clear();
    if (!s.len) return true;
    if (!s.data || s.len >= s.cap || s.cap > (1u << 20)) return false;
    out.resize(s.len);
    return read_raw(out.data(), reinterpret_cast<Ptr>(s.data), s.len);
}
GameString make_string(const char* text) {
    GameString s{};
    auto n = uint32_t(std::strlen(text));
    g.string_reserve(&s, n + 1);
    if (!s.data || s.cap < n + 1) throw std::runtime_error("game string allocation failed");
    std::memcpy(s.data, text, n + 1);
    s.len = n;
    return s;
}
bool write_string(Ptr at, const std::string& text) {
    GameString s{};
    auto n = uint32_t(text.size());
    if (!rd(at, s) || !writable(at, sizeof s) || (s.len && (!s.data || s.len >= s.cap))) return false;
    g.string_reserve(reinterpret_cast<GameString*>(at), n + 1);
    if (!rd(at, s) || !s.data || s.cap < n + 1) return false;
    std::memcpy(s.data, text.c_str(), n + 1);
    reinterpret_cast<GameString*>(at)->len = n;
    return true;
}

// ---- rows ----------------------------------------------------------------------------------
struct Row {
    Ptr object = 0, base = 0, bound = 0; // base: the row's bound-pointer field
    Classified type;
    RowId id;
};
bool log_rows = false;

struct ClassInfo {
    std::string name;
    Classified type;
    uint32_t seen_layouts = 0; // bit per candidate already logged
    bool reported = false;
};
std::unordered_map<Ptr, ClassInfo> classes;

ClassInfo& class_of(Ptr table) {
    auto found = classes.find(table);
    if (found != classes.end()) return found->second;
    ClassInfo info;
    info.name = type_name(table);
    info.type = classify(info.name);
    return classes.emplace(table, std::move(info)).first->second;
}

bool valid_label(Ptr at, std::string& out) {
    GameString s{};
    if (!rd(at, s) || !s.data || !s.len || s.len >= s.cap || s.cap < 0x20 || s.cap > (1u << 20) || (s.cap & (s.cap - 1))) return false;
    if (!read_string(at, out)) return false;
    for (unsigned char c : out) if (c < 0x20 && c != '\n') return false;
    return true;
}

// Where this row keeps its bound pointer: the candidate whose pointer is readable and is followed by a
// real label string. Checked for every row: one class was seen with both layouts. Ambiguous = no.
size_t find_layout(ClassInfo& info, Ptr object) {
    size_t found = 0;
    int matches = 0;
    for (size_t candidate : kRowBoundCandidates) {
        if (info.type.kind == Kind::radar) {
            // Two sliders in one row (horizontal and vertical field of view), no label: two float pointers
            // into the same component, next to each other.
            Ptr first = rd_or<Ptr>(object + candidate), second = rd_or<Ptr>(object + candidate + kRowRadarSecond);
            float a = 0, b = 0;
            if (first && second && first != second && (first > second ? first - second : second - first) <= 0x10 &&
                rd(first, a) && rd(second, b)) { found = candidate; ++matches; }
            continue;
        }
        std::string label;
        Ptr bound = rd_or<Ptr>(object + candidate);
        uint8_t probe = 0;
        size_t label_at = candidate + (info.type.label_after_bit ? kRowFlagLabel : kRowLabel);
        if (bound && rd(bound, probe) && valid_label(object + label_at, label)) { found = candidate; ++matches; }
    }
    if (matches == 1) {
        uint32_t bit = found == kRowBoundCandidates[0] ? 1u : 2u;
        if (!(info.seen_layouts & bit)) {
            info.seen_layouts |= bit;
            swlog("settings copy: %s keeps its value at +0x%zx", info.name.c_str(), found);
        }
    }
    return matches == 1 ? found : 0;
}

void collect_rows(Ptr list, int depth, std::vector<Row>& out, std::vector<std::pair<std::string, std::string>>& names,
                  uint32_t* unsupported) {
    Ring ring{};
    if (depth > 2 || !rd(list, ring) || ring.count > ring.capacity || ring.count > kMaxRows || (ring.count && !ring.data)) return;
    for (uint32_t i = 0; i < ring.count && out.size() < kMaxRows; ++i) {
        Ptr object = rd_or<Ptr>(ring.data + (uint64_t(ring.head) + i) % ring.capacity * 8);
        if (!object) continue;
        auto& info = class_of(rd_or<Ptr>(object));
        if (info.type.kind == Kind::container) { collect_rows(object + kContainerRows, depth + 1, out, names, unsupported); continue; }
        if (info.type.kind == Kind::unsupported) {
            if (unsupported) ++*unsupported;
            if (!info.reported) { info.reported = true; swlog("settings copy: skipping unknown row type %s", info.name.c_str()); }
            continue;
        }
        if (!has_value(info.type.kind)) continue;
        size_t base = find_layout(info, object);
        Row row{object, object + base, base ? rd_or<Ptr>(object + base) : 0, info.type, {}};
        std::string label = info.type.kind == Kind::radar ? "field of view" : "";
        size_t label_at = info.type.label_after_bit ? kRowFlagLabel : kRowLabel;
        if (!base || !row.bound || (info.type.kind != Kind::radar && !read_string(row.base + label_at, label))) {
            if (unsupported) ++*unsupported;
            if (!info.reported) { info.reported = true; swlog("settings copy: cannot read %s rows", info.name.c_str()); }
            continue;
        }
        names.emplace_back(info.name, label);
        out.push_back(row);
    }
}

// Value rows of a panel in order (container rows walked into), numbered by (class, label).
bool read_rows(Ptr panel, std::vector<Row>& out, uint32_t* unsupported = nullptr) {
    out.clear();
    Ring ring{};
    if (!rd(panel + kPanelRows, ring) || ring.count > ring.capacity || ring.count > kMaxRows) return false;
    std::vector<std::pair<std::string, std::string>> names;
    collect_rows(panel + kPanelRows, 0, out, names, unsupported);
    auto ids = number_rows(names);
    for (size_t i = 0; i < out.size(); ++i) out[i].id = ids[i];
    return true;
}

bool read_value(const Row& row, Value& v) {
    v = {};
    v.kind = row.type.kind;
    switch (row.type.kind) {
    case Kind::bytes:
        v.bytes.resize(row.type.size);
        return row.type.size && read_raw(v.bytes.data(), row.bound, row.type.size);
    case Kind::bit32: {
        uint32_t mask = 0;
        if (!rd(row.base + kRowFlagBit, v.bit) || v.bit >= 32 || !rd(row.bound, mask)) return false;
        v.bytes = {uint8_t(mask >> v.bit & 1)};
        return true;
    }
    case Kind::bit128: {
        uint64_t mask[2]{};
        if (!rd(row.base + kRowFlagBit, v.bit) || v.bit >= 128 || !read_raw(mask, row.bound, sizeof mask)) return false;
        v.bytes = {uint8_t(mask[v.bit / 64] >> (v.bit % 64) & 1)};
        return true;
    }
    case Kind::string:
        return read_string(row.bound, v.text);
    case Kind::text_float:
        v.bytes.resize(4);
        return read_string(row.bound, v.text) && read_raw(v.bytes.data(), row.bound + 0x10, 4);
    case Kind::radar: {
        Ptr second = rd_or<Ptr>(row.base + kRowRadarSecond);
        v.bytes.resize(8);
        return second && read_raw(v.bytes.data(), row.bound, 4) && read_raw(v.bytes.data() + 4, second, 4);
    }
    default:
        return false;
    }
}

bool write_value(const Row& row, const Value& v) {
    if (v.kind != row.type.kind) return false;
    switch (v.kind) {
    case Kind::bytes:
        return v.bytes.size() == row.type.size && writable(row.bound, v.bytes.size()) && write_raw(row.bound, v.bytes.data(), v.bytes.size());
    case Kind::bit32: {
        uint32_t bit = 0, mask = 0;
        if (!rd(row.base + kRowFlagBit, bit) || bit != v.bit || v.bytes.size() != 1 || !rd(row.bound, mask) || !writable(row.bound, 4)) return false;
        mask = v.bytes[0] ? mask | 1u << bit : mask & ~(1u << bit);
        return write_raw(row.bound, &mask, 4);
    }
    case Kind::bit128: {
        uint32_t bit = 0;
        uint64_t mask[2]{};
        if (!rd(row.base + kRowFlagBit, bit) || bit != v.bit || v.bytes.size() != 1 || !read_raw(mask, row.bound, 16) || !writable(row.bound, 16)) return false;
        uint64_t one = 1ull << (bit % 64);
        mask[bit / 64] = v.bytes[0] ? mask[bit / 64] | one : mask[bit / 64] & ~one;
        return write_raw(row.bound, mask, 16);
    }
    case Kind::string:
        return write_string(row.bound, v.text);
    case Kind::text_float:
        return v.bytes.size() == 4 && writable(row.bound + 0x10, 4) && write_string(row.bound, v.text) && write_raw(row.bound + 0x10, v.bytes.data(), 4);
    case Kind::radar: {
        Ptr second = rd_or<Ptr>(row.base + kRowRadarSecond);
        return v.bytes.size() == 8 && writable(row.bound, 4) && writable(second, 4) &&
            write_raw(row.bound, v.bytes.data(), 4) && write_raw(second, v.bytes.data() + 4, 4);
    }
    default:
        return false;
    }
}

std::string hex(const Value& v) {
    std::string out;
    char b[4];
    for (auto x : v.bytes) { std::snprintf(b, sizeof b, "%02x", x); out += b; }
    return out;
}

// Block type of the selected part: variant 0 of its definition (mirror variants share it).
Ptr block_key(Ptr component, std::string* name = nullptr) {
    Ptr definition = rd_or<Ptr>(component + kComponentDefinition);
    Ptr base = definition ? rd_or<Ptr>(definition) : 0;
    if (name) { *name = type_name(rd_or<Ptr>(component)); if (name->starts_with(".?AV")) *name = name->substr(4, name->size() - 6); }
    return base;
}

// ---- state -----------------------------------------------------------------------------------
Clipboard clipboard;
std::atomic<bool> want_copy{false}, want_paste{false};
bool active = false, faulted = false;

struct PasteState { Ptr target = 0, rows = 0; uint32_t count = 0, head = 0; uint64_t generation = ~0ull; bool enabled = false; } paste_cache;

void fail(const char* what) {
    faulted = true;
    qol::status(qol::settings_copy, "stopped: %s", what);
    swlog("settings copy: stopped: %s", what);
}

// ---- buttons ---------------------------------------------------------------------------------
struct VtableCopy { std::array<Ptr, kVtableCopySlots + 1> slots{}; Ptr table() { return reinterpret_cast<Ptr>(&slots[1]); } };
VtableCopy copy_table, paste_table;
Activate original_activate{};
SetEnabled set_enabled_native{};
Ptr point_button_table = 0;

void activate_copy(Ptr self, Ptr a, Ptr b, Ptr c) {
    bool enabled = rd_or<uint8_t>(self + kButtonEnabled) != 0;
    original_activate(self, a, b, c);
    swlog("settings copy: copy pressed%s", enabled ? "" : " (disabled)");
    if (enabled) want_copy = true;
}
void activate_paste(Ptr self, Ptr a, Ptr b, Ptr c) {
    bool enabled = rd_or<uint8_t>(self + kButtonEnabled) != 0;
    original_activate(self, a, b, c);
    swlog("settings copy: paste pressed%s", enabled ? "" : " (disabled)");
    if (enabled) want_paste = true;
}

bool prepare_tables(Ptr native_table) {
    if (point_button_table) return native_table == point_button_table;
    auto name = type_name(native_table);
    if (name != ".?AVc_ui_element_point_button@@" && name != ".?AUc_ui_element_point_button@@") {
        swlog("settings copy: the game's round button is a %s, not a point button", name.c_str());
        return false;
    }
    for (auto* copy : {&copy_table, &paste_table})
        for (size_t i = 0; i <= kVtableCopySlots; ++i)
            if (!rd(native_table - 8 + i * 8, copy->slots[i])) return false;
    original_activate = reinterpret_cast<Activate>(copy_table.slots[1 + kSlotActivate]);
    set_enabled_native = reinterpret_cast<SetEnabled>(copy_table.slots[1 + kSlotSetEnabled]);
    if (!in_image(reinterpret_cast<Ptr>(original_activate)) || !in_image(reinterpret_cast<Ptr>(set_enabled_native))) return false;
    copy_table.slots[1 + kSlotActivate] = reinterpret_cast<Ptr>(&activate_copy);
    paste_table.slots[1 + kSlotActivate] = reinterpret_cast<Ptr>(&activate_paste);
    point_button_table = native_table;
    return true;
}

Ptr child_with_table(Ptr parent, Ptr table) {
    Ring ring{};
    if (!rd(parent + kChildren, ring) || ring.count > ring.capacity || ring.count > 4096 || (ring.count && !ring.data)) return 0;
    for (uint32_t i = 0; i < ring.count; ++i) {
        Ptr child = rd_or<Ptr>(ring.data + (uint64_t(ring.head) + i) % ring.capacity * 8);
        if (child && rd_or<Ptr>(child) == table) return child;
    }
    return 0;
}

float button_x[2] = {0.03f, 0.19f}, button_y = 0.f;

Ptr make_button(Ptr parent, Ptr context, bool paste) {
    auto icon = make_string(paste ? "paste" : "copy");
    Ptr button = g.point_button(0, button_x[paste], button_y, 0, &icon, 0); // event 0: no editor event
    if (!button || !prepare_tables(rd_or<Ptr>(button))) throw std::runtime_error("native button not recognised");
    g.child_push(parent + kChildren, button);
    slot<Init>(button, kSlotInit)(button, context);
    *reinterpret_cast<Ptr*>(button + kParent) = parent;
    slot<SetParent>(button, kSlotSetParent)(button, parent);
    Ptr capsule = g.game_new(0xa8);
    g.capsule_tooltip(capsule, kButtonSize / 2, -0.119f, 0.f, 0.f, kTooltipColor, 1); // style 1: below, like the toolbar's own
    Ptr tooltip = g.attach_tooltip(button, context, capsule);
    Ptr content = g.game_new(0xa0);
    auto title = make_string(paste ? "PASTE SETTINGS" : "COPY SETTINGS");
    auto body = make_string(paste ? "Paste copied settings" : "Copy settings of this block to allow pasting into different ones");
    g.tool_tooltip(content, &title, &body, 0.56f);
    g.tooltip_content(tooltip, context, content);
    *reinterpret_cast<Ptr*>(button) = paste ? paste_table.table() : copy_table.table();
    swlog("settings copy: %s button created", paste ? "paste" : "copy");
    return button;
}

// The bubble is centred under its button; near the screen edge slide it right and keep its arrow on the button.
void fit_tooltip(Ptr button) {
    Ptr capsule = rd_or<Ptr>(button + kButtonTooltip);
    float x = 0, width = 0;
    if (!capsule || !rd(button + kX, x) || !rd(capsule + kWidth, width) || !(width > 0 && width < 4)) return;
    float left = std::max(kButtonSize / 2 - width / 2, kScreenMargin - x);
    if (rd_or<float>(capsule + kX) != left) write_raw(capsule + kX, &left, 4);
    Ring ring{};
    if (!rd(capsule + kChildren, ring) || ring.count > ring.capacity || ring.count > 16) return;
    for (uint32_t i = 0; i < ring.count; ++i) {
        Ptr child = rd_or<Ptr>(ring.data + (uint64_t(ring.head) + i) % ring.capacity * 8);
        if (!child) continue;
        auto& name = class_of(rd_or<Ptr>(child)).name;
        if (name != ".?AVmm_ui_element_image@@" && name != ".?AUmm_ui_element_image@@") continue;
        float arrow = kButtonSize / 2 - left - kArrowSize / 2;
        if (rd_or<float>(child + kX) != arrow) write_raw(child + kX, &arrow, 4);
    }
}

void move_button(Ptr button, float x, float y) {
    if (!button) return;
    if (rd_or<float>(button + kX) != x) write_raw(button + kX, &x, 4);
    if (rd_or<float>(button + kY) != y) write_raw(button + kY, &y, 4);
}
void set_enabled(Ptr button, Ptr context, bool on) {
    if (button && (rd_or<uint8_t>(button + kButtonEnabled) != 0) != on) set_enabled_native(button, context, on);
}
void set_visible(Ptr button, bool on) {
    if (button && (rd_or<uint8_t>(button + kVisible) != 0) != on) *reinterpret_cast<uint8_t*>(button + kVisible) = on;
}

// ---- copy / paste --------------------------------------------------------------------------
Ptr panel_target(Ptr panel) {
    Ptr drawer = rd_or<Ptr>(panel + kPanelDrawer);
    return drawer && rd_or<uint8_t>(drawer + kDrawerOpen) ? rd_or<Ptr>(panel + kPanelTarget) : 0;
}

void do_copy(Ptr panel) {
    Ptr target = panel_target(panel);
    if (!target) { swlog("settings copy: copy: no part selected"); return; }
    std::vector<Row> rows;
    uint32_t unsupported = 0;
    if (!read_rows(panel, rows, &unsupported)) { swlog("settings copy: panel rows unreadable"); return; }
    Clipboard next;
    next.key = block_key(target, &next.type_name);
    next.strict = next.type_name.find("microprocessor") != std::string::npos;
    if (!next.key) { swlog("settings copy: selected part has no readable block type"); return; }
    for (auto& row : rows) {
        Entry entry{row.id, {}};
        if (!read_value(row, entry.value)) { ++unsupported; swlog("settings copy: could not read \"%s\"", row.id.label.c_str()); continue; }
        if (log_rows) swlog("  copy %s \"%s\" #%u = %s \"%s\"", row.id.cls.c_str(), row.id.label.c_str(), row.id.occurrence, hex(entry.value).c_str(), entry.value.text.c_str());
        next.entries.push_back(std::move(entry));
    }
    if (next.entries.empty()) { swlog("settings copy: %s has no settings to copy", next.type_name.c_str()); return; }
    next.generation = clipboard.generation + 1;
    clipboard = std::move(next);
    swlog("settings copy: copied %zu settings from %s (%u skipped)", clipboard.entries.size(), clipboard.type_name.c_str(), unsupported);
}

bool inside(Ptr element, Ptr ancestor) {
    for (int depth = 0; element && depth < 64; ++depth, element = rd_or<Ptr>(element + kParent))
        if (element == ancestor) return true;
    return false;
}

void rebuild(Ptr panel, Ptr context, Ptr target) {
    // The rows are about to be deleted: don't leave the UI pointing at one of them.
    Ptr drawer = rd_or<Ptr>(panel + kPanelDrawer);
    for (size_t field : {kContextHover, kContextFocus})
        if (inside(rd_or<Ptr>(context + field), drawer)) *reinterpret_cast<Ptr*>(context + field) = 0;
    g.panel_clear(panel, context);
    *reinterpret_cast<Ptr*>(panel + kPanelTarget) = target;
    slot<BuildPanel>(target, kSlotBuildPanel)(target, context, panel);
    g.panel_open(panel, 1);
}

// ---- undo --------------------------------------------------------------------------------
// A paste becomes one native editor history step: the game's own "restore parts from snapshots" record
// pair (before, after), pushed exactly like the game's append does. Ctrl+Z / Ctrl+Y then run through the
// game's undo code, which reloads the part from the snapshot in place.
struct Snapshot {
    alignas(16) std::array<uint8_t, kSnapshotSize> bytes{};
    bool valid = false;
    Ptr address() { return reinterpret_cast<Ptr>(bytes.data()); }
    ~Snapshot() {
        if (valid) reinterpret_cast<Destroy>(rd_or<Ptr>(rd_or<Ptr>(address())))(address(), 0);
    }
};
Ptr editor_of(Ptr context) {
    Ptr editor = context - kEditorFromContext;
    auto& name = class_of(rd_or<Ptr>(editor)).name;
    return name == ".?AVc_game_state_vehicle_editor@@" || name == ".?AUc_game_state_vehicle_editor@@" ? editor : 0;
}
bool take_snapshot(Ptr editor, Ptr component, Snapshot& out) {
    if (!undo_available || !editor || rd_or<uint32_t>(editor + kSerializerMode) != 1) return false;
    g.capture(out.address(), component, editor + kSerializer);
    out.valid = in_image(rd_or<Ptr>(out.address()));
    return out.valid;
}
struct HistoryView { Ptr data = 0; uint32_t count = 0, cursor = 0; bool operator==(const HistoryView&) const = default; };
HistoryView history_view(Ptr editor) {
    Ring ring{};
    if (!editor || !rd(editor + kHistory, ring)) return {};
    return {ring.data, ring.count, rd_or<uint32_t>(editor + kHistory + kHistoryCursor)};
}
HistoryView seen_history;
Ptr seen_editor = 0;

void push_record(Ptr editor, Snapshot& snapshot) {
    Ptr history = editor + kHistory;
    Ptr list_data[1] = {snapshot.address()};
    Ring list{reinterpret_cast<Ptr>(list_data), 1, 0, 1};
    Ptr record = g.game_new(kRecordSize);
    g.record_replace(record, kRecordReplace, g.apply_replace, &list, editor);
    auto& ring = *reinterpret_cast<Ring*>(history);
    if (ring.count == ring.capacity) g.ring_grow(history, std::max<uint32_t>(ring.capacity * 2, 0x20));
    ring.count += 1;
    *reinterpret_cast<Ptr*>(ring.data + (uint64_t(ring.head) - 1 + ring.count) % ring.capacity * 8) = record;
}
bool record_paste(Ptr editor, Snapshot& before, Snapshot& after) {
    Ptr history = editor + kHistory;
    Ring ring{};
    if (!rd(history, ring) || ring.count > ring.capacity || (ring.capacity && !ring.data)) return false;
    auto& cursor = *reinterpret_cast<uint32_t*>(history + kHistoryCursor);
    while (cursor < reinterpret_cast<Ring*>(history)->count) g.history_erase(history, cursor); // drop redo steps
    push_record(editor, before);
    cursor = reinterpret_cast<Ring*>(history)->count;
    push_record(editor, after);
    return true;
}

void do_paste(Ptr panel, Ptr context) {
    Ptr target = panel_target(panel);
    if (!target || clipboard.empty()) { swlog("settings copy: paste: %s", target ? "clipboard empty" : "no part selected"); return; }
    std::set<RowId> done;
    size_t written = 0, failed = 0;
    Ptr editor = editor_of(context);
    Snapshot before, after;
    bool undoable = take_snapshot(editor, target, before);
    for (int pass = 0; pass < kPastePasses; ++pass) {
        std::vector<Row> rows;
        if (!read_rows(panel, rows)) break;
        std::vector<std::pair<ChangeCallback, Ptr>> callbacks;
        size_t this_pass = 0;
        if (pass == 0) {
            std::vector<RowId> ids;
            for (auto& row : rows) ids.push_back(row.id);
            if (!compatible(clipboard, block_key(target), ids)) { swlog("settings copy: paste: not the same kind of block"); return; }
        }
        for (auto& row : rows) {
            if (done.contains(row.id)) continue;
            const Entry* entry = clipboard.find(row.id);
            if (!entry) continue;
            done.insert(row.id);
            Value current;
            bool had = read_value(row, current);
            if (had && same_value(current, entry->value)) continue;
            if (!write_value(row, entry->value)) { ++failed; swlog("settings copy: could not write \"%s\"", row.id.label.c_str()); continue; }
            if (log_rows) swlog("  paste %s \"%s\" #%u = %s \"%s\"", row.id.cls.c_str(), row.id.label.c_str(), row.id.occurrence, hex(entry->value).c_str(), entry->value.text.c_str());
            ++this_pass;
            if (row.type.callback) {
                auto fn = rd_or<Ptr>(row.base + kRowCallback);
                if (in_image(fn)) callbacks.emplace_back(reinterpret_cast<ChangeCallback>(fn), rd_or<Ptr>(row.base + kRowCallbackData));
            }
        }
        // Rows are not touched after this point: a callback may itself rebuild the panel.
        for (auto& [fn, data] : callbacks) fn(context, data);
        written += this_pass;
        if (!this_pass) break;
        rebuild(panel, context, target);
    }
    if (written) {
        if (undoable && panel_target(panel) == target && take_snapshot(editor, target, after) && record_paste(editor, before, after)) {
            seen_history = history_view(editor);
        } else {
            swlog("settings copy: this paste can't be undone (no editor history available)");
        }
    }
    swlog("settings copy: pasted %zu settings into %s (%zu failed)", written, clipboard.type_name.c_str(), failed);
}

bool paste_allowed(Ptr panel) {
    Ptr target = panel_target(panel);
    Ring ring{};
    rd(panel + kPanelRows, ring);
    if (target == paste_cache.target && ring.data == paste_cache.rows && ring.count == paste_cache.count &&
        ring.head == paste_cache.head && clipboard.generation == paste_cache.generation) return paste_cache.enabled;
    paste_cache = {target, ring.data, ring.count, ring.head, clipboard.generation, false};
    if (!target || clipboard.empty()) return false;
    std::vector<Row> rows;
    if (!read_rows(panel, rows)) return false;
    std::vector<RowId> ids;
    for (auto& row : rows) ids.push_back(row.id);
    return paste_cache.enabled = compatible(clipboard, block_key(target), ids);
}

// ---- hotkeys -------------------------------------------------------------------------------
// Polled on the editor frame: the game window must be in front and no text box may have focus.
// A hotkey presses the on-screen button, so it flashes like a click and obeys its disabled state.
struct Hotkey { std::atomic<uint64_t> bound{0}; bool down = false; uint64_t flash_until = 0; }; // bound: modifiers << 32 | key
Hotkey hotkey_copy, hotkey_paste;

bool game_in_front() {
    DWORD pid = 0;
    HWND window = GetForegroundWindow();
    return window && GetWindowThreadProcessId(window, &pid) && pid == GetCurrentProcessId();
}
bool typing(Ptr context) {
    Ptr focus = rd_or<Ptr>(context + kContextFocus);
    if (!focus) return false;
    auto& name = class_of(rd_or<Ptr>(focus)).name;
    return name.find("editbox") != std::string::npos || name.find("edit_box") != std::string::npos ||
        name.find("textbox") != std::string::npos || name.find("text_box") != std::string::npos;
}
bool pressed(Hotkey& key, bool front) {
    const uint64_t bound = key.bound;
    bool now = front && uint32_t(bound) && (GetAsyncKeyState(int(uint32_t(bound))) & 0x8000) && editor_keys::modifiers_now() == uint32_t(bound >> 32);
    bool edge = now && !key.down;
    key.down = now;
    return edge;
}
// Our buttons use the copied vtables (outside the game image), so call through those copies directly.
template<class F> F button_slot(size_t index) { return reinterpret_cast<F>(copy_table.slots[1 + index]); }
void press_button(Hotkey& key, Ptr button, Ptr context, bool paste) {
    if (!button || !rd_or<uint8_t>(button + kButtonEnabled) || !rd_or<uint8_t>(button + kVisible)) return;
    (paste ? activate_paste : activate_copy)(button, context, 0, 0); // pressed look + the action
    key.flash_until = GetTickCount64() + kFlashMs;
}
void end_flash(Hotkey& key, Ptr button, Ptr context) {
    if (!key.flash_until || GetTickCount64() < key.flash_until) return;
    key.flash_until = 0;
    if (button) button_slot<ButtonState>(rd_or<Ptr>(context + kContextHover) == button ? kSlotHoverEnter : kSlotHoverLeave)(button);
}
constexpr swml_input::Binding kCopyDefault{'C', SWML_KEY_CTRL}, kPasteDefault{'V', SWML_KEY_CTRL};
swml_input::Binding read_key(Hotkey& key, const char* id, swml_input::Binding fallback) {
    const auto b = editor_keys::binding(id, fallback);
    key.bound = uint64_t(b.modifiers) << 32 | b.key;
    return b;
}
void read_keys() { // also after every change of the settings: Controls' Apply writes them there
    const auto copy = read_key(hotkey_copy, "editor_qol.copy", kCopyDefault), paste = read_key(hotkey_paste, "editor_qol.paste", kPasteDefault);
    static std::string said;
    std::string now = swml_input::format(copy) + " / " + swml_input::format(paste);
    if (now != said) swlog("settings copy: keys %s", now.c_str());
    said = std::move(now);
}
bool setting_on(const char* id, bool fallback) {
    std::string json;
    if (swml4::get(id, json) != SWML_OK) return fallback;
    try {
        auto v = swml_json::parse(json);
        if (v.is_bool()) return v.boolean();
        if (v.is_number()) return v.number() != 0;
        if (v.is_string()) return v.string() == "1" || v.string() == "true";
    } catch (...) {}
    return fallback;
}

// ---- the hook ------------------------------------------------------------------------------
void update_buttons(Ptr panel, Ptr context) {
    Ptr root = context - kRootFromContext;
    // Children of the top toolbar: drawn and clicked like its own buttons, and under editor dialogs.
    Ptr editor_ui = child_with_table(root, vt_interface);
    Ptr parent = editor_ui ? child_with_table(editor_ui, vt_toolbar) : 0;
    if (!parent) return;
    Ptr copy = point_button_table ? child_with_table(parent, copy_table.table()) : 0;
    Ptr paste = point_button_table ? child_with_table(parent, paste_table.table()) : 0;
    if (!copy) copy = make_button(parent, context, false);
    if (!paste) paste = make_button(parent, context, true);
    Ptr target = panel_target(panel);
    bool front = game_in_front(), text = typing(context);
    if (pressed(hotkey_copy, front) && !text) press_button(hotkey_copy, copy, context, false);
    if (pressed(hotkey_paste, front) && !text) press_button(hotkey_paste, paste, context, true);
    end_flash(hotkey_copy, copy, context);
    end_flash(hotkey_paste, paste, context);
    const ButtonPlace at = button_place(rd_or<float>(parent + kWidth), button_x[0], button_y);
    move_button(copy, at.copy_x, at.y);
    move_button(paste, at.paste_x, at.y);
    fit_tooltip(copy);
    fit_tooltip(paste);
    set_visible(copy, target != 0);
    set_visible(paste, target != 0);
    set_enabled(copy, context, target != 0);
    set_enabled(paste, context, paste_allowed(panel));
}

// After a fault, take the buttons away instead of leaving dead ones on screen.
void hide_buttons(Ptr context) {
    Ptr editor_ui = child_with_table(context - kRootFromContext, vt_interface);
    Ptr parent = editor_ui ? child_with_table(editor_ui, vt_toolbar) : 0;
    if (!parent || !point_button_table) return;
    set_visible(child_with_table(parent, copy_table.table()), false);
    set_visible(child_with_table(parent, paste_table.table()), false);
}

// Native undo/redo reload a part in place; the open panel would write its old values back next frame,
// so rebuild it whenever the history cursor moves without a new step being added.
void follow_history(Ptr panel, Ptr context) {
    Ptr editor = editor_of(context);
    auto now = history_view(editor);
    bool moved = editor == seen_editor && now.data == seen_history.data && now.count == seen_history.count &&
        now.cursor != seen_history.cursor;
    seen_editor = editor;
    seen_history = now;
    Ptr target = panel_target(panel);
    if (moved && target) {
        rebuild(panel, context, target);
        paste_cache = {};
    }
}

void row_update_hook(Ptr panel, Ptr traversal, Ptr context, Ptr extra) {
    if (active && faulted) hide_buttons(context);
    if (active && !faulted) {
        try {
            follow_history(panel, context);
            if (want_paste.exchange(false)) { want_copy = false; do_paste(panel, context); paste_cache = {}; }
            update_buttons(panel, context);
        } catch (const std::exception& e) { fail(e.what()); }
    }
    original_row_update(panel, traversal, context, extra);
    if (active && !faulted && want_copy.exchange(false)) {
        try { do_copy(panel); } catch (const std::exception& e) { fail(e.what()); }
    }
}

template<class F> bool bind(const char* name, F& out) {
    out = F{};
    for (auto& p : patterns::all) // the first form that matches (a name can have two)
        if (!std::strcmp(p.name, name) && (out = (F)native_find_pattern(p.bytes)) != F{}) return true;
    swlog("settings copy: game function \"%s\" not found (game updated?)", name);
    return false;
}
} // namespace

bool install() {
    image_begin = game_base();
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image_begin);
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image_begin + dos->e_lfanew);
    image_end = image_begin + nt->OptionalHeader.SizeOfImage;
    log_rows = setting_on("log_rows", false);
    read_keys();
    button_x[0] = float(swml4::number("button_x", 0.03));
    button_x[1] = button_x[0] + 0.16f;
    button_y = float(swml4::number("button_y", 0.0));
    bool ok = bind("row_update", g.row_update) & bind("panel_clear", g.panel_clear) & bind("panel_open", g.panel_open) &
        bind("string_reserve", g.string_reserve) & bind("point_button", g.point_button) & bind("child_push", g.child_push) &
        bind("capsule_tooltip", g.capsule_tooltip) & bind("attach_tooltip", g.attach_tooltip) &
        bind("tool_tooltip", g.tool_tooltip) & bind("tooltip_content", g.tooltip_content) & bind("game_new", g.game_new);
    undo_available = bind("capture", g.capture) & bind("record_kind4", g.record_replace) &
        bind("apply_kind4", g.apply_replace) & bind("history_erase", g.history_erase) & bind("history_append", g.history_append);
    if (undo_available) {
        // The list-grow helper is a tiny template with many identical copies: take it from the game's own append.
        auto call_target = [](Ptr site) -> Ptr {
            return rd_or<uint8_t>(site) == 0xE8 ? site + 5 + Ptr(intptr_t(rd_or<int32_t>(site + 1))) : 0;
        };
        Ptr erase = call_target(g.history_append + kAppendEraseCall);
        g.ring_grow = reinterpret_cast<RingGrow>(call_target(g.history_append + kAppendGrowCall));
        undo_available = erase == reinterpret_cast<Ptr>(g.history_erase) && in_image(reinterpret_cast<Ptr>(g.ring_grow));
    }
    if (!undo_available) swlog("settings copy: pastes can't be undone on this game version (history code differs)");
    vt_interface = native_find_vtable("c_ui_vehicle_editor_interface");
    vt_toolbar = native_find_vtable("c_ui_vehicle_editor_top_toolbar");
    if (!ok || !vt_interface || !vt_toolbar) {
        qol::status(qol::settings_copy, "unavailable: the game's editor code differs from the supported version");
        return false;
    }
    if (!hook_address(reinterpret_cast<Ptr>(g.row_update), reinterpret_cast<void*>(&row_update_hook), reinterpret_cast<void**>(&original_row_update))) {
        qol::status(qol::settings_copy, "unavailable: could not hook the editor properties panel");
        return false;
    }
    active = true;
    settings_follow(&read_keys);
    editor_keys::add_row("editor_qol.copy", "Copy Block Settings", kCopyDefault);
    const auto where = editor_keys::add_row("editor_qol.paste", "Paste Block Settings", kPasteDefault);
    qol::status(qol::settings_copy, "active: copy and paste block settings in the editor");
    swlog("settings copy: active (keys %s, rows log %s)", editor_keys::where_text(where), log_rows ? "on" : "off");
    return true;
}
} // namespace esc

#include "build_time.h"
#include "ledger.h"
#include "native_patterns.h"
#include "qol_status.h"
#include "settings_copy/native_patterns.h"

#include "hooks.h"
#include "log.h"
#include "resolve.h"
#include "sdk_v4.hpp"

#include <windows.h>
#include <shlobj.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace build_time {
namespace {
using Ptr = uintptr_t;
struct GameString { char* data; uint32_t len, cap; };
struct Ring { Ptr data; uint32_t capacity, head, count; };

// Layout read by the patterned code (see native_patterns.h).
constexpr size_t kGridCount = 0x68, kGridCell = 0x98;
constexpr size_t kCardChildren = 0x30, kCardBack = 0x58, kCardNameRow = 0x70, kCardDateRow = 0x78, kCardFile = 0xe8;
constexpr size_t kCardPicture = 0x108;
constexpr size_t kX = 0x08, kY = 0x0c, kWidth = 0x10, kHeight = 0x14, kAnchor = 0x18, kParent = 0x20;
constexpr size_t kRowText = 0x80, kRowStyle = 0x90, kRowSize = 0xb8;
constexpr size_t kSlotInit = 1, kSlotSetParent = 29, kSlotVisible = 30;
constexpr const char* kIcon = "timer"; // the game's icon atlas, next to the card's "messages" and "calendar"
constexpr const wchar_t* kStore = L"build_time.txt";

using GameNew = Ptr (*)(size_t);
using Reserve = void (*)(GameString*, uint32_t);
using ChildPush = Ptr (*)(Ptr ring, Ptr child);
using RowCtor = Ptr (*)(Ptr self, float x, float y, float w, float h, uint32_t anchor, GameString* icon,
                        GameString* text, uint32_t align, uint32_t back, uint32_t fore, float a, float b, uint32_t c);
using RowText = void (*)(Ptr self, Ptr context, GameString* text);
using Init = void (*)(Ptr self, Ptr context);
using SetParent = void (*)(Ptr self, Ptr parent);
using GridAdd = Ptr (*)(Ptr grid, Ptr context, Ptr name, Ptr a4, Ptr stamp, Ptr xml, Ptr png, Ptr a8, Ptr a9, Ptr a10,
                        Ptr a11);
using CardDate = void (*)(Ptr card, Ptr context, Ptr stamp);
using Visible = void (*)(Ptr self, Ptr context, uint64_t shown);
using CardPicture = void (*)(Ptr card, Ptr context, Ptr png, uint64_t kind);
using Load = uint64_t (*)(Ptr editor, Ptr app, Ptr state, GameString* path, uint64_t kind);
using Save = void (*)(Ptr editor, Ptr app, Ptr state, GameString* name, uint64_t flag);
using Reset = void (*)(Ptr editor);
using Autosave = void (*)(Ptr editor, Ptr app, Ptr state);
// Editor enter takes 4 arguments (editor, 2 more, the game object with the workbench data); check_hook_args.py reads
// its rbp frame as up to 28, so all 28 slots are passed on.
using Enter = void (*)(Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr,
                       Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr, Ptr);

struct Natives {
    GameNew game_new{};
    Reserve reserve{};
    ChildPush child_push{};
    RowCtor row_ctor{};
    RowText row_text{};
} g;
GridAdd original_grid_add{};
CardDate original_card_date{};
Visible original_card_visible{};
CardPicture original_card_picture{};
Load original_load{};
Save original_save{}, original_save_selection{};
Reset original_reset{};
Autosave original_autosave{};
Enter original_enter{};
int32_t returned_size_at = 0;      // returned vehicle data size in editor enter's 4th argument (0: not handled)
thread_local bool returning = false; // inside editor enter, a vehicle from the world is being set up

Ptr image_begin = 0, image_end = 0;
Ptr row_vtable = 0;
Ptr picture_vtable = 0;
Ptr save_menu_vtable = 0;
float pitch = 0;     // card row height and spacing, read from the card's own init code

// Set once every hook is in place: hooks can't be removed, so after a partial install they only pass calls through.
std::atomic<bool> active{false};
// Save Folders' card hooks (see build_time.h).
std::atomic<RowOverride> row_override{nullptr};
std::atomic<CardVisible> card_visible_extra{nullptr};
bool card_visible_hooked = false; // card_visible_hook is in place (with Build Time or only for the callback)
std::mutex lock;     // the ledger: editor update, UI updates and the menus can run on different threads
Ledger ledger;
uint64_t idle_limit_ms = 5 * 60 * 1000;
Activity activity;
std::unordered_map<Ptr, uint32_t> tall_grids; // grid -> the cell height bits we gave it
bool store_failed_logged = false;

// ---- guarded memory ------------------------------------------------------------------------------------------------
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
bool in_image(Ptr p) { return p >= image_begin && p < image_end; }

bool read_string(Ptr at, std::string& out) {
    GameString s{};
    out.clear();
    if (!rd(at, s)) return false;
    if (!s.len) return true;
    if (!s.data || s.len >= s.cap || s.cap > (1u << 16)) return false;
    out.resize(s.len);
    return read_raw(out.data(), reinterpret_cast<Ptr>(s.data), s.len);
}
// A temporary in the game's string allocator, for the native calls that take one over and free it.
bool make_string(const std::string& text, GameString& out) {
    out = {};
    const auto n = uint32_t(text.size());
    g.reserve(&out, n + 1);
    if (!out.data || out.cap < n + 1) return false;
    std::memcpy(out.data, text.c_str(), n + 1);
    out.len = n;
    return true;
}
template <class F> F slot(Ptr object, size_t index) {
    const Ptr table = rd_or<Ptr>(object);
    const Ptr fn = in_image(table) ? rd_or<Ptr>(table + index * 8) : 0;
    return in_image(fn) ? reinterpret_cast<F>(fn) : nullptr;
}
bool is_row(Ptr p) { return p && rd_or<Ptr>(p) == row_vtable; }

// ---- storage -------------------------------------------------------------------------------------------------------
void store_locked() {
    const std::string text = serialize(ledger.saved);
    const auto result = swml2::write(kStore, text.data(), uint32_t(text.size()));
    if (result != SWML_OK && !store_failed_logged) {
        store_failed_logged = true;
        swlog("build time: could not write %ls (%d); times are kept until the game closes", kStore, int(result));
    }
}
void load_store() {
    std::vector<uint8_t> bytes;
    const auto result = swml2::read(kStore, bytes);
    if (result == SWML_NOT_FOUND || (result == SWML_OK && bytes.empty())) return;
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (result != SWML_OK || !parse(text, ledger.saved)) {
        // Keep the unreadable file for a look instead of overwriting it with an empty list.
        if (result == SWML_OK) swml2::write(L"build_time.unreadable.txt", bytes.data(), uint32_t(bytes.size()));
        swlog("build time: %ls could not be read (%d); starting without recorded times", kStore, int(result));
        return;
    }
    swlog("build time: %zu vehicle times loaded", ledger.saved.size());
}

// The game keeps its files under %APPDATA%\Stormworks. A file whose time did not change was not written.
struct Stamp { bool ok = false; FILETIME time{}; };
Stamp stamp(const std::string& relative) {
    Stamp out;
    PWSTR roaming = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) return out;
    std::wstring path(roaming);
    CoTaskMemFree(roaming);
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, relative.data(), int(relative.size()), nullptr, 0);
    if (n <= 0) return out;
    std::wstring tail(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, relative.data(), int(relative.size()), tail.data(), n);
    for (auto& c : tail) if (c == L'/') c = L'\\';
    path += L"\\Stormworks\\" + tail;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return out;
    out.ok = true;
    out.time = data.ftLastWriteTime;
    return out;
}
// Unknown (the file can't be looked at, e.g. another data folder) counts as written.
bool written(const Stamp& before, const Stamp& after) {
    if (!after.ok || !before.ok) return true;
    return CompareFileTime(&before.time, &after.time) != 0;
}

// ---- card rows -----------------------------------------------------------------------------------------------------
// A grid that lists the user's vehicles gets cells one row taller before its first card. The game then makes every
// card, and with it the card's background (its hover and selection highlight), one row taller, and lays out and
// scrolls the grid by that cell height. The new row goes at the top of the card, and the card's top-anchored parts
// (picture and the buttons on it) move down by one row, so the picture keeps its vanilla gap to the rows below it.
struct RowLayout {
    float x = 0, y = 0, width = 0, height = 0;
    uint32_t anchor = 0;
    uint32_t style[6]{};
};
int layout_reports = 0; // a card that doesn't read as expected is logged, a few times per session
// The card's date and name rows and its picture are the vanilla ones: rows one pitch apart and pitch high, bottom
// anchored; the picture top anchored. The new row copies the date row, in the same column, top anchored at the top.
bool card_layout(Ptr card, RowLayout& out) {
    const Ptr date = rd_or<Ptr>(card + kCardDateRow), name = rd_or<Ptr>(card + kCardNameRow);
    const Ptr picture = rd_or<Ptr>(card + kCardPicture), back = rd_or<Ptr>(card + kCardBack);
    if (!is_row(date) || !is_row(name) || !picture || rd_or<Ptr>(picture) != picture_vtable || !back) {
        if (layout_reports++ < 4)
            swlog("build time: card %p parts are not the expected classes (date %p, name %p, picture %p)", (void*)card,
                  (void*)rd_or<Ptr>(date), (void*)rd_or<Ptr>(name), (void*)rd_or<Ptr>(picture));
        return false;
    }
    float name_y = 0, name_h = 0, picture_y = 0;
    uint32_t name_anchor = 0, date_anchor = 0, picture_anchor = 0;
    if (!rd(date + kX, out.x) || !rd(date + kY, out.y) || !rd(date + kWidth, out.width) ||
        !rd(date + kHeight, out.height) || !rd(date + kAnchor, date_anchor) || !rd(name + kY, name_y) ||
        !rd(name + kHeight, name_h) || !rd(name + kAnchor, name_anchor) || !rd(picture + kY, picture_y) ||
        !rd(picture + kAnchor, picture_anchor) || !read_raw(out.style, date + kRowStyle, sizeof out.style))
        return false;
    const auto close = [](float a, float b) { return std::isfinite(a) && std::fabs(a - b) < 1e-4f; };
    if (!close(out.height, pitch) || !close(name_h, pitch) || !close(name_y - out.y, pitch) || name_anchor != date_anchor ||
        date_anchor < 6 || date_anchor > 8 || picture_anchor > 2 || !std::isfinite(picture_y) || picture_y > 0 ||
        picture_y < -0.3f || !std::isfinite(out.width) || out.width <= 0) {
        if (layout_reports++ < 4)
            swlog("build time: card %p layout differs: date y %.4f h %.4f anchor %u w %.4f, name y %.4f h %.4f anchor %u, "
                  "picture y %.4f anchor %u", (void*)card, out.y, out.height, date_anchor, out.width, name_y, name_h,
                  name_anchor, picture_y, picture_anchor);
        return false;
    }
    out.anchor = date_anchor - 6; // bottom left/centre/right -> top left/centre/right
    out.y = 0;                    // flush with the card's top edge, as the date row is with its bottom edge
    return true;
}

template <class F> bool each_child(Ptr card, F&& f) {
    Ring ring{};
    if (!rd(card + kCardChildren, ring) || !ring.data || !ring.capacity || ring.count > ring.capacity || ring.count > 256)
        return false;
    for (uint32_t i = 0; i < ring.count; ++i) f(rd_or<Ptr>(ring.data + ((uint64_t(ring.head) + i) % ring.capacity) * 8));
    return true;
}
// Down by one row: every top-anchored part of the card except its background.
void lower_top_parts(Ptr card) {
    const Ptr back = rd_or<Ptr>(card + kCardBack);
    each_child(card, [&](Ptr child) {
        uint32_t anchor = 0;
        float y = 0;
        if (!child || child == back || !rd(child + kAnchor, anchor) || anchor > 2 || !rd(child + kY, y)) return;
        y -= pitch; // upward positive
        write_raw(child + kY, &y, sizeof y);
    });
}

// The vehicle file a card shows. Load menu cards carry the file's path; Save menu cards carry the vehicle name.
bool under_save_menu(Ptr element) {
    Ptr p = element;
    for (int depth = 0; save_menu_vtable && p && depth < 12; ++depth) {
        if (rd_or<Ptr>(p) == save_menu_vtable) return true;
        p = rd_or<Ptr>(p + kParent);
    }
    return false;
}
bool file_key(const std::string& file, Ptr element, std::string& key) {
    if (file.empty()) return false;
    if (file.find_first_of("/\\") != std::string::npos) {
        key = key_of(file);
        return user_vehicle(key);
    }
    if (!under_save_menu(element)) return false;
    key = save_key(file);
    return true;
}
// The vehicle being edited shows its running total (time so far, saved or not); every other card its saved time.
// A card Save Folders owns shows its own text instead.
std::string card_text(Ptr card, std::string* icon = nullptr) {
    if (const auto override_fn = row_override.load()) {
        std::string i, t;
        if (override_fn(card, i, t)) {
            if (icon) *icon = i;
            return t;
        }
    }
    std::string file, key;
    uint64_t ms = 0;
    if (read_string(card + kCardFile, file) && file_key(file, card, key)) {
        if (!ledger.current.empty() && key == ledger.current) ms = ledger.total();
        else ledger.lookup(key, ms);
    }
    return format(ms);
}

// Our row among the card's children: a text_icon at our position.
Ptr find_row(Ptr card) {
    RowLayout layout;
    if (!card_layout(card, layout)) return 0;
    Ptr found = 0;
    each_child(card, [&](Ptr child) {
        float y = 0;
        uint32_t anchor = 0;
        if (!found && is_row(child) && rd(child + kY, y) && y == layout.y && rd(child + kAnchor, anchor) &&
            anchor == layout.anchor && rd_or<Ptr>(child + kParent) == card)
            found = child;
    });
    return found;
}

void add_row(Ptr card, Ptr context) {
    RowLayout l;
    if (!card_layout(card, l)) return;
    std::string icon_name = kIcon;
    const std::string text = card_text(card, &icon_name);
    const Ptr row = g.game_new(kRowSize);
    if (!row) return;
    GameString icon{}, label{};
    if (!make_string(icon_name, icon) || !make_string(text, label)) return; // leaks at most one small block
    float a, b;
    std::memcpy(&a, &l.style[3], 4);
    std::memcpy(&b, &l.style[4], 4);
    g.row_ctor(row, l.x, l.y, l.width, l.height, l.anchor, &icon, &label, l.style[0], l.style[1], l.style[2], a, b,
               l.style[5]);
    // Nothing reaches the card's children unless the row can be initialised exactly like the card's own rows.
    const auto init = is_row(row) ? slot<Init>(row, kSlotInit) : nullptr;
    const auto set_parent = is_row(row) ? slot<SetParent>(row, kSlotSetParent) : nullptr;
    if (!init || !set_parent) return;
    lower_top_parts(card);
    g.child_push(card + kCardChildren, row);
    init(row, context);
    write_raw(row + kParent, &card, sizeof card);
    set_parent(row, card);
    static bool first = true;
    if (first) {
        first = false;
        swlog("build time: first card row added (\"%s\")", text.c_str());
    }
}

// Rewrites the row only when its text changed (the setter re-lays the text out).
void refresh_row(Ptr card, Ptr context, Ptr row = 0) {
    if (!row) row = find_row(card);
    if (!row) return;
    const std::string text = card_text(card);
    std::string shown;
    if (read_string(row + kRowText, shown) && shown == text) return;
    GameString label{};
    if (make_string(text, label)) g.row_text(row, context, &label);
}

bool tall_grid(Ptr grid, Ptr file_string) {
    uint32_t cell_bits = 0, count = 0;
    if (!rd(grid + kGridCell, cell_bits) || !rd(grid + kGridCount, count)) return false;
    const auto it = tall_grids.find(grid);
    if (it != tall_grids.end() && it->second == cell_bits) return true;
    std::string file, key;
    if (count || !read_string(file_string, file) || !file_key(file, grid, key)) return false;
    float cell;
    std::memcpy(&cell, &cell_bits, 4);
    if (!std::isfinite(cell) || cell < 0.3f || cell > 2.0f) return false;
    const float taller = cell + pitch;
    uint32_t taller_bits;
    std::memcpy(&taller_bits, &taller, 4);
    if (!write_raw(grid + kGridCell, &taller, sizeof taller)) return false;
    tall_grids[grid] = taller_bits;
    return true;
}

Ptr grid_add_hook(Ptr grid, Ptr context, Ptr name, Ptr a4, Ptr stamp_, Ptr file, Ptr png, Ptr a8, Ptr a9, Ptr a10,
                  Ptr a11) {
    if (!active) return original_grid_add(grid, context, name, a4, stamp_, file, png, a8, a9, a10, a11);
    bool tall = false;
    {
        std::lock_guard guard(lock);
        tall = tall_grid(grid, file);
    }
    const Ptr card = original_grid_add(grid, context, name, a4, stamp_, file, png, a8, a9, a10, a11);
    if (tall && card) {
        std::lock_guard guard(lock);
        add_row(card, context);
    }
    return card;
}

// A new thumbnail (the file changed, e.g. the autosave) replaces the card's picture with one at the vanilla height:
// it moves down by one row like the original picture did. The background is remade at the card's (taller) size.
void card_picture_hook(Ptr card, Ptr context, Ptr png, uint64_t kind) {
    original_card_picture(card, context, png, kind);
    if (!active) return;
    std::lock_guard guard(lock);
    if (!tall_grids.count(rd_or<Ptr>(card + kParent)) || !find_row(card)) return;
    const Ptr picture = rd_or<Ptr>(card + kCardPicture);
    float y = 0;
    if (!picture || rd_or<Ptr>(picture) != picture_vtable || !rd(picture + kY, y) || !std::isfinite(y) || y <= -pitch)
        return; // already below the row
    y -= pitch; // upward positive
    write_raw(picture + kY, &y, sizeof y);
}

// The card shows and hides (and fades) only the parts it knows by name: our row gets the same call right after them.
void card_visible_hook(Ptr card, Ptr context, uint64_t shown) {
    original_card_visible(card, context, shown);
    if (active) {
        std::lock_guard guard(lock);
        if (tall_grids.count(rd_or<Ptr>(card + kParent))) {
            const Ptr row = find_row(card);
            // Shown (the menu opened, a tab or search brought the card back): the time is brought up to date first.
            if (row && (shown & 0xff)) refresh_row(card, context, row);
            if (const auto visible = row ? slot<Visible>(row, kSlotVisible) : nullptr) visible(row, context, shown);
        }
    }
    // Last, so Save Folders can hide what it hides (this row included) after everything else is shown.
    if (const auto extra = card_visible_extra.load()) extra(card, context, shown);
}

// The menus rewrite a card's date when its file changed: its time may have changed with it.
void card_date_hook(Ptr card, Ptr context, Ptr stamp_) {
    original_card_date(card, context, stamp_);
    if (!active) return;
    std::lock_guard guard(lock);
    refresh_row(card, context);
}

// ---- editor --------------------------------------------------------------------------------------------------------
uint64_t load_hook(Ptr editor, Ptr app, Ptr state, GameString* path, uint64_t kind) {
    std::string file;
    const bool known = read_string(reinterpret_cast<Ptr>(path), file) && !file.empty(); // the load frees it
    const uint64_t result = original_load(editor, app, state, path, kind);
    const auto code = uint32_t(result);
    if (active && known && (code == 0 || code == 3)) { // loaded (3: with a notice)
        std::lock_guard guard(lock);
        if (ledger.loaded(key_of(file))) store_locked();
    }
    return result;
}

void save_hook(Ptr editor, Ptr app, Ptr state, GameString* name, uint64_t flag) {
    std::string vehicle;
    const bool known = read_string(reinterpret_cast<Ptr>(name), vehicle) && !vehicle.empty(); // the save frees it
    const std::string key = known ? save_key(vehicle) : std::string();
    const Stamp before = known ? stamp(key) : Stamp{};
    original_save(editor, app, state, name, flag);
    if (!active || !known || !written(before, stamp(key))) return;
    std::lock_guard guard(lock);
    ledger.saved_as(key);
    store_locked();
}

// "Save selection" writes a different vehicle under this name.
void save_selection_hook(Ptr editor, Ptr app, Ptr state, GameString* name, uint64_t flag) {
    std::string vehicle;
    const bool known = read_string(reinterpret_cast<Ptr>(name), vehicle) && !vehicle.empty();
    const std::string key = known ? save_key(vehicle) : std::string();
    const Stamp before = known ? stamp(key) : Stamp{};
    original_save_selection(editor, app, state, name, flag);
    if (!active || !known || !written(before, stamp(key))) return;
    std::lock_guard guard(lock);
    ledger.replaced(key);
    store_locked();
}

void reset_hook(Ptr editor) {
    original_reset(editor);
    if (!active) return;
    // The first reset of an editor enter that was handed a vehicle comes right after that vehicle was set up. Any
    // later one in the same enter (the vehicle didn't fit the workbench) empties it as usual.
    const bool from_world = returning;
    returning = false;
    std::lock_guard guard(lock);
    if (from_world) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            swlog("build time: a vehicle came back to the workbench; it continues at %s", format(ledger.total()).c_str());
        }
        if (ledger.returned()) store_locked();
        return;
    }
    if (ledger.reset()) store_locked();
}

// Entering the editor: with a vehicle handed over from the world (taken back to the workbench), the editor's own reset
// that follows must not start the time from zero.
void enter_hook(Ptr editor, Ptr a2, Ptr a3, Ptr game, Ptr a5, Ptr a6, Ptr a7, Ptr a8, Ptr a9, Ptr a10, Ptr a11, Ptr a12,
                Ptr a13, Ptr a14, Ptr a15, Ptr a16, Ptr a17, Ptr a18, Ptr a19, Ptr a20, Ptr a21, Ptr a22, Ptr a23,
                Ptr a24, Ptr a25, Ptr a26, Ptr a27, Ptr a28) {
    returning = active && returned_size_at && rd_or<uint32_t>(game + Ptr(returned_size_at)) != 0;
    original_enter(editor, a2, a3, game, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17, a18, a19, a20, a21,
                   a22, a23, a24, a25, a26, a27, a28);
    returning = false;
}

void autosave_hook(Ptr editor, Ptr app, Ptr state) {
    const std::string key(kAutosaveKey);
    const Stamp before = stamp(key);
    original_autosave(editor, app, state);
    if (!active || !written(before, stamp(key))) return; // skipped (a vehicle of one part or less)
    std::lock_guard guard(lock);
    ledger.autosaved();
    store_locked();
}

// ---- activity ------------------------------------------------------------------------------------------------------
bool focused() {
    DWORD pid = 0;
    const HWND window = GetForegroundWindow();
    return window && GetWindowThreadProcessId(window, &pid) && pid == GetCurrentProcessId();
}
uint64_t idle_ms() {
    LASTINPUTINFO info{sizeof info};
    return GetLastInputInfo(&info) ? uint64_t(DWORD(GetTickCount() - info.dwTime)) : 0;
}
void editor_ui(const swml_ui_event* event, void*) {
    if (!event) return;
    std::lock_guard guard(lock);
    if (event->kind == SWML_UI_UPDATE) ledger.add(activity.step(GetTickCount64(), focused(), idle_ms(), idle_limit_ms));
    else if (event->kind == SWML_UI_MOUNT || event->kind == SWML_UI_UNMOUNT) activity.last = 0;
}

// ---- install -------------------------------------------------------------------------------------------------------
Ptr find(const char* name, const char* pattern) {
    const Ptr at = native_find_pattern(pattern);
    if (!at) swlog("build time: game code \"%s\" not found (game updated?)", name);
    return at;
}
// A function in its Stormworks v1.15.28 form, else in the form of the earlier builds.
Ptr find_either(const char* name, const char* current, const char* earlier) {
    if (const Ptr at = native_find_pattern(current)) return at;
    return find(name, earlier);
}
Ptr shared(const char* name) {
    for (const auto& p : esc::patterns::all) // the first form that matches (a name can have two)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = native_find_pattern(p.bytes)) return at;
    for (const auto& p : esc::patterns::all)
        if (!std::strcmp(p.name, name)) return find(name, p.bytes);
    return 0;
}
bool image_range() {
    const auto base = reinterpret_cast<Ptr>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    image_begin = base;
    image_end = base + nt->OptionalHeader.SizeOfImage;
    return true;
}
// movss xmm6, [rip+disp32] in the card's init: the row height (and the name row's y).
bool read_pitch(Ptr rows) {
    const Ptr at = rows + patterns::thumb_rows_pitch_load;
    uint8_t opcode[4];
    int32_t disp = 0;
    if (!read_raw(opcode, at, 4) || opcode[0] != 0xF3 || opcode[1] != 0x0F || opcode[2] != 0x10 || opcode[3] != 0x35 ||
        !rd(at + 4, disp))
        return false;
    const Ptr constant = at + 8 + Ptr(intptr_t(disp));
    return in_image(constant) && rd(constant, pitch) && std::isfinite(pitch) && pitch > 0.02f && pitch < 0.3f;
}
template <class F> bool detour(Ptr at, F hook, F& original) {
    return hook_address(at, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(&original));
}
bool install_return(Ptr reset) {
    const Ptr table = native_find_vtable("c_game_state_vehicle_editor");
    const Ptr enter = table ? rd_or<Ptr>(table + 3 * 8) : 0;
    Ptr window = native_find_pattern(patterns::editor_enter_return_1_15_28);
    const bool current = window != 0;
    if (!current) window = find("editor_enter_return", patterns::editor_enter_return);
    const Ptr call = window + (current ? patterns::editor_enter_return_reset_1_15_28 : patterns::editor_enter_return_reset);
    const Ptr at = current ? patterns::editor_enter_return_at_1_15_28 : patterns::editor_enter_return_at;
    const Ptr size_field = current ? patterns::editor_enter_return_size_1_15_28 : patterns::editor_enter_return_size;
    int32_t rel = 0, size_at = 0;
    if (!in_image(enter) || !window || window != enter + at || rd_or<uint8_t>(call) != 0xE8 ||
        !rd(call + 1, rel) || call + 5 + Ptr(intptr_t(rel)) != reset ||
        !rd(window + size_field, size_at) || size_at < 8 || size_at > 0x100000) {
        swlog("build time: vehicles taken back to the workbench start from zero (editor enter differs)");
        return false;
    }
    if (!detour(enter, &enter_hook, original_enter)) {
        swlog("build time: vehicles taken back to the workbench start from zero (could not hook editor enter)");
        return false;
    }
    returned_size_at = size_at;
    return true;
}
Ptr card_visible_address() {
    const Ptr card_visible = find("card_visible", patterns::card_visible);
    const Ptr card_vtable = native_find_vtable("c_ui_element_file_thumbnail");
    return card_visible && card_vtable && rd_or<Ptr>(card_vtable + kSlotVisible * 8) == card_visible ? card_visible : 0;
}
} // namespace

void set_row_override(RowOverride fn) { row_override = fn; }
void set_card_visible(CardVisible fn) { card_visible_extra = fn; }
bool rows_on() { return active; }

bool ensure_card_visible() {
    static std::mutex once;
    std::lock_guard guard(once);
    if (card_visible_hooked) return true;
    image_range();
    const Ptr at = card_visible_address();
    if (!at || !detour(at, &card_visible_hook, original_card_visible)) return false;
    card_visible_hooked = true; // Build Time stays off: the hook only calls the callback
    return true;
}

bool install() {
    image_range();
    const auto* v2 = swml2::api();
    if (!v2 || !(v2->capabilities() & SWML_CAP_STORAGE)) {
        qol::status(qol::build_time, "unavailable: SWML storage is missing");
        return false;
    }
    std::string idle;
    if (swml4::get("build_time_afk_minutes", idle) == SWML_OK) {
        try {
            const auto v = swml_json::parse(idle);
            if (v.is_number() && v.number() >= 0 && v.number() <= 1440) idle_limit_ms = uint64_t(v.number() * 60000);
        } catch (...) {}
    }
    g.game_new = reinterpret_cast<GameNew>(shared("game_new"));
    g.reserve = reinterpret_cast<Reserve>(shared("string_reserve"));
    g.child_push = reinterpret_cast<ChildPush>(shared("child_push"));
    g.row_ctor = reinterpret_cast<RowCtor>(find("text_icon_ctor", patterns::text_icon_ctor));
    g.row_text = reinterpret_cast<RowText>(find("text_icon_set", patterns::text_icon_set));
    const Ptr rows = find("thumb_rows", patterns::thumb_rows), picture = find("thumb_image", patterns::thumb_image);
    const Ptr grid_add = find("grid_add", patterns::grid_add), card_date = find("thumb_date", patterns::thumb_date);
    namespace p = patterns;
    const Ptr load = find_either("editor_load", p::editor_load_1_15_28, p::editor_load);
    const Ptr save = find_either("editor_save", p::editor_save_1_15_28, p::editor_save);
    const Ptr selection = find_either("save_selection", p::save_selection_1_15_28, p::save_selection);
    const Ptr reset = find_either("editor_reset", p::editor_reset_1_15_28, p::editor_reset);
    const Ptr autosave = find_either("autosave", p::autosave_1_15_28, p::autosave);
    row_vtable = native_find_vtable("c_ui_element_text_icon");
    picture_vtable = native_find_vtable("c_ui_element_image");
    save_menu_vtable = native_find_vtable("c_ui_vehicle_editor_save_vehicle_view");
    const Ptr card_visible = find("card_visible", patterns::card_visible);
    const Ptr card_picture = find("card_picture", patterns::card_picture);
    const Ptr card_vtable = native_find_vtable("c_ui_element_file_thumbnail");
    const bool card_slot_ok = card_visible && card_vtable && rd_or<Ptr>(card_vtable + kSlotVisible * 8) == card_visible;
    if (!g.game_new || !g.reserve || !g.child_push || !g.row_ctor || !g.row_text || !rows || !picture || !grid_add ||
        !card_date || !load || !save || !selection || !reset || !autosave || !row_vtable || !picture_vtable ||
        !card_slot_ok || !card_picture || !read_pitch(rows)) {
        qol::status(qol::build_time, "unavailable: the game's editor code differs from the supported version");
        return false;
    }
    load_store();
    // Active time needs the editor interface's updates; without them nothing would be counted.
    swml_handle watch = 0;
    const auto watched = swml3::ui::watch("c_ui_vehicle_editor_interface", &editor_ui, nullptr, watch);
    if (watched != SWML_OK) {
        qol::status(qol::build_time, "unavailable: editor updates can't be observed (%d)", int(watched));
        return false;
    }
    if (!detour(load, &load_hook, original_load) || !detour(save, &save_hook, original_save) ||
        !detour(selection, &save_selection_hook, original_save_selection) || !detour(reset, &reset_hook, original_reset) ||
        !detour(autosave, &autosave_hook, original_autosave) || !detour(grid_add, &grid_add_hook, original_grid_add) ||
        !detour(card_date, &card_date_hook, original_card_date) ||
        !detour(card_visible, &card_visible_hook, original_card_visible) ||
        !detour(card_picture, &card_picture_hook, original_card_picture)) {
        swml3::ui::unwatch(watch);
        card_visible_hooked = original_card_visible != nullptr; // hooks stay: it may be in place, passing calls on
        qol::status(qol::build_time, "unavailable: could not hook the editor");
        return false;
    }
    card_visible_hooked = true;
    const bool returns = install_return(reset);
    active = true;
    swlog("build time: on (row %.3f, idle after %llu min, Save menu cards %s, workbench returns %s)", pitch,
          (unsigned long long)(idle_limit_ms / 60000), save_menu_vtable ? "too" : "not found", returns ? "on" : "off");
    qol::status(qol::build_time, "on");
    return true;
}
} // namespace build_time

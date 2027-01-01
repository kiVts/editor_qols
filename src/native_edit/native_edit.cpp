#include "native_edit.h"
#include "editor_chat/native_patterns.h"
#include "settings_copy/native_patterns.h"

#include "hooks.h"
#include "log.h"
#include "native_ui_controls.h"
#include "native_ui_signatures.h"
#include "resolve.h"

#include <windows.h>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <vector>

namespace qol_edit {
namespace {
using GameNew = Ptr (*)(size_t);
using Reserve = void (*)(GameString*, uint32_t);
using EditCtor = Ptr (*)(Ptr self, float x, float y, float w, float h, uint32_t anchor, GameString* text, uint32_t action);
using EditSet = void (*)(Ptr self, Ptr context, GameString* text);
using EditFilter = void (*)(Ptr self, GameString* allowed);
using Attach = void (*)(Ptr parent, Ptr context, Ptr child);

constexpr size_t kEditSize = 0x80; // edit box object, as the core allocates it

struct Natives {
    GameNew game_new{};
    Reserve reserve{};
    EditCtor ctor{};
    EditSet set{};
    EditFilter filter{};
    Attach attach{};
    size_t text = 0, limit = 0; // the content's value string and typed-character limit, read from the code
    bool ok = false;
} g;
std::once_flag once;

Ptr shared(const char* name) {
    for (const auto& p : esc::patterns::all) // the first form that matches (a name can have two)
        if (!std::strcmp(p.name, name))
            if (const Ptr at = find_quiet(p.bytes)) return at;
    return 0;
}
// The edit box functions: every one of a family (the original, else Stormworks v1.15.28's) and the content's value
// string and limit from that family's edit_get (mov r64, [content + text]) and edit_insert (cmp r32, [content + limit]).
struct EditFamily { const NativeControlSignature* begin; const NativeControlSignature* end; uint32_t text_load, limit_compare; };
template <size_t N> EditFamily family(const NativeControlSignature (&t)[N], uint32_t text, uint32_t limit) {
    return {t, t + N, text, limit};
}
bool edit_functions() {
    for (const EditFamily& f : {family(kNativeControlSignatures, kEditTextLoad, kEditLimitCompare),
                                family(kNativeControlEdit1528, kEdit1528TextLoad, kEdit1528LimitCompare)}) {
        auto find = [&](const char* name) -> Ptr {
            for (auto* e = f.begin; e != f.end; ++e)
                if (!std::strcmp(e->name, name)) return find_quiet(e->pattern);
            return 0;
        };
        const Ptr ctor = find("edit_ctor"), set = find("edit_set"), filter = find("edit_filter"), get = find("edit_get"),
                  insert = find("edit_insert");
        if (!ctor || !set || !filter || !get || !insert) continue;
        const uint32_t text = rd_or<uint32_t>(get + f.text_load), limit = rd_or<uint32_t>(insert + f.limit_compare);
        if (text < 0x80 || text >= 0x400 || limit != text + 0x14) continue; // {data, length, capacity}, then the limit
        g.ctor = reinterpret_cast<EditCtor>(ctor);
        g.set = reinterpret_cast<EditSet>(set);
        g.filter = reinterpret_cast<EditFilter>(filter);
        g.text = text, g.limit = limit;
        return true;
    }
    return false;
}
Ptr attach_function() {
    for (const auto& entry : kNativeUiSignatures)
        if (!std::strcmp(entry.name, "attach")) return find_quiet(entry.pattern);
    return 0;
}

using Key = uint64_t (*)(Ptr content, Ptr input, Ptr ui, Ptr events, uint32_t key, uint32_t state);
constexpr uint32_t kKeyEnter = 0x3d, kKeyNumEnter = 0x5e, kKeyEscape = 0x3c, kPress = 1;
struct Captured { Ptr box = 0, content = 0; EnterKey enter = nullptr, escape = nullptr; };
using Gained = void (*)(Ptr content, Ptr ui);
using Lost = void (*)(Ptr content, Ptr ui, void* actions);
constexpr int kGainedSlot = 15, kLostSlot = 16;
struct Keys {
    Ptr function = 0, edit_vtable = 0;
    Gained gained = nullptr;
    Lost lost = nullptr;
    bool resolved = false, hooked = false;
} keys;
Key original_key{};
std::once_flag keys_once, hook_once;
std::mutex captured_lock;
std::vector<Captured> captured;

// The one match of `pattern` in [start, start + size), or 0.
Ptr find_in(Ptr start, size_t size, const char* pattern) {
    std::vector<int> bytes;
    for (const char* c = pattern; *c;) {
        while (*c == ' ') ++c;
        if (!*c) break;
        bytes.push_back(c[0] == '?' ? -1 : int(std::strtoul(std::string(c, 2).c_str(), nullptr, 16)));
        c += 2;
    }
    std::vector<uint8_t> code(size);
    if (!read_raw(code.data(), start, size)) return 0;
    Ptr found = 0;
    for (size_t at = 0; at + bytes.size() <= size; ++at) {
        size_t i = 0;
        while (i < bytes.size() && (bytes[i] < 0 || code[at + i] == bytes[i])) ++i;
        if (i < bytes.size()) continue;
        if (found) return 0; // twice
        found = start + at;
    }
    return found;
}

uint64_t key_hook(Ptr content, Ptr input, Ptr ui, Ptr events, uint32_t key, uint32_t state) {
    Captured c{};
    if (content) {
        std::lock_guard guard(captured_lock);
        for (const Captured& e : captured)
            if (e.content == content) c = e;
    }
    // Ours only while it has the native keyboard focus and is still the box it was (a freed box's address can be
    // reused by another one).
    if (!c.box || rd_or<Ptr>(ui + kContextFocus) != content || rd_or<Ptr>(c.box) != keys.edit_vtable ||
        rd_or<Ptr>(c.box + kContent) != content)
        return original_key(content, input, ui, events, key, state);
    if (key == kKeyEscape && c.escape) {
        if (state == kPress) c.escape(c.box, ui);
        return 1;
    }
    if (key == kKeyEscape) return original_key(content, input, ui, events, key, state); // the game's own handling
    if (key == kKeyEnter || key == kKeyNumEnter) {
        if (state == kPress && c.enter) c.enter(c.box, ui);
        return 1;
    }
    const uint64_t result = original_key(content, input, ui, events, key, state);
    return (result & ~uint64_t(0xff)) | 1; // typed into the field: not an editor key
}
} // namespace

bool keys_available(const char* who) {
    std::call_once(keys_once, [] {
        namespace pt = editor_chat::patterns;
        const Ptr table = native_find_vtable("editbox_content@c_ui_element_editbox");
        keys.function = table ? rd_or<Ptr>(table + size_t(pt::key_slot) * 8) : 0;
        keys.edit_vtable = native_find_vtable("c_ui_element_editbox");
        keys.resolved = keys.function && keys.edit_vtable && find_in(keys.function, 0x120, pt::key_enter);
        // mov byte [ui + 0x199], 1 / 0 in the two focus functions
        auto writes_typing = [](Ptr at, uint8_t value) {
            uint8_t code[0xC0]{};
            if (!at || !read_raw(code, at, sizeof code)) return false;
            for (size_t i = 0; i + 7 <= sizeof code; ++i)
                if (code[i] == 0xC6 && (code[i + 1] & 0xF8) == 0x80 && code[i + 2] == 0x99 && code[i + 3] == 0x01 && !code[i + 4] && !code[i + 5] &&
                    code[i + 6] == value) return true;
            return false;
        };
        const Ptr gained = table ? rd_or<Ptr>(table + kGainedSlot * 8) : 0, lost = table ? rd_or<Ptr>(table + kLostSlot * 8) : 0;
        if (writes_typing(gained, 1) && writes_typing(lost, 0)) keys.gained = reinterpret_cast<Gained>(gained), keys.lost = reinterpret_cast<Lost>(lost);
        else swlog("edit box: the game's focus functions weren't recognised; a field given the keyboard by a key doesn't light up");
    });
    if (!keys.resolved) swlog("%s: game code \"edit box keys\" not found (game updated?)", who);
    return keys.resolved;
}

bool capture_keys(const char* who) {
    if (!keys_available(who)) return false;
    std::call_once(hook_once, [] {
        keys.hooked = hook_address(keys.function, reinterpret_cast<void*>(&key_hook), reinterpret_cast<void**>(&original_key));
    });
    if (!keys.hooked) swlog("%s: could not hook the edit box keys", who);
    return keys.hooked;
}

bool focus(Ptr box, Ptr context) {
    const Ptr c = content(box);
    if (!c || !write_raw(context + kContextFocus, &c, sizeof c)) return false;
    if (keys.gained) keys.gained(c, context);
    return true;
}
void unfocus(Ptr box, Ptr context) {
    const Ptr c = content(box), none = 0;
    if (!c || rd_or<Ptr>(context + kContextFocus) != c) return;
    write_raw(context + kContextFocus, &none, sizeof none);
    if (!keys.lost) return;
    // It queues the box's action, which a box made here doesn't have: into a queue of our own with room for it.
    int32_t items[8]{};
    struct { int32_t* data; uint32_t capacity, head, count; } queue{items, 8, 0, 0};
    keys.lost(c, context, &queue);
}
void capture(Ptr box, EnterKey enter, EnterKey escape) {
    const Ptr c = content(box);
    if (!box || !c) return;
    std::lock_guard guard(captured_lock);
    std::erase_if(captured, [&](const Captured& e) { return e.box == box || e.content == c; });
    captured.push_back({box, c, enter, escape});
}

void release(Ptr box) {
    if (!box) return;
    std::lock_guard guard(captured_lock);
    std::erase_if(captured, [&](const Captured& e) { return e.box == box; });
}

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

// Another mod may have put a 5-byte jump on a function's entry: then the rest of it has to match.
Ptr find_quiet(const char* pattern) {
    if (const Ptr at = native_find_pattern(pattern)) return at;
    std::string rest(pattern);
    size_t cut = 0;
    for (int token = 0; token < 5 && cut != std::string::npos; ++token) cut = rest.find(' ', cut + 1);
    if (cut != std::string::npos) {
        rest = "?? ?? ?? ?? ??" + rest.substr(cut);
        if (const Ptr at = native_find_pattern(rest.c_str()); at && rd_or<uint8_t>(at) == 0xE9) return at;
    }
    return 0;
}

bool resolve(const char* who) {
    std::call_once(once, [] {
        g.game_new = reinterpret_cast<GameNew>(shared("game_new"));
        g.reserve = reinterpret_cast<Reserve>(shared("string_reserve"));
        g.attach = reinterpret_cast<Attach>(attach_function());
        g.ok = g.game_new && g.reserve && g.attach && edit_functions();
    });
    if (!g.ok) swlog("%s: game code \"edit box\" not found (game updated?)", who);
    return g.ok;
}

Ptr point_button(float x, float y, float size, const char* icon, uint32_t event) {
    using Make = Ptr (*)(Ptr, float x, float y, Ptr, GameString* icon, uint32_t event); // takes the string over
    static const auto make = reinterpret_cast<Make>(shared("point_button"));
    GameString name{};
    if (!make || !new_string(name, icon)) return 0;
    const Ptr button = make(0, x, y, 0, &name, event);
    if (!button) return 0;
    write_raw(button + 0x10, &size, sizeof size); // width and height; its circles and icon are made in this size when it is attached
    write_raw(button + 0x14, &size, sizeof size);
    return button;
}

GameString* game_string(const std::string& text) {
    thread_local GameString scratch{};
    const auto n = uint32_t(text.size());
    if (!g.reserve) return nullptr;
    if (!scratch.data || scratch.cap < n + 1) {
        scratch = {};
        g.reserve(&scratch, n < 63 ? 64 : n + 1);
        if (!scratch.data || scratch.cap < n + 1) return nullptr;
    }
    std::memcpy(scratch.data, text.c_str(), n + 1);
    scratch.len = n;
    return &scratch;
}

bool new_string(GameString& out, const std::string& text) {
    out = {};
    const auto n = uint32_t(text.size());
    if (!g.reserve) return false;
    g.reserve(&out, n < 63 ? 64 : n + 1);
    if (!out.data || out.cap < n + 1) return false;
    std::memcpy(out.data, text.c_str(), n + 1);
    out.len = n;
    return true;
}
Ptr allocate(size_t size) { return g.ok ? g.game_new(size) : 0; }
void attach(Ptr parent, Ptr context, Ptr child) {
    if (g.ok && parent && child) g.attach(parent, context, child);
}

// The editor's own full-screen views, children of its interface built before anything a mod adds (so a mod's widgets
// would be drawn over them): load and save (vehicles and microprocessors), the workshop and its chooser, the
// microprocessor designer. While one of them is there the game puts the editor's top toolbar away, which every tool has. That also tells of the
// dialogs that take a view's place, which are no views of their own class: the one after a card was chosen in the save or load menu had the chat over its cancel button.
bool menu_open(Ptr iface) {
    static Ptr views[8] = {}, toolbar = 0;
    static bool found = false;
    static size_t open_at = 0, fade_at = 0;
    if (!found) {
        found = true;
        const Ptr container = native_find_vtable("c_ui_element_view_container");
        const Ptr update = container ? rd_or<Ptr>(container + 3 * 8) : 0;
        uint8_t code[0x60] = {};
        if (update && read_raw(code, update, sizeof code))
            for (size_t i = 0; i + 8 <= sizeof code; ++i) {
                if (!open_at && code[i] == 0x80 && code[i + 1] == 0xBB && code[i + 6] == 0) {
                    uint32_t d = 0;
                    std::memcpy(&d, code + i + 2, 4);
                    if (d < 0x400) open_at = d;
                }
                if (!fade_at && code[i] == 0xF3 && code[i + 1] == 0x0F && code[i + 2] == 0x5C && code[i + 3] == 0x4B)
                    fade_at = code[i + 4];
            }
        if (!open_at || !fade_at) swlog("editor views: the view container's open state wasn't found; menus aren't followed");
        const char* names[] = {"c_ui_vehicle_editor_load_vehicle_view", "c_ui_vehicle_editor_save_vehicle_view",
                               "c_ui_vehicle_editor_load_microprocessor_view",
                               "c_ui_vehicle_editor_save_microprocessor_view", "c_ui_vehicle_editor_workshop_view",
                               "c_ui_vehicle_editor_workshop_chooser_view",
                               "c_ui_vehicle_editor_microprocessor_design_view"};
        for (size_t i = 0; i < std::size(names); ++i) views[i] = native_find_vtable(names[i]);
        toolbar = native_find_vtable("c_ui_vehicle_editor_top_toolbar");
    }
    struct Ring { Ptr data; uint32_t capacity, head, count; } r{};
    if (!iface || !rd(iface + 0x30, r) || !r.data || !r.capacity || r.count > r.capacity || r.count > 4096) return false;
    for (uint32_t i = 0; i < r.count; ++i) {
        const Ptr child = rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8);
        const Ptr table = child ? rd_or<Ptr>(child) : 0;
        if (!table || !open_at || !fade_at) continue;
        if (toolbar && table == toolbar && !rd_or<uint8_t>(child + open_at, 1)) return true;
        if (!rd_or<uint8_t>(child + 0x1c)) continue;
        bool view = false;
        for (const Ptr v : views) view = view || (v && v == table);
        if (view && (rd_or<uint8_t>(child + open_at) || rd_or<float>(child + fade_at) > 0.02f)) return true;
    }
    return false;
}

Ptr content(Ptr box) { return box ? rd_or<Ptr>(box + kContent) : 0; }

bool read(Ptr box, std::string& out) {
    const Ptr c = content(box);
    GameString t{};
    if (!c || !g.text || !rd(c + g.text, t)) return false;
    if (!t.len) { out.clear(); return true; }
    if (!t.data || t.len > 4096 || t.len >= t.cap) return false;
    out.resize(t.len);
    return read_raw(out.data(), reinterpret_cast<Ptr>(t.data), t.len);
}

bool set(Ptr box, Ptr context, const std::string& text) {
    if (!g.ok || !box) return false;
    GameString* str = game_string(text);
    if (!str) return false;
    g.set(box, context, str);
    return true;
}

bool set_limit(Ptr box, uint32_t max) {
    const Ptr c = content(box);
    return c && g.limit && write_raw(c + g.limit, &max, sizeof max);
}

size_t text_offset() { return g.ok ? g.text : 0; }

uint32_t limit(Ptr box) {
    const Ptr c = content(box);
    return c && g.limit ? rd_or<uint32_t>(c + g.limit) : 0;
}

Ptr make(Ptr parent, Ptr context, float x, float y, float w, float h, uint32_t anchor, const char* allowed, uint32_t max) {
    if (!g.ok) return 0;
    const Ptr box = g.game_new(kEditSize);
    if (!box) return 0;
    std::memset(reinterpret_cast<void*>(box), 0, kEditSize);
    GameString initial{}; // taken over by the constructor
    g.reserve(&initial, 8);
    if (!initial.data) return 0;
    initial.data[0] = 0;
    initial.len = 0;
    g.ctor(box, x, y, w, h, anchor, &initial, 0);
    g.attach(parent, context, box);
    if (allowed)
        if (GameString* chars = game_string(allowed)) g.filter(box, chars);
    const Ptr c = content(box);
    if (!c) return 0;
    if (max) write_raw(c + g.limit, &max, sizeof max);
    return box;
}
} // namespace qol_edit

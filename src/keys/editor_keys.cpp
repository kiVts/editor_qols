#include "editor_keys.h"
#include "key_match.h"
#include "logic_search/logic_search.h"
#include "native_edit/native_edit.h"
#include "part_search/part_search.h"

#include "game.h"
#include "hooks.h"
#include "log.h"
#include "native_ui_focus.h"
#include "resolve.h"

#include <windows.h>
#include <cstring>
#include <iterator>

namespace editor_keys {
namespace {
using KeyFunction = uint64_t (*)(void* editor, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t key, uint32_t state);
KeyFunction original_key{};
using MouseFunction = uint64_t (*)(void* editor, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t button, uint32_t state);
MouseFunction original_mouse{};
constexpr int kKeySlot = 9, kMouseSlot = 12;
constexpr uint32_t kPress = 1, kRepeat = 2, kEscape = 0x3c;
constexpr swml_input::Binding kSearchDefault{'F', SWML_KEY_CTRL};
constexpr const char* kSearch = "editor_qol.search";

void ignore(const swml_event*, void*) {}

// True when one of the searches took it.
bool search(bool typing_too) {
    if (logic_search::wants_search_key()) { logic_search::search_key(); return true; }
    if (!part_search::wants_search_key(typing_too)) return false;
    part_search::search_key();
    return true;
}
// The press is the search's: the binding set now, and a search that takes it.
bool taken_by_search(void* editor, bool is_match(swml_input::Binding, uint32_t, uint32_t), uint32_t code) {
    const auto bound = binding(kSearch, kSearchDefault);
    if (!is_match(bound, code, modifiers_now())) return false;
    const bool typing_too = works_while_typing(bound);
    const auto context = reinterpret_cast<uintptr_t>(editor) + addrs().off_editor_keyboard_focus - qol_edit::kContextFocus;
    return (typing_too || !typing(context)) && search(typing_too);
}
uint64_t key_hook(void* editor, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint32_t key, uint32_t state) {
    static uint32_t taken = kNoGameKey; // its repeats are ours too; its release goes on, the game may wait for one
    if (state == kPress) {
        // The microcontroller editor never says that a text field took a key: the pause menu would open with the Escape that leaves it.
        const bool left_field = key == kEscape && logic_search::leave_field();
        taken = left_field || taken_by_search(editor, &matches, key) ? key : kNoGameKey;
        if (taken == key) return 1;
    } else if (state == kRepeat && key == taken) return 1;
    else if (key == taken) taken = kNoGameKey;
    return original_key(editor, a, b, c, d, key, state);
}
uint64_t mouse_hook(void* editor, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint32_t button, uint32_t state) {
    if (state == kPress && taken_by_search(editor, &matches_mouse, button)) return 0;
    return original_mouse(editor, a, b, c, d, e, button, state);
}
} // namespace

const char* where_text(Where where) {
    return where == Where::controls ? "in Settings > Controls" : where == Where::settings ? "in Editor QOLs' settings" : "not available";
}
Where add_row(const char* name, const char* label, swml_input::Binding fallback) {
    const auto* v4 = swml4::api();
    if (!v4) return Where::nowhere;
    const uint64_t caps = v4->capabilities();
    // On an SWML whose rows know bare keys only, a row shows Ctrl+C as C and Apply can turn it into C, or unbind it.
    const bool row = (caps & SWML_V4_CAP_INPUT_NATIVE_ROWS) && ((caps & SWML_V4_CAP_INPUT_ROW_CHORDS) || !fallback.modifiers);
    swml_action_desc d{};
    d.size = sizeof d;
    d.name = name;
    d.native_root_class = "c_ui_vehicle_editor_interface";
    d.key = fallback.key;
    d.modifiers = fallback.modifiers;
    if (row) {
        d.native_label = label;
        d.native_after = "action_editor_spawn_vehicle";
        d.native_flags = SWML_ACTION_ROW_CHORDS;
    }
    swml_handle handle = 0;
    const swml_result r = v4->action_register(swml_self(), &d, &ignore, nullptr, &handle);
    if (r != SWML_OK) {
        swlog("keys: %s couldn't be registered (%s)", name, swml3::api() ? swml3::api()->result_name(r) : "?");
        return Where::nowhere;
    }
    return row ? Where::controls : Where::settings;
}
swml_input::Binding binding(const char* name, swml_input::Binding fallback) {
    // From the settings file: a row's Apply writes it there at once, but not into what the SDK's setting_get answers.
    wchar_t text[96]{}, key[96]{};
    MultiByteToWideChar(CP_UTF8, 0, name, -1, key, int(std::size(key)));
    GetPrivateProfileStringW(L"input", key, L"", text, DWORD(std::size(text)), settings_ini());
    char utf8[192]{};
    WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof utf8, nullptr, nullptr);
    const auto parsed = swml_input::parse(utf8);
    return parsed ? *parsed : fallback;
}
bool typing(uintptr_t context) {
    using qol_edit::rd_or;
    const auto focus = rd_or<uintptr_t>(context + qol_edit::kContextFocus);
    if (!focus || !native_ui_text_element(reinterpret_cast<void*>(focus), [](void* o, const char* name) { return native_object_is_a(o, name); }))
        return false;
    // It and every element it sits in are shown: the editor can leave a hidden text box in the focus slot (Editor Chat).
    auto element = focus;
    for (int depth = 0; element && depth < 8; ++depth, element = rd_or<uintptr_t>(element + 0x20))
        if (!rd_or<uint8_t>(element + 0x1c)) return false;
    return true;
}
bool game_has(swml_input::Binding wanted) {
    using qol_edit::rd_or;
    if (!wanted.key || wanted.modifiers || !resolve(kResolveEditor) || !addrs().keybind_getter) return false;
    const auto table = reinterpret_cast<uintptr_t (*)()>(addrs().keybind_getter)();
    const uint32_t key = game_key(wanted.key), mouse = game_mouse(wanted.key);
    constexpr const char* kKnown = "action_editor_spawn_vehicle"; // names the section
    int32_t section = -1;
    for (int pass = 0; pass < 2; ++pass)
        for (int32_t i = 0; i < 0x400; ++i) {
            const uintptr_t entry = table + uintptr_t(i) * 0x58;
            if (rd_or<int32_t>(entry + 0x10, -1) != i) break;
            if (pass) {
                if (rd_or<int32_t>(entry + 0x14, -1) != section) continue;
                if ((key != kNoGameKey && rd_or<uint32_t>(entry + 0x28) == key) || (mouse != 9 && rd_or<uint32_t>(entry + 0x30) == mouse)) return true;
            } else {
                char name[32]{};
                if (rd_or<uint32_t>(entry + 8) == std::strlen(kKnown) && qol_edit::read_raw(name, rd_or<uintptr_t>(entry), std::strlen(kKnown)) &&
                    !std::strcmp(name, kKnown)) { section = rd_or<int32_t>(entry + 0x14, -1); break; }
            }
            if (section < 0 && pass) return false;
        }
    return false;
}
uint32_t modifiers_now() {
    auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    return (down(VK_CONTROL) ? SWML_KEY_CTRL : 0) | (down(VK_SHIFT) ? SWML_KEY_SHIFT : 0) | (down(VK_MENU) ? SWML_KEY_ALT : 0) |
        (down(VK_LWIN) || down(VK_RWIN) ? SWML_KEY_SUPER : 0);
}
bool install_search() {
    if (dedicated_server()) return false;
    // The key function where the resolver found it by what it does, and the mouse function three slots on.
    const auto* table = resolve(kResolveEditor) && addrs().editor_ok ? reinterpret_cast<const uintptr_t*>(addrs().editor_vtable) : nullptr;
    if (!table || table[kKeySlot] != addrs().key_handler ||
        !hook_address(addrs().key_handler, reinterpret_cast<void*>(&key_hook), reinterpret_cast<void**>(&original_key))) {
        swlog("keys: no search key, the editor's key function differs from the supported version; the Search button still works");
        return false;
    }
    if (!hook_address(table[kMouseSlot], reinterpret_cast<void*>(&mouse_hook), reinterpret_cast<void**>(&original_mouse)))
        swlog("keys: the search key can't be a mouse button here");
    const Where where = add_row(kSearch, "Search", kSearchDefault);
    swlog("keys: search %s, %s", swml_input::format(binding(kSearch, kSearchDefault)).c_str(), where_text(where));
    return true;
}
} // namespace editor_keys

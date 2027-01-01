#include "editor_chat.h"
#include "chat_log.h"
#include "column/editor_column.h"
#include "native_patterns.h"
#include "native_edit/native_edit.h"
#include "keys/editor_keys.h"
#include "qol_status.h"

#include "game.h"
#include "hooks.h"
#include "live_settings.h"
#include "log.h"
#include "resolve.h"
#include "sdk_v3.hpp"
#include "sdk_v4.hpp"
#include "input_bindings.h"
#include "native_ui_focus.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace editor_chat {
namespace {
using Ptr = uintptr_t;
using qol_edit::rd;
using qol_edit::rd_or;
using qol_edit::GameString;

using Frame = uintptr_t (*)(Ptr game, Ptr frame, Ptr ui, Ptr extra);
using Action = void (*)(Ptr game, Ptr frame, Ptr ui, uint32_t id);
using LineAdd = uintptr_t (*)(Ptr box, Ptr ui, GameString* name, GameString* text);
using Update = uintptr_t (*)(Ptr self, Ptr traversal, Ptr ui, Ptr extra);
using SetAlpha = void (*)(Ptr box, Ptr ui, uint8_t alpha);

constexpr size_t kVisible = 0x1c, kParent = 0x20, kChildren = 0x30; // UI element, composite children ring
using qol_edit::kContextFocus; // UI context: element with keyboard focus (as hex colour and the core)
constexpr size_t kPanelOfPause = 0x68, kEditOfChat = 0x70; // spelled out in send_chat
constexpr uint32_t kFallbackLimit = 128;
// The pause menu chat field's own character set.
constexpr const char* kAllowed =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 _:!$%&^*()-+=/?|\\@#~'\"[].,";
constexpr float kBoxX = 0.05f, kBoxY = 0.14f, kBoxW = 1.28f, kBoxH = 0.6f;
constexpr uint32_t kBottomLeft = 6;
constexpr size_t kChatBoxSize = 0x80, kChatLimit = 0x68; // the box object; its edit box's character limit

Settings cfg;
std::atomic<int> typed_seconds{8}; // can be changed while the game runs
void read_live() {
    swml_live::update(typed_seconds, int(swml2::integer(L"general", L"editor_chat_typed_seconds", 8, 0, 120)), "seconds the chat stays after typing");
}
struct Natives {
    Action action{};
    SetAlpha set_alpha{};
    size_t pause = 0, chat_box = 0, ui = 0; // game offsets: pause menu, its panel's chat box, the game's UI context
    Ptr chat_vtable = 0, edit_vtable = 0, interface_vtable = 0;
    Ptr toolbar_vtable = 0, hotbar_vtable = 0; // the bottom toolbar and its hotbar, for the mute button (0: none)
    const volatile uint8_t* multiplayer = nullptr;
} g;
Frame original_frame{};
LineAdd original_line_add{};
Update original_update{};

std::mutex lock; // guards log, last_box, outbox, chat_limit
Log log;
Ptr last_box = 0;
std::deque<std::string> outbox;
uint32_t chat_limit = 0;

// UI thread.
struct Field {
    Ptr iface = 0, chat = 0, box = 0; // the chat box, its edit box
    uint64_t given = 0;               // log lines the chat box has been given (Log::total)
    bool focused = false, empty = true, failed_logged = false;
    Fade fade;
    bool first = true; // no frame since it was made
    int alpha = -1;    // as last given to the chat box
} f;
std::atomic<Ptr> field_content{0};
std::atomic<bool> clear_field{false}, let_go{false}; // after a send: empty the field, give the keyboard back

uint64_t now_ms() { return GetTickCount64(); }
bool multiplayer() { return g.multiplayer && *g.multiplayer != 0; }

std::string copy(const GameString* s) {
    GameString v{};
    if (!s || !rd(reinterpret_cast<Ptr>(s), v) || !v.data || !v.len || v.len > (1u << 20)) return {};
    v.len = std::min<uint32_t>(v.len, uint32_t(kMaxText) + 4); // (the log cuts it at a character)
    std::string out(v.len, '\0');
    return qol_edit::read_raw(out.data(), reinterpret_cast<Ptr>(v.data), v.len) ? out : std::string{};
}

// ---- coming in -----------------------------------------------------------------------------------------------------
uintptr_t line_add_hook(Ptr box, Ptr ui, GameString* name, GameString* text) {
    if (box && rd_or<Ptr>(box) == g.chat_vtable) {
        std::string who = copy(name), what = copy(text);
        std::lock_guard guard(lock);
        if (box != last_box) { log.clear(); last_box = box; } // another session's chat box
        if (!what.empty() || !who.empty()) log.push(who, what, now_ms());
    }
    return original_line_add(box, ui, name, text);
}

// ---- going out -----------------------------------------------------------------------------------------------------
// A line of our own in the panel (not sent anywhere).
void note(const char* text) {
    std::lock_guard guard(lock);
    log.push("", text, now_ms());
}
// The pause menu's chat field, or 0 when the objects on the way aren't what the code says they are.
Ptr pause_field(Ptr game) {
    const Ptr pause = rd_or<Ptr>(game + g.pause);
    const Ptr panel = pause ? rd_or<Ptr>(pause + kPanelOfPause) : 0;
    const Ptr chat = panel ? rd_or<Ptr>(panel + g.chat_box) : 0;
    if (!chat || rd_or<Ptr>(chat) != g.chat_vtable) return 0;
    const Ptr edit = rd_or<Ptr>(chat + kEditOfChat);
    return edit && rd_or<Ptr>(edit) == g.edit_vtable && qol_edit::content(edit) ? edit : 0;
}

void send(Ptr game, Ptr frame, Ptr ui, const std::string& text) {
    const Ptr field = pause_field(game);
    if (!field) {
        swlog("editor chat: the pause menu's chat field isn't there; message not sent");
        note("Message not sent (the game's chat isn't available)");
        return;
    }
    const Ptr context = game + g.ui;
    std::string draft, set;
    qol_edit::read(field, draft);
    if (!qol_edit::set(field, context, text) || !qol_edit::read(field, set) || set != text) {
        swlog("editor chat: could not put the message in the chat field (%zu bytes); not sent", text.size());
        note("Message not sent (too long for the game's chat?)");
        qol_edit::set(field, context, draft);
        return;
    }
    g.action(game, frame, ui, patterns::action_send_chat);
    if (!draft.empty()) qol_edit::set(field, context, draft);
}

uintptr_t frame_hook(Ptr game, Ptr frame, Ptr ui, Ptr extra) {
    const uintptr_t result = original_frame(game, frame, ui, extra);
    std::string text;
    {
        std::lock_guard guard(lock);
        // Another session's chat box: its lines start a new list. The pause field's limit is ours too.
        const Ptr pause = rd_or<Ptr>(game + g.pause);
        const Ptr panel = pause ? rd_or<Ptr>(pause + kPanelOfPause) : 0;
        const Ptr chat = panel ? rd_or<Ptr>(panel + g.chat_box) : 0;
        if (chat && rd_or<Ptr>(chat) == g.chat_vtable && chat != last_box) {
            log.clear();
            last_box = chat;
            chat_limit = 0;
        }
        if (!chat_limit)
            if (const Ptr field = pause_field(game)) chat_limit = qol_edit::limit(field);
        if (outbox.empty()) return result;
        text = std::move(outbox.front());
        outbox.pop_front();
    }
    send(game, frame, ui, text); // one per frame, in order
    return result;
}

// ---- the field -----------------------------------------------------------------------------------------------------
// The chat box is still ours and alive: a chat box whose edit box is ours, with the content the key hook knows.
bool field_alive() {
    return f.chat && rd_or<Ptr>(f.chat) == g.chat_vtable && rd_or<Ptr>(f.chat + kEditOfChat) == f.box && f.box &&
        rd_or<Ptr>(f.box) == g.edit_vtable && qol_edit::content(f.box) == field_content.load();
}
void forget_field() {
    qol_edit::release(f.box);
    field_content = 0;
    f = Field{.failed_logged = f.failed_logged};
}

// Enter in the field (native_edit's key capture: only while it has the focus and is still this box).
void enter_pressed(Ptr box, Ptr) {
    std::string text;
    if (box != f.box || !qol_edit::read(box, text) || !sendable(text)) return;
    bool queued = false;
    {
        std::lock_guard guard(lock);
        if (outbox.size() < 8) { outbox.push_back(text); queued = true; }
    }
    if (queued) clear_field = true, let_go = true; // else the text stays in the field
}

swml_input::Binding chat_key{}; // as set at startup (the hint reads the setting again on each mount)
// The binding as set now (Controls' Apply writes the setting): read again at most once a second.
swml_input::Binding current_key() {
    static uint64_t read_ms = 0;
    static swml_input::Binding key{};
    const uint64_t now = GetTickCount64();
    if (read_ms && now - read_ms < 1000) return key;
    read_ms = now;
    key = editor_keys::binding("editor_qol.chat", chat_key);
    return key;
}
bool game_in_front() {
    DWORD pid = 0;
    HWND window = GetForegroundWindow();
    return window && GetWindowThreadProcessId(window, &pid) && pid == GetCurrentProcessId();
}
uint32_t modifiers_now() {
    auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    return (down(VK_CONTROL) ? SWML_KEY_CTRL : 0) | (down(VK_SHIFT) ? SWML_KEY_SHIFT : 0) |
        (down(VK_MENU) ? SWML_KEY_ALT : 0) | (down(VK_LWIN) || down(VK_RWIN) ? SWML_KEY_SUPER : 0);
}
bool chat_key_held = false;
// The chat key's press (an edge: holding it focuses once).
bool chat_key_pressed() {
    const swml_input::Binding key = current_key();
    const bool now = key.key && game_in_front() && (GetAsyncKeyState(int(key.key)) & 0x8000) &&
        modifiers_now() == key.modifiers;
    const bool edge = now && !chat_key_held;
    chat_key_held = now;
    return edge;
}
// A text box you can see has the keyboard (the game's edit boxes, ours included; the core's class test): it and every
// element it sits in are shown. The editor can leave a hidden edit box in the focus slot, which nobody types into.
bool shown_chain(Ptr element) {
    for (int depth = 0; element && depth < 8; ++depth, element = rd_or<Ptr>(element + kParent))
        if (!rd_or<uint8_t>(element + kVisible)) return false;
    return true;
}
bool edit_box(Ptr element) {
    return element && native_ui_text_element(reinterpret_cast<void*>(element),
                                             [](void* o, const char* name) { return native_object_is_a(o, name); });
}
bool typing(Ptr context) {
    const Ptr focus = rd_or<Ptr>(context + kContextFocus);
    return focus && shown_chain(focus) && edit_box(focus);
}
// In-game diagnosis, once: what had the keyboard when the chat key was pressed.
void log_focus(Ptr context, const char* outcome) {
    static bool logged = false;
    if (logged) return;
    logged = true;
    const Ptr focus = rd_or<Ptr>(context + kContextFocus), table = focus ? rd_or<Ptr>(focus) : 0;
    swlog("editor chat: chat key pressed: %s; the focus held %s (vtable +%#llx, an edit box: %s, shown: %s)",
          outcome, focus ? "an element" : "nothing",
          (unsigned long long)(table ? table - reinterpret_cast<Ptr>(GetModuleHandleW(nullptr)) : 0),
          edit_box(focus) ? "yes" : "no", focus && shown_chain(focus) ? "yes" : "no");
}

bool has_child(Ptr composite, Ptr object) {
    struct Ring { Ptr data; uint32_t capacity, head, count; } r{};
    if (!rd(composite + kChildren, r) || !r.data || !r.capacity || r.count > r.capacity || r.count > 4096) return false;
    for (uint32_t i = 0; i < r.count; ++i)
        if (rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8) == object) return true;
    return false;
}
bool focus_inside(Ptr box, Ptr context) {
    Ptr p = rd_or<Ptr>(context + kContextFocus);
    for (int depth = 0; p && depth < 6; ++depth) {
        if (p == box) return true;
        p = rd_or<Ptr>(p + kParent);
    }
    return false;
}
void set_visible(Ptr element, bool on) {
    const uint8_t v = on ? 1 : 0;
    if (element && rd_or<uint8_t>(element + kVisible) != v) qol_edit::write_raw(element + kVisible, &v, 1);
}

// The game's chat box in the interface, as the pause menu makes it (its fields, then the game's add-child builds it);
// 0 when it can't be made.
Ptr make_chat_box(Ptr iface, Ptr context, uint32_t max) {
    const Ptr chat = qol_edit::allocate(kChatBoxSize);
    if (!chat) return 0;
    uint8_t raw[kChatBoxSize] = {};
    auto put = [&](size_t at, auto v) { std::memcpy(raw + at, &v, sizeof v); };
    put(0x00, g.chat_vtable);
    put(0x08, kBoxX), put(0x0c, kBoxY), put(0x10, kBoxW), put(0x14, kBoxH); // x, y, width, height
    put(0x18, kBottomLeft);                                                 // anchor
    put(0x1c, uint16_t(1));                                               // shown
    put(0x28, 1.f);
    put(kChatLimit, max);
    if (!qol_edit::write_raw(chat, raw, sizeof raw)) return 0;
    qol_edit::attach(iface, context, chat);
    return chat;
}

// A line into our chat box through the game's own adder (it takes and frees both strings, so they are fresh ones).
void add_line(Ptr context, const Line& l) {
    GameString name{}, text{};
    if (!qol_edit::new_string(name, l.name) || !qol_edit::new_string(text, l.text)) return;
    original_line_add(f.chat, context, &name, &text);
}

void build(Ptr iface, Ptr context) {
    uint32_t max = 0;
    {
        std::lock_guard guard(lock);
        max = chat_limit;
    }
    forget_field();
    f.iface = iface;
    f.chat = make_chat_box(iface, context, max && max <= 4096 ? max : kFallbackLimit);
    f.box = f.chat ? rd_or<Ptr>(f.chat + kEditOfChat) : 0;
    if (!f.box || rd_or<Ptr>(f.box) != g.edit_vtable || !qol_edit::content(f.box)) {
        if (!f.failed_logged) swlog("editor chat: could not add the chat box to the editor");
        f.failed_logged = true;
        f.chat = f.box = 0;
        return;
    }
    field_content = qol_edit::content(f.box);
    set_visible(f.box, false); // the field shows while typing (as the pause menu keeps it hidden until you chat)
    qol_edit::capture(f.box, &enter_pressed);
    {
        std::lock_guard guard(lock);
        f.given = log.total() - log.size(); // the box starts with the lines kept so far
    }
    static bool made_logged = false;
    if (!made_logged) {
        made_logged = true;
        swlog("editor chat: the game's chat box is in the editor");
    }
}

// ---- the mute button, left of the hotbar -----------------------------------------------------------------------------
// While it is on, new messages don't bring the chat box up; the chat key still does, with all of them in it. Kept in the settings.
bool muted = false;
uint64_t mute_read_ms = 0;
bool mute_unsaved = false;
void read_mute() {
    const uint64_t now = GetTickCount64();
    if (mute_unsaved || (mute_read_ms && now - mute_read_ms < 1000)) return;
    mute_read_ms = now;
    std::string json;
    if (swml4::get("editor_chat_muted", json) != SWML_OK) return;
    try {
        const auto v = swml_json::parse(json);
        muted = v.is_bool() ? v.boolean() : v.is_number() ? v.number() != 0 : v.is_string() && (v.string() == "1" || v.string() == "true");
    } catch (...) {}
}
void mute_pressed() {
    muted = !muted;
    mute_read_ms = GetTickCount64();
    if (swml4::set("editor_chat_muted", swml_json::Value(muted)) != SWML_OK) {
        swlog("editor chat: the mute button's state couldn't be saved; it lasts until the game is closed");
        mute_unsaved = true;
    }
}
struct Mute {
    Ptr iface = 0, shelf = 0, hotbar = 0;
    editor_column::Made made;
    bool failed = false;
} mute;
struct ChildRing { Ptr data; uint32_t capacity, head, count; };
// The first element of that class below `from`, at most `depth` levels down.
Ptr find_below(Ptr from, Ptr vtable, int depth) {
    ChildRing r{};
    if (!depth || !rd(from + kChildren, r) || !r.data || !r.capacity || r.count > r.capacity || r.count > 512) return 0;
    for (uint32_t i = 0; i < r.count; ++i) {
        const Ptr child = rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8);
        if (child && rd_or<Ptr>(child) == vtable) return child;
    }
    return 0;
}
void mute_button(Ptr iface, Ptr context) {
    if (!g.toolbar_vtable || !g.hotbar_vtable || (mute.failed && mute.iface == iface)) return;
    const bool there = mute.iface == iface && mute.hotbar && rd_or<Ptr>(mute.hotbar) == g.hotbar_vtable && rd_or<Ptr>(mute.hotbar + kParent) == mute.shelf &&
        editor_column::alive(mute.shelf, mute.made);
    if (!there) {
        editor_column::forget(mute.made);
        mute = Mute{.iface = iface};
        const Ptr toolbar = find_below(iface, g.toolbar_vtable, 1);
        ChildRing r{};
        if (toolbar && rd(toolbar + kChildren, r) && r.data && r.capacity && r.count <= r.capacity && r.count <= 64)
            for (uint32_t i = 0; i < r.count && !mute.hotbar; ++i) {
                mute.shelf = rd_or<Ptr>(r.data + (uint64_t(r.head) + i) % r.capacity * 8);
                mute.hotbar = mute.shelf ? find_below(mute.shelf, g.hotbar_vtable, 1) : 0;
            }
        if (mute.hotbar)
            mute.made = editor_column::make(mute.shelf, context, rd_or<float>(mute.hotbar + 0x08) - 0.02f,
                                            {.icon = "speaker", .title = "CHAT MESSAGES", .body = "Click to stop the chat from showing up when a new message comes in. The chat key still opens it.",
                                             .pressed = &mute_pressed, .badge = "cross", .badge_colour = 0xff2020e0});
        mute.failed = !mute.made.button;
        static bool told = false;
        if (!std::exchange(told, true)) swlog("editor chat: mute button %s", mute.made.button ? mute.made.badge ? "beside the hotbar" : "beside the hotbar, without its cross" : "not made (the bottom toolbar isn't as expected)");
        if (mute.failed) return;
    }
    editor_column::set(mute.made, !muted, muted);
}

// The field is made before the interface's own update, so the SDK's hint label (made in that update the first time)
// is drawn over it.
void before_update(Ptr iface, Ptr context) {
    read_mute();
    mute_button(iface, context);
    // The key is read first, before anything below can return, so its first press is always logged with the state.
    const bool key_now = chat_key_pressed();
    const bool mp = multiplayer(); // for the log only: chat is there in single player too
    static bool editor_seen = false;
    if (!editor_seen) {
        editor_seen = true;
        swlog("editor chat: the editor is up (multiplayer flag %s; chat key %s)", mp ? "on" : "off",
              swml_input::format(current_key()).c_str());
    }
    if (key_now) {
        static bool seen = false;
        if (!seen) {
            seen = true;
            swlog("editor chat: chat key seen (multiplayer flag %s, chat field %s, interface shown %s)", mp ? "on" : "off",
                  f.box && iface == f.iface ? "there" : "not made", rd_or<uint8_t>(iface + kVisible) ? "yes" : "no");
        }
    }
    if (iface != f.iface || !f.chat || !has_child(iface, f.chat) || !field_alive()) {
        if (iface != f.iface || f.chat) build(iface, context); // a failed build is tried again only for a new interface
    }
    if (!f.chat) return;
    uint32_t max = 0;
    {
        std::lock_guard guard(lock);
        max = chat_limit;
    }
    if (max && max <= 4096 && qol_edit::limit(f.box) != max) qol_edit::set_limit(f.box, max);
    if (clear_field.exchange(false)) qol_edit::set(f.box, context, "");
    if (let_go.exchange(false) && rd_or<Ptr>(context + kContextFocus) == field_content.load()) { // sent: chat closes
        const Ptr none = 0;
        qol_edit::write_raw(context + kContextFocus, &none, sizeof none);
    }
    std::string text;
    f.focused = focus_inside(f.box, context);
    // The chat key, only while no text box has the keyboard (the editor keeps some other element in the focus slot most
    // of the time, so that slot needn't be empty).
    const bool pressed = key_now;
    if (pressed && f.focused) log_focus(context, "the chat field already has the keyboard");
    if (pressed && !f.focused && typing(context)) log_focus(context, "left alone (a text box is in use)");
    if (pressed && !f.focused && !typing(context) && !qol_edit::menu_open(iface)) {
        const Ptr content = field_content.load();
        set_visible(f.chat, true), set_visible(f.box, true);
        const bool ok = rd_or<uint8_t>(iface + kVisible) && content &&
            qol_edit::write_raw(context + kContextFocus, &content, sizeof content);
        if (ok) f.focused = true;
        log_focus(context, ok ? "the field has the keyboard" : "the field couldn't take the keyboard");
    }
    f.empty = !qol_edit::read(f.box, text) || text.empty();
    // New lines into the box (through the game's adder), then how much of it shows (Fade); its field only while typing.
    std::vector<Line> fresh;
    uint64_t newest = 0;
    {
        std::lock_guard guard(lock);
        log.since(f.given, [&](const Line& l) { fresh.push_back(l); });
        f.given = log.total();
        newest = log.newest_ms();
    }
    for (const Line& l : fresh) add_line(context, l);
    const uint64_t now = now_ms();
    const uint64_t typed_ms = uint64_t(std::max(0, typed_seconds.load(std::memory_order_relaxed))) * 1000;
    // Not over the editor's own views (load, save, workshop, logic editor): the box is made after them, so it would lie on their buttons. It is gone at once, and what comes in
    // meanwhile doesn't bring it up afterwards.
    const bool covered = qol_edit::menu_open(iface);
    if (covered) f.fade.close(), f.first = false;
    else if (f.first) { // the editor was just entered: chat still fresh from the normal world is there, and fades out
        f.first = false;
        if (newest && now >= newest && now - newest < typed_ms && !muted) f.fade.open();
    } else if (!muted) for (size_t i = 0; i < fresh.size(); ++i) f.fade.arrived(now);
    if (covered && f.focused && rd_or<Ptr>(context + kContextFocus) == field_content.load()) {
        const Ptr none = 0;
        qol_edit::write_raw(context + kContextFocus, &none, sizeof none);
        f.focused = false;
    }
    const int alpha = int(f.fade.step(now, f.focused, typed_ms) * 255.f + 0.5f);
    // New lines come in solid, so they get the box's transparency too. It also shows the field: hidden again below.
    if (alpha != f.alpha || !fresh.empty()) g.set_alpha(f.chat, context, uint8_t(alpha));
    f.alpha = alpha;
    set_visible(f.chat, !covered && alpha > 0);
    set_visible(f.box, !covered && f.focused);
}

uintptr_t update_hook(Ptr iface, Ptr traversal, Ptr context, Ptr extra) {
    if (iface && rd_or<Ptr>(iface) == g.interface_vtable) before_update(iface, context);
    return original_update(iface, traversal, context, extra);
}

// ---- the lines (SDK) -----------------------------------------------------------------------------------------------
// The interface goes: so does our chat box (its child).
void panel_event(const swml_ui_event* event, void*) {
    if (event->kind != SWML_UI_UNMOUNT) return;
    forget_field();
    editor_column::forget(mute.made);
    mute = Mute{};
}

// ---- install -------------------------------------------------------------------------------------------------------
Ptr image_base() { return reinterpret_cast<Ptr>(GetModuleHandleW(nullptr)); }
Ptr call_target(Ptr call) {
    int32_t rel = 0;
    return rd_or<uint8_t>(call) == 0xE8 && rd(call + 1, rel) ? call + 5 + Ptr(intptr_t(rel)) : 0;
}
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
    if (!qol_edit::read_raw(code.data(), start, size)) return 0;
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
Ptr slot(Ptr vtable, int index) { return vtable ? rd_or<Ptr>(vtable + size_t(index) * 8) : 0; }

bool unavailable(const char* why) {
    swlog("editor chat: off, %s", why);
    qol::status(qol::editor_chat, "unavailable: %s", why);
    return false;
}
} // namespace

bool install(const Settings& settings) {
    namespace pt = patterns;
    cfg = settings;
    typed_seconds = cfg.typed_seconds;
    settings_follow(&read_live);
    if (auto key = swml_input::parse(cfg.key)) chat_key = *key;
    else {
        swlog("editor chat: bad chat key \"%s\", using T", cfg.key.c_str());
        chat_key = *swml_input::parse("T");
    }
    if (dedicated_server()) {
        qol::status(qol::editor_chat, "off on a dedicated server");
        return false;
    }
    const auto* v3 = swml3::api();
    if (!v3 || !(v3->capabilities() & SWML_V3_CAP_UI_APPLICATION_CONTEXT))
        return unavailable("this SWML can't follow the editor's interface (update SWML)");
    if (!qol_edit::resolve("editor chat")) return unavailable("the game's edit box code differs from the supported version");

    // The per-frame UI step, its action function and the Send case; every offset read from them must agree.
    const Ptr frame = qol_edit::find_quiet(pt::frame_ui);
    const Ptr site = frame ? find_in(frame, 0x400, pt::frame_ui_action_site) : 0;
    const Ptr action = site ? call_target(site + pt::frame_ui_action_call) : 0;
    const Ptr sw = action ? find_in(action, 0x80, pt::action_switch) : 0;
    if (!frame || !sw) return unavailable("the game's UI step differs from the supported version");
    const uint8_t count = rd_or<uint8_t>(sw + pt::action_switch_count);
    const Ptr base = sw + pt::action_switch_base + 4 + Ptr(intptr_t(rd_or<int32_t>(sw + pt::action_switch_base)));
    const uint32_t table = rd_or<uint32_t>(sw + pt::action_switch_table);
    const uint32_t case_rva = base == image_base() && pt::action_send_chat <= int(count) + 1
                                  ? rd_or<uint32_t>(base + table + uint32_t(pt::action_send_chat - 1) * 4) : 0;
    const Ptr send_case = case_rva ? base + case_rva : 0;
    if (!send_case || find_in(send_case, 32, pt::send_chat) != send_case)
        return unavailable("the pause menu's chat Send differs from the supported version");
    g.pause = rd_or<uint32_t>(frame + pt::frame_ui_pause);
    g.chat_box = rd_or<uint32_t>(frame + pt::frame_ui_chat_box);
    const Ptr clear = find_in(send_case, 0x400, pt::send_chat_clear);
    g.ui = clear ? rd_or<uint32_t>(clear + pt::send_chat_clear_context) : 0;
    if (!g.pause || g.pause != rd_or<uint32_t>(send_case + pt::send_chat_pause) || !g.chat_box || g.chat_box >= 0x1000 ||
        g.chat_box != rd_or<uint32_t>(send_case + pt::send_chat_box) || !g.ui ||
        rd_or<uint32_t>(send_case + pt::send_chat_text) != qol_edit::text_offset())
        return unavailable("the pause menu's chat Send differs from the supported version");
    g.action = reinterpret_cast<Action>(action);

    const Ptr adder = qol_edit::find_quiet(pt::line_add);
    g.chat_vtable = native_find_vtable("c_ui_element_chat_box");
    // The chat box is made as the pause menu makes it: its code must still be that layout, for that class.
    const Ptr maker = qol_edit::find_quiet(pt::chat_box_make);
    if (!maker || !g.chat_vtable ||
        maker + pt::chat_box_make_vtable + 4 + Ptr(intptr_t(rd_or<int32_t>(maker + pt::chat_box_make_vtable))) !=
            g.chat_vtable)
        return unavailable("the game's chat box differs from the supported version");
    const Ptr set_alpha = slot(g.chat_vtable, pt::chat_alpha_slot);
    if (!set_alpha || find_in(set_alpha, 0x50, pt::chat_alpha) != set_alpha)
        return unavailable("the game's chat box differs from the supported version");
    g.set_alpha = reinterpret_cast<SetAlpha>(set_alpha);
    g.edit_vtable = native_find_vtable("c_ui_element_editbox");
    g.interface_vtable = native_find_vtable("c_ui_vehicle_editor_interface");
    const Ptr update = slot(g.interface_vtable, pt::interface_update_slot);
    const Ptr composite_update = slot(native_find_vtable("c_ui_element_composite_ext"), 3);
    bool update_ok = false;
    for (Ptr at = update; update && at < update + 0x20 && !update_ok; ++at) update_ok = call_target(at) == composite_update;
    if (!adder || !g.chat_vtable || !g.edit_vtable || !qol_edit::keys_available("editor chat") || !update_ok)
        return unavailable("the game's chat box or editor code differs from the supported version");
    g.multiplayer = game_ptr<const volatile uint8_t*>(0x140ceb6fe); // the game's multiplayer flag (as Live Logic)
    if (!g.multiplayer) return unavailable("the game's multiplayer flag wasn't found");

    if (editor_column::install("editor chat")) {
        g.toolbar_vtable = native_find_vtable("c_ui_vehicle_editor_bottom_toolbar");
        g.hotbar_vtable = native_find_vtable("c_ui_component_hotbar");
    }
    if (!g.toolbar_vtable || !g.hotbar_vtable) swlog("editor chat: no mute button (the editor's buttons differ from the supported version); the setting still counts");
    swml_handle watch = 0;
    if (swml3::ui::watch("c_ui_vehicle_editor_interface", &panel_event, nullptr, watch) != SWML_OK)
        return unavailable("the editor's screen can't be observed");
    if (!hook_address(adder, reinterpret_cast<void*>(&line_add_hook), reinterpret_cast<void**>(&original_line_add)) ||
        !hook_address(frame, reinterpret_cast<void*>(&frame_hook), reinterpret_cast<void**>(&original_frame)) ||
        !qol_edit::capture_keys("editor chat") ||
        !hook_address(update, reinterpret_cast<void*>(&update_hook), reinterpret_cast<void**>(&original_update))) {
        swml3::ui::unwatch(watch); // hooks already in place only pass calls on until their targets are ours
        return unavailable("could not hook the game");
    }
    // The chat key: a row in Settings > Controls after Spawn Vehicle. Without the SDK's Controls rows (older SWML) the
    // key still works, set in Editor QOLs' settings; without actions at all the field is clicked.
    const auto where = editor_keys::add_row("editor_qol.chat", "Editor Chat", {'T', 0});
    const char* key_where = where == editor_keys::Where::nowhere ? "no key (update SWML), click the field" : editor_keys::where_text(where);
    swlog("editor chat: on (key %s %s, the game's chat box, stays %d s after typing; pause menu +0x%zx, chat box +0x%zx, "
          "ui +0x%zx)", swml_input::format(chat_key).c_str(), key_where, cfg.typed_seconds, g.pause, g.chat_box, g.ui);
    qol::status(qol::editor_chat, "on");
    return true;
}
} // namespace editor_chat

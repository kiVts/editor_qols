#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace qol_edit {
using Ptr = uintptr_t;
struct GameString { char* data; uint32_t len, cap; };

constexpr size_t kContent = 0x78; // edit box -> its content (the focused element), spelled out in the edit_get signature

// Finds the functions (once; later calls return the first answer). `who` names the feature in the log.
bool resolve(const char* who);
// A pattern found as it is, or with another mod's 5-byte jump on its entry and the rest matching.
Ptr find_quiet(const char* pattern);

// Builds a box and attaches it to `parent`. `allowed` is the character filter (nullptr: the game's default),
// `limit` the typed-character limit (0: the game's). 0 on failure.
Ptr make(Ptr parent, Ptr context, float x, float y, float w, float h, uint32_t anchor, const char* allowed, uint32_t limit);
Ptr content(Ptr box);
// One of the editor's own full-screen views (load, save, workshop, microprocessor designer) is open on the editor's
// interface `iface`: what a mod adds to the interface is drawn over them, so it hides meanwhile. UI thread.
bool menu_open(Ptr iface);
bool read(Ptr box, std::string& out);           // SEH-guarded; false when the box doesn't look like one
bool set(Ptr box, Ptr context, const std::string& text);
uint32_t limit(Ptr box);                        // 0 when unreadable
bool set_limit(Ptr box, uint32_t max);          // the typed-character limit
size_t text_offset();                           // the content's value string (0 before resolve)

// Keys for boxes made here, shared by every feature (one hook of the edit box content's key function, the slot the
// vehicle editor's focused-key dispatch calls). The editor hands keys to the focused element first and handles them
// itself when that returns false, which an edit box does for letters; so while a captured box has the native keyboard
// focus every key but Escape stays in it, and Enter / num Enter call its `enter` (on press) instead of the game's
// handling (which would only queue the box's action id). UI thread.
using EnterKey = void (*)(Ptr box, Ptr ui);
constexpr size_t kContextFocus = 0x190; // UI context: the element with the keyboard focus (as the core)
bool keys_available(const char* who);   // the key function is there and as expected (once; logs when not)
bool capture_keys(const char* who);     // hooks it (once; later calls return the first answer)
void capture(Ptr box, EnterKey enter, EnterKey escape = nullptr); // after make(); replaces an earlier entry for the same box. escape: Escape's press calls it
void release(Ptr box);                  // the box goes, or shouldn't keep keys any more

// Gives the box the keyboard as a click in it does (its look, all of its text selected, the game's note that somebody types),
// or takes it away as a click elsewhere does. Where the game's functions for that weren't recognised only the focus slot
// is written. Not when something else has it: unfocus then does nothing. UI thread.
bool focus(Ptr box, Ptr context);
void unfocus(Ptr box, Ptr context);

// SEH-guarded memory access.
bool read_raw(void* out, Ptr from, size_t size);
bool write_raw(Ptr to, const void* from, size_t size);
template <class T> bool rd(Ptr at, T& out) { return read_raw(&out, at, sizeof(T)); }
template <class T> T rd_or(Ptr at, T fallback = {}) { T v{}; return rd(at, v) ? v : fallback; }

// Game heap string for the game's setters (one per thread; the edit box setter frees it, the next call reserves a new
// one); nullptr when out of memory.
GameString* game_string(const std::string& text);
// A fresh game heap string of its own (for a game function that takes and frees it); false when out of memory.
bool new_string(GameString& out, const std::string& text);
// The game's allocator (0 when unavailable) and its add-child (pushes `child`, builds it in `context`, links it).
Ptr allocate(size_t size);
Ptr point_button(float x, float y, float size, const char* icon, uint32_t event);
void attach(Ptr parent, Ptr context, Ptr child);
} // namespace qol_edit

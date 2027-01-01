#pragma once
// The mod's own data files (second hotbars, colours): read at the start, written by a thread of their own so that a slow disk is never
// felt in the editor. The newest text of a file wins; it is written within milliseconds.
#include "open_rule.h"
#include <atomic>
#include <functional>
#include <string>

namespace own_file {
struct File {
    const wchar_t* name;       // in the mod's data folder
    const wchar_t* aside;      // where one that makes no sense is kept
    const char* who;           // for the log
    bool locked = false;       // couldn't be read: left alone in this session
    std::atomic<bool> failed{false}; // the last write didn't work (disk full, folder not writable)
};
State load(File& file, const std::function<bool(const std::string&)>& parse);
void save(File& file, std::string text); // file: lives as long as the game
// What is saved now will be there at the next start, as far as is known.
inline bool keeps(const File& file) { return !file.locked && !file.failed; }
} // namespace own_file

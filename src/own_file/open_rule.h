#pragma once
#include <string>
#include <utility>

namespace own_file {
enum class Read { ok, none, failed };
enum class State { fresh, loaded, set_aside, locked }; // locked: not to be written in this session

// read(text) -> Read; copy(text) -> bool; parse(text) -> bool.
template <class ReadFile, class Copy, class Parse> State open(ReadFile&& read, Copy&& copy, Parse&& parse) {
    std::string text;
    Read r = Read::failed;
    for (int i = 0; i < 3 && r == Read::failed; ++i) r = read(text); // another program may have it open for a moment
    if (r == Read::none) return State::fresh;
    if (r == Read::failed) return State::locked;
    if (parse(text)) return State::loaded;
    return copy(text) ? State::set_aside : State::locked;
}
} // namespace own_file

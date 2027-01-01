#pragma once
// What is in the hotbars, without any game or Windows code: two sets of ten parts per editor, which of them is the active one
// (in the game's own hotbar, and with it in the game's save.xml), the file they are kept in, and what to believe at the start.
//
// The file is written at every change, save.xml whenever the game likes. After a crash save.xml can so hold something the
// active hotbar had earlier; without the mod the player may have changed it to something new. `seen` tells the two apart: every
// content the game's hotbar had since the start of the last session (as a hash). Known: save.xml is only old, the file is
// right. Not known: the player changed it without the mod, save.xml is right for the active set.
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace hotbars {

inline constexpr int kSlots = 10, kSets = 2, kEditors = 2;
using Set = std::array<std::string, kSlots>; // the names the game uses in save.xml; "" = empty

inline bool must_write(bool has_buffer, std::string_view have, std::string_view want) { return !has_buffer || have != want; }

inline uint64_t hash_of(const Set& set) { // FNV-1a over the names, each ended by a 0
    uint64_t h = 14695981039346656037ull;
    auto add = [&](uint8_t c) { h = (h ^ c) * 1099511628211ull; };
    for (const std::string& name : set) {
        for (const char c : name) add(uint8_t(c));
        add(0);
    }
    return h;
}

struct Bars {
    bool known = false; // false: nothing kept for this editor yet
    int active = 0;
    std::array<Set, kSets> sets;
    std::vector<uint64_t> seen;
    // Not in the file: the set the file is known to call active. The way back to it is always open, also while nothing can be saved;
    // the way to the other one isn't, because the set left behind would be in no file.
    int safe = 0;

    static constexpr size_t kSeen = 512;
    Set& main() { return sets[size_t(active)]; }
    Set& other() { return sets[size_t(1 - active)]; }

    void see() { // the game's hotbar has the active set now
        const uint64_t h = hash_of(main());
        if (std::find(seen.begin(), seen.end(), h) != seen.end()) return;
        // Full: one out of the middle goes. The first ones are what save.xml may still have, the last ones what it may have next.
        if (seen.size() >= kSeen) seen.erase(seen.begin() + kSeen / 2);
        seen.push_back(h);
    }
    // At the start of an editor, with what the game's hotbar has. True: the game's hotbar has to be given main().
    bool start(const Set& game) {
        if (known && game != main() && std::find(seen.begin(), seen.end(), hash_of(game)) != seen.end()) {
            see();
            return true;
        }
        known = true;
        main() = game;
        seen.clear();
        see();
        return false;
    }
    void filled() { safe = active; }
    bool may_switch(bool file_kept) const { return file_kept || 1 - active == safe; }
    // The player switched: the other set is in the game's hotbar now.
    void switched(bool file_kept) {
        if (file_kept) safe = active;
        active = 1 - active;
        see();
    }
};

struct Store {
    std::array<Bars, kEditors> bars;
    std::vector<std::string> unknown; // lines of a newer version, written back as they were
};

inline constexpr std::string_view kHeader = "editor_qol hotbars 1", kEnd = "end";
inline constexpr std::string_view kEditorNames[kEditors] = {"vehicle", "logic"};

// One line per value: names can hold anything, so line breaks, control characters and % are written as %XX.
inline std::string escaped(std::string_view text) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : text) {
        if (uint8_t(c) < 32 || c == '%' || c == 127) {
            out += '%';
            out += hex[uint8_t(c) >> 4];
            out += hex[uint8_t(c) & 15];
        } else out += c;
    }
    return out;
}
inline bool unescaped(std::string_view text, std::string& out) {
    auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    out.clear();
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') { out += text[i]; continue; }
        if (i + 2 >= text.size() || digit(text[i + 1]) < 0 || digit(text[i + 2]) < 0) return false;
        out += char(digit(text[i + 1]) * 16 + digit(text[i + 2]));
        i += 2;
    }
    return true;
}

inline std::string serialize(const Store& store) {
    std::string out(kHeader);
    out += '\n';
    for (int e = 0; e < kEditors; ++e) {
        const Bars& b = store.bars[size_t(e)];
        if (!b.known) continue;
        const std::string name(kEditorNames[e]);
        out += name + " active " + std::to_string(b.active + 1) + "\n";
        for (int s = 0; s < kSets; ++s)
            for (int i = 0; i < kSlots; ++i)
                if (const std::string& part = b.sets[size_t(s)][size_t(i)]; !part.empty())
                    out += name + " slot " + std::to_string(s + 1) + " " + std::to_string(i + 1) + " " + escaped(part) + "\n";
        for (const uint64_t h : b.seen) {
            char text[17]{};
            const auto end = std::to_chars(text, text + 16, h, 16).ptr;
            out += name + " seen " + std::string(text, end) + "\n";
        }
    }
    for (const std::string& line : store.unknown) out += line + "\n";
    out += kEnd;
    out += '\n';
    return out;
}

// False, and nothing changed, for a file that isn't whole or whose known lines make no sense.
inline bool parse(std::string_view text, Store& store) {
    Store out;
    auto word = [](std::string_view& line) {
        const size_t space = line.find(' ');
        const std::string_view w = line.substr(0, space);
        line.remove_prefix(space == line.npos ? line.size() : space + 1);
        return w;
    };
    auto number = [](std::string_view w, int limit, int& value) {
        const auto r = std::from_chars(w.data(), w.data() + w.size(), value);
        return r.ec == std::errc{} && r.ptr == w.data() + w.size() && value >= 1 && value <= limit;
    };
    bool first = true, ended = false;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        if (end == text.npos || ended) return false;
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (first) {
            if (line != kHeader) return false;
            first = false;
            continue;
        }
        if (line == kEnd) { ended = true; continue; }
        const std::string whole(line);
        const std::string_view editor = word(line), what = word(line);
        int e = 0;
        while (e < kEditors && kEditorNames[e] != editor) ++e;
        if (e == kEditors || (what != "active" && what != "slot" && what != "seen")) {
            if (!whole.empty()) out.unknown.push_back(whole);
            continue;
        }
        Bars& b = out.bars[size_t(e)];
        if (what == "active") {
            int active = 0;
            if (!number(line, kSets, active)) return false;
            b.active = active - 1;
            b.known = true;
        } else if (what == "slot") {
            int set = 0, slot = 0;
            if (!number(word(line), kSets, set) || !number(word(line), kSlots, slot) ||
                !unescaped(line, b.sets[size_t(set - 1)][size_t(slot - 1)])) return false;
        } else {
            uint64_t h = 0;
            const auto r = std::from_chars(line.data(), line.data() + line.size(), h, 16);
            if (r.ec != std::errc{} || r.ptr != line.data() + line.size()) return false;
            if (b.seen.size() < Bars::kSeen) b.seen.push_back(h);
        }
    }
    if (!ended) return false;
    store = std::move(out);
    return true;
}

// ---- where a part goes that was double-clicked in the inventory ----------------------------------------------------------
// As the game does it with one hotbar: into the selected slot; else, unless the hotbar has the part, into its first free slot.
// With two: the active one first, the other one when the active one is full and neither has the part.
struct Fill { bool selected = false, has_part = false, has_room = false; };
inline bool goes_to_other(const Fill& main, const Fill& other) {
    if (other.selected) return true;
    if (main.selected || main.has_part || main.has_room) return false;
    return !other.has_part && other.has_room;
}

} // namespace hotbars

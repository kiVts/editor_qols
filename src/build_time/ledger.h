#pragma once
// Build Time bookkeeping, without any game or Windows code: which file the editor vehicle came from, the time it
// already had, the time spent on it since, and the time stored per vehicle file.
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <string_view>

namespace build_time {

// The game's own forward-slash path, ASCII lower-cased (Windows file names ignore case).
inline std::string key_of(std::string_view path) {
    std::string key(path);
    for (char& c : key) {
        if (c == '\\') c = '/';
        else if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return key;
}
// Where the editor's Save writes a vehicle of this name.
inline std::string save_key(std::string_view name) {
    return key_of(std::string("data/vehicles/") + std::string(name) + ".xml");
}
inline constexpr std::string_view kAutosaveKey = "data/vehicles/tmp/autosave.xml";
// The vehicle files that get a time row: the editor's own saves (autosave included).
inline bool user_vehicle(std::string_view key) {
    constexpr std::string_view dir = "data/vehicles/", ext = ".xml";
    return key.size() > dir.size() + ext.size() && key.substr(0, dir.size()) == dir &&
           key.substr(key.size() - ext.size()) == ext;
}

// Days, hours and minutes, always all three: "0d 0h 00m" (also for a vehicle with no recorded time), "12d 4h 05m".
inline std::string format(uint64_t ms) {
    const uint64_t minutes = ms / 60000, hours = minutes / 60, days = hours / 24;
    char text[64];
    std::snprintf(text, sizeof text, "%llud %lluh %02llum", (unsigned long long)days, (unsigned long long)(hours % 24),
                  (unsigned long long)(minutes % 60));
    return text;
}

// Editor time that counts: the game window has focus and someone used the keyboard or mouse recently. A step longer
// than kMaxStep (a hitch, a breakpoint, a sleeping PC, the editor closed in between) adds nothing.
struct Activity {
    static constexpr uint64_t kMaxStep = 2000;
    uint64_t last = 0;
    uint64_t step(uint64_t now, bool focused, uint64_t idle_ms, uint64_t idle_limit_ms) {
        const uint64_t previous = last;
        last = now;
        if (!previous || now <= previous || now - previous > kMaxStep) return 0;
        if (!focused || (idle_limit_ms && idle_ms > idle_limit_ms)) return 0;
        return now - previous;
    }
};

struct Ledger {
    std::map<std::string, uint64_t> saved;
    std::string current;                   // file the editor vehicle was loaded from or last saved to ("" = new)
    uint64_t base = 0;                     // time the vehicle had when it was loaded or last saved
    uint64_t session = 0;                  // counted since then

    uint64_t total() const { return base + session; }
    bool lookup(std::string_view key, uint64_t& ms) const {
        auto it = saved.find(std::string(key));
        if (it == saved.end()) return false;
        ms = it->second;
        return true;
    }
    void add(uint64_t ms) { session += ms; }
    // Time spent on a file's vehicle stays with that file, saved or not, so a card never counts back down. True when
    // the stored times changed. Presets and workshop vehicles have no time row and keep nothing.
    bool keep() {
        if (!session || !user_vehicle(current)) return false;
        base += session;
        session = 0;
        saved[current] = base;
        return true;
    }
    // The editor now holds a new, empty vehicle.
    bool reset() {
        const bool kept = keep();
        current.clear();
        base = session = 0;
        return kept;
    }
    // A workbench handed the editor a vehicle back from the world (spawned, then returned): the game says nothing about
    // its file, so it continues as the vehicle the editor had, which is the one that was spawned from it.
    bool returned() { return keep(); }
    // The editor loaded this file: continue from its stored time (none recorded: 0).
    bool loaded(const std::string& key) {
        const bool kept = keep();
        current = key;
        base = 0;
        lookup(key, base);
        session = 0;
        return kept;
    }
    // The editor vehicle was written to this file: it carries everything so far, also under a new name. The file it
    // came from keeps its time too.
    void saved_as(const std::string& key) {
        keep();
        saved[key] = total();
        current = key;
        base = saved[key];
        session = 0;
    }
    // The autosave copy gets the time so far; the vehicle stays the one being edited.
    void autosaved() {
        keep();
        saved[std::string(kAutosaveKey)] = total();
    }
    // Another vehicle (a saved selection) replaced this file: its old time no longer applies.
    void replaced(const std::string& key) {
        saved.erase(key);
        if (current == key) current.clear();
    }
};

// Storage format: a header line, then "<ms>\t<key>\n" per vehicle. Keys never hold tabs or line breaks.
inline constexpr std::string_view kHeader = "editor_qol build_time 1\n";
inline std::string serialize(const std::map<std::string, uint64_t>& saved) {
    std::string out(kHeader);
    for (const auto& [key, ms] : saved) {
        if (key.empty() || key.find_first_of("\t\r\n") != std::string::npos) continue;
        out += std::to_string(ms);
        out += '\t';
        out += key;
        out += '\n';
    }
    return out;
}
// False (and nothing changed) unless the whole text is valid.
inline bool parse(std::string_view text, std::map<std::string, uint64_t>& saved) {
    if (text.substr(0, kHeader.size()) != kHeader) return false;
    std::map<std::string, uint64_t> out;
    text.remove_prefix(kHeader.size());
    while (!text.empty()) {
        const size_t end = text.find('\n');
        if (end == std::string_view::npos) return false;
        const std::string_view line = text.substr(0, end);
        text.remove_prefix(end + 1);
        const size_t tab = line.find('\t');
        if (tab == 0 || tab == std::string_view::npos || tab > 19 || tab + 1 >= line.size()) return false;
        uint64_t ms = 0;
        for (char c : line.substr(0, tab)) {
            if (c < '0' || c > '9') return false;
            ms = ms * 10 + uint64_t(c - '0');
        }
        out[std::string(line.substr(tab + 1))] = ms;
    }
    saved = std::move(out);
    return true;
}

} // namespace build_time

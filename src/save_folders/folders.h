#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace save_folders {

struct Group {
    std::string name;
    std::vector<std::string> files; // vehicle file names without ".xml"
};
using Groups = std::vector<Group>;

// Vehicle files that exist, by name, with their last write time (any monotonic unit).
using Files = std::map<std::string, int64_t>;

// A folder name may be at most this long (the game's own group name box takes 32 characters).
inline constexpr size_t kMaxName = 32;

inline std::string normalize(std::string_view raw) {
    std::string out;
    size_t i = 0;
    while (i <= raw.size()) {
        const size_t j = std::min(raw.find('/', i), raw.size());
        if (j > i) {
            if (!out.empty()) out += '/';
            out.append(raw.substr(i, j - i));
        }
        i = j + 1;
    }
    return out;
}

inline std::string parent(const std::string& path) {
    const size_t cut = path.rfind('/');
    return cut == std::string::npos ? std::string() : path.substr(0, cut);
}

inline std::string leaf(const std::string& path) {
    const size_t cut = path.rfind('/');
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

inline std::string join(const std::string& base, const std::string& name) {
    return base.empty() ? name : base + '/' + name;
}

// path is ancestor or inside it ("" contains everything).
inline bool within(const std::string& path, const std::string& ancestor) {
    if (ancestor.empty() || path == ancestor) return true;
    return path.size() > ancestor.size() && path.compare(0, ancestor.size(), ancestor) == 0 &&
           path[ancestor.size()] == '/';
}

inline std::vector<std::string> ancestors(const std::string& path) {
    std::vector<std::string> out;
    for (size_t i = path.find('/'); i != std::string::npos; i = path.find('/', i + 1)) out.push_back(path.substr(0, i));
    return out;
}

// A typed folder name, cleaned: spaces trimmed; empty, too long, or with '/', '\\' or control characters is "".
inline std::string clean_name(std::string_view typed) {
    size_t a = 0, b = typed.size();
    while (a < b && typed[a] == ' ') ++a;
    while (b > a && typed[b - 1] == ' ') --b;
    std::string out(typed.substr(a, b - a));
    if (out.empty() || out.size() > kMaxName) return {};
    for (const unsigned char c : out)
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\') return {};
    return out;
}

inline bool less_name(const std::string& a, const std::string& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) {
        return std::tolower(x) < std::tolower(y);
    });
}

// ---- reading ---------------------------------------------------------------------------------------------------------
// The folder a vehicle is in: the last group that lists it (the game shows the last match too), or the root.
inline std::string folder_of(const Groups& groups, const std::string& file) {
    std::string out;
    for (const Group& g : groups)
        if (std::find(g.files.begin(), g.files.end(), file) != g.files.end()) out = normalize(g.name);
    return out;
}

// Every folder: each group's path and the folders above it.
inline std::set<std::string> all_folders(const Groups& groups) {
    std::set<std::string> out;
    for (const Group& g : groups) {
        const std::string path = normalize(g.name);
        if (path.empty()) continue;
        out.insert(path);
        for (const std::string& a : ancestors(path)) out.insert(a);
    }
    return out;
}

inline bool folder_exists(const Groups& groups, const std::string& path) {
    return path.empty() || all_folders(groups).count(normalize(path)) != 0;
}

struct Entry {
    std::string path;      // full folder path
    std::string name;      // last part, shown on the card
    int vehicles = 0;      // existing vehicles directly in it
    int folders = 0;       // folders directly in it
    std::string newest;    // newest existing vehicle in it or below (its picture), "" if none
    int64_t newest_time = 0;
};

// The folders directly in path, A to Z (case ignored).
inline std::vector<Entry> children(const Groups& groups, const std::string& path, const Files& files) {
    const std::string base = normalize(path);
    const std::set<std::string> folders = all_folders(groups);
    std::map<std::string, std::string> where; // file -> its folder
    for (const auto& [file, time] : files) {
        (void)time;
        where[file] = folder_of(groups, file);
    }
    std::vector<Entry> out;
    for (const std::string& f : folders) {
        if (parent(f) != base) continue;
        Entry e;
        e.path = f;
        e.name = leaf(f);
        for (const std::string& g : folders)
            if (parent(g) == f) ++e.folders;
        for (const auto& [file, folder] : where) {
            if (folder == f) ++e.vehicles;
            if (!folder.empty() && within(folder, f)) {
                const int64_t t = files.at(file);
                if (e.newest.empty() || t > e.newest_time) {
                    e.newest = file;
                    e.newest_time = t;
                }
            }
        }
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return less_name(a.name, b.name); });
    return out;
}

// The name row of a folder card: "5 vehicles · 1 folder", "1 vehicle", "Empty".
inline std::string counts_text(int vehicles, int folders) {
    std::string out;
    if (vehicles > 0) out = std::to_string(vehicles) + (vehicles == 1 ? " vehicle" : " vehicles");
    if (folders > 0) {
        if (!out.empty()) out += " \xC2\xB7 "; // middle dot, UTF-8
        out += std::to_string(folders) + (folders == 1 ? " folder" : " folders");
    }
    return out.empty() ? "Empty" : out;
}

// ---- edits -----------------------------------------------------------------------------------------------------------
// Groups whose names mean the same folder are merged into the first (files kept once, in order).
inline bool merge_duplicates(Groups& groups) {
    bool changed = false;
    for (size_t i = 0; i < groups.size(); ++i) {
        const std::string path = normalize(groups[i].name);
        for (size_t j = i + 1; j < groups.size();) {
            if (normalize(groups[j].name) != path) {
                ++j;
                continue;
            }
            for (std::string& f : groups[j].files)
                if (std::find(groups[i].files.begin(), groups[i].files.end(), f) == groups[i].files.end())
                    groups[i].files.push_back(std::move(f));
            groups.erase(groups.begin() + ptrdiff_t(j));
            changed = true;
        }
    }
    return changed;
}

inline Group* find_group(Groups& groups, const std::string& path) {
    for (Group& g : groups)
        if (normalize(g.name) == path) return &g;
    return nullptr;
}

// Take a vehicle out of every group (it is then in the root).
inline bool remove_file(Groups& groups, const std::string& file) {
    bool changed = false;
    for (Group& g : groups) {
        const auto end = std::remove(g.files.begin(), g.files.end(), file);
        changed |= end != g.files.end();
        g.files.erase(end, g.files.end());
    }
    return changed;
}

// Put a vehicle in one folder ("" = root), out of every other group.
inline bool move_file(Groups& groups, const std::string& file, const std::string& folder) {
    const std::string dest = normalize(folder);
    if (folder_of(groups, file) == dest) {
        // Already shown there; still drop any other membership (vanilla never makes two, old data might have).
        int count = 0;
        for (const Group& g : groups) count += int(std::count(g.files.begin(), g.files.end(), file));
        if (count <= (dest.empty() ? 0 : 1)) return false;
    }
    remove_file(groups, file);
    if (dest.empty()) return true;
    Group* g = find_group(groups, dest);
    if (!g) {
        groups.push_back({dest, {}});
        g = &groups.back();
    }
    g->files.push_back(file);
    return true;
}

// A new folder named typed inside base. Returns its path, or "" when the name isn't usable. An existing folder of
// that name is returned as it is; one that only exists because something below it does gets its own group.
inline std::string create_folder(Groups& groups, const std::string& base, std::string_view typed) {
    const std::string name = clean_name(typed);
    if (name.empty()) return {};
    const std::string path = join(normalize(base), name);
    if (!find_group(groups, path)) groups.push_back({path, {}});
    return path;
}

// Rename a folder (its last part) and every folder below it. Folders that end up with the same path merge.
// Returns the new path, or "" when nothing changed (bad name, the root, or the same name).
inline std::string rename_folder(Groups& groups, const std::string& folder, std::string_view typed) {
    const std::string path = normalize(folder);
    const std::string name = clean_name(typed);
    if (path.empty() || name.empty()) return {};
    const std::string target = join(parent(path), name);
    if (target == path) return {};
    for (Group& g : groups) {
        const std::string p = normalize(g.name);
        if (within(p, path)) g.name = target + p.substr(path.size());
    }
    merge_duplicates(groups);
    return target;
}

// Delete a folder without deleting any vehicle: its vehicles and the folders in it move up to its parent.
inline bool delete_folder(Groups& groups, const std::string& folder) {
    const std::string path = normalize(folder);
    if (path.empty() || !folder_exists(groups, path)) return false;
    const std::string up = parent(path);
    std::vector<std::string> orphans;
    for (size_t i = 0; i < groups.size();) {
        const std::string p = normalize(groups[i].name);
        if (p == path) {
            for (std::string& f : groups[i].files) orphans.push_back(std::move(f));
            groups.erase(groups.begin() + ptrdiff_t(i));
            continue;
        }
        if (within(p, path)) groups[i].name = join(up, p.substr(path.size() + 1));
        ++i;
    }
    for (const std::string& f : orphans) move_file(groups, f, up);
    merge_duplicates(groups);
    return true;
}

// ---- folder cards ----------------------------------------------------------------------------------------------------
// A folder card is a game file card whose name is this key. Vehicle names can't contain control characters, so the
// game's "a vehicle with this name exists" check never matches a folder.
inline std::string card_key(const std::string& path) { return "\x01" + path; }
inline bool is_card_key(std::string_view name) { return !name.empty() && name[0] == '\x01'; }
inline std::string card_path(std::string_view name) {
    return is_card_key(name) ? std::string(name.substr(1)) : std::string();
}

} // namespace save_folders

#include "matcher.h"

namespace part_search {
namespace {
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }
bool space(char c) { return c == ' ' || c == '\t'; }
} // namespace

std::string fold(std::string_view typed) {
    std::string out;
    bool gap = false;
    for (char c : typed) {
        if (space(c)) {
            gap = !out.empty();
            continue;
        }
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) continue; // control bytes never match a name
        if (gap) {
            if (out.size() + 1 >= kMaxQuery) break;
            out += ' ';
            gap = false;
        }
        if (out.size() >= kMaxQuery) break;
        out += lower(c);
    }
    return out;
}

bool contains(std::string_view text, std::string_view folded) {
    if (folded.empty()) return false;
    // Compare from each start in `text`; a space in `folded` takes a whole run of spaces in `text`.
    for (size_t start = 0; start < text.size(); ++start) {
        size_t t = start, q = 0;
        while (q < folded.size() && t < text.size()) {
            if (folded[q] == ' ') {
                if (!space(text[t])) break;
                while (t < text.size() && space(text[t])) ++t;
                ++q;
                continue;
            }
            if (lower(text[t]) != folded[q]) break;
            ++t, ++q;
        }
        if (q == folded.size()) return true;
    }
    return false;
}

void Result::add(uintptr_t part, bool named, const std::vector<uintptr_t>& records) {
    if (!part || (!named && records.empty())) return;
    bool kept = named;
    if (named) named_.insert(part);
    for (uintptr_t record : records)
        if (record && nodes_.insert({part, record}).second) kept = true;
    if (kept && (parts_.empty() || parts_.back() != part)) parts_.push_back(part);
}

std::string summary(const Result& result) {
    if (result.empty()) return "No matches";
    const size_t parts = result.parts().size(), nodes = result.node_count();
    std::string out = std::to_string(parts) + (parts == 1 ? " part" : " parts");
    if (nodes) out += " (" + std::to_string(nodes) + (nodes == 1 ? " logic node)" : " logic nodes)");
    return out;
}

} // namespace part_search

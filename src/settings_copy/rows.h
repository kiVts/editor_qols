#pragma once
// Row kinds, the clipboard and the compatibility rule. No game access here.
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace esc {

enum class Kind : uint8_t {
    other,        // not a property row (section, container, unknown widget)
    display,      // property row that shows something but has no value to copy
    unsupported,  // property row with a value this mod does not know how to copy
    bytes,        // plain value of `size` bytes
    bit32,        // one bit of a uint32 mask
    bit128,       // one bit of a uint64[2] mask
    string,       // game string
    text_float,
    radar,        // float at the bound pointer and float behind a second pointer
    container,    // row holding its own list of rows (walked into)
};

struct Classified {
    Kind kind = Kind::other;
    uint32_t size = 0;        // bytes for Kind::bytes
    bool callback = false;    // selector / dropdown: change callback to run after a paste
    bool label_after_bit = false; // flag rows keep their bit before the label
};

inline Classified classify(std::string_view mangled) {
    auto strip = [&](std::string_view prefix) {
        if (mangled.substr(0, prefix.size()) != prefix) return false;
        mangled.remove_prefix(prefix.size());
        return true;
    };
    if (!strip(".?AU") && !strip(".?AV")) return {};
    if (mangled.starts_with("instrument_data_ui@")) return {Kind::container};
    bool is_template = strip("?$");
    if (!strip("c_ui_properties_element")) return {};
    if (!is_template) {
        static const std::map<std::string_view, Classified, std::less<>> plain{
            {"@@", {Kind::display}},
            {"_text_float@@", {Kind::text_float}},
            {"_slider_display_f32@@", {Kind::text_float}},
            {"_slider@@", {Kind::bytes, 4}},
            {"_slider_hue@@", {Kind::bytes, 4}},
            {"_slider_radar@@", {Kind::radar}},
            {"_checkbox@@", {Kind::bytes, 1}},
            {"_flag@@", {Kind::bit32, 0, false, true}},
            {"_flag_128@@", {Kind::bit128, 0, false, true}},
            {"_text_string@@", {Kind::string}},
            {"_text_string_multiline@@", {Kind::string}},
            {"_text_infix_expression@@", {Kind::string}},
            {"_text_infix_expression_bool@@", {Kind::string}},
            {"_text_label@@", {Kind::display}},
            {"_divider@@", {Kind::display}},
            {"_rotation_display@@", {Kind::display}},
            {"_vec3_display@@", {Kind::display}},
            {"_microprocessor_main_heading@@", {Kind::display}},
            {"_audio_play_once@@", {Kind::display}},
            {"_text_icon_button@@", {Kind::display}},
        };
        auto found = plain.find(mangled);
        return found == plain.end() ? Classified{Kind::unsupported} : found->second;
    }
    if (!strip("_selector@") && !strip("_dropdown_list@")) return {Kind::unsupported};
    Classified out{Kind::bytes, 0, true};
    if (strip("Umm_string@@")) out.kind = Kind::string;
    else if (strip("Uvec3_s32@@")) out.size = 12;
    else if (strip("H") || strip("I")) out.size = 4;
    else if (strip("E") || strip("_N")) out.size = 1;
    else if (strip("W4")) { out.size = 4; return mangled.ends_with("@@@@") ? out : Classified{Kind::unsupported}; }
    else return {Kind::unsupported};
    return mangled == "@@" ? out : Classified{Kind::unsupported};
}

inline bool has_value(Kind kind) { return kind >= Kind::bytes && kind != Kind::container; }

// A row's identity inside one panel: its class, its label and how many earlier rows had both.
struct RowId {
    std::string cls, label;
    uint32_t occurrence = 0;
    auto operator<=>(const RowId&) const = default;
};

struct Value {
    Kind kind = Kind::bytes;
    std::vector<uint8_t> bytes; // bytes / radar (8) / text_float float (4) / bit (1)
    std::string text;           // string / text_float
    uint32_t bit = 0;
};

struct Entry {
    RowId id;
    Value value;
};

struct Clipboard {
    uintptr_t key = 0;          // block type
    std::string type_name;      // for logs
    std::vector<Entry> entries;
    uint64_t generation = 0;
    bool strict = false;        // microcontrollers: every shown row must match
    bool empty() const { return !key; }
    const Entry* find(const RowId& id) const {
        for (auto& entry : entries) if (entry.id == id) return &entry;
        return nullptr;
    }
};

// Number rows by (class, label) so two "Value" rows of one class stay apart.
inline std::vector<RowId> number_rows(const std::vector<std::pair<std::string, std::string>>& rows) {
    std::map<std::pair<std::string, std::string>, uint32_t> seen;
    std::vector<RowId> out;
    for (auto& row : rows) out.push_back({row.first, row.second, seen[row]++});
    return out;
}

// Paste is allowed only onto the same block type with at least one setting in common. Rows a mode or
// type setting adds appear after the first pass. Microcontrollers share one block type whatever their
// program, so for them every shown row must have a counterpart (strict).
inline bool compatible(const Clipboard& clip, uintptr_t key, const std::vector<RowId>& value_rows) {
    if (clip.empty() || key != clip.key || value_rows.empty()) return false;
    size_t matched = 0;
    for (auto& id : value_rows) {
        if (clip.find(id)) ++matched;
        else if (clip.strict) return false;
    }
    return matched > 0;
}

inline bool same_value(const Value& a, const Value& b) {
    return a.kind == b.kind && a.bytes == b.bytes && a.text == b.text && a.bit == b.bit;
}

} // namespace esc

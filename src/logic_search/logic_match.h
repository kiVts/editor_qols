#pragma once
#include "part_search/matcher.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace logic_search {

enum class Filter : int { all, number, boolean, composite };
constexpr int kFilters = 4;

// Port types as the game numbers them (a link's type): 0 on/off, 1 number, 5 composite, 6 video, 7 audio.
constexpr uint8_t kBoolBit = 1, kNumberBit = 2, kCompositeBit = 4;
inline uint8_t type_bit(int port_type) {
    return port_type == 0 ? kBoolBit : port_type == 1 ? kNumberBit : port_type == 5 ? kCompositeBit : 0;
}
inline uint8_t filter_bit(Filter f) {
    return f == Filter::boolean ? kBoolBit : f == Filter::number ? kNumberBit : f == Filter::composite ? kCompositeBit : 0;
}

// One attribute of a block's element. `element` is empty for the <object> itself, else the child's name; `path` counts
// the elements, so attributes of one child belong together.
struct Attribute {
    std::string element, name, value;
    int path = 0;
};

inline std::vector<const char*> property_names(int type) {
    switch (type) {
    case 10: case 36: case 45: case 46: case 47: return {"Expression"};
    case 11: return {"Min Value", "Max Value"};
    case 12: return {"Low Threshold", "High Threshold"};
    case 13: return {"Reset Value"};
    case 15: return {"Output Value"};
    case 19: return {"Property Name", "Min Value", "Max Value", "Rounding", "Value"};
    case 20: return {"Property Name"};
    case 23: return {"Proportional Gain", "Integral Gain", "Derivative Gain"};
    case 26: return {"Charge Time", "Discharge Time"};
    case 27: return {"Blink On Duration", "Blink Off Duration"};
    case 29: case 31: return {"Read Channel"};
    case 30: case 32: return {"Write Channel"};
    case 33: return {"Property Name", "On Label", "Off Label", "Value"};
    case 34: case 58: return {"Property Name", "Value"};
    case 37: return {"Increment", "Reset Value", "Clamp"};
    case 40: case 41: return {"Start Channel", "Channel Count"};
    case 42: return {"Epsilon"};
    case 43: return {"Property Name", "Display"};
    case 44: return {"Property Name", "On Label", "Off Label", "Display"};
    case 48: return {"Mode"};
    case 49: case 50: case 51: case 52: return {"Units"};
    case 56: return {"Script"};
    default: return {};
    }
}

inline bool whole_number(std::string_view text, long& out) {
    if (text.empty() || text.size() > 9) return false;
    char* end = nullptr;
    const std::string copy(text);
    out = std::strtol(copy.c_str(), &end, 10);
    return end && !*end;
}

// A number as its shortest text ("0.05" for 0.0500000007), or empty when the text isn't one number.
inline std::string short_number(std::string_view text) {
    if (text.empty() || text.size() > 40) return {};
    const std::string copy(text);
    char* end = nullptr;
    const double v = std::strtod(copy.c_str(), &end);
    if (!end || *end || !std::isfinite(v)) return {};
    char out[48];
    std::snprintf(out, sizeof out, "%.6g", v);
    return out;
}

// The block's inputs, outputs and place aren't searched: in1, in2, inc, inoff, out1, pos.
inline bool link_or_place(std::string_view element) {
    if (element == "pos" || element == "inc" || element == "inoff") return true;
    for (std::string_view p : {std::string_view("in"), std::string_view("out")})
        if (element.size() > p.size() && element.substr(0, p.size()) == p) {
            bool digits = true;
            for (char c : element.substr(p.size())) digits = digits && c >= '0' && c <= '9';
            if (digits) return true;
        }
    return false;
}

inline void add_text(std::vector<std::string>& out, std::string text) {
    if (text.empty()) return;
    for (const std::string& have : out)
        if (have == text) return;
    out.push_back(std::move(text));
}

// Every text a logic block (not an input / output node) is found by.
inline std::vector<std::string> block_texts(int type, const std::string& type_name, const std::vector<Attribute>& attributes) {
    std::vector<std::string> out;
    add_text(out, type_name);
    for (const char* name : property_names(type)) add_text(out, name);
    auto attribute = [&](std::string_view name) -> const std::string* {
        for (const Attribute& a : attributes)
            if (a.element.empty() && a.name == name) return &a.value;
        return nullptr;
    };
    // What the player set and the game doesn't write as it shows it.
    auto channel = [&](const char* name) { // counted from 0 in the file, from 1 on the panel; -1: from a number input
        long i = 0;
        if (const std::string* v = attribute(name); v && !whole_number(*v, i)) return;
        add_text(out, i < 0 ? std::string("variable (from node)") : std::to_string(i + 1));
    };
    auto choice = [&](const char* name, long fallback, std::initializer_list<const char*> labels) {
        long i = fallback;
        if (const std::string* v = attribute(name); v && !whole_number(*v, i)) return;
        if (i >= 0 && size_t(i) < labels.size()) add_text(out, labels.begin()[i]);
    };
    auto fallback = [&](const char* name, const char* text) { if (!attribute(name)) add_text(out, text); };
    bool skip_plain = false; // the plain attributes are said above already
    switch (type) {
    case 19: case 20: fallback("name", "value"); break;
    case 29: case 30: case 31: case 32: channel("i"); skip_plain = true; break;
    case 33: fallback("n", "toggle"); fallback("on", "on"); fallback("off", "off"); break;
    case 34: case 58: fallback("n", "number"); break;
    case 37: choice("m", 0, {"Disabled", "Enabled"}); skip_plain = true; break;
    case 40: case 41:
        channel("offset");
        if (const std::string* n = attribute("count")) add_text(out, *n);
        skip_plain = true;
        break;
    case 43: choice("m", 0, {"Always", "If Error", "If No Error"}); break;
    case 44: fallback("on", "on"); fallback("off", "off"); break;
    case 48: choice("m", 1, {"on -> off", "off -> on", "always"}); skip_plain = true; break;
    case 49: case 50: case 51: case 52: {
        bool ticks = false;
        for (const Attribute& a : attributes) ticks = ticks || (a.element.empty() && a.name != "id" && a.value != "0");
        add_text(out, ticks ? "ticks" : "seconds");
        skip_plain = true;
        break;
    }
    default: break;
    }
    if (type == 26) { fallback("ct", "0"); fallback("dt", "0"); }
    if (type == 27) { fallback("on", "0"); fallback("off", "0"); }
    if (type == 13) skip_plain = true; // memory: the value it holds, not a property
    for (size_t i = 0; i < attributes.size(); ++i) {
        const Attribute& a = attributes[i];
        if (a.element.empty()) {
            if (skip_plain || a.name == "id" || (type == 43 && a.name == "m") || (type == 44 && a.name == "m")) continue;
            add_text(out, a.value);
            add_text(out, short_number(a.value));
            continue;
        }
        if (link_or_place(a.element)) continue;
        // A number property: the text as typed and its value; the writer leaves a value of 0 out.
        add_text(out, a.value);
        add_text(out, short_number(a.value));
        if (a.name == "text") {
            bool value = false;
            for (const Attribute& b : attributes) value = value || (b.path == a.path && b.name == "value");
            if (!value) add_text(out, "0");
        }
    }
    return out;
}

// The name of an input / output node's kind, as the game's tooltip writes it ("Number Input").
inline std::string node_kind(int port_type, bool is_input) {
    const char* kind = port_type == 0 ? "On/Off" : port_type == 1 ? "Number" : port_type == 5 ? "Composite"
                     : port_type == 6 ? "Video" : port_type == 7 ? "Audio" : nullptr;
    return kind ? std::string(kind) + (is_input ? " Input" : " Output") : std::string();
}

inline bool texts_match(const std::vector<std::string>& texts, std::string_view folded) {
    if (folded.empty()) return true;
    for (const std::string& t : texts)
        if (part_search::contains(t, folded)) return true;
    return false;
}

// `ports`: the type_bit()s of the block's visible inputs and outputs.
inline bool keeps_block(uint8_t ports, const std::vector<std::string>& texts, Filter filter, std::string_view folded) {
    return (filter == Filter::all || (ports & filter_bit(filter))) && texts_match(texts, folded);
}
inline bool keeps_wire(bool from_kept, bool to_kept, int type, Filter filter) {
    return from_kept && to_kept && (filter == Filter::all || type_bit(type) == filter_bit(filter));
}

inline std::string count_text(size_t kept, size_t all) {
    if (!kept) return "No matches";
    return std::to_string(kept) + " of " + std::to_string(all) + (all == 1 ? " block" : " blocks");
}

} // namespace logic_search

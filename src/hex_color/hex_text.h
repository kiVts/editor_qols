#pragma once
// Hex colour field text rules, kept apart from the game hooks so they can be tested.
#include <cstdint>
#include <optional>
#include <string>

namespace hex_color {

struct Rgb {
    uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Rgb&) const = default;
};

inline int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
inline std::string digits_only(const std::string& text) {
    std::string out;
    for (char c : text)
        if (digit(c) >= 0) out += c;
    return out;
}
inline std::string format(Rgb c) {
    static const char* hex = "0123456789ABCDEF";
    const uint8_t v[3] = {c.r, c.g, c.b};
    std::string out;
    for (uint8_t x : v) {
        out += hex[x >> 4];
        out += hex[x & 15];
    }
    return out;
}
// Six hex digits, or three (each one doubled, as in CSS).
inline std::optional<Rgb> parse(const std::string& text) {
    std::string d = text;
    if (d.size() == 3) d = {d[0], d[0], d[1], d[1], d[2], d[2]};
    if (d.size() != 6) return std::nullopt;
    for (char c : d)
        if (digit(c) < 0) return std::nullopt;
    auto byte = [&](int i) { return uint8_t(digit(d[i]) * 16 + digit(d[i + 1])); };
    return Rgb{byte(0), byte(2), byte(4)};
}

struct Edit {
    std::optional<Rgb> apply;          // colour to set the sliders to
    std::optional<std::string> text;   // what the field should show instead
};

// The user changed the field from `before` to `after` (typing or pasting; the game's filter only lets hex digits in).
// A paste that holds a whole colour replaces the field. Six digits are applied as they are typed; more than six aren't
// accepted.
inline Edit edited(const std::string& before, const std::string& after) {
    Edit e;
    size_t prefix = 0;
    while (prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix]) ++prefix;
    size_t suffix = 0;
    while (suffix < before.size() - prefix && suffix < after.size() - prefix &&
           before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix])
        ++suffix;
    const std::string inserted = digits_only(after.substr(prefix, after.size() - prefix - suffix));
    if (inserted.size() >= 6) {
        e.apply = parse(inserted.substr(0, 6));
        e.text = format(*e.apply);
        return e;
    }
    const std::string all = digits_only(after);
    if (all.size() > 6) {
        e.text = digits_only(before).substr(0, 6);
        return e;
    }
    if (all != after) e.text = all;
    if (all.size() == 6) e.apply = parse(all);
    return e;
}

// The field lost focus showing `text`: three digits are taken as shorthand; anything else that isn't the colour goes
// back to the colour.
inline Edit left(const std::string& text, Rgb current) {
    Edit e;
    if (text.size() == 3) {
        if (auto c = parse(text)) {
            e.apply = c;
            e.text = format(*c);
            return e;
        }
    }
    if (text != format(current)) e.text = format(current);
    return e;
}

} // namespace hex_color

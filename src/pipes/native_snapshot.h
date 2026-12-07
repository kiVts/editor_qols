#pragma once
#include "native_geometry.h"
#include <span>
#include <charconv>

namespace smart_piping {
template<class T> T load_value(const void* data, size_t offset) {
    T out; std::memcpy(&out, static_cast<const uint8_t*>(data) + offset, sizeof(out)); return out;
}
template<class T> void store_value(void* data, size_t offset, T value) {
    std::memcpy(static_cast<uint8_t*>(data) + offset, &value, sizeof(value));
}
inline std::string rotation_text(const Rotation& rotation) {
    std::string result;
    for (auto value : rotation) { if (!result.empty()) result += ','; result += std::to_string(value); }
    return result;
}
inline std::string color_text(uint32_t color) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result;
    for (unsigned i = 0; i < 3; ++i) {
        auto byte = uint8_t(color >> (i*8));
        result += digits[byte >> 4]; result += digits[byte & 15];
    }
    return result;
}
inline std::optional<uint32_t> parse_color(std::string_view value) {
    if (value == "x") return 0xffffffffu;
    if (value.size() != 6) return std::nullopt;
    uint32_t word = 0xff000000u;
    for (size_t i = 0; i < 3; ++i) {
        unsigned byte = 0;
        auto parsed = std::from_chars(value.data()+i*2,value.data()+i*2+2,byte,16);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data()+i*2+2) return std::nullopt;
        word |= byte << (i*8);
    }
    return word;
}
inline void append_native_string(std::vector<uint8_t>& data, std::string_view value) {
    data.push_back(uint8_t(value.size())); data.push_back(uint8_t(value.size() >> 8));
    data.insert(data.end(),value.begin(),value.end());
}
inline std::optional<std::vector<uint8_t>> replace_text_paint(
    std::span<const uint8_t> data, const Rotation& before, const Rotation& after,
    std::span<const uint32_t> old_colors, std::span<const uint32_t> new_colors) {
    if (data.size() < 12) return std::nullopt;
    size_t offset = 12;
    std::array<std::string_view,6> fields;
    for (auto& field : fields) {
        if (offset+2 > data.size()) return std::nullopt;
        auto length = load_value<uint16_t>(data.data(),offset); offset += 2;
        if (offset+length > data.size()) return std::nullopt;
        field = std::string_view(reinterpret_cast<const char*>(data.data()+offset),length); offset += length;
    }
    if (fields[0] != rotation_text(before)) return std::nullopt;
    auto base = parse_color(fields[1]);
    if (!base || !parse_color(fields[2]) || !parse_color(fields[3]) || !parse_color(fields[4])) return std::nullopt;
    auto surface = fields[5];
    auto comma = surface.find(',');
    const bool expanded = comma != std::string_view::npos;
    auto count_text = surface.substr(0,comma);
    unsigned count = 0;
    auto parsed = std::from_chars(count_text.data(),count_text.data()+count_text.size(),count);
    if (parsed.ec != std::errc{} || parsed.ptr != count_text.data()+count_text.size() || count != old_colors.size()) return std::nullopt;
    for (size_t i = 0; i < old_colors.size(); ++i) {
        auto color = base;
        if (comma != std::string_view::npos) {
            surface.remove_prefix(comma+1); comma = surface.find(',');
            color = parse_color(surface.substr(0,comma));
            if (i+1 < old_colors.size() && comma == std::string_view::npos) return std::nullopt;
        }
        if (!color || *color != old_colors[i]) return std::nullopt;
    }
    if (expanded && comma != std::string_view::npos) return std::nullopt;
    std::string painted = std::to_string(new_colors.size());
    for (auto color : new_colors) { painted += ','; painted += color == 0xffffffffu ? "x" : color_text(color); }
    if (painted.size() > 8192) return std::nullopt;
    std::vector<uint8_t> result(data.begin(),data.begin()+12);
    append_native_string(result,rotation_text(after));
    for (size_t i = 1; i < 5; ++i) append_native_string(result,fields[i]);
    append_native_string(result,painted);
    result.insert(result.end(),data.begin()+offset,data.end());
    return result;
}
inline std::optional<std::vector<uint8_t>> replace_serialized_paint(
    std::span<const uint8_t> data, const Rotation& before, const Rotation& after,
    std::span<const uint32_t> old_colors, std::span<const uint32_t> new_colors) {
    constexpr size_t colors_offset = 64, array_offset = 66;
    if (data.size() < array_offset + old_colors.size() * 4 || new_colors.size() > 65535 ||
        std::memcmp(data.data(), before.data(), 36) != 0 ||
        load_value<uint16_t>(data.data(), colors_offset) != old_colors.size() ||
        (!old_colors.empty() && std::memcmp(data.data() + array_offset, old_colors.data(), old_colors.size_bytes()) != 0))
        return replace_text_paint(data,before,after,old_colors,new_colors);
    std::vector<uint8_t> result(data.begin(), data.begin() + array_offset);
    std::memcpy(result.data(), after.data(), 36);
    store_value<uint16_t>(result.data(), colors_offset, uint16_t(new_colors.size()));
    auto* bytes = reinterpret_cast<const uint8_t*>(new_colors.data());
    if (!new_colors.empty()) result.insert(result.end(), bytes, bytes + new_colors.size_bytes());
    result.insert(result.end(), data.begin() + array_offset + old_colors.size_bytes(), data.end());
    return result;
}
}

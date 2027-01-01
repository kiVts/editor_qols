#pragma once
// The custom colours after the game's own 35: one long list, whatever the number of colours per page, and its file. Kept
// apart from the game hooks so it can be tested.
//
// The file is text: a first line that names the format, then one line per colour that isn't the default, "<place>
// RRGGBB". Places count from 0 through the game's own colours too, so the first of ours is 35.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace color_pages {

constexpr uint32_t kDefault = 0xff3b3d3e;  // the game's empty custom colour (ABGR: red in the lowest byte)
constexpr int kGameColors = 35;            // what the game keeps itself, in save.xml
constexpr int kMaxPerPage = 107, kMaxPages = 20;
constexpr int kMaxColors = kMaxPerPage * kMaxPages;
constexpr std::string_view kFileHead = "swml custom colours 1";

class ColorList {
public:
    // `place` counts from 0 with the game's own colours; one of theirs, or one past the end, is never stored here.
    uint32_t at(int place) const {
        const int i = place - kGameColors;
        return i >= 0 && i < int(colors_.size()) ? colors_[size_t(i)] : kDefault;
    }
    bool set(int place, uint32_t color) {
        if (place < kGameColors || place >= kMaxColors) return false;
        const size_t i = size_t(place - kGameColors);
        if (i >= colors_.size()) colors_.resize(i + 1, kDefault);
        colors_[i] = color | 0xff000000u;
        return true;
    }
    int stored() const {
        int n = 0;
        for (uint32_t c : colors_) n += c != kDefault;
        return n;
    }

    std::string text() const {
        static const char* hex = "0123456789ABCDEF";
        std::string out(kFileHead);
        out += '\n';
        for (size_t i = 0; i < colors_.size(); ++i) {
            const uint32_t c = colors_[i];
            if (c == kDefault) continue;
            out += std::to_string(i + kGameColors);
            out += ' ';
            for (int byte : {0, 8, 16}) { // red, green, blue
                out += hex[c >> (byte + 4) & 15];
                out += hex[c >> byte & 15];
            }
            out += '\n';
        }
        return out;
    }
    // Nothing for a file that isn't exactly as text() writes it (a player's own line ends are fine).
    static std::optional<ColorList> parse(std::string_view text) {
        ColorList list;
        bool head = false;
        while (!text.empty()) {
            const size_t end = text.find('\n');
            std::string_view line = text.substr(0, end);
            text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
            if (!head) {
                if (line != kFileHead) return std::nullopt;
                head = true;
                continue;
            }
            if (line.empty()) continue;
            const size_t space = line.find(' ');
            if (space == 0 || space > 5 || line.size() != space + 7) return std::nullopt;
            int place = 0;
            for (char c : line.substr(0, space)) {
                if (c < '0' || c > '9') return std::nullopt;
                place = place * 10 + (c - '0');
            }
            uint32_t rgb = 0;
            for (char c : line.substr(space + 1)) {
                const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                if (d < 0) return std::nullopt;
                rgb = rgb << 4 | uint32_t(d);
            }
            const uint32_t color = 0xff000000u | (rgb & 0xff) << 16 | (rgb & 0xff00) | rgb >> 16;
            if (!list.set(place, color)) return std::nullopt;
        }
        if (!head) return std::nullopt;
        return list;
    }

private:
    std::vector<uint32_t> colors_; // colors_[0] is place 35
};

} // namespace color_pages

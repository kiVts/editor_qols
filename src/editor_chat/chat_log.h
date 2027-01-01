#pragma once
// Editor Chat's message list and what the panel shows, kept apart from the game hooks so they can be tested.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>

namespace editor_chat {

constexpr size_t kKeep = 50;          // lines kept for the panel
constexpr size_t kMaxField = 512;     // bytes kept of a name
constexpr size_t kMaxText = 4096;     // and of a message (a server's list of commands is long)

// Cut to `most` bytes, never inside a UTF-8 character.
inline std::string_view cut(std::string_view text, size_t most) {
    if (text.size() <= most) return text;
    size_t n = most;
    while (n && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
    return text.substr(0, n);
}
// Printable bytes only: control characters become spaces. A message (`lines`) keeps its line breaks, which the game's chat
// box shows (servers write their answers in several lines), but for those at its end.
inline std::string clean(std::string_view text, bool lines = false) {
    std::string out;
    const std::string_view kept = cut(text, lines ? kMaxText : kMaxField);
    out.reserve(kept.size());
    for (size_t i = 0; i < kept.size(); ++i) {
        const auto b = static_cast<unsigned char>(kept[i]);
        if (lines && b == '\r' && i + 1 < kept.size() && kept[i + 1] == '\n') continue; // "\r\n" is one break
        if (lines && (b == '\n' || b == '\r')) out += '\n';
        else out += b < 0x20 || b == 0x7f ? ' ' : kept[i];
    }
    while (lines && !out.empty() && out.back() == '\n') out.pop_back();
    return out;
}
// Nothing but spaces: the game doesn't send those either.
inline bool blank(std::string_view text) { return text.find_first_not_of(' ') == std::string_view::npos; }

struct Line {
    std::string name, text;
    uint64_t at_ms = 0;
};

class Log {
public:
    void push(std::string_view name, std::string_view text, uint64_t now_ms) {
        lines_.push_back({clean(name), clean(text, true), now_ms});
        while (lines_.size() > kKeep) lines_.pop_front();
        ++version_;
        ++total_;
    }
    void clear() {
        if (lines_.empty()) return;
        lines_.clear();
        ++version_;
    }
    size_t size() const { return lines_.size(); }
    // Lines pushed so far (never goes back, not even on clear): the editor's chat box has been given lines up to a
    // count, and takes the ones after it (those still kept) with since().
    uint64_t total() const { return total_; }
    template <class F> void since(uint64_t given, F f) const {
        const uint64_t first = total_ - lines_.size(); // the count before the oldest line kept
        for (uint64_t n = given > first ? given : first; n < total_; ++n) f(lines_[size_t(n - first)]);
    }
    // When the newest line came in (0: none).
    uint64_t newest_ms() const { return lines_.empty() ? 0 : lines_.back().at_ms; }
    uint64_t version() const { return version_; }

    // The panel's text: the last `count` lines while typing (`all`), else those of them that came in within
    // `fresh_ms` (0: no time limit). Oldest first, one line each, "name: message" (just the message without a name).
    std::string view(uint64_t now_ms, bool all, size_t count, uint64_t fresh_ms) const {
        std::string out;
        const size_t first = lines_.size() > count ? lines_.size() - count : 0;
        for (size_t i = first; i < lines_.size(); ++i) {
            const Line& l = lines_[i];
            if (!all && fresh_ms && (now_ms < l.at_ms || now_ms - l.at_ms >= fresh_ms)) continue;
            if (!out.empty()) out += '\n';
            if (!l.name.empty()) out += l.name + ": ";
            out += l.text;
        }
        return out;
    }

private:
    std::deque<Line> lines_;
    uint64_t version_ = 0, total_ = 0;
};

// How much of the chat box shows (0 hidden .. 1 solid). A message fades it in, it stays a moment and fades out; another one
// meanwhile only makes it stay a second longer (kMostMs at most), it never fades in anew from nothing. While the
// field has the keyboard it is solid at once, and it stays for `typed_ms` after that before it fades out.
class Fade {
public:
    static constexpr uint64_t kInMs = 500, kStayMs = 1000, kOutMs = 1000, kMostMs = 8000;
    void arrived(uint64_t now_ms) {
        if (now_ms < until_) until_ = std::max(until_, std::min(until_ + kStayMs, now_ms + kMostMs)); // showing: longer
        else until_ = now_ms + uint64_t((1.f - level_) * float(kInMs)) + kStayMs; // what is left of fading in, the stay
    }
    void close() { level_ = 0.f, until_ = 0; } // gone at once, and nothing that came before brings it back
    void open() { level_ = 1.f; } // already on screen (from the normal world): solid, and only fades out from here
    float step(uint64_t now_ms, bool typing, uint64_t typed_ms) {
        const float passed = last_ && now_ms > last_ ? float(now_ms - last_) : 0.f;
        last_ = now_ms;
        if (typing) {
            level_ = 1.f;
            until_ = std::max(until_, now_ms + typed_ms);
        } else {
            level_ += now_ms < until_ ? passed / float(kInMs) : -passed / float(kOutMs);
            level_ = std::clamp(level_, 0.f, 1.f);
        }
        return level_;
    }

private:
    float level_ = 0.f;
    uint64_t until_ = 0, last_ = 0; // solid until; the last step
};

// What Enter sends: the box's text as typed, or nothing when it is empty or only spaces.
inline bool sendable(std::string_view typed) { return !typed.empty() && !blank(typed); }

} // namespace editor_chat

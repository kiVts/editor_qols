#pragma once
#include "part_search/panel_layout.h"

#include <algorithm>

namespace logic_search {
using part_search::Box;

constexpr int kButtons = 4;
constexpr float kCardWidth = 1.f, kToolbar = 0.14f, kMargin = 0.02f;

struct Screen {
    float width = 3.556f, height = 2.f;
    float properties = 0;                   // the properties panel's width, at the left edge; 0: not there
    float trace_left = 0, trace_bottom = 0; // Link trace's panel: its left edge, its lower edge below the top; 0: not there
};

struct CardLayout {
    Box panel, field;          // in the interface, anchor top left
    Box buttons[kButtons];     // in the interface too: a native button passes no clicks to its children
    Box title, count;          // in the panel, anchor top left
    bool operator==(const CardLayout&) const = default;
};

inline CardLayout card_layout(Screen s) {
    using namespace part_search;
    if (!(s.width > 1.f && s.width < 100.f)) s.width = Screen{}.width;
    if (!(s.height > 1.f && s.height < 100.f)) s.height = Screen{}.height;
    const float inner = kCardWidth - 2 * kPad, high = 2 * kPad + kLine + 0.02f + kFieldH + kGap + kButtonH;
    const float left = s.properties + kMargin, right = (s.trace_left > 0 ? s.trace_left : s.width) - kMargin;
    const float lowest = s.height - kToolbar - kMargin - high; // the card's top when it stands on the bottom toolbar
    float x = std::clamp((s.width - kCardWidth) / 2, left, std::max(left, right - kCardWidth)), top = kToolbar + kMargin;
    if (right - left < kCardWidth) {
        if (s.trace_left > 0 && s.trace_bottom + kMargin <= lowest) { // under Link trace
            x = s.width - 0.06f - kCardWidth; // its right edge
            top = s.trace_bottom + kMargin;
        } else {
            x = kMargin;
            top = lowest;
        }
    }
    CardLayout l;
    float y = -kPad;
    l.title = {kPad, y, inner * 0.4f, kLine};
    l.count = {kPad + inner * 0.4f, y, inner * 0.6f, kLine};
    y -= kLine + 0.02f;
    l.field = {x + kPad, -top + y, inner, kFieldH};
    y -= kFieldH + kGap;
    const float w = (inner - (kButtons - 1) * kGap) / kButtons;
    for (int i = 0; i < kButtons; ++i) l.buttons[i] = {x + kPad + float(i) * (w + kGap), -top + y, w, kButtonH};
    l.panel = {x, -top, kCardWidth, high};
    return l;
}

} // namespace logic_search

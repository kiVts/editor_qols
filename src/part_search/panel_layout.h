#pragma once
#include <algorithm>

namespace part_search {

struct Box {
    float x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Box&) const = default;
};

struct Space {
    float height = 2.8f;   // the interface's height (about 2.8 at any resolution)
    float top = 0.14f;     // top toolbar
    float bottom = 0.14f;  // bottom toolbar
    float margin = 0.02f;  // kept clear of either toolbar
    float right = -0.26f;  // the panel's right edge, from the interface's right edge (left of the column)
};

enum class Style { card, bar, stack };

// The X-ray modes offered: Highlight and Hide blocks (Only matches was dropped after the first in-game test: it read
// as Highlight without the ghosted rest).
constexpr int kModes = 2;

struct PanelLayout {
    Box panel;              // in the interface, anchor top right
    Box title, count;       // in the panel, anchor top left (count: the match count, or a hint while the field is
                            // empty; right aligned text)
    Box field;              // in the interface, anchor top right: the edit box
    Box modes[kModes];      // in the panel, anchor top left
    bool modes_shown = false;
    float bottom() const { return panel.y - panel.h; } // the panel's bottom, from the interface's top
    bool operator==(const PanelLayout&) const = default;
};

constexpr float kPad = 0.03f, kLine = 0.048f, kFieldH = 0.075f, kButtonH = 0.085f, kGap = 0.02f;

// The interface's interior below the top toolbar must hold the panel; with no room for the X-ray row it is left out.
inline PanelLayout layout(Style style, const Space& s, bool modes) {
    PanelLayout l;
    const float width = style == Style::bar ? 2.3f : style == Style::stack ? 0.66f : 0.96f;
    const float inner = width - 2 * kPad;
    const float room = s.height - s.top - s.bottom - 2 * s.margin;
    auto build = [&](bool with_modes) {
        l = PanelLayout{};
        l.modes_shown = with_modes;
        float y = -kPad; // next row's top, in the panel
        if (style == Style::bar) {
            const float field_w = 0.86f, count_w = 0.5f, mode_w = (inner - field_w - count_w - kModes * kGap) / kModes;
            const float row = std::max(kFieldH, kButtonH);
            l.title = {kPad, y, 0, 0}; // no title: the field's hint says what it is
            l.count = {kPad + field_w + kGap, y - (row - kLine) / 2, count_w, kLine};
            for (int i = 0; i < kModes; ++i)
                l.modes[i] = {kPad + field_w + count_w + 2 * kGap + float(i) * (mode_w + kGap), y, mode_w, kButtonH};
            l.panel.h = row + 2 * kPad;
            l.field = {0, 0, field_w, kFieldH};
            l.field.y = -(row - kFieldH) / 2 - kPad;
            l.field.x = -(width - kPad - field_w);
            if (!with_modes) l.panel.h = row + 2 * kPad;
        } else {
            l.title = {kPad, y, inner * 0.45f, kLine};
            l.count = {kPad + inner * 0.45f, y, inner * 0.55f, kLine};
            y -= kLine + 0.02f;
            l.field = {-kPad, y, inner, kFieldH};
            y -= kFieldH;
            if (with_modes) {
                y -= kGap;
                if (style == Style::card) {
                    const float mode_w = (inner - (kModes - 1) * kGap) / kModes;
                    for (int i = 0; i < kModes; ++i) l.modes[i] = {kPad + float(i) * (mode_w + kGap), y, mode_w, kButtonH};
                    y -= kButtonH;
                } else {
                    for (int i = 0; i < kModes; ++i) {
                        l.modes[i] = {kPad, y, inner, kButtonH};
                        y -= kButtonH + (i < kModes - 1 ? kGap / 2 : 0);
                    }
                }
            }
            l.panel.h = -y + kPad;
        }
        l.panel.w = width;
        l.panel.x = s.right;
        l.panel.y = -(s.top + s.margin);
        // The field is the interface's child: move it with the panel.
        l.field.x += l.panel.x;
        l.field.y += l.panel.y;
    };
    build(modes);
    if (modes && l.panel.h > room) build(false);
    return l;
}

// Where the panel's right edge goes: left of the right-hand column. The settings box is anchored middle right at
// `box_x`; the column is right aligned in it and its rounded background is twice its width, centred on it.
inline float panel_right(float box_x, float column_w) {
    if (!(column_w > 0.02f && column_w < 0.5f) || !(box_x > -1.f && box_x <= 0.5f)) return Space{}.right;
    return std::clamp(box_x - 1.5f * column_w - 0.03f, -1.2f, -0.1f);
}

} // namespace part_search

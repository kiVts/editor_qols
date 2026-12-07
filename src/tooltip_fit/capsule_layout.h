#pragma once
#include <cmath>

namespace tooltip_fit {
struct Rect {
    float x = 0, y = 0, width = 0, height = 0;
};
struct Capsule {
    Rect panel, background, content, pointer;
    bool has_pointer = false;
};
// content_height: the content's new height. False when the bounds aren't a layout this knows.
inline bool relayout(Capsule& c, float content_height)
{
    constexpr float kPad = 0.0255f, kMin = 0.085f, kTail = 0.04f, kEps = 0.002f;
    const float old_h = c.content.height, old_H = c.background.height;
    if (!(content_height > 0) || !(old_H > 0) || !std::isfinite(content_height)) return false;
    // Above / below the button (modes 0, 1): the panel is the background plus the pointer's 0.04.
    // Left / right of it (modes 2, 3): the panel is the background's height.
    const float extra = c.panel.height - old_H;
    const bool vertical = std::abs(extra - kTail) < kEps;
    if (!vertical && std::abs(extra) >= kEps) return false;
    const float H = std::fmax(content_height + kPad, kMin), dH = H - old_H;
    // Content centred in the background with a mode-dependent offset: keep the offset.
    const float offset = c.content.y - (old_h * 0.5f - old_H * 0.5f);
    c.content.y = content_height * 0.5f - H * 0.5f + offset;
    c.content.height = content_height;
    c.background.height = H;
    c.panel.height = H + (vertical ? kTail : 0.f);
    if (vertical) {
        // Mode 0 (background at -0.01275) anchors the panel by its far edge: it moves with the height.
        if (std::abs(c.background.y + 0.01275f) < kEps) c.panel.y += dH;
    } else {
        c.panel.y += dH * 0.5f;
        if (c.has_pointer) c.pointer.y -= dH * 0.5f;
    }
    return true;
}
} // namespace tooltip_fit

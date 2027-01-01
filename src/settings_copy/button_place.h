#pragma once
// Where the Copy and Paste buttons go: at the left end of the top toolbar; on a narrow screen (4:3), where its centred icons
// reach that far, under the toolbar beside the properties panel, which is always open while the buttons show.
namespace esc {
constexpr float kToolbarHalf = 1.22f;   // from the toolbar's middle to its first icon's left edge (Close, 1.18), with a little room
constexpr float kToolbarHeight = 0.14f, kPairWidth = 0.30f, kPairGap = 0.16f; // two buttons of 0.14; from one to the next
constexpr float kPropertiesWidth = 0.84f; // as drawn

struct ButtonPlace { float copy_x, paste_x, y; };
inline ButtonPlace button_place(float toolbar_width, float x, float y) {
    const bool known = toolbar_width > 1.f && toolbar_width < 20.f;
    if (!known || x + kPairWidth <= toolbar_width * 0.5f - kToolbarHalf) return {x, x + kPairGap, y};
    return {kPropertiesWidth + 0.03f, kPropertiesWidth + 0.03f + kPairGap, -(kToolbarHeight + 0.02f)};
}
} // namespace esc

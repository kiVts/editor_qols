#include "search_state.h"
#include "../xray/xray.h"

#include "log.h"
#include "sdk_v3.hpp"

#include <string>

namespace part_search {
namespace {
constexpr uint32_t kBackground = 0xeb141616;  // the game's chat panel colour (as Editor Chat)
constexpr uint32_t kButton = 0xff27292a, kHover = 0xffb49140, kPressed = 0xff5678c0; // the SDK's button colours
constexpr uint32_t kSelected = 0xff8f7434;    // the hover blue, darker: the mode that is on
constexpr uint32_t kText = 0xffe6e6e6, kHint = 0xff8a8a8a;
constexpr const char* kTitle = "SEARCH";
constexpr const char* kModeNames[kModes] = {"Highlight", "Hide blocks"};
constexpr const char* kHintText = "Name, type or logic label";

struct Panel {
    swml_ui_handle root = 0, background = 0, title = 0, count = 0, modes[2][kModes] = {}; // [lit]
    uint64_t revision = ~0ull;   // the state last shown
} pnl;

swml_ui_rect rect(const Box& b, uint32_t anchor) { return {b.x, b.y, b.w, b.h, anchor}; }
// A mode button, laid out in the panel (top left), placed in the interface (top right, as the panel itself).
swml_ui_rect mode_rect(const PanelLayout& l, int i) {
    const Box& m = l.modes[i];
    return {l.panel.x - l.panel.w + m.x + m.w, l.panel.y + m.y, m.w, m.h, SWML_UI_TOP_RIGHT};
}

void make_modes(const UiState& s) {
    for (int n = 0; n < 2 * kModes; ++n) {
        const int lit = n / kModes, i = n % kModes;
        auto d = swml3::ui::description(SWML_UI_BUTTON, mode_rect(s.layout, i), kModeNames[i]);
        d.background = lit ? kSelected : kButton;
        d.hover = kHover;
        d.pressed = kPressed;
        d.foreground = kText;
        d.font_size = 1.f;
        d.visible = 0;
        if (swml3::ui::create(pnl.root, d, pnl.modes[lit][i]) != SWML_OK) pnl.modes[lit][i] = 0;
    }
}

void mount(swml_ui_handle root) {
    pnl = Panel{.root = root};
    const UiState& s = ui_state();
    auto bg = swml3::ui::description(SWML_UI_BUTTON, rect(s.layout.panel, SWML_UI_TOP_RIGHT));
    bg.background = bg.hover = bg.pressed = kBackground;
    bg.visible = 0;
    if (swml3::ui::create(root, bg, pnl.background) != SWML_OK) { pnl = Panel{}; return; }
    auto title = swml3::ui::description(SWML_UI_LABEL, rect(s.layout.title, SWML_UI_TOP_LEFT), kTitle);
    title.foreground = kText;
    title.font_size = 1.f;
    title.text_align = SWML_UI_MIDDLE_LEFT;
    if (s.layout.title.w <= 0 || swml3::ui::create(pnl.background, title, pnl.title) != SWML_OK) pnl.title = 0;
    auto count = swml3::ui::description(SWML_UI_LABEL, rect(s.layout.count, SWML_UI_TOP_LEFT), kHintText);
    count.foreground = kHint;
    count.font_size = 1.f;
    count.text_align = SWML_UI_MIDDLE_RIGHT;
    if (swml3::ui::create(pnl.background, count, pnl.count) != SWML_OK) pnl.count = 0;
    make_modes(s);
    ui_state().panel_ready = true;
}

void refresh() {
    const UiState& s = ui_state();
    if (!pnl.background || s.revision == pnl.revision) return;
    pnl.revision = s.revision;
    swml3::ui::rect(pnl.background, rect(s.layout.panel, SWML_UI_TOP_RIGHT));
    if (pnl.title) swml3::ui::rect(pnl.title, rect(s.layout.title, SWML_UI_TOP_LEFT));
    if (pnl.count) {
        swml3::ui::rect(pnl.count, rect(s.layout.count, SWML_UI_TOP_LEFT));
        const bool hint = s.empty || s.summary.empty();
        swml3::ui::text(pnl.count, hint ? kHintText : s.summary.c_str());
    }
    const bool offered = s.open && s.editor && !s.covered && s.xray && s.layout.modes_shown;
    for (int lit = 0; lit < 2; ++lit)
        for (int i = 0; i < kModes; ++i)
            if (const auto m = pnl.modes[lit][i]) {
                swml3::ui::rect(m, mode_rect(s.layout, i));
                swml3::ui::visible(m, offered && (s.mode == i + int(xray::Mode::highlight)) == (lit != 0));
            }
    swml3::ui::visible(pnl.background, s.open && s.editor && !s.covered);
}

void panel_event(const swml_ui_event* event, void*) {
    if (event->kind == SWML_UI_MOUNT) {
        mount(event->root);
    } else if (event->kind == SWML_UI_UNMOUNT) {
        if (event->root == pnl.root) pnl = Panel{};
        interface_gone();
    } else if (event->root == pnl.root && event->kind == SWML_UI_CLICK) {
        for (int i = 0; i < kModes; ++i)
            if (event->element && (event->element == pnl.modes[0][i] || event->element == pnl.modes[1][i])) {
                swlog("part search: \"%s\" pressed", kModeNames[i]); // in-game diagnosis: the click arrived
                set_mode(i + int(xray::Mode::highlight));
            }
        refresh();
    } else if (event->root == pnl.root && event->kind == SWML_UI_UPDATE) {
        refresh();
    }
}
} // namespace

bool panel_install() {
    const auto* v3 = swml3::api();
    const uint64_t need = SWML_V3_CAP_UI_APPLICATION_CONTEXT | SWML_V3_CAP_UI_BUTTON_RESIZE;
    if (!v3 || (v3->capabilities() & need) != need) return false;
    swml_handle watch = 0;
    return swml3::ui::watch("c_ui_vehicle_editor_interface", &panel_event, nullptr, watch) == SWML_OK;
}
} // namespace part_search

// Logic search's card: SDK widgets on the microcontroller editor's interface around the search field (the game's edit box, made by
// logic_search.cpp after these widgets so that it is drawn over the card and gets the clicks there). Looks like Part Search's
// panel: same colours, field and buttons. Each type button is there twice, plain and lit (the type that is on), and one of the two
// shows. They are never made again on a click: a click is reported when the mouse button goes down, and with the pressed button
// gone the game takes the release for its own and selects the block under the card.
#include "card_state.h"

#include "log.h"
#include "sdk_v3.hpp"

namespace logic_search {
namespace {
constexpr uint32_t kBackground = 0xeb141616;  // the game's chat panel colour (as Part Search)
constexpr uint32_t kButton = 0xff27292a, kHover = 0xffb49140, kPressed = 0xff5678c0; // the SDK's button colours
constexpr uint32_t kSelected = 0xff8f7434;    // the hover blue, darker: the type that is on
constexpr uint32_t kText = 0xffe6e6e6, kHint = 0xff8a8a8a;
constexpr const char* kNames[kButtons] = {"All", "Number", "Bool", "Composite"}; // in Filter's order
constexpr const char* kHintText = "Name, label, value or script";

struct Card {
    swml_ui_handle root = 0, background = 0, title = 0, count = 0, buttons[2][kButtons] = {}; // [lit]
    uint64_t revision = ~0ull;
} made;

swml_ui_rect rect(const Box& b) { return {b.x, b.y, b.w, b.h, SWML_UI_TOP_LEFT}; }

swml_ui_handle button(const Box& place, const char* text, bool lit) {
    auto d = swml3::ui::description(SWML_UI_BUTTON, rect(place), text);
    d.background = lit ? kSelected : kButton;
    d.hover = kHover;
    d.pressed = kPressed;
    d.foreground = kText;
    d.font_size = 1.f;
    d.visible = 0;
    swml_ui_handle handle = 0;
    return swml3::ui::create(made.root, d, handle) == SWML_OK ? handle : 0;
}
void make_buttons(const CardState& s) {
    for (int lit = 0; lit < 2; ++lit)
        for (int i = 0; i < kButtons; ++i) made.buttons[lit][i] = button(s.layout.buttons[i], kNames[i], lit != 0);
}
swml_ui_handle label(const Box& place, const char* text, uint32_t colour, uint32_t align) {
    auto d = swml3::ui::description(SWML_UI_LABEL, rect(place), text);
    d.foreground = colour;
    d.font_size = 1.f;
    d.text_align = align;
    swml_ui_handle handle = 0;
    return swml3::ui::create(made.background, d, handle) == SWML_OK ? handle : 0;
}

void mount(swml_ui_handle root) {
    made = Card{};
    made.root = root;
    CardState& s = card();
    auto bg = swml3::ui::description(SWML_UI_BUTTON, rect(s.layout.panel));
    bg.background = bg.hover = bg.pressed = kBackground;
    bg.visible = 0;
    if (swml3::ui::create(root, bg, made.background) != SWML_OK) { made = Card{}; return; }
    made.title = label(s.layout.title, "SEARCH", kText, SWML_UI_MIDDLE_LEFT);
    made.count = label(s.layout.count, kHintText, kHint, SWML_UI_MIDDLE_RIGHT);
    make_buttons(s);
    s.ready = true;
}

void refresh() {
    const CardState& s = card();
    if (!made.background || s.revision == made.revision) return;
    made.revision = s.revision;
    const bool shown = s.open && s.front;
    swml3::ui::rect(made.background, rect(s.layout.panel));
    if (made.title) swml3::ui::rect(made.title, rect(s.layout.title));
    if (made.count) {
        swml3::ui::rect(made.count, rect(s.layout.count));
        swml3::ui::text(made.count, s.count.empty() ? kHintText : s.count.c_str());
    }
    for (int lit = 0; lit < 2; ++lit)
        for (int i = 0; i < kButtons; ++i)
            if (const auto b = made.buttons[lit][i]) {
                swml3::ui::rect(b, rect(s.layout.buttons[i]));
                swml3::ui::visible(b, shown && (int(s.filter) == i) == (lit != 0));
            }
    swml3::ui::visible(made.background, shown);
}

void event_hook(const swml_ui_event* event, void*) {
    if (event->kind == SWML_UI_MOUNT) {
        mount(event->root);
        return;
    }
    if (event->kind == SWML_UI_UNMOUNT) {
        if (event->root == made.root) made = Card{};
        interface_gone();
        return;
    }
    if (event->root != made.root) return;
    if (event->kind == SWML_UI_CLICK && event->element) {
        for (int i = 0; i < kButtons; ++i)
            if (event->element == made.buttons[0][i] || event->element == made.buttons[1][i]) set_filter(Filter(i));
    }
    if (event->kind == SWML_UI_CLICK || event->kind == SWML_UI_UPDATE) refresh();
}
} // namespace

namespace {
// The Escape menu is its own screen over the editor and is updated all the time; its dark background shows while it is open.
void pause_hook(const swml_ui_event* event, void*) {
    static swml_ui_handle background = 0;
    bool open = false;
    if (event->kind != SWML_UI_UNMOUNT) {
        if (event->kind == SWML_UI_MOUNT || !background)
            swml3::ui::find(event->root, "c_ui_element_background", background);
        swml_ui_info info{sizeof(info)};
        open = background && swml3::api()->ui_inspect(swml_self(), background, &info) == SWML_OK && info.visible;
    } else {
        background = 0;
    }
    if (open != card().paused) { card().paused = open; ++card().revision; }
}
} // namespace

bool card_install() {
    const auto* v3 = swml3::api();
    const uint64_t need = SWML_V3_CAP_UI_APPLICATION_CONTEXT | SWML_V3_CAP_UI_BUTTON_RESIZE;
    if (!v3 || (v3->capabilities() & need) != need) return false;
    swml_handle pause = 0, watch = 0;
    swml3::ui::watch("c_ui_pause_menu_interface", &pause_hook, nullptr, pause); // without it the card is only dimmed
    return swml3::ui::watch("c_ui_microprocessor_editor_interface", &event_hook, nullptr, watch) == SWML_OK;
}
} // namespace logic_search

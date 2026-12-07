#include "tooltip_fit.h"
#include "capsule_layout.h"
#include "log.h"
#include "sdk_v3.hpp"
#include <cmath>
#include <vector>

namespace tooltip_fit {
namespace {
std::vector<Rule> g_rules;
bool g_started = false;

bool inspect(swml_ui_handle h, swml_ui_info& info)
{
    info = swml_ui_info{sizeof(swml_ui_info)};
    return swml3::api()->ui_inspect(swml_self(), h, &info) == SWML_OK;
}
void place(swml_ui_handle h, swml_ui_rect now, const Rect& want)
{
    auto differs = [](float a, float b) { return std::abs(a - b) > 1e-6f; };
    if (!differs(now.x, want.x) && !differs(now.y, want.y) && !differs(now.width, want.width) && !differs(now.height, want.height)) return;
    now.x = want.x, now.y = want.y, now.width = want.width, now.height = want.height;
    swml3::ui::rect(h, now);
}
bool text_of(swml_ui_handle label, std::string& out)
{
    char value[2048];
    uint32_t needed = 0;
    if (swml3::api()->ui_get_text(swml_self(), label, value, sizeof value, &needed) != SWML_OK) return false;
    out = value;
    return true;
}

void capsule(const swml_ui_event* event, void*)
{
    if (event->kind != SWML_UI_MOUNT && event->kind != SWML_UI_UPDATE) return;
    auto* api = swml3::api();
    if (!api) return;
    // The tool tooltip's labels: its title first, then its body.
    swml_ui_handle content = 0, title = 0, body = 0;
    if (swml3::ui::find(event->root, "c_ui_vehicle_editor_basic_tool_tooltip", content) != SWML_OK) return;
    if (swml3::ui::find(content, "c_ui_element_text", title, 0) != SWML_OK ||
        swml3::ui::find(content, "c_ui_element_text", body, 1) != SWML_OK) return;
    std::string title_now, body_now;
    if (!text_of(title, title_now) || !text_of(body, body_now)) return;
    std::string new_title = title_now, new_body = body_now;
    bool taken = false;
    for (Rule rule : g_rules)
        if ((taken = rule(title_now, body_now, new_title, new_body))) break;
    if (!taken) return;
    // The capsule's own children: its rounded background, its pointer and the tooltip.
    swml_ui_handle background = 0, children[8] = {};
    uint32_t count = 0;
    if (swml3::ui::find(event->root, "c_ui_element_rounded_rectangle", background) != SWML_OK) return;
    if (api->ui_children(swml_self(), event->root, children, 8, &count) != SWML_OK) return;
    swml_ui_handle pointer = 0;
    for (uint32_t i = 0; i < count; i++)
        if (children[i] != background && children[i] != content) pointer = pointer ? swml_ui_handle(-1) : children[i];
    swml_ui_info panel_info{}, background_info{}, content_info{}, pointer_info{};
    if (!inspect(event->root, panel_info) || !inspect(background, background_info) || !inspect(content, content_info)) return;
    const bool has_pointer = pointer && pointer != swml_ui_handle(-1) && inspect(pointer, pointer_info);
    if (new_title != title_now) swml3::ui::text(title, new_title.c_str());
    // Refit every update, even when the text already matches: the game can reset the tooltip's bounds.
    if (swml3::ui::text_in_panel(content, body, new_body.c_str(), .0425f) != SWML_OK) return;
    swml_ui_info fitted;
    if (!inspect(content, fitted)) return;
    auto rect = [](const swml_ui_rect& r) { return Rect{r.x, r.y, r.width, r.height}; };
    Capsule c;
    c.panel = rect(panel_info.rect), c.background = rect(background_info.rect), c.content = rect(content_info.rect);
    c.has_pointer = has_pointer;
    if (has_pointer) c.pointer = rect(pointer_info.rect);
    if (!relayout(c, fitted.rect.height)) {
        static bool reported = false;
        if (!reported) reported = true, swlog("tooltip fit: a tooltip panel has a layout this doesn't know; left as it is");
        return;
    }
    place(event->root, panel_info.rect, c.panel);
    place(background, background_info.rect, c.background);
    place(content, fitted.rect, c.content);
    if (has_pointer) place(pointer, pointer_info.rect, c.pointer);
}
} // namespace

void add(Rule rule)
{
    if (rule) g_rules.push_back(rule);
}

bool start()
{
    if (g_started) return true;
    if (g_rules.empty()) return false;
    auto* api = swml3::api();
    const uint64_t caps = api ? api->capabilities() : 0;
    swml_handle watch = 0;
    g_started = (caps & SWML_V3_CAP_UI_APPLICATION_CONTEXT) && (caps & SWML_V3_CAP_UI_ROUNDED_RESIZE) &&
                swml3::ui::watch("c_ui_element_capsule_tooltip", &capsule, nullptr, watch) == SWML_OK;
    swlog("tooltip fit: %s (%zu tooltips with new text)", g_started ? "on" : "unavailable: needs a newer SWML", g_rules.size());
    return g_started;
}
} // namespace tooltip_fit

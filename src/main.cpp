#include "sdk_v4.hpp"
#include "qol_status.h"
#include "pipes/native_adapter.h"
#include "settings_copy/native.h"
#include "spawn_info/spawn_info.h"
#include "build_time/build_time.h"
#include "logic_focus/logic_focus.h"
#include "hex_color/hex_color.h"
#include "autosave_thumb/autosave_thumb.h"
#include "save_folders/save_folders.h"
#include "centre_of_lift/centre_of_lift.h"
#include "build_area/build_area.h"
#include "tooltip_fit/tooltip_fit.h"
#include "text_fields/text_fields.h"
#include "editor_chat/editor_chat.h"
#include "xray/xray.h"
#include "part_search/part_search.h"
#include "part_search/results.h"
#include "view_box/view_box.h"
#include "logic_focus/search_hook.h"
#include "link_tracer/link_tracer.h"
#include "logic_search/logic_search.h"
#include "hotbars/hotbars.h"
#include "color_pages/color_pages.h"
#include "keys/editor_keys.h"
#include <cmath>
#include <string>

namespace {
// Accepts bool, number or string values (swml4::boolean misread a bool override once).
bool setting_on(const char* id, bool fallback) {
    std::string json;
    if (swml4::get(id, json) != SWML_OK) return fallback;
    try {
        auto v = swml_json::parse(json);
        if (v.is_bool()) return v.boolean();
        if (v.is_number()) return v.number() != 0;
        if (v.is_string()) return v.string() == "1" || v.string() == "true";
    } catch (...) {}
    return fallback;
}
double setting_number(const char* id, double fallback) {
    std::string json;
    if (swml4::get(id, json) != SWML_OK) return fallback;
    try {
        auto v = swml_json::parse(json);
        if (v.is_number() && std::isfinite(v.number())) return v.number();
        if (v.is_string()) return std::stod(v.string());
    } catch (...) {}
    return fallback;
}
std::string setting_string(const char* id, const char* fallback) {
    std::string json;
    if (swml4::get(id, json) != SWML_OK) return fallback;
    try {
        auto v = swml_json::parse(json);
        if (v.is_string()) return v.string();
    } catch (...) {}
    return fallback;
}
int setting_int(const char* id, int fallback) {
    std::string json;
    if (swml4::get(id, json) != SWML_OK) return fallback;
    try {
        auto v = swml_json::parse(json);
        if (v.is_number() && std::isfinite(v.number())) return int(std::lround(v.number()));
        if (v.is_string()) return std::stoi(v.string());
    } catch (...) {}
    return fallback;
}
bool setup() {
    if (!swml4::api()) {
        mod_status("unavailable: Editor QOLs requires SDK 4");
        return false;
    }
    if (setting_on("smart_piping", true)) smart_piping::install_native();
    else qol::status(qol::pipes, "disabled in settings");
    if (setting_on("settings_copy", true)) esc::install();
    else qol::status(qol::settings_copy, "disabled in settings");
    if (setting_on("spawn_info", true)) spawn_info::install();
    else qol::status(qol::spawn_info, "disabled in settings");
    if (setting_on("build_time", true)) build_time::install();
    else qol::status(qol::build_time, "disabled in settings");
    logic_focus::install(logic_focus::settings());
    // Before the hex colour field and Editor Chat: they build the game's edit box, whose constructor this hooks.
    if (setting_on("text_fields", true))
        text_fields::install({setting_number("text_fields_font_scale", .8), setting_number("text_fields_box_height", .21)});
    else qol::status(qol::text_fields, "disabled in settings");
    if (setting_on("hex_color", true)) hex_color::install();
    else qol::status(qol::hex_color, "disabled in settings");
    if (setting_on("fast_autosave", true)) autosave_thumb::install();
    else qol::status(qol::autosave_thumb, "disabled in settings");
    // After Build Time: folder cards use its card hooks (top row, show/hide).
    if (setting_on("save_folders", true)) save_folders::install();
    else qol::status(qol::save_folders, "disabled in settings");
    if (setting_on("centre_of_lift", true))
        centre_of_lift::install();
    else qol::status(qol::centre_of_lift, "disabled in settings");
    if (setting_on("build_outside", true)) build_area::install();
    else qol::status(qol::build_area, "disabled in settings");
    if (setting_on("editor_chat", true))
        editor_chat::install({setting_int("editor_chat_lines", 6), setting_int("editor_chat_typed_seconds", 8),
                              setting_string("chat_key", "T")});
    else qol::status(qol::editor_chat, "disabled in settings");
    // X-ray before Part Search: the search panel offers its modes only when it is available.
    // X-ray serves both Part Search and the View Box; installed before either.
    const bool search_on = setting_on("part_search", true), box_on = setting_on("view_box", true);
    if (search_on || box_on) {
        xray::install();
        if (xray::available()) logic_focus::set_hidden(xray::hidden); // the logic view leaves hidden parts out too
    } else {
        qol::status(qol::xray, "disabled in settings");
    }
    if (search_on) {
        if (part_search::install())
            logic_focus::set_search({part_search::node_matches, part_search::part_matches, part_search::active,
                                     part_search::version});
    } else {
        qol::status(qol::part_search, "disabled in settings");
    }
    if (box_on) view_box::install();
    else qol::status(qol::view_box, "disabled in settings");
    if (setting_on("link_tracer", true)) link_tracer::install();
    else qol::status(qol::link_tracer, "disabled in settings");
    if (setting_on("logic_search", true)) logic_search::install();
    else qol::status(qol::logic_search, "disabled in settings");
    if (setting_on("second_hotbar", true)) hotbars::install();
    else qol::status(qol::hotbars, "disabled in settings");
    if (setting_on("color_pages", true)) color_pages::install();
    else qol::status(qol::color_pages, "disabled in settings");
    if (search_on || setting_on("logic_search", true)) editor_keys::install_search(); // after both searches
    tooltip_fit::start(); // after the features above added their tooltip rules
    // Each feature hooks only after all of its own checks pass, so one failing leaves the other running.
    return true;
}
ModSetup registration{setup};
}

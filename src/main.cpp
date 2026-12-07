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
    logic_focus::Settings logic;
    logic.focus = setting_on("logic_focus", true);
    logic.opacity_percent = setting_int("logic_focus_opacity", 50);
    logic.size_percent = setting_int("logic_node_size", 90);
    logic.hover_size_percent = setting_int("logic_hover_size", 130);
    logic_focus::install(logic);
    if (setting_on("hex_color", true)) hex_color::install();
    else qol::status(qol::hex_color, "disabled in settings");
    if (setting_on("fast_autosave", true)) autosave_thumb::install();
    else qol::status(qol::autosave_thumb, "disabled in settings");
    // After Build Time: folder cards use its card hooks (top row, show/hide).
    if (setting_on("save_folders", true)) save_folders::install();
    else qol::status(qol::save_folders, "disabled in settings");
    if (setting_on("centre_of_lift", true))
        centre_of_lift::install(setting_int("centre_of_lift_speed", 50), setting_int("centre_of_lift_angle", 5));
    else qol::status(qol::centre_of_lift, "disabled in settings");
    if (setting_on("build_outside", true)) build_area::install();
    else qol::status(qol::build_area, "disabled in settings");
    tooltip_fit::start(); // after the features above added their tooltip rules
    // Each feature hooks only after all of its own checks pass, so one failing leaves the other running.
    return true;
}
ModSetup registration{setup};
}

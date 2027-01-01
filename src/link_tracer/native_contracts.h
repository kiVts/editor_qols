#pragma once
// Editor code Link Tracer relies on. The editor field offsets it needs (the ?? groups at the *At positions) are read
// from this code on the running game; every other byte stays fixed, so a game update that changes the code around
// them switches tracing off instead of reading the wrong field.
namespace lt::editor {
inline constexpr char kEditorPattern[] = "83 B9 ?? ?? 00 00 09 75 ?? 8B 85 B8 03 00 00 89 44 24 20 48 81 C1 ?? ?? 00 00 E8 ?? ?? ?? ??";
inline constexpr unsigned kEditorModeAt = 2, kEditorPanelAt = 22;
inline constexpr char kOpenPattern[] = "4D 8D 86 B8 03 00 00 49 8B 96 ?? ?? 00 00 48 81 C2 48 01 00 00 49 8D 8E ?? ?? 00 00 E8 ?? ?? ?? ??";
inline constexpr unsigned kOpenPartAt = 10, kOpenControllerAt = 24;
inline constexpr char kContextPattern[] = "49 8B 47 70 48 8D 98 ?? ?? ?? ?? 48 8D B8 ?? ?? 00 00";
inline constexpr char kVehiclePattern[] = "49 8B BF ?? ?? 00 00 49 8B 5F 70";
inline constexpr unsigned kVehicleAt = 3;
// The logic panel's controller, relative to the panel.
inline constexpr unsigned kPanelController = 0x118;
}

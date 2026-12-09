#pragma once
namespace build_area::patterns {
struct Pattern { const char* name; const char* bytes; };
inline constexpr Pattern all[] = {
    // Editor: does a part fit on the workbench at a grid position (editor, part, int position[3]); bool. Takes the
    // part's rotated voxel box, adds the vehicle's place on the bench, and needs every side inside
    // +-(size - 2) / 2 of the bench's size in blocks.
    {"fit_component", "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 57 41 56 41 57 48 81 EC B0 00 00 00 F3 0F 10 81 ?? ?? 00 00 48 8B F2 F3 0F 10 1D ?? ?? ?? ?? 4D 8B F0 F3 0F 10 15 ?? ?? ?? ?? F3 0F 5C C3 F3 0F 10 89 ?? ?? 00 00 0F 29 70 D8 F3 0F 5C CB F2 0F 10 B1 ?? ?? 00 00 0F 29 78 C8 F2 0F 10 B9 ?? ?? 00 00 44 0F 29 40 B8 F2 44 0F 10 81 ?? ?? 00 00 44 0F 29 48 A8 F3 0F 59 C2 44 0F 29 50 98 44 0F 29 58 88 48 8B 02 48 8D 54 24 20 44 0F 5A D8 F3 0F 10 81 ?? ?? 00 00 48 8B CE 44 0F 29 64 24 40 44 0F 29 6C 24 30"},
    // Editor: does one voxel of a body fit (editor, {int position[3], body*}); bool. The selection tool's move and
    // paste. One caller keeps r9 across it: hooked behind a register-preserving thunk.
    {"fit_voxel", "48 8B C4 48 81 EC 98 00 00 00 F3 0F 10 1D ?? ?? ?? ?? 0F 57 E4 F3 0F 2A 62 08 F3 0F 10 15 ?? ?? ?? ?? F3 0F 10 81 ?? ?? 00 00 F3 0F 10 89 ?? ?? 00 00 F3 0F 5C C3 0F 10 A9 ?? ?? 00 00 0F 29 70 E8 F3 0F 5C CB 0F 29 78 D8 0F 57 F6 F3 0F 2A 72 04 F3 0F 59 C2 0F 57 FF F3 0F 2A 3A F3 0F 59 CA 44 0F 29 40 C8 44 0F 29 48 B8 44 0F 5A C9 0F 57 C9 44 0F 29 50 A8 44 0F 29 58 98 44 0F 5A D8 44 0F 29 60 88 F3 0F 10 81 ?? ?? 00 00 48 8B 42 10 F3 0F 5C C3 F2 0F 10 1D ?? ?? ?? ?? 48 05 ?? ?? 00 00"},
    // Editor: rebuild the list of the vehicle's parts (editor). Editor enter calls it after copying the workbench size
    // and measuring the vehicle, right before it throws away a vehicle bigger than the workbench.
    {"enter_bounds_done", "40 55 41 56 41 57 48 83 EC 20 4C 8B F9 48 81 C1 ?? ?? 00 00 E8 ?? ?? ?? ?? 41 C7 87 ?? ?? 00 00 00 00 00 00 45 33 F6 4D 8B 87 ?? ?? 00 00 45 39 70 10 0F 86 ?? ?? ?? ??"},
    // Vehicle: its box in metres (vehicle, double out[6]: min x, y, z, max x, y, z); out untouched without bodies.
    {"vehicle_bounds", "4C 8B DC 55 53 41 56 49 8D AB 58 FF FF FF 48 81 EC 90 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 80 00 00 00 83 79 10 00 48 8B DA 4C 8B F1 0F 84 ?? ?? ?? ?? 48 B8 FF FF FF FF FF FF EF 7F"},
    // Editor: draw the workbench outline (editor, draw context, double centre[3], float size[3] in metres).
    {"bench_outline", "4C 8B DC 55 53 57 41 54 41 57 49 8D AB 08 FD FF FF 48 81 EC E0 03 00 00 41 0F 29 73 B8 41 0F 29 7B A8 45 0F 29 43 98 45 0F 29 A3 58 FF FF FF 45 0F 29 AB 48 FF FF FF 45 0F 29 B3 38 FF FF FF 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 20 02 00 00 F3 41 0F 10 01 48 8D 9D 60 01 00 00 F3 44 0F 10 25 ?? ?? ?? ?? 4C 8B E2 F3 41 0F 10 49 08 4C 8B F9 F2 45 0F 10 28 BF 08 00 00 00 F2 41 0F 10 78 08 41 0F 28 F5 F2 45 0F 10 70 10 45 0F 28 C5 F3 41 0F 59 C4"},
    // Editor: move the camera, kept within the workbench (editor, input, scene). Once a frame in the editor.
    {"camera_clamp", "48 8B C4 48 89 58 20 55 56 57 48 8D A8 68 FE FF FF 48 81 EC 80 02 00 00 0F 29 70 D8 0F 29 78 C8 44 0F 29 40 B8 44 0F 29 48 A8 44 0F 29 50 98 44 0F 29 58 88 44 0F 29 A0 78 FF FF FF 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 00 01 00 00 48 8B 81 ?? ?? 00 00 49 8B F0 48 8B FA 48 8B D9 83 38 01 0F 87 ?? ?? ?? ?? 80 B9 ?? ?? 00 00 00 74 0A F3 0F 10 2D ?? ?? ?? ?? EB 08 F3 0F 10 2D ?? ?? ?? ?? 80 B9 ?? ?? 00 00 00 F3 0F 59 2D ?? ?? ?? ?? 74 5C F3 0F 10 91 ?? ?? 00 00 0F 28 C5 F3 0F 59 81 ?? ?? 00 00"},
    {"camera_grid", "49 8B 88 C0 EE 00 00 48 8B 01 FF 90 30 01 00 00 F2 0F 10 05 ?? ?? ?? ?? 48 8B 86 C0 EE 00 00 F2 0F 10 7C 24 50 F2 44 0F 10 44 24 58 F2 44 0F 10 4C 24 60 F3 44 0F 10 90 00 02 00 00 F3 44 0F 10 98 04 02 00 00 F3 44 0F 10 A0 08 02 00 00"},
    {"toggle_button", "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 57 48 81 EC 90 00 00 00 0F 29 70 E8 0F 29 78 D8 41 8B F9 0F 28 F2 0F 28 F9 B9 30 01 00 00 E8 ?? ?? ?? ?? 48 8B D8 48 89 44 24 50 48 8D 44 24 60 48 89 44 24 58 33 ED 48 89 6C 24 60 89 6C 24 6C 48 8B B4 24 C0 00 00 00 8B 56 08 89 54 24 68 FF C2 48 8D 4C 24 60 E8 ?? ?? ?? ?? 44 8B 44 24 68 49 FF C0 48 8B 16 48 8B 4C 24 60 E8 ?? ?? ?? ?? 90 48 8B 84 24 D8 00 00 00 48 89 44 24 40 8B 84 24 D0 00 00 00 89 44 24 38 48 8D 44 24 60 48 89 44 24 30"},
    {"add_child", "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B F1 49 8B F8 8B 49 40 48 8B EA 44 8B 4E 38 41 3B C9 75 1E 43 8D 14 09 B8 20 00 00 00 3B D0 48 8D 4E 30 0F 42 D0 E8 ?? ?? ?? ?? 8B 4E 40 44 8B 4E 38 8B 46 3C FF C1 FF C8 89 4E 40 03 C1 33 D2 41 F7 F1 48 8B 46 30 48 8B CF 48 89 3C D0 48 8B D5 48 8B 07 FF 50 08 48 8B 07 48 8B D6 48 8B CF 48 89 77 20 FF 90 E8 00 00 00 48 8B 5C 24 30 48 8B C7 48 8B 6C 24 38 48 8B 74 24 40 48 83 C4 20 5F C3"},
    {"toggle_release", "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 80 B9 A0 00 00 00 00 49 8B F9 48 8B F2 48 8B D9 0F 84 ?? ?? ?? ?? 80 79 1D 00 74 24 C7 81 A4 00 00 00 01 00 00 00 48 8B 49 50 48 85 C9 74 1B 48 8B 01 45 33 C9 4C 8B C3 FF 90 08 01 00 00 EB 0A C7 81 A4 00 00 00 00 00 00 00 48 8B D6 48 8B CB E8 ?? ?? ?? ?? 83 BB 90 00 00 00 00 0F 84 ?? ?? ?? ?? 80 7B 1D 00 0F 84 ?? ?? ?? ?? 48 8B 83 20 01 00 00 48 8D 8B 00 01 00 00"},
    {"edit_request", "48 8B C4 4C 89 48 20 4C 89 40 18 48 89 50 10 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 38 FF FF FF 48 81 EC 88 01 00 00 0F 29 70 A8 0F 29 78 98 44 0F 29 40 88 44 0F 29 88 78 FF FF FF 44 0F 29 90 68 FF FF FF 49 8B D8 4C 8B E9 45 33 F6 45 8B E6 44 89 74 24 50 48 8B 81 18 05 00 00 48 8B BD 00 01 00 00 48 85 C0 74 51 48 8B 40 28 4C 8B 80 F8 01 00 00 8B 47 10 41 39 80 78 01 00 00 75 3A 4C 89 B1 18 05 00 00 41 8D 4E 08 E8 ?? ?? ?? ?? 48 89 85 00 01 00 00 48 8D 0D ?? ?? ?? ?? 48 89 08 48 8D 0D ?? ?? ?? ??"},
    {"edit_request", "48 8B C4 4C 89 48 20 4C 89 40 18 48 89 50 10 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 88 48 81 EC 78 01 00 00 0F 29 70 A8 0F 29 78 98 44 0F 29 40 88 44 0F 29 88 78 FF FF FF 44 0F 29 90 68 FF FF FF 49 8B F8 4C 8B E9 45 33 F6 45 8B E6 44 89 75 A8 48 8B 81 18 05 00 00 48 8B 9D F0 00 00 00 48 85 C0 74 51 48 8B 40 28 4C 8B 80 50 02 00 00 8B 43 10 41 39 80 78 01 00 00 75 3A 4C 89 B1 18 05 00 00 41 8D 4E 08 E8 ?? ?? ?? ?? 48 89 85 F0 00 00 00 48 8D 0D ?? ?? ?? ?? 48 89 08 48 8D 0D ?? ?? ?? ??"},
    // Vehicle: its box in blocks (vehicle, double out[6]: min x, y, z, max x, y, z). Called by edit_request (its size
    // refusal, nothing else uses the box there) and by the editor.
    {"bounds_blocks", "4C 8B DC 53 57 48 83 EC 68 83 79 10 00 48 8B DA 48 8B F9 0F 84 ?? ?? ?? ?? 48 B8 FF FF FF FF FF FF EF 7F"},
    {"box_update", "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8B CB 48 83 C4 20 5B E9 ?? ?? ?? ??"},
};
// Where the editor fields sit in the patterns above: fit_component reads the size in blocks x / y / z and the
// vehicle's place on the bench x / y / z; fit_voxel reads the same size and place x; enter_bounds_done the vehicle.
inline constexpr int kFitSizeX = 31, kFitSizeY = 146, kFitSizeZ = 65, kFitOffsetX = 107, kFitOffsetY = 81, kFitOffsetZ = 93;
inline constexpr int kVoxelSizeX = 38, kVoxelSizeY = 136, kVoxelSizeZ = 46, kVoxelOffsetX = 57;
inline constexpr int kEnterVehicle = 42;
inline constexpr int kCameraGridAt = 0x42f; // camera_grid's offset in camera_clamp (all six builds)
inline constexpr int kCameraGridScene = 0x1b; // disp32 of mov rax, [rsi + scene's workbench]
inline constexpr int kCameraGridSize = 0x38;  // disp32 of movss xmm10, [rax + size x] (y and z follow at +4, +8)
} // namespace build_area::patterns

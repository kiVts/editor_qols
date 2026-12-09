#include "autosave_thumb.h"
#include "build_time/native_patterns.h"
#include "qol_status.h"

#include "hooks.h"
#include "log.h"
#include "resolve.h"

#include <windows.h>
#include <cstdint>
#include <cstring>

namespace autosave_thumb {
namespace {
using Ptr = uintptr_t;
using Autosave = void (*)(Ptr editor, Ptr app, Ptr state);
Autosave original = nullptr;
int32_t flag_at = 0; // editor + flag_at -> the GRID LINES byte

constexpr const char* kBefore = "48 8B 81 ?? ?? 00 00 45 33 E4 44 38 20 74 ?? 45 33 C0 48 8B 51 08 49 8B 0F E8";
constexpr const char* kAfter = "49 8B 85 ?? ?? 00 00 80 38 00 74 ?? 41 B0 01 49 8B 55 08 49 8B 0F E8";

void hook(Ptr editor, Ptr app, Ptr state)
{
    uint8_t* flag = nullptr;
    if (editor) memcpy(&flag, reinterpret_cast<const void*>(editor + Ptr(flag_at)), sizeof flag);
    if (!flag || !*flag) {
        original(editor, app, state);
        return;
    }
    const uint8_t was = *flag;
    *flag = 0;
    struct Restore {
        uint8_t* f;
        uint8_t v;
        ~Restore() { *f = v; }
    } restore{flag, was};
    original(editor, app, state);
}

bool displacement(Ptr at, int32_t& out)
{
    memcpy(&out, reinterpret_cast<const void*>(at + 3), 4);
    return out > 0 && out < 0x10000;
}
} // namespace

bool install()
{
    Ptr autosave = native_find_pattern(build_time::patterns::autosave_1_15_28);
    if (!autosave) autosave = native_find_pattern(build_time::patterns::autosave);
    const Ptr before = native_find_pattern(kBefore), after = native_find_pattern(kAfter);
    uintptr_t b0 = 0, b1 = 0, a0 = 0, a1 = 0;
    int32_t db = 0, da = 0;
    if (!autosave || !before || !after || !native_function_bounds(before, &b0, &b1) ||
        !native_function_bounds(after, &a0, &a1) || b0 != a0 || !displacement(before, db) || !displacement(after, da) ||
        db != da) {
        swlog("fast autosave: the thumbnail's grid-lines checks weren't found as expected (game updated?), left as it is");
        qol::status(qol::autosave_thumb, "unavailable: the game's editor code differs from the supported version");
        return false;
    }
    flag_at = db;
    if (!hook_address(autosave, reinterpret_cast<void*>(&hook), reinterpret_cast<void**>(&original))) {
        qol::status(qol::autosave_thumb, "unavailable: could not hook the autosave");
        return false;
    }
    swlog("fast autosave: on (grid lines flag at editor +%#x; the autosave thumbnail no longer rebuilds the meshes)", db);
    qol::status(qol::autosave_thumb, "on");
    return true;
}
} // namespace autosave_thumb

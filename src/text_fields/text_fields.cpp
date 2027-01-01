// Text Fields (formerly its own mod): larger multi-line property text boxes below their labels, number and expression
// rows at full width, typing that stays in a focused property box, and a text size for the game's text entry. All of it
// is the SDK's native text-field service (sdk/native_text_fields.h); this part only configures and starts it.
// On Stormworks v1.15.28 and later the game scrolls one-line boxes itself: the SDK then resolves that version's
// contracts, single_line::prepare() hooks nothing and the game's own scrolling stays. When another mod (the old Text
// Fields mod) already changes the game's text boxes, the SDK steps aside as a whole.
#include "text_fields.h"
#include "qol_status.h"

#include "game.h"
#include "log.h"
#include "native_single_line.h"
#include "sdk_v4.hpp"

#include <cstring>
#include <map>
#include <string>

namespace text_fields {
bool install(const Settings& settings) {
    if (dedicated_server()) {
        qol::status(qol::text_fields, "off on a dedicated server");
        return false;
    }
    swml4::text_fields::Options options;
    options.font_scale = static_cast<float>(settings.font_scale);
    options.box_height = static_cast<float>(settings.box_height);
    std::map<std::string, uintptr_t> functions;
    if (!swml4::text_fields::valid(options) || !swml4::text_fields::detail::resolve_contracts(functions) ||
        !swml4::text_fields::single_line::prepare(options.font_scale, functions) ||
        !swml4::text_fields::install(options, functions)) {
        const char* reason = swml4::text_fields::detail::unavailable_reason();
        const bool other = reason && std::strstr(reason, "another mod");
        swlog("text fields: off (%s)", reason ? reason : "settings out of range");
        qol::status(qol::text_fields, other ? "off: another mod (the Text Fields mod?) already changes the game's text boxes"
                                            : "unavailable: the game's text box code differs from the supported version");
        return false;
    }
    swml4::text_fields::single_line::bindings().log = swlog;
    swml4::text_fields::detail::bindings().log = swlog;
    swml4::text_fields::single_line::bindings().active = true;
    const bool native = swml4::text_fields::detail::bindings().native_scrolling;
    swlog("text fields: on (%s; text %.0f%%, box height %.3f)",
          native ? "the game scrolls one-line boxes itself; larger multi-line property boxes, typing capture in them, "
                   "number and expression rows full width"
                 : "full-width string, number and expression properties, scrolling one-line fields",
          options.font_scale * 100, options.box_height);
    qol::status(qol::text_fields, "on");
    return true;
}
} // namespace text_fields

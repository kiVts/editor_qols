#pragma once
#include <string>

namespace editor_chat {
struct Settings {
    int lines = 6;      // lines the panel shows
    int typed_seconds = 8; // how long the chat stays after typing, before it fades out (a message: chat_log.h Fade)
    std::string key = "T"; // puts the cursor in the field (a key name or chord, input_bindings.h)
};
bool install(const Settings& settings);
} // namespace editor_chat

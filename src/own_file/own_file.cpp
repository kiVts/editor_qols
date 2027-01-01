#include "own_file.h"

#include "log.h"
#include "sdk_v2.hpp"

#include <windows.h>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace own_file {
namespace {
struct Pending { std::string text; File* file; };
struct Writer {
    std::mutex mutex;
    std::condition_variable wake;
    std::map<std::wstring, Pending> files;
    bool started = false;
};
Writer& writer() { static auto* w = new Writer; return *w; } // outlives the thread at the end of the game

void run() {
    Writer& w = writer();
    std::map<std::wstring, bool> told;
    for (;;) {
        std::map<std::wstring, Pending> work;
        {
            std::unique_lock lock(w.mutex);
            w.wake.wait(lock, [&] { return !w.files.empty(); });
            work.swap(w.files);
        }
        for (const auto& [name, file] : work)
        {
            const bool failed = swml2::write(name.c_str(), file.text.data(), uint32_t(file.text.size())) != SWML_OK;
            file.file->failed = failed;
            if (failed && !std::exchange(told[name], true))
                swlog("%s: could not save %ls; what changes now is kept only until the game closes", file.file->who, name.c_str());
        }
    }
}
} // namespace

State load(File& file, const std::function<bool(const std::string&)>& parse) {
    bool first = true;
    const State state = open(
        [&](std::string& text) {
            if (!std::exchange(first, false)) Sleep(30);
            std::vector<uint8_t> bytes;
            const swml_result r = swml2::read(file.name, bytes);
            text.assign(bytes.begin(), bytes.end());
            return r == SWML_OK ? Read::ok : r == SWML_NOT_FOUND ? Read::none : Read::failed;
        },
        [&](const std::string& text) { return swml2::write(file.aside, text.data(), uint32_t(text.size())) == SWML_OK; }, parse);
    file.locked = state == State::locked;
    if (state == State::set_aside) swlog("%s: %ls makes no sense, starting empty (kept as %ls)", file.who, file.name, file.aside);
    if (state == State::locked) swlog("%s: %ls could not be read; it is left as it is, and changes are not saved until the game is started again", file.who, file.name);
    return state;
}

void save(File& file, std::string text) {
    if (file.locked) return;
    Writer& w = writer();
    std::lock_guard lock(w.mutex);
    w.files[file.name] = {std::move(text), &file};
    if (!std::exchange(w.started, true)) std::thread(run).detach();
    w.wake.notify_one();
}
} // namespace own_file

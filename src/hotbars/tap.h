#pragma once
// The hotbar key's press, without any game or Windows code. Pressed: both hotbars show at once. Let go within the limit:
// the hotbars switch. Held longer, or another key or mouse button used meanwhile: letting go only hides the other one
// again. Whatever makes the key not count (typing in a text field, a menu, another window in front, the other editor):
// hidden at once, and nothing happens until the key was let go and pressed again.
#include <cstdint>

namespace hotbars {

struct KeyInput {
    uint64_t now = 0;       // ms
    bool down = false;      // the key's real state (with the binding's own modifiers and no others, at the press)
    bool other = false;     // another key or mouse button went down since the last look
    bool allowed = true;    // the editor would take the key now
    bool short_press = false; // pressed since the last look and up again already (Windows keeps that)
    uint64_t limit = 2000;  // ms
};

class Tap {
public:
    struct Out { bool show = false, switched = false; };

    Out look(const KeyInput& in) {
        Out out;
        // Nobody looked for a while (outside of the editor): what was pressed meanwhile was for something else.
        const bool again = !last_look_ || in.now - last_look_ > kGap;
        last_look_ = in.now;
        if (again) {
            state_ = in.down ? State::ignored : State::idle;
            was_down_ = in.down;
            return out;
        }
        const bool pressed = in.down && !was_down_;
        was_down_ = in.down;
        if (!in.allowed) {
            state_ = in.down ? State::ignored : State::idle;
            return out;
        }
        switch (state_) {
        case State::idle:
            if (pressed) {
                state_ = State::held;
                since_ = in.now;
                out.show = true;
            } else if (in.short_press && !in.down) {
                out.switched = true;
            }
            break;
        case State::held:
        case State::spoiled:
            if (in.other) state_ = State::spoiled;
            if (in.down) {
                out.show = true;
                break;
            }
            out.switched = state_ == State::held && in.now - since_ < in.limit;
            state_ = State::idle;
            break;
        case State::ignored:
            if (!in.down) state_ = State::idle;
            break;
        }
        return out;
    }
    // The part in the other hotbar was clicked: the click itself did the switching.
    void spoil() { if (state_ == State::held) state_ = State::spoiled; }
    bool holding() const { return state_ == State::held || state_ == State::spoiled; }

private:
    static constexpr uint64_t kGap = 1000; // ms; longer than any frame that is still played
    enum class State { idle, held, spoiled, ignored } state_ = State::idle;
    bool was_down_ = false;
    uint64_t since_ = 0, last_look_ = 0;
};

} // namespace hotbars

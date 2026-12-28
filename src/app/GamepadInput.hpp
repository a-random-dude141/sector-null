#pragma once

#include "core/InputBindings.hpp"

#include <SDL3/SDL.h>

#include <bitset>

namespace horror {

// State of the active SDL3 gamepad, fed from the event queue. Buttons and triggers
// are addressed by the codes of InputBindings.
class GamepadInput {
public:
    enum class EventType { None, Pressed, ActiveRemoved };
    struct Event {
        EventType type = EventType::None;
        int code = kPadNone;
        bool activity = false; // the player deliberately used the pad
    };

    static bool isGamepadEvent(const SDL_Event& event) noexcept {
        return event.type >= SDL_EVENT_GAMEPAD_AXIS_MOTION && event.type < SDL_EVENT_FINGER_DOWN;
    }

    Event handleEvent(const SDL_Event& event);
    bool isDown(int code) const noexcept;
    Stick leftStick() const noexcept { return applyRadialDeadzone(axes_[0], axes_[1]); }
    Stick rightStick() const noexcept { return applyRadialDeadzone(axes_[2], axes_[3]); }

    void releaseAll() noexcept;
    // Ignore buttons currently held until they are released (menu -> gameplay)
    void suppressHeld() noexcept { suppressed_ = down_; }
    void close() noexcept;

private:
    void open(SDL_JoystickID id);

    SDL_Gamepad* pad_ = nullptr;
    SDL_JoystickID id_ = 0;
    std::bitset<128> down_;
    std::bitset<128> suppressed_;
    float axes_[4] = {};
};

} // namespace horror

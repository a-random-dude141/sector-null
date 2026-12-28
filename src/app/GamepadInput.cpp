#include "app/GamepadInput.hpp"

#include "core/Logger.hpp"

#include <algorithm>

namespace horror {

GamepadInput::Event GamepadInput::handleEvent(const SDL_Event& event) {
    Event out{};
    if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
        if (pad_ == nullptr) {
            open(event.gdevice.which);
        }
    } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
        if (pad_ != nullptr && event.gdevice.which == id_) {
            LOG_INFO("INPUT", "Gamepad getrennt.");
            close();
            out.type = EventType::ActiveRemoved;
            int count = 0;
            if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
                for (int i = 0; i < count && pad_ == nullptr; ++i) {
                    if (ids[i] != event.gdevice.which) {
                        open(ids[i]);
                    }
                }
                SDL_free(ids);
            }
        }
    } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        const int code = event.gbutton.button;
        if (pad_ != nullptr && event.gbutton.which == id_ && code < 32) {
            const bool down = (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            down_.set(code, down);
            if (down) {
                out = {EventType::Pressed, code, true};
            } else {
                suppressed_.reset(code);
            }
        }
    } else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        if (pad_ == nullptr || event.gaxis.which != id_) {
            return out;
        }
        const float value = std::max(-1.0f, static_cast<float>(event.gaxis.value) / 32767.0f);
        const int axis = event.gaxis.axis;
        if (axis >= SDL_GAMEPAD_AXIS_LEFTX && axis <= SDL_GAMEPAD_AXIS_RIGHTY) {
            axes_[axis] = value;
            out.activity = std::abs(value) > 0.5f;
        } else if (axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
            const int code = (axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) ? kPadLeftTrigger : kPadRightTrigger;
            const bool was = down_.test(code);
            const bool now = triggerPressed(was, value);
            down_.set(code, now);
            if (now && !was) {
                out = {EventType::Pressed, code, true};
            } else if (!now) {
                suppressed_.reset(code);
            }
        }
    }
    return out;
}

bool GamepadInput::isDown(int code) const noexcept {
    if (code < 0 || code >= static_cast<int>(down_.size())) {
        return false;
    }
    return down_.test(code) && !suppressed_.test(code);
}

void GamepadInput::releaseAll() noexcept {
    down_.reset();
    suppressed_.reset();
    std::fill(std::begin(axes_), std::end(axes_), 0.0f);
}

void GamepadInput::open(SDL_JoystickID id) {
    pad_ = SDL_OpenGamepad(id);
    if (pad_ == nullptr) {
        LOG_WARN("INPUT", "Gamepad konnte nicht geöffnet werden: " << SDL_GetError());
        return;
    }
    id_ = id;
    const char* name = SDL_GetGamepadName(pad_);
    LOG_INFO("INPUT", "Gamepad verbunden: " << (name != nullptr ? name : "(unbekannt)"));
}

void GamepadInput::close() noexcept {
    releaseAll();
    if (pad_ != nullptr) {
        SDL_CloseGamepad(pad_);
        pad_ = nullptr;
    }
    id_ = 0;
}

} // namespace horror

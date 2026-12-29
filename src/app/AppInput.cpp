// Bound keys, gamepad and virtual menu cursor of Application.

#include "app/Application.hpp"

#include "core/Math.hpp"

#include <algorithm>
#include <cmath>

namespace horror {

namespace {

bool isMenuState(GameState state) noexcept {
    return state != GameState::Playing && state != GameState::Jumpscare;
}

} // namespace

void Application::pauseFromInput() {
    session_.setState(GameState::Paused);
    clearPendingInputs();
    syncRelativeMouseMode();
    audio_.play2D(SoundId::UiClick, 0.70f, 0.92f);
}

void Application::triggerAction(InputAction action) {
    switch (action) {
        case InputAction::Interact:
            pendingInteract_ = true;
            break;
        case InputAction::Flashlight:
            pendingFlashlight_ = true;
            break;
        case InputAction::Glowstick:
            pendingGlowstick_ = true;
            break;
        case InputAction::Decoy:
            pendingDecoy_ = true;
            break;
        case InputAction::Flashbang:
            pendingFlashbang_ = true;
            break;
        case InputAction::RadioPing:
            if (session_.isCoop()) {
                pendingRadioPing_ = true;
            }
            break;
        case InputAction::MicMute:
            if (session_.isCoop()) {
                settings_.micMuted = !settings_.micMuted;
                voiceChat_.setMicMuted(settings_.micMuted);
                audio_.play2D(SoundId::RadioClickOn, 0.50f, settings_.micMuted ? 0.78f : 1.18f);
            }
            break;
        default:
            break; // movement and held actions are polled in sampleStepInput
    }
}

bool Application::isActionHeld(InputAction action) const {
    int keyCount = 0;
    const bool* keys = SDL_GetKeyboardState(&keyCount);
    if (keys != nullptr) {
        for (int slot = 0; slot < kKeySlots; ++slot) {
            const int sc = settings_.bindings.key(action, slot);
            if (sc != kKeyNone && sc < keyCount && keys[sc]) {
                return true;
            }
        }
    }
    return pad_.isDown(settings_.bindings.padButton(action));
}

void Application::sendMenuKey(SDL_Scancode scancode) {
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.scancode = scancode;
    handleUiAction(ui_.handleEvent(event, session_, settings_, pixelW_, pixelH_, 1.0f, 1.0f,
                                   buildCoopUiState()));
}

void Application::sendCursorEvent(SDL_EventType type) {
    SDL_Event event{};
    event.type = type;
    // Cursor coordinates are already viewport pixels, hence scale 1
    if (type == SDL_EVENT_MOUSE_MOTION) {
        event.motion.x = cursorX_;
        event.motion.y = cursorY_;
    } else {
        event.button.button = SDL_BUTTON_LEFT;
        event.button.x = cursorX_;
        event.button.y = cursorY_;
    }
    handleUiAction(ui_.handleEvent(event, session_, settings_, pixelW_, pixelH_, 1.0f, 1.0f,
                                   buildCoopUiState()));
}

void Application::handleGamepadEvent(const SDL_Event& event) {
    const GamepadInput::Event pad = pad_.handleEvent(event);

    if (pad.type == GamepadInput::EventType::ActiveRemoved) {
        gamepadActive_ = false;
        clearPendingInputs();
        if (session_.state() == GameState::Playing && !session_.isCoop()) {
            pauseFromInput();
        }
        return;
    }
    if (pad.activity) {
        gamepadActive_ = true;
    }
    if (pad.type != GamepadInput::EventType::Pressed) {
        return;
    }

    const GameState state = session_.state();
    if (state == GameState::Playing) {
        if (pad.code == kPadStart) {
            pauseFromInput();
        } else if (session_.isIntroActive()) {
            const InputAction bound = settings_.bindings.actionForPad(pad.code);
            if (pad.code == kPadSouth || bound == InputAction::Interact) {
                if (session_.canSkipIntro()) {
                    session_.skipIntro();
                    audio_.play2D(SoundId::UiClick, 0.55f, 1.05f);
                }
            } else if (session_.introElapsed() >= 2.0f) {
                triggerAction(bound);
            }
        } else {
            triggerAction(settings_.bindings.actionForPad(pad.code));
        }
    } else if (isMenuState(state)) {
        if (ui_.isCapturingBinding()) {
            if (pad.code == kPadStart) {
                ui_.cancelCapture();
            } else {
                handleUiAction(ui_.captureGamepadButton(pad.code, settings_));
            }
        } else if (pad.code == kPadSouth) {
            sendCursorEvent(SDL_EVENT_MOUSE_BUTTON_DOWN);
        } else if (pad.code == kPadEast ||
                   (pad.code == kPadStart && (state == GameState::Paused ||
                                              ui_.subScreen() != UiSubScreen::None))) {
            sendMenuKey(SDL_SCANCODE_ESCAPE);
        }
    }
}

void Application::updateGamepad(float frameDt) {
    const GameState state = session_.state();
    if (state == GameState::Playing) {
        // Scaled by frame time, consumed like mouse motion by the next fixed step
        const Stick look = lookDelta(pad_.rightStick(), frameDt,
                                     settings_.gamepadSensitivity, settings_.mouseSensitivity);
        pendingMouseDx_ += look.x;
        pendingMouseDy_ += look.y;
    } else if (isMenuState(state) && gamepadActive_ && !ui_.isCapturingBinding()) {
        Stick move = pad_.leftStick();
        move.x += (pad_.isDown(kPadDpadRight) ? 1.0f : 0.0f) - (pad_.isDown(kPadDpadLeft) ? 1.0f : 0.0f);
        move.y += (pad_.isDown(kPadDpadDown) ? 1.0f : 0.0f) - (pad_.isDown(kPadDpadUp) ? 1.0f : 0.0f);
        move = clampToUnit(move.x, move.y);
        const float len = std::hypot(move.x, move.y);
        if (len > 0.0f) {
            const float speed = 1.1f * static_cast<float>(pixelH_) * frameDt * std::sqrt(len);
            cursorX_ = clamp(cursorX_ + move.x * speed, 0.0f, static_cast<float>(pixelW_ - 1));
            cursorY_ = clamp(cursorY_ + move.y * speed, 0.0f, static_cast<float>(pixelH_ - 1));
            sendCursorEvent(SDL_EVENT_MOUSE_MOTION);
        }
    }
    ui_.setGamepadActive(gamepadActive_);
    ui_.setVirtualCursor(gamepadActive_, cursorX_, cursorY_);
}

} // namespace horror

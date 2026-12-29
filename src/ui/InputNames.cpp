#include "ui/InputNames.hpp"

#include "core/InputBindings.hpp"

#include <SDL3/SDL.h>

#include <cctype>

namespace horror {

static_assert(SDL_SCANCODE_W == 26 && SDL_SCANCODE_E == 8 && SDL_SCANCODE_T == 23);
static_assert(SDL_SCANCODE_ESCAPE == kKeyEscape && SDL_SCANCODE_F3 == kKeyF3);
static_assert(SDL_SCANCODE_LCTRL == 224 && SDL_SCANCODE_LSHIFT == 225 && SDL_SCANCODE_RSHIFT == 229);
static_assert(SDL_GAMEPAD_BUTTON_SOUTH == kPadSouth && SDL_GAMEPAD_BUTTON_START == kPadStart);
static_assert(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER == kPadRightShoulder &&
              SDL_GAMEPAD_BUTTON_DPAD_RIGHT == kPadDpadRight);

std::string keyDisplayName(int scancode) {
    switch (scancode) {
        case kKeyNone:               return "-";
        case SDL_SCANCODE_LSHIFT:    return "SHIFT";
        case SDL_SCANCODE_RSHIFT:    return "R-SHIFT";
        case SDL_SCANCODE_LCTRL:     return "CTRL";
        case SDL_SCANCODE_RCTRL:     return "R-CTRL";
        case SDL_SCANCODE_LALT:      return "ALT";
        case SDL_SCANCODE_RALT:      return "R-ALT";
        case SDL_SCANCODE_SPACE:     return "SPACE";
        case SDL_SCANCODE_RETURN:    return "ENTER";
        case SDL_SCANCODE_CAPSLOCK:  return "CAPS LOCK";
        case SDL_SCANCODE_UP:        return "UP ARROW";
        case SDL_SCANCODE_DOWN:      return "DOWN ARROW";
        case SDL_SCANCODE_LEFT:      return "LEFT ARROW";
        case SDL_SCANCODE_RIGHT:     return "RIGHT ARROW";
        default: break;
    }
    // Layout-aware key name (e.g. Y/Z on non-US keyboards)
    const SDL_Keycode key =
        SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(scancode), SDL_KMOD_NONE, false);
    std::string name = SDL_GetKeyName(key);
    if (name.empty()) {
        return "KEY " + std::to_string(scancode);
    }
    for (char& c : name) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return name;
}

std::string padDisplayName(int code) {
    static constexpr const char* kNames[] = {
        "A", "B", "X", "Y", "BACK", "GUIDE", "START", "L3", "R3", "LB", "RB",
        "D-UP", "D-DOWN", "D-LEFT", "D-RIGHT"};
    if (code >= 0 && code < static_cast<int>(std::size(kNames))) {
        return kNames[code];
    }
    if (code == kPadLeftTrigger) return "LT";
    if (code == kPadRightTrigger) return "RT";
    if (code == kPadNone) return "-";
    return "PAD " + std::to_string(code);
}

} // namespace horror

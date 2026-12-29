#include "core/InputBindings.hpp"

#include <algorithm>
#include <cmath>

namespace horror {

namespace {

struct ActionInfo {
    const char* id;
    const char* label;
    char token; // default prompt letter, 0 = none
    int key0;
    int key1;
    int key2;
    int pad;
};

constexpr ActionInfo kActions[kInputActionCount] = {
    {"forward",    "FORWARD",        0,   26,  kKeyNone, kKeyNone, kPadDpadUp},        // W
    {"back",       "BACKWARD",       0,   22,  kKeyNone, kKeyNone, kPadDpadDown},      // S
    {"left",       "LEFT",           0,   4,   kKeyNone, kKeyNone, kPadDpadLeft},      // A
    {"right",      "RIGHT",          0,   7,   kKeyNone, kKeyNone, kPadDpadRight},     // D
    {"sprint",     "SPRINT",         0,   225, 229,      kKeyNone, kPadLeftTrigger},   // LShift, RShift
    {"crouch",     "CROUCH",         0,   224, 228,      6, kPadEast},                 // LCtrl, RCtrl, C
    {"interact",   "INTERACT",       'E', 8,   kKeyNone, kKeyNone, kPadSouth},         // E
    {"flashlight", "FLASHLIGHT",     'F', 9,   kKeyNone, kKeyNone, kPadNorth},         // F
    {"glowstick",  "GLOWSTICK",      'G', 10,  kKeyNone, kKeyNone, kPadWest},          // G
    {"radio_ping", "RADIO PING",     'Q', 20,  kKeyNone, kKeyNone, kPadRightShoulder}, // Q
    {"walkie",     "WALKIE-TALKIE",  'V', 25,  kKeyNone, kKeyNone, kPadLeftShoulder},  // V
    {"mic_mute",   "MUTE MIC",       'M', 16,  kKeyNone, kKeyNone, kPadBack},          // M
    {"decoy",      "NOISE DECOY",    'X', 27,  kKeyNone, kKeyNone, kPadRightStick},    // X
    {"flashbang",  "FLASHBANG",      'T', 23,  kKeyNone, kKeyNone, kPadRightTrigger},  // T
};

bool isReservedKey(int scancode) noexcept {
    return scancode <= kKeyNone || scancode >= 512 || scancode == kKeyEscape || scancode == kKeyF3;
}

bool isValidPad(int code) noexcept {
    if (code == kPadGuide || code == kPadStart) {
        return false;
    }
    return (code >= 0 && code < 32) || code == kPadLeftTrigger || code == kPadRightTrigger;
}

} // namespace

void InputBindings::resetDefaults() noexcept {
    for (int i = 0; i < kInputActionCount; ++i) {
        keys[i] = {kActions[i].key0, kActions[i].key1, kActions[i].key2};
        pad[i] = kActions[i].pad;
    }
}

bool InputBindings::bindKey(InputAction a, int slot, int scancode) noexcept {
    if (a >= InputAction::Count || slot < 0 || slot >= kKeySlots || isReservedKey(scancode)) {
        return false;
    }
    const int ai = static_cast<int>(a);
    const int old = keys[ai][slot];
    for (int i = 0; i < kInputActionCount; ++i) {
        for (int s = 0; s < kKeySlots; ++s) {
            if (keys[i][s] == scancode && !(i == ai && s == slot)) {
                keys[i][s] = old;
            }
        }
    }
    keys[ai][slot] = scancode;
    return true;
}

bool InputBindings::bindPad(InputAction a, int code) noexcept {
    if (a >= InputAction::Count || !isValidPad(code)) {
        return false;
    }
    const int ai = static_cast<int>(a);
    const int old = pad[ai];
    for (int& other : pad) {
        if (other == code) {
            other = old;
        }
    }
    pad[ai] = code;
    return true;
}

InputAction InputBindings::actionForKey(int scancode) const noexcept {
    if (scancode != kKeyNone) {
        for (int i = 0; i < kInputActionCount; ++i) {
            if (std::find(keys[i].begin(), keys[i].end(), scancode) != keys[i].end()) {
                return static_cast<InputAction>(i);
            }
        }
    }
    return InputAction::Count;
}

InputAction InputBindings::actionForPad(int code) const noexcept {
    if (code != kPadNone) {
        for (int i = 0; i < kInputActionCount; ++i) {
            if (pad[i] == code) {
                return static_cast<InputAction>(i);
            }
        }
    }
    return InputAction::Count;
}

void InputBindings::sanitize() noexcept {
    std::array<bool, 512> usedKeys{};
    std::array<bool, 128> usedPad{};
    for (int i = 0; i < kInputActionCount; ++i) {
        for (int s = 0; s < kKeySlots; ++s) {
            int& k = keys[i][s];
            if (k == kKeyNone) {
                continue;
            }
            if (isReservedKey(k) || usedKeys[k]) {
                resetDefaults();
                return;
            }
            usedKeys[k] = true;
        }
        const int p = pad[i];
        if (p == kPadNone) {
            continue;
        }
        if (!isValidPad(p) || usedPad[p]) {
            resetDefaults();
            return;
        }
        usedPad[p] = true;
    }
}

const char* inputActionId(InputAction a) noexcept {
    return a < InputAction::Count ? kActions[static_cast<int>(a)].id : "";
}

const char* inputActionLabel(InputAction a) noexcept {
    return a < InputAction::Count ? kActions[static_cast<int>(a)].label : "";
}

InputAction actionForPromptToken(char letter) noexcept {
    for (int i = 0; i < kInputActionCount; ++i) {
        if (letter != 0 && kActions[i].token == letter) {
            return static_cast<InputAction>(i);
        }
    }
    return InputAction::Count;
}

std::string substitutePromptTokens(const std::string& text,
                                   const std::function<std::string(InputAction)>& nameFor) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '[' && i + 2 < text.size() && text[i + 2] == ']') {
            const InputAction a = actionForPromptToken(text[i + 1]);
            if (a != InputAction::Count) {
                out += '[' + nameFor(a) + ']';
                i += 2;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

Stick applyRadialDeadzone(float x, float y, float deadzone) noexcept {
    const float len = std::hypot(x, y);
    if (!std::isfinite(len) || len <= deadzone || deadzone >= 1.0f) {
        return {};
    }
    const float scaled = std::min(1.0f, (len - deadzone) / (1.0f - deadzone));
    return {x / len * scaled, y / len * scaled};
}

Stick applyLookCurve(Stick s) noexcept {
    const float len = std::hypot(s.x, s.y); // quadratic on the magnitude
    return {s.x * len, s.y * len};
}

Stick clampToUnit(float x, float y) noexcept {
    const float len = std::hypot(x, y);
    if (len > 1.0f) {
        return {x / len, y / len};
    }
    return {x, y};
}

bool triggerPressed(bool wasPressed, float value) noexcept {
    return wasPressed ? (value > kTriggerReleaseAt) : (value >= kTriggerPressAt);
}

Stick lookDelta(Stick rightStick, float dt, float stickSensitivity, float mouseSensitivity) noexcept {
    if (!(mouseSensitivity > 0.0f) || !(dt > 0.0f)) {
        return {};
    }
    const Stick c = applyLookCurve(rightStick);
    const float scale = dt * stickSensitivity / mouseSensitivity;
    return {c.x * kLookYawRate * scale, c.y * kLookPitchRate * scale};
}

} // namespace horror

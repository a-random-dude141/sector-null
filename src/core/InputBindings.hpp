#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

// Headless binding model and analog input math. Keys are SDL scancodes and gamepad
// buttons are SDL button indices, both stored as plain ints (no SDL dependency).

namespace horror {

enum class InputAction : uint8_t {
    Forward = 0,
    Back,
    Left,
    Right,
    Sprint,
    Crouch,
    Interact,
    Flashlight,
    Glowstick,
    RadioPing,
    Walkie,
    MicMute,
    Decoy,
    Flashbang,
    Count
};

inline constexpr int kInputActionCount = static_cast<int>(InputAction::Count);
inline constexpr int kKeySlots = 3; // primary + alternates (crouch: LCtrl, RCtrl, C)

// USB HID usage ids, identical to SDL_Scancode
inline constexpr int kKeyNone = 0;
inline constexpr int kKeyEscape = 41; // fixed: pause / back
inline constexpr int kKeyF3 = 60;     // fixed: debug overlay

// Gamepad codes: SDL_GamepadButton values, triggers mapped above them
inline constexpr int kPadNone = -1;
inline constexpr int kPadSouth = 0;
inline constexpr int kPadEast = 1;
inline constexpr int kPadWest = 2;
inline constexpr int kPadNorth = 3;
inline constexpr int kPadBack = 4;
inline constexpr int kPadGuide = 5; // reserved by the system
inline constexpr int kPadStart = 6; // fixed: pause
inline constexpr int kPadLeftStick = 7;
inline constexpr int kPadRightStick = 8;
inline constexpr int kPadLeftShoulder = 9;
inline constexpr int kPadRightShoulder = 10;
inline constexpr int kPadDpadUp = 11;
inline constexpr int kPadDpadDown = 12;
inline constexpr int kPadDpadLeft = 13;
inline constexpr int kPadDpadRight = 14;
inline constexpr int kPadLeftTrigger = 100;
inline constexpr int kPadRightTrigger = 101;

struct InputBindings {
    std::array<std::array<int, kKeySlots>, kInputActionCount> keys{};
    std::array<int, kInputActionCount> pad{};

    InputBindings() noexcept { resetDefaults(); }

    void resetDefaults() noexcept;

    int key(InputAction a, int slot = 0) const noexcept { return keys[static_cast<int>(a)][slot]; }
    int padButton(InputAction a) const noexcept { return pad[static_cast<int>(a)]; }

    // Binding an input already in use swaps the two. Returns false for reserved inputs.
    bool bindKey(InputAction a, int slot, int scancode) noexcept;
    bool bindPad(InputAction a, int code) noexcept;

    // InputAction::Count if nothing is bound to the input
    InputAction actionForKey(int scancode) const noexcept;
    InputAction actionForPad(int code) const noexcept;

    // Removes duplicates and reserved inputs (hand-edited files); falls back to all defaults
    void sanitize() noexcept;

    bool operator==(const InputBindings&) const = default;
};

const char* inputActionId(InputAction a) noexcept;    // stable id used in the settings file
const char* inputActionLabel(InputAction a) noexcept; // German UI label

// Hard-coded prompt token letters ("[E]", "[F]", ...) name the DEFAULT key of an action.
InputAction actionForPromptToken(char letter) noexcept;
std::string substitutePromptTokens(const std::string& text,
                                   const std::function<std::string(InputAction)>& nameFor);

struct Stick {
    float x = 0.0f;
    float y = 0.0f;
};

inline constexpr float kStickDeadzone = 0.18f;
inline constexpr float kTriggerPressAt = 0.50f;
inline constexpr float kTriggerReleaseAt = 0.35f;
inline constexpr float kLookYawRate = 3.2f;   // rad/s at full deflection, sensitivity 1.0
inline constexpr float kLookPitchRate = 2.2f;

// Radial deadzone, rescaled so the output starts at 0 and reaches length 1
Stick applyRadialDeadzone(float x, float y, float deadzone = kStickDeadzone) noexcept;
// Response curve on the magnitude (direction preserved)
Stick applyLookCurve(Stick s) noexcept;
Stick clampToUnit(float x, float y) noexcept;
bool triggerPressed(bool wasPressed, float value) noexcept;
// Mouse-equivalent delta for one frame of right-stick look, so Player applies invertY as usual
Stick lookDelta(Stick rightStick, float dt, float stickSensitivity, float mouseSensitivity) noexcept;

} // namespace horror

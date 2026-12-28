#pragma once

#include "core/InputBindings.hpp"

#include <algorithm>
#include <cstdint>
#include <string>

namespace horror {

struct GameSettings {
    float mouseSensitivity = 0.0022f;
    float masterVolume = 0.85f;
    float vhsIntensity = 1.0f; // 0.0 = Off, 1.0 = Normal, 2.0 = High
    bool ps1VertexSnap = true;
    float fovDegrees = 72.0f;
    bool invertY = false;
    bool showDebugOverlay = false;

    // Controls
    float gamepadSensitivity = 1.0f; // right stick look speed multiplier
    InputBindings bindings{};

    // Co-op voice & networking settings
    float micThreshold = 0.020f;
    float voiceVolume = 1.20f;
    bool micMuted = false;
    uint16_t coopPort = 7777;
    std::string lastJoinAddress = "127.0.0.1:7777";
    std::string playerCallsign = "OPERATIVE";

    void sanitize() noexcept {
        mouseSensitivity = std::clamp(mouseSensitivity, 0.0005f, 0.0100f);
        masterVolume = std::clamp(masterVolume, 0.0f, 1.0f);
        vhsIntensity = std::clamp(vhsIntensity, 0.0f, 2.0f);
        fovDegrees = std::clamp(fovDegrees, 55.0f, 100.0f);
        gamepadSensitivity = std::clamp(gamepadSensitivity, 0.25f, 3.0f);
        bindings.sanitize();
        micThreshold = std::clamp(micThreshold, 0.005f, 0.35f);
        voiceVolume = std::clamp(voiceVolume, 0.0f, 3.0f);
        if (coopPort == 0) {
            coopPort = 7777;
        }
        if (playerCallsign.size() > 24) {
            playerCallsign.resize(24);
        }
    }
};

} // namespace horror

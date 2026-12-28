#pragma once

// Colors and small helpers shared by the UiOverlay translation units.

#include "core/Math.hpp"

#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace horror::uistyle {

constexpr glm::vec4 kColWhite{0.92f, 0.94f, 0.90f, 1.0f};
constexpr glm::vec4 kColMuted{0.60f, 0.65f, 0.62f, 1.0f};
constexpr glm::vec4 kColDim{0.42f, 0.46f, 0.45f, 0.95f};
constexpr glm::vec4 kColRed{0.94f, 0.18f, 0.16f, 1.0f};
constexpr glm::vec4 kColAmber{0.95f, 0.72f, 0.22f, 1.0f};
constexpr glm::vec4 kColCyan{0.25f, 0.88f, 0.94f, 1.0f};
constexpr glm::vec4 kColGreen{0.26f, 0.94f, 0.46f, 1.0f};
constexpr glm::vec4 kColLime{0.42f, 1.00f, 0.34f, 1.0f};
constexpr glm::vec4 kColMagenta{0.94f, 0.24f, 0.92f, 1.0f};
constexpr glm::vec4 kColHostGlow{0.20f, 1.00f, 0.55f, 1.0f};
constexpr glm::vec4 kColClientGlow{1.00f, 0.62f, 0.18f, 1.0f};

constexpr glm::vec4 kPanelBg{0.03f, 0.04f, 0.05f, 0.84f};
constexpr glm::vec4 kPanelBorder{0.34f, 0.44f, 0.42f, 0.90f};
constexpr glm::vec4 kRowBg{0.07f, 0.09f, 0.11f, 0.72f};
constexpr glm::vec4 kRowSelectedBg{0.14f, 0.24f, 0.22f, 0.92f};
constexpr glm::vec4 kRowSelectedBorder{0.34f, 0.92f, 0.68f, 0.95f};

inline float computeUiScale(int viewportW, int viewportH) noexcept {
    const float sx = static_cast<float>(viewportW) / 1280.0f;
    const float sy = static_cast<float>(viewportH) / 720.0f;
    return clamp(std::min(sx, sy), 0.65f, 1.85f);
}

inline std::string formatClock(float seconds) {
    const int totalSec = std::max(0, static_cast<int>(std::floor(seconds)));
    const int mins = totalSec / 60;
    const int secs = totalSec % 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", mins, secs);
    return std::string(buf);
}

} // namespace horror::uistyle

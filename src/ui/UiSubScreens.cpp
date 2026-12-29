// Controls ("CONTROLS") and statistics ("STATISTICS") sub-screens of UiOverlay.

#include "ui/UiOverlay.hpp"

#include "core/Math.hpp"
#include "ui/InputNames.hpp"
#include "ui/UiStyle.hpp"

#include <algorithm>
#include <cmath>

namespace horror {

using namespace uistyle;

namespace {

constexpr int kRowsPerColumn = (kInputActionCount + 1) / 2;
constexpr int kItemSensitivity = kInputActionCount;
constexpr int kItemInvertY = kInputActionCount + 1;
constexpr int kItemReset = kInputActionCount + 2;
constexpr int kItemBack = kInputActionCount + 3;
constexpr int kControlsItemCount = kInputActionCount + 4;

constexpr float kControlsW = 940.0f;
constexpr float kControlsH = 540.0f;
constexpr float kStatsW = 1100.0f;
constexpr float kStatsH = 580.0f;

} // namespace

void UiOverlay::openSubScreen(UiSubScreen screen) noexcept {
    if (subScreen_ == UiSubScreen::None) {
        subReturnIndex_ = selectedIndex_;
    }
    subScreen_ = screen;
    selectedIndex_ = 0;
    captureAction_ = -1;
}

void UiOverlay::closeSubScreen() noexcept {
    if (subScreen_ != UiSubScreen::None) {
        selectedIndex_ = subReturnIndex_;
    }
    subScreen_ = UiSubScreen::None;
    captureAction_ = -1;
}

std::vector<UiOverlay::MenuWidget> UiOverlay::subScreenWidgets(int viewportW, int viewportH) const {
    std::vector<MenuWidget> widgets;
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);
    const auto add = [&](int index, float x, float y, float rw, float rh) {
        MenuWidget mw{};
        mw.index = index;
        mw.bounds = {x, y, rw, rh};
        widgets.push_back(mw);
    };

    if (subScreen_ == UiSubScreen::Stats) {
        add(0, w * 0.5f - 160.0f * s, (h + kStatsH * s) * 0.5f - 54.0f * s, 320.0f * s, 40.0f * s);
        return widgets;
    }

    const float panelW = std::min(w - 24.0f * s, kControlsW * s);
    const float panelX = (w - panelW) * 0.5f;
    const float panelY = (h - kControlsH * s) * 0.5f;
    const float gap = 10.0f * s;
    const float colW = (panelW - 3.0f * gap) * 0.5f;
    const float leftX = panelX + gap;
    const float rightX = leftX + colW + gap;
    const float rowH = 36.0f * s;
    const float step = 42.0f * s;
    const float top = panelY + 92.0f * s;

    for (int i = 0; i < kInputActionCount; ++i) {
        add(i, i < kRowsPerColumn ? leftX : rightX,
            top + static_cast<float>(i % kRowsPerColumn) * step, colW, rowH);
    }
    const float bottom = top + static_cast<float>(kRowsPerColumn) * step + 14.0f * s;
    add(kItemSensitivity, leftX, bottom, colW, rowH);
    add(kItemInvertY, rightX, bottom, colW, rowH);
    add(kItemReset, leftX, bottom + step, colW, rowH);
    add(kItemBack, rightX, bottom + step, colW, rowH);

    MenuWidget& sens = widgets[kItemSensitivity];
    sens.hasLeftRight = true;
    const float arrowW = 32.0f * s;
    sens.leftControl = {sens.bounds.x + colW * 0.62f, sens.bounds.y, arrowW, rowH};
    sens.rightControl = {sens.bounds.x + colW - arrowW, sens.bounds.y, arrowW, rowH};
    return widgets;
}

UiAction UiOverlay::adjustControlsItem(int index, int delta, GameSettings& settings) {
    UiAction action{};
    if (index == kItemSensitivity) {
        settings.gamepadSensitivity =
            std::round((settings.gamepadSensitivity + static_cast<float>(delta) * 0.1f) * 10.0f) / 10.0f;
        settings.sanitize();
    } else if (index == kItemInvertY) {
        settings.invertY = !settings.invertY;
    } else {
        return action;
    }
    action.type = UiActionType::SettingsChanged;
    action.playClickSound = true;
    return action;
}

UiAction UiOverlay::activateSubItem(int index, GameSettings& settings) {
    UiAction action{};
    action.playClickSound = true;
    if (subScreen_ == UiSubScreen::Stats || index == kItemBack) {
        closeSubScreen();
    } else if (index >= 0 && index < kInputActionCount) {
        captureAction_ = index;
    } else if (index == kItemReset) {
        settings.bindings.resetDefaults();
        action.type = UiActionType::SettingsChanged;
    } else {
        return adjustControlsItem(index, +1, settings);
    }
    return action;
}

UiAction UiOverlay::captureGamepadButton(int code, GameSettings& settings) {
    UiAction action{};
    if (captureAction_ >= 0 &&
        settings.bindings.bindPad(static_cast<InputAction>(captureAction_), code)) {
        captureAction_ = -1;
        action.type = UiActionType::SettingsChanged;
        action.playClickSound = true;
    }
    return action;
}

UiAction UiOverlay::handleSubScreenEvent(const SDL_Event& event,
                                         GameSettings& settings,
                                         int viewportW,
                                         int viewportH,
                                         float mouseScaleX,
                                         float mouseScaleY) {
    UiAction action{};

    // While capturing, every input is consumed here
    if (captureAction_ >= 0) {
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
            if (event.key.scancode == SDL_SCANCODE_ESCAPE) {
                captureAction_ = -1;
                action.playClickSound = true;
            } else if (settings.bindings.bindKey(static_cast<InputAction>(captureAction_), 0,
                                                 static_cast<int>(event.key.scancode))) {
                captureAction_ = -1;
                action.type = UiActionType::SettingsChanged;
                action.playClickSound = true;
            }
        }
        return action;
    }

    const int count = (subScreen_ == UiSubScreen::Controls) ? kControlsItemCount : 1;

    if (event.type == SDL_EVENT_KEY_DOWN) {
        const SDL_Scancode sc = event.key.scancode;
        int horizontal = 0;
        if (sc == SDL_SCANCODE_LEFT || sc == SDL_SCANCODE_A) horizontal = -1;
        if (sc == SDL_SCANCODE_RIGHT || sc == SDL_SCANCODE_D) horizontal = 1;

        if (sc == SDL_SCANCODE_UP || sc == SDL_SCANCODE_W) {
            selectedIndex_ = (selectedIndex_ - 1 + count) % count;
            action.playClickSound = true;
        } else if (sc == SDL_SCANCODE_DOWN || sc == SDL_SCANCODE_S) {
            selectedIndex_ = (selectedIndex_ + 1) % count;
            action.playClickSound = true;
        } else if (horizontal != 0 && subScreen_ == UiSubScreen::Controls) {
            if (selectedIndex_ == kItemSensitivity) {
                return adjustControlsItem(selectedIndex_, horizontal, settings);
            }
            // Jump between the two columns
            const int target = selectedIndex_ + horizontal *
                (selectedIndex_ < kInputActionCount ? kRowsPerColumn : 1);
            if (target >= 0 && target < count) {
                selectedIndex_ = target;
                action.playClickSound = true;
            }
        } else if (!event.key.repeat && (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER ||
                                         sc == SDL_SCANCODE_SPACE)) {
            return activateSubItem(selectedIndex_, settings);
        } else if (!event.key.repeat && sc == SDL_SCANCODE_ESCAPE) {
            closeSubScreen();
            action.playClickSound = true;
        }
    } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
        for (const auto& mw : subScreenWidgets(viewportW, viewportH)) {
            if (mw.bounds.contains(event.motion.x * mouseScaleX, event.motion.y * mouseScaleY)) {
                selectedIndex_ = mw.index;
            }
        }
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
        const float mx = event.button.x * mouseScaleX;
        const float my = event.button.y * mouseScaleY;
        for (const auto& mw : subScreenWidgets(viewportW, viewportH)) {
            if (!mw.bounds.contains(mx, my)) {
                continue;
            }
            selectedIndex_ = mw.index;
            if (mw.hasLeftRight) {
                if (mw.leftControl.contains(mx, my)) return adjustControlsItem(mw.index, -1, settings);
                if (mw.rightControl.contains(mx, my)) return adjustControlsItem(mw.index, +1, settings);
                return action;
            }
            return activateSubItem(mw.index, settings);
        }
    }
    return action;
}

void UiOverlay::drawFittedText(float x, float y, float scale, float maxW,
                               const std::string& text, const glm::vec4& color) {
    const float width = batch_.measureTextWidth(text, scale);
    batch_.drawText(x, y, (width > maxW && width > 1.0f) ? scale * (maxW / width) : scale, text, color);
}

void UiOverlay::renderControlsScreen(const GameSettings& settings, int viewportW, int viewportH) {
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);
    const float panelW = std::min(w - 24.0f * s, kControlsW * s);
    const float panelH = kControlsH * s;
    const float panelY = (h - panelH) * 0.5f;

    batch_.drawRect(0.0f, 0.0f, w, h, glm::vec4(0.01f, 0.015f, 0.02f, 0.70f));
    drawPanel((w - panelW) * 0.5f, panelY, panelW, panelH, kPanelBg, kPanelBorder, 2.0f * s);
    batch_.drawTextCentered(w * 0.5f, panelY + 16.0f * s, 2.4f * s, "CONTROLS", kColWhite);
    batch_.drawTextCentered(w * 0.5f, panelY + 54.0f * s, 1.16f * s,
                            captureAction_ >= 0
                                ? "PRESS KEY OR GAMEPAD BUTTON | ESC / START TO CANCEL"
                                : "KEY | GAMEPAD   -   ESC PAUSE AND F3 DEBUG ARE FIXED",
                            captureAction_ >= 0 ? kColAmber : kColMuted);

    const float scale = 1.30f * s;
    for (const auto& mw : subScreenWidgets(viewportW, viewportH)) {
        const bool sel = (mw.index == selectedIndex_);
        const Rect& b = mw.bounds;
        drawPanel(b.x, b.y, b.w, b.h, sel ? kRowSelectedBg : kRowBg,
                  sel ? kRowSelectedBorder : glm::vec4(0.24f, 0.30f, 0.30f, 0.70f), 1.4f * s);
        const float textY = b.y + (b.h - UiBatchRenderer::glyphHeight(scale)) * 0.5f;
        const float pad = 10.0f * s;

        if (mw.index < kInputActionCount) {
            const auto a = static_cast<InputAction>(mw.index);
            drawFittedText(b.x + pad, textY, scale, b.w * 0.40f, inputActionLabel(a),
                           sel ? kColWhite : kColMuted);
            std::string value;
            if (captureAction_ == mw.index) {
                value = "PRESS A KEY...";
            } else {
                value = keyDisplayName(settings.bindings.key(a, 0));
                for (int slot = 1; slot < kKeySlots; ++slot) {
                    if (settings.bindings.key(a, slot) != kKeyNone) {
                        value += ", " + keyDisplayName(settings.bindings.key(a, slot));
                    }
                }
                value += " | " + padDisplayName(settings.bindings.padButton(a));
            }
            drawFittedText(b.x + b.w * 0.43f, textY, scale, b.w * 0.57f - pad, value,
                           captureAction_ == mw.index ? kColAmber : kColWhite);
        } else if (mw.index == kItemSensitivity) {
            drawFittedText(b.x + pad, textY, scale, b.w * 0.58f, "GAMEPAD SENSITIVITY",
                           sel ? kColWhite : kColMuted);
            batch_.drawTextCentered(mw.leftControl.x + mw.leftControl.w * 0.5f, textY, scale, "◄", kColCyan);
            batch_.drawTextCentered(mw.rightControl.x + mw.rightControl.w * 0.5f, textY, scale, "►", kColCyan);
            const int pct = static_cast<int>(std::round(settings.gamepadSensitivity * 100.0f));
            batch_.drawTextCentered(0.5f * (mw.leftControl.x + mw.leftControl.w + mw.rightControl.x),
                                    textY, scale, std::to_string(pct) + "%", kColAmber);
        } else {
            const std::string text = mw.index == kItemInvertY
                ? std::string("INVERT Y-AXIS: ") + (settings.invertY ? "ON" : "OFF")
                : (mw.index == kItemReset ? "RESET TO DEFAULTS" : "BACK");
            batch_.drawTextCentered(b.x + b.w * 0.5f, textY, scale, text, sel ? kColAmber : kColWhite);
        }
    }
}

void UiOverlay::renderStatsScreen(int viewportW, int viewportH) {
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);
    const float panelW = std::min(w - 24.0f * s, kStatsW * s);
    const float panelH = kStatsH * s;
    const float panelX = (w - panelW) * 0.5f;
    const float panelY = (h - panelH) * 0.5f;

    batch_.drawRect(0.0f, 0.0f, w, h, glm::vec4(0.01f, 0.015f, 0.02f, 0.70f));
    drawPanel(panelX, panelY, panelW, panelH, kPanelBg, kPanelBorder, 2.0f * s);
    batch_.drawTextCentered(w * 0.5f, panelY + 16.0f * s, 2.4f * s, "STATISTICS", kColWhite);

    // Column positions as fractions of the panel width: map, mode, then 4 SP and 4 co-op values
    static constexpr float kCols[10] = {0.025f, 0.135f, 0.320f, 0.390f, 0.470f, 0.540f,
                                        0.665f, 0.735f, 0.815f, 0.885f};
    static constexpr const char* kHeads[4] = {"RUNS", "ESCAPES", "DEATHS", "BEST"};
    const float scale = 1.20f * s;
    const auto cellText = [&](int col, float y, const std::string& text, const glm::vec4& color) {
        batch_.drawText(panelX + panelW * kCols[col], y, scale, text, color);
    };

    float y = panelY + 68.0f * s;
    cellText(2, y, "SINGLEPLAYER", kColCyan);
    cellText(6, y, "CO-OP", kColAmber);
    y += 28.0f * s;
    cellText(0, y, "MAP", kColMuted);
    cellText(1, y, "MODE", kColMuted);
    for (int i = 0; i < 8; ++i) {
        cellText(2 + i, y, kHeads[i % 4], kColMuted);
    }
    y += 28.0f * s;
    batch_.drawRect(panelX + 16.0f * s, y - 8.0f * s, panelW - 32.0f * s, 1.5f * s, kPanelBorder);

    const RunRecords empty{};
    const RunRecords& records = runRecords_ != nullptr ? *runRecords_ : empty;
    for (int d = 0; d < 3; ++d) {
        for (int m = 0; m < 3; ++m) {
            const auto diff = static_cast<Difficulty>(d);
            const auto mode = static_cast<ChallengeMode>(m);
            cellText(0, y, difficultyName(diff), kColWhite);
            cellText(1, y, challengeModeName(mode), kColWhite);
            for (int coop = 0; coop < 2; ++coop) {
                const RunRecord& r = records.cell(diff, mode, coop != 0);
                const glm::vec4 col = r.runs > 0 ? kColWhite : kColDim;
                const int first = 2 + coop * 4;
                cellText(first, y, std::to_string(r.runs), col);
                cellText(first + 1, y, std::to_string(r.escapes), col);
                cellText(first + 2, y, std::to_string(r.deaths), col);
                cellText(first + 3, y,
                         r.bestEscapeSec > 0.0f ? formatClock(r.bestEscapeSec) : std::string("--:--"),
                         r.bestEscapeSec > 0.0f ? kColGreen : kColDim);
            }
            y += 34.0f * s;
        }
        y += 4.0f * s;
    }

    const RunRecord total = records.totals();
    batch_.drawTextCentered(w * 0.5f, y + 6.0f * s, 1.40f * s,
                            "TOTAL: " + std::to_string(total.runs) + (total.runs == 1 ? " RUN  |  " : " RUNS  |  ") +
                                std::to_string(total.escapes) + (total.escapes == 1 ? " ESCAPE  |  " : " ESCAPES  |  ") +
                                std::to_string(total.deaths) + (total.deaths == 1 ? " DEATH" : " DEATHS"),
                            kColAmber);

    for (const auto& mw : subScreenWidgets(viewportW, viewportH)) {
        drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                  kRowSelectedBg, kRowSelectedBorder, 2.0f * s);
        batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f,
                                mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(1.5f * s)) * 0.5f,
                                1.5f * s, "BACK", kColWhite);
    }
}

} // namespace horror

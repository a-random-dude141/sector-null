#pragma once

#include "core/RunRecords.hpp"
#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "gameplay/GameSession.hpp"
#include "net/CoopPeer.hpp"
#include "net/LanDiscovery.hpp"
#include "net/NetProtocol.hpp"
#include "ui/BitmapFont.hpp"

#include <SDL3/SDL_events.h>

#include <cstdint>
#include <string>
#include <vector>

namespace horror {

struct CoopUiState {
    bool inCoopLobby = false;
    PeerConnectionState connState = PeerConnectionState::Disconnected;
    int assignedPlayerId = 0; // 0 = Spieler 1, 1 = Spieler 2
    float rttMs = 0.0f;
    std::string statusText;
    std::vector<LanLobbyEntry> lanLobbies;
    bool hasLobbyState = false;
    NetLobbyState lobbyState{};
    std::string joinAddress = "127.0.0.1:7777";
    bool micAvailable = false;
    bool micMuted = false;
    float micLevel = 0.0f;
    bool localTransmitting = false;
    bool localWalkieActive = false;
    bool partnerTalking = false;
    bool partnerWalkieActive = false;
    int mimicStoredClips = 0;
    bool textInputActive = false;
    NetStats netStats{};
};

enum class UiActionType : uint8_t {
    None = 0,
    StartRun,
    Resume,
    RestartSameSeed,
    RestartNewSeed,
    ReturnToTitle,
    Quit,
    SettingsChanged,
    OpenCoopLobby,
    CloseCoopLobby,
    ClientConnect,
    ClientDisconnect,
    LobbyToggleReady,
    LobbySetConfig,
    LobbyRequestStart,
    ReturnToCoopLobby,
    DisconnectToTitle
};

struct UiAction {
    UiActionType type = UiActionType::None;
    Difficulty difficulty = Difficulty::Medium;
    ChallengeMode challengeMode = DEFAULT_CHALLENGE_MODE;
    uint64_t seed = 1337;
    bool autoRandomSeed = false;
    std::string joinAddress;
    bool playClickSound = false;
};

enum class UiSubScreen : uint8_t {
    None = 0,
    Controls,
    Stats
};

class UiOverlay {
public:
    UiOverlay() = default;
    ~UiOverlay();

    UiOverlay(const UiOverlay&) = delete;
    UiOverlay& operator=(const UiOverlay&) = delete;

    bool init();
    void shutdown() noexcept;
    bool isInitialized() const noexcept { return batch_.isInitialized(); }

    void setTitleSelection(Difficulty difficulty,
                           uint64_t seed,
                           ChallengeMode challengeMode = DEFAULT_CHALLENGE_MODE);
    Difficulty titleDifficulty() const noexcept { return titleDifficulty_; }
    ChallengeMode titleChallengeMode() const noexcept { return titleChallengeMode_; }
    uint64_t titleSeed() const noexcept { return titleSeed_; }
    uint64_t rollRandomSeed();

    void setServerJoinAddress(const std::string& joinAddress);
    const std::string& serverJoinAddress() const noexcept { return joinAddressInputText_; }

    void syncServerLobbyConfig(Difficulty difficulty,
                               uint64_t seed,
                               bool autoRandomSeed,
                               ChallengeMode challengeMode = DEFAULT_CHALLENGE_MODE);
    Difficulty coopDifficulty() const noexcept { return coopDifficulty_; }
    ChallengeMode coopChallengeMode() const noexcept { return coopChallengeMode_; }
    uint64_t coopSeed() const noexcept { return coopSeed_; }
    bool coopAutoRandomSeed() const noexcept { return coopAutoRandomSeed_; }
    uint64_t rollRandomCoopSeed();

    void update(float dt, const GameSession& session);

    void openSubScreen(UiSubScreen screen) noexcept;
    void closeSubScreen() noexcept;
    UiSubScreen subScreen() const noexcept { return subScreen_; }
    bool isCapturingBinding() const noexcept { return captureAction_ >= 0; }
    void cancelCapture() noexcept { captureAction_ = -1; }
    UiAction captureGamepadButton(int code, GameSettings& settings);

    // Whether prompts show gamepad buttons instead of keys
    void setGamepadActive(bool active) noexcept { gamepadActive_ = active; }
    void setVirtualCursor(bool visible, float pixelX, float pixelY) noexcept {
        cursorVisible_ = visible;
        cursorX_ = pixelX;
        cursorY_ = pixelY;
    }
    void setRunRecords(const RunRecords* records) noexcept { runRecords_ = records; }
    // Shown on the end screens; bestEscapeSec 0 = none
    void setRunResult(float bestEscapeSec, bool newRecord) noexcept {
        bestEscapeSec_ = bestEscapeSec;
        newRecord_ = newRecord;
    }

    // Handles keyboard, text, and mouse events for menu states (Title, Server Lobby, Paused, Dead, Escaped).
    // mouseScaleX/Y convert SDL window logical coordinates into viewport pixel coordinates.
    UiAction handleEvent(const SDL_Event& event,
                         const GameSession& session,
                         GameSettings& settings,
                         int viewportW,
                         int viewportH,
                         float mouseScaleX = 1.0f,
                         float mouseScaleY = 1.0f,
                         const CoopUiState& coopUi = CoopUiState{});

    void render(const GameSession& session,
                const GameSettings& settings,
                int viewportW,
                int viewportH,
                float fps,
                int activeLightCount = -1,
                const CoopUiState& coopUi = CoopUiState{});

private:
    struct Rect {
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;

        bool contains(float px, float py) const noexcept {
            return px >= x && px <= (x + w) && py >= y && py <= (y + h);
        }
    };

    struct MenuWidget {
        int index = 0;
        Rect bounds{};
        Rect leftControl{};
        Rect rightControl{};
        Rect extraControl{};
        bool hasLeftRight = false;
        bool hasExtra = false;
    };

    static bool isConnectedServerLobby(const CoopUiState& coopUi) noexcept {
        return (coopUi.connState == PeerConnectionState::Connected) && !coopUi.lobbyState.inMatch;
    }

    static bool canEditServerConfig(const CoopUiState& coopUi) noexcept {
        return (coopUi.assignedPlayerId == 0) || !coopUi.lobbyState.slots[0].occupied;
    }

    void syncMenuContext(const GameSession& session, const CoopUiState& coopUi);
    int menuItemCount(const GameSession& session, const CoopUiState& coopUi) const noexcept;
    std::vector<MenuWidget> computeWidgets(const GameSession& session,
                                           const CoopUiState& coopUi,
                                           int viewportW,
                                           int viewportH) const;

    UiAction activateMenuItem(const GameSession& session,
                              const CoopUiState& coopUi,
                              int index,
                              GameSettings& settings);
    UiAction adjustMenuItem(const GameSession& session,
                            const CoopUiState& coopUi,
                            int index,
                            int delta,
                            GameSettings& settings);
    bool handleSeedDigitInput(SDL_Scancode scancode);
    bool handleCoopSeedDigitInput(SDL_Scancode scancode);
    bool handleJoinAddressChar(char ch);
    bool handleJoinAddressKeyDown(const SDL_KeyboardEvent& keyEvent);

    std::vector<MenuWidget> subScreenWidgets(int viewportW, int viewportH) const;
    UiAction handleSubScreenEvent(const SDL_Event& event,
                                  GameSettings& settings,
                                  int viewportW,
                                  int viewportH,
                                  float mouseScaleX,
                                  float mouseScaleY);
    UiAction activateSubItem(int index, GameSettings& settings);
    UiAction adjustControlsItem(int index, int delta, GameSettings& settings);
    void renderControlsScreen(const GameSettings& settings, int viewportW, int viewportH);
    void renderStatsScreen(int viewportW, int viewportH);
    void drawFittedText(float x, float y, float scale, float maxW,
                        const std::string& text, const glm::vec4& color);
    std::string buildTitleLegend(const InputBindings& bindings) const;
    std::string endScreenTimeText(float elapsedSec) const;

    void renderTitleScreen(const GameSession& session, int viewportW, int viewportH);
    void renderCoopLobbyScreen(const GameSession& session,
                               const CoopUiState& coopUi,
                               int viewportW,
                               int viewportH);
    void renderPlayingHud(const GameSession& session,
                          const CoopUiState& coopUi,
                          int viewportW,
                          int viewportH);
    void renderRunIntroOverlay(const GameSession& session, int viewportW, int viewportH);
    void renderLoreClueOverlay(const GameSession& session, int viewportW, int viewportH);
    void renderJumpscareOverlay(const GameSession& session, int viewportW, int viewportH);
    void renderPauseMenu(const GameSession& session,
                         const GameSettings& settings,
                         const CoopUiState& coopUi,
                         int viewportW,
                         int viewportH);
    void renderDeathScreen(const GameSession& session,
                           const CoopUiState& coopUi,
                           int viewportW,
                           int viewportH);
    void renderVictoryScreen(const GameSession& session,
                             const CoopUiState& coopUi,
                             int viewportW,
                             int viewportH);
    void renderDebugOverlay(const GameSession& session,
                            const CoopUiState& coopUi,
                            int viewportW,
                            int viewportH,
                            float fps,
                            int activeLightCount);
    void renderDebugMinimap(const GameSession& session, int viewportW, int viewportH);

    void drawCamcorderCorners(int viewportW, int viewportH, float alpha);
    void drawPanel(float x, float y, float w, float h,
                   const glm::vec4& bg, const glm::vec4& border, float borderThickness);
    void drawProgressBar(float x, float y, float w, float h,
                         float fraction,
                         const glm::vec4& fillColor,
                         const glm::vec4& bgColor,
                         const glm::vec4& borderColor);

    UiBatchRenderer batch_;

    GameState lastState_ = GameState::Title;
    bool lastIsCoop_ = false;
    bool lastInCoopLobby_ = false;
    bool lastConnectedServerLobby_ = false;
    int selectedIndex_ = 3; // Default to "RUN STARTEN" on SP Title screen
    float uiClock_ = 0.0f;

    Difficulty titleDifficulty_ = Difficulty::Medium;
    ChallengeMode titleChallengeMode_ = DEFAULT_CHALLENGE_MODE;
    uint64_t titleSeed_ = 1337;
    std::string seedInputText_ = "1337";

    Difficulty coopDifficulty_ = Difficulty::Medium;
    ChallengeMode coopChallengeMode_ = DEFAULT_CHALLENGE_MODE;
    uint64_t coopSeed_ = 0;
    bool coopAutoRandomSeed_ = true;
    std::string coopSeedInputText_ = "0";
    std::string joinAddressInputText_ = "127.0.0.1:7777";

    uint64_t rngCounter_ = 1;

    UiSubScreen subScreen_ = UiSubScreen::None;
    int subReturnIndex_ = 0;
    int captureAction_ = -1; // InputAction waiting for a key/button
    bool gamepadActive_ = false;
    bool cursorVisible_ = false;
    float cursorX_ = 0.0f;
    float cursorY_ = 0.0f;
    const RunRecords* runRecords_ = nullptr;
    float bestEscapeSec_ = 0.0f;
    bool newRecord_ = false;
    std::string titleLegend_;

    // Debug overlay recent-noise tracker so transient noise bursts remain readable for ~1.5s
    float lastNoiseAge_ = 99.0f;
    float lastNoiseRadius_ = 0.0f;
    NoiseType lastNoiseType_ = NoiseType::WalkStep;
    int lastNoiseCount_ = 0;
};

} // namespace horror

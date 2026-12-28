#pragma once

#include "app/GamepadInput.hpp"
#include "audio/AudioEngine.hpp"
#include "audio/VoiceChat.hpp"
#include "core/RunRecords.hpp"
#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "gameplay/GameSession.hpp"
#include "net/CoopPeer.hpp"
#include "net/LanDiscovery.hpp"
#include "net/NetProtocol.hpp"
#include "render/Renderer.hpp"
#include "ui/UiOverlay.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace horror {

struct ApplicationConfig {
    uint64_t initialSeed = 1337;
    Difficulty initialDifficulty = Difficulty::Medium;
    ChallengeMode initialChallengeMode = DEFAULT_CHALLENGE_MODE;
    bool hasCustomSeed = false;
    bool hasCustomDifficulty = false;
    bool hasCustomChallengeMode = false;
    bool smokeTest = false;
    bool coopSmokeTest = false;
    bool autoJoin = false;
    std::string joinAddress = "127.0.0.1:7777";
    std::string captureDir;
    std::string configDir; // settings/records directory; empty = user's config directory
    int windowWidth = 1280;
    int windowHeight = 720;
};

class Application {
public:
    Application() = default;
    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    bool init(const ApplicationConfig& config);
    int run();
    int runSmokeTest(const ApplicationConfig& config);
    int runCoopSmokeTest(const ApplicationConfig& config);
    void shutdown();

private:
    static constexpr float FIXED_DT = 1.0f / 60.0f;
    static constexpr float MAX_FRAME_DT = 0.05f;
    static constexpr float CLIENT_INPUT_INTERVAL_SEC = 1.0f / 30.0f; // 30 Hz

    struct MonsterInterpTarget {
        int id = -1;
        glm::vec3 pos{0.0f};
        float yaw = 0.0f;
        float animPhase = 0.0f;
        bool valid = false;
    };

    void initAudioLoops();
    void destroyAudioLoops();
    void updateAudioBridge(float dt);

    void startNewRun(uint64_t seed, Difficulty difficulty, ChallengeMode challengeMode);
    void startCoopClientRun(uint64_t seed, Difficulty difficulty, ChallengeMode challengeMode);
    void enterTitleShowcase(uint64_t seed, ChallengeMode challengeMode = DEFAULT_CHALLENGE_MODE);

    void openCoopLobby(const std::string& statusMsg = "");
    void closeCoopLobby();
    void startClientConnecting(const std::string& address);
    void stopClientConnecting();
    void disconnectCoopToTitle(const std::string& statusMsg, bool openLobby = false);
    void stopCoopNetworking(bool sendNotice);

    bool isConnectedServerLobby() const noexcept;
    void seedInitialLobbyState();
    void applyIncomingLobbyState(const NetLobbyState& incoming);

    void tickCoopLobby(float dt);
    void tickCoopClient(float dt, const PlayerInput& localInput);
    void processVoiceTick(float dt, bool walkieHeld);
    void handlePeerDisconnectIfNeeded();
    void holdCoopClientForReconnect(float dt);

    void applyWorldSnapshotOnClient(const NetWorldSnapshot& snap,
                                    GameSession& targetSession,
                                    bool preserveLocalPause,
                                    bool playLocalAudio);
    void interpolateClientEntities(float dt);
    void handleClientReliableEvent(const NetReliableEvent& ev);

    CoopUiState buildCoopUiState() const;

    void pollEvents();
    void handleUiAction(const UiAction& action);
    PlayerInput sampleStepInput(bool consumeTransient);
    void clearPendingInputs() noexcept;
    void resetCoopRuntimeSync() noexcept;
    void syncRelativeMouseMode();
    void syncTextInputMode();
    void refreshWindowSizes();

    // AppPersistence.cpp
    void loadPersistentData(const ApplicationConfig& config);
    void savePersistentDataIfChanged();
    std::string persistableSettings() const;
    void beginRecordedRun();
    void observeRunOutcome(); // records a finished run exactly once

    // AppInput.cpp
    void pauseFromInput();
    void triggerAction(InputAction action);
    bool isActionHeld(InputAction action) const;
    void handleGamepadEvent(const SDL_Event& event);
    void updateGamepad(float frameDt);
    void sendMenuKey(SDL_Scancode scancode);
    void sendCursorEvent(SDL_EventType type);

    void renderCurrentFrame(float renderDt);
    bool captureFramebufferBmp(const std::string& filePath) const;

    SDL_Window* window_ = nullptr;
    SDL_GLContext glContext_ = nullptr;

    int windowW_ = 1280;
    int windowH_ = 720;
    int pixelW_ = 1280;
    int pixelH_ = 720;

    GameSettings settings_{};
    GameSession session_{};
    Renderer renderer_{};
    UiOverlay ui_{};
    AudioEngine audio_{};
    VoiceChat voiceChat_{};
    CoopPeer peer_{};
    LanDiscovery lanDiscovery_{};

    // Persistent audio loop handles
    int ambientLoop_ = -1;
    int heartbeatLoop_ = -1;
    int breathingLoop_ = -1;
    int exitAlarmLoop_ = -1;
    int sentinelGrowlLoop_ = -1;

    // Input latches between OS events and fixed-timestep ticks
    float pendingMouseDx_ = 0.0f;
    float pendingMouseDy_ = 0.0f;
    bool pendingInteract_ = false;
    bool pendingFlashlight_ = false;
    bool pendingGlowstick_ = false;
    bool pendingRadioPing_ = false;
    bool pendingDecoy_ = false;
    bool pendingFlashbang_ = false;

    // Gamepad and its virtual menu cursor (viewport pixels)
    GamepadInput pad_{};
    bool gamepadActive_ = false; // last used device
    float cursorX_ = 0.0f;
    float cursorY_ = 0.0f;

    // Persistence & run records
    RunRecords records_{};
    RunOutcomeTracker runTracker_{};
    std::filesystem::path settingsPath_;
    std::filesystem::path recordsPath_;
    std::string savedSettingsText_;
    std::string savedJoinAddress_;
    float saveDebounce_ = 0.0f;
    bool persist_ = false;
    bool saveWarned_ = false;
    bool recordsSaveFailed_ = false;

    // Dedicated-Server Co-op lobby & networking state
    bool inCoopLobby_ = false;
    Difficulty coopDifficulty_ = Difficulty::Medium;
    ChallengeMode coopChallengeMode_ = DEFAULT_CHALLENGE_MODE;
    uint64_t coopSeed_ = 0;
    bool coopAutoRandomSeed_ = true;
    std::string coopJoinAddress_ = "127.0.0.1:7777";
    std::string coopStatusText_;
    PeerConnectionState prevPeerConnState_ = PeerConnectionState::Disconnected;

    NetLobbyState lobbyState_{};
    bool hasLobbyState_ = false;
    bool hasSyncedLobbyConfig_ = false;
    uint8_t lastSyncedLobbyDiff_ = 1;
    uint8_t lastSyncedLobbyMode_ = static_cast<uint8_t>(DEFAULT_CHALLENGE_MODE);
    uint64_t lastSyncedLobbySeed_ = 0;
    bool lastSyncedLobbyAutoRandom_ = true;

    // Symmetric Co-op Client net tick sync & interpolation state
    uint32_t netClientInputSeq_ = 0;
    uint32_t netVoiceSeq_ = 0;
    uint32_t appliedSnapshotsCount_ = 0;
    bool receivedRadioPing_ = false;
    float clientInputSendAccum_ = 0.0f;
    uint16_t netPendingClientInputFlags_ = 0;

    bool awaitingResync_ = false;          // Link lost mid-match; waiting for the server's StartRun.
    bool restoreViewFromSnapshot_ = false; // First snapshot after a resume restores position and view.
    bool hasRemoteInterp_ = false;
    glm::vec3 interpRemotePos_{0.0f};
    float interpRemoteYaw_ = 0.0f;
    float interpRemotePitch_ = 0.0f;
    bool prevRemoteWalkieActive_ = false;
    float clientFlashlightPredictGrace_ = 0.0f;
    std::vector<MonsterInterpTarget> interpMonsters_;

    bool relativeMouseActive_ = false;
    bool textInputActive_ = false;
    bool running_ = false;
    bool initialized_ = false;

    float smoothedFps_ = 60.0f;
};

} // namespace horror

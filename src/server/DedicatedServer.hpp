#pragma once

#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "gameplay/GameSession.hpp"
#include "net/DedicatedNetHost.hpp"
#include "net/LanDiscovery.hpp"
#include "net/NetProtocol.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace horror {

struct ServerConfig {
    uint16_t port = DEFAULT_COOP_PORT;
    Difficulty defaultDifficulty = Difficulty::Medium;
    ChallengeMode defaultChallengeMode = DEFAULT_CHALLENGE_MODE;
    uint64_t fixedSeed = 0; // 0 = roll a fresh random seed per run
    std::string serverName = "SECTOR-NULL-SRV";
    bool advertiseLan = true;
    uint16_t lanDiscoveryPort = DEFAULT_LAN_DISCOVERY_PORT;
    bool smokeTest = false;
};

class DedicatedServer {
public:
    static constexpr float FIXED_DT = 1.0f / 60.0f;
    static constexpr float LOBBY_BROADCAST_INTERVAL_SEC = 0.25f;   // 4 Hz
    static constexpr float WORLD_SNAPSHOT_INTERVAL_SEC = 1.0f / 25.0f; // 25 Hz

    enum class ServerState : uint8_t {
        Lobby = 0,
        InMatch = 1
    };

    DedicatedServer() = default;
    ~DedicatedServer();

    DedicatedServer(const DedicatedServer&) = delete;
    DedicatedServer& operator=(const DedicatedServer&) = delete;

    bool init(const ServerConfig& config);
    void shutdown();

    // Advances server networking and simulation by dt seconds (usable in unit tests & 60Hz loop).
    void step(float dt);

    // Runs blocking 60Hz steady_clock loop until SIGINT/SIGTERM or requestStop().
    int run();

    // Process-wide stop request hook for POSIX SIGINT/SIGTERM handlers.
    static void requestStop() noexcept;
    static void clearStopRequest() noexcept;
    static bool stopRequested() noexcept;

    // Packs an authoritative NetWorldSnapshot from a headless GameSession.
    static NetWorldSnapshot packWorldSnapshot(const GameSession& session, uint32_t tick);

    // State & diagnostic getters.
    bool isRunning() const noexcept { return initialized_ && netHost_.isRunning(); }
    uint16_t boundPort() const noexcept { return netHost_.localPort(); }
    ServerState serverState() const noexcept { return state_; }
    int connectedPlayers() const noexcept { return netHost_.connectedCount(); }
    uint64_t currentSeed() const noexcept { return lobbySeed_; }
    Difficulty currentDifficulty() const noexcept { return difficulty_; }
    ChallengeMode currentChallengeMode() const noexcept { return challengeMode_; }
    bool autoRandomSeed() const noexcept { return autoRandomSeed_; }
    uint32_t snapshotTick() const noexcept { return netSnapshotTick_; }

    NetLobbyState buildLobbyState() const;

    const GameSession& session() const noexcept { return session_; }
    GameSession& session() noexcept { return session_; }
    const DedicatedNetHost& netHost() const noexcept { return netHost_; }
    DedicatedNetHost& netHost() noexcept { return netHost_; }

private:
    struct SlotInputState {
        bool hasReceivedInput = false;
        float timeSinceInput = 0.0f;
        NetClientInput latestNetInput{};
        uint16_t pendingEdgeFlags = 0;

        float recentVoiceRms = 0.0f;
        bool recentVoiceWalkie = false;
        float voiceHoldTimer = 0.0f;

        void reset() noexcept {
            hasReceivedInput = false;
            timeSinceInput = 0.0f;
            latestNetInput = NetClientInput{};
            pendingEdgeFlags = 0;
            recentVoiceRms = 0.0f;
            recentVoiceWalkie = false;
            voiceHoldTimer = 0.0f;
        }
    };

    void stepLobby(float dt);
    void stepInMatch(float dt);
    void startMatch();
    void returnToLobby(bool notifyClients);
    void updateLanBeacon();
    uint64_t rollRandomSeed();

    ServerConfig config_{};
    GameSettings settings_{};
    GameSession session_{};
    DedicatedNetHost netHost_{};
    LanDiscovery lanDiscovery_{};

    bool initialized_ = false;
    ServerState state_ = ServerState::Lobby;
    Difficulty difficulty_ = Difficulty::Medium;
    ChallengeMode challengeMode_ = DEFAULT_CHALLENGE_MODE;
    uint64_t lobbySeed_ = 1337;
    bool autoRandomSeed_ = true;
    uint64_t seedCounter_ = 1;

    float lobbyBroadcastAccum_ = 0.0f;
    float snapshotSendAccum_ = 0.0f;
    uint32_t netSnapshotTick_ = 0;
    GameState lastBroadcastGameState_ = GameState::Title;

    std::array<SlotInputState, DedicatedNetHost::MAX_SLOTS> slotInputs_{};
};

} // namespace horror

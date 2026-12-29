#pragma once

#include "ai/MonsterManager.hpp"
#include "core/Math.hpp"
#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "gameplay/Interactables.hpp"
#include "gameplay/NoiseBus.hpp"
#include "gameplay/Player.hpp"
#include "gameplay/RandomEvents.hpp"
#include "world/BunkerMap.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace horror {

inline constexpr float JUMPSCARE_DURATION_SEC = 1.4f;
inline constexpr float DUAL_CONSOLE_SYNC_WINDOW_SEC = 2.5f;
inline constexpr float DUAL_CONSOLE_SOLO_OVERRIDE_SEC = 6.0f;
inline constexpr float LORE_OVERLAY_DURATION_SEC = 4.8f;
inline constexpr float RUN_INTRO_DURATION_SEC = 5.2f;
inline constexpr float RUN_INTRO_SKIP_UNLOCK_SEC = 0.65f;

struct RunIntroData {
    std::string header;
    std::string line1;
    std::string line2;
    std::string line3;
};

inline constexpr float DECOY_BEEP_INTERVAL_SEC = 0.9f;
inline constexpr float DECOY_ACTIVE_SEC = 6.0f;
inline constexpr float FLASHBANG_FUSE_SEC = 1.2f;
inline constexpr float FLASHBANG_STUN_RADIUS = 7.0f;
inline constexpr float FLASHBANG_STUN_SEC = 3.5f;
inline constexpr float FLASHBANG_GLARE_RADIUS = 12.0f;
inline constexpr float FLASHBANG_GLARE_SEC = 2.0f;

// Matches NetReliableEventType numeric values for zero-friction network bridging.
enum class CoopEventType : uint8_t {
    RadioPing = 3,
    MimicFakePing = 4,
    MimicVoiceReplay = 5,
    PlayerDowned = 6,
    PlayerRevived = 7,
    PlayerDied = 8,
    CoreCollected = 9,
    VaultOpened = 10,
    ExitUnlocked = 11,
    JumpscareTrigger = 12,
    GameEnded = 13
};

struct CoopEventNotice {
    uint8_t type = 0;
    uint8_t actorId = 0;
    int16_t targetId = -1;
    glm::vec3 pos{0.0f};
    uint32_t param = 0;
    std::string text;
};

class GameSession {
public:
    GameSession();

    // Starts a fresh playable Singleplayer survival run with deterministic seed, map size & challenge mode.
    void startNewRun(uint64_t seed,
                     Difficulty diff,
                     ChallengeMode challengeMode = ChallengeMode::Nightmare);

    // Starts a fresh 2-player Co-op run.
    // assignedLocalPlayerIndex: 0 or 1 explicitly pins local slot (for symmetric Dedicated-Server clients);
    // < 0 keeps default P2P behavior (CoopHost -> 0, CoopClient -> 1).
    void startCoopRun(uint64_t seed,
                      Difficulty diff,
                      GameMode mode,
                      int assignedLocalPlayerIndex = -1,
                      ChallengeMode challengeMode = ChallengeMode::Nightmare);

    // Loads a deterministic bunker scene for the live 3D Title Screen background camera.
    void startTitleShowcase(uint64_t seed = 1337,
                            ChallengeMode challengeMode = DEFAULT_CHALLENGE_MODE);

    // Advances Singleplayer simulation by dt seconds (clamped internally for stability).
    void update(float dt, const PlayerInput& input, const GameSettings& settings);

    // Advances authoritative Co-op Host simulation for both players, Dual Consoles, Downed/Revive & Mimic AI.
    void updateCoopHost(float dt,
                        const PlayerInput& hostInput,
                        const PlayerInput& clientInput,
                        const GameSettings& settings);

    // Advances responsive Co-op Client local prediction for players_[1] between Host snapshots.
    void updateCoopClient(float dt,
                          const PlayerInput& localInput,
                          const GameSettings& settings);

    void setState(GameState newState);

    void showStatusBanner(const std::string& message, float durationSec = 3.5f);

    // Drains and returns all queued sound events emitted since the last call.
    std::vector<SoundEvent> consumeSoundEvents();

    // Const peek at queued sound events (useful for headless unit tests).
    const std::vector<SoundEvent>& soundEvents() const noexcept { return soundEvents_; }

    // Drains and returns all queued Co-op authoritative event notices for P2P broadcast / VoiceChat.
    std::vector<CoopEventNotice> consumeCoopEvents();

    // Const peek at queued Co-op events (useful for headless unit tests).
    const std::vector<CoopEventNotice>& coopEvents() const noexcept { return coopEvents_; }

    // Client-side helper to record an incoming reliable RadioPing / MimicFakePing notice on HUD.
    void notifyRadioPing(SectorId sector, bool isFake);

    // Client-side helper to trigger local Co-op jumpscare flash when downed by a monster.
    void triggerLocalCoopJumpscare(int monsterId, MonsterType type, const std::string& cause);

    // 0..1 white screen flash for the local player after a flashbang.
    float flashGlare() const noexcept;
    // Blinds the local player if they can see a detonation at pos (also used by co-op clients).
    void applyFlashbangGlare(const glm::vec3& pos);

    const RandomEventDirector& randomEvents() const noexcept { return randomEvents_; }
    RandomEventDirector& randomEvents() noexcept { return randomEvents_; }
    // Client side: mirror the server event and show its warning banner once.
    void syncRandomEvent(const RandomEventState& state);

    // Subsystem getters
    const BunkerMap& map() const noexcept { return map_; }
    BunkerMap& map() noexcept { return map_; }

    const WorldInteractables& interactables() const noexcept { return interactables_; }
    WorldInteractables& interactables() noexcept { return interactables_; }

    // Returns the local player (players_[0] in SP & CoopHost, players_[1] in CoopClient).
    const Player& player() const noexcept { return localPlayer(); }
    Player& player() noexcept { return localPlayer(); }

    const Player& localPlayer() const noexcept {
        return players_[static_cast<std::size_t>(localPlayerIndex_)];
    }
    Player& localPlayer() noexcept {
        return players_[static_cast<std::size_t>(localPlayerIndex_)];
    }

    const Player& remotePlayer() const noexcept {
        return players_[static_cast<std::size_t>(1 - localPlayerIndex_)];
    }
    Player& remotePlayer() noexcept {
        return players_[static_cast<std::size_t>(1 - localPlayerIndex_)];
    }

    const Player& player(int idx) const noexcept {
        const std::size_t i = static_cast<std::size_t>((idx <= 0) ? 0 : 1);
        return players_[i];
    }
    Player& player(int idx) noexcept {
        const std::size_t i = static_cast<std::size_t>((idx <= 0) ? 0 : 1);
        return players_[i];
    }

    const MonsterManager& monsters() const noexcept { return monsters_; }
    MonsterManager& monsters() noexcept { return monsters_; }

    const NoiseBus& noiseBus() const noexcept { return noiseBus_; }
    NoiseBus& noiseBus() noexcept { return noiseBus_; }

    // Mode & player index accessors
    GameMode mode() const noexcept { return mode_; }
    bool isCoop() const noexcept { return mode_ != GameMode::Singleplayer; }
    int localPlayerIndex() const noexcept { return localPlayerIndex_; }
    int remotePlayerIndex() const noexcept { return 1 - localPlayerIndex_; }

    // Run & state getters
    GameState state() const noexcept { return state_; }
    Difficulty difficulty() const noexcept { return difficulty_; }
    ChallengeMode challengeMode() const noexcept { return challengeMode_; }
    const BalanceProfile& balanceProfile() const noexcept { return balance_; }
    const DifficultyConfig& config() const noexcept { return config_; }
    uint64_t seed() const noexcept { return seed_; }

    float elapsedTime() const noexcept { return elapsedTime_; }
    float titleShowcaseTime() const noexcept { return titleShowcaseTime_; }
    float fearLevel() const noexcept { return fearLevel_; }
    float playerFearLevel(int idx) const noexcept {
        return playerFearLevels_[static_cast<std::size_t>((idx <= 0) ? 0 : 1)];
    }

    float jumpscareTimer() const noexcept { return jumpscareTimer_; }
    float jumpscareDuration() const noexcept { return JUMPSCARE_DURATION_SEC; }
    float jumpscareProgress() const noexcept;
    float jumpscareFlash() const noexcept;
    float damageVignette() const noexcept;
    int jumpscareMonsterId() const noexcept { return jumpscareMonsterId_; }
    MonsterType jumpscareMonsterType() const noexcept { return jumpscareMonsterType_; }
    const Monster* jumpscareMonster() const noexcept;
    bool isLocalCoopJumpscareActive() const noexcept { return localCoopJumpscareTimer_ > 0.0f; }
    float localCoopJumpscareProgress() const noexcept;

    const std::string& deathCause() const noexcept { return deathCause_; }
    const std::string& interactPrompt() const noexcept { return interactPrompt_; }
    const InteractTarget& currentInteractTarget() const noexcept { return currentInteractTarget_; }
    const std::string& statusBanner() const noexcept { return statusBanner_; }
    float statusBannerTimer() const noexcept { return statusBannerTimer_; }

    // Headless cryptic run-start VHS intro sequence
    bool isIntroActive() const noexcept { return introTimer_ > 0.0f && state_ == GameState::Playing; }
    float introElapsed() const noexcept {
        return isIntroActive()
                   ? clamp(RUN_INTRO_DURATION_SEC - introTimer_, 0.0f, RUN_INTRO_DURATION_SEC)
                   : RUN_INTRO_DURATION_SEC;
    }
    float introProgress() const noexcept {
        return clamp(introElapsed() / RUN_INTRO_DURATION_SEC, 0.0f, 1.0f);
    }
    float introDuration() const noexcept { return RUN_INTRO_DURATION_SEC; }
    const RunIntroData& introData() const noexcept { return introData_; }
    bool canSkipIntro() const noexcept {
        return isIntroActive() && introElapsed() >= RUN_INTRO_SKIP_UNLOCK_SEC;
    }
    void skipIntro() noexcept;

    // Non-blocking cryptic VHS environmental lore overlay (never pauses or steals controls)
    const std::string& loreOverlayLine1() const noexcept { return loreOverlayLine1_; }
    const std::string& loreOverlayLine2() const noexcept { return loreOverlayLine2_; }
    float loreOverlayTimer() const noexcept { return loreOverlayTimer_; }
    float loreOverlayDuration() const noexcept { return LORE_OVERLAY_DURATION_SEC; }
    LorePropType loreOverlayPropType() const noexcept { return loreOverlayPropType_; }
    bool hasLoreOverlay() const noexcept { return loreOverlayTimer_ > 0.0f && !loreOverlayLine1_.empty(); }

    int coresCollected() const noexcept { return coresCollected_; }
    int coresRequired() const noexcept { return coresRequired_; }
    bool isExitUnlocked() const noexcept { return interactables_.exitGate().unlocked; }

    SectorId currentSector() const noexcept;
    float nearestMonsterDistance() const noexcept { return nearestMonsterDistance_; }
    bool anyMonsterChasing() const noexcept { return anyMonsterChasing_; }

    // Co-op HUD & subtle Mimic tell accessors
    SectorId lastRadioPingSector() const noexcept { return lastRadioPingSector_; }
    float lastRadioPingAge() const noexcept { return lastRadioPingAge_; }
    bool lastRadioPingWasFake() const noexcept { return lastRadioPingWasFake_; }
    float revivePromptProgress() const noexcept { return revivePromptProgress_; }
    float consolePromptProgress() const noexcept { return consolePromptProgress_; }
    float mimicGlitchFactor() const noexcept { return mimicGlitchFactor_; }

    // Snapshot / sync setters for Co-op Client reconciliation
    void setPlayerFearLevel(int idx, float fear) noexcept;
    void setCoresCollected(int count) noexcept;
    void setElapsedTime(float seconds) noexcept { elapsedTime_ = seconds; }
    void setDeathCause(const std::string& cause) { deathCause_ = cause; }

private:
    void handleInteraction(const std::vector<bool>& closedDoorMask);
    void handleCoopInteraction(int playerIdx, const std::vector<bool>& closedDoorMask);
    void updateCoopVoiceAndRadio(float dt,
                                 const std::array<PlayerInput, 2>& inputs,
                                 const GameSettings& settings);
    void updateCoopDownedAndRevive(float dt,
                                   const std::array<PlayerInput, 2>& inputs,
                                   const std::vector<bool>& closedDoorMask);
    void updateCoopDualConsoles(float dt,
                                const std::array<PlayerInput, 2>& inputs,
                                const std::vector<bool>& closedDoorMask);
    void refreshCoopLocalHudAndMimicTell(const std::vector<bool>& closedDoorMask);
    void triggerJumpscare(const MonsterUpdateResult& catchInfo);
    void updateJumpscare(float dt);
    void updateTitleShowcase(float dt);
    void resetLoreState(uint64_t seed);
    void initRunIntro(uint64_t seed, bool isCoopRun);
    void tickRunIntro(float dt);
    void clearRunIntro() noexcept;
    void inspectLoreClue(int clueId);
    void updateLoreOverlay(float dt);
    void updateAmbientLoreAudio(float dt);
    void updateThrowables(float dt);
    void updateRandomEvents(float dt);
    void resetGadgetState();

    BunkerMap map_;
    WorldInteractables interactables_;
    std::array<Player, 2> players_;
    MonsterManager monsters_;
    RandomEventDirector randomEvents_;
    float glareTimer_ = 0.0f;
    float watcherScrapePhase_ = 0.0f;
    float clientSirenTimer_ = 0.0f;
    NoiseBus noiseBus_;

    GameMode mode_ = GameMode::Singleplayer;
    int localPlayerIndex_ = 0;

    GameState state_ = GameState::Title;
    Difficulty difficulty_ = Difficulty::Medium;
    ChallengeMode challengeMode_ = DEFAULT_CHALLENGE_MODE;
    BalanceProfile balance_ = getBalanceProfile(DEFAULT_CHALLENGE_MODE);
    DifficultyConfig config_ = getDifficultyConfig(Difficulty::Medium);
    uint64_t seed_ = 1337;

    float elapsedTime_ = 0.0f;
    float titleShowcaseTime_ = 0.0f;
    float fearLevel_ = 0.0f;
    std::array<float, 2> playerFearLevels_{0.0f, 0.0f};

    float jumpscareTimer_ = 0.0f;
    int jumpscareMonsterId_ = -1;
    MonsterType jumpscareMonsterType_ = MonsterType::Sentinel;
    glm::vec3 jumpscareStartMonsterPos_{0.0f};
    glm::vec3 jumpscareTargetMonsterPos_{0.0f};
    float localCoopJumpscareTimer_ = 0.0f;

    std::string deathCause_;
    std::string interactPrompt_;
    InteractTarget currentInteractTarget_{};
    std::string statusBanner_;
    float statusBannerTimer_ = 0.0f;

    float introTimer_ = 0.0f;
    RunIntroData introData_{};
    std::string pendingIntroBanner_;
    float pendingIntroBannerDuration_ = 0.0f;

    std::string loreOverlayLine1_;
    std::string loreOverlayLine2_;
    float loreOverlayTimer_ = 0.0f;
    LorePropType loreOverlayPropType_ = LorePropType::BrokenTerminal;
    Rng ambientLoreRng_{0x4D4F525345303039ULL};
    float ambientLoreTimer_ = 90.0f;
    int ambientLoreTriggers_ = 0;

    int coresCollected_ = 0;
    int coresRequired_ = 4;
    float nearestMonsterDistance_ = 999.0f;
    bool anyMonsterChasing_ = false;

    // Co-op radio, revive, console & Mimic UI state
    SectorId lastRadioPingSector_ = SectorId::SectorA;
    float lastRadioPingAge_ = 999.0f;
    bool lastRadioPingWasFake_ = false;
    std::array<float, 2> radioPingCooldown_{0.0f, 0.0f};
    std::array<bool, 2> prevWalkieActive_{false, false};
    std::array<float, 2> walkieNoiseTimer_{0.0f, 0.0f};
    float revivePromptProgress_ = 0.0f;
    float consolePromptProgress_ = 0.0f;
    float mimicGlitchFactor_ = 0.0f;

    glm::vec3 showcaseBasePos_{0.0f};
    float showcaseBaseYaw_ = 0.0f;

    std::vector<SoundEvent> soundEvents_;
    std::vector<CoopEventNotice> coopEvents_;
};

} // namespace horror

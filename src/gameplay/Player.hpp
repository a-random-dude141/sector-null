#pragma once

#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "gameplay/Interactables.hpp"
#include "gameplay/NoiseBus.hpp"
#include "world/BunkerMap.hpp"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <vector>

namespace horror {

inline constexpr float PLAYER_WALK_SPEED = 3.4f;
inline constexpr float PLAYER_SPRINT_SPEED = 6.0f;
inline constexpr float PLAYER_CROUCH_SPEED = 1.85f;

inline constexpr float PLAYER_STAMINA_MAX = 100.0f;
inline constexpr float PLAYER_STAMINA_DRAIN = 24.0f;
inline constexpr float PLAYER_STAMINA_REGEN = 16.0f;
inline constexpr float PLAYER_STAMINA_REGEN_DELAY = 1.1f;
inline constexpr float PLAYER_STAMINA_EXHAUST_RECOVERY = 20.0f;

inline constexpr float PLAYER_LOCKER_MAX_YAW_OFFSET_DEG = 38.0f;
inline constexpr float PLAYER_LOCKER_MAX_PITCH_DEG = 22.0f;
inline constexpr float PLAYER_MAX_PITCH_DEG = 82.0f;

inline constexpr float PLAYER_DOWNED_DURATION = 60.0f;
inline constexpr float PLAYER_REVIVE_DURATION = 4.0f;
inline constexpr float PLAYER_REVIVE_GRACE_DURATION = 2.5f;
inline constexpr float PLAYER_DISTRESS_BEEP_INTERVAL = 3.0f;

struct PlayerInput {
    float forward = 0.0f;           // +1 forward (W), -1 backward (S)
    float right = 0.0f;             // +1 right (D), -1 left (A)
    float mouseDeltaX = 0.0f;
    float mouseDeltaY = 0.0f;
    bool sprint = false;
    bool crouch = false;
    bool interactPressed = false;
    bool flashlightPressed = false;
    bool glowstickPressed = false;
    bool interactHeld = false;
    bool radioPingPressed = false;
    bool walkieTalkieHeld = false;
    bool decoyPressed = false;      // throw noise decoy
    bool flashbangPressed = false;  // throw flashbang
    float voiceLevel = 0.0f;
};

class Player {
public:
    void init(const BunkerMap& map,
              const DifficultyConfig& config,
              ChallengeMode challengeMode = ChallengeMode::Nightmare);
    void initAtSpawn(const BunkerMap& map,
                     const DifficultyConfig& config,
                     const glm::vec3& spawnPos,
                     int playerIndex,
                     bool isCoop = true,
                     ChallengeMode challengeMode = ChallengeMode::Nightmare);

    void update(float dt,
                const PlayerInput& input,
                const GameSettings& settings,
                const BunkerMap& map,
                WorldInteractables& interactables,
                const std::vector<bool>& closedDoorMask,
                NoiseBus& noiseBus,
                std::vector<SoundEvent>& soundEvents);

    void updateFlashlightFlicker(float dt, float fearLevel, float elapsedTime);

    void enterLocker(LockerRuntime& locker,
                     bool witnessed,
                     NoiseBus& noiseBus,
                     std::vector<SoundEvent>& soundEvents);

    void exitLocker(LockerRuntime& locker,
                    NoiseBus& noiseBus,
                    std::vector<SoundEvent>& soundEvents);

    void forceExitLockerOnKill(LockerRuntime* locker = nullptr);

    // Singleplayer multi-hit & safe recovery helpers (1-hit fatal on Nightmare, 2 on Normal, 3 on Easy)
    // Returns true if the hit is fatal (0 HP), false if the player survived with escape adrenaline.
    bool applySingleplayerHit(LockerRuntime* locker = nullptr);
    // Advances safe-recovery timer while injured and out of danger. Returns true when healed +1 HP.
    bool tickSingleplayerRecovery(float dt, bool safeFromMonsters);

    // Co-op Downed / Revive / Spectator lifecycle helpers
    void enterDowned(LockerRuntime* locker = nullptr);
    void revive();
    void enterDeadSpectator();

    // Smooth Client snapshot synchronization helper
    void setNetworkState(const glm::vec3& pos,
                         float yawRad,
                         float pitchRad,
                         float eyeHeightVal,
                         PlayerLifeState lifeStateVal,
                         float downedTimerVal,
                         float reviveProgressVal,
                         float batteryVal,
                         float staminaVal,
                         float flashlightFlickerVal,
                         int glowsticksVal,
                         bool flashlightOnVal,
                         bool crouchingVal,
                         bool sprintingVal,
                         bool inLockerVal,
                         int activeLockerIdVal,
                         bool heavyBreathingVal,
                         bool walkieActiveVal,
                         bool talkingVal,
                         bool exhaustedVal,
                         bool smoothReconcileLocal = false,
                         float maxLocalDrift = 0.75f);

    void addBattery(float percent);
    void addGlowsticks(int count);
    // Throwable inventory, clamped to 0..MAX_THROWABLES_PER_TYPE.
    void setThrowables(int decoys, int flashbangs) noexcept;

    // Snag-free circle-vs-AABB collision solver against walls and closed doors.
    static glm::vec3 resolveCircleCollision(const glm::vec3& position,
                                            float radius,
                                            const BunkerMap& map,
                                            const WorldInteractables& interactables,
                                            const std::vector<bool>& closedDoorMask);

    // Camera & orientation helpers (Right-handed Y-up OpenGL)
    glm::vec3 eyePosition() const noexcept;
    glm::vec3 forwardDir() const noexcept;
    glm::vec3 forwardDirXZ() const noexcept;
    glm::vec3 rightDir() const noexcept;
    glm::vec3 upDir() const noexcept;
    glm::mat4 viewMatrix() const noexcept;
    glm::vec3 flashlightOrigin() const noexcept;
    glm::vec3 flashlightDir() const noexcept;

    // State getters
    const glm::vec3& position() const noexcept { return position_; }
    const glm::vec3& velocity() const noexcept { return velocity_; }
    float yaw() const noexcept { return yaw_; }
    float pitch() const noexcept { return pitch_; }
    float eyeHeight() const noexcept { return eyeHeight_; }

    float stamina() const noexcept { return stamina_; }
    bool isExhausted() const noexcept { return exhausted_; }
    bool heavyBreathing() const noexcept { return heavyBreathing_; }
    bool isSprinting() const noexcept { return sprinting_; }
    bool isCrouching() const noexcept { return crouching_; }

    bool flashlightOn() const noexcept { return flashlightOn_; }
    float battery() const noexcept { return battery_; }
    float flashlightFlicker() const noexcept { return flashlightFlicker_; }
    float batteryDrainPerSec() const noexcept { return batteryDrainPerSec_; }
    bool emergencyLightActive() const noexcept;

    int health() const noexcept { return health_; }
    int maxHealth() const noexcept { return maxHealth_; }
    bool isInjured() const noexcept { return health_ > 0 && health_ < maxHealth_; }
    float hitGraceTimer() const noexcept { return hitGraceTimer_; }
    float adrenalineBoostTimer() const noexcept { return adrenalineBoostTimer_; }
    float damageFlashTimer() const noexcept { return damageFlashTimer_; }
    float safeHealTimer() const noexcept { return safeHealTimer_; }
    const BalanceProfile& balanceProfile() const noexcept { return balance_; }

    int glowsticks() const noexcept { return glowsticks_; }
    int decoys() const noexcept { return decoys_; }
    int flashbangs() const noexcept { return flashbangs_; }

    bool inLocker() const noexcept { return inLocker_; }
    int activeLockerId() const noexcept { return activeLockerId_; }
    bool seenEnteringLocker() const noexcept { return seenEnteringLocker_; }
    float lockerMask() const noexcept { return lockerMask_; }

    // Co-op life state, voice & identity getters
    PlayerLifeState lifeState() const noexcept { return lifeState_; }
    bool isAlive() const noexcept { return lifeState_ == PlayerLifeState::Alive; }
    bool isDowned() const noexcept { return lifeState_ == PlayerLifeState::Downed; }
    bool isDeadSpectator() const noexcept { return lifeState_ == PlayerLifeState::DeadSpectator; }
    float downedTimer() const noexcept { return downedTimer_; }
    float reviveProgress() const noexcept { return reviveProgress_; }
    bool walkieTalkieActive() const noexcept { return walkieTalkieActive_; }
    bool talking() const noexcept { return talking_; }
    float voiceNoiseCooldown() const noexcept { return voiceNoiseCooldown_; }
    float distressBeepTimer() const noexcept { return distressBeepTimer_; }
    float reviveGraceTimer() const noexcept { return reviveGraceTimer_; }
    int playerIndex() const noexcept { return playerIndex_; }

    // Setters useful for showcase camera, jumpscare framing, net sync, and deterministic tests
    void setPosition(const glm::vec3& pos) noexcept { position_ = pos; }
    void setYawPitch(float yawRad, float pitchRad) noexcept;
    void setLookDirection(const glm::vec3& dir) noexcept;
    void setFlashlightOn(bool on) noexcept;
    void setBattery(float percent) noexcept;
    void setCrouching(bool crouch) noexcept;
    void setSeenEnteringLocker(bool seen) noexcept { seenEnteringLocker_ = seen; }
    void setLifeState(PlayerLifeState state) noexcept { lifeState_ = state; }
    void setDownedTimer(float seconds) noexcept { downedTimer_ = seconds; }
    void setReviveProgress(float progress) noexcept;
    void setWalkieTalkieActive(bool active) noexcept { walkieTalkieActive_ = active; }
    void setTalking(bool talking) noexcept { talking_ = talking; }
    void setVoiceNoiseCooldown(float seconds) noexcept { voiceNoiseCooldown_ = seconds; }
    void setReviveGraceTimer(float seconds) noexcept { reviveGraceTimer_ = seconds; }
    void setPlayerIndex(int idx) noexcept { playerIndex_ = idx; }
    void setGlowsticks(int count) noexcept { glowsticks_ = std::max(0, count); }
    void setStamina(float value) noexcept;
    void setFlashlightFlicker(float value) noexcept { flashlightFlicker_ = value; }
    void setLockerStateDirect(bool inLockerVal, int lockerId) noexcept;

private:
    glm::vec3 position_{0.0f};
    glm::vec3 velocity_{0.0f};
    float yaw_ = 0.0f;
    float pitch_ = 0.0f;
    float eyeHeight_ = PLAYER_EYE_HEIGHT_STAND;
    float headBobPhase_ = 0.0f;
    float headBobOffset_ = 0.0f;

    float stamina_ = PLAYER_STAMINA_MAX;
    float staminaRegenTimer_ = 0.0f;
    bool exhausted_ = false;
    bool heavyBreathing_ = false;
    bool sprinting_ = false;
    bool crouching_ = false;

    float stepDistanceAccum_ = 0.0f;
    bool stepSideToggle_ = false;

    bool flashlightOn_ = true;
    float battery_ = 100.0f;
    float batteryDrainPerSec_ = 0.75f;
    float flashlightFlicker_ = 1.0f;
    float flickerClock_ = 0.0f;

    int glowsticks_ = 10;
    int decoys_ = 1;
    int flashbangs_ = 0;

    bool inLocker_ = false;
    int activeLockerId_ = -1;
    bool seenEnteringLocker_ = false;
    float lockerBaseYaw_ = 0.0f;
    float lockerMask_ = 0.0f;

    PlayerLifeState lifeState_ = PlayerLifeState::Alive;
    float downedTimer_ = 0.0f;
    float reviveProgress_ = 0.0f;
    bool walkieTalkieActive_ = false;
    bool talking_ = false;
    float voiceNoiseCooldown_ = 0.0f;
    float distressBeepTimer_ = 0.0f;
    float reviveGraceTimer_ = 0.0f;
    int playerIndex_ = 0;
    bool useCoopGlowstickColor_ = false;

    BalanceProfile balance_ = getBalanceProfile(ChallengeMode::Nightmare);
    int health_ = 1;
    int maxHealth_ = 1;
    float hitGraceTimer_ = 0.0f;
    float adrenalineBoostTimer_ = 0.0f;
    float damageFlashTimer_ = 0.0f;
    float safeHealTimer_ = 0.0f;
};

} // namespace horror

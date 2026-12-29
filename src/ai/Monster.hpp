#pragma once

#include "core/Types.hpp"
#include "gameplay/NoiseBus.hpp"
#include "gameplay/Player.hpp"
#include "world/BunkerMap.hpp"

#include <cmath>
#include <cstddef>
#include <glm/vec3.hpp>
#include <vector>

namespace horror {

inline constexpr float MONSTER_RADIUS = 0.36f;
inline constexpr float MONSTER_KILL_DISTANCE = 0.95f;

inline constexpr float SENTINEL_VISION_HALF_ANGLE_DEG = 47.5f; // ~95 deg full cone
inline constexpr float SENTINEL_VISION_FLASHLIGHT_STAND = 16.0f;
inline constexpr float SENTINEL_VISION_FLASHLIGHT_CROUCH = 12.5f;
inline constexpr float SENTINEL_VISION_DARK_STAND = 8.5f;
inline constexpr float SENTINEL_VISION_DARK_CROUCH = 5.5f;
inline constexpr float SENTINEL_HEARING_SCALE = 0.65f;
inline constexpr float SENTINEL_ALERT_DURATION = 0.35f;
inline constexpr float SENTINEL_SEARCH_DURATION = 6.0f;

inline constexpr float LISTENER_VISION_FLASHLIGHT_RANGE = 2.2f;
inline constexpr float LISTENER_PROXIMITY_RANGE = 1.15f;
inline constexpr float LISTENER_HEARING_SCALE = 1.15f;
inline constexpr float LISTENER_ALERT_DURATION = 0.45f;
inline constexpr float LISTENER_SEARCH_DURATION = 5.0f;

inline constexpr float WATCHER_SIGHT_RANGE = 18.0f;          // notice radius with line of sight
inline constexpr float WATCHER_HEAR_RADIUS = 14.0f;          // notices players this close through walls
inline constexpr float WATCHER_OBSERVE_RANGE = 22.0f;
inline constexpr float WATCHER_OBSERVE_HALF_ANGLE_DEG = 52.0f; // ~ horizontal half FOV
inline constexpr float WATCHER_HYSTERESIS_DEG = 6.0f;
inline constexpr float WATCHER_STARE_LIMIT_SEC = 12.0f;
inline constexpr float WATCHER_DORMANT_SEC = 8.0f;

inline constexpr float MIMIC_LURE_SPEED = 3.1f;
inline constexpr float MIMIC_CHASE_SPEED = 5.4f;
inline constexpr float MIMIC_REVEAL_DURATION = 0.45f;
inline constexpr float MIMIC_UNMASK_CLOSE_DIST = 3.8f;
inline constexpr float MIMIC_UNMASK_FLASHLIGHT_DIST = 11.0f;
inline constexpr float MIMIC_UNMASK_STARE_TIME = 2.2f;
inline constexpr float MIMIC_REDISGUISE_OUT_OF_SIGHT_TIME = 8.0f;
inline constexpr float MIMIC_SEARCH_DURATION = 6.5f;
inline constexpr float MIMIC_VISION_FLASHLIGHT_RANGE = 15.0f;
inline constexpr float MIMIC_VISION_DARK_RANGE = 11.0f;
inline constexpr float MIMIC_VISION_HALF_ANGLE_DEG = 55.0f;
inline constexpr float MIMIC_HEARING_SCALE = 0.85f;

struct Monster {
    int id = -1;
    MonsterType type = MonsterType::Sentinel;
    MonsterState state = MonsterState::Patrol;
    bool active = false;
    int activationWave = 0;

    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    float yaw = 0.0f; // OpenGL mesh yaw around +Y: forwardDir = (sin(yaw), 0, cos(yaw))

    glm::vec3 targetPos{0.0f};
    glm::vec3 lastKnownPlayerPos{0.0f};
    int targetLockerId = -1;

    std::vector<GridCoord> path;
    std::size_t pathIndex = 0;
    float repathTimer = 0.0f;
    float stateTimer = 0.0f;
    float stunTimer = 0.0f;
    float stepTimer = 0.0f;
    float vocalTimer = 0.0f;

    float animPhase = 0.0f;
    float alertIntensity = 0.0f; // 0..1 visual intensity (eye glow / acoustic pulse)
    float headTwitch = 0.0f;     // radians, erratic head twitching for animation
    int breakingDoorId = -1;

    // Internal navigation / search bookkeeping
    int patrolWaypointIndex = -1;
    bool hasPatrolTarget = false;
    bool sawPlayerLastTick = false;
    float searchSubTimer = 0.0f;
    MonsterState preBreakState = MonsterState::Chase;

    // Mimic UNIT-09 & Co-op targeting fields
    bool mimicDisguised = false;
    bool mimicFlashlightOn = true;
    uint8_t mimicDisguisePlayerId = 1;
    float mimicRevealProgress = 0.0f;
    float mimicBaitTimer = 10.0f;
    float mimicGlowstickTimer = 18.0f;
    float mimicStareTimer = 0.0f;
    float mimicOutOfSightTimer = 0.0f;
    int targetPlayerIndex = 0;
    bool mimicNextBaitIsVoice = true;

    // Watcher UNIT-13 gaze bookkeeping
    bool observed = false;       // frozen by a player's gaze (with hysteresis)
    bool retreatPending = false; // relocate as soon as nobody is looking
    float observedTime = 0.0f;
    float unobservedTime = 1.0f;

    // Anti-camping & dispersion bookkeeping (unseen lockers & Co-op downed bodies)
    float campTimer = 0.0f;
    float disperseTimer = 0.0f;
    glm::vec3 avoidPos{0.0f};
    bool hasAvoidPos = false;

    glm::vec3 forwardDir() const noexcept {
        return glm::vec3(std::sin(yaw), 0.0f, std::cos(yaw));
    }

    float eyeHeight() const noexcept {
        if (type == MonsterType::Sentinel) return 2.05f;
        if (type == MonsterType::Listener) return 1.15f;
        if (type == MonsterType::Watcher) return 2.20f;
        return mimicDisguised ? 1.65f : 1.95f;
    }

    float hearingMultiplier() const noexcept {
        if (type == MonsterType::Sentinel) return SENTINEL_HEARING_SCALE;
        if (type == MonsterType::Listener) return LISTENER_HEARING_SCALE;
        return MIMIC_HEARING_SCALE;
    }

    static float sentinelVisionRange(
        bool flashlightOn,
        bool crouching,
        const BalanceProfile& balance = getBalanceProfile(ChallengeMode::Nightmare)) noexcept;

    // Evaluates archetype-specific visual detection (respecting unseen locker stealth & LOS).
    bool canSeePlayer(const Player& player,
                      const BunkerMap& map,
                      const std::vector<bool>& closedDoorMask,
                      const BalanceProfile& balance = getBalanceProfile(ChallengeMode::Nightmare)) const;

    // Evaluates archetype-specific acoustic detection for a NoiseEvent.
    bool canHearNoise(const NoiseEvent& evt,
                      float* outDistance = nullptr,
                      const BalanceProfile& balance = getBalanceProfile(ChallengeMode::Nightmare)) const noexcept;

    // Smoothly turns yaw toward a world XZ direction.
    void turnToward(const glm::vec3& dirXZ, float turnRateRadPerSec, float dt) noexcept;
};

} // namespace horror

#include "ai/Monster.hpp"

#include "core/Math.hpp"
#include "world/Pathfinder.hpp"

#include <algorithm>
#include <cmath>

namespace horror {

float Monster::sentinelVisionRange(bool flashlightOn,
                                     bool crouching,
                                     const BalanceProfile& balance) noexcept {
    float baseRange = SENTINEL_VISION_DARK_STAND;
    if (flashlightOn) {
        baseRange = crouching ? SENTINEL_VISION_FLASHLIGHT_CROUCH : SENTINEL_VISION_FLASHLIGHT_STAND;
    } else {
        baseRange = crouching ? SENTINEL_VISION_DARK_CROUCH : SENTINEL_VISION_DARK_STAND;
    }
    return baseRange * balance.visionScale;
}

bool Monster::canSeePlayer(const Player& player,
                           const BunkerMap& map,
                           const std::vector<bool>& closedDoorMask,
                           const BalanceProfile& balance) const {
    if (!active || stunTimer > 0.0f || !player.isAlive()) {
        return false;
    }

    // Core locker stealth rule: unseen player inside a locker is undetectable visually.
    if (player.inLocker() && !player.seenEnteringLocker()) {
        return false;
    }

    const glm::vec3 playerPos = player.position();
    const float dx = playerPos.x - pos.x;
    const float dz = playerPos.z - pos.z;
    const float dist = std::hypot(dx, dz);
    const bool brightFlashlight = player.flashlightOn() && !player.emergencyLightActive();

    if (type == MonsterType::Watcher) {
        return dist <= WATCHER_SIGHT_RANGE && Pathfinder::hasLineOfSight(map, closedDoorMask, pos, playerPos);
    }

    if (type == MonsterType::Listener) {
        // Listener is nearly blind: detects direct close flashlight or immediate body contact.
        const float maxRange = brightFlashlight
                                   ? std::max(LISTENER_PROXIMITY_RANGE,
                                              LISTENER_VISION_FLASHLIGHT_RANGE * balance.visionScale)
                                   : LISTENER_PROXIMITY_RANGE;
        if (dist > maxRange) {
            return false;
        }
        return Pathfinder::hasLineOfSight(map, closedDoorMask, pos, playerPos);
    }

    if (type == MonsterType::Mimic) {
        const float maxRange = (brightFlashlight
                                    ? MIMIC_VISION_FLASHLIGHT_RANGE
                                    : MIMIC_VISION_DARK_RANGE) *
                               balance.visionScale;
        if (dist > maxRange) {
            return false;
        }
        if (dist <= 1.6f) {
            return Pathfinder::hasLineOfSight(map, closedDoorMask, pos, playerPos);
        }
        const glm::vec3 fwd = forwardDir();
        const float invDist = 1.0f / std::max(dist, 1e-5f);
        const float dotVal = fwd.x * (dx * invDist) + fwd.z * (dz * invDist);
        const float minDot = std::cos(MIMIC_VISION_HALF_ANGLE_DEG * DEG_TO_RAD);
        if (dotVal < minDot) {
            return false;
        }
        return Pathfinder::hasLineOfSight(map, closedDoorMask, pos, playerPos);
    }

    // Sentinel ("UNIT-01"): vision cone + flashlight/crouch-dependent sight range.
    const float maxRange = sentinelVisionRange(brightFlashlight, player.isCrouching(), balance);
    if (dist > maxRange) {
        return false;
    }

    // Ultra-close physical proximity detection (even from behind) if unobstructed.
    if (dist <= LISTENER_PROXIMITY_RANGE) {
        return Pathfinder::hasLineOfSight(map, closedDoorMask, pos, playerPos);
    }

    const glm::vec3 fwd = forwardDir();
    const float invDist = 1.0f / std::max(dist, 1e-5f);
    const float dotVal = fwd.x * (dx * invDist) + fwd.z * (dz * invDist);
    const float minDot = std::cos(balance.sentinelVisionHalfAngleDeg * DEG_TO_RAD);
    if (dotVal < minDot) {
        return false;
    }

    return Pathfinder::hasLineOfSight(map, closedDoorMask, pos, playerPos);
}

bool Monster::canHearNoise(const NoiseEvent& evt,
                           float* outDistance,
                           const BalanceProfile& balance) const noexcept {
    if (!active || stunTimer > 0.0f || evt.radius <= 0.0f) {
        return false;
    }

    const float dist = distXZ(pos, evt.pos);
    if (outDistance != nullptr) {
        *outDistance = dist;
    }

    const bool isGadgetNoise = evt.type == NoiseType::DecoyBeep ||
                               evt.type == NoiseType::FlashbangBang ||
                               evt.type == NoiseType::AlarmSiren;

    if (type == MonsterType::Watcher) {
        return (isGadgetNoise || evt.loudness >= 0.6f) && dist <= evt.radius * 0.70f * balance.hearingScale;
    }

    if (type == MonsterType::Sentinel) {
        // Sentinel reacts moderately to loud noises (Sprint, Doors, CorePickup, LockerUse, loud Voice/Radio).
        const bool isLoudNoise =
            evt.type == NoiseType::SprintStep ||
            evt.type == NoiseType::DoorOpen ||
            evt.type == NoiseType::DoorSlam ||
            evt.type == NoiseType::CorePickup ||
            evt.type == NoiseType::LockerUse ||
            evt.type == NoiseType::VoiceLoud ||
            evt.type == NoiseType::WalkieTalkie ||
            evt.type == NoiseType::RadioPing ||
            evt.type == NoiseType::SoloOverrideAlarm;
        if (!isLoudNoise && !isGadgetNoise) {
            return false;
        }
        return dist <= evt.radius * SENTINEL_HEARING_SCALE * balance.hearingScale;
    }

    if (type == MonsterType::Mimic) {
        const bool isLoudNoise =
            evt.type == NoiseType::SprintStep ||
            evt.type == NoiseType::DoorSlam ||
            evt.type == NoiseType::CorePickup ||
            evt.type == NoiseType::VoiceLoud ||
            evt.type == NoiseType::WalkieTalkie ||
            evt.type == NoiseType::RadioPing ||
            evt.type == NoiseType::SoloOverrideAlarm;
        if (!isLoudNoise && !isGadgetNoise) {
            return false;
        }
        return dist <= evt.radius * MIMIC_HEARING_SCALE * balance.hearingScale;
    }

    // Listener ("SUBJECT-04"): acute hearing across all noise types, with dampened WalkStep on Easy/Normal.
    float effectiveScale = LISTENER_HEARING_SCALE * balance.hearingScale;
    if (evt.type == NoiseType::WalkStep) {
        effectiveScale *= balance.listenerWalkHearingScale;
    }
    return dist <= evt.radius * effectiveScale;
}

void Monster::turnToward(const glm::vec3& dirXZ, float turnRateRadPerSec, float dt) noexcept {
    const float len = std::hypot(dirXZ.x, dirXZ.z);
    if (len < 1e-5f || dt <= 0.0f) {
        return;
    }
    const float desiredYaw = std::atan2(dirXZ.x, dirXZ.z);
    const float diff = normalizeAngle(desiredYaw - yaw);
    const float maxStep = turnRateRadPerSec * dt;
    if (std::abs(diff) <= maxStep) {
        yaw = normalizeAngle(desiredYaw);
    } else {
        yaw = normalizeAngle(yaw + ((diff > 0.0f) ? maxStep : -maxStep));
    }
}

} // namespace horror

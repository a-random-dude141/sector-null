#include "gameplay/Player.hpp"

#include "core/Math.hpp"
#include "world/Pathfinder.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace horror {
namespace {

struct Aabb2D {
    float minX = 0.0f;
    float maxX = 0.0f;
    float minZ = 0.0f;
    float maxZ = 0.0f;
};

float distSqToAabb(float px, float pz, const Aabb2D& box) noexcept {
    const float cx = clamp(px, box.minX, box.maxX);
    const float cz = clamp(pz, box.minZ, box.maxZ);
    const float dx = px - cx;
    const float dz = pz - cz;
    return dx * dx + dz * dz;
}

void pushCircleOutOfAabb(float& px, float& pz, float radius, const Aabb2D& box) noexcept {
    const float closestX = clamp(px, box.minX, box.maxX);
    const float closestZ = clamp(pz, box.minZ, box.maxZ);
    const float dx = px - closestX;
    const float dz = pz - closestZ;
    const float distSq = dx * dx + dz * dz;

    if (distSq >= radius * radius) {
        return;
    }

    if (distSq > 1e-8f) {
        const float dist = std::sqrt(distSq);
        const float push = radius - dist;
        px += (dx / dist) * push;
        pz += (dz / dist) * push;
        return;
    }

    // Center is inside the AABB: push out through the nearest face
    const float penLeft = (px - box.minX) + radius;
    const float penRight = (box.maxX - px) + radius;
    const float penTop = (pz - box.minZ) + radius;
    const float penBottom = (box.maxZ - pz) + radius;

    float minPen = penLeft;
    int axis = 0; // 0=-X, 1=+X, 2=-Z, 3=+Z
    if (penRight < minPen) { minPen = penRight; axis = 1; }
    if (penTop < minPen) { minPen = penTop; axis = 2; }
    if (penBottom < minPen) { axis = 3; }

    switch (axis) {
        case 0: px = box.minX - radius; break;
        case 1: px = box.maxX + radius; break;
        case 2: pz = box.minZ - radius; break;
        case 3: pz = box.maxZ + radius; break;
    }
}

float hashFlicker(float x) noexcept {
    const float s = std::sin(x * 12.9898f) * 43758.5453f;
    return s - std::floor(s);
}

} // namespace

void Player::init(const BunkerMap& map,
                  const DifficultyConfig& config,
                  ChallengeMode challengeMode) {
    initAtSpawn(map, config, map.spawnPos, 0, false, challengeMode);
}

void Player::initAtSpawn(const BunkerMap& map,
                         const DifficultyConfig& config,
                         const glm::vec3& spawnPos,
                         int playerIndex,
                         bool isCoop,
                         ChallengeMode challengeMode) {
    balance_ = getBalanceProfile(challengeMode);
    position_ = glm::vec3(spawnPos.x, 0.0f, spawnPos.z);
    velocity_ = glm::vec3(0.0f);
    pitch_ = 0.0f;
    eyeHeight_ = PLAYER_EYE_HEIGHT_STAND;
    headBobPhase_ = 0.0f;
    headBobOffset_ = 0.0f;

    // Face the direction with the longest open sightline from spawn
    static constexpr glm::vec3 kCardinalDirs[4] = {
        glm::vec3(0.0f, 0.0f, -1.0f),
        glm::vec3(1.0f, 0.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.0f),
        glm::vec3(-1.0f, 0.0f, 0.0f)
    };
    float bestDist = -1.0f;
    glm::vec3 bestDir = kCardinalDirs[0];
    for (const auto& dir : kCardinalDirs) {
        const float d = Pathfinder::raycastWallDistance(map, position_, dir, 30.0f);
        if (d > bestDist) {
            bestDist = d;
            bestDir = dir;
        }
    }
    setLookDirection(bestDir);

    stamina_ = PLAYER_STAMINA_MAX;
    staminaRegenTimer_ = 0.0f;
    exhausted_ = false;
    heavyBreathing_ = false;
    sprinting_ = false;
    crouching_ = false;

    stepDistanceAccum_ = 0.0f;
    stepSideToggle_ = false;

    flashlightOn_ = true;
    battery_ = 100.0f;
    batteryDrainPerSec_ = config.batteryDrainPerSec * balance_.batteryDrainScale;
    flashlightFlicker_ = 1.0f;
    flickerClock_ = 0.0f;

    glowsticks_ = config.startGlowsticks;
    decoys_ = 1;
    flashbangs_ = 0;

    inLocker_ = false;
    activeLockerId_ = -1;
    seenEnteringLocker_ = false;
    lockerBaseYaw_ = 0.0f;
    lockerMask_ = 0.0f;

    lifeState_ = PlayerLifeState::Alive;
    downedTimer_ = 0.0f;
    reviveProgress_ = 0.0f;
    walkieTalkieActive_ = false;
    talking_ = false;
    voiceNoiseCooldown_ = 0.0f;
    distressBeepTimer_ = 0.0f;
    reviveGraceTimer_ = 0.0f;
    playerIndex_ = playerIndex;
    useCoopGlowstickColor_ = isCoop;

    maxHealth_ = std::max(1, balance_.spMaxHits);
    health_ = maxHealth_;
    hitGraceTimer_ = 0.0f;
    adrenalineBoostTimer_ = 0.0f;
    damageFlashTimer_ = 0.0f;
    safeHealTimer_ = 0.0f;
}

glm::vec3 Player::resolveCircleCollision(const glm::vec3& position,
                                         float radius,
                                         const BunkerMap& map,
                                         const WorldInteractables& interactables,
                                         const std::vector<bool>& closedDoorMask) {
    float px = position.x;
    float pz = position.z;

    if (map.width <= 0 || map.height <= 0) {
        return glm::vec3(px, position.y, pz);
    }

    const GridCoord centerCell = worldToTile(glm::vec3(px, 0.0f, pz));
    std::vector<Aabb2D> boxes;
    boxes.reserve(16);

    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int gx = centerCell.x + dx;
            const int gz = centerCell.z + dz;
            if (map.isWall(gx, gz)) {
                boxes.push_back(Aabb2D{
                    static_cast<float>(gx) * TILE_SIZE,
                    static_cast<float>(gx + 1) * TILE_SIZE,
                    static_cast<float>(gz) * TILE_SIZE,
                    static_cast<float>(gz + 1) * TILE_SIZE
                });
                continue;
            }

            const int doorId = map.findDoorAt(gx, gz);
            if (doorId >= 0 &&
                static_cast<std::size_t>(doorId) < closedDoorMask.size() &&
                closedDoorMask[static_cast<std::size_t>(doorId)]) {
                const DoorRuntime* door = interactables.getDoor(doorId);
                if (door != nullptr) {
                    Aabb2D slab{};
                    WorldInteractables::computeDoorSlabBoundsXZ(
                        *door, slab.minX, slab.maxX, slab.minZ, slab.maxZ);
                    boxes.push_back(slab);
                }
            }
        }
    }

    // Multiple iterations ordered by closest AABB first eliminate wall-seam snagging.
    for (int iter = 0; iter < 3; ++iter) {
        std::sort(boxes.begin(), boxes.end(), [&](const Aabb2D& a, const Aabb2D& b) {
            return distSqToAabb(px, pz, a) < distSqToAabb(px, pz, b);
        });
        for (const auto& box : boxes) {
            pushCircleOutOfAabb(px, pz, radius, box);
        }
    }

    px = clamp(px, radius, std::max(radius, map.worldWidth() - radius));
    pz = clamp(pz, radius, std::max(radius, map.worldDepth() - radius));
    return glm::vec3(px, position.y, pz);
}

void Player::update(float dt,
                    const PlayerInput& input,
                    const GameSettings& settings,
                    const BunkerMap& map,
                    WorldInteractables& interactables,
                    const std::vector<bool>& closedDoorMask,
                    NoiseBus& noiseBus,
                    std::vector<SoundEvent>& soundEvents) {
    if (dt <= 0.0f) {
        return;
    }

    reviveGraceTimer_ = std::max(0.0f, reviveGraceTimer_ - dt);
    voiceNoiseCooldown_ = std::max(0.0f, voiceNoiseCooldown_ - dt);
    hitGraceTimer_ = std::max(0.0f, hitGraceTimer_ - dt);
    adrenalineBoostTimer_ = std::max(0.0f, adrenalineBoostTimer_ - dt);
    damageFlashTimer_ = std::max(0.0f, damageFlashTimer_ - dt);
    walkieTalkieActive_ = input.walkieTalkieHeld && (lifeState_ != PlayerLifeState::DeadSpectator);
    talking_ = (input.voiceLevel >= settings.micThreshold) && (lifeState_ != PlayerLifeState::DeadSpectator);

    // 1. Mouse look
    const float sens = settings.mouseSensitivity;
    const float ySign = settings.invertY ? 1.0f : -1.0f;
    yaw_ = normalizeAngle(yaw_ + input.mouseDeltaX * sens);
    pitch_ += input.mouseDeltaY * sens * ySign;

    if (lifeState_ == PlayerLifeState::DeadSpectator) {
        const float maxPitch = PLAYER_MAX_PITCH_DEG * DEG_TO_RAD;
        pitch_ = clamp(pitch_, -maxPitch, maxPitch);
        velocity_ = glm::vec3(0.0f);
        sprinting_ = false;
        crouching_ = false;
        flashlightOn_ = false;
        flashlightFlicker_ = 0.0f;
        headBobOffset_ = 0.0f;
        lockerMask_ = 0.0f;
        return;
    }

    if (lifeState_ == PlayerLifeState::Downed) {
        const float maxPitch = PLAYER_MAX_PITCH_DEG * DEG_TO_RAD;
        pitch_ = clamp(pitch_, -maxPitch, maxPitch);
        velocity_ = glm::vec3(0.0f);
        sprinting_ = false;
        crouching_ = false;
        headBobOffset_ = 0.0f;
        lockerMask_ = std::max(0.0f, lockerMask_ - 7.5f * dt);

        const float eyeLerp = 1.0f - std::exp(-10.0f * dt);
        eyeHeight_ = lerp(eyeHeight_, PLAYER_EYE_HEIGHT_DOWNED, eyeLerp);

        distressBeepTimer_ -= dt;
        if (distressBeepTimer_ <= 0.0f) {
            distressBeepTimer_ = PLAYER_DISTRESS_BEEP_INTERVAL;
            soundEvents.push_back(makeSound3D(
                SoundId::DistressBeep,
                position_ + glm::vec3(0.0f, 0.45f, 0.0f),
                0.85f,
                1.0f,
                3.0f,
                26.0f));
        }
        return;
    }

    if (inLocker_) {
        const float maxYawOffset = PLAYER_LOCKER_MAX_YAW_OFFSET_DEG * DEG_TO_RAD;
        const float maxPitch = PLAYER_LOCKER_MAX_PITCH_DEG * DEG_TO_RAD;
        const float relYaw = clamp(normalizeAngle(yaw_ - lockerBaseYaw_), -maxYawOffset, maxYawOffset);
        yaw_ = normalizeAngle(lockerBaseYaw_ + relYaw);
        pitch_ = clamp(pitch_, -maxPitch, maxPitch);

        velocity_ = glm::vec3(0.0f);
        sprinting_ = false;
        crouching_ = false;
        flashlightOn_ = false;
        flashlightFlicker_ = 0.0f;
        headBobOffset_ = 0.0f;

        if (const LockerRuntime* locker = interactables.getLocker(activeLockerId_)) {
            position_ = glm::vec3(locker->worldPos.x, 0.0f, locker->worldPos.z);
        }

        const float targetLockerEye = 1.50f;
        const float alpha = 1.0f - std::exp(-12.0f * dt);
        eyeHeight_ = lerp(eyeHeight_, targetLockerEye, alpha);
        lockerMask_ = std::min(1.0f, lockerMask_ + 6.5f * dt);

        // Stamina recovers inside locker
        if (staminaRegenTimer_ > 0.0f) {
            staminaRegenTimer_ = std::max(0.0f, staminaRegenTimer_ - dt);
        } else {
            stamina_ = std::min(PLAYER_STAMINA_MAX, stamina_ + balance_.staminaRegen * dt);
        }
        if (exhausted_ && stamina_ >= balance_.staminaExhaustRecovery) {
            exhausted_ = false;
        }
        heavyBreathing_ = exhausted_ || (stamina_ < 25.0f);
        return;
    }

    const float maxPitch = PLAYER_MAX_PITCH_DEG * DEG_TO_RAD;
    pitch_ = clamp(pitch_, -maxPitch, maxPitch);
    lockerMask_ = std::max(0.0f, lockerMask_ - 7.5f * dt);

    // 2. Flashlight toggle & battery drain
    const bool hasEmergencyLight = (balance_.emergencyLightIntensity > 0.0f &&
                                    balance_.emergencyLightRange > 0.0f);
    if (input.flashlightPressed) {
        if (flashlightOn_) {
            flashlightOn_ = false;
            flashlightFlicker_ = 0.0f;
            soundEvents.push_back(makeSound2D(SoundId::FlashlightClick, 0.72f, 0.94f));
        } else if (battery_ > 0.0f || hasEmergencyLight) {
            flashlightOn_ = true;
            flashlightFlicker_ = 1.0f;
            soundEvents.push_back(makeSound2D(SoundId::FlashlightClick, 0.78f, 1.06f));
        } else {
            soundEvents.push_back(makeSound2D(SoundId::FlashlightClick, 0.45f, 0.70f));
        }
    }

    if (flashlightOn_) {
        const float prevBattery = battery_;
        battery_ = std::max(0.0f, battery_ - batteryDrainPerSec_ * dt);
        if (battery_ <= 0.0f) {
            battery_ = 0.0f;
            if (!hasEmergencyLight) {
                flashlightOn_ = false;
                flashlightFlicker_ = 0.0f;
                soundEvents.push_back(makeSound2D(SoundId::FlashlightClick, 0.65f, 0.75f));
            } else if (prevBattery > 0.0f) {
                soundEvents.push_back(makeSound2D(SoundId::FlashlightClick, 0.65f, 0.75f));
            }
        }
    } else {
        flashlightFlicker_ = 0.0f;
    }

    // 3. Glowstick throw (G)
    if (input.glowstickPressed && glowsticks_ > 0) {
        --glowsticks_;
        const glm::vec3 fwd = forwardDir();
        const glm::vec3 rgt = rightDir();
        const glm::vec3 eye = eyePosition();
        glm::vec3 spawnOrigin = eye - glm::vec3(0.0f, 0.24f, 0.0f) + fwd * 0.34f + rgt * 0.12f;

        // Avoid spawning a glowstick inside a wall right in front of the player's face
        const float wallDist = Pathfinder::raycastWallDistance(map, closedDoorMask, eye, fwd, 0.60f);
        if (wallDist < 0.45f) {
            spawnOrigin = eye - glm::vec3(0.0f, 0.24f, 0.0f) + fwd * std::max(0.05f, wallDist - 0.14f);
        }

        const glm::vec3 throwVel = fwd * 4.4f + glm::vec3(0.0f, 1.35f, 0.0f) + velocity_ * 0.35f;
        if (useCoopGlowstickColor_) {
            const glm::vec3 col = (playerIndex_ == 0) ? COOP_HOST_GLOWSTICK_COLOR : COOP_CLIENT_GLOWSTICK_COLOR;
            interactables.dropGlowstick(
                spawnOrigin, throwVel, col, static_cast<uint8_t>(playerIndex_), false,
                noiseBus, soundEvents, true, false);
        } else {
            interactables.dropGlowstick(spawnOrigin, throwVel, noiseBus, soundEvents);
        }
    }

    // 3b. Throwables: noise decoy & flashbang (never from a locker, downed or dead)
    if (lifeState_ == PlayerLifeState::Alive && !inLocker_) {
        const auto throwItem = [&](int& count, ProjectileKind kind) {
            if (count <= 0) {
                return;
            }
            --count;
            const glm::vec3 fwd = forwardDir();
            const glm::vec3 eye = eyePosition();
            // Stay in front of walls and closed doors right before the thrower
            const float wallDist = Pathfinder::raycastWallDistance(map, closedDoorMask, eye, fwd, 0.60f);
            const float reach = (wallDist < 0.45f) ? std::max(0.0f, wallDist - 0.20f) : 0.34f;
            const glm::vec3 origin = eye - glm::vec3(0.0f, 0.20f, 0.0f) + fwd * reach;
            interactables.throwProjectile(origin,
                                          fwd * 8.5f + glm::vec3(0.0f, 1.8f, 0.0f),
                                          kind,
                                          static_cast<uint8_t>(playerIndex_),
                                          soundEvents);
        };
        if (input.decoyPressed) {
            throwItem(decoys_, ProjectileKind::Decoy);
        }
        if (input.flashbangPressed) {
            throwItem(flashbangs_, ProjectileKind::Flashbang);
        }
    }

    // 4. Movement intent, crouch, and sprint stamina
    crouching_ = input.crouch;
    const glm::vec3 fwdXZ = forwardDirXZ();
    const glm::vec3 rightXZ = rightDir();

    glm::vec3 moveDir = fwdXZ * clamp(input.forward, -1.0f, 1.0f) +
                        rightXZ * clamp(input.right, -1.0f, 1.0f);
    moveDir.y = 0.0f;
    const float moveLen = std::hypot(moveDir.x, moveDir.z);
    const bool wantsMove = moveLen > 1e-4f;
    if (wantsMove) {
        moveDir.x /= moveLen;
        moveDir.z /= moveLen;
    }

    const bool wantsSprint = input.sprint && wantsMove && !crouching_ && !exhausted_ && stamina_ > 0.0f;
    sprinting_ = wantsSprint;

    if (sprinting_) {
        stamina_ = std::max(0.0f, stamina_ - balance_.staminaDrain * dt);
        staminaRegenTimer_ = balance_.staminaRegenDelay;
        if (stamina_ <= 0.0f) {
            stamina_ = 0.0f;
            exhausted_ = true;
            sprinting_ = false;
        }
    } else {
        if (staminaRegenTimer_ > 0.0f) {
            staminaRegenTimer_ = std::max(0.0f, staminaRegenTimer_ - dt);
        } else {
            stamina_ = std::min(PLAYER_STAMINA_MAX, stamina_ + balance_.staminaRegen * dt);
        }
        if (exhausted_ && stamina_ >= balance_.staminaExhaustRecovery) {
            exhausted_ = false;
        }
    }
    heavyBreathing_ = exhausted_ || (stamina_ < 25.0f);

    float targetSpeed = crouching_
                            ? balance_.crouchSpeed
                            : (sprinting_ ? balance_.sprintSpeed : balance_.walkSpeed);
    if (adrenalineBoostTimer_ > 0.0f && !crouching_) {
        targetSpeed *= balance_.spAdrenalineSpeedMul;
    }

    const glm::vec3 oldPos = position_;
    if (wantsMove) {
        const glm::vec3 desiredDelta = moveDir * (targetSpeed * dt);
        const float stepDist = std::hypot(desiredDelta.x, desiredDelta.z);
        // Sub-step large displacements so player never tunnels through thin door slabs
        const int subSteps = std::max(1, static_cast<int>(std::ceil(stepDist / 0.14f)));
        const glm::vec3 subDelta = desiredDelta / static_cast<float>(subSteps);
        for (int s = 0; s < subSteps; ++s) {
            position_.x += subDelta.x;
            position_.z += subDelta.z;
            position_ = resolveCircleCollision(position_, PLAYER_RADIUS, map, interactables, closedDoorMask);
        }
    } else {
        // Still resolve in case a door closed right onto the player
        position_ = resolveCircleCollision(position_, PLAYER_RADIUS, map, interactables, closedDoorMask);
    }

    velocity_ = (position_ - oldPos) / dt;
    velocity_.y = 0.0f;

    // 5. Smooth crouch eye-height transition & subtle view headbob
    const float targetEyeHeight = crouching_ ? PLAYER_EYE_HEIGHT_CROUCH : PLAYER_EYE_HEIGHT_STAND;
    const float eyeLerp = 1.0f - std::exp(-10.0f * dt);
    eyeHeight_ = lerp(eyeHeight_, targetEyeHeight, eyeLerp);

    const float actualSpeed = std::hypot(velocity_.x, velocity_.z);
    if (actualSpeed > 0.25f) {
        const float bobFreq = sprinting_ ? 12.0f : (crouching_ ? 5.5f : 8.2f);
        const float bobAmp = sprinting_ ? 0.055f : (crouching_ ? 0.016f : 0.032f);
        headBobPhase_ += dt * bobFreq;
        if (headBobPhase_ > TWO_PI * 100.0f) {
            headBobPhase_ = std::fmod(headBobPhase_, TWO_PI);
        }
        headBobOffset_ = lerp(headBobOffset_, std::sin(headBobPhase_) * bobAmp, 1.0f - std::exp(-14.0f * dt));
    } else {
        headBobOffset_ = lerp(headBobOffset_, 0.0f, 1.0f - std::exp(-10.0f * dt));
    }

    // 6. Footstep noise & sound emission
    if (actualSpeed > 0.25f) {
        const float stride = sprinting_ ? 2.05f : (crouching_ ? 1.20f : 1.65f);
        stepDistanceAccum_ += actualSpeed * dt;
        if (stepDistanceAccum_ >= stride) {
            stepDistanceAccum_ -= stride;
            stepSideToggle_ = !stepSideToggle_;
            const float pitchVar = stepSideToggle_ ? 1.03f : 0.96f;

            if (sprinting_) {
                noiseBus.emit(position_, NoiseType::SprintStep);
                soundEvents.push_back(makeSound2D(SoundId::FootstepSprint, 0.85f, pitchVar));
            } else if (crouching_) {
                noiseBus.emit(position_, NoiseType::CrouchStep);
                soundEvents.push_back(makeSound2D(SoundId::FootstepCrouch, 0.42f, pitchVar));
            } else {
                noiseBus.emit(position_, NoiseType::WalkStep);
                soundEvents.push_back(makeSound2D(SoundId::FootstepWalk, 0.65f, pitchVar));
            }
        }
    } else {
        // Keep slight preload so the very first step after moving feels snappy
        stepDistanceAccum_ = std::min(stepDistanceAccum_, 0.95f);
    }
}

void Player::updateFlashlightFlicker(float dt, float fearLevel, float elapsedTime) {
    flickerClock_ += dt;
    if (!flashlightOn_) {
        flashlightFlicker_ = 0.0f;
        return;
    }

    const float t = elapsedTime + flickerClock_ * 0.25f;

    if (battery_ <= 0.0f) {
        if (balance_.emergencyLightIntensity <= 0.0f || balance_.emergencyLightRange <= 0.0f) {
            flashlightFlicker_ = 0.0f;
            return;
        }
        // Subtle unstable sputter for warm-amber emergency light on Easy / Normal
        const float bucket = std::floor(t * 10.0f);
        const float h = hashFlicker(bucket + 37.9f);
        float ef = 0.88f + 0.12f * std::sin(t * 14.0f);
        if (h < 0.16f) {
            ef *= 0.68f + 0.20f * hashFlicker(bucket + 73.1f);
        }
        flashlightFlicker_ = clamp(ef, 0.55f, 1.0f);
        return;
    }

    float flicker = 1.0f;

    // Low-battery realistic sputtering below 20%
    if (battery_ < 20.0f) {
        const float lowFactor = clamp((20.0f - battery_) / 20.0f, 0.0f, 1.0f);
        const float dimBase = 1.0f - 0.22f * lowFactor;
        const float bucket = std::floor(t * (9.0f + 10.0f * lowFactor));
        const float h = hashFlicker(bucket + 17.3f);
        if (h < 0.14f + 0.22f * lowFactor) {
            flicker = dimBase * (0.20f + 0.50f * hashFlicker(bucket + 91.7f));
        } else {
            flicker = dimBase * (0.92f + 0.08f * std::sin(t * 31.0f));
        }
    }

    // Electromagnetic horror flicker at high fear / monster proximity
    if (fearLevel > 0.42f) {
        const float fearFactor = clamp((fearLevel - 0.42f) / 0.58f, 0.0f, 1.0f);
        const float bucket = std::floor(t * 14.0f);
        const float h = hashFlicker(bucket + 53.1f);
        if (h < 0.10f + 0.28f * fearFactor) {
            const float dip = 1.0f - fearFactor * (0.45f + 0.40f * hashFlicker(bucket + 11.9f));
            flicker = std::min(flicker, dip);
        }
    }

    flashlightFlicker_ = clamp(flicker, 0.08f, 1.0f);
}

void Player::enterLocker(LockerRuntime& locker,
                         bool witnessed,
                         NoiseBus& noiseBus,
                         std::vector<SoundEvent>& soundEvents) {
    inLocker_ = true;
    activeLockerId_ = locker.id;
    seenEnteringLocker_ = witnessed;
    flashlightOn_ = false;
    flashlightFlicker_ = 0.0f;
    crouching_ = false;
    sprinting_ = false;
    stepDistanceAccum_ = 0.0f;
    velocity_ = glm::vec3(0.0f);
    position_ = glm::vec3(locker.worldPos.x, 0.0f, locker.worldPos.z);

    lockerBaseYaw_ = std::atan2(locker.facingDir.x, -locker.facingDir.z);
    yaw_ = lockerBaseYaw_;
    pitch_ = 0.0f;

    locker.occupied = true;
    locker.spottedEntering = witnessed;
    locker.doorOpenAmount = 1.0f;

    noiseBus.emit(locker.worldPos, NoiseType::LockerUse);
    soundEvents.push_back(makeSound2D(SoundId::LockerUse, 0.85f, 1.0f));
}

void Player::exitLocker(LockerRuntime& locker,
                        NoiseBus& noiseBus,
                        std::vector<SoundEvent>& soundEvents) {
    inLocker_ = false;
    activeLockerId_ = -1;
    seenEnteringLocker_ = false;
    position_ = glm::vec3(locker.standPos.x, 0.0f, locker.standPos.z);
    velocity_ = glm::vec3(0.0f);

    locker.occupied = false;
    locker.spottedEntering = false;
    locker.doorOpenAmount = 1.0f;

    noiseBus.emit(locker.worldPos, NoiseType::LockerUse);
    soundEvents.push_back(makeSound2D(SoundId::LockerUse, 0.82f, 1.08f));
}

void Player::forceExitLockerOnKill(LockerRuntime* locker) {
    if (locker != nullptr) {
        position_ = glm::vec3(locker->standPos.x, 0.0f, locker->standPos.z);
        locker->occupied = false;
        locker->spottedEntering = false;
        locker->doorOpenAmount = 1.0f;
    }
    inLocker_ = false;
    activeLockerId_ = -1;
    seenEnteringLocker_ = false;
    lockerMask_ = 0.0f;
    eyeHeight_ = PLAYER_EYE_HEIGHT_STAND;
}

bool Player::emergencyLightActive() const noexcept {
    return flashlightOn_ &&
           !inLocker_ &&
           lifeState_ != PlayerLifeState::DeadSpectator &&
           battery_ <= 0.0f &&
           balance_.emergencyLightIntensity > 0.0f &&
           balance_.emergencyLightRange > 0.0f;
}

bool Player::applySingleplayerHit(LockerRuntime* locker) {
    health_ = std::max(0, health_ - 1);
    safeHealTimer_ = 0.0f;
    if (health_ <= 0) {
        return true;
    }

    if (inLocker_) {
        forceExitLockerOnKill(locker);
    }
    hitGraceTimer_ = balance_.spHitGraceSec;
    adrenalineBoostTimer_ = balance_.spAdrenalineDurationSec;
    damageFlashTimer_ = 0.85f;
    stamina_ = clamp(stamina_ + balance_.spAdrenalineStaminaBonus, 0.0f, PLAYER_STAMINA_MAX);
    staminaRegenTimer_ = 0.0f;
    exhausted_ = false;
    heavyBreathing_ = (stamina_ < 25.0f);
    return false;
}

bool Player::tickSingleplayerRecovery(float dt, bool safeFromMonsters) {
    if (dt <= 0.0f ||
        balance_.spSafeHealSec <= 0.0f ||
        health_ <= 0 ||
        health_ >= maxHealth_) {
        safeHealTimer_ = 0.0f;
        return false;
    }

    if (!safeFromMonsters) {
        safeHealTimer_ = 0.0f;
        return false;
    }

    safeHealTimer_ += dt;
    if (safeHealTimer_ >= balance_.spSafeHealSec - 1e-4f) {
        health_ = std::min(maxHealth_, health_ + 1);
        safeHealTimer_ = 0.0f;
        return true;
    }
    return false;
}

void Player::enterDowned(LockerRuntime* locker) {
    if (inLocker_) {
        forceExitLockerOnKill(locker);
    }
    lifeState_ = PlayerLifeState::Downed;
    downedTimer_ = balance_.downedDuration;
    reviveProgress_ = 0.0f;
    distressBeepTimer_ = 0.35f;
    velocity_ = glm::vec3(0.0f);
    sprinting_ = false;
    crouching_ = false;
    stepDistanceAccum_ = 0.0f;
    headBobOffset_ = 0.0f;
    eyeHeight_ = PLAYER_EYE_HEIGHT_DOWNED;
}

void Player::revive() {
    lifeState_ = PlayerLifeState::Alive;
    downedTimer_ = 0.0f;
    reviveProgress_ = 0.0f;
    reviveGraceTimer_ = balance_.reviveGraceDuration;
    distressBeepTimer_ = 0.0f;
    stamina_ = std::max(stamina_, 50.0f);
    exhausted_ = false;
    heavyBreathing_ = false;
    eyeHeight_ = PLAYER_EYE_HEIGHT_CROUCH;
}

void Player::enterDeadSpectator() {
    lifeState_ = PlayerLifeState::DeadSpectator;
    downedTimer_ = 0.0f;
    reviveProgress_ = 0.0f;
    distressBeepTimer_ = 0.0f;
    flashlightOn_ = false;
    flashlightFlicker_ = 0.0f;
    velocity_ = glm::vec3(0.0f);
    sprinting_ = false;
    crouching_ = false;
    inLocker_ = false;
    activeLockerId_ = -1;
    seenEnteringLocker_ = false;
    lockerMask_ = 0.0f;
}

void Player::setNetworkState(const glm::vec3& pos,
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
                             bool smoothReconcileLocal,
                             float maxLocalDrift) {
    if (smoothReconcileLocal) {
        const float drift = distXZ(position_, pos);
        if (drift > maxLocalDrift || lifeState_ != lifeStateVal || inLocker_ != inLockerVal) {
            position_ = pos;
        } else if (drift > 0.08f) {
            position_ = lerp(position_, pos, 0.25f);
        }
    } else {
        position_ = pos;
        yaw_ = normalizeAngle(yawRad);
        const float maxPitch = PLAYER_MAX_PITCH_DEG * DEG_TO_RAD;
        pitch_ = clamp(pitchRad, -maxPitch, maxPitch);
        eyeHeight_ = eyeHeightVal;
        crouching_ = crouchingVal;
        sprinting_ = sprintingVal;
    }

    lifeState_ = lifeStateVal;
    downedTimer_ = std::max(0.0f, downedTimerVal);
    reviveProgress_ = clamp(reviveProgressVal, 0.0f, 1.0f);
    battery_ = clamp(batteryVal, 0.0f, 100.0f);
    stamina_ = clamp(staminaVal, 0.0f, PLAYER_STAMINA_MAX);
    flashlightFlicker_ = clamp(flashlightFlickerVal, 0.0f, 1.0f);
    glowsticks_ = std::max(0, glowsticksVal);
    const bool hasEmergencyLight = (balance_.emergencyLightIntensity > 0.0f &&
                                    balance_.emergencyLightRange > 0.0f);
    flashlightOn_ = flashlightOnVal && (battery_ > 0.0f || hasEmergencyLight) && !inLockerVal &&
                    (lifeStateVal != PlayerLifeState::DeadSpectator);
    inLocker_ = inLockerVal;
    activeLockerId_ = inLockerVal ? activeLockerIdVal : -1;
    heavyBreathing_ = heavyBreathingVal;
    walkieTalkieActive_ = walkieActiveVal;
    talking_ = talkingVal;
    exhausted_ = exhaustedVal;
}

void Player::addBattery(float percent) {
    battery_ = clamp(battery_ + percent, 0.0f, 100.0f);
}

void Player::setThrowables(int decoys, int flashbangs) noexcept {
    decoys_ = clamp(decoys, 0, MAX_THROWABLES_PER_TYPE);
    flashbangs_ = clamp(flashbangs, 0, MAX_THROWABLES_PER_TYPE);
}

void Player::addGlowsticks(int count) {
    glowsticks_ = std::max(0, glowsticks_ + count);
}

glm::vec3 Player::eyePosition() const noexcept {
    return glm::vec3(position_.x, position_.y + eyeHeight_ + headBobOffset_, position_.z);
}

glm::vec3 Player::forwardDir() const noexcept {
    const float cosPitch = std::cos(pitch_);
    return glm::normalize(glm::vec3(
        std::sin(yaw_) * cosPitch,
        std::sin(pitch_),
        -std::cos(yaw_) * cosPitch
    ));
}

glm::vec3 Player::forwardDirXZ() const noexcept {
    return glm::vec3(std::sin(yaw_), 0.0f, -std::cos(yaw_));
}

glm::vec3 Player::rightDir() const noexcept {
    return glm::vec3(std::cos(yaw_), 0.0f, std::sin(yaw_));
}

glm::vec3 Player::upDir() const noexcept {
    return glm::normalize(glm::cross(rightDir(), forwardDir()));
}

glm::mat4 Player::viewMatrix() const noexcept {
    const glm::vec3 eye = eyePosition();
    return glm::lookAt(eye, eye + forwardDir(), glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::vec3 Player::flashlightOrigin() const noexcept {
    return eyePosition() + rightDir() * 0.14f - upDir() * 0.12f + forwardDir() * 0.10f;
}

glm::vec3 Player::flashlightDir() const noexcept {
    return forwardDir();
}

void Player::setYawPitch(float yawRad, float pitchRad) noexcept {
    yaw_ = normalizeAngle(yawRad);
    const float maxPitch = PLAYER_MAX_PITCH_DEG * DEG_TO_RAD;
    pitch_ = clamp(pitchRad, -maxPitch, maxPitch);
}

void Player::setLookDirection(const glm::vec3& dir) noexcept {
    const float len = glm::length(dir);
    if (len < 1e-6f) {
        return;
    }
    const glm::vec3 n = dir / len;
    yaw_ = normalizeAngle(std::atan2(n.x, -n.z));
    const float maxPitch = PLAYER_MAX_PITCH_DEG * DEG_TO_RAD;
    pitch_ = clamp(std::asin(clamp(n.y, -1.0f, 1.0f)), -maxPitch, maxPitch);
}

void Player::setFlashlightOn(bool on) noexcept {
    const bool hasEmergencyLight = (balance_.emergencyLightIntensity > 0.0f &&
                                    balance_.emergencyLightRange > 0.0f);
    flashlightOn_ = on && (battery_ > 0.0f || hasEmergencyLight) && !inLocker_;
    flashlightFlicker_ = flashlightOn_ ? 1.0f : 0.0f;
}

void Player::setBattery(float percent) noexcept {
    battery_ = clamp(percent, 0.0f, 100.0f);
    const bool hasEmergencyLight = (balance_.emergencyLightIntensity > 0.0f &&
                                    balance_.emergencyLightRange > 0.0f);
    if (battery_ <= 0.0f && !hasEmergencyLight) {
        flashlightOn_ = false;
        flashlightFlicker_ = 0.0f;
    }
}

void Player::setCrouching(bool crouch) noexcept {
    crouching_ = crouch && !inLocker_;
}

void Player::setReviveProgress(float progress) noexcept {
    reviveProgress_ = clamp(progress, 0.0f, 1.0f);
}

void Player::setStamina(float value) noexcept {
    stamina_ = clamp(value, 0.0f, PLAYER_STAMINA_MAX);
}

void Player::setLockerStateDirect(bool inLockerVal, int lockerId) noexcept {
    inLocker_ = inLockerVal;
    activeLockerId_ = inLockerVal ? lockerId : -1;
}

} // namespace horror

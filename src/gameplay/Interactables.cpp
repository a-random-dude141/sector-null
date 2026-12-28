#include "gameplay/Interactables.hpp"

#include "core/Math.hpp"
#include "world/Pathfinder.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <glm/geometric.hpp>

namespace horror {
namespace {

constexpr float kDoorNormalSpeed = 2.4f;
constexpr float kDoorSlamSpeed = 4.2f;
constexpr float kDoorBashInterval = 0.70f;
constexpr float kDoorForceDecayDelay = 2.5f;
constexpr float kDoorForceDecayRate = 0.25f;

constexpr float kGlowstickGravity = -9.8f;
constexpr float kGlowstickRadius = 0.08f;
constexpr float kGlowstickFloorY = 0.06f;
constexpr std::size_t kMaxGlowsticks = 64;

std::string formatDurationSeconds(float seconds) {
    const float roundedTenths = std::round(seconds * 10.0f) / 10.0f;
    const int whole = static_cast<int>(std::floor(roundedTenths + 1e-4f));
    const int tenths = static_cast<int>(std::round((roundedTenths - static_cast<float>(whole)) * 10.0f));
    if (tenths <= 0) {
        return std::to_string(whole) + "s";
    }
    return std::to_string(whole) + "." + std::to_string(tenths) + "s";
}

bool pointHitsSolidXZ(const BunkerMap& map,
                      const std::vector<DoorRuntime>& doors,
                      const std::vector<bool>& closedMask,
                      float x,
                      float z,
                      float radius) noexcept {
    const int minGx = static_cast<int>(std::floor((x - radius) / TILE_SIZE));
    const int maxGx = static_cast<int>(std::floor((x + radius) / TILE_SIZE));
    const int minGz = static_cast<int>(std::floor((z - radius) / TILE_SIZE));
    const int maxGz = static_cast<int>(std::floor((z + radius) / TILE_SIZE));

    for (int gz = minGz; gz <= maxGz; ++gz) {
        for (int gx = minGx; gx <= maxGx; ++gx) {
            if (map.isWall(gx, gz)) {
                return true;
            }
            const int doorId = map.findDoorAt(gx, gz);
            if (doorId >= 0 &&
                static_cast<std::size_t>(doorId) < closedMask.size() &&
                closedMask[static_cast<std::size_t>(doorId)] &&
                static_cast<std::size_t>(doorId) < doors.size()) {
                float dMinX = 0.0f, dMaxX = 0.0f, dMinZ = 0.0f, dMaxZ = 0.0f;
                WorldInteractables::computeDoorSlabBoundsXZ(
                    doors[static_cast<std::size_t>(doorId)], dMinX, dMaxX, dMinZ, dMaxZ);
                if (x + radius > dMinX && x - radius < dMaxX &&
                    z + radius > dMinZ && z - radius < dMaxZ) {
                    return true;
                }
            }
        }
    }
    return false;
}

} // namespace

void WorldInteractables::init(const BunkerMap& map,
                              const DifficultyConfig& config,
                              ChallengeMode challengeMode) {
    clear();
    balance_ = getBalanceProfile(challengeMode);

    doors_.reserve(map.doors.size());
    for (const auto& d : map.doors) {
        DoorRuntime rt;
        rt.id = d.id;
        rt.gridPos = d.cell;
        rt.orientation = d.orientation;
        rt.worldPos = d.worldPos;
        rt.sector = d.sector;
        rt.state = d.initialState;
        rt.openAmount = (d.initialState == DoorState::Open) ? 1.0f : 0.0f;
        rt.forceProgress = 0.0f;
        rt.bashCooldown = 0.0f;
        rt.timeSinceBash = 0.0f;
        rt.slamClosing = false;
        rt.isVaultDoor = d.isVaultDoor;
        rt.vaultUnlocked = !d.isVaultDoor;
        doors_.push_back(rt);
    }

    lockers_.reserve(map.lockers.size());
    for (const auto& l : map.lockers) {
        LockerRuntime rt;
        rt.id = l.id;
        rt.gridPos = l.cell;
        rt.worldPos = l.worldPos;
        rt.facingDir = l.facingDir;
        rt.standPos = l.standPos;
        rt.sector = l.sector;
        rt.occupied = false;
        rt.spottedEntering = false;
        rt.doorOpenAmount = 0.0f;
        lockers_.push_back(rt);
    }

    pickups_.reserve(map.itemSpawns.size());
    for (std::size_t i = 0; i < map.itemSpawns.size(); ++i) {
        const auto& item = map.itemSpawns[i];
        PickupRuntime rt;
        rt.id = static_cast<int>(i);
        rt.type = item.type;
        rt.gridPos = item.cell;
        rt.worldPos = item.pos;
        rt.sector = static_cast<SectorId>(clamp(item.sector, 0, 3));
        rt.collected = false;
        rt.bobPhase = static_cast<float>(i) * 1.37f;
        pickups_.push_back(rt);
    }

    dualConsoles_.reserve(map.dualConsoles.size());
    for (const auto& dc : map.dualConsoles) {
        DualConsoleRuntime rt;
        rt.id = dc.id;
        rt.isExit = dc.isExit;
        rt.vaultDoorId = dc.vaultDoorId;
        rt.posA = dc.posA;
        rt.posB = dc.posB;
        rt.facingA = dc.facingA;
        rt.facingB = dc.facingB;
        rt.sector = dc.sector;
        dualConsoles_.push_back(rt);
    }

    exitGate_ = ExitGateRuntime{};
    exitGate_.gridPos = map.exitCell;
    exitGate_.worldPos = map.exitPos;
    exitGate_.facingDir = map.exitFacingDir;
    exitGate_.unlocked = false;
    exitGate_.openAmount = 0.0f;
    exitGate_.alarmActive = false;
    exitGate_.coresCollected = 0;
    exitGate_.coresRequired = config.coreCount;
}

void WorldInteractables::clear() {
    doors_.clear();
    lockers_.clear();
    pickups_.clear();
    glowsticks_.clear();
    dualConsoles_.clear();
    exitGate_ = ExitGateRuntime{};
    glowstickColorCounter_ = 0;
    nextGlowstickId_ = 1;
}

void WorldInteractables::computeDoorSlabBoundsXZ(const DoorRuntime& door,
                                                 float& minX, float& maxX,
                                                 float& minZ, float& maxZ) noexcept {
    const float cellMinX = static_cast<float>(door.gridPos.x) * TILE_SIZE;
    const float cellMaxX = static_cast<float>(door.gridPos.x + 1) * TILE_SIZE;
    const float cellMinZ = static_cast<float>(door.gridPos.z) * TILE_SIZE;
    const float cellMaxZ = static_cast<float>(door.gridPos.z + 1) * TILE_SIZE;

    if (door.orientation == DoorOrientation::NorthSouth) {
        const float midZ = (static_cast<float>(door.gridPos.z) + 0.5f) * TILE_SIZE;
        minX = cellMinX;
        maxX = cellMaxX;
        minZ = midZ - DOOR_HALF_THICKNESS;
        maxZ = midZ + DOOR_HALF_THICKNESS;
    } else {
        const float midX = (static_cast<float>(door.gridPos.x) + 0.5f) * TILE_SIZE;
        minX = midX - DOOR_HALF_THICKNESS;
        maxX = midX + DOOR_HALF_THICKNESS;
        minZ = cellMinZ;
        maxZ = cellMaxZ;
    }
}

std::vector<bool> WorldInteractables::buildClosedDoorMask() const {
    std::vector<bool> mask(doors_.size(), false);
    for (std::size_t i = 0; i < doors_.size(); ++i) {
        mask[i] = doors_[i].isClosedForMask();
    }
    return mask;
}

bool WorldInteractables::toggleDoor(int doorId,
                                    bool slamOnClose,
                                    NoiseBus& noiseBus,
                                    std::vector<SoundEvent>& soundEvents) {
    DoorRuntime* door = getDoor(doorId);
    if (door == nullptr) {
        return false;
    }
    if (door->jamTimer > 0.0f && door->state == DoorState::Closed) {
        return false;
    }
    // Locked Supply Vault doors cannot be manually toggled until unlocked by Dual Console!
    if (door->isVaultDoor && !door->vaultUnlocked) {
        return false;
    }

    if (door->state == DoorState::Closed ||
        door->state == DoorState::Closing ||
        door->state == DoorState::BeingForced) {
        door->state = DoorState::Opening;
        door->forceProgress = 0.0f;
        door->bashCooldown = 0.0f;
        door->slamClosing = false;
        noiseBus.emit(door->worldPos, NoiseType::DoorOpen);
        soundEvents.push_back(makeSound3D(
            SoundId::DoorOpen, door->worldPos, 0.90f, 1.0f, 3.0f, 26.0f));
        return true;
    }

    // Open or Opening -> Closing
    door->state = DoorState::Closing;
    door->slamClosing = slamOnClose;
    if (slamOnClose) {
        noiseBus.emit(door->worldPos, NoiseType::DoorSlam);
        soundEvents.push_back(makeSound3D(
            SoundId::DoorSlam, door->worldPos, 1.0f, 0.96f, 3.5f, 32.0f));
    } else {
        noiseBus.emit(door->worldPos, NoiseType::DoorOpen);
        soundEvents.push_back(makeSound3D(
            SoundId::DoorOpen, door->worldPos, 0.78f, 0.88f, 2.5f, 22.0f));
    }
    return true;
}

void WorldInteractables::setDoorOpenImmediate(int doorId, bool open) {
    DoorRuntime* door = getDoor(doorId);
    if (door == nullptr) {
        return;
    }
    door->state = open ? DoorState::Open : DoorState::Closed;
    door->openAmount = open ? 1.0f : 0.0f;
    door->forceProgress = 0.0f;
    door->bashCooldown = 0.0f;
    door->timeSinceBash = 0.0f;
    door->slamClosing = false;
}

bool WorldInteractables::applyMonsterDoorBash(int doorId,
                                              float dt,
                                              NoiseBus& /*noiseBus*/,
                                              std::vector<SoundEvent>& soundEvents,
                                              float forceDuration) {
    DoorRuntime* door = getDoor(doorId);
    if (door == nullptr) {
        return true;
    }
    // Monsters cannot bash open a locked Co-op Supply Vault door!
    if (door->isVaultDoor && !door->vaultUnlocked) {
        return false;
    }
    if (door->state == DoorState::Open && door->openAmount >= 0.95f) {
        return true;
    }

    const float duration = std::max(0.1f, forceDuration);
    door->state = DoorState::BeingForced;
    door->timeSinceBash = 0.0f;
    door->forceProgress = clamp(door->forceProgress + dt / duration, 0.0f, 1.0f);

    door->bashCooldown -= dt;
    if (door->bashCooldown <= 0.0f && door->forceProgress < 1.0f) {
        door->bashCooldown = kDoorBashInterval;
        soundEvents.push_back(makeSound3D(
            SoundId::DoorBash,
            door->worldPos + glm::vec3(0.0f, 1.2f, 0.0f),
            1.0f,
            0.94f + 0.12f * door->forceProgress,
            4.0f,
            34.0f));
    }

    if (door->forceProgress >= 1.0f) {
        door->state = DoorState::Open;
        door->openAmount = 1.0f;
        door->forceProgress = 0.0f;
        door->bashCooldown = 0.0f;
        soundEvents.push_back(makeSound3D(
            SoundId::DoorSlam,
            door->worldPos + glm::vec3(0.0f, 1.2f, 0.0f),
            1.0f,
            0.78f,
            4.5f,
            36.0f));
        return true;
    }

    return false;
}

bool WorldInteractables::unlockVaultDoor(int doorId, std::vector<SoundEvent>& soundEvents) {
    DoorRuntime* door = getDoor(doorId);
    if (door == nullptr) {
        return false;
    }
    if (door->vaultUnlocked && (door->state == DoorState::Open || door->state == DoorState::Opening)) {
        return false;
    }
    door->vaultUnlocked = true;
    door->state = DoorState::Opening;
    door->forceProgress = 0.0f;
    door->slamClosing = false;
    soundEvents.push_back(makeSound3D(
        SoundId::VaultOpen, door->worldPos + glm::vec3(0.0f, 1.2f, 0.0f), 1.0f, 1.0f, 5.0f, 40.0f));
    return true;
}

void WorldInteractables::dropGlowstick(const glm::vec3& origin,
                                       const glm::vec3& initialVel,
                                       NoiseBus& noiseBus,
                                       std::vector<SoundEvent>& soundEvents) {
    // Alternate crisp neon green and electric cyan-green tubes for visual readability
    static constexpr glm::vec3 kPalette[3] = {
        glm::vec3(0.18f, 1.00f, 0.48f),
        glm::vec3(0.14f, 0.96f, 0.74f),
        glm::vec3(0.38f, 1.00f, 0.28f)
    };
    const glm::vec3 col = kPalette[glowstickColorCounter_ % 3U];
    ++glowstickColorCounter_;

    dropGlowstick(origin, initialVel, col, 0, false, noiseBus, soundEvents, true, false);
}

uint16_t WorldInteractables::dropGlowstick(const glm::vec3& origin,
                                           const glm::vec3& initialVel,
                                           const glm::vec3& color,
                                           uint8_t ownerId,
                                           bool isFakeMimic,
                                           NoiseBus& noiseBus,
                                           std::vector<SoundEvent>& soundEvents,
                                           bool emitNoise,
                                           bool soundIs3D) {
    if (glowsticks_.size() >= kMaxGlowsticks) {
        glowsticks_.erase(glowsticks_.begin());
    }

    const uint16_t assignedId = nextGlowstickId_++;
    if (nextGlowstickId_ == 0) {
        nextGlowstickId_ = 1;
    }

    GlowstickRuntime gs;
    gs.id = assignedId;
    gs.ownerId = ownerId;
    gs.isFakeMimic = isFakeMimic;
    gs.pos = origin;
    gs.vel = initialVel;
    gs.color = color;
    gs.age = 0.0f;
    gs.settled = false;
    glowsticks_.push_back(gs);

    if (emitNoise) {
        noiseBus.emit(origin, NoiseType::GlowstickDrop);
    }
    if (soundIs3D) {
        soundEvents.push_back(makeSound3D(SoundId::GlowstickSnap, origin, 0.78f, 1.0f, 2.5f, 18.0f));
    } else {
        soundEvents.push_back(makeSound2D(SoundId::GlowstickSnap, 0.85f, 1.0f));
    }
    return assignedId;
}

void WorldInteractables::throwProjectile(const glm::vec3& origin,
                                         const glm::vec3& initialVel,
                                         ProjectileKind kind,
                                         uint8_t ownerId,
                                         std::vector<SoundEvent>& soundEvents) {
    NoiseBus silent;
    std::vector<SoundEvent> ignored;
    const glm::vec3 color = (kind == ProjectileKind::Decoy) ? glm::vec3(1.0f, 0.36f, 0.10f)
                                                            : glm::vec3(0.75f, 0.80f, 0.90f);
    dropGlowstick(origin, initialVel, color, ownerId, false, silent, ignored, false, false);
    glowsticks_.back().kind = kind;
    soundEvents.push_back(makeSound3D(SoundId::UiClick, origin, 0.60f, 0.70f, 2.0f, 14.0f));
}

bool WorldInteractables::collectPickup(int pickupId, ItemType& outType) {
    if (pickupId < 0 || static_cast<std::size_t>(pickupId) >= pickups_.size()) {
        return false;
    }
    PickupRuntime& pickup = pickups_[static_cast<std::size_t>(pickupId)];
    if (pickup.collected) {
        return false;
    }
    pickup.collected = true;
    outType = pickup.type;
    return true;
}

void WorldInteractables::unlockExitGate(std::vector<SoundEvent>& soundEvents) {
    if (exitGate_.unlocked) {
        return;
    }
    exitGate_.unlocked = true;
    exitGate_.alarmActive = true;
    soundEvents.push_back(makeSound3D(
        SoundId::DoorOpen, exitGate_.worldPos, 1.0f, 0.72f, 5.0f, 40.0f));
    soundEvents.push_back(makeSound2D(SoundId::ExitAlarm, 0.72f, 1.0f));
}

void WorldInteractables::update(float dt,
                                const BunkerMap& map,
                                NoiseBus& /*noiseBus*/,
                                std::vector<SoundEvent>& /*soundEvents*/) {
    if (dt <= 0.0f) {
        return;
    }

    // 1. Animate doors and decay abandoned monster force progress
    for (auto& door : doors_) {
        door.jamTimer = std::max(0.0f, door.jamTimer - dt);
        if (door.state == DoorState::Opening) {
            door.openAmount = std::min(1.0f, door.openAmount + kDoorNormalSpeed * dt);
            if (door.openAmount >= 1.0f) {
                door.state = DoorState::Open;
            }
        } else if (door.state == DoorState::Closing) {
            const float speed = door.slamClosing ? kDoorSlamSpeed : kDoorNormalSpeed;
            door.openAmount = std::max(0.0f, door.openAmount - speed * dt);
            if (door.openAmount <= 0.0f) {
                door.state = DoorState::Closed;
                door.slamClosing = false;
            }
        } else if (door.state == DoorState::BeingForced) {
            door.timeSinceBash += dt;
            if (door.timeSinceBash > kDoorForceDecayDelay) {
                door.forceProgress = std::max(0.0f, door.forceProgress - kDoorForceDecayRate * dt);
                if (door.forceProgress <= 0.0f) {
                    door.state = (door.openAmount >= DOOR_OPEN_MASK_THRESHOLD)
                                     ? DoorState::Open
                                     : DoorState::Closed;
                }
            }
        }
    }

    // 2. Smoothly close locker doors after enter/exit animation
    for (auto& locker : lockers_) {
        if (locker.doorOpenAmount > 0.0f) {
            locker.doorOpenAmount = std::max(0.0f, locker.doorOpenAmount - 3.0f * dt);
        }
    }

    // 3. Animate uncollected pickups
    for (auto& pickup : pickups_) {
        if (!pickup.collected) {
            pickup.bobPhase += dt * 2.4f;
            if (pickup.bobPhase > TWO_PI * 100.0f) {
                pickup.bobPhase = std::fmod(pickup.bobPhase, TWO_PI);
            }
        }
    }

    // 4. Animate Exit Airlock opening when unlocked
    if (exitGate_.unlocked && exitGate_.openAmount < 1.0f) {
        exitGate_.openAmount = std::min(1.0f, exitGate_.openAmount + 0.65f * dt);
    }

    // 5. Simulate thrown glowstick physics (gravity + floor bounce + wall/door bounce)
    const std::vector<bool> closedMask = buildClosedDoorMask();
    for (auto& gs : glowsticks_) {
        gs.age += dt;
        if (gs.settled) {
            continue;
        }

        gs.vel.y += kGlowstickGravity * dt;

        // Horizontal X step with wall/door reflection
        const float nextX = gs.pos.x + gs.vel.x * dt;
        if (pointHitsSolidXZ(map, doors_, closedMask, nextX, gs.pos.z, kGlowstickRadius)) {
            gs.vel.x = -gs.vel.x * 0.35f;
        } else {
            gs.pos.x = nextX;
        }

        // Horizontal Z step with wall/door reflection
        const float nextZ = gs.pos.z + gs.vel.z * dt;
        if (pointHitsSolidXZ(map, doors_, closedMask, gs.pos.x, nextZ, kGlowstickRadius)) {
            gs.vel.z = -gs.vel.z * 0.35f;
        } else {
            gs.pos.z = nextZ;
        }

        // Vertical step with floor bounce and ceiling clamp
        gs.pos.y += gs.vel.y * dt;
        if (gs.pos.y > WALL_HEIGHT - kGlowstickRadius) {
            gs.pos.y = WALL_HEIGHT - kGlowstickRadius;
            if (gs.vel.y > 0.0f) {
                gs.vel.y = -gs.vel.y * 0.25f;
            }
        }

        if (gs.pos.y <= kGlowstickFloorY) {
            gs.pos.y = kGlowstickFloorY;
            if (std::abs(gs.vel.y) > 0.45f) {
                gs.vel.y = -gs.vel.y * 0.32f;
                gs.vel.x *= 0.62f;
                gs.vel.z *= 0.62f;
            } else {
                gs.vel.y = 0.0f;
                gs.vel.x *= std::max(0.0f, 1.0f - 7.0f * dt);
                gs.vel.z *= std::max(0.0f, 1.0f - 7.0f * dt);
            }
        }

        const float horizSpeed = std::hypot(gs.vel.x, gs.vel.z);
        if (gs.pos.y <= kGlowstickFloorY + 0.005f &&
            std::abs(gs.vel.y) < 0.05f &&
            horizSpeed < 0.08f) {
            gs.pos.y = kGlowstickFloorY;
            gs.vel = glm::vec3(0.0f);
            gs.settled = true;
        }
    }
}

InteractTarget WorldInteractables::findBestInteractTarget(const glm::vec3& playerEyePos,
                                                          const glm::vec3& playerForward,
                                                          const BunkerMap& map,
                                                          bool playerInLocker,
                                                          int activeLockerId,
                                                          float maxRange) const {
    return findBestInteractTargetCoop(
        playerEyePos, playerForward, map, playerInLocker, activeLockerId,
        false, glm::vec3(0.0f), false, maxRange);
}

InteractTarget WorldInteractables::findBestInteractTargetCoop(const glm::vec3& playerEyePos,
                                                              const glm::vec3& playerForward,
                                                              const BunkerMap& map,
                                                              bool playerInLocker,
                                                              int activeLockerId,
                                                              bool partnerDowned,
                                                              const glm::vec3& partnerPos,
                                                              bool soloOverrideEligible,
                                                              float maxRange) const {
    if (playerInLocker) {
        return InteractTarget{
            InteractType::Locker,
            activeLockerId,
            0.0f,
            "[E] SPIND VERLASSEN"
        };
    }

    const float fwdLen = glm::length(playerForward);
    if (fwdLen < 1e-5f) {
        return {};
    }
    const glm::vec3 fwd = playerForward / fwdLen;
    const std::vector<bool> closedMask = buildClosedDoorMask();

    InteractTarget best{};
    float bestScore = -1e9f;

    auto consider = [&](InteractType type,
                        int id,
                        const glm::vec3& targetPos,
                        float priorityBonus,
                        float minDot,
                        bool isDoor,
                        const std::string& prompt) {
        const glm::vec3 delta = targetPos - playerEyePos;
        const float dist = glm::length(delta);
        if (dist > maxRange || dist < 1e-4f) {
            return;
        }
        const float align = glm::dot(delta / dist, fwd);
        const float effectiveMinDot = (dist < 1.25f) ? std::min(minDot, 0.35f) : minDot;
        if (align < effectiveMinDot) {
            return;
        }

        // Verify line of sight (closed door is allowed to hit itself)
        const float horizDist = std::hypot(delta.x, delta.z);
        if (horizDist > 0.15f) {
            const RaycastHit hit = Pathfinder::raycast(
                map, closedMask, playerEyePos, delta, horizDist);
            if (hit.hit) {
                const bool selfDoorHit = isDoor && (hit.doorId == id);
                if (!selfDoorHit && hit.distance < horizDist - 0.25f) {
                    return;
                }
            }
        }

        const float score = align * 3.0f - dist * 0.65f + priorityBonus;
        if (score > bestScore) {
            bestScore = score;
            best.type = type;
            best.id = id;
            best.distance = dist;
            best.prompt = prompt;
        }
    };

    // 0. Co-op Downed Partner Revive (highest priority when partner is bleeding out right beside you)
    if (partnerDowned) {
        const glm::vec3 reviveTarget(partnerPos.x, 0.55f, partnerPos.z);
        consider(InteractType::RevivePartner, 0, reviveTarget, 0.70f, 0.30f, false,
                 "[E HALTEN] PARTNER WIEDERBELEBEN (" +
                     formatDurationSeconds(balance_.reviveDuration) + ")");
    }

    // 1. Pickups (slight priority bonus so items are never overshadowed by nearby doors)
    const int batteryPct = static_cast<int>(std::round(balance_.batteryPickupPercent));
    for (const auto& pickup : pickups_) {
        if (pickup.collected) {
            continue;
        }
        const float itemY = (pickup.type == ItemType::EnergyCore) ? 1.05f : 0.45f;
        const glm::vec3 pos(pickup.worldPos.x, itemY, pickup.worldPos.z);
        std::string prompt;
        switch (pickup.type) {
            case ItemType::EnergyCore:
                prompt = "[E] ENERGIEKERN NEHMEN";
                break;
            case ItemType::Battery:
                prompt = "[E] BATTERIE NEHMEN (+" + std::to_string(batteryPct) + "%)";
                break;
            case ItemType::GlowstickPack:
                prompt = "[E] KNICKLICHT-PACK NEHMEN (+3)";
                break;
            case ItemType::NoiseDecoy:
                prompt = "[E] GERÄUSCHKÖDER NEHMEN";
                break;
            case ItemType::Flashbang:
                prompt = "[E] BLENDGRANATE NEHMEN";
                break;
        }
        consider(InteractType::Pickup, pickup.id, pos, 0.35f, 0.48f, false, prompt);
    }

    // 2. Doors
    for (const auto& door : doors_) {
        const glm::vec3 pos(door.worldPos.x, 1.35f, door.worldPos.z);
        std::string prompt;
        if (door.isVaultDoor && !door.vaultUnlocked) {
            prompt = "TRESOR GESPERRT (DOPPEL-KONSOLE)";
        } else if (door.jamTimer > 0.0f && door.state == DoorState::Closed) {
            prompt = "TÜR BLOCKIERT – KURZ WARTEN";
        } else {
            const bool isOpeningOrOpen = (door.state == DoorState::Open || door.state == DoorState::Opening);
            prompt = isOpeningOrOpen ? "[E] TÜR SCHLIESSEN" : "[E] TÜR ÖFFNEN";
        }
        consider(InteractType::Door, door.id, pos, 0.10f, 0.55f, true, prompt);
    }

    // 3. Lockers
    for (const auto& locker : lockers_) {
        if (locker.occupied) {
            continue;
        }
        const glm::vec3 toEye = playerEyePos - locker.worldPos;
        const float frontDot = toEye.x * locker.facingDir.x + toEye.z * locker.facingDir.z;
        if (frontDot < -0.15f) {
            continue;
        }
        const glm::vec3 pos(locker.worldPos.x, 1.25f, locker.worldPos.z);
        consider(InteractType::Locker, locker.id, pos, 0.15f, 0.55f, false, "[E] IN SPIND VERSTECKEN");
    }

    // 4. Co-op Dual Consoles (Exit Airlock & Supply Vaults)
    for (const auto& dc : dualConsoles_) {
        if (dc.unlocked) {
            continue;
        }
        const bool exitNeedsCores = dc.isExit && (exitGate_.coresCollected < exitGate_.coresRequired);
        auto buildConsolePrompt = [&](const char* sideLabel, bool sideActive) -> std::string {
            if (exitNeedsCores) {
                return "AUSGANG-KONSOLE (" +
                       std::to_string(exitGate_.coresCollected) + "/" +
                       std::to_string(exitGate_.coresRequired) + " KERNE)";
            }
            if (soloOverrideEligible) {
                const std::string durStr = formatDurationSeconds(balance_.soloOverrideDuration);
                return dc.isExit
                           ? ("[E HALTEN] AUSGANG NOTFALL-OVERRIDE (" + durStr + ")")
                           : ("[E HALTEN] TRESOR NOTFALL-OVERRIDE (" + durStr + ")");
            }
            if (sideActive) {
                return std::string("KONSOLE ") + sideLabel + " AKTIV – WARTE AUF PARTNER";
            }
            return dc.isExit
                       ? (std::string("[E] AUSGANG-KONSOLE ") + sideLabel + " AKTIVIEREN")
                       : (std::string("[E] TRESOR-KONSOLE ") + sideLabel + " AKTIVIEREN");
        };

        const glm::vec3 pA(dc.posA.x, 1.15f, dc.posA.z);
        const glm::vec3 pB(dc.posB.x, 1.15f, dc.posB.z);
        consider(InteractType::DualConsoleA, dc.id, pA, 0.30f, 0.45f, false,
                 buildConsolePrompt("A", dc.consoleAActive));
        consider(InteractType::DualConsoleB, dc.id, pB, 0.30f, 0.45f, false,
                 buildConsolePrompt("B", dc.consoleBActive));
    }

    // 5. Exit Airlock Gate
    {
        const glm::vec3 pos(exitGate_.worldPos.x, 1.40f, exitGate_.worldPos.z);
        std::string prompt;
        if (exitGate_.unlocked) {
            prompt = "[E] AUSGANG BETRETEN (FLUCHT)";
        } else if (map.isCoop && exitGate_.coresCollected >= exitGate_.coresRequired) {
            prompt = "AUSGANG GESPERRT (BEIDE KONSOLEN AKTIVIEREN)";
        } else {
            prompt = "AUSGANG GESPERRT (" +
                     std::to_string(exitGate_.coresCollected) + "/" +
                     std::to_string(exitGate_.coresRequired) + " KERNE)";
        }
        consider(InteractType::ExitGate, 0, pos, 0.20f, 0.52f, false, prompt);
    }

    // 6. Optional Environmental Lore Micro-Clues (STRICTLY LOWEST priority:
    //    ONLY considered when no survival interactable is targeted so lore NEVER steals [E]!)
    if (best.type == InteractType::None) {
        for (const auto& clue : map.loreClues) {
            const bool isWallClue = (clue.propType == LorePropType::BrokenTerminal ||
                                     clue.propType == LorePropType::LockerScratch);
            if (isWallClue) {
                const glm::vec3 toEye = playerEyePos - clue.pos;
                const float frontDot = toEye.x * clue.normal.x + toEye.z * clue.normal.z;
                if (frontDot < -0.10f) {
                    continue;
                }
            }
            const glm::vec3 targetPos = isWallClue
                ? clue.pos
                : glm::vec3(clue.pos.x, 0.14f, clue.pos.z);
            const float minDot = isWallClue ? 0.56f : 0.45f;
            const LoreClueEntry& entry = getLoreClueEntry(clue.clueIndex);
            consider(InteractType::LoreClue, clue.id, targetPos, -0.25f, minDot, false, entry.promptLabel);
        }
    }

    return best;
}

const DoorRuntime* WorldInteractables::getDoor(int doorId) const noexcept {
    if (doorId < 0 || static_cast<std::size_t>(doorId) >= doors_.size()) {
        return nullptr;
    }
    return &doors_[static_cast<std::size_t>(doorId)];
}

DoorRuntime* WorldInteractables::getDoor(int doorId) noexcept {
    if (doorId < 0 || static_cast<std::size_t>(doorId) >= doors_.size()) {
        return nullptr;
    }
    return &doors_[static_cast<std::size_t>(doorId)];
}

const LockerRuntime* WorldInteractables::getLocker(int lockerId) const noexcept {
    if (lockerId < 0 || static_cast<std::size_t>(lockerId) >= lockers_.size()) {
        return nullptr;
    }
    return &lockers_[static_cast<std::size_t>(lockerId)];
}

LockerRuntime* WorldInteractables::getLocker(int lockerId) noexcept {
    if (lockerId < 0 || static_cast<std::size_t>(lockerId) >= lockers_.size()) {
        return nullptr;
    }
    return &lockers_[static_cast<std::size_t>(lockerId)];
}

const PickupRuntime* WorldInteractables::getPickup(int pickupId) const noexcept {
    if (pickupId < 0 || static_cast<std::size_t>(pickupId) >= pickups_.size()) {
        return nullptr;
    }
    return &pickups_[static_cast<std::size_t>(pickupId)];
}

const DualConsoleRuntime* WorldInteractables::getDualConsole(int consoleId) const noexcept {
    if (consoleId < 0 || static_cast<std::size_t>(consoleId) >= dualConsoles_.size()) {
        return nullptr;
    }
    return &dualConsoles_[static_cast<std::size_t>(consoleId)];
}

DualConsoleRuntime* WorldInteractables::getDualConsole(int consoleId) noexcept {
    if (consoleId < 0 || static_cast<std::size_t>(consoleId) >= dualConsoles_.size()) {
        return nullptr;
    }
    return &dualConsoles_[static_cast<std::size_t>(consoleId)];
}

} // namespace horror

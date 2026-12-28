#pragma once

#include "core/Types.hpp"
#include "gameplay/NoiseBus.hpp"
#include "world/BunkerMap.hpp"

#include <glm/vec3.hpp>
#include <string>
#include <vector>

namespace horror {

inline constexpr float DOOR_HALF_THICKNESS = 0.14f;
inline constexpr float DOOR_FORCE_DURATION = 2.8f;
inline constexpr float DOOR_OPEN_MASK_THRESHOLD = 0.65f;

struct DoorRuntime {
    int id = -1;
    GridCoord gridPos{};
    DoorOrientation orientation = DoorOrientation::NorthSouth;
    glm::vec3 worldPos{0.0f};
    SectorId sector = SectorId::SectorA;
    DoorState state = DoorState::Closed;
    float openAmount = 0.0f;    // 0 = fully closed, 1 = fully open
    float forceProgress = 0.0f; // 0..1 (~2.8s monster bash duration)
    float bashCooldown = 0.0f;
    float timeSinceBash = 0.0f;
    bool slamClosing = false;
    bool isVaultDoor = false;
    bool vaultUnlocked = false;
    float jamTimer = 0.0f; // > 0: players cannot open this door (random event)

    bool isClosedForMask() const noexcept {
        return (state == DoorState::Closed ||
                state == DoorState::Closing ||
                state == DoorState::BeingForced) &&
               openAmount < DOOR_OPEN_MASK_THRESHOLD;
    }
};

struct LockerRuntime {
    int id = -1;
    GridCoord gridPos{};
    glm::vec3 worldPos{0.0f};
    glm::vec3 facingDir{0.0f, 0.0f, 1.0f};
    glm::vec3 standPos{0.0f};
    SectorId sector = SectorId::SectorA;
    bool occupied = false;
    bool spottedEntering = false;
    float doorOpenAmount = 0.0f; // 0 = closed, 1 = open
};

struct PickupRuntime {
    int id = -1;
    ItemType type = ItemType::EnergyCore;
    GridCoord gridPos{};
    glm::vec3 worldPos{0.0f};
    SectorId sector = SectorId::SectorA;
    bool collected = false;
    float bobPhase = 0.0f;
};

// Glowsticks and thrown gadgets share one physics list.
enum class ProjectileKind : uint8_t {
    Glowstick = 0,
    Decoy,
    Flashbang
};

struct GlowstickRuntime {
    uint16_t id = 0;
    uint8_t ownerId = 0;
    bool isFakeMimic = false;
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    glm::vec3 color{0.18f, 1.0f, 0.55f};
    float age = 0.0f;
    bool settled = false;
    ProjectileKind kind = ProjectileKind::Glowstick;
    float settleAge = -1.0f; // age at which a decoy started beeping (authoritative only)
};

struct DualConsoleRuntime {
    int id = -1;
    bool isExit = false;
    int vaultDoorId = -1;
    glm::vec3 posA{0.0f};
    glm::vec3 posB{0.0f};
    glm::vec3 facingA{0.0f, 0.0f, 1.0f};
    glm::vec3 facingB{0.0f, 0.0f, 1.0f};
    SectorId sector = SectorId::SectorA;
    bool unlocked = false;
    bool consoleAActive = false;
    bool consoleBActive = false;
    int holderA = -1;
    int holderB = -1;
    float syncTimer = 0.0f;
    bool soloOverrideActive = false;
    float soloProgress = 0.0f;
    float alarmEmitTimer = 0.0f;
};

struct ExitGateRuntime {
    GridCoord gridPos{};
    glm::vec3 worldPos{0.0f};
    glm::vec3 facingDir{0.0f, 0.0f, 1.0f};
    bool unlocked = false;
    float openAmount = 0.0f;
    bool alarmActive = false;
    int coresCollected = 0;
    int coresRequired = 4;
};

enum class InteractType : uint8_t {
    None = 0,
    Door,
    Locker,
    Pickup,
    ExitGate,
    DualConsoleA,
    DualConsoleB,
    RevivePartner,
    LoreClue
};

struct InteractTarget {
    InteractType type = InteractType::None;
    int id = -1;
    float distance = 0.0f;
    std::string prompt;
};

class WorldInteractables {
public:
    void init(const BunkerMap& map,
              const DifficultyConfig& config,
              ChallengeMode challengeMode = ChallengeMode::Nightmare);
    void clear();

    void update(float dt,
                const BunkerMap& map,
                NoiseBus& noiseBus,
                std::vector<SoundEvent>& soundEvents);

    // Returns vector indexed by door id; true if closed/closing/beingForced and openAmount < 0.65f.
    std::vector<bool> buildClosedDoorMask() const;

    // Toggles a security door open or closed. Returns true if state changed.
    bool toggleDoor(int doorId,
                    bool slamOnClose,
                    NoiseBus& noiseBus,
                    std::vector<SoundEvent>& soundEvents);

    // Immediately sets a door open or closed (useful for tests or scripted events).
    void setDoorOpenImmediate(int doorId, bool open);

    // Advances monster bashing against a closed door. Returns true once door bursts open.
    bool applyMonsterDoorBash(int doorId,
                              float dt,
                              NoiseBus& noiseBus,
                              std::vector<SoundEvent>& soundEvents,
                              float forceDuration = DOOR_FORCE_DURATION);

    // Unlocks a Co-op Supply Vault door and begins opening it. Returns true if newly unlocked.
    bool unlockVaultDoor(int doorId, std::vector<SoundEvent>& soundEvents);

    // Spawns a thrown glowstick with gravity + bounce + wall collision physics.
    void dropGlowstick(const glm::vec3& origin,
                       const glm::vec3& initialVel,
                       NoiseBus& noiseBus,
                       std::vector<SoundEvent>& soundEvents);

    // Co-op / Mimic overload with explicit color, ownerId, and fake-Mimic flag.
    uint16_t dropGlowstick(const glm::vec3& origin,
                           const glm::vec3& initialVel,
                           const glm::vec3& color,
                           uint8_t ownerId,
                           bool isFakeMimic,
                           NoiseBus& noiseBus,
                           std::vector<SoundEvent>& soundEvents,
                           bool emitNoise = true,
                           bool soundIs3D = false);

    // Spawns a thrown noise decoy or flashbang (physics only; effects are run by GameSession).
    void throwProjectile(const glm::vec3& origin,
                         const glm::vec3& initialVel,
                         ProjectileKind kind,
                         uint8_t ownerId,
                         std::vector<SoundEvent>& soundEvents);

    // Marks pickup as collected and returns its ItemType (returns false if invalid/already collected).
    bool collectPickup(int pickupId, ItemType& outType);

    // Unlocks the exit airlock and activates alarm state.
    void unlockExitGate(std::vector<SoundEvent>& soundEvents);

    // Finds best interactive target in front of the player within maxRange.
    InteractTarget findBestInteractTarget(const glm::vec3& playerEyePos,
                                          const glm::vec3& playerForward,
                                          const BunkerMap& map,
                                          bool playerInLocker = false,
                                          int activeLockerId = -1,
                                          float maxRange = 2.65f) const;

    // Co-op-aware interact target search including Downed partner revive & Dual Console prompts.
    InteractTarget findBestInteractTargetCoop(const glm::vec3& playerEyePos,
                                              const glm::vec3& playerForward,
                                              const BunkerMap& map,
                                              bool playerInLocker,
                                              int activeLockerId,
                                              bool partnerDowned,
                                              const glm::vec3& partnerPos,
                                              bool soloOverrideEligible,
                                              float maxRange = 2.65f) const;

    // Door slab AABB bounds in XZ (matching Pathfinder closed-door slab geometry).
    static void computeDoorSlabBoundsXZ(const DoorRuntime& door,
                                        float& minX, float& maxX,
                                        float& minZ, float& maxZ) noexcept;

    const std::vector<DoorRuntime>& doors() const noexcept { return doors_; }
    std::vector<DoorRuntime>& doors() noexcept { return doors_; }
    const DoorRuntime* getDoor(int doorId) const noexcept;
    DoorRuntime* getDoor(int doorId) noexcept;

    const std::vector<LockerRuntime>& lockers() const noexcept { return lockers_; }
    std::vector<LockerRuntime>& lockers() noexcept { return lockers_; }
    const LockerRuntime* getLocker(int lockerId) const noexcept;
    LockerRuntime* getLocker(int lockerId) noexcept;

    const std::vector<PickupRuntime>& pickups() const noexcept { return pickups_; }
    std::vector<PickupRuntime>& pickups() noexcept { return pickups_; }
    const PickupRuntime* getPickup(int pickupId) const noexcept;

    const std::vector<GlowstickRuntime>& glowsticks() const noexcept { return glowsticks_; }
    std::vector<GlowstickRuntime>& glowsticks() noexcept { return glowsticks_; }

    const std::vector<DualConsoleRuntime>& dualConsoles() const noexcept { return dualConsoles_; }
    std::vector<DualConsoleRuntime>& dualConsoles() noexcept { return dualConsoles_; }
    const DualConsoleRuntime* getDualConsole(int consoleId) const noexcept;
    DualConsoleRuntime* getDualConsole(int consoleId) noexcept;

    const ExitGateRuntime& exitGate() const noexcept { return exitGate_; }
    ExitGateRuntime& exitGate() noexcept { return exitGate_; }

private:
    std::vector<DoorRuntime> doors_;
    std::vector<LockerRuntime> lockers_;
    std::vector<PickupRuntime> pickups_;
    std::vector<GlowstickRuntime> glowsticks_;
    std::vector<DualConsoleRuntime> dualConsoles_;
    ExitGateRuntime exitGate_{};
    BalanceProfile balance_ = getBalanceProfile(ChallengeMode::Nightmare);
    uint32_t glowstickColorCounter_ = 0;
    uint16_t nextGlowstickId_ = 1;
};

} // namespace horror

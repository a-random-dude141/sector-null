#pragma once

#include "ai/Monster.hpp"
#include "core/Math.hpp"
#include "core/Types.hpp"
#include "gameplay/Interactables.hpp"
#include "gameplay/NoiseBus.hpp"
#include "gameplay/Player.hpp"
#include "world/BunkerMap.hpp"

#include <array>
#include <cstdint>
#include <glm/vec3.hpp>
#include <vector>

namespace horror {

struct MimicBaitEvent {
    int monsterId = -1;
    glm::vec3 pos{0.0f};
    bool isVoiceReplay = false;
    uint32_t clipSeed = 0;
    SectorId fakeSector = SectorId::SectorA;
};

struct MonsterUpdateResult {
    bool playerCaught = false;
    int catchingMonsterId = -1;
    MonsterType catchingMonsterType = MonsterType::Sentinel;
    bool rippedFromLocker = false;
    float nearestMonsterDist = 999.0f;
    bool anyChasing = false;
    bool anyAlert = false;

    // Co-op per-player fields (index 0 = Host, index 1 = Client)
    std::array<bool, 2> playerCaughtByIndex{false, false};
    std::array<int, 2> catchingMonsterIdByIndex{-1, -1};
    std::array<MonsterType, 2> catchingMonsterTypeByIndex{MonsterType::Sentinel, MonsterType::Sentinel};
    std::array<bool, 2> rippedFromLockerByIndex{false, false};
    std::array<float, 2> nearestMonsterDistByIndex{999.0f, 999.0f};
    std::array<bool, 2> anyChasingByIndex{false, false};
    std::array<bool, 2> anyAlertByIndex{false, false};

    std::vector<MimicBaitEvent> mimicBaitEvents;
};

class MonsterManager {
public:
    void init(const BunkerMap& map,
              const DifficultyConfig& config,
              uint64_t seed,
              ChallengeMode challengeMode = ChallengeMode::Nightmare);
    void clear();

    MonsterUpdateResult update(float dt,
                               const BunkerMap& map,
                               WorldInteractables& interactables,
                               const Player& player,
                               NoiseBus& noiseBus,
                               std::vector<SoundEvent>& soundEvents);

    // Multi-player Co-op AI tick (Sentinel, Listener, and Mimic UNIT-09).
    MonsterUpdateResult updateCoop(float dt,
                                   const BunkerMap& map,
                                   WorldInteractables& interactables,
                                   const std::array<Player, 2>& players,
                                   NoiseBus& noiseBus,
                                   std::vector<SoundEvent>& soundEvents);

    // Called when player collects an Energy Core. Increases speed/alertness and activates wave spawns.
    // Returns number of newly activated monsters.
    int onCoreCollected(int coresCollected,
                        int coresRequired,
                        const glm::vec3& playerPos,
                        const BunkerMap& map,
                        std::vector<SoundEvent>& soundEvents);

    // Co-op escalation wave activation keeping spawns safely distant from BOTH players.
    int onCoreCollectedCoop(int coresCollected,
                            int coresRequired,
                            const std::array<Player, 2>& players,
                            const BunkerMap& map,
                            std::vector<SoundEvent>& soundEvents);

    // Evaluates whether any active monster currently witnesses the player entering a locker,
    // and immediately sets targetLockerId on witnessing monsters.
    bool witnessLockerEntry(int lockerId,
                            const LockerRuntime& locker,
                            const Player& player,
                            const BunkerMap& map,
                            const std::vector<bool>& closedDoorMask);

    // Stuns every active monster within radius that has line of sight to pos (flashbang).
    // Returns the number of monsters hit.
    int stunInRadius(const glm::vec3& pos,
                     float radius,
                     float durationSec,
                     const BunkerMap& map,
                     const std::vector<bool>& closedDoorMask);

    // True if this player currently holds the monster in view (Watcher freeze rule).
    static bool isObservedBy(const Player& player,
                             const Monster& monster,
                             const BunkerMap& map,
                             const std::vector<bool>& closedDoorMask) noexcept;

    // Read-only visibility query (does not mutate monster states).
    bool canAnyMonsterSeePlayer(const Player& player,
                                const BunkerMap& map,
                                const std::vector<bool>& closedDoorMask) const;

    const std::vector<Monster>& monsters() const noexcept { return monsters_; }
    std::vector<Monster>& monsters() noexcept { return monsters_; }
    const Monster* getMonster(int id) const noexcept;
    Monster* getMonster(int id) noexcept;

    int activeCount() const noexcept;
    int coresCollected() const noexcept { return coresCollected_; }
    float escalationMultiplier() const noexcept { return escalationMul_; }
    bool isExitUnlocked() const noexcept { return exitUnlocked_; }
    const BalanceProfile& balanceProfile() const noexcept { return balance_; }

private:
    struct AvoidZone {
        glm::vec3 pos{0.0f};
        bool isDowned = false;
    };

    float unseenLockerSearchCapSec() const noexcept;
    float unseenLockerCampLimitSec() const noexcept;
    float unseenLockerDisperseSec() const noexcept;
    float downedDisperseSec() const noexcept;

    void updateWatcher(Monster& monster,
                       float dt,
                       const BunkerMap& map,
                       WorldInteractables& interactables,
                       std::vector<bool>& closedDoorMask,
                       const Player* const* players,
                       int playerCount,
                       const std::vector<AvoidZone>& avoidZones,
                       NoiseBus& noiseBus,
                       std::vector<SoundEvent>& soundEvents,
                       MonsterUpdateResult& result);

    void relocateWatcher(Monster& monster,
                         const BunkerMap& map,
                         const std::vector<bool>& closedDoorMask,
                         const Player* const* players,
                         int playerCount);

    GridCoord pickNextPatrolWaypoint(Monster& monster,
                                     const BunkerMap& map,
                                     const glm::vec3* biasPlayerPos,
                                     const std::vector<AvoidZone>& avoidZones);

    GridCoord pickMimicLureWaypoint(Monster& monster,
                                    const BunkerMap& map,
                                    const std::array<Player, 2>& players,
                                    const std::vector<AvoidZone>& avoidZones);

    bool forceDisperseFrom(Monster& monster,
                           const glm::vec3& avoidPos,
                           float minDistMeters,
                           float disperseSec,
                           const BunkerMap& map,
                           const std::vector<bool>& closedDoorMask,
                           const std::vector<AvoidZone>& avoidZones,
                           bool keepSearchStateBriefly = false);

    glm::vec3 chooseSafeWaveSpawnPos(const BunkerMap& map,
                                     const glm::vec3& playerPos,
                                     const glm::vec3& preferredPos) const;

    glm::vec3 chooseSafeWaveSpawnPosCoop(const BunkerMap& map,
                                         const std::array<Player, 2>& players,
                                         const glm::vec3& preferredPos) const;

    void computePathTo(Monster& monster,
                       const BunkerMap& map,
                       const std::vector<bool>& closedDoorMask,
                       const glm::vec3& destPos,
                       float closedDoorPenalty);

    bool moveAlongPathOrDirect(Monster& monster,
                               float speed,
                               float dt,
                               const BunkerMap& map,
                               const WorldInteractables& interactables,
                               const std::vector<bool>& closedDoorMask,
                               bool allowBreakDoor,
                               int& outBlockedDoorId);

    void emitMonsterLocomotionAudio(Monster& monster,
                                    float actualMoveSpeed,
                                    float dt,
                                    std::vector<SoundEvent>& soundEvents);

    void applyCoopPostHitBackoff(Monster& monster,
                                 const glm::vec3& downedPos,
                                 const BunkerMap& map,
                                 const std::vector<bool>& closedDoorMask,
                                 const std::vector<AvoidZone>& avoidZones);

    DifficultyConfig config_{};
    BalanceProfile balance_ = getBalanceProfile(ChallengeMode::Nightmare);
    Rng rng_{0x5EC70240ULL};
    std::vector<Monster> monsters_;
    int coresCollected_ = 0;
    int coresRequired_ = 4;
    float escalationMul_ = 1.0f;
    bool exitUnlocked_ = false;
    float animClock_ = 0.0f;
};

} // namespace horror

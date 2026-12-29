#include "ai/MonsterManager.hpp"

#include "world/Pathfinder.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace horror {
namespace {

GridCoord clampToWalkableCell(const BunkerMap& map, const glm::vec3& worldPos) {
    GridCoord c = worldToTile(worldPos);
    if (map.isWalkable(c)) {
        return c;
    }
    // Search outward in small rings for nearest walkable tile
    for (int r = 1; r <= 4; ++r) {
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                const GridCoord cand{c.x + dx, c.z + dz};
                if (map.isWalkable(cand)) {
                    return cand;
                }
            }
        }
    }
    return map.spawnCell;
}

bool isHiddenUnseenInLocker(const Player& player) noexcept {
    return player.isAlive() && player.inLocker() && !player.seenEnteringLocker();
}

bool isLoudSoundForDisperseBreak(const NoiseEvent& evt, const glm::vec3& avoidPos) noexcept {
    if (distXZ(evt.pos, avoidPos) < 10.0f) {
        return false;
    }
    return evt.loudness >= 0.75f ||
           evt.type == NoiseType::SprintStep ||
           evt.type == NoiseType::DoorSlam ||
           evt.type == NoiseType::CorePickup ||
           evt.type == NoiseType::VoiceLoud ||
           evt.type == NoiseType::SoloOverrideAlarm ||
           evt.type == NoiseType::DecoyBeep ||
           evt.type == NoiseType::FlashbangBang ||
           evt.type == NoiseType::AlarmSiren;
}

} // namespace

float MonsterManager::unseenLockerSearchCapSec() const noexcept {
    switch (balance_.mode) {
        case ChallengeMode::Easy:      return 2.5f;
        case ChallengeMode::Normal:    return 3.0f;
        case ChallengeMode::Nightmare: return 3.5f;
    }
    return 3.0f;
}

float MonsterManager::unseenLockerCampLimitSec() const noexcept {
    return (balance_.mode == ChallengeMode::Nightmare) ? 4.0f : 3.5f;
}

float MonsterManager::unseenLockerDisperseSec() const noexcept {
    switch (balance_.mode) {
        case ChallengeMode::Easy:      return 14.0f;
        case ChallengeMode::Normal:    return 12.0f;
        case ChallengeMode::Nightmare: return 10.0f;
    }
    return 12.0f;
}

float MonsterManager::downedDisperseSec() const noexcept {
    switch (balance_.mode) {
        case ChallengeMode::Easy:      return 14.0f;
        case ChallengeMode::Normal:    return 11.0f;
        case ChallengeMode::Nightmare: return 9.0f;
    }
    return 11.0f;
}

void MonsterManager::init(const BunkerMap& map,
                          const DifficultyConfig& config,
                          uint64_t seed,
                          ChallengeMode challengeMode) {
    clear();
    config_ = config;
    balance_ = getBalanceProfile(challengeMode);
    rng_.reseed(seed ^ 0xA1B2C3D49E3779B9ULL);
    coresCollected_ = 0;
    coresRequired_ = config.coreCount;
    escalationMul_ = 1.0f;
    exitUnlocked_ = false;
    animClock_ = 0.0f;

    struct SelectedSpawn {
        std::size_t spawnIdx = 0;
        int assignedWave = 0;
    };

    std::vector<SelectedSpawn> selected;
    const std::size_t totalSpawns = map.monsterSpawnCells.size();
    selected.reserve(totalSpawns);

    if (challengeMode == ChallengeMode::Nightmare) {
        for (std::size_t i = 0; i < totalSpawns; ++i) {
            selected.push_back(SelectedSpawn{i, map.monsterSpawnCells[i].escalationWave});
        }
    } else {
        const MonsterCountLimits limits = getChallengeMonsterCounts(
            config.difficulty, map.isCoop, challengeMode);
        const std::size_t targetInitial = static_cast<std::size_t>(
            std::min<int>(std::max(0, limits.initialCount), static_cast<int>(totalSpawns)));
        const std::size_t targetMax = static_cast<std::size_t>(
            std::min<int>(std::max(limits.initialCount, limits.maxCount), static_cast<int>(totalSpawns)));

        std::vector<uint8_t> used(totalSpawns, 0);
        int sentinelCount = 0;
        int listenerCount = 0;

        auto takeIndex = [&](std::size_t idx, int wave) {
            used[idx] = 1;
            selected.push_back(SelectedSpawn{idx, wave});
            if (map.monsterSpawnCells[idx].type == MonsterType::Sentinel) {
                ++sentinelCount;
            } else if (map.monsterSpawnCells[idx].type == MonsterType::Listener) {
                ++listenerCount;
            }
        };

        auto pickMatching = [&](auto&& predicate, int wave) -> bool {
            for (std::size_t i = 0; i < totalSpawns; ++i) {
                if (!used[i] && predicate(map.monsterSpawnCells[i])) {
                    takeIndex(i, wave);
                    return true;
                }
            }
            return false;
        };

        // 1. Initial active roster: always keep Co-op Mimic active, then ensure archetype variety.
        if (map.isCoop && selected.size() < targetInitial) {
            if (!pickMatching([](const MonsterSpawnPoint& sp) {
                    return sp.type == MonsterType::Mimic && sp.escalationWave == 0;
                }, 0)) {
                pickMatching([](const MonsterSpawnPoint& sp) {
                    return sp.type == MonsterType::Mimic;
                }, 0);
            }
        }
        if (selected.size() < targetInitial) {
            if (!pickMatching([](const MonsterSpawnPoint& sp) {
                    return sp.type == MonsterType::Sentinel && sp.escalationWave == 0;
                }, 0)) {
                pickMatching([](const MonsterSpawnPoint& sp) {
                    return sp.type == MonsterType::Sentinel;
                }, 0);
            }
        }
        if (selected.size() < targetInitial) {
            if (!pickMatching([](const MonsterSpawnPoint& sp) {
                    return sp.type == MonsterType::Listener && sp.escalationWave == 0;
                }, 0)) {
                pickMatching([](const MonsterSpawnPoint& sp) {
                    return sp.type == MonsterType::Listener;
                }, 0);
            }
        }
        while (selected.size() < targetInitial) {
            if (!pickMatching([](const MonsterSpawnPoint& sp) { return sp.escalationWave == 0; }, 0)) {
                if (!pickMatching([](const MonsterSpawnPoint&) { return true; }, 0)) {
                    break;
                }
            }
        }

        // 2. Remaining wave slots up to targetMax: balance Sentinel/Listener variety cleanly.
        int waveSlot = 0;
        while (selected.size() < targetMax) {
            const int assignedWave = (waveSlot == 0) ? 1 : 2;
            const MonsterType preferredType = (listenerCount < sentinelCount)
                                                  ? MonsterType::Listener
                                                  : MonsterType::Sentinel;
            bool picked = pickMatching([&](const MonsterSpawnPoint& sp) {
                return sp.type == preferredType && sp.escalationWave >= 1;
            }, assignedWave);
            if (!picked) {
                picked = pickMatching([&](const MonsterSpawnPoint& sp) {
                    return sp.type == preferredType;
                }, assignedWave);
            }
            if (!picked) {
                picked = pickMatching([](const MonsterSpawnPoint& sp) {
                    return sp.escalationWave >= 1;
                }, assignedWave);
            }
            if (!picked) {
                picked = pickMatching([](const MonsterSpawnPoint&) { return true; }, assignedWave);
            }
            if (!picked) {
                break;
            }
            ++waveSlot;
        }
    }

    monsters_.reserve(selected.size());
    for (std::size_t i = 0; i < selected.size(); ++i) {
        const auto& sp = map.monsterSpawnCells[selected[i].spawnIdx];
        Monster m;
        m.id = static_cast<int>(i);
        m.type = sp.type;
        m.state = MonsterState::Patrol;
        m.activationWave = selected[i].assignedWave;
        m.active = (m.activationWave == 0);
        m.pos = glm::vec3(sp.pos.x, 0.0f, sp.pos.z);
        m.vel = glm::vec3(0.0f);
        m.yaw = rng_.rangeFloat(-PI, PI);
        m.targetPos = m.pos;
        m.lastKnownPlayerPos = m.pos;
        m.targetLockerId = -1;
        m.repathTimer = rng_.rangeFloat(0.0f, 0.35f);
        m.stunTimer = 0.0f;
        m.vocalTimer = (m.type == MonsterType::Listener)
                           ? rng_.rangeFloat(1.0f, 2.2f)
                           : rng_.rangeFloat(3.5f, 6.5f);
        m.animPhase = rng_.rangeFloat(0.0f, TWO_PI);
        m.patrolWaypointIndex = -1;
        m.hasPatrolTarget = false;
        m.targetPlayerIndex = 0;

        if (m.type == MonsterType::Mimic) {
            m.state = MonsterState::MimicLure;
            m.mimicDisguised = true;
            m.mimicFlashlightOn = true;
            m.mimicDisguisePlayerId = 1;
            m.mimicRevealProgress = 0.0f;
            m.mimicBaitTimer = rng_.rangeFloat(10.0f, 16.0f);
            m.mimicGlowstickTimer = rng_.rangeFloat(18.0f, 26.0f);
            m.mimicStareTimer = 0.0f;
            m.mimicOutOfSightTimer = 0.0f;
            m.mimicNextBaitIsVoice = true;
            m.vocalTimer = rng_.rangeFloat(6.0f, 10.0f);
        }
        monsters_.push_back(m);
    }

    // UNIT-13 is appended last with its own Rng so the existing roster stays unchanged for a seed.
    if (challengeMode != ChallengeMode::Easy && config.difficulty != Difficulty::Small &&
        !map.patrolWaypoints.empty()) {
        Rng watcherRng(seed ^ 0x57A2E2013D5EEDULL);
        Monster m;
        m.id = static_cast<int>(monsters_.size());
        m.type = MonsterType::Watcher;
        m.activationWave = 1;
        const int wp = watcherRng.rangeInt(0, static_cast<int>(map.patrolWaypoints.size()) - 1);
        m.pos = tileToWorld(map.patrolWaypoints[static_cast<std::size_t>(wp)], 0.0f);
        m.targetPos = m.pos;
        m.lastKnownPlayerPos = m.pos;
        monsters_.push_back(m);
    }
}

void MonsterManager::clear() {
    monsters_.clear();
    coresCollected_ = 0;
    escalationMul_ = 1.0f;
    exitUnlocked_ = false;
    animClock_ = 0.0f;
}

const Monster* MonsterManager::getMonster(int id) const noexcept {
    if (id < 0 || static_cast<std::size_t>(id) >= monsters_.size()) {
        return nullptr;
    }
    return &monsters_[static_cast<std::size_t>(id)];
}

Monster* MonsterManager::getMonster(int id) noexcept {
    if (id < 0 || static_cast<std::size_t>(id) >= monsters_.size()) {
        return nullptr;
    }
    return &monsters_[static_cast<std::size_t>(id)];
}

int MonsterManager::activeCount() const noexcept {
    int count = 0;
    for (const auto& m : monsters_) {
        if (m.active) {
            ++count;
        }
    }
    return count;
}

bool MonsterManager::canAnyMonsterSeePlayer(const Player& player,
                                            const BunkerMap& map,
                                            const std::vector<bool>& closedDoorMask) const {
    for (const auto& m : monsters_) {
        if (m.active && m.canSeePlayer(player, map, closedDoorMask, balance_)) {
            return true;
        }
    }
    return false;
}

bool MonsterManager::witnessLockerEntry(int lockerId,
                                        const LockerRuntime& locker,
                                        const Player& player,
                                        const BunkerMap& map,
                                        const std::vector<bool>& closedDoorMask) {
    bool witnessed = false;
    for (auto& m : monsters_) {
        if (!m.active || m.stunTimer > 0.0f) {
            continue;
        }
        const bool directSee = m.canSeePlayer(player, map, closedDoorMask, balance_);
        const bool closeChaseLos =
            (m.state == MonsterState::Chase || m.state == MonsterState::Alert) &&
            distXZ(m.pos, player.position()) <= 20.0f * balance_.visionScale &&
            Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, player.position());

        if (directSee || closeChaseLos) {
            witnessed = true;
            m.targetLockerId = lockerId;
            m.lastKnownPlayerPos = locker.standPos;
            m.targetPos = locker.standPos;
            if (m.state != MonsterState::BreakDoor) {
                m.state = MonsterState::Chase;
            }
            m.repathTimer = 0.0f;
            m.alertIntensity = 1.0f;
        }
    }
    return witnessed;
}

glm::vec3 MonsterManager::chooseSafeWaveSpawnPos(const BunkerMap& map,
                                                 const glm::vec3& playerPos,
                                                 const glm::vec3& preferredPos) const {
    auto isFarFromActiveMonsters = [&](const glm::vec3& p) {
        for (const auto& m : monsters_) {
            if (m.active && distXZ(m.pos, p) < 6.0f) {
                return false;
            }
        }
        return true;
    };

    if (distXZ(preferredPos, playerPos) >= 16.0f && isFarFromActiveMonsters(preferredPos)) {
        return preferredPos;
    }

    glm::vec3 bestPos = preferredPos;
    float bestDist = -1.0f;

    auto evaluateCandidate = [&](const glm::vec3& cand) {
        const float d = distXZ(cand, playerPos);
        const float penalty = isFarFromActiveMonsters(cand) ? 0.0f : 8.0f;
        const float score = d - penalty;
        if (score > bestDist) {
            bestDist = score;
            bestPos = cand;
        }
    };

    for (const auto& sp : map.monsterSpawnCells) {
        evaluateCandidate(glm::vec3(sp.pos.x, 0.0f, sp.pos.z));
    }
    for (const auto& wp : map.patrolWaypoints) {
        evaluateCandidate(tileToWorld(wp, 0.0f));
    }
    return bestPos;
}

int MonsterManager::onCoreCollected(int coresCollected,
                                    int coresRequired,
                                    const glm::vec3& playerPos,
                                    const BunkerMap& map,
                                    std::vector<SoundEvent>& soundEvents) {
    coresCollected_ = coresCollected;
    coresRequired_ = std::max(1, coresRequired);
    escalationMul_ = std::min(
        balance_.maxEscalationMul,
        1.0f + balance_.escalationPerCoreSp * static_cast<float>(coresCollected_));
    if (coresCollected_ >= coresRequired_) {
        exitUnlocked_ = true;
    }

    const int wave1Threshold = std::max(2, coresRequired_ / 2);
    const int wave2Threshold = 4;

    int newlyActivated = 0;
    for (auto& m : monsters_) {
        if (m.active) {
            continue;
        }
        const bool shouldActivate =
            (m.activationWave == 1 && coresCollected_ >= wave1Threshold) ||
            (m.activationWave >= 2 && coresCollected_ >= wave2Threshold);
        if (!shouldActivate) {
            continue;
        }

        m.active = true;
        m.state = MonsterState::Patrol;
        m.pos = chooseSafeWaveSpawnPos(map, playerPos, m.pos);
        m.targetPos = m.pos;
        m.lastKnownPlayerPos = m.pos;
        m.path.clear();
        m.pathIndex = 0;
        m.repathTimer = 0.0f;
        m.hasPatrolTarget = false;
        m.campTimer = 0.0f;
        m.disperseTimer = 0.0f;
        m.hasAvoidPos = false;
        m.alertIntensity = 0.55f;
        ++newlyActivated;

        const SoundId cue = (m.type == MonsterType::Sentinel)
                                ? SoundId::SentinelAlert
                                : ((m.type == MonsterType::Watcher) ? SoundId::StoneScrape
                                                                    : SoundId::ListenerShriek);
        soundEvents.push_back(makeSound3D(cue, m.pos, 0.85f, 0.90f, 6.0f, 48.0f));
    }

    return newlyActivated;
}

GridCoord MonsterManager::pickNextPatrolWaypoint(Monster& monster,
                                                 const BunkerMap& map,
                                                 const glm::vec3* biasPlayerPos,
                                                 const std::vector<AvoidZone>& avoidZones) {
    if (map.patrolWaypoints.empty()) {
        return clampToWalkableCell(map, map.exitPos);
    }

    const GridCoord curCell = worldToTile(monster.pos);
    const SectorId playerSector = (biasPlayerPos != nullptr)
                                      ? map.getSector(worldToTile(*biasPlayerPos))
                                      : SectorId::SectorA;
    const SectorId exitSector = map.getSector(map.exitCell);

    int bestIdx = -1;
    float bestScore = -1e9f;

    for (std::size_t i = 0; i < map.patrolWaypoints.size(); ++i) {
        const GridCoord wp = map.patrolWaypoints[i];
        if (static_cast<int>(i) == monster.patrolWaypointIndex && map.patrolWaypoints.size() > 1) {
            continue;
        }
        const int md = manhattanDist(curCell, wp);
        if (md < 3 && map.patrolWaypoints.size() > 2) {
            continue;
        }

        const glm::vec3 wpPos = tileToWorld(wp, 0.0f);
        float score = rng_.rangeFloat(0.0f, 20.0f);
        const SectorId wpSec = map.getSector(wp);

        if (exitUnlocked_) {
            // Bias patrols toward active unhidden player's sector and exit sector once exit unlocks.
            if (wpSec == exitSector || (biasPlayerPos != nullptr && wpSec == playerSector)) {
                score += 18.0f;
            }
            if (biasPlayerPos != nullptr) {
                const float dToPlayer = distXZ(wpPos, *biasPlayerPos);
                score += clamp(24.0f - dToPlayer, 0.0f, 16.0f) * 0.5f;
            }
        } else if (coresCollected_ > 0 && biasPlayerPos != nullptr) {
            // Mild escalation pressure toward unhidden player's general sector
            if (wpSec == playerSector) {
                score += 4.0f * static_cast<float>(coresCollected_);
            }
        }

        // Anti-camping penalties: strongly repel patrol waypoints from unseen lockers & downed bodies.
        for (const auto& zone : avoidZones) {
            const float dZone = distXZ(wpPos, zone.pos);
            const SectorId zoneSec = map.getSector(worldToTile(zone.pos));
            if (zone.isDowned) {
                if (dZone < 16.0f) {
                    score -= 50.0f;
                }
                if (wpSec != zoneSec) {
                    score += 6.0f;
                }
            } else {
                if (dZone < 14.0f) {
                    score -= 45.0f;
                }
                if (wpSec != zoneSec) {
                    score += 4.0f;
                }
            }
        }

        if (monster.hasAvoidPos && monster.disperseTimer > 0.0f) {
            const float dAvoid = distXZ(wpPos, monster.avoidPos);
            if (dAvoid < 16.0f) {
                score -= 55.0f;
            }
            score += std::min(dAvoid, 32.0f) * 0.75f;
        }

        // Encourage patrolling across reasonable distances (not just next door)
        score += static_cast<float>(std::min(md, 14)) * 0.45f;

        if (score > bestScore) {
            bestScore = score;
            bestIdx = static_cast<int>(i);
        }
    }

    if (bestIdx < 0) {
        bestIdx = rng_.rangeInt(0, static_cast<int>(map.patrolWaypoints.size()) - 1);
    }
    monster.patrolWaypointIndex = bestIdx;
    return map.patrolWaypoints[static_cast<std::size_t>(bestIdx)];
}

bool MonsterManager::forceDisperseFrom(Monster& monster,
                                       const glm::vec3& avoidPos,
                                       float minDistMeters,
                                       float disperseSec,
                                       const BunkerMap& map,
                                       const std::vector<bool>& closedDoorMask,
                                       const std::vector<AvoidZone>& avoidZones,
                                       bool keepSearchStateBriefly) {
    monster.targetLockerId = -1;
    monster.breakingDoorId = -1;
    monster.campTimer = 0.0f;
    monster.avoidPos = avoidPos;
    monster.hasAvoidPos = true;
    monster.disperseTimer = std::max(monster.disperseTimer, disperseSec);

    const GridCoord start = clampToWalkableCell(map, monster.pos);
    const SectorId avoidSector = map.getSector(worldToTile(avoidPos));

    int chosenIdx = -1;
    glm::vec3 destPos = tileToWorld(clampToWalkableCell(map, map.exitPos), 0.0f);
    std::vector<GridCoord> chosenPath;

    if (!map.patrolWaypoints.empty()) {
        struct ScoredWp {
            int idx = 0;
            float score = 0.0f;
        };
        std::vector<ScoredWp> candidates;
        candidates.reserve(map.patrolWaypoints.size());

        for (std::size_t i = 0; i < map.patrolWaypoints.size(); ++i) {
            const GridCoord wp = map.patrolWaypoints[i];
            const glm::vec3 wpPos = tileToWorld(wp, 0.0f);
            const float dAvoid = distXZ(wpPos, avoidPos);
            if (dAvoid < 1.5f && map.patrolWaypoints.size() > 1) {
                continue;
            }

            float score = dAvoid * 1.4f + rng_.rangeFloat(0.0f, 4.0f);
            if (dAvoid >= minDistMeters) {
                score += 45.0f;
            }
            if (map.getSector(wp) != avoidSector) {
                score += 26.0f;
            }
            for (const auto& zone : avoidZones) {
                const float dZone = distXZ(wpPos, zone.pos);
                if (zone.isDowned && dZone < 16.0f) {
                    score -= 50.0f;
                } else if (!zone.isDowned && dZone < 14.0f) {
                    score -= 45.0f;
                }
            }
            candidates.push_back(ScoredWp{static_cast<int>(i), score});
        }

        std::sort(candidates.begin(), candidates.end(), [](const ScoredWp& a, const ScoredWp& b) {
            return a.score > b.score;
        });

        const std::size_t maxChecks = std::min<std::size_t>(candidates.size(), 12u);

        // First prefer an open-corridor path (no closed doors) so dispersing monsters never stall at doors.
        for (std::size_t k = 0; k < maxChecks; ++k) {
            const int idx = candidates[k].idx;
            const GridCoord wp = map.patrolWaypoints[static_cast<std::size_t>(idx)];
            auto path = Pathfinder::findPath(map, closedDoorMask, start, wp, -1.0f);
            if (!path.empty()) {
                chosenIdx = idx;
                destPos = tileToWorld(wp, 0.0f);
                chosenPath = std::move(path);
                break;
            }
        }

        // Fallback: allow routing through non-vault closed doors if monster is enclosed in a room.
        if (chosenIdx < 0) {
            for (std::size_t k = 0; k < maxChecks; ++k) {
                const int idx = candidates[k].idx;
                const GridCoord wp = map.patrolWaypoints[static_cast<std::size_t>(idx)];
                auto path = Pathfinder::findPath(map, closedDoorMask, start, wp, DEFAULT_CLOSED_DOOR_PENALTY);
                if (!path.empty()) {
                    chosenIdx = idx;
                    destPos = tileToWorld(wp, 0.0f);
                    chosenPath = std::move(path);
                    break;
                }
            }
        }

        if (chosenIdx < 0 && !candidates.empty()) {
            chosenIdx = candidates.front().idx;
            const GridCoord wp = map.patrolWaypoints[static_cast<std::size_t>(chosenIdx)];
            destPos = tileToWorld(wp, 0.0f);
            chosenPath = Pathfinder::findPath(map, closedDoorMask, start, wp, DEFAULT_CLOSED_DOOR_PENALTY);
        }
    } else {
        const GridCoord goal = clampToWalkableCell(map, destPos);
        chosenPath = Pathfinder::findPath(map, closedDoorMask, start, goal, DEFAULT_CLOSED_DOOR_PENALTY);
    }

    monster.patrolWaypointIndex = chosenIdx;
    monster.targetPos = destPos;
    monster.lastKnownPlayerPos = destPos;
    monster.hasPatrolTarget = true;
    monster.path = std::move(chosenPath);
    monster.pathIndex = (monster.path.size() > 1) ? 1 : 0;
    monster.repathTimer = 4.0f;

    if (keepSearchStateBriefly) {
        monster.state = MonsterState::Search;
        monster.stateTimer = 0.15f;
        monster.searchSubTimer = 2.0f;
    } else if (monster.type == MonsterType::Mimic && monster.mimicDisguised) {
        monster.state = MonsterState::MimicLure;
        monster.stateTimer = 0.0f;
        monster.searchSubTimer = 0.0f;
    } else {
        monster.state = MonsterState::Patrol;
        monster.stateTimer = 0.0f;
        monster.searchSubTimer = 0.0f;
    }

    return !monster.path.empty();
}

void MonsterManager::computePathTo(Monster& monster,
                                   const BunkerMap& map,
                                   const std::vector<bool>& closedDoorMask,
                                   const glm::vec3& destPos,
                                   float closedDoorPenalty) {
    const GridCoord start = clampToWalkableCell(map, monster.pos);
    const GridCoord goal = clampToWalkableCell(map, destPos);
    monster.path = Pathfinder::findPath(map, closedDoorMask, start, goal, closedDoorPenalty);
    monster.pathIndex = (monster.path.size() > 1) ? 1 : 0;
}

bool MonsterManager::moveAlongPathOrDirect(Monster& monster,
                                           float speed,
                                           float dt,
                                           const BunkerMap& map,
                                           const WorldInteractables& interactables,
                                           const std::vector<bool>& closedDoorMask,
                                           bool allowBreakDoor,
                                           int& outBlockedDoorId) {
    outBlockedDoorId = -1;
    if (dt <= 0.0f || speed <= 0.0f) {
        monster.vel = glm::vec3(0.0f);
        return false;
    }

    // Advance path index if we reached current waypoint cell center
    while (monster.pathIndex < monster.path.size()) {
        const GridCoord cell = monster.path[monster.pathIndex];
        const int doorId = map.findDoorAt(cell);
        if (doorId >= 0 &&
            static_cast<std::size_t>(doorId) < closedDoorMask.size() &&
            closedDoorMask[static_cast<std::size_t>(doorId)]) {
            const DoorRuntime* door = interactables.getDoor(doorId);
            if (door != nullptr && distXZ(monster.pos, door->worldPos) <= 1.75f) {
                const bool lockedVault = door->isVaultDoor && !door->vaultUnlocked;
                if (allowBreakDoor && !lockedVault) {
                    outBlockedDoorId = doorId;
                    monster.vel = glm::vec3(0.0f);
                    return false;
                }
            }
        }

        const glm::vec3 wpWorld = tileToWorld(cell, 0.0f);
        if (distXZ(monster.pos, wpWorld) < 0.42f && monster.pathIndex + 1 < monster.path.size()) {
            ++monster.pathIndex;
        } else {
            break;
        }
    }

    glm::vec3 moveTarget = monster.targetPos;
    if (monster.pathIndex < monster.path.size()) {
        // Use exact targetPos on the final cell for smooth approach
        if (monster.pathIndex + 1 == monster.path.size() &&
            worldToTile(monster.targetPos) == monster.path[monster.pathIndex]) {
            moveTarget = monster.targetPos;
        } else {
            moveTarget = tileToWorld(monster.path[monster.pathIndex], 0.0f);
        }
    }

    const glm::vec3 toTarget(moveTarget.x - monster.pos.x, 0.0f, moveTarget.z - monster.pos.z);
    const float dist = std::hypot(toTarget.x, toTarget.z);
    if (dist < 0.08f) {
        monster.vel = glm::vec3(0.0f);
        return true; // arrived
    }

    const glm::vec3 dir(toTarget.x / dist, 0.0f, toTarget.z / dist);

    // Check closed door directly ahead along movement direction
    if (allowBreakDoor) {
        const RaycastHit hit = Pathfinder::raycast(
            map, closedDoorMask, monster.pos, dir, std::min(dist, 1.45f));
        if (hit.hit && hit.doorId >= 0) {
            const DoorRuntime* door = interactables.getDoor(hit.doorId);
            const bool lockedVault = (door != nullptr && door->isVaultDoor && !door->vaultUnlocked);
            if (!lockedVault) {
                outBlockedDoorId = hit.doorId;
                monster.vel = glm::vec3(0.0f);
                return false;
            }
        }
    }

    const float turnRate = (monster.state == MonsterState::Chase) ? 8.5f : 4.5f;
    monster.turnToward(dir, turnRate, dt);

    const float step = std::min(dist, speed * dt);
    const glm::vec3 oldPos = monster.pos;
    const int subSteps = std::max(1, static_cast<int>(std::ceil(step / 0.14f)));
    const glm::vec3 subDelta = dir * (step / static_cast<float>(subSteps));
    for (int s = 0; s < subSteps; ++s) {
        monster.pos.x += subDelta.x;
        monster.pos.z += subDelta.z;
        monster.pos = Player::resolveCircleCollision(
            monster.pos, MONSTER_RADIUS, map, interactables, closedDoorMask);
    }

    monster.vel = (monster.pos - oldPos) / dt;
    monster.vel.y = 0.0f;
    return false;
}

void MonsterManager::emitMonsterLocomotionAudio(Monster& monster,
                                                float actualMoveSpeed,
                                                float dt,
                                                std::vector<SoundEvent>& soundEvents) {
    if (actualMoveSpeed > 0.35f) {
        monster.animPhase += actualMoveSpeed * dt * 1.55f;
        if (monster.animPhase > TWO_PI * 100.0f) {
            monster.animPhase = std::fmod(monster.animPhase, TWO_PI);
        }

        const float stride = (monster.type == MonsterType::Sentinel)
                                 ? 1.95f
                                 : ((monster.type == MonsterType::Mimic) ? 1.65f : 1.45f);
        monster.stepTimer += actualMoveSpeed * dt;
        if (monster.stepTimer >= stride) {
            monster.stepTimer -= stride;
            const glm::vec3 soundPos = monster.pos + glm::vec3(0.0f, 0.35f, 0.0f);
            if (monster.type == MonsterType::Sentinel) {
                const float gain = (monster.state == MonsterState::Chase) ? 0.92f : 0.65f;
                const float pitch = rng_.rangeFloat(0.92f, 1.06f);
                soundEvents.push_back(makeSound3D(
                    SoundId::SentinelStep, soundPos, gain, pitch, 3.0f, 28.0f));
            } else if (monster.type == MonsterType::Mimic) {
                if (monster.mimicDisguised) {
                    // Realistic human footsteps while disguised as partner!
                    soundEvents.push_back(makeSound3D(
                        SoundId::FootstepWalk, soundPos, 0.68f, rng_.rangeFloat(0.95f, 1.05f), 2.5f, 20.0f));
                } else {
                    const float gain = (monster.state == MonsterState::Chase) ? 0.92f : 0.68f;
                    soundEvents.push_back(makeSound3D(
                        SoundId::SentinelStep, soundPos, gain, rng_.rangeFloat(1.10f, 1.26f), 3.0f, 28.0f));
                }
            } else {
                // Listener footsteps are lighter; during Chase it emits eerie rapid clicks
                if (monster.state == MonsterState::Chase) {
                    soundEvents.push_back(makeSound3D(
                        SoundId::ListenerClick,
                        monster.pos + glm::vec3(0.0f, 1.15f, 0.0f),
                        0.82f,
                        rng_.rangeFloat(1.12f, 1.30f),
                        2.8f,
                        24.0f));
                } else {
                    soundEvents.push_back(makeSound3D(
                        SoundId::FootstepCrouch, soundPos, 0.40f, rng_.rangeFloat(0.85f, 1.05f), 2.0f, 14.0f));
                }
            }
        }
    }

    // Periodic eerie vocalizations / echolocation clicks (disguised Mimic stays silent to fool players!)
    if (monster.type == MonsterType::Mimic && monster.mimicDisguised) {
        return;
    }

    monster.vocalTimer -= dt;
    if (monster.vocalTimer <= 0.0f) {
        const glm::vec3 headPos = monster.pos + glm::vec3(0.0f, monster.eyeHeight(), 0.0f);
        if (monster.type == MonsterType::Listener) {
            const bool urgent = (monster.state == MonsterState::Chase || monster.state == MonsterState::Alert);
            soundEvents.push_back(makeSound3D(
                SoundId::ListenerClick,
                headPos,
                urgent ? 0.90f : 0.68f,
                urgent ? rng_.rangeFloat(1.10f, 1.28f) : rng_.rangeFloat(0.88f, 1.08f),
                3.2f,
                28.0f));
            monster.vocalTimer = urgent ? rng_.rangeFloat(0.55f, 0.95f) : rng_.rangeFloat(1.7f, 2.8f);
        } else if (monster.type == MonsterType::Mimic) {
            const bool urgent = (monster.state == MonsterState::Chase);
            soundEvents.push_back(makeSound3D(
                SoundId::ListenerClick,
                headPos,
                urgent ? 0.85f : 0.55f,
                rng_.rangeFloat(0.75f, 0.95f),
                3.2f,
                26.0f));
            monster.vocalTimer = urgent ? rng_.rangeFloat(1.6f, 2.8f) : rng_.rangeFloat(3.8f, 6.2f);
        } else {
            const bool urgent = (monster.state == MonsterState::Chase);
            soundEvents.push_back(makeSound3D(
                SoundId::SentinelGrowl,
                headPos,
                urgent ? 0.85f : 0.55f,
                rng_.rangeFloat(0.88f, 1.04f),
                3.5f,
                26.0f));
            monster.vocalTimer = urgent ? rng_.rangeFloat(2.8f, 4.4f) : rng_.rangeFloat(5.0f, 8.5f);
        }
    }
}

MonsterUpdateResult MonsterManager::update(float dt,
                                           const BunkerMap& map,
                                           WorldInteractables& interactables,
                                           const Player& player,
                                           NoiseBus& noiseBus,
                                           std::vector<SoundEvent>& soundEvents) {
    MonsterUpdateResult result{};
    if (dt <= 0.0f) {
        return result;
    }

    animClock_ += dt;
    std::vector<bool> closedDoorMask = interactables.buildClosedDoorMask();
    const glm::vec3 playerPos = player.position();
    const bool playerHiddenUnseen = isHiddenUnseenInLocker(player);

    std::vector<AvoidZone> avoidZones;
    if (playerHiddenUnseen) {
        avoidZones.push_back(AvoidZone{playerPos, false});
    }
    const glm::vec3* patrolBiasPtr = (player.isAlive() && !playerHiddenUnseen) ? &playerPos : nullptr;

    // Sync locker targeting state
    if (!player.inLocker()) {
        for (auto& m : monsters_) {
            m.targetLockerId = -1;
        }
    } else if (player.seenEnteringLocker()) {
        // Ensure at least one active monster targets the compromised locker
        // (supports direct unit tests setting seenEnteringLocker as well as normal gameplay)
        bool anyTargeting = false;
        for (const auto& m : monsters_) {
            if (m.active && m.targetLockerId == player.activeLockerId()) {
                anyTargeting = true;
                break;
            }
        }
        if (!anyTargeting) {
            Monster* nearest = nullptr;
            float bestDist = std::numeric_limits<float>::infinity();
            for (auto& m : monsters_) {
                if (!m.active) {
                    continue;
                }
                const float d = distXZ(m.pos, playerPos);
                if (d < bestDist) {
                    bestDist = d;
                    nearest = &m;
                }
            }
            if (nearest != nullptr) {
                if (const LockerRuntime* locker = interactables.getLocker(player.activeLockerId())) {
                    nearest->targetLockerId = locker->id;
                    nearest->lastKnownPlayerPos = locker->standPos;
                    nearest->targetPos = locker->standPos;
                    if (nearest->state != MonsterState::BreakDoor) {
                        nearest->state = MonsterState::Chase;
                    }
                    nearest->repathTimer = 0.0f;
                    nearest->alertIntensity = 1.0f;
                }
            }
        }
    } else {
        // Player is safely hidden unseen in a locker -> clear any stale locker target
        for (auto& m : monsters_) {
            m.targetLockerId = -1;
        }
    }

    const auto& noiseEvents = noiseBus.events();

    for (auto& m : monsters_) {
        if (!m.active) {
            continue;
        }

        const float distToPlayer = distXZ(m.pos, playerPos);
        result.nearestMonsterDist = std::min(result.nearestMonsterDist, distToPlayer);

        if (m.type == MonsterType::Watcher) {
            const Player* const watched[1] = {&player};
            updateWatcher(m, dt, map, interactables, closedDoorMask, watched, 1,
                          avoidZones, noiseBus, soundEvents, result);
            if (!result.playerCaught && result.playerCaughtByIndex[0]) {
                result.playerCaught = true;
                result.catchingMonsterId = result.catchingMonsterIdByIndex[0];
                result.catchingMonsterType = result.catchingMonsterTypeByIndex[0];
                result.rippedFromLocker = result.rippedFromLockerByIndex[0];
            }
            continue;
        }

        // Stunned monster (after non-fatal SP hit) twitches in place, cannot catch, then enters Search.
        if (m.stunTimer > 0.0f) {
            m.stunTimer = std::max(0.0f, m.stunTimer - dt);
            m.vel = glm::vec3(0.0f);
            m.breakingDoorId = -1;
            m.targetLockerId = -1;
            m.sawPlayerLastTick = false;
            m.alertIntensity = 0.65f;
            m.headTwitch = std::sin(animClock_ * 42.0f + static_cast<float>(m.id)) * 0.55f;
            m.animPhase += dt * 3.0f;
            if (m.stunTimer <= 0.0f) {
                m.state = MonsterState::Search;
                m.stateTimer = ((m.type == MonsterType::Sentinel)
                                    ? SENTINEL_SEARCH_DURATION
                                    : LISTENER_SEARCH_DURATION) *
                               balance_.searchDurationScale;
                m.searchSubTimer = 0.0f;
                m.path.clear();
                m.pathIndex = 0;
            }
            continue;
        }

        if (m.disperseTimer > 0.0f) {
            m.disperseTimer = std::max(0.0f, m.disperseTimer - dt);
            if (m.disperseTimer <= 0.0f) {
                m.hasAvoidPos = false;
            }
        }

        // 1. Sensory check: Vision
        const bool seesPlayer = m.canSeePlayer(player, map, closedDoorMask, balance_);
        m.sawPlayerLastTick = seesPlayer;

        // 2. Sensory check: Hearing (pick loudest/most recent audible noise this tick)
        bool heardNoise = false;
        NoiseEvent strongestNoise{};
        float bestNoisePriority = -1.0f;
        for (const auto& evt : noiseEvents) {
            if (m.disperseTimer > 0.0f && m.hasAvoidPos &&
                !isLoudSoundForDisperseBreak(evt, m.avoidPos)) {
                continue;
            }
            float d = 0.0f;
            if (!m.canHearNoise(evt, &d, balance_)) {
                continue;
            }
            const float priority = evt.loudness * 2.0f + (1.0f / (1.0f + d * 0.1f));
            if (priority > bestNoisePriority) {
                bestNoisePriority = priority;
                strongestNoise = evt;
                heardNoise = true;
            }
        }

        // 3. Compromised locker target check
        const bool chasingCompromisedLocker =
            player.inLocker() &&
            player.seenEnteringLocker() &&
            m.targetLockerId == player.activeLockerId() &&
            m.targetLockerId >= 0;

        if (chasingCompromisedLocker) {
            m.disperseTimer = 0.0f;
            m.hasAvoidPos = false;
            m.campTimer = 0.0f;
            if (const LockerRuntime* locker = interactables.getLocker(m.targetLockerId)) {
                m.lastKnownPlayerPos = locker->standPos;
                m.targetPos = locker->standPos;
                if (m.state != MonsterState::Chase && m.state != MonsterState::BreakDoor) {
                    m.state = MonsterState::Chase;
                    m.repathTimer = 0.0f;
                }
            }
        } else if (seesPlayer) {
            m.disperseTimer = 0.0f;
            m.hasAvoidPos = false;
            m.campTimer = 0.0f;
            m.lastKnownPlayerPos = playerPos;
            m.targetPos = playerPos;
            if (m.state == MonsterState::Patrol || m.state == MonsterState::Search) {
                m.state = MonsterState::Alert;
                m.stateTimer = ((m.type == MonsterType::Sentinel)
                                    ? SENTINEL_ALERT_DURATION
                                    : LISTENER_ALERT_DURATION) *
                               balance_.alertDurationScale;
                m.repathTimer = 0.0f;
                const SoundId alertSound = (m.type == MonsterType::Sentinel)
                                               ? SoundId::SentinelAlert
                                               : SoundId::ListenerShriek;
                soundEvents.push_back(makeSound3D(
                    alertSound, m.pos + glm::vec3(0.0f, m.eyeHeight(), 0.0f), 0.95f, 1.0f, 4.0f, 34.0f));
            }
        } else if (heardNoise && !(strongestNoise.type == NoiseType::DecoyBeep &&
                                   m.state == MonsterState::Search &&
                                   distXZ(m.pos, strongestNoise.pos) < 2.5f)) {
            m.disperseTimer = 0.0f;
            m.hasAvoidPos = false;
            m.campTimer = 0.0f;
            m.lastKnownPlayerPos = strongestNoise.pos;
            m.targetPos = strongestNoise.pos;
            if (m.state == MonsterState::Patrol || m.state == MonsterState::Search) {
                m.state = MonsterState::Alert;
                m.stateTimer = ((m.type == MonsterType::Sentinel)
                                    ? SENTINEL_ALERT_DURATION
                                    : LISTENER_ALERT_DURATION) *
                               balance_.alertDurationScale;
                m.repathTimer = 0.0f;
                const SoundId alertSound = (m.type == MonsterType::Sentinel)
                                               ? SoundId::SentinelAlert
                                               : SoundId::ListenerShriek;
                soundEvents.push_back(makeSound3D(
                    alertSound, m.pos + glm::vec3(0.0f, m.eyeHeight(), 0.0f), 0.92f, 1.02f, 4.0f, 34.0f));
            } else if (m.state == MonsterState::Chase || m.state == MonsterState::Alert) {
                // Immediately refresh chase target to newer sound origin
                m.repathTimer = 0.0f;
            }
        }

        // 3b. Unseen locker anti-camping (SP): cap local Search & force dispersion after brief suspense
        if (!chasingCompromisedLocker && !seesPlayer && playerHiddenUnseen) {
            const float dLocker = distXZ(m.pos, playerPos);
            const bool alreadyDispersingFromLocker =
                m.disperseTimer > 0.0f && m.hasAvoidPos && distXZ(m.avoidPos, playerPos) <= 3.0f;

            if (m.state == MonsterState::Search && !alreadyDispersingFromLocker) {
                if (dLocker <= 7.5f || distXZ(m.lastKnownPlayerPos, playerPos) <= 7.5f) {
                    m.stateTimer = std::min(m.stateTimer, unseenLockerSearchCapSec());
                }
            }

            if ((m.state == MonsterState::Patrol || m.state == MonsterState::Search) &&
                !alreadyDispersingFromLocker && dLocker <= 7.5f) {
                m.campTimer += dt;
                if (m.campTimer >= unseenLockerCampLimitSec()) {
                    forceDisperseFrom(m, playerPos, 18.0f, unseenLockerDisperseSec(),
                                      map, closedDoorMask, avoidZones);
                }
            } else if (dLocker > 7.5f) {
                m.campTimer = std::max(0.0f, m.campTimer - dt * 1.5f);
            }
        } else if (!playerHiddenUnseen) {
            m.campTimer = std::max(0.0f, m.campTimer - dt * 1.5f);
        }

        // 4. FSM Execution
        const float patrolEscalation = (balance_.mode == ChallengeMode::Nightmare)
                                           ? (1.0f + 0.03f * static_cast<float>(coresCollected_))
                                           : std::min(balance_.maxEscalationMul,
                                                      1.0f + 0.5f * balance_.escalationPerCoreSp *
                                                                 static_cast<float>(coresCollected_));
        const float patrolSpeed = ((m.type == MonsterType::Sentinel)
                                       ? config_.sentinelPatrolSpeed
                                       : config_.listenerPatrolSpeed) *
                                  balance_.patrolSpeedScale *
                                  patrolEscalation;
        const float chaseSpeed = ((m.type == MonsterType::Sentinel)
                                      ? config_.baseSentinelSpeed
                                      : config_.baseListenerSpeed) *
                                 balance_.monsterSpeedScale *
                                 escalationMul_;

        m.repathTimer = std::max(0.0f, m.repathTimer - dt);

        switch (m.state) {
            case MonsterState::Patrol: {
                m.alertIntensity = std::max(0.0f, m.alertIntensity - 1.5f * dt);
                m.headTwitch = (m.type == MonsterType::Listener)
                                   ? std::sin(animClock_ * 7.0f + static_cast<float>(m.id)) * 0.14f
                                   : std::sin(animClock_ * 1.4f + static_cast<float>(m.id)) * 0.08f;

                if (!m.hasPatrolTarget || m.path.empty() || m.pathIndex >= m.path.size()) {
                    if (!m.hasPatrolTarget) {
                        const GridCoord wp = pickNextPatrolWaypoint(m, map, patrolBiasPtr, avoidZones);
                        m.targetPos = tileToWorld(wp, 0.0f);
                        m.hasPatrolTarget = true;
                    }
                    // Patrol routes around closed doors whenever an open-corridor path exists
                    // to prevent ping-pong loops at closed doors.
                    computePathTo(m, map, closedDoorMask, m.targetPos, -1.0f);
                    if (m.path.empty()) {
                        computePathTo(m, map, closedDoorMask, m.targetPos, DEFAULT_CLOSED_DOOR_PENALTY);
                    }
                }

                const float effectivePatrolSpeed =
                    (m.disperseTimer > 0.0f && m.hasAvoidPos && distXZ(m.pos, m.avoidPos) < 20.0f)
                        ? std::min(chaseSpeed, std::max(patrolSpeed * 1.45f, 3.55f))
                        : patrolSpeed;

                int blockedDoorId = -1;
                const bool arrived = moveAlongPathOrDirect(
                    m, effectivePatrolSpeed, dt, map, interactables, closedDoorMask, true, blockedDoorId);

                if (blockedDoorId >= 0) {
                    // Try rerouting without passing through closed doors first
                    const GridCoord start = clampToWalkableCell(map, m.pos);
                    const GridCoord goal = clampToWalkableCell(map, m.targetPos);
                    auto detour = Pathfinder::findPath(map, closedDoorMask, start, goal, -1.0f);
                    if (!detour.empty()) {
                        m.path = std::move(detour);
                        m.pathIndex = (m.path.size() > 1) ? 1 : 0;
                    } else if (m.disperseTimer > 0.0f && m.hasAvoidPos &&
                               distXZ(m.pos, m.avoidPos) < 14.0f) {
                        // Enclosed behind a closed door near avoidPos: force through to leave
                        m.preBreakState = MonsterState::Patrol;
                        m.breakingDoorId = blockedDoorId;
                        m.state = MonsterState::BreakDoor;
                        m.stateTimer = 0.0f;
                        m.vel = glm::vec3(0.0f);
                    } else {
                        // Waypoint is only reachable through this closed door; pick another waypoint
                        m.hasPatrolTarget = false;
                        m.path.clear();
                        m.repathTimer = 0.0f;
                    }
                } else if (arrived || distXZ(m.pos, m.targetPos) < 0.75f) {
                    m.hasPatrolTarget = false;
                    m.path.clear();
                    m.repathTimer = 0.0f;
                }
                break;
            }

            case MonsterState::Alert: {
                result.anyAlert = true;
                m.vel = glm::vec3(0.0f);
                m.alertIntensity = std::min(1.0f, m.alertIntensity + 4.5f * dt);
                m.headTwitch = std::sin(animClock_ * 34.0f) *
                               ((m.type == MonsterType::Listener) ? 0.45f : 0.16f);

                const glm::vec3 lookDir(m.lastKnownPlayerPos.x - m.pos.x, 0.0f, m.lastKnownPlayerPos.z - m.pos.z);
                m.turnToward(lookDir, 11.0f, dt);

                m.stateTimer -= dt;
                if (m.stateTimer <= 0.0f) {
                    m.state = MonsterState::Chase;
                    m.repathTimer = 0.0f;
                }
                break;
            }

            case MonsterState::Chase: {
                result.anyChasing = true;
                m.alertIntensity = std::min(1.0f, m.alertIntensity + 3.0f * dt);
                m.headTwitch = (m.type == MonsterType::Listener)
                                   ? std::sin(animClock_ * 28.0f + static_cast<float>(m.id)) * 0.34f
                                   : std::sin(animClock_ * 9.0f) * 0.06f;

                m.targetPos = m.lastKnownPlayerPos;
                const bool directLosToTarget =
                    seesPlayer &&
                    Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, m.targetPos);

                if (directLosToTarget) {
                    m.path.clear();
                    m.pathIndex = 0;
                } else if (m.repathTimer <= 0.0f || m.path.empty()) {
                    computePathTo(m, map, closedDoorMask, m.targetPos, DEFAULT_CLOSED_DOOR_PENALTY);
                    m.repathTimer = 0.40f;
                    if (m.path.empty() && !chasingCompromisedLocker) {
                        m.state = MonsterState::Search;
                        m.stateTimer = ((m.type == MonsterType::Sentinel)
                                            ? SENTINEL_SEARCH_DURATION
                                            : LISTENER_SEARCH_DURATION) *
                                       balance_.searchDurationScale;
                        m.searchSubTimer = 0.0f;
                        break;
                    }
                }

                int blockedDoorId = -1;
                const bool arrived = moveAlongPathOrDirect(
                    m, chaseSpeed, dt, map, interactables, closedDoorMask, true, blockedDoorId);

                if (blockedDoorId >= 0) {
                    m.preBreakState = MonsterState::Chase;
                    m.breakingDoorId = blockedDoorId;
                    m.state = MonsterState::BreakDoor;
                    m.stateTimer = 0.0f;
                    m.vel = glm::vec3(0.0f);
                } else if (!seesPlayer && !chasingCompromisedLocker &&
                           (arrived || distXZ(m.pos, m.lastKnownPlayerPos) < 0.85f)) {
                    m.state = MonsterState::Search;
                    m.stateTimer = ((m.type == MonsterType::Sentinel)
                                        ? SENTINEL_SEARCH_DURATION
                                        : LISTENER_SEARCH_DURATION) *
                                   balance_.searchDurationScale;
                    if (playerHiddenUnseen &&
                        (distXZ(m.pos, playerPos) <= 7.5f || distXZ(m.lastKnownPlayerPos, playerPos) <= 7.5f)) {
                        m.stateTimer = std::min(m.stateTimer, unseenLockerSearchCapSec());
                    }
                    m.searchSubTimer = 0.0f;
                    m.path.clear();
                    m.pathIndex = 0;
                }
                break;
            }

            case MonsterState::BreakDoor: {
                result.anyChasing = true;
                m.vel = glm::vec3(0.0f);
                m.alertIntensity = 1.0f;
                m.animPhase += dt * 7.5f;
                m.headTwitch = std::sin(animClock_ * 22.0f) * 0.25f;

                const DoorRuntime* door = interactables.getDoor(m.breakingDoorId);
                if (door == nullptr || door->state == DoorState::Open) {
                    m.breakingDoorId = -1;
                    m.state = m.preBreakState;
                    m.repathTimer = 0.0f;
                    break;
                }

                const glm::vec3 toDoor(door->worldPos.x - m.pos.x, 0.0f, door->worldPos.z - m.pos.z);
                m.turnToward(toDoor, 9.0f, dt);

                const bool brokenOpen = interactables.applyMonsterDoorBash(
                    m.breakingDoorId, dt, noiseBus, soundEvents, balance_.doorForceDuration);
                if (brokenOpen) {
                    m.breakingDoorId = -1;
                    m.state = m.preBreakState;
                    m.repathTimer = 0.0f;
                    closedDoorMask = interactables.buildClosedDoorMask();
                }
                break;
            }

            case MonsterState::Search: {
                result.anyAlert = true;
                m.alertIntensity = clamp(m.alertIntensity - 0.35f * dt, 0.35f, 1.0f);
                m.stateTimer -= dt;
                m.searchSubTimer -= dt;

                if (m.stateTimer <= 0.0f) {
                    if (m.disperseTimer > 0.0f && m.hasPatrolTarget) {
                        m.state = MonsterState::Patrol;
                    } else if (playerHiddenUnseen &&
                               (distXZ(m.pos, playerPos) <= 9.0f ||
                                distXZ(m.lastKnownPlayerPos, playerPos) <= 9.0f)) {
                        forceDisperseFrom(m, playerPos, 18.0f, unseenLockerDisperseSec(),
                                          map, closedDoorMask, avoidZones);
                    } else {
                        m.state = MonsterState::Patrol;
                        m.hasPatrolTarget = false;
                        m.path.clear();
                        m.repathTimer = 0.0f;
                    }
                    break;
                }

                // Move between nearby walkable tiles around lastKnownPlayerPos while scanning
                if (m.disperseTimer <= 0.0f && m.searchSubTimer <= 0.0f) {
                    const GridCoord center = clampToWalkableCell(map, m.lastKnownPlayerPos);
                    std::vector<GridCoord> searchCells = map.walkableNeighbors(center);
                    searchCells.push_back(center);
                    const GridCoord chosen = rng_.pick(searchCells);
                    m.targetPos = tileToWorld(chosen, 0.0f);
                    computePathTo(m, map, closedDoorMask, m.targetPos, -1.0f);
                    m.searchSubTimer = 2.0f;
                }

                const float searchMoveSpeed =
                    (m.disperseTimer > 0.0f && m.hasAvoidPos && distXZ(m.pos, m.avoidPos) < 20.0f)
                        ? std::min(chaseSpeed, std::max(patrolSpeed * 1.45f, 3.55f))
                        : (patrolSpeed * 1.15f);

                int blockedDoorId = -1;
                const bool arrived = moveAlongPathOrDirect(
                    m, searchMoveSpeed, dt, map, interactables, closedDoorMask, false, blockedDoorId);
                if (arrived) {
                    // Sweep head left and right searching dark corners
                    m.yaw = normalizeAngle(m.yaw + std::sin(animClock_ * 2.6f + static_cast<float>(m.id)) * 1.8f * dt);
                }
                m.headTwitch = std::sin(animClock_ * 12.0f) *
                               ((m.type == MonsterType::Listener) ? 0.28f : 0.10f);
                break;
            }

            case MonsterState::MimicLure:
            case MonsterState::MimicReveal:
                break;
        }

        // 5. Audio steps & vocalizations
        const float actualSpeed = std::hypot(m.vel.x, m.vel.z);
        emitMonsterLocomotionAudio(m, actualSpeed, dt, soundEvents);

        // 6. Catch / Hit check (respects SP post-hit grace window on Easy / Normal)
        if (!result.playerCaught && player.hitGraceTimer() <= 0.0f) {
            if (player.inLocker()) {
                if (player.seenEnteringLocker() && m.targetLockerId == player.activeLockerId()) {
                    if (LockerRuntime* locker = interactables.getLocker(player.activeLockerId())) {
                        const float distStand = distXZ(m.pos, locker->standPos);
                        const float distBody = distXZ(m.pos, locker->worldPos);
                        if (distStand <= 1.25f || distBody <= 1.55f) {
                            locker->doorOpenAmount = 1.0f;
                            result.playerCaught = true;
                            result.catchingMonsterId = m.id;
                            result.catchingMonsterType = m.type;
                            result.rippedFromLocker = true;
                        }
                    }
                }
            } else {
                const float finalDist = distXZ(m.pos, playerPos);
                if (finalDist < MONSTER_KILL_DISTANCE &&
                    Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, playerPos)) {
                    result.playerCaught = true;
                    result.catchingMonsterId = m.id;
                    result.catchingMonsterType = m.type;
                    result.rippedFromLocker = false;
                }
            }
        }
    }

    return result;
}

glm::vec3 MonsterManager::chooseSafeWaveSpawnPosCoop(const BunkerMap& map,
                                                     const std::array<Player, 2>& players,
                                                     const glm::vec3& preferredPos) const {
    auto minDistToAlivePlayers = [&](const glm::vec3& p) {
        float minD = 1e9f;
        for (int i = 0; i < 2; ++i) {
            if (!players[static_cast<std::size_t>(i)].isDeadSpectator()) {
                minD = std::min(minD, distXZ(p, players[static_cast<std::size_t>(i)].position()));
            }
        }
        if (minD > 1e8f) {
            minD = std::min(distXZ(p, players[0].position()), distXZ(p, players[1].position()));
        }
        return minD;
    };

    auto isFarFromActiveMonsters = [&](const glm::vec3& p) {
        for (const auto& m : monsters_) {
            if (m.active && distXZ(m.pos, p) < 6.0f) {
                return false;
            }
        }
        return true;
    };

    if (minDistToAlivePlayers(preferredPos) >= 16.0f && isFarFromActiveMonsters(preferredPos)) {
        return preferredPos;
    }

    glm::vec3 bestPos = preferredPos;
    float bestScore = -1e9f;

    auto evaluateCandidate = [&](const glm::vec3& cand) {
        const float d = minDistToAlivePlayers(cand);
        const float penalty = isFarFromActiveMonsters(cand) ? 0.0f : 8.0f;
        const float score = d - penalty;
        if (score > bestScore) {
            bestScore = score;
            bestPos = cand;
        }
    };

    for (const auto& sp : map.monsterSpawnCells) {
        evaluateCandidate(glm::vec3(sp.pos.x, 0.0f, sp.pos.z));
    }
    for (const auto& wp : map.patrolWaypoints) {
        evaluateCandidate(tileToWorld(wp, 0.0f));
    }
    return bestPos;
}

int MonsterManager::onCoreCollectedCoop(int coresCollected,
                                        int coresRequired,
                                        const std::array<Player, 2>& players,
                                        const BunkerMap& map,
                                        std::vector<SoundEvent>& soundEvents) {
    coresCollected_ = coresCollected;
    coresRequired_ = std::max(1, coresRequired);
    escalationMul_ = std::min(
        balance_.maxEscalationMul,
        1.0f + balance_.escalationPerCoreCoop * static_cast<float>(coresCollected_));
    if (coresCollected_ >= coresRequired_) {
        exitUnlocked_ = true;
    }

    const int wave1Threshold = std::max(2, coresRequired_ / 2);
    const int wave2Threshold = std::max(4, (coresRequired_ * 3) / 4);

    int newlyActivated = 0;
    for (auto& m : monsters_) {
        if (m.active) {
            continue;
        }
        const bool shouldActivate =
            (m.activationWave == 1 && coresCollected_ >= wave1Threshold) ||
            (m.activationWave >= 2 && coresCollected_ >= wave2Threshold);
        if (!shouldActivate) {
            continue;
        }

        m.active = true;
        m.state = (m.type == MonsterType::Mimic) ? MonsterState::MimicLure : MonsterState::Patrol;
        m.pos = chooseSafeWaveSpawnPosCoop(map, players, m.pos);
        m.targetPos = m.pos;
        m.lastKnownPlayerPos = m.pos;
        m.path.clear();
        m.pathIndex = 0;
        m.repathTimer = 0.0f;
        m.hasPatrolTarget = false;
        m.campTimer = 0.0f;
        m.disperseTimer = 0.0f;
        m.hasAvoidPos = false;
        m.alertIntensity = 0.55f;
        ++newlyActivated;

        const SoundId cue = (m.type == MonsterType::Sentinel)
                                ? SoundId::SentinelAlert
                                : ((m.type == MonsterType::Watcher) ? SoundId::StoneScrape
                                                                    : SoundId::ListenerShriek);
        soundEvents.push_back(makeSound3D(cue, m.pos, 0.85f, 0.90f, 6.0f, 48.0f));
    }

    return newlyActivated;
}

GridCoord MonsterManager::pickMimicLureWaypoint(Monster& monster,
                                                const BunkerMap& map,
                                                const std::array<Player, 2>& players,
                                                const std::vector<AvoidZone>& avoidZones) {
    if (map.patrolWaypoints.empty()) {
        return clampToWalkableCell(map, map.exitPos);
    }

    const bool p0Valid = players[0].isAlive() && !isHiddenUnseenInLocker(players[0]);
    const bool p1Valid = players[1].isAlive() && !isHiddenUnseenInLocker(players[1]);
    const bool hasAnchor = p0Valid || p1Valid;
    glm::vec3 anchor = map.exitPos;
    if (p0Valid && p1Valid) {
        anchor = (players[0].position() + players[1].position()) * 0.5f;
    } else if (p0Valid) {
        anchor = players[0].position();
    } else if (p1Valid) {
        anchor = players[1].position();
    }

    const GridCoord curCell = worldToTile(monster.pos);
    int bestIdx = -1;
    float bestScore = -1e9f;

    for (std::size_t i = 0; i < map.patrolWaypoints.size(); ++i) {
        const GridCoord wp = map.patrolWaypoints[i];
        if (static_cast<int>(i) == monster.patrolWaypointIndex && map.patrolWaypoints.size() > 1) {
            continue;
        }
        const int md = manhattanDist(curCell, wp);
        if (md < 3 && map.patrolWaypoints.size() > 2) {
            continue;
        }

        const glm::vec3 wpPos = tileToWorld(wp, 0.0f);
        float score = rng_.rangeFloat(0.0f, 14.0f);

        if (hasAnchor) {
            // Prefer sectors between unhidden alive players (sweet spot ~12..28m)
            const float dAnchor = distXZ(wpPos, anchor);
            score += clamp(34.0f - dAnchor, 0.0f, 34.0f) * 0.65f;

            float minPlayerDist = 999.0f;
            for (int p = 0; p < 2; ++p) {
                const Player& pl = players[static_cast<std::size_t>(p)];
                if (pl.isAlive() && !isHiddenUnseenInLocker(pl)) {
                    minPlayerDist = std::min(minPlayerDist, distXZ(wpPos, pl.position()));
                }
            }
            if (minPlayerDist >= 10.0f && minPlayerDist <= 28.0f) {
                score += 14.0f;
            } else if (minPlayerDist < 6.0f) {
                score -= 10.0f;
            }
        }

        // Anti-camping penalties: strongly repel Mimic away from downed bodies & unseen lockers.
        const SectorId wpSec = map.getSector(wp);
        for (const auto& zone : avoidZones) {
            const float dZone = distXZ(wpPos, zone.pos);
            const SectorId zoneSec = map.getSector(worldToTile(zone.pos));
            if (zone.isDowned) {
                if (dZone < 16.0f) {
                    score -= 50.0f;
                }
                if (wpSec != zoneSec) {
                    score += 6.0f;
                }
            } else {
                if (dZone < 14.0f) {
                    score -= 45.0f;
                }
                if (wpSec != zoneSec) {
                    score += 4.0f;
                }
            }
        }

        if (monster.hasAvoidPos && monster.disperseTimer > 0.0f) {
            const float dAvoid = distXZ(wpPos, monster.avoidPos);
            if (dAvoid < 16.0f) {
                score -= 55.0f;
            }
            score += std::min(dAvoid, 32.0f) * 0.75f;
        }

        if (score > bestScore) {
            bestScore = score;
            bestIdx = static_cast<int>(i);
        }
    }

    if (bestIdx < 0) {
        bestIdx = rng_.rangeInt(0, static_cast<int>(map.patrolWaypoints.size()) - 1);
    }
    monster.patrolWaypointIndex = bestIdx;
    return map.patrolWaypoints[static_cast<std::size_t>(bestIdx)];
}

void MonsterManager::applyCoopPostHitBackoff(Monster& monster,
                                             const glm::vec3& downedPos,
                                             const BunkerMap& map,
                                             const std::vector<bool>& closedDoorMask,
                                             const std::vector<AvoidZone>& avoidZones) {
    // Disperse away from downed body on ALL difficulties (Easy, Normal, AND Nightmare!)
    // so no monster ever camps on top of a downed teammate.
    std::vector<AvoidZone> zonesWithBody = avoidZones;
    zonesWithBody.push_back(AvoidZone{downedPos, true});
    forceDisperseFrom(monster,
                      downedPos,
                      20.0f,
                      downedDisperseSec(),
                      map,
                      closedDoorMask,
                      zonesWithBody,
                      /*keepSearchStateBriefly=*/true);
}

MonsterUpdateResult MonsterManager::updateCoop(float dt,
                                               const BunkerMap& map,
                                               WorldInteractables& interactables,
                                               const std::array<Player, 2>& players,
                                               NoiseBus& noiseBus,
                                               std::vector<SoundEvent>& soundEvents) {
    MonsterUpdateResult result{};
    if (dt <= 0.0f) {
        return result;
    }

    animClock_ += dt;
    std::vector<bool> closedDoorMask = interactables.buildClosedDoorMask();
    const auto& noiseEvents = noiseBus.events();

    std::vector<AvoidZone> avoidZones;
    for (int p = 0; p < 2; ++p) {
        const Player& pl = players[static_cast<std::size_t>(p)];
        if (pl.isDowned()) {
            avoidZones.push_back(AvoidZone{pl.position(), true});
        } else if (isHiddenUnseenInLocker(pl)) {
            avoidZones.push_back(AvoidZone{pl.position(), false});
        }
    }

    // Validate existing locker targets against both players
    for (auto& m : monsters_) {
        if (m.targetLockerId < 0) {
            continue;
        }
        bool stillValid = false;
        for (int p = 0; p < 2; ++p) {
            const Player& pl = players[static_cast<std::size_t>(p)];
            if (pl.isAlive() && pl.inLocker() && pl.seenEnteringLocker() &&
                pl.activeLockerId() == m.targetLockerId) {
                stillValid = true;
                m.targetPlayerIndex = p;
                break;
            }
        }
        if (!stillValid) {
            m.targetLockerId = -1;
        }
    }

    // Ensure any compromised locker for an alive player is targeted by nearest active non-disguised monster
    for (int p = 0; p < 2; ++p) {
        const Player& pl = players[static_cast<std::size_t>(p)];
        if (!pl.isAlive() || !pl.inLocker() || !pl.seenEnteringLocker()) {
            continue;
        }
        bool anyTargeting = false;
        for (const auto& m : monsters_) {
            if (m.active && m.targetLockerId == pl.activeLockerId()) {
                anyTargeting = true;
                break;
            }
        }
        if (!anyTargeting) {
            Monster* nearest = nullptr;
            float bestDist = std::numeric_limits<float>::infinity();
            for (auto& m : monsters_) {
                if (!m.active || (m.type == MonsterType::Mimic && m.mimicDisguised)) {
                    continue;
                }
                const float d = distXZ(m.pos, pl.position());
                if (d < bestDist) {
                    bestDist = d;
                    nearest = &m;
                }
            }
            if (nearest != nullptr) {
                if (const LockerRuntime* locker = interactables.getLocker(pl.activeLockerId())) {
                    nearest->targetLockerId = locker->id;
                    nearest->targetPlayerIndex = p;
                    nearest->lastKnownPlayerPos = locker->standPos;
                    nearest->targetPos = locker->standPos;
                    if (nearest->state != MonsterState::BreakDoor) {
                        nearest->state = MonsterState::Chase;
                    }
                    nearest->repathTimer = 0.0f;
                    nearest->alertIntensity = 1.0f;
                }
            }
        }
    }

    auto hasAnyAliveLosTo = [&](const Monster& m) -> bool {
        for (int p = 0; p < 2; ++p) {
            const Player& pl = players[static_cast<std::size_t>(p)];
            if (!pl.isAlive() || pl.inLocker()) {
                continue;
            }
            if (distXZ(m.pos, pl.position()) <= 24.0f &&
                Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, pl.position())) {
                return true;
            }
        }
        return false;
    };

    for (auto& m : monsters_) {
        if (!m.active) {
            continue;
        }

        // Update nearest monster distances for both players
        for (int p = 0; p < 2; ++p) {
            const float d = distXZ(m.pos, players[static_cast<std::size_t>(p)].position());
            // Disguised Mimic keeps stealth distance impact softened until revealed
            if (!(m.type == MonsterType::Mimic && m.mimicDisguised)) {
                result.nearestMonsterDistByIndex[static_cast<std::size_t>(p)] =
                    std::min(result.nearestMonsterDistByIndex[static_cast<std::size_t>(p)], d);
            }
        }

        if (m.type == MonsterType::Watcher) {
            const Player* const watched[2] = {&players[0], &players[1]};
            updateWatcher(m, dt, map, interactables, closedDoorMask, watched, 2,
                          avoidZones, noiseBus, soundEvents, result);
            continue;
        }

        if (m.stunTimer > 0.0f) {
            m.stunTimer = std::max(0.0f, m.stunTimer - dt);
            m.vel = glm::vec3(0.0f);
            m.breakingDoorId = -1;
            m.targetLockerId = -1;
            m.sawPlayerLastTick = false;
            m.alertIntensity = 0.65f;
            m.headTwitch = std::sin(animClock_ * 42.0f + static_cast<float>(m.id)) * 0.55f;
            m.animPhase += dt * 3.0f;
            if (m.stunTimer <= 0.0f) {
                m.state = MonsterState::Search;
                m.stateTimer = ((m.type == MonsterType::Mimic)
                                    ? MIMIC_SEARCH_DURATION
                                    : ((m.type == MonsterType::Sentinel)
                                           ? SENTINEL_SEARCH_DURATION
                                           : LISTENER_SEARCH_DURATION)) *
                               balance_.searchDurationScale;
                m.searchSubTimer = 0.0f;
                m.path.clear();
                m.pathIndex = 0;
            }
            continue;
        }

        // =========================================================================
        // MIMIC UNIT-09 SPECIALIZED STATES: MimicLure & MimicReveal
        // =========================================================================
        if (m.type == MonsterType::Mimic && m.state == MonsterState::MimicLure) {
            if (m.disperseTimer > 0.0f) {
                m.disperseTimer = std::max(0.0f, m.disperseTimer - dt);
                if (m.disperseTimer <= 0.0f) {
                    m.hasAvoidPos = false;
                }
            }
            m.mimicDisguised = true;
            m.mimicFlashlightOn = true;
            m.mimicRevealProgress = std::max(0.0f, m.mimicRevealProgress - 2.0f * dt);
            m.alertIntensity = std::max(0.0f, m.alertIntensity - 1.2f * dt);
            m.headTwitch = std::sin(animClock_ * 5.3f + static_cast<float>(m.id)) * 0.04f;
            m.mimicOutOfSightTimer = 0.0f;

            // Choose nearest alive player and disguise as THEIR partner!
            int nearestAliveIdx = 0;
            float nearestAliveDist = 999.0f;
            for (int p = 0; p < 2; ++p) {
                const Player& pl = players[static_cast<std::size_t>(p)];
                if (!pl.isAlive()) {
                    continue;
                }
                const float d = distXZ(m.pos, pl.position());
                if (d < nearestAliveDist) {
                    nearestAliveDist = d;
                    nearestAliveIdx = p;
                }
            }
            m.mimicDisguisePlayerId = static_cast<uint8_t>(1 - nearestAliveIdx);

            // Check unmask triggers: close approach (< 3.8m with LOS), touch, or direct flashlight stare (> 2.2s within 11m)
            bool shouldUnmask = false;
            int unmaskTriggerPlayer = nearestAliveIdx;
            bool anyFlashlightStare = false;
            bool baitRangeEligible = false;
            bool anyTooCloseDirectLos = false;

            for (int p = 0; p < 2; ++p) {
                const Player& pl = players[static_cast<std::size_t>(p)];
                if (!pl.isAlive() || pl.inLocker()) {
                    continue;
                }
                const float d = distXZ(m.pos, pl.position());
                const bool hasLos = Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, pl.position());

                if (d < 8.0f && hasLos) {
                    anyTooCloseDirectLos = true;
                }
                if (d >= 10.0f && d <= 34.0f) {
                    baitRangeEligible = true;
                }

                // Trigger 1: Close proximity or touch
                if ((d < balance_.mimicUnmaskCloseDist && hasLos) || d < 1.25f) {
                    shouldUnmask = true;
                    unmaskTriggerPlayer = p;
                    break;
                }

                // Trigger 2: Direct flashlight beam held on disguised Mimic within 11m
                if (pl.flashlightOn() && d <= MIMIC_UNMASK_FLASHLIGHT_DIST && hasLos && d > 1e-3f) {
                    const glm::vec3 toMimic(
                        (m.pos.x - pl.position().x) / d,
                        0.0f,
                        (m.pos.z - pl.position().z) / d);
                    const glm::vec3 pFwd = pl.forwardDirXZ();
                    const float align = pFwd.x * toMimic.x + pFwd.z * toMimic.z;
                    if (align >= 0.88f) {
                        anyFlashlightStare = true;
                        unmaskTriggerPlayer = p;
                    }
                }
            }

            if (anyFlashlightStare) {
                m.mimicStareTimer += dt;
                if (m.mimicStareTimer > MIMIC_UNMASK_STARE_TIME) {
                    shouldUnmask = true;
                }
            } else {
                m.mimicStareTimer = std::max(0.0f, m.mimicStareTimer - dt * 0.6f);
            }

            if (shouldUnmask) {
                m.disperseTimer = 0.0f;
                m.hasAvoidPos = false;
                m.campTimer = 0.0f;
                m.state = MonsterState::MimicReveal;
                m.stateTimer = balance_.mimicRevealDuration;
                m.mimicDisguised = false;
                m.mimicFlashlightOn = false;
                m.mimicRevealProgress = 0.05f;
                m.mimicStareTimer = 0.0f;
                m.targetPlayerIndex = unmaskTriggerPlayer;
                m.lastKnownPlayerPos = players[static_cast<std::size_t>(unmaskTriggerPlayer)].position();
                m.targetPos = m.lastKnownPlayerPos;
                m.vel = glm::vec3(0.0f);
                m.alertIntensity = 1.0f;
                m.path.clear();
                m.pathIndex = 0;

                const glm::vec3 headPos = m.pos + glm::vec3(0.0f, m.eyeHeight(), 0.0f);
                soundEvents.push_back(makeSound3D(SoundId::SentinelAlert, headPos, 1.0f, 0.84f, 4.5f, 38.0f));
                soundEvents.push_back(makeSound3D(SoundId::ListenerShriek, headPos, 0.92f, 1.12f, 4.5f, 38.0f));
                result.anyAlert = true;
                result.anyAlertByIndex[static_cast<std::size_t>(unmaskTriggerPlayer)] = true;
                continue;
            }

            // Anti-camping for disguised Mimic near downed bodies & unseen lockers
            bool mimicNearAvoid = false;
            for (const auto& zone : avoidZones) {
                const float limitDist = zone.isDowned ? 8.5f : 7.5f;
                if (distXZ(m.pos, zone.pos) <= limitDist) {
                    mimicNearAvoid = true;
                    const bool alreadyDispersingHere =
                        m.disperseTimer > 0.0f && m.hasAvoidPos && distXZ(m.avoidPos, zone.pos) <= 3.0f;
                    if (!alreadyDispersingHere) {
                        m.campTimer += dt;
                        const float campLimit = zone.isDowned ? 1.8f : unseenLockerCampLimitSec();
                        if (m.campTimer >= campLimit) {
                            forceDisperseFrom(m,
                                              zone.pos,
                                              zone.isDowned ? 20.0f : 18.0f,
                                              zone.isDowned ? 10.0f : unseenLockerDisperseSec(),
                                              map,
                                              closedDoorMask,
                                              avoidZones);
                        }
                    }
                    break;
                }
            }
            if (!mimicNearAvoid) {
                m.campTimer = std::max(0.0f, m.campTimer - dt * 1.5f);
            }

            // Periodic Bait: alternating 3D stolen voice replay & fake radio ping
            const bool suppressBaitNearAvoid =
                m.disperseTimer > 0.0f && m.hasAvoidPos && distXZ(m.pos, m.avoidPos) < 12.0f;
            m.mimicBaitTimer -= dt;
            if (m.mimicBaitTimer <= 0.0f && baitRangeEligible && !anyTooCloseDirectLos && !suppressBaitNearAvoid) {
                MimicBaitEvent bait;
                bait.monsterId = m.id;
                bait.pos = m.pos + glm::vec3(0.0f, 1.55f, 0.0f);
                bait.isVoiceReplay = m.mimicNextBaitIsVoice;
                bait.clipSeed = rng_.nextU32();
                bait.fakeSector = map.getSector(worldToTile(m.pos));
                result.mimicBaitEvents.push_back(bait);

                if (!bait.isVoiceReplay) {
                    soundEvents.push_back(makeSound3D(
                        SoundId::MimicFakePing, bait.pos, 0.88f, 0.96f, 4.0f, 38.0f));
                }

                m.mimicNextBaitIsVoice = !m.mimicNextBaitIsVoice;
                m.mimicBaitTimer = rng_.rangeFloat(12.0f, 20.0f);
            }

            // Periodic Fake Partner-Colored Glowstick drop
            m.mimicGlowstickTimer -= dt;
            if (m.mimicGlowstickTimer <= 0.0f && nearestAliveDist >= 8.0f && nearestAliveDist <= 36.0f &&
                !suppressBaitNearAvoid) {
                const glm::vec3 fakeColor = (m.mimicDisguisePlayerId == 0)
                                                ? COOP_HOST_GLOWSTICK_COLOR
                                                : COOP_CLIENT_GLOWSTICK_COLOR;
                const glm::vec3 fwd = m.forwardDir();
                const glm::vec3 dropOrigin = m.pos + glm::vec3(0.0f, 1.15f, 0.0f) + fwd * 0.35f;
                const glm::vec3 dropVel = fwd * 2.4f + glm::vec3(0.0f, 0.8f, 0.0f);
                interactables.dropGlowstick(
                    dropOrigin, dropVel, fakeColor, m.mimicDisguisePlayerId, true,
                    noiseBus, soundEvents, /*emitNoise=*/false, /*soundIs3D=*/true);
                m.mimicGlowstickTimer = rng_.rangeFloat(22.0f, 32.0f);
            }

            // Roam corridors at player-like pace (3.1 m/s), brisker while dispersing away
            m.repathTimer = std::max(0.0f, m.repathTimer - dt);
            if (!m.hasPatrolTarget || m.path.empty() || m.pathIndex >= m.path.size()) {
                if (!m.hasPatrolTarget) {
                    const GridCoord wp = pickMimicLureWaypoint(m, map, players, avoidZones);
                    m.targetPos = tileToWorld(wp, 0.0f);
                    m.hasPatrolTarget = true;
                }
                computePathTo(m, map, closedDoorMask, m.targetPos, -1.0f);
                if (m.path.empty()) {
                    computePathTo(m, map, closedDoorMask, m.targetPos, DEFAULT_CLOSED_DOOR_PENALTY);
                }
            }

            const float mimicLureMoveSpeed =
                (m.disperseTimer > 0.0f && m.hasAvoidPos && distXZ(m.pos, m.avoidPos) < 20.0f)
                    ? std::max(MIMIC_LURE_SPEED * balance_.patrolSpeedScale * 1.25f, 3.55f)
                    : (MIMIC_LURE_SPEED * balance_.patrolSpeedScale);

            int blockedDoorId = -1;
            const bool arrived = moveAlongPathOrDirect(
                m, mimicLureMoveSpeed, dt, map, interactables, closedDoorMask, true, blockedDoorId);
            if (blockedDoorId >= 0) {
                const GridCoord start = clampToWalkableCell(map, m.pos);
                const GridCoord goal = clampToWalkableCell(map, m.targetPos);
                auto detour = Pathfinder::findPath(map, closedDoorMask, start, goal, -1.0f);
                if (!detour.empty()) {
                    m.path = std::move(detour);
                    m.pathIndex = (m.path.size() > 1) ? 1 : 0;
                } else {
                    m.hasPatrolTarget = false;
                    m.path.clear();
                    m.repathTimer = 0.0f;
                }
            } else if (arrived || distXZ(m.pos, m.targetPos) < 0.75f) {
                m.hasPatrolTarget = false;
                m.path.clear();
                m.repathTimer = 0.0f;
            }

            emitMonsterLocomotionAudio(m, std::hypot(m.vel.x, m.vel.z), dt, soundEvents);
            continue;
        }

        if (m.type == MonsterType::Mimic && m.state == MonsterState::MimicReveal) {
            result.anyAlert = true;
            result.anyAlertByIndex[static_cast<std::size_t>(clamp(m.targetPlayerIndex, 0, 1))] = true;
            m.vel = glm::vec3(0.0f);
            m.mimicDisguised = false;
            m.mimicFlashlightOn = false;
            m.alertIntensity = 1.0f;
            m.headTwitch = std::sin(animClock_ * 46.0f) * 0.55f;

            const Player& tgt = players[static_cast<std::size_t>(clamp(m.targetPlayerIndex, 0, 1))];
            if (tgt.isAlive()) {
                m.lastKnownPlayerPos = tgt.position();
                m.targetPos = tgt.position();
            }
            const glm::vec3 lookDir(m.lastKnownPlayerPos.x - m.pos.x, 0.0f, m.lastKnownPlayerPos.z - m.pos.z);
            m.turnToward(lookDir, 14.0f, dt);

            m.stateTimer -= dt;
            m.mimicRevealProgress = clamp(
                1.0f - (m.stateTimer / std::max(0.05f, balance_.mimicRevealDuration)), 0.0f, 1.0f);
            if (m.stateTimer <= 0.0f) {
                m.mimicRevealProgress = 1.0f;
                m.state = MonsterState::Chase;
                m.repathTimer = 0.0f;
            }
            continue;
        }

        // =========================================================================
        // STANDARD MULTI-PLAYER SENSORY & FSM (Sentinel, Listener, Revealed Mimic)
        // =========================================================================

        if (m.disperseTimer > 0.0f) {
            m.disperseTimer = std::max(0.0f, m.disperseTimer - dt);
            if (m.disperseTimer <= 0.0f) {
                m.hasAvoidPos = false;
            }
        }

        // 1. Vision check across BOTH alive players (pick closest visible alive player)
        bool seesAnyPlayer = false;
        int seenPlayerIdx = -1;
        float bestSeenDist = 1e9f;
        for (int p = 0; p < 2; ++p) {
            const Player& pl = players[static_cast<std::size_t>(p)];
            if (m.canSeePlayer(pl, map, closedDoorMask, balance_)) {
                const float d = distXZ(m.pos, pl.position());
                if (d < bestSeenDist) {
                    bestSeenDist = d;
                    seenPlayerIdx = p;
                    seesAnyPlayer = true;
                }
            }
        }
        m.sawPlayerLastTick = seesAnyPlayer;

        // 2. Hearing check across all noises
        bool heardNoise = false;
        NoiseEvent strongestNoise{};
        float bestNoisePriority = -1.0f;
        for (const auto& evt : noiseEvents) {
            if (m.disperseTimer > 0.0f && m.hasAvoidPos &&
                !isLoudSoundForDisperseBreak(evt, m.avoidPos)) {
                continue;
            }
            float d = 0.0f;
            if (!m.canHearNoise(evt, &d, balance_)) {
                continue;
            }
            const float priority = evt.loudness * 2.0f + (1.0f / (1.0f + d * 0.1f));
            if (priority > bestNoisePriority) {
                bestNoisePriority = priority;
                strongestNoise = evt;
                heardNoise = true;
            }
        }

        // 3. Compromised locker check
        const bool chasingCompromisedLocker =
            m.targetLockerId >= 0 &&
            players[static_cast<std::size_t>(clamp(m.targetPlayerIndex, 0, 1))].isAlive() &&
            players[static_cast<std::size_t>(clamp(m.targetPlayerIndex, 0, 1))].inLocker() &&
            players[static_cast<std::size_t>(clamp(m.targetPlayerIndex, 0, 1))].seenEnteringLocker() &&
            players[static_cast<std::size_t>(clamp(m.targetPlayerIndex, 0, 1))].activeLockerId() == m.targetLockerId;

        if (chasingCompromisedLocker) {
            m.disperseTimer = 0.0f;
            m.hasAvoidPos = false;
            m.campTimer = 0.0f;
            if (const LockerRuntime* locker = interactables.getLocker(m.targetLockerId)) {
                m.lastKnownPlayerPos = locker->standPos;
                m.targetPos = locker->standPos;
                if (m.state != MonsterState::Chase && m.state != MonsterState::BreakDoor) {
                    m.state = MonsterState::Chase;
                    m.repathTimer = 0.0f;
                }
            }
        } else if (seesAnyPlayer) {
            m.disperseTimer = 0.0f;
            m.hasAvoidPos = false;
            m.campTimer = 0.0f;
            m.targetPlayerIndex = seenPlayerIdx;
            m.lastKnownPlayerPos = players[static_cast<std::size_t>(seenPlayerIdx)].position();
            m.targetPos = m.lastKnownPlayerPos;
            m.mimicOutOfSightTimer = 0.0f;

            if (m.state == MonsterState::Patrol || m.state == MonsterState::Search) {
                if (m.type == MonsterType::Mimic) {
                    m.state = MonsterState::Chase;
                    m.repathTimer = 0.0f;
                } else {
                    m.state = MonsterState::Alert;
                    m.stateTimer = ((m.type == MonsterType::Sentinel)
                                        ? SENTINEL_ALERT_DURATION
                                        : LISTENER_ALERT_DURATION) *
                                   balance_.alertDurationScale;
                    m.repathTimer = 0.0f;
                }
                const SoundId alertSound = (m.type == MonsterType::Sentinel)
                                               ? SoundId::SentinelAlert
                                               : SoundId::ListenerShriek;
                soundEvents.push_back(makeSound3D(
                    alertSound, m.pos + glm::vec3(0.0f, m.eyeHeight(), 0.0f), 0.95f, 1.0f, 4.0f, 34.0f));
            }
        } else if (heardNoise && !(strongestNoise.type == NoiseType::DecoyBeep &&
                                   m.state == MonsterState::Search &&
                                   distXZ(m.pos, strongestNoise.pos) < 2.5f)) {
            m.disperseTimer = 0.0f;
            m.hasAvoidPos = false;
            m.campTimer = 0.0f;
            m.lastKnownPlayerPos = strongestNoise.pos;
            m.targetPos = strongestNoise.pos;
            // Pick closest alive player to noise origin for targetPlayerIndex bookkeeping
            const float d0 = distXZ(strongestNoise.pos, players[0].position());
            const float d1 = distXZ(strongestNoise.pos, players[1].position());
            if (players[0].isAlive() && (!players[1].isAlive() || d0 <= d1)) {
                m.targetPlayerIndex = 0;
            } else if (players[1].isAlive()) {
                m.targetPlayerIndex = 1;
            }

            if (m.state == MonsterState::Patrol || m.state == MonsterState::Search) {
                m.state = MonsterState::Alert;
                m.stateTimer = ((m.type == MonsterType::Sentinel)
                                    ? SENTINEL_ALERT_DURATION
                                    : LISTENER_ALERT_DURATION) *
                               balance_.alertDurationScale;
                m.repathTimer = 0.0f;
                const SoundId alertSound = (m.type == MonsterType::Sentinel)
                                               ? SoundId::SentinelAlert
                                               : SoundId::ListenerShriek;
                soundEvents.push_back(makeSound3D(
                    alertSound, m.pos + glm::vec3(0.0f, m.eyeHeight(), 0.0f), 0.92f, 1.02f, 4.0f, 34.0f));
            } else if (m.state == MonsterState::Chase || m.state == MonsterState::Alert) {
                m.repathTimer = 0.0f;
            }
        }

        // 3b. Co-op anti-camping (downed bodies & unseen lockers) when not actively seeing/chasing a live target
        if (!chasingCompromisedLocker && !seesAnyPlayer && !avoidZones.empty()) {
            const AvoidZone* triggeredZone = nullptr;
            // Prioritize downed-body avoidance first, then occupied unseen lockers.
            for (const auto& zone : avoidZones) {
                if (zone.isDowned && distXZ(m.pos, zone.pos) <= 8.5f) {
                    triggeredZone = &zone;
                    break;
                }
            }
            if (triggeredZone == nullptr) {
                for (const auto& zone : avoidZones) {
                    if (!zone.isDowned && distXZ(m.pos, zone.pos) <= 7.5f) {
                        triggeredZone = &zone;
                        break;
                    }
                }
            }

            // Cap local Search near unseen lockers, or immediately disperse if searching near a downed body.
            if (m.state == MonsterState::Search && m.disperseTimer <= 0.0f) {
                bool dispersedDowned = false;
                for (const auto& zone : avoidZones) {
                    if (zone.isDowned &&
                        (distXZ(m.pos, zone.pos) <= 8.5f || distXZ(m.lastKnownPlayerPos, zone.pos) <= 8.5f)) {
                        forceDisperseFrom(m, zone.pos, 20.0f, 10.0f, map, closedDoorMask, avoidZones);
                        dispersedDowned = true;
                        break;
                    }
                }
                if (!dispersedDowned) {
                    for (const auto& zone : avoidZones) {
                        if (!zone.isDowned &&
                            (distXZ(m.pos, zone.pos) <= 7.5f || distXZ(m.lastKnownPlayerPos, zone.pos) <= 7.5f)) {
                            m.stateTimer = std::min(m.stateTimer, unseenLockerSearchCapSec());
                            break;
                        }
                    }
                }
            }

            if (triggeredZone != nullptr &&
                (m.state == MonsterState::Patrol || m.state == MonsterState::Search)) {
                const bool alreadyDispersingHere =
                    m.disperseTimer > 0.0f && m.hasAvoidPos &&
                    distXZ(m.avoidPos, triggeredZone->pos) <= 3.0f;
                if (!alreadyDispersingHere) {
                    m.campTimer += dt;
                    const float campLimit = triggeredZone->isDowned ? 1.8f : unseenLockerCampLimitSec();
                    if (m.campTimer >= campLimit) {
                        forceDisperseFrom(m,
                                          triggeredZone->pos,
                                          triggeredZone->isDowned ? 20.0f : 18.0f,
                                          triggeredZone->isDowned ? 10.0f : unseenLockerDisperseSec(),
                                          map,
                                          closedDoorMask,
                                          avoidZones);
                    }
                }
            } else if (triggeredZone == nullptr) {
                m.campTimer = std::max(0.0f, m.campTimer - dt * 1.5f);
            }
        } else if (avoidZones.empty()) {
            m.campTimer = std::max(0.0f, m.campTimer - dt * 1.5f);
        }

        // 4. FSM Execution
        const float patrolEscalation = (balance_.mode == ChallengeMode::Nightmare)
                                           ? (1.0f + 0.03f * static_cast<float>(coresCollected_))
                                           : std::min(balance_.maxEscalationMul,
                                                      1.0f + 0.5f * balance_.escalationPerCoreCoop *
                                                                 static_cast<float>(coresCollected_));
        const float patrolSpeed = ((m.type == MonsterType::Sentinel)
                                       ? config_.sentinelPatrolSpeed
                                       : ((m.type == MonsterType::Mimic)
                                              ? MIMIC_LURE_SPEED
                                              : config_.listenerPatrolSpeed)) *
                                  balance_.patrolSpeedScale *
                                  patrolEscalation;
        const float chaseSpeed = ((m.type == MonsterType::Sentinel)
                                      ? config_.baseSentinelSpeed
                                      : ((m.type == MonsterType::Mimic)
                                             ? MIMIC_CHASE_SPEED
                                             : config_.baseListenerSpeed)) *
                                 balance_.monsterSpeedScale *
                                 escalationMul_;

        m.repathTimer = std::max(0.0f, m.repathTimer - dt);

        // Anchor position for patrol biasing (nearest unhidden alive player; NEVER downed or unseen locker!)
        const bool p0BiasValid = players[0].isAlive() && !isHiddenUnseenInLocker(players[0]);
        const bool p1BiasValid = players[1].isAlive() && !isHiddenUnseenInLocker(players[1]);
        glm::vec3 patrolBiasPos{0.0f};
        const glm::vec3* patrolBiasPtr = nullptr;
        if (p0BiasValid && p1BiasValid) {
            patrolBiasPos = (distXZ(m.pos, players[0].position()) <= distXZ(m.pos, players[1].position()))
                                ? players[0].position()
                                : players[1].position();
            patrolBiasPtr = &patrolBiasPos;
        } else if (p0BiasValid) {
            patrolBiasPos = players[0].position();
            patrolBiasPtr = &patrolBiasPos;
        } else if (p1BiasValid) {
            patrolBiasPos = players[1].position();
            patrolBiasPtr = &patrolBiasPos;
        }

        const int targetIdx = clamp(m.targetPlayerIndex, 0, 1);

        switch (m.state) {
            case MonsterState::Patrol: {
                m.alertIntensity = std::max(0.0f, m.alertIntensity - 1.5f * dt);
                m.headTwitch = (m.type == MonsterType::Listener)
                                   ? std::sin(animClock_ * 7.0f + static_cast<float>(m.id)) * 0.14f
                                   : std::sin(animClock_ * 1.4f + static_cast<float>(m.id)) * 0.08f;

                // Revealed Mimic re-disguises once out of sight of BOTH players for >= 8s
                if (m.type == MonsterType::Mimic) {
                    if (!hasAnyAliveLosTo(m)) {
                        m.mimicOutOfSightTimer += dt;
                        if (m.mimicOutOfSightTimer >= MIMIC_REDISGUISE_OUT_OF_SIGHT_TIME) {
                            m.mimicDisguised = true;
                            m.mimicFlashlightOn = true;
                            m.mimicRevealProgress = 0.0f;
                            m.mimicOutOfSightTimer = 0.0f;
                            m.state = MonsterState::MimicLure;
                            if (m.disperseTimer <= 0.0f) {
                                m.hasPatrolTarget = false;
                                m.path.clear();
                                m.repathTimer = 0.0f;
                            }
                            break;
                        }
                    } else {
                        m.mimicOutOfSightTimer = 0.0f;
                    }
                }

                if (!m.hasPatrolTarget || m.path.empty() || m.pathIndex >= m.path.size()) {
                    if (!m.hasPatrolTarget) {
                        const GridCoord wp = pickNextPatrolWaypoint(m, map, patrolBiasPtr, avoidZones);
                        m.targetPos = tileToWorld(wp, 0.0f);
                        m.hasPatrolTarget = true;
                    }
                    computePathTo(m, map, closedDoorMask, m.targetPos, -1.0f);
                    if (m.path.empty()) {
                        computePathTo(m, map, closedDoorMask, m.targetPos, DEFAULT_CLOSED_DOOR_PENALTY);
                    }
                }

                const float effectivePatrolSpeed =
                    (m.disperseTimer > 0.0f && m.hasAvoidPos && distXZ(m.pos, m.avoidPos) < 20.0f)
                        ? std::min(chaseSpeed, std::max(patrolSpeed * 1.45f, 3.55f))
                        : patrolSpeed;

                int blockedDoorId = -1;
                const bool arrived = moveAlongPathOrDirect(
                    m, effectivePatrolSpeed, dt, map, interactables, closedDoorMask, true, blockedDoorId);

                if (blockedDoorId >= 0) {
                    const GridCoord start = clampToWalkableCell(map, m.pos);
                    const GridCoord goal = clampToWalkableCell(map, m.targetPos);
                    auto detour = Pathfinder::findPath(map, closedDoorMask, start, goal, -1.0f);
                    if (!detour.empty()) {
                        m.path = std::move(detour);
                        m.pathIndex = (m.path.size() > 1) ? 1 : 0;
                    } else if (m.disperseTimer > 0.0f && m.hasAvoidPos &&
                               distXZ(m.pos, m.avoidPos) < 14.0f) {
                        m.preBreakState = MonsterState::Patrol;
                        m.breakingDoorId = blockedDoorId;
                        m.state = MonsterState::BreakDoor;
                        m.stateTimer = 0.0f;
                        m.vel = glm::vec3(0.0f);
                    } else {
                        m.hasPatrolTarget = false;
                        m.path.clear();
                        m.repathTimer = 0.0f;
                    }
                } else if (arrived || distXZ(m.pos, m.targetPos) < 0.75f) {
                    m.hasPatrolTarget = false;
                    m.path.clear();
                    m.repathTimer = 0.0f;
                }
                break;
            }

            case MonsterState::Alert: {
                result.anyAlert = true;
                result.anyAlertByIndex[static_cast<std::size_t>(targetIdx)] = true;
                m.vel = glm::vec3(0.0f);
                m.alertIntensity = std::min(1.0f, m.alertIntensity + 4.5f * dt);
                m.headTwitch = std::sin(animClock_ * 34.0f) *
                               ((m.type == MonsterType::Listener) ? 0.45f : 0.16f);

                const glm::vec3 lookDir(m.lastKnownPlayerPos.x - m.pos.x, 0.0f, m.lastKnownPlayerPos.z - m.pos.z);
                m.turnToward(lookDir, 11.0f, dt);

                m.stateTimer -= dt;
                if (m.stateTimer <= 0.0f) {
                    m.state = MonsterState::Chase;
                    m.repathTimer = 0.0f;
                }
                break;
            }

            case MonsterState::Chase: {
                result.anyChasing = true;
                result.anyChasingByIndex[static_cast<std::size_t>(targetIdx)] = true;
                m.alertIntensity = std::min(1.0f, m.alertIntensity + 3.0f * dt);
                m.headTwitch = (m.type == MonsterType::Listener)
                                   ? std::sin(animClock_ * 28.0f + static_cast<float>(m.id)) * 0.34f
                                   : std::sin(animClock_ * 9.0f) * 0.06f;

                m.targetPos = m.lastKnownPlayerPos;
                const bool directLosToTarget =
                    seesAnyPlayer &&
                    Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, m.targetPos);

                if (directLosToTarget) {
                    m.path.clear();
                    m.pathIndex = 0;
                } else if (m.repathTimer <= 0.0f || m.path.empty()) {
                    computePathTo(m, map, closedDoorMask, m.targetPos, DEFAULT_CLOSED_DOOR_PENALTY);
                    m.repathTimer = 0.40f;
                    if (m.path.empty() && !chasingCompromisedLocker) {
                        m.state = MonsterState::Search;
                        m.stateTimer = ((m.type == MonsterType::Mimic)
                                            ? MIMIC_SEARCH_DURATION
                                            : ((m.type == MonsterType::Sentinel)
                                                   ? SENTINEL_SEARCH_DURATION
                                                   : LISTENER_SEARCH_DURATION)) *
                                       balance_.searchDurationScale;
                        m.searchSubTimer = 0.0f;
                        break;
                    }
                }

                int blockedDoorId = -1;
                const bool arrived = moveAlongPathOrDirect(
                    m, chaseSpeed, dt, map, interactables, closedDoorMask, true, blockedDoorId);

                if (blockedDoorId >= 0) {
                    m.preBreakState = MonsterState::Chase;
                    m.breakingDoorId = blockedDoorId;
                    m.state = MonsterState::BreakDoor;
                    m.stateTimer = 0.0f;
                    m.vel = glm::vec3(0.0f);
                } else if (!seesAnyPlayer && !chasingCompromisedLocker &&
                           (arrived || distXZ(m.pos, m.lastKnownPlayerPos) < 0.85f)) {
                    bool dispersedDowned = false;
                    for (const auto& zone : avoidZones) {
                        if (zone.isDowned &&
                            (distXZ(m.pos, zone.pos) <= 8.5f ||
                             distXZ(m.lastKnownPlayerPos, zone.pos) <= 8.5f)) {
                            forceDisperseFrom(m, zone.pos, 20.0f, 10.0f, map, closedDoorMask, avoidZones);
                            dispersedDowned = true;
                            break;
                        }
                    }
                    if (!dispersedDowned) {
                        m.state = MonsterState::Search;
                        m.stateTimer = ((m.type == MonsterType::Mimic)
                                            ? MIMIC_SEARCH_DURATION
                                            : ((m.type == MonsterType::Sentinel)
                                                   ? SENTINEL_SEARCH_DURATION
                                                   : LISTENER_SEARCH_DURATION)) *
                                       balance_.searchDurationScale;
                        for (const auto& zone : avoidZones) {
                            if (!zone.isDowned &&
                                (distXZ(m.pos, zone.pos) <= 7.5f ||
                                 distXZ(m.lastKnownPlayerPos, zone.pos) <= 7.5f)) {
                                m.stateTimer = std::min(m.stateTimer, unseenLockerSearchCapSec());
                                break;
                            }
                        }
                        m.searchSubTimer = 0.0f;
                        m.path.clear();
                        m.pathIndex = 0;
                    }
                }
                break;
            }

            case MonsterState::BreakDoor: {
                result.anyChasing = true;
                result.anyChasingByIndex[static_cast<std::size_t>(targetIdx)] = true;
                m.vel = glm::vec3(0.0f);
                m.alertIntensity = 1.0f;
                m.animPhase += dt * 7.5f;
                m.headTwitch = std::sin(animClock_ * 22.0f) * 0.25f;

                const DoorRuntime* door = interactables.getDoor(m.breakingDoorId);
                if (door == nullptr || door->state == DoorState::Open ||
                    (door->isVaultDoor && !door->vaultUnlocked)) {
                    m.breakingDoorId = -1;
                    m.state = m.preBreakState;
                    m.repathTimer = 0.0f;
                    break;
                }

                const glm::vec3 toDoor(door->worldPos.x - m.pos.x, 0.0f, door->worldPos.z - m.pos.z);
                m.turnToward(toDoor, 9.0f, dt);

                const bool brokenOpen = interactables.applyMonsterDoorBash(
                    m.breakingDoorId, dt, noiseBus, soundEvents, balance_.doorForceDuration);
                if (brokenOpen) {
                    m.breakingDoorId = -1;
                    m.state = m.preBreakState;
                    m.repathTimer = 0.0f;
                    closedDoorMask = interactables.buildClosedDoorMask();
                }
                break;
            }

            case MonsterState::Search: {
                result.anyAlert = true;
                result.anyAlertByIndex[static_cast<std::size_t>(targetIdx)] = true;
                m.alertIntensity = clamp(m.alertIntensity - 0.35f * dt, 0.35f, 1.0f);
                m.stateTimer -= dt;
                m.searchSubTimer -= dt;

                // Track out-of-sight re-disguise timer for Mimic UNIT-09
                if (m.type == MonsterType::Mimic) {
                    if (!hasAnyAliveLosTo(m)) {
                        m.mimicOutOfSightTimer += dt;
                        if (m.mimicOutOfSightTimer >= MIMIC_REDISGUISE_OUT_OF_SIGHT_TIME) {
                            m.mimicDisguised = true;
                            m.mimicFlashlightOn = true;
                            m.mimicRevealProgress = 0.0f;
                            m.mimicOutOfSightTimer = 0.0f;
                            m.state = MonsterState::MimicLure;
                            if (m.disperseTimer <= 0.0f) {
                                m.hasPatrolTarget = false;
                                m.path.clear();
                                m.repathTimer = 0.0f;
                            }
                            break;
                        }
                    } else {
                        m.mimicOutOfSightTimer = 0.0f;
                    }
                }

                if (m.stateTimer <= 0.0f) {
                    if (m.disperseTimer > 0.0f && m.hasPatrolTarget) {
                        m.state = MonsterState::Patrol;
                    } else {
                        bool dispersed = false;
                        for (const auto& zone : avoidZones) {
                            const float checkDist = zone.isDowned ? 10.0f : 9.0f;
                            if (distXZ(m.pos, zone.pos) <= checkDist ||
                                distXZ(m.lastKnownPlayerPos, zone.pos) <= checkDist) {
                                forceDisperseFrom(m,
                                                  zone.pos,
                                                  zone.isDowned ? 20.0f : 18.0f,
                                                  zone.isDowned ? 10.0f : unseenLockerDisperseSec(),
                                                  map,
                                                  closedDoorMask,
                                                  avoidZones);
                                dispersed = true;
                                break;
                            }
                        }
                        if (!dispersed) {
                            m.state = MonsterState::Patrol;
                            m.hasPatrolTarget = false;
                            m.path.clear();
                            m.repathTimer = 0.0f;
                        }
                    }
                    break;
                }

                if (m.disperseTimer <= 0.0f && m.searchSubTimer <= 0.0f) {
                    const GridCoord center = clampToWalkableCell(map, m.lastKnownPlayerPos);
                    std::vector<GridCoord> searchCells = map.walkableNeighbors(center);
                    searchCells.push_back(center);
                    const GridCoord chosen = rng_.pick(searchCells);
                    m.targetPos = tileToWorld(chosen, 0.0f);
                    computePathTo(m, map, closedDoorMask, m.targetPos, -1.0f);
                    m.searchSubTimer = 2.0f;
                }

                const float searchMoveSpeed =
                    (m.disperseTimer > 0.0f && m.hasAvoidPos && distXZ(m.pos, m.avoidPos) < 20.0f)
                        ? std::min(chaseSpeed, std::max(patrolSpeed * 1.45f, 3.55f))
                        : (patrolSpeed * 1.15f);

                int blockedDoorId = -1;
                const bool arrived = moveAlongPathOrDirect(
                    m, searchMoveSpeed, dt, map, interactables, closedDoorMask, false, blockedDoorId);
                if (arrived) {
                    m.yaw = normalizeAngle(m.yaw + std::sin(animClock_ * 2.6f + static_cast<float>(m.id)) * 1.8f * dt);
                }
                m.headTwitch = std::sin(animClock_ * 12.0f) *
                               ((m.type == MonsterType::Listener) ? 0.28f : 0.10f);
                break;
            }

            case MonsterState::MimicLure:
            case MonsterState::MimicReveal:
                break;
        }

        // 5. Audio steps & vocalizations
        const float actualSpeed = std::hypot(m.vel.x, m.vel.z);
        emitMonsterLocomotionAudio(m, actualSpeed, dt, soundEvents);

        // 6. Per-player Catch / Downed check (respects Alive state & post-revive grace period)
        for (int p = 0; p < 2; ++p) {
            const std::size_t pi = static_cast<std::size_t>(p);
            const Player& pl = players[pi];
            if (result.playerCaughtByIndex[pi] || !pl.isAlive() || pl.reviveGraceTimer() > 0.0f) {
                continue;
            }

            if (pl.inLocker()) {
                if (pl.seenEnteringLocker() && m.targetLockerId == pl.activeLockerId()) {
                    if (LockerRuntime* locker = interactables.getLocker(pl.activeLockerId())) {
                        const float distStand = distXZ(m.pos, locker->standPos);
                        const float distBody = distXZ(m.pos, locker->worldPos);
                        if (distStand <= 1.25f || distBody <= 1.55f) {
                            locker->doorOpenAmount = 1.0f;
                            result.playerCaughtByIndex[pi] = true;
                            result.catchingMonsterIdByIndex[pi] = m.id;
                            result.catchingMonsterTypeByIndex[pi] = m.type;
                            result.rippedFromLockerByIndex[pi] = true;
                            applyCoopPostHitBackoff(m, pl.position(), map, closedDoorMask, avoidZones);
                        }
                    }
                }
            } else {
                const float finalDist = distXZ(m.pos, pl.position());
                if (finalDist < MONSTER_KILL_DISTANCE &&
                    Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, pl.position())) {
                    result.playerCaughtByIndex[pi] = true;
                    result.catchingMonsterIdByIndex[pi] = m.id;
                    result.catchingMonsterTypeByIndex[pi] = m.type;
                    result.rippedFromLockerByIndex[pi] = false;
                    // Disperse monster away on ALL modes so it never camps on top of the downed player
                    applyCoopPostHitBackoff(m, pl.position(), map, closedDoorMask, avoidZones);
                }
            }
        }
    }

    // Mirror index 0 into legacy SP fields for backwards compatibility
    result.playerCaught = result.playerCaughtByIndex[0];
    result.catchingMonsterId = result.catchingMonsterIdByIndex[0];
    result.catchingMonsterType = result.catchingMonsterTypeByIndex[0];
    result.rippedFromLocker = result.rippedFromLockerByIndex[0];
    result.nearestMonsterDist = result.nearestMonsterDistByIndex[0];

    return result;
}

int MonsterManager::stunInRadius(const glm::vec3& pos,
                                 float radius,
                                 float durationSec,
                                 const BunkerMap& map,
                                 const std::vector<bool>& closedDoorMask) {
    int hits = 0;
    for (auto& m : monsters_) {
        if (!m.active || distXZ(m.pos, pos) > radius ||
            !Pathfinder::hasLineOfSight(map, closedDoorMask, pos, m.pos)) {
            continue;
        }
        // The Listener is nearly blind: only half the effect.
        const float dur = (m.type == MonsterType::Listener) ? durationSec * 0.5f : durationSec;
        m.stunTimer = std::max(m.stunTimer, dur);
        m.vel = glm::vec3(0.0f);
        m.targetLockerId = -1;
        m.breakingDoorId = -1;
        if (m.type == MonsterType::Mimic) {
            // The blast tears off the disguise.
            m.mimicDisguised = false;
            m.mimicFlashlightOn = false;
            m.mimicRevealProgress = 1.0f;
            m.mimicOutOfSightTimer = 0.0f;
            m.state = MonsterState::Search;
        }
        ++hits;
    }
    return hits;
}

bool MonsterManager::isObservedBy(const Player& player,
                                  const Monster& monster,
                                  const BunkerMap& map,
                                  const std::vector<bool>& closedDoorMask) noexcept {
    if (!player.isAlive() || player.inLocker()) {
        return false;
    }
    const float extraDeg = monster.observed ? WATCHER_HYSTERESIS_DEG : 0.0f;
    const glm::vec3 from = player.position();
    const float dx = monster.pos.x - from.x;
    const float dz = monster.pos.z - from.z;
    const float dist = std::hypot(dx, dz);
    if (dist > WATCHER_OBSERVE_RANGE + (monster.observed ? 1.0f : 0.0f)) {
        return false;
    }
    if (dist < 0.05f) {
        return true;
    }
    const glm::vec3 fwd = player.forwardDirXZ();
    const float cosLimit = std::cos((WATCHER_OBSERVE_HALF_ANGLE_DEG + extraDeg) * DEG_TO_RAD);
    if ((fwd.x * dx + fwd.z * dz) / dist < cosLimit) {
        return false;
    }
    // Staring at the floor or ceiling does not count.
    const float elevation = std::atan2(1.2f - player.eyePosition().y, dist);
    if (std::abs(player.pitch() - elevation) > (55.0f + extraDeg) * DEG_TO_RAD) {
        return false;
    }
    // Body centre or either shoulder visible
    const glm::vec3 side(-dz / dist * 0.30f, 0.0f, dx / dist * 0.30f);
    return Pathfinder::hasLineOfSight(map, closedDoorMask, from, monster.pos) ||
           Pathfinder::hasLineOfSight(map, closedDoorMask, from, monster.pos + side) ||
           Pathfinder::hasLineOfSight(map, closedDoorMask, from, monster.pos - side);
}

void MonsterManager::relocateWatcher(Monster& monster,
                                     const BunkerMap& map,
                                     const std::vector<bool>& closedDoorMask,
                                     const Player* const* players,
                                     int playerCount) {
    float bestScore = -1e9f;
    glm::vec3 best = monster.pos;
    for (const GridCoord wp : map.patrolWaypoints) {
        const glm::vec3 cand = tileToWorld(wp, 0.0f);
        const SectorId candSec = map.getSector(wp);
        float minDist = 1e6f;
        bool visible = false;
        float avoidPenalty = 0.0f;
        for (int p = 0; p < playerCount; ++p) {
            const Player& pl = *players[p];
            if (pl.isDeadSpectator()) {
                continue;
            }
            const float d = distXZ(cand, pl.position());
            minDist = std::min(minDist, d);
            if (pl.isAlive() && !pl.inLocker()) {
                visible = visible || Pathfinder::hasLineOfSight(map, closedDoorMask, pl.position(), cand);
            }
            if (pl.isDowned()) {
                if (d < 20.0f) {
                    avoidPenalty -= 80.0f;
                }
                if (candSec != map.getSector(worldToTile(pl.position()))) {
                    avoidPenalty += 20.0f;
                }
            } else if (isHiddenUnseenInLocker(pl)) {
                if (d < 18.0f) {
                    avoidPenalty -= 70.0f;
                }
                if (candSec != map.getSector(worldToTile(pl.position()))) {
                    avoidPenalty += 15.0f;
                }
            }
        }
        if (monster.hasAvoidPos) {
            const float dAvoid = distXZ(cand, monster.avoidPos);
            if (dAvoid < 18.0f) {
                avoidPenalty -= 70.0f;
            }
            if (candSec != map.getSector(worldToTile(monster.avoidPos))) {
                avoidPenalty += 15.0f;
            }
        }
        // Far away, out of sight, and well clear of downed bodies & unseen lockers.
        const float score = std::min(minDist, 30.0f) - (visible ? 100.0f : 0.0f) + avoidPenalty;
        if (score > bestScore) {
            bestScore = score;
            best = cand;
        }
    }
    monster.pos = best;
    monster.path.clear();
    monster.pathIndex = 0;
    monster.hasPatrolTarget = false;
    monster.state = MonsterState::Patrol;
    monster.stateTimer = WATCHER_DORMANT_SEC;
    monster.targetLockerId = -1;
    monster.breakingDoorId = -1;
    monster.retreatPending = false;
    monster.observedTime = 0.0f;
    monster.campTimer = 0.0f;
}

void MonsterManager::updateWatcher(Monster& m,
                                   float dt,
                                   const BunkerMap& map,
                                   WorldInteractables& interactables,
                                   std::vector<bool>& closedDoorMask,
                                   const Player* const* players,
                                   int playerCount,
                                   const std::vector<AvoidZone>& avoidZones,
                                   NoiseBus& noiseBus,
                                   std::vector<SoundEvent>& soundEvents,
                                   MonsterUpdateResult& result) {
    if (m.disperseTimer > 0.0f) {
        m.disperseTimer = std::max(0.0f, m.disperseTimer - dt);
        if (m.disperseTimer <= 0.0f) {
            m.hasAvoidPos = false;
        }
    }

    if (m.stunTimer > 0.0f) {
        m.stunTimer = std::max(0.0f, m.stunTimer - dt);
        m.vel = glm::vec3(0.0f);
        m.breakingDoorId = -1;
        m.targetLockerId = -1;
        if (m.stunTimer <= 0.0f) {
            m.retreatPending = true;
        }
        return;
    }

    bool observed = false;
    for (int p = 0; p < playerCount; ++p) {
        observed = observed || isObservedBy(*players[p], m, map, closedDoorMask);
    }
    if (observed) {
        m.observed = true;
        m.unobservedTime = 0.0f;
        m.observedTime += dt;
        m.vel = glm::vec3(0.0f);
        if (m.observedTime >= WATCHER_STARE_LIMIT_SEC) {
            m.retreatPending = true;
        }
        return; // totally frozen: no motion, animation, door bashing or catch
    }

    m.unobservedTime += dt;
    if (m.unobservedTime < 0.15f) {
        m.vel = glm::vec3(0.0f);
        return;
    }
    m.observed = false;
    if (m.unobservedTime > 1.0f) {
        m.observedTime = 0.0f;
    }
    if (m.retreatPending) {
        relocateWatcher(m, map, closedDoorMask, players, playerCount);
        return;
    }
    if (m.state == MonsterState::Patrol && m.stateTimer > 0.0f) {
        m.stateTimer -= dt; // dormant after retreating
        m.vel = glm::vec3(0.0f);
        return;
    }

    // Target: compromised locker, else the nearest reachable player it has noticed.
    int target = -1;
    bool lockerTarget = false;
    std::size_t bestPath = 0;
    for (int p = 0; p < playerCount; ++p) {
        const Player& pl = *players[p];
        if (!pl.isAlive()) {
            continue;
        }
        if (pl.inLocker()) {
            if (pl.seenEnteringLocker() && m.targetLockerId == pl.activeLockerId()) {
                target = p;
                lockerTarget = true;
                break;
            }
            continue;
        }
        const float d = distXZ(m.pos, pl.position());
        const bool noticed = d <= WATCHER_HEAR_RADIUS ||
                             (d <= WATCHER_SIGHT_RANGE &&
                              Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, pl.position()));
        if (!noticed) {
            continue;
        }
        const auto path = Pathfinder::findPath(map, closedDoorMask,
                                               clampToWalkableCell(map, m.pos),
                                               clampToWalkableCell(map, pl.position()),
                                               DEFAULT_CLOSED_DOOR_PENALTY);
        if (!path.empty() && (target < 0 || path.size() < bestPath)) {
            target = p;
            bestPath = path.size();
        }
    }

    if (target >= 0) {
        m.disperseTimer = 0.0f;
        m.hasAvoidPos = false;
        m.campTimer = 0.0f;
        const Player& pl = *players[target];
        m.targetPlayerIndex = target;
        m.lastKnownPlayerPos = pl.position();
        if (lockerTarget) {
            if (const LockerRuntime* locker = interactables.getLocker(m.targetLockerId)) {
                m.lastKnownPlayerPos = locker->standPos;
            }
        }
        if (m.state != MonsterState::BreakDoor) {
            m.state = MonsterState::Chase;
        }
    } else {
        for (const auto& evt : noiseBus.events()) {
            if (m.disperseTimer > 0.0f && m.hasAvoidPos &&
                !isLoudSoundForDisperseBreak(evt, m.avoidPos)) {
                continue;
            }
            if (m.canHearNoise(evt, nullptr, balance_)) {
                m.disperseTimer = 0.0f;
                m.hasAvoidPos = false;
                m.lastKnownPlayerPos = evt.pos;
                m.state = MonsterState::Search;
                m.repathTimer = 0.0f;
            }
        }

        // Anti-camping for Watcher near downed bodies & occupied unseen lockers
        const AvoidZone* nearZone = nullptr;
        for (const auto& zone : avoidZones) {
            if (zone.isDowned && distXZ(m.pos, zone.pos) <= 8.5f) {
                nearZone = &zone;
                break;
            }
        }
        if (nearZone == nullptr) {
            for (const auto& zone : avoidZones) {
                if (!zone.isDowned && distXZ(m.pos, zone.pos) <= 7.5f) {
                    nearZone = &zone;
                    break;
                }
            }
        }

        if (nearZone != nullptr) {
            const bool searchingDowned =
                nearZone->isDowned &&
                m.state == MonsterState::Search &&
                distXZ(m.lastKnownPlayerPos, nearZone->pos) <= 8.5f;
            m.campTimer += dt;
            const float campLimit = nearZone->isDowned ? 1.8f : unseenLockerCampLimitSec();
            if (searchingDowned || m.campTimer >= campLimit) {
                m.avoidPos = nearZone->pos;
                m.hasAvoidPos = true;
                m.disperseTimer = nearZone->isDowned ? 10.0f : unseenLockerDisperseSec();
                m.campTimer = 0.0f;
                relocateWatcher(m, map, closedDoorMask, players, playerCount);
                return;
            }
        } else {
            m.campTimer = std::max(0.0f, m.campTimer - dt * 1.5f);
        }
    }

    m.repathTimer = std::max(0.0f, m.repathTimer - dt);

    if (m.state == MonsterState::BreakDoor) {
        const DoorRuntime* door = interactables.getDoor(m.breakingDoorId);
        if (door == nullptr || door->state == DoorState::Open) {
            m.breakingDoorId = -1;
            m.state = m.preBreakState;
        } else {
            m.vel = glm::vec3(0.0f);
            if (interactables.applyMonsterDoorBash(
                    m.breakingDoorId, dt, noiseBus, soundEvents, balance_.doorForceDuration)) {
                m.breakingDoorId = -1;
                m.state = m.preBreakState;
                closedDoorMask = interactables.buildClosedDoorMask();
            }
        }
    } else {
        float speed = balance_.sprintSpeed * ((balance_.mode == ChallengeMode::Nightmare) ? 0.93f : 0.74f);
        if (m.state == MonsterState::Patrol) {
            speed = 2.2f * balance_.patrolSpeedScale;
            if (!m.hasPatrolTarget) {
                glm::vec3 biasPos{0.0f};
                const glm::vec3* biasPtr = nullptr;
                float bestBiasDist = 1e9f;
                for (int p = 0; p < playerCount; ++p) {
                    const Player& pl = *players[p];
                    if (pl.isAlive() && !isHiddenUnseenInLocker(pl)) {
                        const float d = distXZ(m.pos, pl.position());
                        if (d < bestBiasDist) {
                            bestBiasDist = d;
                            biasPos = pl.position();
                            biasPtr = &biasPos;
                        }
                    }
                }
                m.targetPos = tileToWorld(pickNextPatrolWaypoint(m, map, biasPtr, avoidZones), 0.0f);
                m.hasPatrolTarget = true;
                m.repathTimer = 0.0f;
            }
        } else {
            m.targetPos = m.lastKnownPlayerPos;
            m.hasPatrolTarget = false;
        }

        if (target >= 0 && Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, m.targetPos) &&
            distXZ(m.pos, m.targetPos) < TILE_SIZE) {
            m.path.clear();
            m.pathIndex = 0;
        } else if (m.repathTimer <= 0.0f || m.path.empty()) {
            computePathTo(m, map, closedDoorMask, m.targetPos, DEFAULT_CLOSED_DOOR_PENALTY);
            m.repathTimer = 0.40f;
        }

        int blockedDoorId = -1;
        const bool arrived = moveAlongPathOrDirect(
            m, speed, dt, map, interactables, closedDoorMask, true, blockedDoorId);
        if (blockedDoorId >= 0) {
            m.preBreakState = m.state;
            m.breakingDoorId = blockedDoorId;
            m.state = MonsterState::BreakDoor;
        } else if (target < 0 && (arrived || distXZ(m.pos, m.targetPos) < 0.85f)) {
            bool relocated = false;
            for (const auto& zone : avoidZones) {
                const float r = zone.isDowned ? 10.0f : 9.0f;
                if (distXZ(m.pos, zone.pos) <= r || distXZ(m.targetPos, zone.pos) <= r) {
                    m.avoidPos = zone.pos;
                    m.hasAvoidPos = true;
                    m.disperseTimer = zone.isDowned ? 10.0f : unseenLockerDisperseSec();
                    relocateWatcher(m, map, closedDoorMask, players, playerCount);
                    relocated = true;
                    break;
                }
            }
            if (!relocated) {
                m.state = MonsterState::Patrol;
                m.hasPatrolTarget = false;
                m.path.clear();
            }
        }
    }

    const float moved = std::hypot(m.vel.x, m.vel.z);
    if (moved > 0.35f) {
        m.animPhase += moved * dt * 1.55f;
        m.stepTimer += moved * dt;
        if (m.stepTimer >= 1.7f) {
            m.stepTimer -= 1.7f;
            soundEvents.push_back(makeSound3D(
                SoundId::StoneScrape, m.pos + glm::vec3(0.0f, 0.4f, 0.0f), 0.45f, 1.0f, 2.5f, 20.0f));
        }
    }

    for (int p = 0; p < playerCount; ++p) {
        const std::size_t pi = static_cast<std::size_t>(p);
        const Player& pl = *players[p];
        if (!pl.isAlive()) {
            continue;
        }
        if (m.state == MonsterState::Chase || m.state == MonsterState::BreakDoor) {
            if (p == target) {
                result.anyChasing = true;
                result.anyChasingByIndex[pi] = true;
            }
        }
        if (result.playerCaughtByIndex[pi] || pl.hitGraceTimer() > 0.0f || pl.reviveGraceTimer() > 0.0f) {
            continue;
        }
        bool caught = false;
        if (pl.inLocker()) {
            if (pl.seenEnteringLocker() && m.targetLockerId == pl.activeLockerId()) {
                if (LockerRuntime* locker = interactables.getLocker(pl.activeLockerId())) {
                    if (distXZ(m.pos, locker->standPos) <= 1.25f || distXZ(m.pos, locker->worldPos) <= 1.55f) {
                        locker->doorOpenAmount = 1.0f;
                        caught = true;
                    }
                }
            }
        } else {
            caught = distXZ(m.pos, pl.position()) < MONSTER_KILL_DISTANCE &&
                     Pathfinder::hasLineOfSight(map, closedDoorMask, m.pos, pl.position());
        }
        if (caught) {
            result.playerCaughtByIndex[pi] = true;
            result.catchingMonsterIdByIndex[pi] = m.id;
            result.catchingMonsterTypeByIndex[pi] = m.type;
            result.rippedFromLockerByIndex[pi] = pl.inLocker();
            m.avoidPos = pl.position();
            m.hasAvoidPos = true;
            m.disperseTimer = downedDisperseSec();
            m.campTimer = 0.0f;
            m.retreatPending = true; // stalks off & relocates well away from downed body
        }
    }
}

} // namespace horror

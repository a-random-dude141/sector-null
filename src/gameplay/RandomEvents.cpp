#include "gameplay/RandomEvents.hpp"

#include <algorithm>

namespace horror {

std::string randomEventBanner(RandomEventType type, SectorId sector) {
    const std::string where = sectorLabel(sector);
    switch (type) {
        case RandomEventType::None:        break;
        case RandomEventType::Blackout:    return "WARNUNG: STROMAUSFALL IN " + where;
        case RandomEventType::Alarm:       return "WARNUNG: SIRENENALARM IN " + where;
        case RandomEventType::JammedDoors: return "WARNUNG: TÜREN BLOCKIERT IN " + where;
    }
    return {};
}

void RandomEventDirector::reset(uint64_t seed, ChallengeMode challengeMode) {
    rng_.reseed(seed ^ 0xE7E275D12EC70241ULL);
    state_ = RandomEventState{};
    pulseTimer_ = 0.0f;
    intervalScale_ = (challengeMode == ChallengeMode::Easy) ? 1.35f
                     : (challengeMode == ChallengeMode::Nightmare) ? 0.75f
                                                                   : 1.0f;
    countdown_ = std::max(RANDOM_EVENT_MIN_FIRST_SEC, rng_.rangeFloat(90.0f, 130.0f) * intervalScale_);
    enabled_ = true;
}

void RandomEventDirector::clear() {
    state_ = RandomEventState{};
    countdown_ = 0.0f;
    pulseTimer_ = 0.0f;
    enabled_ = false;
}

float RandomEventDirector::nextInterval() {
    return rng_.rangeFloat(70.0f, 130.0f) * intervalScale_;
}

bool RandomEventDirector::trigger(RandomEventType type,
                                  SectorId sector,
                                  const BunkerMap& map,
                                  WorldInteractables& interactables,
                                  const std::vector<glm::vec3>& playerPositions) {
    RandomEventState next;
    next.type = type;
    next.sector = sector;

    switch (type) {
        case RandomEventType::None:
            return false;

        case RandomEventType::Blackout:
            next.remaining = BLACKOUT_DURATION_SEC;
            break;

        case RandomEventType::Alarm: {
            std::vector<GridCoord> cells;
            for (int gz = 1; gz < map.height - 1; ++gz) {
                for (int gx = 1; gx < map.width - 1; ++gx) {
                    if (map.isWalkable(gx, gz) && map.findDoorAt(gx, gz) < 0 &&
                        map.getSector(gx, gz) == sector) {
                        cells.push_back(GridCoord{gx, gz});
                    }
                }
            }
            if (cells.empty()) {
                return false;
            }
            next.pos = tileToWorld(rng_.pick(cells), 2.2f);
            next.remaining = ALARM_DURATION_SEC;
            break;
        }

        case RandomEventType::JammedDoors: {
            std::vector<int> candidates;
            for (const DoorRuntime& door : interactables.doors()) {
                if (door.isVaultDoor || door.sector != sector || door.state != DoorState::Closed) {
                    continue;
                }
                const bool nearPlayer = std::any_of(
                    playerPositions.begin(), playerPositions.end(), [&](const glm::vec3& p) {
                        return distXZ(p, door.worldPos) < DOOR_JAM_PLAYER_CLEARANCE;
                    });
                if (!nearPlayer) {
                    candidates.push_back(door.id);
                }
            }
            if (candidates.empty()) {
                return false;
            }
            rng_.shuffle(candidates);
            const std::size_t count = std::min<std::size_t>(candidates.size(), DOOR_JAM_MAX_DOORS);
            for (std::size_t i = 0; i < count; ++i) {
                if (DoorRuntime* door = interactables.getDoor(candidates[i])) {
                    door->jamTimer = DOOR_JAM_DURATION_SEC;
                }
            }
            next.remaining = DOOR_JAM_DURATION_SEC;
            break;
        }
    }

    state_ = next;
    pulseTimer_ = 0.0f;
    return true;
}

RandomEventType RandomEventDirector::update(float dt,
                                            const BunkerMap& map,
                                            WorldInteractables& interactables,
                                            const std::vector<glm::vec3>& playerPositions,
                                            NoiseBus& noiseBus,
                                            std::vector<SoundEvent>& soundEvents) {
    if (!enabled_ || dt <= 0.0f) {
        return RandomEventType::None;
    }

    if (state_.type != RandomEventType::None) {
        if (state_.type == RandomEventType::Alarm) {
            pulseTimer_ -= dt;
            if (pulseTimer_ <= 0.0f) {
                pulseTimer_ += ALARM_PULSE_SEC;
                noiseBus.emit(state_.pos, NoiseType::AlarmSiren);
                soundEvents.push_back(makeSound3D(SoundId::ExitAlarm, state_.pos, 0.90f, 1.30f, 4.0f, 40.0f));
            }
        }
        state_.remaining -= dt;
        if (state_.remaining <= 0.0f) {
            state_ = RandomEventState{};
            countdown_ = nextInterval();
        }
        return RandomEventType::None;
    }

    countdown_ -= dt;
    if (countdown_ > 0.0f) {
        return RandomEventType::None;
    }

    const int firstType = rng_.rangeInt(1, 3);
    const int firstSector = rng_.rangeInt(0, 3);
    // Fall through other types / sectors if the first pick cannot be staged.
    for (int t = 0; t < 3; ++t) {
        const auto type = static_cast<RandomEventType>(1 + (firstType - 1 + t) % 3);
        for (int s = 0; s < 4; ++s) {
            const auto sector = static_cast<SectorId>((firstSector + s) % 4);
            if (trigger(type, sector, map, interactables, playerPositions)) {
                return type;
            }
        }
    }
    countdown_ = nextInterval();
    return RandomEventType::None;
}

} // namespace horror

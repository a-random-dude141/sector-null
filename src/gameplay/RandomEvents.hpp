#pragma once

#include "core/Math.hpp"
#include "core/Types.hpp"
#include "gameplay/Interactables.hpp"
#include "gameplay/NoiseBus.hpp"
#include "world/BunkerMap.hpp"

#include <glm/vec3.hpp>
#include <string>
#include <vector>

namespace horror {

enum class RandomEventType : uint8_t {
    None = 0,
    Blackout,
    Alarm,
    JammedDoors
};

inline constexpr float RANDOM_EVENT_MIN_FIRST_SEC = 75.0f;
inline constexpr float BLACKOUT_DURATION_SEC = 25.0f;
inline constexpr float ALARM_DURATION_SEC = 12.0f;
inline constexpr float ALARM_PULSE_SEC = 1.2f;
inline constexpr float DOOR_JAM_DURATION_SEC = 20.0f;
inline constexpr float DOOR_JAM_PLAYER_CLEARANCE = 4.0f;
inline constexpr int DOOR_JAM_MAX_DOORS = 4;

struct RandomEventState {
    RandomEventType type = RandomEventType::None;
    SectorId sector = SectorId::SectorA;
    float remaining = 0.0f;
    glm::vec3 pos{0.0f}; // siren position (Alarm)
};

std::string randomEventBanner(RandomEventType type, SectorId sector);

// Seeded director for rare bunker-wide disturbances. One event at a time, no wall clock.
class RandomEventDirector {
public:
    void reset(uint64_t seed, ChallengeMode challengeMode);
    void clear(); // disables the director until the next reset()

    // Authoritative tick. Returns the type of the event that started during this call.
    RandomEventType update(float dt,
                           const BunkerMap& map,
                           WorldInteractables& interactables,
                           const std::vector<glm::vec3>& playerPositions,
                           NoiseBus& noiseBus,
                           std::vector<SoundEvent>& soundEvents);

    // Forces an event right now (tests / scripted use). Returns false if it cannot be staged.
    bool trigger(RandomEventType type,
                 SectorId sector,
                 const BunkerMap& map,
                 WorldInteractables& interactables,
                 const std::vector<glm::vec3>& playerPositions);

    // Client side: mirror the server state.
    void setReplicated(const RandomEventState& state) noexcept { state_ = state; }

    const RandomEventState& state() const noexcept { return state_; }
    float timeUntilNext() const noexcept { return countdown_; }

private:
    float nextInterval();

    Rng rng_{0};
    RandomEventState state_{};
    float countdown_ = 0.0f;
    float pulseTimer_ = 0.0f;
    float intervalScale_ = 1.0f;
    bool enabled_ = false;
};

} // namespace horror

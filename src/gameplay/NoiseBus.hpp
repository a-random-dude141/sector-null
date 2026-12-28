#pragma once

#include "audio/SoundSynth.hpp"
#include "core/Types.hpp"

#include <glm/vec3.hpp>
#include <vector>

namespace horror {

struct SoundEvent {
    SoundId id = SoundId::UiClick;
    glm::vec3 pos{0.0f};
    bool is3D = false;
    float gain = 1.0f;
    float pitch = 1.0f;
    float refDist = 2.5f;
    float maxDist = 28.0f;
};

inline SoundEvent makeSound2D(SoundId id, float gain = 1.0f, float pitch = 1.0f) noexcept {
    return SoundEvent{id, glm::vec3(0.0f), false, gain, pitch, 2.5f, 28.0f};
}

inline SoundEvent makeSound3D(SoundId id,
                              const glm::vec3& pos,
                              float gain = 1.0f,
                              float pitch = 1.0f,
                              float refDist = 2.5f,
                              float maxDist = 28.0f) noexcept {
    return SoundEvent{id, pos, true, gain, pitch, refDist, maxDist};
}

struct NoiseEvent {
    glm::vec3 pos{0.0f};
    float radius = 0.0f;
    float loudness = 0.0f;
    NoiseType type = NoiseType::WalkStep;
};

class NoiseBus {
public:
    static constexpr float defaultRadius(NoiseType type) noexcept {
        switch (type) {
            case NoiseType::CrouchStep:        return 2.0f;
            case NoiseType::WalkStep:          return 7.5f;
            case NoiseType::SprintStep:        return 18.0f;
            case NoiseType::DoorOpen:          return 14.0f;
            case NoiseType::DoorSlam:          return 22.0f;
            case NoiseType::GlowstickDrop:     return 4.5f;
            case NoiseType::CorePickup:        return 24.0f;
            case NoiseType::LockerUse:         return 7.0f;
            case NoiseType::VoiceLoud:         return 19.0f;
            case NoiseType::WalkieTalkie:      return 14.0f;
            case NoiseType::RadioPing:         return 11.0f;
            case NoiseType::SoloOverrideAlarm: return 28.0f;
            case NoiseType::DecoyBeep:         return 26.0f;
            case NoiseType::FlashbangBang:     return 30.0f;
            case NoiseType::AlarmSiren:        return 28.0f;
        }
        return 7.5f;
    }

    static constexpr float defaultLoudness(NoiseType type) noexcept {
        switch (type) {
            case NoiseType::CrouchStep:        return 0.12f;
            case NoiseType::WalkStep:          return 0.42f;
            case NoiseType::SprintStep:        return 0.85f;
            case NoiseType::DoorOpen:          return 0.68f;
            case NoiseType::DoorSlam:          return 0.95f;
            case NoiseType::GlowstickDrop:     return 0.28f;
            case NoiseType::CorePickup:        return 1.00f;
            case NoiseType::LockerUse:         return 0.38f;
            case NoiseType::VoiceLoud:         return 0.88f;
            case NoiseType::WalkieTalkie:      return 0.65f;
            case NoiseType::RadioPing:         return 0.55f;
            case NoiseType::SoloOverrideAlarm: return 1.00f;
            case NoiseType::DecoyBeep:         return 0.95f;
            case NoiseType::FlashbangBang:     return 1.00f;
            case NoiseType::AlarmSiren:        return 0.95f;
        }
        return 0.42f;
    }

    void emit(const glm::vec3& pos, NoiseType type);
    void emit(const glm::vec3& pos, NoiseType type, float radiusScale, float loudnessScale = 1.0f);
    void emitCustom(const NoiseEvent& evt);

    const std::vector<NoiseEvent>& events() const noexcept { return events_; }
    bool empty() const noexcept { return events_.empty(); }
    void clear() noexcept { events_.clear(); }

private:
    std::vector<NoiseEvent> events_;
};

} // namespace horror

#include "gameplay/NoiseBus.hpp"

#include "core/Math.hpp"

#include <algorithm>

namespace horror {

void NoiseBus::emit(const glm::vec3& pos, NoiseType type) {
    events_.push_back(NoiseEvent{
        pos,
        defaultRadius(type),
        defaultLoudness(type),
        type
    });
}

void NoiseBus::emit(const glm::vec3& pos, NoiseType type, float radiusScale, float loudnessScale) {
    const float radius = std::max(0.0f, defaultRadius(type) * radiusScale);
    const float loudness = clamp(defaultLoudness(type) * loudnessScale, 0.0f, 1.0f);
    events_.push_back(NoiseEvent{pos, radius, loudness, type});
}

void NoiseBus::emitCustom(const NoiseEvent& evt) {
    events_.push_back(evt);
}

} // namespace horror

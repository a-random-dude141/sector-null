#pragma once

#include "audio/SoundSynth.hpp"

#include <glm/vec3.hpp>

#include <memory>
#include <string>

namespace horror {

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;
    AudioEngine(AudioEngine&&) noexcept;
    AudioEngine& operator=(AudioEngine&&) noexcept;

    bool init(const std::string& overrideDir = "assets/audio");
    void shutdown();

    bool isAvailable() const;
    bool isReverbAvailable() const;
    unsigned int reverbAuxSlot() const;

    void setMasterVolume(float vol);
    float masterVolume() const;

    void updateListener(const glm::vec3& pos, const glm::vec3& forward, const glm::vec3& up);

    void play2D(SoundId id, float gain = 1.0f, float pitch = 1.0f);
    void play3D(SoundId id,
                const glm::vec3& pos,
                float gain = 1.0f,
                float pitch = 1.0f,
                float refDist = 2.5f,
                float maxDist = 28.0f,
                bool applyReverb = true);

    int createLoop(SoundId id,
                   bool is3D,
                   bool applyReverb = true,
                   float refDist = 2.5f,
                   float maxDist = 28.0f);
    void updateLoop(int handle,
                    bool playing,
                    const glm::vec3& pos,
                    float gain,
                    float pitch = 1.0f);
    void destroyLoop(int handle);

    void stopAllLoops();
    void destroyAllLoops();
    void stopAllOneShots();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace horror

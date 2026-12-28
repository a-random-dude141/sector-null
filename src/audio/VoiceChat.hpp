#pragma once

#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace horror {

struct EncodedVoiceFrame {
    std::vector<uint8_t> opusData;
    float rmsLevel = 0.0f;
    bool isWalkieTalkie = false;
    bool clipCandidate = false;
};

class VoiceChat {
public:
    VoiceChat();
    ~VoiceChat();

    VoiceChat(const VoiceChat&) = delete;
    VoiceChat& operator=(const VoiceChat&) = delete;
    VoiceChat(VoiceChat&&) noexcept;
    VoiceChat& operator=(VoiceChat&&) noexcept;

    bool init(unsigned int reverbAuxSlot = 0);
    void shutdown();

    bool isMicAvailable() const;
    bool isPlaybackAvailable() const;

    void setVoiceVolume(float vol);
    float voiceVolume() const;
    void setMicMuted(bool muted);
    bool isMicMuted() const;

    float currentMicLevel() const;
    float localSpeechLoudness() const;
    bool isTransmitting() const;
    bool isPartnerTalking() const;
    bool isPartnerOnWalkieTalkie() const;

    int storedMimicClipCount() const;
    void clearMimicClips();

    std::vector<EncodedVoiceFrame> captureAndEncode(float dt,
                                                    float micThreshold,
                                                    bool walkieTalkieHeld,
                                                    bool forceSilent = false);

    void receivePartnerVoice(const uint8_t* opusData,
                             std::size_t len,
                             bool isWalkieTalkie,
                             float rmsLevel);

    void updateSpatial(float dt,
                       const glm::vec3& partnerHeadPos,
                       const glm::vec3& mimicPos,
                       bool mimicSpeaking);

    bool triggerMimicVoiceReplay(const glm::vec3& mimicPos, uint32_t clipSeed);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace horror

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

struct OpusEncoder;
struct OpusDecoder;

namespace horror {

inline constexpr int VOICE_SAMPLE_RATE = 24000;
inline constexpr std::size_t VOICE_FRAME_SAMPLES = 480;
inline constexpr std::size_t VOICE_MAX_PACKET_BYTES = 256;
inline constexpr int VOICE_BITRATE = 24000;

class VoiceCodec {
public:
    VoiceCodec() = default;
    ~VoiceCodec();

    VoiceCodec(const VoiceCodec&) = delete;
    VoiceCodec& operator=(const VoiceCodec&) = delete;
    VoiceCodec(VoiceCodec&& other) noexcept;
    VoiceCodec& operator=(VoiceCodec&& other) noexcept;

    bool init();
    void shutdown();
    bool isInitialized() const;

    bool encode(const int16_t* pcm480, std::vector<uint8_t>& outPacket);
    bool decode(const uint8_t* data, std::size_t len, std::array<int16_t, VOICE_FRAME_SAMPLES>& outPcm);
    bool decodePacketLoss(std::array<int16_t, VOICE_FRAME_SAMPLES>& outPcm);

private:
    OpusEncoder* encoder_ = nullptr;
    OpusDecoder* decoder_ = nullptr;
};

struct WalkieTalkieFilterState {
    float hpPrevIn = 0.0f;
    float hpPrevOut = 0.0f;
    float lpState = 0.0f;
};

struct VoiceAgcState {
    float currentGain = 1.5f;
};

// Returns normalized RMS loudness in [0.0f, 1.0f].
float computeRmsNormalized(const int16_t* samples, std::size_t count);

// Smooth automatic gain control + transparent soft-knee limiter for voice frames.
// Lifts quiet microphones toward targetRms (up to maxAutoGain) while keeping loud
// peaks clean and preventing silence/noise-floor pumping. Returns post-AGC RMS.
float applyVoiceAgcAndGain(int16_t* samples,
                           std::size_t count,
                           VoiceAgcState& state,
                           float userGain = 1.0f,
                           float targetRms = 0.22f,
                           float maxAutoGain = 10.0f,
                           float speechGateRms = 0.006f);

// Pure-CPU Walkie-Talkie DSP (1st-order 350..3000 Hz bandpass + soft overdrive + analog radio hiss).
void applyWalkieTalkieDsp(int16_t* samples, std::size_t count, uint32_t& rngState);

// Stateful streaming variant preserving filter continuity across consecutive 20 ms chunks.
void applyWalkieTalkieDspStreaming(int16_t* samples,
                                   std::size_t count,
                                   uint32_t& rngState,
                                   WalkieTalkieFilterState& state);

// Corrupts a clean partner voice clip into an uncanny Mimic UNIT-09 bait replay:
// subtle VHS pitch-wobble resampling, light ~38 Hz ring modulation, and a short VHS static crackle tail.
std::vector<int16_t> buildMimicCorruptedClip(const std::vector<int16_t>& cleanPcm, uint32_t seed);

} // namespace horror

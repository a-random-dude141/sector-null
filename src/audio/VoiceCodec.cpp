#include "audio/VoiceCodec.hpp"

#include <opus/opus.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace horror {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kSampleRateF = static_cast<float>(VOICE_SAMPLE_RATE);

uint32_t xorshift32(uint32_t& state) {
    if (state == 0u) {
        state = 0x9E3779B9u;
    }
    uint32_t x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
}

float nextUnit(uint32_t& state) {
    const uint32_t bits = xorshift32(state) >> 8;
    return static_cast<float>(bits) / static_cast<float>(1u << 24);
}

float nextSigned(uint32_t& state) {
    return nextUnit(state) * 2.0f - 1.0f;
}

int16_t floatToInt16(float x) {
    if (!std::isfinite(x)) {
        return 0;
    }
    const float clamped = std::clamp(x, -1.0f, 1.0f);
    const long val = std::lround(clamped * 32767.0f);
    return static_cast<int16_t>(std::clamp<long>(val, -32767L, 32767L));
}

} // namespace

VoiceCodec::~VoiceCodec() {
    shutdown();
}

VoiceCodec::VoiceCodec(VoiceCodec&& other) noexcept
    : encoder_(other.encoder_), decoder_(other.decoder_) {
    other.encoder_ = nullptr;
    other.decoder_ = nullptr;
}

VoiceCodec& VoiceCodec::operator=(VoiceCodec&& other) noexcept {
    if (this != &other) {
        shutdown();
        encoder_ = other.encoder_;
        decoder_ = other.decoder_;
        other.encoder_ = nullptr;
        other.decoder_ = nullptr;
    }
    return *this;
}

bool VoiceCodec::init() {
    shutdown();

    int encErr = OPUS_OK;
    encoder_ = opus_encoder_create(VOICE_SAMPLE_RATE, 1, OPUS_APPLICATION_VOIP, &encErr);
    if (encErr != OPUS_OK || encoder_ == nullptr) {
        shutdown();
        return false;
    }

    opus_encoder_ctl(encoder_, OPUS_SET_BITRATE(VOICE_BITRATE));
    opus_encoder_ctl(encoder_, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_encoder_ctl(encoder_, OPUS_SET_COMPLEXITY(5));
    opus_encoder_ctl(encoder_, OPUS_SET_INBAND_FEC(1));
    opus_encoder_ctl(encoder_, OPUS_SET_PACKET_LOSS_PERC(5));
    opus_encoder_ctl(encoder_, OPUS_SET_DTX(0));

    int decErr = OPUS_OK;
    decoder_ = opus_decoder_create(VOICE_SAMPLE_RATE, 1, &decErr);
    if (decErr != OPUS_OK || decoder_ == nullptr) {
        shutdown();
        return false;
    }

    return true;
}

void VoiceCodec::shutdown() {
    if (encoder_ != nullptr) {
        opus_encoder_destroy(encoder_);
        encoder_ = nullptr;
    }
    if (decoder_ != nullptr) {
        opus_decoder_destroy(decoder_);
        decoder_ = nullptr;
    }
}

bool VoiceCodec::isInitialized() const {
    return encoder_ != nullptr && decoder_ != nullptr;
}

bool VoiceCodec::encode(const int16_t* pcm480, std::vector<uint8_t>& outPacket) {
    outPacket.clear();
    if (encoder_ == nullptr || pcm480 == nullptr) {
        return false;
    }

    outPacket.resize(VOICE_MAX_PACKET_BYTES);
    const opus_int32 encodedBytes = opus_encode(
        encoder_,
        pcm480,
        static_cast<int>(VOICE_FRAME_SAMPLES),
        outPacket.data(),
        static_cast<opus_int32>(VOICE_MAX_PACKET_BYTES));

    if (encodedBytes <= 0) {
        outPacket.clear();
        return false;
    }

    outPacket.resize(static_cast<std::size_t>(encodedBytes));
    return true;
}

bool VoiceCodec::decode(const uint8_t* data,
                        std::size_t len,
                        std::array<int16_t, VOICE_FRAME_SAMPLES>& outPcm) {
    if (decoder_ == nullptr || data == nullptr || len == 0 || len > VOICE_MAX_PACKET_BYTES) {
        outPcm.fill(0);
        return false;
    }

    const int decodedSamples = opus_decode(
        decoder_,
        data,
        static_cast<opus_int32>(len),
        outPcm.data(),
        static_cast<int>(VOICE_FRAME_SAMPLES),
        0);

    if (decodedSamples <= 0) {
        outPcm.fill(0);
        return false;
    }

    if (static_cast<std::size_t>(decodedSamples) < VOICE_FRAME_SAMPLES) {
        std::fill(outPcm.begin() + decodedSamples, outPcm.end(), static_cast<int16_t>(0));
    }
    return true;
}

bool VoiceCodec::decodePacketLoss(std::array<int16_t, VOICE_FRAME_SAMPLES>& outPcm) {
    if (decoder_ == nullptr) {
        outPcm.fill(0);
        return false;
    }

    const int decodedSamples = opus_decode(
        decoder_,
        nullptr,
        0,
        outPcm.data(),
        static_cast<int>(VOICE_FRAME_SAMPLES),
        0);

    if (decodedSamples <= 0) {
        outPcm.fill(0);
        return false;
    }

    if (static_cast<std::size_t>(decodedSamples) < VOICE_FRAME_SAMPLES) {
        std::fill(outPcm.begin() + decodedSamples, outPcm.end(), static_cast<int16_t>(0));
    }
    return true;
}

float computeRmsNormalized(const int16_t* samples, std::size_t count) {
    if (samples == nullptr || count == 0) {
        return 0.0f;
    }
    double sumSq = 0.0;
    constexpr double kInvScale = 1.0 / 32768.0;
    for (std::size_t i = 0; i < count; ++i) {
        const double v = static_cast<double>(samples[i]) * kInvScale;
        sumSq += v * v;
    }
    const double rms = std::sqrt(sumSq / static_cast<double>(count));
    if (!std::isfinite(rms)) {
        return 0.0f;
    }
    return std::clamp(static_cast<float>(rms), 0.0f, 1.0f);
}

float applyVoiceAgcAndGain(int16_t* samples,
                           std::size_t count,
                           VoiceAgcState& state,
                           float userGain,
                           float targetRms,
                           float maxAutoGain,
                           float speechGateRms) {
    if (samples == nullptr || count == 0) {
        return 0.0f;
    }

    const float safeUserGain = std::isfinite(userGain) ? std::clamp(userGain, 0.0f, 4.0f) : 1.0f;
    const float safeTarget = std::isfinite(targetRms) ? std::clamp(targetRms, 0.05f, 0.45f) : 0.22f;
    const float safeMaxAuto = std::isfinite(maxAutoGain) ? std::clamp(maxAutoGain, 1.0f, 16.0f) : 10.0f;
    const float safeGate = std::isfinite(speechGateRms) ? std::clamp(speechGateRms, 0.001f, 0.05f) : 0.006f;

    if (!std::isfinite(state.currentGain) || state.currentGain <= 0.0f) {
        state.currentGain = 1.5f;
    }

    const float prevGain = state.currentGain;
    const float rms = computeRmsNormalized(samples, count);

    if (rms >= safeGate) {
        const float desiredGain = std::clamp(safeTarget / std::max(rms, 0.003f), 0.65f, safeMaxAuto);
        // Fast attack on loud bursts, smooth release when lifting quiet microphones.
        const float alpha = (desiredGain < state.currentGain) ? 0.45f : 0.18f;
        state.currentGain = state.currentGain + alpha * (desiredGain - state.currentGain);
    } else {
        // Gently relax toward neutral gain on silence so room hiss is never amplified.
        state.currentGain = state.currentGain + 0.03f * (1.5f - state.currentGain);
    }

    const float nextGain = state.currentGain;
    constexpr float kInvNorm = 1.0f / 32768.0f;
    constexpr float kKnee = 0.78f;
    constexpr float kHeadroom = 0.20f; // Soft ceiling at 0.98

    const float invCount = 1.0f / static_cast<float>(count);
    for (std::size_t i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) * invCount;
        const float frameGain = (prevGain + (nextGain - prevGain) * t) * safeUserGain;
        const float x = static_cast<float>(samples[i]) * kInvNorm * frameGain;

        float out = x;
        const float ax = std::abs(x);
        if (ax > kKnee) {
            const float limited = kKnee + kHeadroom * std::tanh((ax - kKnee) / kHeadroom);
            out = (x >= 0.0f) ? limited : -limited;
        }
        samples[i] = floatToInt16(out);
    }

    return computeRmsNormalized(samples, count);
}

void applyWalkieTalkieDspStreaming(int16_t* samples,
                                   std::size_t count,
                                   uint32_t& rngState,
                                   WalkieTalkieFilterState& state) {
    if (samples == nullptr || count == 0) {
        return;
    }

    constexpr float kDt = 1.0f / kSampleRateF;
    constexpr float kRcHp = 1.0f / (kTwoPi * 350.0f);
    constexpr float kAlphaHp = kRcHp / (kRcHp + kDt);
    constexpr float kRcLp = 1.0f / (kTwoPi * 3000.0f);
    constexpr float kAlphaLp = kDt / (kRcLp + kDt);
    constexpr float kInvNorm = 1.0f / 32768.0f;

    float hpPrevIn = std::isfinite(state.hpPrevIn) ? state.hpPrevIn : 0.0f;
    float hpPrevOut = std::isfinite(state.hpPrevOut) ? state.hpPrevOut : 0.0f;
    float lpState = std::isfinite(state.lpState) ? state.lpState : 0.0f;

    for (std::size_t i = 0; i < count; ++i) {
        const float x = static_cast<float>(samples[i]) * kInvNorm;

        // 1st-order high-pass (~350 Hz) + low-pass (~3000 Hz) analog handheld bandpass
        const float hp = kAlphaHp * (hpPrevOut + x - hpPrevIn);
        hpPrevIn = x;
        hpPrevOut = hp;

        lpState += kAlphaLp * (hp - lpState);

        // Mild soft-clipping overdrive for punchy handheld radio grit
        const float driven = std::tanh(lpState * 2.5f) * 0.85f;

        // Subtle analog carrier hiss + occasional micro-crackle
        const float hiss = nextSigned(rngState) * 0.017f;
        const float crackle = (nextUnit(rngState) > 0.996f) ? (nextSigned(rngState) * 0.065f) : 0.0f;

        const float out = std::tanh((driven + hiss + crackle) * 1.15f) * 0.92f;
        samples[i] = floatToInt16(out);
    }

    state.hpPrevIn = hpPrevIn;
    state.hpPrevOut = hpPrevOut;
    state.lpState = lpState;
}

void applyWalkieTalkieDsp(int16_t* samples, std::size_t count, uint32_t& rngState) {
    WalkieTalkieFilterState state{};
    applyWalkieTalkieDspStreaming(samples, count, rngState, state);
}

std::vector<int16_t> buildMimicCorruptedClip(const std::vector<int16_t>& cleanPcm, uint32_t seed) {
    if (cleanPcm.empty()) {
        return {};
    }

    uint32_t rng = seed ^ 0xA511E9B3u;
    if (rng == 0u) {
        rng = 0x3131C009u;
    }

    // Seed-derived subtle uncanny variation (still unmistakably the partner's voice).
    const float baseRate = 0.962f + 0.022f * nextUnit(rng);   // slight eerie pitch drop (~1.5..3.8%)
    const float wowFreq = 1.45f + 0.55f * nextUnit(rng);      // slow VHS tape wow
    const float flutterFreq = 6.8f + 2.4f * nextUnit(rng);    // subtle tape flutter
    const float ringFreq = 36.5f + 4.0f * nextUnit(rng);      // ~38 Hz uncanny ring-modulation
    const float phaseOffset = kTwoPi * nextUnit(rng);

    constexpr float kInvNorm = 1.0f / 32768.0f;
    constexpr std::size_t kTailSamples = 6720; // ~0.28 s VHS static crackle tail at 24 kHz
    const std::size_t maxSpeechOut = std::max<std::size_t>(cleanPcm.size(), (cleanPcm.size() * 112u) / 100u);

    std::vector<float> speech;
    speech.reserve(maxSpeechOut + kTailSamples);

    // 1st-order gentle VHS bandwidth shaping (180 Hz HP .. 3800 Hz LP)
    constexpr float kDt = 1.0f / kSampleRateF;
    constexpr float kRcHp = 1.0f / (kTwoPi * 180.0f);
    constexpr float kAlphaHp = kRcHp / (kRcHp + kDt);
    constexpr float kRcLp = 1.0f / (kTwoPi * 3800.0f);
    constexpr float kAlphaLp = kDt / (kRcLp + kDt);

    float hpPrevIn = 0.0f;
    float hpPrevOut = 0.0f;
    float lpState = 0.0f;

    double readPos = 0.0;
    const double maxReadPos = static_cast<double>(cleanPcm.size() - 1);
    std::size_t outIdx = 0;

    while (readPos <= maxReadPos && outIdx < maxSpeechOut) {
        const float t = static_cast<float>(outIdx) / kSampleRateF;

        const std::size_t idx0 = static_cast<std::size_t>(readPos);
        const std::size_t idx1 = std::min(idx0 + 1, cleanPcm.size() - 1);
        const float frac = static_cast<float>(readPos - static_cast<double>(idx0));

        const float s0 = static_cast<float>(cleanPcm[idx0]) * kInvNorm;
        const float s1 = static_cast<float>(cleanPcm[idx1]) * kInvNorm;
        const float interp = s0 + (s1 - s0) * frac;

        // Subtle eerie ~38 Hz ring-modulation blended lightly so the voice stays recognizable
        const float ring = 0.83f + 0.17f * std::sin(kTwoPi * ringFreq * t + phaseOffset);
        const float modulated = interp * ring;

        // Mild VHS tape filtering + very subtle analog hiss
        const float hp = kAlphaHp * (hpPrevOut + modulated - hpPrevIn);
        hpPrevIn = modulated;
        hpPrevOut = hp;
        lpState += kAlphaLp * (hp - lpState);

        const float tapeHiss = nextSigned(rng) * 0.011f;
        const float sample = std::tanh((lpState * 1.35f) + tapeHiss) * 0.90f;
        speech.push_back(sample);

        // Modulated tape transport speed
        const float wobble = 1.0f +
                             0.018f * std::sin(kTwoPi * wowFreq * t + phaseOffset) +
                             0.007f * std::sin(kTwoPi * flutterFreq * t);
        const double step = std::clamp(static_cast<double>(baseRate * wobble), 0.88, 1.08);
        readPos += step;
        ++outIdx;

        if (cleanPcm.size() == 1) {
            break;
        }
    }

    // Gentle fade-in on leading edge (~12 ms) and fade into static tail on trailing speech (~35 ms)
    const std::size_t speechLen = speech.size();
    const std::size_t fadeInLen = std::min<std::size_t>(speechLen, 288u);
    for (std::size_t i = 0; i < fadeInLen; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(std::max<std::size_t>(1u, fadeInLen));
        speech[i] *= 0.5f - 0.5f * std::cos(kPi * u);
    }

    const std::size_t overlapLen = std::min<std::size_t>(speechLen, 840u); // ~35 ms crossfade
    const std::size_t tailStart = speechLen - overlapLen;
    speech.resize(tailStart + kTailSamples, 0.0f);

    // Build eerie VHS static crackle tail with tape-stop click pops
    float tailHpPrevIn = 0.0f;
    float tailHpPrevOut = 0.0f;
    constexpr float kTailRcHp = 1.0f / (kTwoPi * 1600.0f);
    constexpr float kTailAlphaHp = kTailRcHp / (kTailRcHp + kDt);

    for (std::size_t i = 0; i < kTailSamples; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(kTailSamples);
        const float white = nextSigned(rng);
        const float hiNoise = kTailAlphaHp * (tailHpPrevOut + white - tailHpPrevIn);
        tailHpPrevIn = white;
        tailHpPrevOut = hiNoise;

        const float crackle = (nextUnit(rng) > 0.982f) ? (nextSigned(rng) * 0.42f) : 0.0f;
        const float envIn = std::min(1.0f, u / 0.14f);
        const float envOut = 0.5f + 0.5f * std::cos(kPi * std::clamp((u - 0.35f) / 0.65f, 0.0f, 1.0f));
        const float tailSample = std::tanh((hiNoise * 0.24f + crackle) * 1.4f) * envIn * envOut * 0.58f;

        if (i < overlapLen) {
            const float blend = static_cast<float>(i) / static_cast<float>(std::max<std::size_t>(1u, overlapLen));
            const float speechKeep = 0.5f + 0.5f * std::cos(kPi * blend);
            speech[tailStart + i] = speech[tailStart + i] * speechKeep + tailSample;
        } else {
            speech[tailStart + i] = tailSample;
        }
    }

    std::vector<int16_t> out(speech.size());
    for (std::size_t i = 0; i < speech.size(); ++i) {
        out[i] = floatToInt16(speech[i]);
    }
    return out;
}

} // namespace horror

#include "audio/SoundSynth.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <vector>

namespace horror {
namespace {

constexpr int kSampleRate = 44100;
constexpr float kSampleRateF = static_cast<float>(kSampleRate);
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * kPi;

class SynthRng {
public:
    explicit SynthRng(uint64_t seed) : state_(seed ? seed : 0x9E3779B97F4A7C15ULL) {}

    uint64_t nextU64() {
        uint64_t x = state_;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        state_ = x;
        return x * 0x2545F4914F6CDD1DULL;
    }

    float nextUnit() {
        const uint32_t bits = static_cast<uint32_t>(nextU64() >> 40);
        return static_cast<float>(bits) / static_cast<float>(1U << 24);
    }

    float nextSigned() {
        return nextUnit() * 2.0f - 1.0f;
    }

private:
    uint64_t state_;
};

struct Biquad {
    float b0 = 1.0f;
    float b1 = 0.0f;
    float b2 = 0.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
    float z1 = 0.0f;
    float z2 = 0.0f;

    void reset() {
        z1 = 0.0f;
        z2 = 0.0f;
    }

    void setLowPass(float cutoffHz, float q = 0.7071f) {
        const float fc = std::clamp(cutoffHz, 18.0f, kSampleRateF * 0.45f);
        const float safeQ = std::clamp(q, 0.15f, 24.0f);
        const float w0 = kTwoPi * fc / kSampleRateF;
        const float cosW = std::cos(w0);
        const float alpha = std::sin(w0) / (2.0f * safeQ);
        const float a0 = 1.0f + alpha;
        b0 = ((1.0f - cosW) * 0.5f) / a0;
        b1 = (1.0f - cosW) / a0;
        b2 = ((1.0f - cosW) * 0.5f) / a0;
        a1 = (-2.0f * cosW) / a0;
        a2 = (1.0f - alpha) / a0;
    }

    void setHighPass(float cutoffHz, float q = 0.7071f) {
        const float fc = std::clamp(cutoffHz, 18.0f, kSampleRateF * 0.45f);
        const float safeQ = std::clamp(q, 0.15f, 24.0f);
        const float w0 = kTwoPi * fc / kSampleRateF;
        const float cosW = std::cos(w0);
        const float alpha = std::sin(w0) / (2.0f * safeQ);
        const float a0 = 1.0f + alpha;
        b0 = ((1.0f + cosW) * 0.5f) / a0;
        b1 = -(1.0f + cosW) / a0;
        b2 = ((1.0f + cosW) * 0.5f) / a0;
        a1 = (-2.0f * cosW) / a0;
        a2 = (1.0f - alpha) / a0;
    }

    void setBandPass(float centerHz, float q = 1.5f) {
        const float fc = std::clamp(centerHz, 20.0f, kSampleRateF * 0.45f);
        const float safeQ = std::clamp(q, 0.2f, 35.0f);
        const float w0 = kTwoPi * fc / kSampleRateF;
        const float cosW = std::cos(w0);
        const float alpha = std::sin(w0) / (2.0f * safeQ);
        const float a0 = 1.0f + alpha;
        b0 = alpha / a0;
        b1 = 0.0f;
        b2 = -alpha / a0;
        a1 = (-2.0f * cosW) / a0;
        a2 = (1.0f - alpha) / a0;
    }

    float process(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

struct DelayLine {
    std::vector<float> buf;
    std::size_t writeIdx = 0;

    explicit DelayLine(std::size_t maxSamples)
        : buf(std::max<std::size_t>(1, maxSamples), 0.0f) {}

    float read(std::size_t delaySamples) const {
        const std::size_t n = buf.size();
        const std::size_t clamped = std::min(delaySamples, n - 1);
        const std::size_t idx = (writeIdx + n - clamped) % n;
        return buf[idx];
    }

    void write(float x) {
        buf[writeIdx] = x;
        writeIdx = (writeIdx + 1) % buf.size();
    }
};

float smoothStep(float edge0, float edge1, float x) {
    if (edge1 <= edge0) {
        return x >= edge1 ? 1.0f : 0.0f;
    }
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float attackDecayEnv(float t, float attackSec, float decayRate) {
    if (t < 0.0f) {
        return 0.0f;
    }
    const float atk = (attackSec > 1e-6f) ? std::min(1.0f, t / attackSec) : 1.0f;
    return atk * std::exp(-decayRate * t);
}

float quantizeLoopFreq(float desiredHz, float loopDurationSec) {
    const float cycles = std::max(1.0f, std::round(desiredHz * loopDurationSec));
    return cycles / loopDurationSec;
}

void applyEdgeFade(std::vector<float>& buf, float fadeInSec, float fadeOutSec) {
    const std::size_t n = buf.size();
    if (n == 0) {
        return;
    }
    const std::size_t inSamples = std::min(n, static_cast<std::size_t>(fadeInSec * kSampleRateF));
    const std::size_t outSamples = std::min(n, static_cast<std::size_t>(fadeOutSec * kSampleRateF));

    for (std::size_t i = 0; i < inSamples; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(std::max<std::size_t>(1, inSamples));
        buf[i] *= 0.5f - 0.5f * std::cos(kPi * u);
    }
    for (std::size_t i = 0; i < outSamples; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(std::max<std::size_t>(1, outSamples));
        const float w = 0.5f - 0.5f * std::cos(kPi * u);
        buf[n - 1 - i] *= w;
    }
}

void crossfadeToSeamlessLoop(std::vector<float>& buf, std::size_t loopLen, std::size_t fadeSamples) {
    if (buf.size() < loopLen + fadeSamples || loopLen == 0) {
        buf.resize(loopLen, 0.0f);
        return;
    }
    const std::size_t clampedFade = std::min(fadeSamples, loopLen / 2);
    for (std::size_t i = 0; i < clampedFade; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(std::max<std::size_t>(1, clampedFade));
        const float wHead = 0.5f - 0.5f * std::cos(kPi * u);
        const float wTail = 1.0f - wHead;
        buf[i] = buf[i] * wHead + buf[loopLen + i] * wTail;
    }
    buf.resize(loopLen);
}

void applyBunkerSlap(std::vector<float>& buf, float wetMix, float damping) {
    DelayLine d1(2048);
    DelayLine d2(2048);
    Biquad lp;
    lp.setLowPass(std::clamp(damping, 400.0f, 6000.0f), 0.7f);

    constexpr std::size_t kTap1 = 479;  // ~10.9 ms
    constexpr std::size_t kTap2 = 863;  // ~19.6 ms
    for (float& s : buf) {
        const float r1 = d1.read(kTap1);
        const float r2 = d2.read(kTap2);
        const float filtered = lp.process(0.55f * r1 + 0.45f * r2);
        d1.write(s + filtered * 0.28f);
        d2.write(s - filtered * 0.24f);
        s = s + wetMix * filtered;
    }
}

PcmBuffer finalizeBuffer(std::vector<float>& mono,
                         float targetPeak,
                         float softDrive,
                         bool isLoop,
                         float fadeInSec = 0.003f,
                         float fadeOutSec = 0.015f) {
    PcmBuffer out;
    out.sampleRate = kSampleRate;
    out.channels = 1;
    if (mono.empty()) {
        return out;
    }

    // Sanitize NaN/Inf and compute DC offset.
    double sum = 0.0;
    for (float& s : mono) {
        if (!std::isfinite(s)) {
            s = 0.0f;
        }
        sum += static_cast<double>(s);
    }
    const float dc = static_cast<float>(sum / static_cast<double>(mono.size()));

    float peak = 0.0f;
    for (float& s : mono) {
        s -= dc;
        peak = std::max(peak, std::abs(s));
    }

    const float safeDrive = std::max(0.1f, softDrive);
    const float normDenom = std::tanh(safeDrive);
    const float preScale = (peak > 1e-6f) ? (1.0f / peak) : 1.0f;
    const float safeTarget = std::clamp(targetPeak, 0.05f, 0.99f);

    for (float& s : mono) {
        const float shaped = std::tanh(s * preScale * safeDrive) / normDenom;
        s = shaped * safeTarget;
    }

    if (!isLoop) {
        applyEdgeFade(mono, fadeInSec, fadeOutSec);
    }

    out.samples.resize(mono.size());
    for (std::size_t i = 0; i < mono.size(); ++i) {
        const float clamped = std::clamp(mono[i], -1.0f, 1.0f);
        const long val = std::lround(clamped * 32767.0f);
        out.samples[i] = static_cast<int16_t>(std::clamp<long>(val, -32767L, 32767L));
    }
    return out;
}

std::vector<float> synthFootstep(float durationSec,
                                 float thudStartHz,
                                 float thudEndHz,
                                 float thudDecay,
                                 float gritFreqHz,
                                 float gritLevel,
                                 float toeDelaySec,
                                 float metalRattle,
                                 uint64_t seed) {
    const std::size_t n = static_cast<std::size_t>(durationSec * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(seed);

    Biquad gritBp;
    gritBp.setBandPass(gritFreqHz, 1.4f);
    Biquad hiGrit;
    hiGrit.setBandPass(gritFreqHz * 2.1f, 2.0f);
    Biquad lowLp;
    lowLp.setLowPass(260.0f, 0.8f);

    float phaseHeel = 0.0f;
    float phaseToe = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float noise = rng.nextSigned();

        // Heel strike
        const float heelFreq = thudEndHz + (thudStartHz - thudEndHz) * std::exp(-t * 38.0f);
        phaseHeel += kTwoPi * heelFreq / kSampleRateF;
        const float heelThud = std::sin(phaseHeel) * attackDecayEnv(t, 0.003f, thudDecay);

        const float heelGrit = (gritBp.process(noise) + 0.45f * hiGrit.process(noise)) *
                               attackDecayEnv(t, 0.002f, thudDecay * 1.45f);

        // Secondary toe slap
        float toe = 0.0f;
        if (t >= toeDelaySec) {
            const float tt = t - toeDelaySec;
            const float toeFreq = thudEndHz * 1.15f + (thudStartHz * 0.7f - thudEndHz) * std::exp(-tt * 42.0f);
            phaseToe += kTwoPi * std::max(30.0f, toeFreq) / kSampleRateF;
            toe = 0.45f * std::sin(phaseToe) * attackDecayEnv(tt, 0.004f, thudDecay * 1.3f) +
                  0.25f * gritBp.process(rng.nextSigned()) * attackDecayEnv(tt, 0.003f, thudDecay * 1.8f);
        }

        // Optional metal grate undertone (used for sprint)
        float rattle = 0.0f;
        if (metalRattle > 0.0f) {
            rattle = metalRattle *
                     (std::sin(kTwoPi * 412.0f * t) * 0.6f + std::sin(kTwoPi * 768.0f * t) * 0.4f) *
                     attackDecayEnv(t, 0.002f, 28.0f);
        }

        buf[i] = lowLp.process(heelThud) * 0.95f + heelGrit * gritLevel + toe + rattle;
    }

    applyBunkerSlap(buf, 0.22f, 2400.0f);
    return buf;
}

PcmBuffer synthHeavyBreathing() {
    constexpr float kLoopSec = 2.6f;
    constexpr float kFadeSec = 0.22f;
    const std::size_t loopLen = static_cast<std::size_t>(kLoopSec * kSampleRateF);
    const std::size_t fadeLen = static_cast<std::size_t>(kFadeSec * kSampleRateF);
    std::vector<float> buf(loopLen + fadeLen, 0.0f);

    SynthRng rng(0xB4EA741ULL);
    Biquad formant1;
    Biquad formant2;
    Biquad airHp;
    airHp.setHighPass(1700.0f, 0.8f);

    for (std::size_t i = 0; i < buf.size(); ++i) {
        const float t = std::fmod(static_cast<float>(i) / kSampleRateF, kLoopSec);
        const float white = rng.nextSigned();

        float env = 0.0f;
        float f1 = 650.0f;
        float f2 = 1450.0f;
        float vocal = 0.0f;

        if (t < 0.95f) {
            // Tense inhale
            const float u = t / 0.95f;
            env = std::sin(kPi * u) * (0.65f + 0.35f * u);
            f1 = 560.0f + 520.0f * u;
            f2 = 1350.0f + 780.0f * u;
        } else if (t >= 1.12f && t < 2.28f) {
            // Shaky exhausted exhale
            const float u = (t - 1.12f) / 1.16f;
            const float tremor = 1.0f + 0.14f * std::sin(kTwoPi * 9.5f * t);
            env = std::pow(std::sin(kPi * u), 0.85f) * 1.15f * tremor;
            f1 = 840.0f - 410.0f * u;
            f2 = 1750.0f - 620.0f * u;
            vocal = 0.09f * std::sin(kTwoPi * (168.0f - 28.0f * u) * t) * env;
        }

        if ((i % 32) == 0) {
            formant1.setBandPass(f1, 2.6f);
            formant2.setBandPass(f2, 3.8f);
        }

        const float breath = formant1.process(white) * 0.72f +
                             formant2.process(white) * 0.42f +
                             airHp.process(white) * 0.14f;
        buf[i] = breath * env + vocal;
    }

    crossfadeToSeamlessLoop(buf, loopLen, fadeLen);
    return finalizeBuffer(buf, 0.60f, 1.3f, true);
}

PcmBuffer synthHeartbeat() {
    constexpr float kLoopSec = 0.96f;
    constexpr float kFadeSec = 0.08f;
    const std::size_t loopLen = static_cast<std::size_t>(kLoopSec * kSampleRateF);
    const std::size_t fadeLen = static_cast<std::size_t>(kFadeSec * kSampleRateF);
    std::vector<float> buf(loopLen + fadeLen, 0.0f);

    SynthRng rng(0x4EA47B3A7ULL);
    Biquad pulseLp;
    pulseLp.setLowPass(155.0f, 0.9f);
    Biquad bloodLp;
    bloodLp.setLowPass(95.0f, 0.7f);

    float p1 = 0.0f;
    float p2 = 0.0f;
    for (std::size_t i = 0; i < buf.size(); ++i) {
        const float t = std::fmod(static_cast<float>(i) / kSampleRateF, kLoopSec);
        float sample = 0.0f;

        // "Lub"
        if (t >= 0.04f && t < 0.28f) {
            const float u = t - 0.04f;
            const float f = 35.0f + 42.0f * std::exp(-u * 18.0f);
            p1 += kTwoPi * f / kSampleRateF;
            const float env = attackDecayEnv(u, 0.014f, 17.0f);
            sample += (std::sin(p1) + 0.35f * std::sin(2.0f * p1)) * env;
        } else {
            p1 = 0.0f;
        }

        // "Dub"
        if (t >= 0.27f && t < 0.50f) {
            const float u = t - 0.27f;
            const float f = 44.0f + 48.0f * std::exp(-u * 24.0f);
            p2 += kTwoPi * f / kSampleRateF;
            const float env = attackDecayEnv(u, 0.010f, 22.0f);
            sample += 0.78f * (std::sin(p2) + 0.28f * std::sin(2.0f * p2)) * env;
        } else {
            p2 = 0.0f;
        }

        // Faint arterial pulse bed
        const float bloodEnv = 0.06f + 0.14f * std::exp(-std::pow((t - 0.22f) / 0.18f, 2.0f));
        sample += bloodLp.process(rng.nextSigned()) * bloodEnv;

        buf[i] = pulseLp.process(sample);
    }

    crossfadeToSeamlessLoop(buf, loopLen, fadeLen);
    return finalizeBuffer(buf, 0.86f, 1.5f, true);
}

PcmBuffer synthFlashlightClick() {
    constexpr float kDur = 0.095f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0xF1A54C11ULL);

    Biquad hp;
    hp.setHighPass(1400.0f, 0.8f);
    Biquad bp;
    bp.setBandPass(3100.0f, 2.8f);

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float n1 = rng.nextSigned();

        // Sharp spring click
        const float e1 = attackDecayEnv(t - 0.002f, 0.0005f, 260.0f);
        const float click1 = (std::sin(kTwoPi * 2450.0f * t) * 0.5f +
                              std::sin(kTwoPi * 5120.0f * t) * 0.35f +
                              hp.process(n1) * 0.9f) * e1;

        // Plastic housing detent settle
        const float e2 = attackDecayEnv(t - 0.020f, 0.0008f, 190.0f);
        const float click2 = (std::sin(kTwoPi * 1180.0f * t) * 0.55f +
                              bp.process(n1) * 0.7f) * e2;

        buf[i] = click1 + 0.72f * click2;
    }

    return finalizeBuffer(buf, 0.78f, 1.6f, false, 0.0008f, 0.008f);
}

PcmBuffer synthGlowstickSnap() {
    constexpr float kDur = 0.44f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x6100571CULL);

    Biquad crackBp;
    crackBp.setBandPass(3400.0f, 2.2f);
    Biquad fizzHp;
    fizzHp.setHighPass(4400.0f, 0.9f);
    Biquad flexBp;
    flexBp.setBandPass(780.0f, 1.8f);

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Plastic tube flex
        const float flex = flexBp.process(white) * 0.25f * attackDecayEnv(t, 0.006f, 45.0f);

        // Glass ampule sharp fracture
        const float eSnap1 = attackDecayEnv(t - 0.028f, 0.0004f, 135.0f);
        const float snap1 = (crackBp.process(white) * 1.1f +
                             0.45f * std::sin(kTwoPi * 2950.0f * t) +
                             0.35f * std::sin(kTwoPi * 5240.0f * t) +
                             0.25f * std::sin(kTwoPi * 7480.0f * t)) * eSnap1;

        // Micro-splinter
        const float eSnap2 = attackDecayEnv(t - 0.062f, 0.0006f, 160.0f);
        const float snap2 = (crackBp.process(rng.nextSigned()) * 0.7f +
                             0.3f * std::sin(kTwoPi * 4320.0f * t)) * eSnap2;

        // Faint luminescent chemical fizz/crackle
        float fizz = 0.0f;
        if (t > 0.055f) {
            const float ft = t - 0.055f;
            const float sparkle = (rng.nextUnit() > 0.965f) ? 2.8f : 0.45f;
            fizz = fizzHp.process(white) * sparkle * 0.16f * attackDecayEnv(ft, 0.015f, 6.2f);
        }

        buf[i] = flex + snap1 + 0.6f * snap2 + fizz;
    }

    return finalizeBuffer(buf, 0.80f, 1.5f, false, 0.001f, 0.025f);
}

PcmBuffer synthItemPickup() {
    constexpr float kDur = 0.28f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x17E3B1CULL);

    Biquad lp;
    lp.setLowPass(3200.0f, 0.8f);
    Biquad clackBp;
    clackBp.setBandPass(1650.0f, 2.2f);

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;

        // Subtle tactile pouch/latch clack
        const float clack = clackBp.process(rng.nextSigned()) * 0.55f * attackDecayEnv(t, 0.001f, 110.0f);

        // Two-step retro telemetry chime
        float tone = 0.0f;
        if (t >= 0.012f && t < 0.095f) {
            const float u = t - 0.012f;
            const float e = attackDecayEnv(u, 0.003f, 24.0f);
            tone += (std::sin(kTwoPi * 660.0f * u) + 0.25f * std::sin(kTwoPi * 1320.0f * u)) * e;
        }
        if (t >= 0.082f) {
            const float u = t - 0.082f;
            const float e = attackDecayEnv(u, 0.003f, 15.0f);
            tone += (std::sin(kTwoPi * 990.0f * u) + 0.22f * std::sin(kTwoPi * 1980.0f * u)) * e * 1.1f;
        }

        buf[i] = clack + lp.process(tone) * 0.78f;
    }

    return finalizeBuffer(buf, 0.76f, 1.3f, false, 0.001f, 0.02f);
}

PcmBuffer synthCorePickup() {
    constexpr float kDur = 1.20f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0xC04E0001ULL);

    Biquad clankBp;
    clankBp.setBandPass(920.0f, 2.6f);

    float subPhase = 0.0f;
    float shimmerPhase = 0.0f;

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;

        // Heavy relay socket unlatch clank
        const float eClank = attackDecayEnv(t, 0.0015f, 26.0f);
        const float clank = (clankBp.process(rng.nextSigned()) * 0.85f +
                             0.45f * std::sin(kTwoPi * 265.0f * t) +
                             0.35f * std::sin(kTwoPi * 612.0f * t) +
                             0.25f * std::sin(kTwoPi * 1390.0f * t)) * eClank;

        // Deep power-grid reroute drop
        const float subFreq = 44.0f + 78.0f * std::exp(-t * 3.8f);
        subPhase += kTwoPi * subFreq / kSampleRateF;
        const float sub = std::sin(subPhase) * 0.55f * attackDecayEnv(t, 0.015f, 2.8f);

        // Resonant crystalline sci-fi energy chime (minor-9th eerie sci-fi triad)
        float chime = 0.0f;
        if (t >= 0.045f) {
            const float u = t - 0.045f;
            const float fm = std::sin(kTwoPi * 660.0f * u) * (1.8f * std::exp(-u * 3.5f));
            const float lift = 1.0f + 0.025f * smoothStep(0.0f, 0.4f, u);
            shimmerPhase += kTwoPi * (440.0f * lift) / kSampleRateF;
            const float voice1 = std::sin(shimmerPhase + fm);
            const float voice2 = std::sin(kTwoPi * 659.25f * lift * u + 0.6f * fm) * 0.65f;
            const float voice3 = std::sin(kTwoPi * 880.0f * lift * u) * 0.45f;
            const float voice4 = std::sin(kTwoPi * 1046.5f * u) * 0.25f * std::exp(-u * 4.5f);
            const float eChime = attackDecayEnv(u, 0.020f, 2.7f);
            chime = (voice1 + voice2 + voice3 + voice4) * 0.42f * eChime;
        }

        buf[i] = clank * 0.75f + sub + chime;
    }

    applyBunkerSlap(buf, 0.30f, 3400.0f);
    return finalizeBuffer(buf, 0.88f, 1.4f, false, 0.002f, 0.06f);
}

PcmBuffer synthDoorOpen() {
    constexpr float kDur = 1.12f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0xD0040BE4ULL);

    Biquad grindBp;
    grindBp.setBandPass(340.0f, 2.4f);
    Biquad hissHp;
    hissHp.setHighPass(2200.0f, 0.9f);
    Biquad lowLp;
    lowLp.setLowPass(180.0f, 0.8f);

    float creakPhase = 0.0f;
    float rumblePhase = 0.0f;

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Unlatch bolt clunk + short pneumatic release hiss
        const float latch = (std::sin(kTwoPi * 185.0f * t) * 0.6f +
                             std::sin(kTwoPi * 470.0f * t) * 0.4f) * attackDecayEnv(t, 0.002f, 36.0f);
        const float hiss = hissHp.process(white) * 0.35f * attackDecayEnv(t - 0.01f, 0.01f, 11.0f);

        // Heavy steel slide + rusty creak
        float slide = 0.0f;
        if (t >= 0.07f && t < 0.94f) {
            const float u = (t - 0.07f) / 0.87f;
            const float env = std::sin(kPi * u);
            if ((i % 64) == 0) {
                grindBp.setBandPass(260.0f + 190.0f * std::sin(kPi * u), 2.8f);
            }
            const float friction = 0.75f + 0.25f * std::sin(kTwoPi * 7.5f * t + 1.2f * std::sin(kTwoPi * 2.1f * t));
            const float creakFreq = 320.0f + 125.0f * u + 35.0f * std::sin(kTwoPi * 11.0f * t);
            creakPhase += kTwoPi * creakFreq / kSampleRateF;
            const float creak = std::tanh(2.2f * std::sin(creakPhase)) * 0.16f * friction;

            rumblePhase += kTwoPi * (68.0f + 14.0f * std::sin(kTwoPi * 3.5f * t)) / kSampleRateF;
            const float rumble = lowLp.process(white * 0.7f + std::sin(rumblePhase) * 0.5f) * 0.55f;

            slide = (grindBp.process(white) * 0.65f + creak + rumble) * env;
        }

        // End-stop mechanical thud
        float stopThud = 0.0f;
        if (t >= 0.90f) {
            const float u = t - 0.90f;
            stopThud = (std::sin(kTwoPi * 92.0f * u) * 0.7f +
                        std::sin(kTwoPi * 288.0f * u) * 0.35f) * attackDecayEnv(u, 0.003f, 22.0f);
        }

        buf[i] = latch * 0.8f + hiss + slide + stopThud * 0.75f;
    }

    applyBunkerSlap(buf, 0.28f, 2200.0f);
    return finalizeBuffer(buf, 0.82f, 1.5f, false, 0.002f, 0.04f);
}

PcmBuffer synthDoorSlam() {
    constexpr float kDur = 0.92f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0xD00451A3ULL);

    Biquad metalBp;
    metalBp.setBandPass(740.0f, 1.8f);
    Biquad crispHp;
    crispHp.setHighPass(1800.0f, 0.8f);

    constexpr std::array<float, 5> kModes = {188.0f, 339.0f, 574.0f, 892.0f, 1435.0f};
    constexpr std::array<float, 5> kDecays = {7.5f, 9.5f, 12.5f, 16.0f, 22.0f};

    float subPhase = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Huge air/steel thud
        const float fSub = 34.0f + 112.0f * std::exp(-t * 28.0f);
        subPhase += kTwoPi * fSub / kSampleRateF;
        const float thud = std::sin(subPhase) * attackDecayEnv(t, 0.0015f, 9.5f);

        // Inharmonic steel bulkhead clang
        float clang = 0.0f;
        for (std::size_t m = 0; m < kModes.size(); ++m) {
            clang += std::sin(kTwoPi * kModes[m] * t) * attackDecayEnv(t, 0.001f, kDecays[m]) *
                     (0.32f / (1.0f + 0.35f * static_cast<float>(m)));
        }

        const float burst = metalBp.process(white) * 0.95f * attackDecayEnv(t, 0.001f, 18.0f) +
                            crispHp.process(white) * 0.45f * attackDecayEnv(t - 0.022f, 0.001f, 38.0f);

        buf[i] = thud * 1.15f + clang * 0.85f + burst;
    }

    applyBunkerSlap(buf, 0.38f, 2600.0f);
    return finalizeBuffer(buf, 0.94f, 2.2f, false, 0.001f, 0.05f);
}

PcmBuffer synthFlashbangBang() {
    constexpr float kDur = 0.9f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0xF1A5BA46ULL);
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float crack = rng.nextSigned() * attackDecayEnv(t, 0.0008f, 14.0f);
        const float ring = std::sin(kTwoPi * 3150.0f * t) * attackDecayEnv(t, 0.004f, 3.5f) * 0.35f;
        buf[i] = crack * 1.3f + ring;
    }
    return finalizeBuffer(buf, 0.92f, 1.6f, false, 0.001f, 0.05f);
}

PcmBuffer synthStoneScrape() {
    constexpr float kDur = 0.6f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x57A2E013ULL);
    Biquad grit;
    grit.setBandPass(520.0f, 1.4f);
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float grain = 0.6f + 0.4f * std::sin(kTwoPi * 23.0f * t);
        buf[i] = grit.process(rng.nextSigned()) * grain * std::sin(kTwoPi * 0.5f * t / kDur);
    }
    return finalizeBuffer(buf, 0.55f, 1.2f, false, 0.02f, 0.08f);
}

PcmBuffer synthDoorBash() {
    constexpr float kDur = 0.78f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0xBA54D004ULL);

    Biquad panelBp;
    panelBp.setBandPass(420.0f, 2.1f);

    constexpr std::array<float, 4> kPanelModes = {152.0f, 276.0f, 463.0f, 804.0f};
    float subPhase = 0.0f;

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Heavy monster shoulder/fist blow
        const float fSub = 29.0f + 96.0f * std::exp(-t * 24.0f);
        subPhase += kTwoPi * fSub / kSampleRateF;
        const float impact = std::sin(subPhase) * attackDecayEnv(t, 0.002f, 8.5f);

        // Vibrating steel door shudder (flutter at ~27 Hz)
        const float flutter = 0.65f + 0.35f * std::sin(kTwoPi * 27.0f * t);
        float panel = 0.0f;
        for (std::size_t m = 0; m < kPanelModes.size(); ++m) {
            panel += std::sin(kTwoPi * kPanelModes[m] * t) *
                     attackDecayEnv(t, 0.0015f, 8.0f + 4.5f * static_cast<float>(m)) * 0.30f;
        }
        panel *= flutter;

        // Secondary bolt rattle bounce
        const float rattle = panelBp.process(white) *
                             (0.8f * attackDecayEnv(t, 0.002f, 16.0f) +
                              0.55f * attackDecayEnv(t - 0.135f, 0.002f, 22.0f));

        buf[i] = impact * 1.25f + panel * 0.95f + rattle * 0.65f;
    }

    applyBunkerSlap(buf, 0.36f, 2000.0f);
    return finalizeBuffer(buf, 0.95f, 2.4f, false, 0.001f, 0.04f);
}

PcmBuffer synthLockerUse() {
    constexpr float kDur = 0.64f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x10C4E400ULL);

    Biquad tinBp1;
    tinBp1.setBandPass(460.0f, 3.5f);
    Biquad tinBp2;
    tinBp2.setBandPass(980.0f, 4.0f);

    float squeakPhase = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Thin metal hinge squeak
        float squeak = 0.0f;
        if (t >= 0.02f && t < 0.36f) {
            const float u = (t - 0.02f) / 0.34f;
            const float freq = 1140.0f + 380.0f * std::sin(kPi * u) + 55.0f * std::sin(kTwoPi * 23.0f * t);
            squeakPhase += kTwoPi * freq / kSampleRateF;
            const float env = std::sin(kPi * u) * (0.7f + 0.3f * std::sin(kTwoPi * 14.0f * t));
            squeak = (std::sin(squeakPhase) * 0.65f + std::sin(2.0f * squeakPhase) * 0.3f) * env * 0.38f;
        }

        // Hollow sheet-metal cabinet clank & latch
        const float eLatch = attackDecayEnv(t - 0.38f, 0.0015f, 22.0f);
        const float eOpen = attackDecayEnv(t, 0.002f, 32.0f);
        const float hollow = (tinBp1.process(white) + 0.7f * tinBp2.process(white)) * (0.45f * eOpen + 0.9f * eLatch) +
                             (std::sin(kTwoPi * 365.0f * t) * 0.35f + std::sin(kTwoPi * 742.0f * t) * 0.25f) * eLatch;

        buf[i] = squeak + hollow;
    }

    applyBunkerSlap(buf, 0.20f, 2800.0f);
    return finalizeBuffer(buf, 0.76f, 1.5f, false, 0.002f, 0.03f);
}

PcmBuffer synthAmbientDrone() {
    constexpr float kLoopSec = 4.5f;
    constexpr float kFadeSec = 0.55f;
    const std::size_t loopLen = static_cast<std::size_t>(kLoopSec * kSampleRateF);
    const std::size_t fadeLen = static_cast<std::size_t>(kFadeSec * kSampleRateF);
    std::vector<float> buf(loopLen + fadeLen, 0.0f);

    SynthRng rng(0xA3B1E47ULL);
    Biquad airLp;
    airLp.setLowPass(165.0f, 0.8f);
    Biquad pipeBp1;
    pipeBp1.setBandPass(296.0f, 8.5f);
    Biquad pipeBp2;
    pipeBp2.setBandPass(588.0f, 10.0f);

    // Phase-exact frequencies quantized to integer cycles over kLoopSec
    const float fSub1 = quantizeLoopFreq(36.0f, kLoopSec);
    const float fSub2 = fSub1 + (1.0f / kLoopSec); // Slow ominous 1-cycle beating
    const float fFifth = quantizeLoopFreq(54.0f, kLoopSec);
    const float fTritone = quantizeLoopFreq(102.0f, kLoopSec);
    const float fMetal1 = quantizeLoopFreq(153.0f, kLoopSec);
    const float fMetal2 = quantizeLoopFreq(219.0f, kLoopSec);
    const float fLfo1 = 1.0f / kLoopSec;
    const float fLfo2 = 2.0f / kLoopSec;

    for (std::size_t i = 0; i < buf.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        const float breath1 = 0.65f + 0.35f * std::sin(kTwoPi * fLfo1 * t);
        const float breath2 = 0.60f + 0.40f * std::cos(kTwoPi * fLfo2 * t + 0.8f);

        const float sub = 0.50f * std::sin(kTwoPi * fSub1 * t) +
                          0.36f * std::sin(kTwoPi * fSub2 * t) +
                          0.24f * std::sin(kTwoPi * fFifth * t) * breath1;

        const float darkOvertones = 0.14f * std::sin(kTwoPi * fTritone * t) * breath2 +
                                    0.08f * std::sin(kTwoPi * fMetal1 * t + 0.3f * std::sin(kTwoPi * fLfo1 * t)) +
                                    0.05f * std::sin(kTwoPi * fMetal2 * t) * breath1;

        const float air = airLp.process(white) * 0.42f +
                          pipeBp1.process(white) * 0.11f * breath2 +
                          pipeBp2.process(white) * 0.06f * breath1;

        buf[i] = sub + darkOvertones + air;
    }

    crossfadeToSeamlessLoop(buf, loopLen, fadeLen);
    return finalizeBuffer(buf, 0.58f, 1.25f, true);
}

PcmBuffer synthLightHum() {
    constexpr float kLoopSec = 2.0f;
    constexpr float kFadeSec = 0.18f;
    const std::size_t loopLen = static_cast<std::size_t>(kLoopSec * kSampleRateF);
    const std::size_t fadeLen = static_cast<std::size_t>(kFadeSec * kSampleRateF);
    std::vector<float> buf(loopLen + fadeLen, 0.0f);

    SynthRng rng(0x11647403ULL);
    Biquad crackleHp;
    crackleHp.setHighPass(2800.0f, 1.0f);

    float flickerAmp = 1.0f;
    for (std::size_t i = 0; i < buf.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;

        // Occasional subtle ballast flicker dips
        if ((i % 900) == 0) {
            flickerAmp = (rng.nextUnit() < 0.08f) ? (0.45f + 0.35f * rng.nextUnit()) : 1.0f;
        }

        // 50Hz mains fluorescent ballast hum + odd/even buzz harmonics
        const float hum = 0.45f * std::sin(kTwoPi * 100.0f * t) +
                          0.28f * std::sin(kTwoPi * 200.0f * t) +
                          0.18f * std::sin(kTwoPi * 300.0f * t) +
                          0.10f * std::sin(kTwoPi * 500.0f * t) +
                          0.06f * std::sin(kTwoPi * 700.0f * t);

        const float crackle = (flickerAmp < 0.9f) ? crackleHp.process(rng.nextSigned()) * 0.35f : 0.0f;
        buf[i] = hum * flickerAmp + crackle;
    }

    crossfadeToSeamlessLoop(buf, loopLen, fadeLen);
    return finalizeBuffer(buf, 0.48f, 1.4f, true);
}

PcmBuffer synthExitAlarm() {
    constexpr float kLoopSec = 2.0f;
    constexpr float kFadeSec = 0.15f;
    const std::size_t loopLen = static_cast<std::size_t>(kLoopSec * kSampleRateF);
    const std::size_t fadeLen = static_cast<std::size_t>(kFadeSec * kSampleRateF);
    std::vector<float> buf(loopLen + fadeLen, 0.0f);

    Biquad hornBp;
    hornBp.setBandPass(920.0f, 1.1f);

    float phase = 0.0f;
    float phase2 = 0.0f;
    for (std::size_t i = 0; i < buf.size(); ++i) {
        const float t = std::fmod(static_cast<float>(i) / kSampleRateF, kLoopSec);

        // Two-tone industrial bunker warning klaxon: high urgent pulse -> lower menacing tone
        float env = 0.0f;
        float freq = 520.0f;
        if (t < 0.72f) {
            const float u = t / 0.72f;
            freq = 470.0f + 190.0f * smoothStep(0.0f, 0.25f, u) - 40.0f * smoothStep(0.75f, 1.0f, u);
            env = smoothStep(0.0f, 0.05f, u) * (1.0f - smoothStep(0.84f, 1.0f, u));
        } else if (t >= 0.92f && t < 1.62f) {
            const float u = (t - 0.92f) / 0.70f;
            freq = 490.0f - 115.0f * smoothStep(0.0f, 0.35f, u);
            env = smoothStep(0.0f, 0.05f, u) * (1.0f - smoothStep(0.82f, 1.0f, u));
        }

        phase += kTwoPi * freq / kSampleRateF;
        phase2 += kTwoPi * (freq * 1.498f) / kSampleRateF; // slight dissonant industrial fifth

        // Brassy saw-like overtones clipped smoothly
        const float raw = std::sin(phase) +
                          0.55f * std::sin(2.0f * phase) +
                          0.35f * std::sin(3.0f * phase) +
                          0.22f * std::sin(4.0f * phase) +
                          0.28f * std::sin(phase2);

        buf[i] = hornBp.process(std::tanh(raw * 1.6f)) * env;
    }

    applyBunkerSlap(buf, 0.35f, 2400.0f);
    crossfadeToSeamlessLoop(buf, loopLen, fadeLen);
    return finalizeBuffer(buf, 0.85f, 1.8f, true);
}

PcmBuffer synthSentinelStep() {
    constexpr float kDur = 0.44f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x5E4757E9ULL);

    Biquad gritBp;
    gritBp.setBandPass(980.0f, 1.6f);
    Biquad servoBp;
    servoBp.setBandPass(620.0f, 4.5f);

    float subPhase = 0.0f;
    float servoPhase = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Hydraulic pre-step servo whine
        float servo = 0.0f;
        if (t < 0.07f) {
            const float u = t / 0.07f;
            servoPhase += kTwoPi * (230.0f + 130.0f * u) / kSampleRateF;
            servo = std::sin(servoPhase) * 0.22f * std::sin(kPi * u);
        }

        // Heavy armored iron stomp at t=0.042s
        float stomp = 0.0f;
        if (t >= 0.042f) {
            const float u = t - 0.042f;
            const float fSub = 31.0f + 86.0f * std::exp(-u * 26.0f);
            subPhase += kTwoPi * fSub / kSampleRateF;
            const float thud = std::sin(subPhase) * attackDecayEnv(u, 0.002f, 11.5f);

            const float ironClang = (std::sin(kTwoPi * 284.0f * u) * 0.42f +
                                     std::sin(kTwoPi * 538.0f * u) * 0.30f +
                                     std::sin(kTwoPi * 1145.0f * u) * 0.20f) * attackDecayEnv(u, 0.001f, 19.0f);

            const float crunch = gritBp.process(white) * 0.55f * attackDecayEnv(u, 0.002f, 20.0f);
            const float hiss = servoBp.process(white) * 0.22f * attackDecayEnv(u - 0.07f, 0.015f, 12.0f);
            stomp = thud * 1.15f + ironClang + crunch + hiss;
        }

        buf[i] = servo + stomp;
    }

    applyBunkerSlap(buf, 0.32f, 2100.0f);
    return finalizeBuffer(buf, 0.92f, 2.0f, false, 0.002f, 0.03f);
}

PcmBuffer synthSentinelGrowl() {
    constexpr float kLoopSec = 1.6f;
    constexpr float kFadeSec = 0.22f;
    const std::size_t loopLen = static_cast<std::size_t>(kLoopSec * kSampleRateF);
    const std::size_t fadeLen = static_cast<std::size_t>(kFadeSec * kSampleRateF);
    std::vector<float> buf(loopLen + fadeLen, 0.0f);

    SynthRng rng(0x5E476400ULL);
    Biquad vocalBp;
    vocalBp.setBandPass(310.0f, 2.4f);

    const float fCore1 = quantizeLoopFreq(56.0f, kLoopSec);
    const float fCore2 = quantizeLoopFreq(59.5f, kLoopSec);
    const float fMod = quantizeLoopFreq(21.0f, kLoopSec);
    const float fSweep = 1.0f / kLoopSec;

    for (std::size_t i = 0; i < buf.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        if ((i % 64) == 0) {
            const float center = 300.0f + 145.0f * std::sin(kTwoPi * fSweep * t);
            vocalBp.setBandPass(center, 2.6f);
        }

        // Corrupted mechanical AI engine growl (FM + subharmonic grit)
        const float fm = 1.9f * std::sin(kTwoPi * fMod * t);
        const float raw = std::sin(kTwoPi * fCore1 * t + fm) +
                          0.75f * std::sin(kTwoPi * fCore2 * t + 0.7f * fm) +
                          0.45f * std::sin(kTwoPi * (fCore1 * 2.0f) * t) +
                          0.30f * white;

        const float growl = vocalBp.process(std::tanh(raw * 2.1f));
        const float sub = 0.42f * std::sin(kTwoPi * fCore1 * t);
        const float servoWhine = 0.06f * std::sin(kTwoPi * quantizeLoopFreq(1280.0f, kLoopSec) * t) *
                                 (0.6f + 0.4f * std::sin(kTwoPi * fSweep * t));

        buf[i] = growl * 0.95f + sub + servoWhine;
    }

    crossfadeToSeamlessLoop(buf, loopLen, fadeLen);
    return finalizeBuffer(buf, 0.82f, 2.0f, true);
}

PcmBuffer synthSentinelAlert() {
    constexpr float kDur = 0.98f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x5E47A1E4ULL);

    Biquad screechBp;
    screechBp.setBandPass(1500.0f, 1.8f);

    float p1 = 0.0f;
    float p2 = 0.0f;
    float pMod = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Piercing electronic target-lock screech with jagged metallic descent
        const float rise = smoothStep(0.0f, 0.14f, t);
        const float drop = smoothStep(0.28f, 0.92f, t);
        const float f1 = 820.0f + 860.0f * rise - 620.0f * drop + 45.0f * std::sin(kTwoPi * 38.0f * t);
        const float f2 = f1 * 1.414f; // tritone lock dissonance

        p1 += kTwoPi * f1 / kSampleRateF;
        p2 += kTwoPi * f2 / kSampleRateF;
        pMod += kTwoPi * (145.0f + 90.0f * rise) / kSampleRateF;

        const float fm = 2.6f * std::sin(pMod);
        const float siren = std::tanh(2.4f * (std::sin(p1 + fm) + 0.72f * std::sin(p2 - 0.6f * fm)));

        if ((i % 48) == 0) {
            screechBp.setBandPass(std::clamp(f1 * 1.15f, 600.0f, 3400.0f), 2.2f);
        }

        const float rasp = screechBp.process(white * std::sin(p1)) * 0.55f;
        const float env = attackDecayEnv(t, 0.008f, 2.5f) * (0.85f + 0.15f * std::sin(kTwoPi * 24.0f * t));
        buf[i] = (siren * 0.85f + rasp) * env;
    }

    applyBunkerSlap(buf, 0.34f, 3200.0f);
    return finalizeBuffer(buf, 0.94f, 2.2f, false, 0.003f, 0.05f);
}

PcmBuffer synthListenerClick() {
    constexpr float kDur = 0.76f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x1157C11CULL);

    // 5 irregular organic echolocation clicks
    struct ClickSpec {
        float timeSec;
        float baseFreq;
        float amp;
    };
    constexpr std::array<ClickSpec, 5> kClicks = {{
        {0.020f, 1720.0f, 0.95f},
        {0.108f, 2140.0f, 0.78f},
        {0.184f, 1890.0f, 1.00f},
        {0.342f, 2320.0f, 0.85f},
        {0.448f, 1640.0f, 0.72f},
    }};

    Biquad form1;
    Biquad form2;
    Biquad form3;
    Biquad wetBp;
    wetBp.setBandPass(2600.0f, 3.0f);

    for (const auto& click : kClicks) {
        form1.reset();
        form2.reset();
        form3.reset();
        form1.setBandPass(click.baseFreq, 11.0f);
        form2.setBandPass(click.baseFreq * 1.68f, 13.0f);
        form3.setBandPass(std::min(click.baseFreq * 2.45f, 7600.0f), 14.0f);

        const std::size_t startIdx = static_cast<std::size_t>(click.timeSec * kSampleRateF);
        const std::size_t len = std::min<std::size_t>(n - startIdx, static_cast<std::size_t>(0.11f * kSampleRateF));

        for (std::size_t j = 0; j < len; ++j) {
            const float u = static_cast<float>(j) / kSampleRateF;
            const float impulse = (j < 6) ? (1.0f - static_cast<float>(j) / 6.0f) : 0.0f;
            const float burst = rng.nextSigned() * attackDecayEnv(u, 0.0003f, 240.0f);
            const float exc = impulse * 2.2f + burst * 0.9f;

            const float resonant = form1.process(exc) * 0.95f +
                                   form2.process(exc) * 0.75f +
                                   form3.process(exc) * 0.55f;

            // Organic throat pop
            const float throatFreq = 260.0f + 240.0f * std::exp(-u * 140.0f);
            const float pop = std::sin(kTwoPi * throatFreq * u) * attackDecayEnv(u, 0.0005f, 110.0f) * 0.35f;

            buf[startIdx + j] += (resonant + pop) * click.amp;
        }
    }

    // Subtle wet breathing undertone connecting the click cluster
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float wet = wetBp.process(rng.nextSigned()) * 0.045f * std::sin(kPi * (t / kDur));
        buf[i] += wet;
    }

    applyBunkerSlap(buf, 0.28f, 3800.0f);
    return finalizeBuffer(buf, 0.84f, 1.7f, false, 0.002f, 0.035f);
}

PcmBuffer synthListenerShriek() {
    constexpr float kDur = 1.18f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x11575441ULL);

    Biquad f1;
    Biquad f2;
    Biquad f3;
    f1.setBandPass(1150.0f, 3.2f);
    f2.setBandPass(2450.0f, 4.0f);
    f3.setBandPass(3750.0f, 4.5f);

    float p1 = 0.0f;
    float p2 = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Erratic agonized pitch contour
        const float rise = smoothStep(0.0f, 0.16f, t);
        const float fall = smoothStep(0.42f, 1.12f, t);
        const float flutter = 75.0f * std::sin(kTwoPi * 33.0f * t) + 38.0f * std::sin(kTwoPi * 57.0f * t);

        const float freq1 = std::max(280.0f, 640.0f + 1120.0f * rise - 680.0f * fall + flutter);
        const float freq2 = freq1 * 1.072f; // harsh minor-second dissonance

        p1 += kTwoPi * freq1 / kSampleRateF;
        p2 += kTwoPi * freq2 / kSampleRateF;

        const float glottal = std::tanh(3.0f * (std::sin(p1 + 0.9f * std::sin(p2)) +
                                                0.75f * std::sin(p2) +
                                                0.45f * white));

        if ((i % 48) == 0) {
            f1.setBandPass(980.0f + 360.0f * rise - 220.0f * fall, 3.0f);
            f2.setBandPass(2250.0f + 540.0f * rise - 400.0f * fall, 3.8f);
        }

        const float scream = f1.process(glottal) * 0.95f +
                             f2.process(glottal) * 0.85f +
                             f3.process(glottal + white * 0.5f) * 0.55f;

        const float env = attackDecayEnv(t, 0.018f, 2.0f) * (1.0f - smoothStep(0.88f, 1.18f, t));
        buf[i] = scream * env;
    }

    applyBunkerSlap(buf, 0.36f, 3400.0f);
    return finalizeBuffer(buf, 0.95f, 2.3f, false, 0.004f, 0.06f);
}

PcmBuffer synthVhsStatic() {
    constexpr float kLoopSec = 1.5f;
    constexpr float kFadeSec = 0.16f;
    const std::size_t loopLen = static_cast<std::size_t>(kLoopSec * kSampleRateF);
    const std::size_t fadeLen = static_cast<std::size_t>(kFadeSec * kSampleRateF);
    std::vector<float> buf(loopLen + fadeLen, 0.0f);

    SynthRng rng(0x74557A71ULL);
    Biquad tapeBp;
    tapeBp.setBandPass(2900.0f, 0.75f);
    Biquad hissHp;
    hissHp.setHighPass(4800.0f, 0.8f);

    const float fHead = quantizeLoopFreq(50.0f, kLoopSec);
    const float fCarrier = quantizeLoopFreq(4600.0f, kLoopSec);

    float burstGain = 1.0f;
    for (std::size_t i = 0; i < buf.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Analog tracking glitch bursts & micro-dropouts
        if ((i % 512) == 0) {
            const float r = rng.nextUnit();
            if (r < 0.07f) {
                burstGain = 2.1f;
            } else if (r < 0.13f) {
                burstGain = 0.28f;
            } else {
                burstGain = 0.85f + 0.3f * rng.nextUnit();
            }
        }

        const float crackle = (rng.nextUnit() > 0.992f) ? rng.nextSigned() * 2.4f : 0.0f;
        const float headHum = 0.14f * std::sin(kTwoPi * fHead * t) +
                              0.08f * std::sin(kTwoPi * (fHead * 2.0f) * t);
        const float carrier = 0.04f * std::sin(kTwoPi * fCarrier * t);

        buf[i] = (tapeBp.process(white) * 0.75f + hissHp.process(white) * 0.32f + crackle) * burstGain +
                 headHum + carrier;
    }

    crossfadeToSeamlessLoop(buf, loopLen, fadeLen);
    return finalizeBuffer(buf, 0.74f, 1.6f, true);
}

PcmBuffer synthJumpscare() {
    constexpr float kDur = 1.45f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0xDEADBEEF666ULL);

    Biquad screamBp;
    screamBp.setBandPass(2100.0f, 1.4f);
    Biquad staticHp;
    staticHp.setHighPass(3000.0f, 0.8f);

    // Dissonant horror cluster (minor seconds + tritones)
    constexpr std::array<float, 7> kCluster = {185.0f, 196.0f, 277.2f, 392.0f, 415.3f, 587.3f, 830.6f};
    std::array<float, 7> phases{};

    float subPhase = 0.0f;
    float shriekPhase = 0.0f;

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // 1. Massive chest-punch sub-bass drop
        const float fSub = 26.0f + 130.0f * std::exp(-t * 14.0f);
        subPhase += kTwoPi * fSub / kSampleRateF;
        const float subDrop = std::tanh(2.5f * std::sin(subPhase)) * attackDecayEnv(t, 0.001f, 2.4f);

        // 2. Screaming dissonant brass/string horror chord
        float chord = 0.0f;
        for (std::size_t k = 0; k < kCluster.size(); ++k) {
            const float wobble = 1.0f + 0.035f * std::sin(kTwoPi * (11.0f + 3.7f * static_cast<float>(k)) * t);
            phases[k] += kTwoPi * (kCluster[k] * wobble) / kSampleRateF;
            chord += std::tanh(2.2f * std::sin(phases[k]) + 0.8f * std::sin(2.0f * phases[k])) * 0.24f;
        }
        const float chordEnv = attackDecayEnv(t, 0.002f, 1.75f);

        // 3. Piercing monster lunge shriek
        const float fShriek = 1420.0f + 680.0f * std::exp(-t * 5.0f) + 140.0f * std::sin(kTwoPi * 41.0f * t);
        shriekPhase += kTwoPi * fShriek / kSampleRateF;
        const float shriek = std::tanh(3.0f * std::sin(shriekPhase + 1.8f * std::sin(kTwoPi * 173.0f * t))) *
                             0.55f * attackDecayEnv(t, 0.003f, 2.2f);

        // 4. White/bandpass shock burst + VHS signal tear in tail
        const float burst = screamBp.process(white) * 1.15f * attackDecayEnv(t, 0.001f, 4.5f) +
                            staticHp.process(white) * 0.45f * smoothStep(0.35f, 1.0f, t) *
                                (1.0f - smoothStep(1.15f, 1.45f, t));

        buf[i] = subDrop * 1.15f + chord * chordEnv + shriek + burst;
    }

    return finalizeBuffer(buf, 0.98f, 2.8f, false, 0.0015f, 0.07f);
}

PcmBuffer synthUiClick() {
    constexpr float kDur = 0.072f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x01C11C01ULL);

    Biquad hp;
    hp.setHighPass(1900.0f, 0.9f);

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float tick = hp.process(rng.nextSigned()) * 0.65f * attackDecayEnv(t, 0.0005f, 240.0f);
        const float blip = (std::sin(kTwoPi * 920.0f * t) + 0.25f * std::sin(kTwoPi * 1840.0f * t)) *
                           0.75f * attackDecayEnv(t, 0.0015f, 75.0f);
        buf[i] = tick + blip;
    }

    return finalizeBuffer(buf, 0.68f, 1.2f, false, 0.0008f, 0.008f);
}

PcmBuffer synthRadioClickOn() {
    constexpr float kDur = 0.145f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x52AD1001ULL);

    Biquad radioBp;
    radioBp.setBandPass(1650.0f, 1.35f);
    Biquad clickHp;
    clickHp.setHighPass(2100.0f, 0.9f);

    float chirpPhase = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Crisp PTT switch mechanical detent click
        const float mechClick = (clickHp.process(white) * 0.95f +
                                 0.45f * std::sin(kTwoPi * 2650.0f * t) +
                                 0.35f * std::sin(kTwoPi * 1120.0f * t)) *
                                attackDecayEnv(t, 0.0006f, 185.0f);

        // Short analog carrier squelch burst
        float squelch = 0.0f;
        if (t >= 0.008f) {
            const float u = t - 0.008f;
            const float squelchEnv = smoothStep(0.0f, 0.006f, u) * std::exp(-u * 26.0f);
            squelch = std::tanh(radioBp.process(white) * 2.2f) * 0.68f * squelchEnv;
        }

        // Brief upward keying carrier chirp
        float chirp = 0.0f;
        if (t >= 0.014f && t < 0.072f) {
            const float u = (t - 0.014f) / 0.058f;
            const float freq = 1120.0f + 460.0f * smoothStep(0.0f, 1.0f, u);
            chirpPhase += kTwoPi * freq / kSampleRateF;
            const float env = std::sin(kPi * u);
            chirp = (std::sin(chirpPhase) + 0.25f * std::sin(2.0f * chirpPhase)) * 0.42f * env;
        }

        buf[i] = mechClick + squelch + chirp;
    }

    return finalizeBuffer(buf, 0.78f, 1.6f, false, 0.001f, 0.012f);
}

PcmBuffer synthRadioClickOff() {
    constexpr float kDur = 0.175f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x52AD1002ULL);

    Biquad radioBp;
    radioBp.setBandPass(1850.0f, 1.25f);
    Biquad releaseHp;
    releaseHp.setHighPass(1800.0f, 0.9f);

    float dropPhase = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Short descending roger-off chirp
        float chirp = 0.0f;
        if (t >= 0.004f && t < 0.052f) {
            const float u = (t - 0.004f) / 0.048f;
            const float freq = 1440.0f - 480.0f * smoothStep(0.0f, 1.0f, u);
            dropPhase += kTwoPi * freq / kSampleRateF;
            chirp = std::sin(dropPhase) * 0.42f * std::sin(kPi * u);
        }

        // Classic analog squelch tail ("kssshk")
        const float squelchEnv = smoothStep(0.0f, 0.010f, t) * (1.0f - smoothStep(0.075f, 0.145f, t));
        const float squelch = std::tanh(radioBp.process(white) * 2.4f) * 0.72f * squelchEnv;

        // Mechanical switch release snap near tail
        const float relEnv = attackDecayEnv(t - 0.105f, 0.0007f, 195.0f);
        const float releaseClick = (releaseHp.process(white) * 0.8f +
                                    0.45f * std::sin(kTwoPi * 940.0f * t) +
                                    0.30f * std::sin(kTwoPi * 2240.0f * t)) * relEnv;

        buf[i] = chirp + squelch + releaseClick;
    }

    return finalizeBuffer(buf, 0.76f, 1.6f, false, 0.001f, 0.015f);
}

PcmBuffer synthRadioPing() {
    constexpr float kDur = 0.42f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x52AD1003ULL);

    Biquad radioBp;
    radioBp.setBandPass(1550.0f, 0.95f);
    Biquad hissBp;
    hissBp.setBandPass(2300.0f, 1.5f);

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Initial clean digital squelch gate
        const float gateNoise = hissBp.process(white) * 0.28f * attackDecayEnv(t, 0.001f, 52.0f);

        // Two-step clean military telemetry ping (1320 Hz -> 1760 Hz)
        float tone = 0.0f;
        if (t >= 0.014f && t < 0.140f) {
            const float u = t - 0.014f;
            const float env = attackDecayEnv(u, 0.0025f, 18.0f) * (1.0f - smoothStep(0.105f, 0.126f, u));
            tone += (std::sin(kTwoPi * 1320.0f * u) + 0.22f * std::sin(kTwoPi * 2640.0f * u)) * env;
        }
        if (t >= 0.118f) {
            const float u = t - 0.118f;
            const float env = attackDecayEnv(u, 0.0025f, 10.5f);
            tone += (std::sin(kTwoPi * 1760.0f * u) + 0.18f * std::sin(kTwoPi * 3520.0f * u)) * env * 1.15f;
        }

        // Subtle radio floor hiss during transmission
        const float floorHiss = hissBp.process(white) * 0.055f * (1.0f - smoothStep(0.32f, 0.42f, t));
        buf[i] = gateNoise + radioBp.process(tone) * 1.05f + floorHiss;
    }

    applyBunkerSlap(buf, 0.14f, 3000.0f);
    return finalizeBuffer(buf, 0.84f, 1.3f, false, 0.0015f, 0.025f);
}

PcmBuffer synthMimicFakePing() {
    constexpr float kDur = 0.49f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x3131CF09ULL);

    Biquad radioBp;
    radioBp.setBandPass(1520.0f, 1.0f);
    Biquad crackleHp;
    crackleHp.setHighPass(2600.0f, 1.1f);

    float p1 = 0.0f;
    float p2 = 0.0f;
    float pGhost = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Slightly dirtier static onset
        const float gateNoise = crackleHp.process(white) * 0.34f * attackDecayEnv(t, 0.001f, 38.0f);

        // Uncanny warbled imitation of RadioPing: slight tape sag + 17 Hz flutter + detuned phantom tone
        const float wobble = 1.0f - 0.032f * smoothStep(0.05f, 0.42f, t) +
                             0.018f * std::sin(kTwoPi * 17.5f * t) +
                             0.009f * std::sin(kTwoPi * 41.0f * t);

        float tone = 0.0f;
        if (t >= 0.014f && t < 0.155f) {
            const float u = t - 0.014f;
            p1 += kTwoPi * (1312.0f * wobble) / kSampleRateF;
            const float env = attackDecayEnv(u, 0.003f, 15.0f) * (1.0f - smoothStep(0.115f, 0.141f, u));
            tone += (std::sin(p1) + 0.28f * std::sin(2.0f * p1)) * env;
        }
        if (t >= 0.125f) {
            const float u = t - 0.125f;
            const float sag = 1.0f - 0.055f * smoothStep(0.0f, 0.34f, u);
            p2 += kTwoPi * (1738.0f * wobble * sag) / kSampleRateF;
            pGhost += kTwoPi * (1685.0f * wobble * sag) / kSampleRateF; // eerie beating minor-second shadow
            const float env = attackDecayEnv(u, 0.003f, 8.2f);
            const float ring = 0.84f + 0.16f * std::sin(kTwoPi * 36.0f * t);
            tone += (std::sin(p2) + 0.42f * std::sin(pGhost) + 0.22f * std::sin(2.0f * p2)) * env * ring;
        }

        // Distinct VHS static crackle tear at the end of the fake ping
        float tailStatic = 0.0f;
        if (t >= 0.31f) {
            const float u = (t - 0.31f) / 0.18f;
            const float spike = (rng.nextUnit() > 0.965f) ? 2.6f : 0.75f;
            tailStatic = crackleHp.process(white) * spike * 0.32f * std::sin(kPi * std::clamp(u, 0.0f, 1.0f));
        }

        buf[i] = gateNoise + radioBp.process(tone) * 1.05f + tailStatic;
    }

    applyBunkerSlap(buf, 0.20f, 2700.0f);
    return finalizeBuffer(buf, 0.84f, 1.55f, false, 0.0015f, 0.030f);
}

PcmBuffer synthMimicStaticVoice() {
    constexpr float kDur = 1.85f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x3131C57AULL);

    Biquad f1;
    Biquad f2;
    Biquad f3;
    Biquad radioBp;
    Biquad crackleHp;
    f1.setBandPass(520.0f, 4.2f);
    f2.setBandPass(1450.0f, 5.0f);
    f3.setBandPass(2650.0f, 5.5f);
    radioBp.setBandPass(1350.0f, 0.85f);
    crackleHp.setHighPass(2900.0f, 0.9f);

    struct SyllableSpec {
        float start;
        float len;
        float pitchStart;
        float pitchEnd;
        float form1;
        float form2;
        float amp;
    };
    constexpr std::array<SyllableSpec, 4> kSyllables = {{
        {0.08f, 0.30f, 146.0f, 132.0f, 490.0f, 1780.0f, 0.90f},
        {0.46f, 0.24f, 152.0f, 138.0f, 640.0f, 1240.0f, 0.78f},
        {0.82f, 0.34f, 138.0f, 118.0f, 430.0f, 1620.0f, 0.95f},
        {1.24f, 0.28f, 128.0f, 108.0f, 560.0f, 1360.0f, 0.82f},
    }};

    float glottalPhase = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        float env = 0.0f;
        float pitch = 135.0f;
        float targetF1 = 520.0f;
        float targetF2 = 1450.0f;

        for (const auto& s : kSyllables) {
            if (t >= s.start && t < s.start + s.len) {
                const float u = (t - s.start) / s.len;
                const float sEnv = std::pow(std::sin(kPi * u), 0.75f) * s.amp;
                if (sEnv > env) {
                    env = sEnv;
                    pitch = s.pitchStart + (s.pitchEnd - s.pitchStart) * u;
                    targetF1 = s.form1 + 65.0f * std::sin(kTwoPi * 3.5f * u);
                    targetF2 = s.form2 - 110.0f * u;
                }
            }
        }

        if ((i % 32) == 0) {
            f1.setBandPass(targetF1, 4.4f);
            f2.setBandPass(targetF2, 5.2f);
            f3.setBandPass(2550.0f + 220.0f * std::sin(kTwoPi * 2.2f * t), 5.6f);
        }

        // VHS pitch wobble on ghostly glottal pulse + whispered breath excitation
        const float wobble = 1.0f + 0.025f * std::sin(kTwoPi * 6.2f * t) + 0.012f * std::sin(kTwoPi * 19.0f * t);
        glottalPhase += kTwoPi * (pitch * wobble) / kSampleRateF;
        const float glottal = std::tanh(2.1f * (std::sin(glottalPhase) +
                                                0.62f * std::sin(2.0f * glottalPhase) +
                                                0.38f * std::sin(3.0f * glottalPhase) +
                                                0.22f * std::sin(4.0f * glottalPhase)));
        const float exc = (glottal * 0.42f + white * 0.78f) * env;

        const float speech = f1.process(exc) * 1.10f +
                             f2.process(exc) * 0.85f +
                             f3.process(exc) * 0.45f;

        // Eerie faint 38 Hz ring-mod + analog radio coloration
        const float uncanny = speech * (0.82f + 0.18f * std::sin(kTwoPi * 38.0f * t));

        // Radio noise bed + VHS crackle tail
        const float tailBoost = smoothStep(1.42f, 1.62f, t) * (1.0f - smoothStep(1.74f, 1.85f, t));
        const float crackle = (rng.nextUnit() > 0.978f) ? (rng.nextSigned() * 1.9f) : 0.0f;
        const float radioBed = crackleHp.process(white) * (0.06f + 0.24f * tailBoost) + crackle * (0.09f + 0.22f * tailBoost);

        buf[i] = radioBp.process(uncanny) * 1.25f + radioBed;
    }

    applyBunkerSlap(buf, 0.28f, 2600.0f);
    return finalizeBuffer(buf, 0.82f, 1.7f, false, 0.010f, 0.06f);
}

PcmBuffer synthDistressBeep() {
    constexpr float kDur = 0.62f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0xD1574E55ULL);

    Biquad beepBp;
    beepBp.setBandPass(2100.0f, 1.4f);

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Urgent double biometric distress beacon beep (2040 Hz + 2040 Hz)
        float beep = 0.0f;
        if (t >= 0.020f && t < 0.185f) {
            const float u = t - 0.020f;
            const float env = smoothStep(0.0f, 0.004f, u) * (1.0f - smoothStep(0.145f, 0.165f, u));
            beep += (std::sin(kTwoPi * 2040.0f * u) + 0.24f * std::sin(kTwoPi * 4080.0f * u) +
                     0.12f * std::sin(kTwoPi * 1020.0f * u)) * env;
        }
        if (t >= 0.245f && t < 0.430f) {
            const float u = t - 0.245f;
            const float env = smoothStep(0.0f, 0.004f, u) * (1.0f - smoothStep(0.160f, 0.185f, u));
            beep += (std::sin(kTwoPi * 2040.0f * u) + 0.26f * std::sin(kTwoPi * 4080.0f * u) +
                     0.14f * std::sin(kTwoPi * 1020.0f * u)) * env * 1.05f;
        }

        const float click = beepBp.process(white) * 0.18f *
                            (attackDecayEnv(t - 0.020f, 0.0005f, 160.0f) +
                             attackDecayEnv(t - 0.245f, 0.0005f, 160.0f));
        buf[i] = beep * 0.88f + click;
    }

    applyBunkerSlap(buf, 0.20f, 3400.0f);
    return finalizeBuffer(buf, 0.82f, 1.35f, false, 0.0015f, 0.025f);
}

PcmBuffer synthReviveComplete() {
    constexpr float kDur = 0.96f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x4E717E01ULL);

    Biquad hissHp;
    hissHp.setHighPass(2400.0f, 0.9f);
    Biquad warmLp;
    warmLp.setLowPass(3200.0f, 0.75f);

    float chargePhase = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Pneumatic med-injector release hiss + crisp mechanical pulse
        const float hiss = hissHp.process(white) * 0.42f * attackDecayEnv(t, 0.006f, 12.0f);
        const float thump = std::sin(kTwoPi * 125.0f * t) * 0.55f * attackDecayEnv(t - 0.018f, 0.002f, 28.0f);

        // Rising defibrillator/stabilizer charge sweep
        float charge = 0.0f;
        if (t >= 0.01f && t < 0.24f) {
            const float u = (t - 0.01f) / 0.23f;
            chargePhase += kTwoPi * (320.0f + 560.0f * u * u) / kSampleRateF;
            charge = std::sin(chargePhase) * 0.28f * std::sin(kPi * u);
        }

        // Warm reassuring ascending stabilizing triad (G4 -> B4 -> D5 -> G5)
        float chime = 0.0f;
        if (t >= 0.16f) {
            const float u = t - 0.16f;
            const float e1 = attackDecayEnv(u, 0.008f, 4.8f);
            const float e2 = attackDecayEnv(u - 0.075f, 0.008f, 4.2f);
            const float e3 = attackDecayEnv(u - 0.150f, 0.008f, 3.6f);
            chime = (std::sin(kTwoPi * 392.00f * u) + 0.22f * std::sin(kTwoPi * 784.00f * u)) * 0.42f * e1 +
                    (std::sin(kTwoPi * 493.88f * u) + 0.18f * std::sin(kTwoPi * 987.77f * u)) * 0.44f * e2 +
                    (std::sin(kTwoPi * 587.33f * u) + 0.35f * std::sin(kTwoPi * 783.99f * u)) * 0.52f * e3;
        }

        buf[i] = hiss + thump + charge + warmLp.process(chime);
    }

    applyBunkerSlap(buf, 0.24f, 3200.0f);
    return finalizeBuffer(buf, 0.86f, 1.35f, false, 0.002f, 0.050f);
}

PcmBuffer synthDualConsoleLock() {
    constexpr float kDur = 0.68f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0xD0A1C045ULL);

    Biquad metalBp;
    metalBp.setBandPass(840.0f, 2.3f);

    float subPhase = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Heavy magnetic relay solenoid throw
        const float subFreq = 46.0f + 98.0f * std::exp(-t * 26.0f);
        subPhase += kTwoPi * subFreq / kSampleRateF;
        const float solenoid = std::sin(subPhase) * 0.95f * attackDecayEnv(t, 0.0015f, 16.0f);

        // Metallic locking bar clank
        const float clankEnv = attackDecayEnv(t - 0.012f, 0.001f, 24.0f);
        const float clank = (metalBp.process(white) * 0.95f +
                             0.48f * std::sin(kTwoPi * 318.0f * t) +
                             0.36f * std::sin(kTwoPi * 684.0f * t) +
                             0.24f * std::sin(kTwoPi * 1290.0f * t)) * clankEnv;

        // Secondary latch seat + two-step relay lock confirmation tones
        float tones = 0.0f;
        if (t >= 0.095f && t < 0.255f) {
            const float u = t - 0.095f;
            tones += (std::sin(kTwoPi * 540.0f * u) + 0.25f * std::sin(kTwoPi * 1080.0f * u)) *
                     0.52f * attackDecayEnv(u, 0.002f, 18.0f);
        }
        if (t >= 0.220f) {
            const float u = t - 0.220f;
            tones += (std::sin(kTwoPi * 810.0f * u) + 0.22f * std::sin(kTwoPi * 1620.0f * u)) *
                     0.64f * attackDecayEnv(u, 0.002f, 9.5f);
        }

        buf[i] = solenoid + clank * 0.85f + tones;
    }

    applyBunkerSlap(buf, 0.26f, 2600.0f);
    return finalizeBuffer(buf, 0.88f, 1.75f, false, 0.0015f, 0.035f);
}

PcmBuffer synthVaultOpen() {
    constexpr float kDur = 1.85f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x7A0170BEULL);

    Biquad grindBp;
    grindBp.setBandPass(260.0f, 2.2f);
    Biquad hissHp;
    hissHp.setHighPass(2100.0f, 0.85f);
    Biquad lowLp;
    lowLp.setLowPass(145.0f, 0.8f);
    Biquad boltBp;
    boltBp.setBandPass(640.0f, 2.5f);

    float rumblePhase = 0.0f;
    float gearPhase = 0.0f;
    float stopPhase = 0.0f;

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // 1. Triple heavy steel locking-bar unlatch clanks (t = 0.01s, 0.13s, 0.25s)
        float bolts = 0.0f;
        constexpr std::array<float, 3> kBoltTimes = {0.010f, 0.130f, 0.250f};
        for (std::size_t b = 0; b < kBoltTimes.size(); ++b) {
            if (t >= kBoltTimes[b]) {
                const float u = t - kBoltTimes[b];
                const float pitchMul = 1.0f + 0.11f * static_cast<float>(b);
                const float env = attackDecayEnv(u, 0.0012f, 22.0f);
                bolts += (boltBp.process(white) * 0.65f +
                          0.52f * std::sin(kTwoPi * 168.0f * pitchMul * u) +
                          0.34f * std::sin(kTwoPi * 442.0f * pitchMul * u) +
                          0.22f * std::sin(kTwoPi * 960.0f * pitchMul * u)) * env * 0.72f;
            }
        }

        // 2. Pressurized vault seal air decompression hiss
        float hiss = 0.0f;
        if (t >= 0.22f && t < 0.92f) {
            const float u = t - 0.22f;
            hiss = hissHp.process(white) * 0.42f * attackDecayEnv(u, 0.018f, 4.2f);
        }

        // 3. Massive grinding steel door mechanism & deep floor vibration
        float grind = 0.0f;
        if (t >= 0.32f && t < 1.56f) {
            const float u = (t - 0.32f) / 1.24f;
            const float env = smoothStep(0.0f, 0.12f, u) * (1.0f - smoothStep(0.86f, 1.0f, u));
            if ((i % 64) == 0) {
                grindBp.setBandPass(210.0f + 165.0f * std::sin(kPi * u), 2.4f);
            }
            const float gearFreq = 92.0f + 38.0f * std::sin(kPi * u) + 12.0f * std::sin(kTwoPi * 9.5f * t);
            gearPhase += kTwoPi * gearFreq / kSampleRateF;
            const float gearGroan = std::tanh(2.4f * (std::sin(gearPhase) + 0.5f * std::sin(2.0f * gearPhase))) * 0.30f;

            rumblePhase += kTwoPi * (44.0f + 9.0f * std::sin(kTwoPi * 2.4f * t)) / kSampleRateF;
            const float rumble = lowLp.process(white * 0.85f + std::sin(rumblePhase) * 0.75f) * 0.78f;

            const float chatter = 0.78f + 0.22f * std::sin(kTwoPi * 13.0f * t);
            grind = (grindBp.process(white) * 0.72f * chatter + gearGroan + rumble) * env;
        }

        // 4. Heavy bulkhead end-stop impact
        float stopThud = 0.0f;
        if (t >= 1.50f) {
            const float u = t - 1.50f;
            const float fStop = 32.0f + 84.0f * std::exp(-u * 22.0f);
            stopPhase += kTwoPi * fStop / kSampleRateF;
            stopThud = (std::sin(stopPhase) * 1.10f +
                        0.40f * std::sin(kTwoPi * 218.0f * u) +
                        0.25f * std::sin(kTwoPi * 485.0f * u)) * attackDecayEnv(u, 0.002f, 10.5f);
        }

        buf[i] = bolts + hiss + grind + stopThud * 0.85f;
    }

    applyBunkerSlap(buf, 0.38f, 2100.0f);
    return finalizeBuffer(buf, 0.92f, 1.95f, false, 0.002f, 0.060f);
}

PcmBuffer synthLoreTapeStatic() {
    // ~1.45s analog VHS/cassette transport click + band-limited hiss + garbled formant bursts + rewind blip
    constexpr float kDur = 1.45f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x104E7A9EULL);

    Biquad hissBp;
    hissBp.setBandPass(1450.0f, 0.75f);
    Biquad clickHp;
    clickHp.setHighPass(1850.0f, 0.9f);
    Biquad crinkleBp;
    crinkleBp.setBandPass(3200.0f, 2.6f);

    float rewindPhase = 0.0f;
    float formantPhase1 = 0.0f;
    float formantPhase2 = 0.0f;
    float formantPhase3 = 0.0f;

    // Three eerie garbled reversed-speech / numbers-station formant syllables
    struct Burst {
        float start;
        float len;
        float baseF1;
        float baseF2;
    };
    constexpr std::array<Burst, 3> kBursts = {{
        {0.20f, 0.24f, 410.0f, 1180.0f},
        {0.56f, 0.28f, 365.0f, 1060.0f},
        {0.92f, 0.20f, 455.0f, 1290.0f}
    }};

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // 1. Crisp VHS transport latch / CRT relay snap (0.00..0.12s)
        const float clickEnv = attackDecayEnv(t, 0.0008f, 88.0f);
        const float click = (clickHp.process(white) * 0.85f +
                             0.42f * std::sin(kTwoPi * 1820.0f * t) +
                             0.25f * std::sin(kTwoPi * 940.0f * t)) * clickEnv;

        // 2. Band-limited analog tape hiss + faint 50 Hz European mains hum (0.08..1.20s)
        float tapeBed = 0.0f;
        if (t >= 0.06f && t < 1.24f) {
            const float u = (t - 0.06f) / 1.18f;
            const float env = smoothStep(0.0f, 0.08f, u) * (1.0f - smoothStep(0.88f, 1.0f, u));
            const float dropout = (std::sin(kTwoPi * 11.3f * t) * std::sin(kTwoPi * 6.7f * t + 0.8f) > 0.68f)
                ? 0.35f : 1.0f;
            const float crackle = (rng.nextUnit() > 0.992f) ? (crinkleBp.process(white) * 1.6f) : 0.0f;
            const float hum50 = 0.09f * std::sin(kTwoPi * 50.0f * t) + 0.04f * std::sin(kTwoPi * 100.0f * t);
            tapeBed = (hissBp.process(white) * 0.55f + crackle + hum50) * env * dropout;
        }

        // 3. Warped wow/flutter garbled formant bursts
        float formant = 0.0f;
        const float wow = 1.0f + 0.065f * std::sin(kTwoPi * 4.4f * t) + 0.025f * std::sin(kTwoPi * 13.1f * t);
        for (const auto& b : kBursts) {
            if (t >= b.start && t < b.start + b.len) {
                const float u = (t - b.start) / b.len;
                const float env = std::sin(kPi * u) * (0.72f + 0.28f * std::sin(kTwoPi * 24.0f * u));
                formantPhase1 += kTwoPi * (b.baseF1 * wow) / kSampleRateF;
                formantPhase2 += kTwoPi * (b.baseF2 * wow) / kSampleRateF;
                formantPhase3 += kTwoPi * (2240.0f * wow) / kSampleRateF;
                const float voice = std::tanh(1.8f * (std::sin(formantPhase1) * 0.55f +
                                                      std::sin(formantPhase2) * 0.35f +
                                                      std::sin(formantPhase3) * 0.16f));
                formant += voice * 0.34f * env;
            }
        }

        // 4. Faint upward tape-rewind whine + soft stop thud (1.14..1.45s)
        float rewind = 0.0f;
        if (t >= 1.14f && t < 1.37f) {
            const float u = (t - 1.14f) / 0.23f;
            const float env = smoothStep(0.0f, 0.15f, u) * (1.0f - smoothStep(0.78f, 1.0f, u));
            const float freq = 720.0f + 1630.0f * (u * u);
            rewindPhase += kTwoPi * freq / kSampleRateF;
            rewind = (std::sin(rewindPhase) * 0.20f + std::sin(2.0f * rewindPhase) * 0.06f) * env;
        }
        float stopThud = 0.0f;
        if (t >= 1.35f) {
            const float u = t - 1.35f;
            stopThud = (std::sin(kTwoPi * 112.0f * u) * 0.55f +
                        0.28f * clickHp.process(white)) * attackDecayEnv(u, 0.002f, 38.0f);
        }

        buf[i] = click * 0.90f + tapeBed + formant + rewind + stopThud * 0.65f;
    }

    applyBunkerSlap(buf, 0.20f, 2400.0f);
    return finalizeBuffer(buf, 0.74f, 1.45f, false, 0.002f, 0.030f);
}

PcmBuffer synthLoreDistantMorse() {
    // ~2.48s eerie hollow muffled bunker-pipe telemetry Morse repeating "N U L L"
    // N (-.), U (..-), L (.-..), L (.-..)
    constexpr float kDur = 2.48f;
    const std::size_t n = static_cast<std::size_t>(kDur * kSampleRateF);
    std::vector<float> buf(n, 0.0f);
    SynthRng rng(0x4E554C4C0004ULL);

    struct MorsePulse {
        float start;
        float len;
    };
    constexpr std::array<MorsePulse, 13> kNullMorse = {{
        // N: - .
        {0.080f, 0.174f}, {0.312f, 0.058f},
        // U: . . -
        {0.525f, 0.058f}, {0.641f, 0.058f}, {0.757f, 0.174f},
        // L: . - . .
        {1.086f, 0.058f}, {1.202f, 0.174f}, {1.434f, 0.058f}, {1.550f, 0.058f},
        // L: . - . .
        {1.763f, 0.058f}, {1.879f, 0.174f}, {2.111f, 0.058f}, {2.227f, 0.058f}
    }};

    Biquad pipeBp;
    pipeBp.setBandPass(920.0f, 1.6f);
    Biquad roomLp;
    roomLp.setLowPass(1350.0f, 0.8f);

    float carrierPhase = 0.0f;
    float subPhase = 0.0f;
    float overtonePhase = 0.0f;

    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kSampleRateF;
        const float white = rng.nextSigned();

        // Evaluate smooth 6ms cosine-ramped Morse gate
        float gate = 0.0f;
        for (const auto& p : kNullMorse) {
            if (t >= p.start && t <= p.start + p.len) {
                const float local = t - p.start;
                constexpr float kRamp = 0.006f;
                float g = 1.0f;
                if (local < kRamp) {
                    const float u = local / kRamp;
                    g = 0.5f - 0.5f * std::cos(kPi * u);
                } else if (local > p.len - kRamp) {
                    const float u = (p.len - local) / kRamp;
                    g = 0.5f - 0.5f * std::cos(kPi * u);
                }
                gate = std::max(gate, g);
                break;
            }
        }

        // Slightly unstable hollow bunker radio carrier (~840 Hz + 420 Hz sub + 1680 Hz pipe ring)
        const float drift = 1.0f + 0.0038f * std::sin(kTwoPi * 1.9f * t) + 0.0018f * std::sin(kTwoPi * 6.3f * t);
        carrierPhase += kTwoPi * (840.0f * drift) / kSampleRateF;
        subPhase += kTwoPi * (420.0f * drift) / kSampleRateF;
        overtonePhase += kTwoPi * (1680.0f * drift) / kSampleRateF;

        const float tone = (std::sin(carrierPhase) * 0.76f +
                            std::sin(subPhase) * 0.24f +
                            std::sin(overtonePhase) * 0.09f) * gate;

        // Subtle eerie distant bunker pipe room-tone & intermittent radio static crackle
        const float bedEnv = smoothStep(0.0f, 0.14f, t) * (1.0f - smoothStep(2.26f, kDur, t));
        const float crackle = (rng.nextUnit() > 0.994f) ? (white * 0.55f) : 0.0f;
        const float roomTone = (pipeBp.process(white) * 0.18f + crackle * 0.35f) * bedEnv;

        buf[i] = roomLp.process(tone * 0.92f + roomTone);
    }

    applyBunkerSlap(buf, 0.44f, 1850.0f);
    return finalizeBuffer(buf, 0.78f, 1.35f, false, 0.015f, 0.12f);
}

uint16_t readLe16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) |
                                 (static_cast<uint16_t>(p[1]) << 8u));
}

uint32_t readLe32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

bool tryLoadWavFile(const std::filesystem::path& path, PcmBuffer& outBuffer) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return false;
    }

    const std::uintmax_t fileSize = std::filesystem::file_size(path, ec);
    constexpr std::uintmax_t kMaxFileBytes = 64ULL * 1024ULL * 1024ULL;
    if (ec || fileSize < 44ULL || fileSize > kMaxFileBytes) {
        return false;
    }

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }

    std::vector<uint8_t> bytes(static_cast<std::size_t>(fileSize));
    if (!file.read(reinterpret_cast<char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()))) {
        return false;
    }

    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        return false;
    }

    bool hasFmt = false;
    uint16_t audioFormat = 0;
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;

    bool hasData = false;
    std::size_t dataOffset = 0;
    std::size_t dataSize = 0;

    std::size_t offset = 12;
    while (offset + 8 <= bytes.size()) {
        const uint8_t* hdr = bytes.data() + offset;
        const uint32_t chunkSize = readLe32(hdr + 4);
        offset += 8;
        if (chunkSize > bytes.size() - offset) {
            return false;
        }

        if (std::memcmp(hdr, "fmt ", 4) == 0) {
            if (chunkSize < 16u) {
                return false;
            }
            const uint8_t* fmt = bytes.data() + offset;
            audioFormat = readLe16(fmt + 0);
            channels = readLe16(fmt + 2);
            sampleRate = readLe32(fmt + 4);
            bitsPerSample = readLe16(fmt + 14);
            // Support WAVE_FORMAT_EXTENSIBLE (0xFFFE) with PCM (1) or IEEE float (3) SubFormat.
            if (audioFormat == 0xFFFEu && chunkSize >= 40u) {
                audioFormat = readLe16(fmt + 24);
            }
            hasFmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            dataOffset = offset;
            dataSize = static_cast<std::size_t>(chunkSize);
            hasData = true;
        }

        offset += static_cast<std::size_t>(chunkSize);
        if ((chunkSize & 1u) != 0u && offset < bytes.size()) {
            ++offset; // RIFF chunks are 2-byte aligned.
        }
    }

    if (!hasFmt || !hasData || channels == 0u || channels > 16u ||
        sampleRate < 4000u || sampleRate > 192000u) {
        return false;
    }

    const bool isPcm = (audioFormat == 1u) &&
                       (bitsPerSample == 8u || bitsPerSample == 16u ||
                        bitsPerSample == 24u || bitsPerSample == 32u);
    const bool isFloat32 = (audioFormat == 3u) && (bitsPerSample == 32u);
    if (!isPcm && !isFloat32) {
        return false;
    }

    const std::size_t bytesPerSample = static_cast<std::size_t>(bitsPerSample / 8u);
    const std::size_t frameStride = bytesPerSample * static_cast<std::size_t>(channels);
    if (frameStride == 0u || dataSize < frameStride) {
        return false;
    }

    const std::size_t frameCount = dataSize / frameStride;
    constexpr std::size_t kMaxFrames = 48000ULL * 120ULL;
    if (frameCount == 0u || frameCount > kMaxFrames) {
        return false;
    }

    outBuffer.sampleRate = static_cast<int>(sampleRate);
    outBuffer.channels = 1;
    outBuffer.samples.resize(frameCount);

    const uint8_t* pcm = bytes.data() + dataOffset;
    const float invChannels = 1.0f / static_cast<float>(channels);

    for (std::size_t f = 0; f < frameCount; ++f) {
        float mono = 0.0f;
        const uint8_t* framePtr = pcm + f * frameStride;
        for (std::size_t c = 0; c < static_cast<std::size_t>(channels); ++c) {
            const uint8_t* sp = framePtr + c * bytesPerSample;
            float s = 0.0f;
            if (isFloat32) {
                const uint32_t raw = readLe32(sp);
                std::memcpy(&s, &raw, sizeof(float));
            } else if (bitsPerSample == 8u) {
                s = (static_cast<float>(sp[0]) - 128.0f) / 128.0f;
            } else if (bitsPerSample == 16u) {
                const int16_t v = static_cast<int16_t>(readLe16(sp));
                s = static_cast<float>(v) / 32768.0f;
            } else if (bitsPerSample == 24u) {
                int32_t v = static_cast<int32_t>(sp[0]) |
                            (static_cast<int32_t>(sp[1]) << 8) |
                            (static_cast<int32_t>(sp[2]) << 16);
                if ((v & 0x00800000) != 0) {
                    v |= static_cast<int32_t>(0xFF000000u);
                }
                s = static_cast<float>(v) / 8388608.0f;
            } else if (bitsPerSample == 32u) {
                const int32_t v = static_cast<int32_t>(readLe32(sp));
                s = static_cast<float>(static_cast<double>(v) / 2147483648.0);
            }
            if (std::isfinite(s)) {
                mono += s;
            }
        }
        mono = std::clamp(mono * invChannels, -1.0f, 1.0f);
        const long val = std::lround(mono * 32767.0f);
        outBuffer.samples[f] = static_cast<int16_t>(std::clamp<long>(val, -32767L, 32767L));
    }

    return true;
}

} // namespace

const char* soundIdToFilename(SoundId id) {
    switch (id) {
        case SoundId::FootstepWalk:    return "footstep_walk.wav";
        case SoundId::FootstepSprint:  return "footstep_sprint.wav";
        case SoundId::FootstepCrouch:  return "footstep_crouch.wav";
        case SoundId::HeavyBreathing:  return "heavy_breathing.wav";
        case SoundId::Heartbeat:       return "heartbeat.wav";
        case SoundId::FlashlightClick: return "flashlight_click.wav";
        case SoundId::GlowstickSnap:   return "glowstick_snap.wav";
        case SoundId::ItemPickup:      return "item_pickup.wav";
        case SoundId::CorePickup:      return "core_pickup.wav";
        case SoundId::DoorOpen:        return "door_open.wav";
        case SoundId::DoorSlam:        return "door_slam.wav";
        case SoundId::DoorBash:        return "door_bash.wav";
        case SoundId::LockerUse:       return "locker_use.wav";
        case SoundId::AmbientDrone:    return "ambient_drone.wav";
        case SoundId::LightHum:        return "light_hum.wav";
        case SoundId::ExitAlarm:       return "exit_alarm.wav";
        case SoundId::SentinelStep:    return "sentinel_step.wav";
        case SoundId::SentinelGrowl:   return "sentinel_growl.wav";
        case SoundId::SentinelAlert:   return "sentinel_alert.wav";
        case SoundId::ListenerClick:   return "listener_click.wav";
        case SoundId::ListenerShriek:  return "listener_shriek.wav";
        case SoundId::VhsStatic:        return "vhs_static.wav";
        case SoundId::Jumpscare:        return "jumpscare.wav";
        case SoundId::UiClick:          return "ui_click.wav";
        case SoundId::RadioClickOn:     return "radio_click_on.wav";
        case SoundId::RadioClickOff:    return "radio_click_off.wav";
        case SoundId::RadioPing:        return "radio_ping.wav";
        case SoundId::MimicFakePing:    return "mimic_fake_ping.wav";
        case SoundId::MimicStaticVoice: return "mimic_static_voice.wav";
        case SoundId::DistressBeep:     return "distress_beep.wav";
        case SoundId::ReviveComplete:   return "revive_complete.wav";
        case SoundId::DualConsoleLock:  return "dual_console_lock.wav";
        case SoundId::VaultOpen:        return "vault_open.wav";
        case SoundId::LoreTapeStatic:   return "lore_tape_static.wav";
        case SoundId::LoreDistantMorse: return "lore_distant_morse.wav";
        case SoundId::FlashbangBang:    return "flashbang_bang.wav";
        case SoundId::StoneScrape:      return "stone_scrape.wav";
        case SoundId::Count:
        default:                        return "";
    }
}

PcmBuffer synthesizeSound(SoundId id) {
    switch (id) {
        case SoundId::FootstepWalk: {
            auto buf = synthFootstep(0.22f, 118.0f, 46.0f, 26.0f, 1250.0f, 0.58f, 0.044f, 0.0f, 0xF0070001ULL);
            return finalizeBuffer(buf, 0.66f, 1.4f, false, 0.002f, 0.018f);
        }
        case SoundId::FootstepSprint: {
            auto buf = synthFootstep(0.25f, 152.0f, 41.0f, 22.0f, 1550.0f, 0.85f, 0.036f, 0.24f, 0xF0070002ULL);
            return finalizeBuffer(buf, 0.88f, 1.85f, false, 0.0015f, 0.020f);
        }
        case SoundId::FootstepCrouch: {
            auto buf = synthFootstep(0.19f, 74.0f, 40.0f, 32.0f, 720.0f, 0.28f, 0.052f, 0.0f, 0xF0070003ULL);
            return finalizeBuffer(buf, 0.36f, 1.15f, false, 0.010f, 0.022f);
        }
        case SoundId::HeavyBreathing:  return synthHeavyBreathing();
        case SoundId::Heartbeat:       return synthHeartbeat();
        case SoundId::FlashlightClick: return synthFlashlightClick();
        case SoundId::GlowstickSnap:   return synthGlowstickSnap();
        case SoundId::ItemPickup:      return synthItemPickup();
        case SoundId::CorePickup:      return synthCorePickup();
        case SoundId::DoorOpen:        return synthDoorOpen();
        case SoundId::DoorSlam:        return synthDoorSlam();
        case SoundId::DoorBash:        return synthDoorBash();
        case SoundId::LockerUse:       return synthLockerUse();
        case SoundId::AmbientDrone:    return synthAmbientDrone();
        case SoundId::LightHum:        return synthLightHum();
        case SoundId::ExitAlarm:       return synthExitAlarm();
        case SoundId::SentinelStep:    return synthSentinelStep();
        case SoundId::SentinelGrowl:   return synthSentinelGrowl();
        case SoundId::SentinelAlert:   return synthSentinelAlert();
        case SoundId::ListenerClick:   return synthListenerClick();
        case SoundId::ListenerShriek:  return synthListenerShriek();
        case SoundId::VhsStatic:        return synthVhsStatic();
        case SoundId::Jumpscare:        return synthJumpscare();
        case SoundId::UiClick:          return synthUiClick();
        case SoundId::RadioClickOn:     return synthRadioClickOn();
        case SoundId::RadioClickOff:    return synthRadioClickOff();
        case SoundId::RadioPing:        return synthRadioPing();
        case SoundId::MimicFakePing:    return synthMimicFakePing();
        case SoundId::MimicStaticVoice: return synthMimicStaticVoice();
        case SoundId::DistressBeep:     return synthDistressBeep();
        case SoundId::ReviveComplete:   return synthReviveComplete();
        case SoundId::DualConsoleLock:  return synthDualConsoleLock();
        case SoundId::VaultOpen:        return synthVaultOpen();
        case SoundId::LoreTapeStatic:   return synthLoreTapeStatic();
        case SoundId::LoreDistantMorse: return synthLoreDistantMorse();
        case SoundId::FlashbangBang:    return synthFlashbangBang();
        case SoundId::StoneScrape:      return synthStoneScrape();
        case SoundId::Count:
        default: {
            PcmBuffer empty;
            empty.sampleRate = kSampleRate;
            empty.channels = 1;
            return empty;
        }
    }
}

PcmBuffer loadOrSynthesize(SoundId id, const std::string& overrideDir) {
    const char* filename = soundIdToFilename(id);
    if (filename != nullptr && filename[0] != '\0') {
        const std::filesystem::path fullPath = overrideDir.empty()
                                                   ? std::filesystem::path(filename)
                                                   : (std::filesystem::path(overrideDir) / filename);
        PcmBuffer loaded;
        if (tryLoadWavFile(fullPath, loaded)) {
            return loaded;
        }
    }
    return synthesizeSound(id);
}

} // namespace horror

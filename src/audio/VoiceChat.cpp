#include "audio/VoiceChat.hpp"

#include "audio/VoiceCodec.hpp"
#include "core/Logger.hpp"

#include <AL/al.h>
#include <AL/alc.h>
#include <AL/efx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <iostream>
#include <vector>

namespace horror {
namespace {

constexpr std::size_t kStreamPoolBuffers = 24;
constexpr std::size_t kMaxQueuedStreamBuffers = 12;
constexpr std::size_t kMaxCaptureFramesPerTick = 8;
constexpr float kFrameDurationSec =
    static_cast<float>(VOICE_FRAME_SAMPLES) / static_cast<float>(VOICE_SAMPLE_RATE);
constexpr float kVadHangoverSec = 0.28f;
constexpr float kTransmitIndicatorHoldSec = 0.16f;
constexpr float kPartnerTalkingHoldSec = 0.30f;

// Mimic Voice-Stealer ring buffer constants (24 kHz mono PCM)
constexpr std::size_t kMaxMimicClips = 4;
constexpr std::size_t kMimicMinPauseClipSamples = 33600; // 1.4 s on phrase pause
constexpr std::size_t kMimicTargetClipSamples = 57600;   // 2.4 s comfortable phrase window
constexpr std::size_t kMimicMaxClipSamples = 76800;      // 3.2 s hard phrase cap
constexpr float kMimicSpeechRmsThreshold = 0.025f;
constexpr float kMimicPhrasePauseSec = 0.45f;

constexpr float kProximityRefDist = 5.5f;
constexpr float kProximityMaxDist = 28.0f;
constexpr float kMimicRefDist = 5.0f;
constexpr float kMimicMaxDist = 28.0f;
constexpr float kVoiceRolloff = 0.85f;
constexpr float kMaxVoiceSourceGain = 4.0f;

bool isFiniteVec3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

void clearAlErrors() {
    while (alGetError() != AL_NO_ERROR) {
    }
}

struct StreamChannel {
    ALuint source = 0;
    std::array<ALuint, kStreamPoolBuffers> allBuffers{};
    std::deque<ALuint> freeBuffers;
    bool created = false;

    bool init(bool is3D, float refDist, float maxDist, ALuint reverbSlot, bool hasEfx, float initialGain) {
        clearAlErrors();
        alGenSources(1, &source);
        if (alGetError() != AL_NO_ERROR || source == 0) {
            source = 0;
            return false;
        }

        alGenBuffers(static_cast<ALsizei>(kStreamPoolBuffers), allBuffers.data());
        if (alGetError() != AL_NO_ERROR) {
            for (ALuint& b : allBuffers) {
                if (b != 0) {
                    alDeleteBuffers(1, &b);
                    b = 0;
                }
            }
            alDeleteSources(1, &source);
            source = 0;
            return false;
        }

        freeBuffers.clear();
        for (ALuint b : allBuffers) {
            freeBuffers.push_back(b);
        }

        alSourcei(source, AL_LOOPING, AL_FALSE);
        alSource3f(source, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
        alSourcef(source, AL_MAX_GAIN, kMaxVoiceSourceGain);
        alSourcef(source, AL_GAIN, std::clamp(initialGain, 0.0f, kMaxVoiceSourceGain));
        alSourcef(source, AL_PITCH, 1.0f);

        if (is3D) {
            alSourcei(source, AL_SOURCE_RELATIVE, AL_FALSE);
            alSource3f(source, AL_POSITION, 0.0f, 0.0f, 0.0f);
            alSourcef(source, AL_ROLLOFF_FACTOR, kVoiceRolloff);
            alSourcef(source, AL_REFERENCE_DISTANCE, refDist);
            alSourcef(source, AL_MAX_DISTANCE, maxDist);
            if (hasEfx && reverbSlot != 0) {
                alSource3i(source, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(reverbSlot), 0, AL_FILTER_NULL);
                clearAlErrors();
            }
        } else {
            alSourcei(source, AL_SOURCE_RELATIVE, AL_TRUE);
            alSource3f(source, AL_POSITION, 0.0f, 0.0f, 0.0f);
            alSourcef(source, AL_ROLLOFF_FACTOR, 0.0f);
            alSourcef(source, AL_REFERENCE_DISTANCE, 1.0f);
            alSourcef(source, AL_MAX_DISTANCE, 100.0f);
            if (hasEfx) {
                alSource3i(source, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(AL_EFFECTSLOT_NULL), 0, AL_FILTER_NULL);
                clearAlErrors();
            }
        }

        created = true;
        return true;
    }

    void reclaimProcessed() {
        if (!created || source == 0) {
            return;
        }
        ALint processed = 0;
        alGetSourcei(source, AL_BUFFERS_PROCESSED, &processed);
        while (processed > 0) {
            ALuint buf = 0;
            alSourceUnqueueBuffers(source, 1, &buf);
            if (alGetError() != AL_NO_ERROR) {
                break;
            }
            if (buf != 0) {
                freeBuffers.push_back(buf);
            }
            --processed;
        }
    }

    void enqueuePcm(const int16_t* samples, std::size_t count) {
        if (!created || source == 0 || samples == nullptr || count == 0) {
            return;
        }
        reclaimProcessed();

        ALint queued = 0;
        alGetSourcei(source, AL_BUFFERS_QUEUED, &queued);
        if (queued >= static_cast<ALint>(kMaxQueuedStreamBuffers) || freeBuffers.empty()) {
            // Latency cap: drop excess burst frame cleanly instead of accumulating delay.
            return;
        }

        const ALuint buf = freeBuffers.front();
        freeBuffers.pop_front();

        clearAlErrors();
        alBufferData(buf,
                     AL_FORMAT_MONO16,
                     samples,
                     static_cast<ALsizei>(count * sizeof(int16_t)),
                     VOICE_SAMPLE_RATE);
        if (alGetError() != AL_NO_ERROR) {
            freeBuffers.push_back(buf);
            return;
        }

        alSourceQueueBuffers(source, 1, &buf);
        if (alGetError() != AL_NO_ERROR) {
            freeBuffers.push_back(buf);
            return;
        }

        ALint state = AL_STOPPED;
        alGetSourcei(source, AL_SOURCE_STATE, &state);
        if (state != AL_PLAYING) {
            alSourcePlay(source);
        }
    }

    void shutdown(bool hasAlContext, bool hasEfx) {
        if (created && hasAlContext && source != 0) {
            alSourceStop(source);
            if (hasEfx) {
                alSource3i(source, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(AL_EFFECTSLOT_NULL), 0, AL_FILTER_NULL);
                clearAlErrors();
            }
            ALint queued = 0;
            alGetSourcei(source, AL_BUFFERS_QUEUED, &queued);
            while (queued > 0) {
                ALuint buf = 0;
                alSourceUnqueueBuffers(source, 1, &buf);
                if (alGetError() != AL_NO_ERROR) {
                    break;
                }
                --queued;
            }
            alSourcei(source, AL_BUFFER, 0);
            alDeleteSources(1, &source);
            for (ALuint b : allBuffers) {
                if (b != 0) {
                    alDeleteBuffers(1, &b);
                }
            }
            clearAlErrors();
        }
        source = 0;
        allBuffers.fill(0);
        freeBuffers.clear();
        created = false;
    }
};

} // namespace

struct VoiceChat::Impl {
    VoiceCodec codec;

    ALCdevice* captureDevice = nullptr;
    bool micAvailable = false;
    bool playbackAvailable = false;
    bool hasEfx = false;
    ALuint reverbAuxSlot = 0;

    StreamChannel proximityStream;
    StreamChannel walkieStream;
    ALuint mimicSource = 0;
    ALuint mimicBuffer = 0;

    float voiceVolume = 1.20f;
    bool micMuted = false;

    float currentMicLevel = 0.0f;
    float localSpeechLoudness = 0.0f;
    float vadHangoverSec = 0.0f;
    float transmittingHoldSec = 0.0f;

    float partnerTalkingTimer = 0.0f;
    float partnerWalkieTimer = 0.0f;
    float timeSinceLastPartnerPacket = 0.0f;

    uint32_t walkieRngState = 0x57A141E0u;
    WalkieTalkieFilterState walkieFilterState{};
    VoiceAgcState captureAgcState{};
    VoiceAgcState partnerAgcState{};

    // Mimic Voice-Stealer ring buffer (clean decoded 24 kHz partner PCM)
    std::vector<int16_t> activeClipBuffer;
    float activeClipSilenceSec = 0.0f;
    std::size_t activeClipVoicedFrames = 0;
    std::deque<std::vector<int16_t>> mimicClips;
    std::size_t lastMimicClipIdx = kMaxMimicClips;

    void finalizeActiveMimicClip() {
        if (activeClipBuffer.empty()) {
            activeClipSilenceSec = 0.0f;
            activeClipVoicedFrames = 0;
            return;
        }

        // Trim trailing silence frames so Mimic playback ends crisply right before the VHS tail.
        const std::size_t trailingSilentSamples =
            static_cast<std::size_t>(std::max(0.0f, activeClipSilenceSec) * static_cast<float>(VOICE_SAMPLE_RATE));
        if (trailingSilentSamples > 0 && trailingSilentSamples < activeClipBuffer.size()) {
            const std::size_t keepSamples =
                std::max<std::size_t>(activeClipBuffer.size() - trailingSilentSamples,
                                      std::min<std::size_t>(activeClipBuffer.size(), VOICE_FRAME_SAMPLES * 4u));
            activeClipBuffer.resize(keepSamples);
        }

        const std::size_t totalFrames = std::max<std::size_t>(1u, activeClipBuffer.size() / VOICE_FRAME_SAMPLES);
        const bool enoughDuration = activeClipBuffer.size() >= kMimicMinPauseClipSamples;
        const bool enoughVoiceActivity = (activeClipVoicedFrames * 100u >= totalFrames * 40u) &&
                                         (activeClipVoicedFrames >= 25u);

        if (enoughDuration && enoughVoiceActivity) {
            if (activeClipBuffer.size() > kMimicMaxClipSamples) {
                activeClipBuffer.resize(kMimicMaxClipSamples);
            }
            if (mimicClips.size() >= kMaxMimicClips) {
                mimicClips.pop_front();
            }
            mimicClips.push_back(std::move(activeClipBuffer));
        }

        activeClipBuffer.clear();
        activeClipSilenceSec = 0.0f;
        activeClipVoicedFrames = 0;
    }

    void recordPartnerFrameForMimic(const std::array<int16_t, VOICE_FRAME_SAMPLES>& decodedPcm,
                                    float measuredRms) {
        const bool voiced = (measuredRms >= kMimicSpeechRmsThreshold);
        if (voiced) {
            activeClipBuffer.insert(activeClipBuffer.end(), decodedPcm.begin(), decodedPcm.end());
            ++activeClipVoicedFrames;
            activeClipSilenceSec = 0.0f;
        } else if (!activeClipBuffer.empty()) {
            activeClipBuffer.insert(activeClipBuffer.end(), decodedPcm.begin(), decodedPcm.end());
            activeClipSilenceSec += kFrameDurationSec;
            if (activeClipSilenceSec >= kMimicPhrasePauseSec) {
                finalizeActiveMimicClip();
                return;
            }
        }

        if (activeClipBuffer.size() >= kMimicMaxClipSamples) {
            finalizeActiveMimicClip();
        } else if (!voiced && activeClipBuffer.size() >= kMimicTargetClipSamples && activeClipSilenceSec >= 0.16f) {
            finalizeActiveMimicClip();
        }
    }

    void updateSourceGains() const {
        if (!playbackAvailable) {
            return;
        }
        const float safeVol = std::clamp(voiceVolume, 0.0f, 3.0f);
        if (proximityStream.source != 0) {
            alSourcef(proximityStream.source, AL_MAX_GAIN, kMaxVoiceSourceGain);
            alSourcef(proximityStream.source, AL_GAIN, std::min(safeVol * 1.15f, kMaxVoiceSourceGain));
        }
        if (walkieStream.source != 0) {
            alSourcef(walkieStream.source, AL_MAX_GAIN, kMaxVoiceSourceGain);
            alSourcef(walkieStream.source, AL_GAIN, std::min(safeVol * 1.10f, kMaxVoiceSourceGain));
        }
        if (mimicSource != 0) {
            alSourcef(mimicSource, AL_MAX_GAIN, kMaxVoiceSourceGain);
            alSourcef(mimicSource, AL_GAIN, std::min(safeVol * 1.15f, kMaxVoiceSourceGain));
        }
    }

    void shutdownInternal() {
        if (captureDevice != nullptr) {
            alcCaptureStop(captureDevice);
            alcCaptureCloseDevice(captureDevice);
            captureDevice = nullptr;
        }
        micAvailable = false;

        const bool hasContext = (alcGetCurrentContext() != nullptr);
        proximityStream.shutdown(hasContext, hasEfx);
        walkieStream.shutdown(hasContext, hasEfx);

        if (hasContext) {
            if (mimicSource != 0) {
                alSourceStop(mimicSource);
                if (hasEfx) {
                    alSource3i(mimicSource,
                               AL_AUXILIARY_SEND_FILTER,
                               static_cast<ALint>(AL_EFFECTSLOT_NULL),
                               0,
                               AL_FILTER_NULL);
                    clearAlErrors();
                }
                alSourcei(mimicSource, AL_BUFFER, 0);
                alDeleteSources(1, &mimicSource);
            }
            if (mimicBuffer != 0) {
                alDeleteBuffers(1, &mimicBuffer);
            }
            clearAlErrors();
        }

        mimicSource = 0;
        mimicBuffer = 0;
        playbackAvailable = false;
        hasEfx = false;
        reverbAuxSlot = 0;

        codec.shutdown();

        currentMicLevel = 0.0f;
        localSpeechLoudness = 0.0f;
        vadHangoverSec = 0.0f;
        transmittingHoldSec = 0.0f;
        partnerTalkingTimer = 0.0f;
        partnerWalkieTimer = 0.0f;
        timeSinceLastPartnerPacket = 0.0f;
        walkieFilterState = WalkieTalkieFilterState{};
        captureAgcState = VoiceAgcState{};
        partnerAgcState = VoiceAgcState{};

        activeClipBuffer.clear();
        activeClipSilenceSec = 0.0f;
        activeClipVoicedFrames = 0;
        mimicClips.clear();
        lastMimicClipIdx = kMaxMimicClips;
    }
};

VoiceChat::VoiceChat() : impl_(std::make_unique<Impl>()) {}

VoiceChat::~VoiceChat() {
    if (impl_) {
        impl_->shutdownInternal();
    }
}

VoiceChat::VoiceChat(VoiceChat&&) noexcept = default;
VoiceChat& VoiceChat::operator=(VoiceChat&&) noexcept = default;

bool VoiceChat::init(unsigned int reverbAuxSlot) {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->shutdownInternal();

    if (!impl_->codec.init()) {
        std::cerr << "[VoiceChat] Warning: Failed to initialize Opus voice codec.\n";
        return false;
    }

    // 1. OpenAL playback streaming sources (requires an active OpenAL context from AudioEngine).
    ALCcontext* currentCtx = alcGetCurrentContext();
    if (currentCtx != nullptr) {
        ALCdevice* playDevice = alcGetContextsDevice(currentCtx);
        impl_->hasEfx = (playDevice != nullptr &&
                         alcIsExtensionPresent(playDevice, ALC_EXT_EFX_NAME) == AL_TRUE);
        impl_->reverbAuxSlot = impl_->hasEfx ? static_cast<ALuint>(reverbAuxSlot) : 0u;

        const bool proxOk = impl_->proximityStream.init(true,
                                                        kProximityRefDist,
                                                        kProximityMaxDist,
                                                        impl_->reverbAuxSlot,
                                                        impl_->hasEfx,
                                                        impl_->voiceVolume * 1.15f);
        const bool walkieOk = impl_->walkieStream.init(false,
                                                       1.0f,
                                                       100.0f,
                                                       0u,
                                                       impl_->hasEfx,
                                                       impl_->voiceVolume * 1.10f);

        clearAlErrors();
        alGenSources(1, &impl_->mimicSource);
        const bool mimicSrcOk = (alGetError() == AL_NO_ERROR && impl_->mimicSource != 0);
        alGenBuffers(1, &impl_->mimicBuffer);
        const bool mimicBufOk = (alGetError() == AL_NO_ERROR && impl_->mimicBuffer != 0);

        if (mimicSrcOk && mimicBufOk) {
            alSourcei(impl_->mimicSource, AL_LOOPING, AL_FALSE);
            alSourcei(impl_->mimicSource, AL_SOURCE_RELATIVE, AL_FALSE);
            alSource3f(impl_->mimicSource, AL_POSITION, 0.0f, 0.0f, 0.0f);
            alSource3f(impl_->mimicSource, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
            alSourcef(impl_->mimicSource, AL_ROLLOFF_FACTOR, kVoiceRolloff);
            alSourcef(impl_->mimicSource, AL_REFERENCE_DISTANCE, kMimicRefDist);
            alSourcef(impl_->mimicSource, AL_MAX_DISTANCE, kMimicMaxDist);
            alSourcef(impl_->mimicSource, AL_MAX_GAIN, kMaxVoiceSourceGain);
            alSourcef(impl_->mimicSource, AL_GAIN, std::min(impl_->voiceVolume * 1.15f, kMaxVoiceSourceGain));
            alSourcef(impl_->mimicSource, AL_PITCH, 1.0f);
            if (impl_->hasEfx && impl_->reverbAuxSlot != 0) {
                alSource3i(impl_->mimicSource,
                           AL_AUXILIARY_SEND_FILTER,
                           static_cast<ALint>(impl_->reverbAuxSlot),
                           0,
                           AL_FILTER_NULL);
                clearAlErrors();
            }
        } else {
            if (impl_->mimicSource != 0) {
                alDeleteSources(1, &impl_->mimicSource);
                impl_->mimicSource = 0;
            }
            if (impl_->mimicBuffer != 0) {
                alDeleteBuffers(1, &impl_->mimicBuffer);
                impl_->mimicBuffer = 0;
            }
        }

        impl_->playbackAvailable = proxOk && walkieOk && (impl_->mimicSource != 0) && (impl_->mimicBuffer != 0);
        if (!impl_->playbackAvailable) {
            impl_->proximityStream.shutdown(true, impl_->hasEfx);
            impl_->walkieStream.shutdown(true, impl_->hasEfx);
            if (impl_->mimicSource != 0) {
                alDeleteSources(1, &impl_->mimicSource);
                impl_->mimicSource = 0;
            }
            if (impl_->mimicBuffer != 0) {
                alDeleteBuffers(1, &impl_->mimicBuffer);
                impl_->mimicBuffer = 0;
            }
            clearAlErrors();
        }
    }

    // 2. OpenAL Soft microphone capture (gracefully continues without mic if unavailable).
    impl_->captureDevice = alcCaptureOpenDevice(nullptr,
                                                VOICE_SAMPLE_RATE,
                                                AL_FORMAT_MONO16,
                                                static_cast<ALCsizei>(VOICE_FRAME_SAMPLES * 10u));
    if (impl_->captureDevice != nullptr) {
        alcCaptureStart(impl_->captureDevice);
        if (alcGetError(impl_->captureDevice) != ALC_NO_ERROR) {
            LOG_WARN("VOICE", "Mikrofon-Aufnahme konnte nicht gestartet werden (OpenAL Error).");
            alcCaptureCloseDevice(impl_->captureDevice);
            impl_->captureDevice = nullptr;
            impl_->micAvailable = false;
        } else {
            const ALCchar* micName = alcGetString(impl_->captureDevice, ALC_CAPTURE_DEVICE_SPECIFIER);
            LOG_INFO("VOICE", "Mikrofon aktiv: " << (micName != nullptr ? micName : "(default)"));
            impl_->micAvailable = true;
        }
    } else {
        LOG_WARN("VOICE", "Kein Mikrofon gefunden – Voice-Empfang aktiv, Senden deaktiviert.");
        impl_->micAvailable = false;
    }

    return impl_->playbackAvailable || impl_->micAvailable;
}

void VoiceChat::shutdown() {
    if (impl_) {
        impl_->shutdownInternal();
    }
}

bool VoiceChat::isMicAvailable() const {
    return impl_ && impl_->micAvailable;
}

bool VoiceChat::isPlaybackAvailable() const {
    return impl_ && impl_->playbackAvailable;
}

void VoiceChat::setVoiceVolume(float vol) {
    if (!impl_) {
        return;
    }
    impl_->voiceVolume = std::isfinite(vol) ? std::clamp(vol, 0.0f, 3.0f) : 1.20f;
    impl_->updateSourceGains();
}

float VoiceChat::voiceVolume() const {
    return impl_ ? impl_->voiceVolume : 0.0f;
}

void VoiceChat::setMicMuted(bool muted) {
    if (!impl_) {
        return;
    }
    impl_->micMuted = muted;
    if (muted) {
        impl_->vadHangoverSec = 0.0f;
        impl_->transmittingHoldSec = 0.0f;
        impl_->localSpeechLoudness = 0.0f;
        impl_->currentMicLevel = 0.0f;
    }
}

bool VoiceChat::isMicMuted() const {
    return impl_ && impl_->micMuted;
}

float VoiceChat::currentMicLevel() const {
    return impl_ ? impl_->currentMicLevel : 0.0f;
}

float VoiceChat::localSpeechLoudness() const {
    return impl_ ? impl_->localSpeechLoudness : 0.0f;
}

bool VoiceChat::isTransmitting() const {
    return impl_ && !impl_->micMuted && (impl_->transmittingHoldSec > 0.0f);
}

bool VoiceChat::isPartnerTalking() const {
    return impl_ && (impl_->partnerTalkingTimer > 0.0f);
}

bool VoiceChat::isPartnerOnWalkieTalkie() const {
    return impl_ && (impl_->partnerWalkieTimer > 0.0f);
}

int VoiceChat::storedMimicClipCount() const {
    return impl_ ? static_cast<int>(impl_->mimicClips.size()) : 0;
}

void VoiceChat::clearMimicClips() {
    if (!impl_) {
        return;
    }
    impl_->activeClipBuffer.clear();
    impl_->activeClipSilenceSec = 0.0f;
    impl_->activeClipVoicedFrames = 0;
    impl_->mimicClips.clear();
    impl_->lastMimicClipIdx = kMaxMimicClips;
}

std::vector<EncodedVoiceFrame> VoiceChat::captureAndEncode(float dt,
                                                           float micThreshold,
                                                           bool walkieTalkieHeld,
                                                           bool forceSilent) {
    std::vector<EncodedVoiceFrame> frames;
    if (!impl_) {
        return frames;
    }

    const float safeDt = std::isfinite(dt) ? std::clamp(dt, 0.0f, 0.25f) : 0.0f;
    const float safeThreshold = std::isfinite(micThreshold) ? std::clamp(micThreshold, 0.002f, 0.50f) : 0.045f;

    impl_->transmittingHoldSec = std::max(0.0f, impl_->transmittingHoldSec - safeDt);

    if (!impl_->micAvailable || impl_->captureDevice == nullptr || !impl_->codec.isInitialized()) {
        impl_->currentMicLevel = std::max(0.0f, impl_->currentMicLevel - safeDt * 3.0f);
        impl_->localSpeechLoudness = std::max(0.0f, impl_->localSpeechLoudness - safeDt * 3.5f);
        impl_->vadHangoverSec = 0.0f;
        impl_->transmittingHoldSec = 0.0f;
        return frames;
    }

    ALCint availSamples = 0;
    alcGetIntegerv(impl_->captureDevice, ALC_CAPTURE_SAMPLES, 1, &availSamples);
    if (alcGetError(impl_->captureDevice) != ALC_NO_ERROR || availSamples < static_cast<ALCint>(VOICE_FRAME_SAMPLES)) {
        if (impl_->micMuted || forceSilent) {
            impl_->currentMicLevel = std::max(0.0f, impl_->currentMicLevel - safeDt * 5.0f);
            impl_->localSpeechLoudness = std::max(0.0f, impl_->localSpeechLoudness - safeDt * 5.0f);
            impl_->vadHangoverSec = 0.0f;
            impl_->transmittingHoldSec = 0.0f;
        } else {
            impl_->localSpeechLoudness = std::max(0.0f, impl_->localSpeechLoudness - safeDt * 1.8f);
        }
        return frames;
    }

    std::size_t availableFrames = static_cast<std::size_t>(availSamples) / VOICE_FRAME_SAMPLES;
    std::array<int16_t, VOICE_FRAME_SAMPLES> pcm{};

    // Discard stale backlog chunks if capture accumulated more than our real-time window.
    if (availableFrames > kMaxCaptureFramesPerTick) {
        const std::size_t dropFrames = availableFrames - kMaxCaptureFramesPerTick;
        for (std::size_t i = 0; i < dropFrames; ++i) {
            alcCaptureSamples(impl_->captureDevice, pcm.data(), static_cast<ALCsizei>(VOICE_FRAME_SAMPLES));
        }
        availableFrames = kMaxCaptureFramesPerTick;
    }

    const bool silenced = impl_->micMuted || forceSilent;
    for (std::size_t f = 0; f < availableFrames; ++f) {
        alcCaptureSamples(impl_->captureDevice, pcm.data(), static_cast<ALCsizei>(VOICE_FRAME_SAMPLES));
        if (alcGetError(impl_->captureDevice) != ALC_NO_ERROR) {
            break;
        }

        if (silenced) {
            impl_->currentMicLevel *= 0.65f;
            impl_->localSpeechLoudness *= 0.65f;
            impl_->vadHangoverSec = 0.0f;
            impl_->transmittingHoldSec = 0.0f;
            continue;
        }

        const float rms = computeRmsNormalized(pcm.data(), VOICE_FRAME_SAMPLES);
        const float alpha = (rms > impl_->currentMicLevel) ? 0.48f : 0.16f;
        impl_->currentMicLevel = impl_->currentMicLevel + alpha * (rms - impl_->currentMicLevel);

        if (rms >= safeThreshold) {
            impl_->vadHangoverSec = kVadHangoverSec;
        } else {
            impl_->vadHangoverSec = std::max(0.0f, impl_->vadHangoverSec - kFrameDurationSec);
        }

        const bool shouldTransmit = walkieTalkieHeld || (impl_->vadHangoverSec > 0.0f);
        if (shouldTransmit) {
            // Gently level quiet microphones before Opus encoding for cleaner speech SNR.
            std::array<int16_t, VOICE_FRAME_SAMPLES> txPcm = pcm;
            const float txRms = applyVoiceAgcAndGain(txPcm.data(),
                                                     VOICE_FRAME_SAMPLES,
                                                     impl_->captureAgcState,
                                                     1.0f,
                                                     0.18f,
                                                     4.5f,
                                                     std::max(0.004f, safeThreshold * 0.45f));

            EncodedVoiceFrame frame;
            if (impl_->codec.encode(txPcm.data(), frame.opusData)) {
                frame.rmsLevel = std::max(rms, txRms);
                frame.isWalkieTalkie = walkieTalkieHeld;
                frame.clipCandidate = (!walkieTalkieHeld && frame.rmsLevel >= std::max(safeThreshold * 1.1f, kMimicSpeechRmsThreshold));
                frames.push_back(std::move(frame));
            }
            impl_->transmittingHoldSec = kTransmitIndicatorHoldSec;

            // Audible room-speech loudness [0..1] for Listener NoiseBus alerting.
            const float targetLoud = std::clamp((rms - safeThreshold * 0.45f) / 0.22f, 0.0f, 1.0f);
            const float loudAlpha = (targetLoud > impl_->localSpeechLoudness) ? 0.50f : 0.18f;
            impl_->localSpeechLoudness =
                impl_->localSpeechLoudness + loudAlpha * (targetLoud - impl_->localSpeechLoudness);
        } else {
            impl_->localSpeechLoudness = std::max(0.0f, impl_->localSpeechLoudness - 0.12f);
        }
    }

    return frames;
}

void VoiceChat::receivePartnerVoice(const uint8_t* opusData,
                                    std::size_t len,
                                    bool isWalkieTalkie,
                                    float rmsLevel) {
    if (!impl_ || !impl_->codec.isInitialized()) {
        return;
    }

    std::array<int16_t, VOICE_FRAME_SAMPLES> decodedPcm{};
    bool decodedOk = false;
    if (opusData != nullptr && len > 0) {
        decodedOk = impl_->codec.decode(opusData, len, decodedPcm);
    }
    if (!decodedOk) {
        if (!impl_->codec.decodePacketLoss(decodedPcm)) {
            return;
        }
    }

    impl_->timeSinceLastPartnerPacket = 0.0f;

    // Normalize incoming partner voice with smooth AGC + soft-knee limiting so quiet
    // headsets match game loudness cleanly (and Mimic stolen clips stay clearly audible too).
    const float leveledRms = applyVoiceAgcAndGain(decodedPcm.data(),
                                                  VOICE_FRAME_SAMPLES,
                                                  impl_->partnerAgcState,
                                                  1.0f,
                                                  0.22f,
                                                  10.0f,
                                                  0.006f);
    const float reportedRms = std::isfinite(rmsLevel) ? std::clamp(rmsLevel, 0.0f, 1.0f) : 0.0f;
    const float effectiveRms = std::max(leveledRms, reportedRms);

    if (effectiveRms >= 0.014f || isWalkieTalkie) {
        impl_->partnerTalkingTimer = kPartnerTalkingHoldSec;
        if (isWalkieTalkie) {
            impl_->partnerWalkieTimer = kPartnerTalkingHoldSec;
        } else {
            impl_->partnerWalkieTimer = 0.0f;
        }
    }

    // Feed CLEAN leveled voice into the Mimic Voice-Stealer ring buffer before any Walkie DSP!
    impl_->recordPartnerFrameForMimic(decodedPcm, leveledRms);

    if (!impl_->playbackAvailable) {
        return;
    }

    if (isWalkieTalkie) {
        std::array<int16_t, VOICE_FRAME_SAMPLES> walkiePcm = decodedPcm;
        applyWalkieTalkieDspStreaming(walkiePcm.data(),
                                      VOICE_FRAME_SAMPLES,
                                      impl_->walkieRngState,
                                      impl_->walkieFilterState);
        impl_->walkieStream.enqueuePcm(walkiePcm.data(), VOICE_FRAME_SAMPLES);
    } else {
        impl_->proximityStream.enqueuePcm(decodedPcm.data(), VOICE_FRAME_SAMPLES);
    }
}

void VoiceChat::updateSpatial(float dt,
                              const glm::vec3& partnerHeadPos,
                              const glm::vec3& mimicPos,
                              bool mimicSpeaking) {
    if (!impl_) {
        return;
    }

    const float safeDt = std::isfinite(dt) ? std::clamp(dt, 0.0f, 0.25f) : 0.0f;
    impl_->partnerTalkingTimer = std::max(0.0f, impl_->partnerTalkingTimer - safeDt);
    impl_->partnerWalkieTimer = std::max(0.0f, impl_->partnerWalkieTimer - safeDt);
    impl_->timeSinceLastPartnerPacket += safeDt;

    // Commit any finished partner phrase after VAD silence gap so Mimic steals completed sentences.
    if (!impl_->activeClipBuffer.empty() && impl_->timeSinceLastPartnerPacket >= kMimicPhrasePauseSec) {
        impl_->finalizeActiveMimicClip();
    }

    if (!impl_->playbackAvailable) {
        return;
    }

    impl_->proximityStream.reclaimProcessed();
    impl_->walkieStream.reclaimProcessed();

    const glm::vec3 safePartner = isFiniteVec3(partnerHeadPos) ? partnerHeadPos : glm::vec3(0.0f);
    const glm::vec3 safeMimic = isFiniteVec3(mimicPos) ? mimicPos : glm::vec3(0.0f);

    if (impl_->proximityStream.source != 0) {
        alSource3f(impl_->proximityStream.source, AL_POSITION, safePartner.x, safePartner.y, safePartner.z);
    }
    if (impl_->mimicSource != 0) {
        alSource3f(impl_->mimicSource, AL_POSITION, safeMimic.x, safeMimic.y, safeMimic.z);
        (void)mimicSpeaking;
    }
}

bool VoiceChat::triggerMimicVoiceReplay(const glm::vec3& mimicPos, uint32_t clipSeed) {
    if (!impl_ || impl_->mimicClips.empty()) {
        return false;
    }

    if (!impl_->playbackAvailable || impl_->mimicSource == 0 || impl_->mimicBuffer == 0) {
        return false;
    }

    std::size_t idx = static_cast<std::size_t>(clipSeed) % impl_->mimicClips.size();
    if (impl_->mimicClips.size() > 1u && idx == impl_->lastMimicClipIdx) {
        idx = (idx + 1u) % impl_->mimicClips.size();
    }
    impl_->lastMimicClipIdx = idx;

    const std::vector<int16_t> corrupted = buildMimicCorruptedClip(impl_->mimicClips[idx], clipSeed);
    if (corrupted.empty()) {
        return false;
    }

    const glm::vec3 safePos = isFiniteVec3(mimicPos) ? mimicPos : glm::vec3(0.0f);

    clearAlErrors();
    alSourceStop(impl_->mimicSource);
    alSourcei(impl_->mimicSource, AL_BUFFER, 0);
    alBufferData(impl_->mimicBuffer,
                 AL_FORMAT_MONO16,
                 corrupted.data(),
                 static_cast<ALsizei>(corrupted.size() * sizeof(int16_t)),
                 VOICE_SAMPLE_RATE);
    if (alGetError() != AL_NO_ERROR) {
        return false;
    }

    alSourcei(impl_->mimicSource, AL_BUFFER, static_cast<ALint>(impl_->mimicBuffer));
    alSource3f(impl_->mimicSource, AL_POSITION, safePos.x, safePos.y, safePos.z);
    alSourcef(impl_->mimicSource, AL_MAX_GAIN, kMaxVoiceSourceGain);
    alSourcef(impl_->mimicSource, AL_GAIN, std::min(std::clamp(impl_->voiceVolume, 0.0f, 3.0f) * 1.15f, kMaxVoiceSourceGain));
    alSourcef(impl_->mimicSource, AL_PITCH, 1.0f);
    alSourcePlay(impl_->mimicSource);

    return alGetError() == AL_NO_ERROR;
}

} // namespace horror

#include "audio/AudioEngine.hpp"
#include "core/Logger.hpp"

#include <AL/al.h>
#include <AL/alc.h>
#include <AL/efx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <unordered_map>
#include <vector>

namespace horror {
namespace {

constexpr std::size_t kOneShotPoolSize = 32;
constexpr float kDefaultRolloff = 1.25f;

bool isValidSoundId(SoundId id) {
    const auto idx = static_cast<std::size_t>(id);
    return idx < SOUND_COUNT;
}

bool isFiniteVec3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

template <typename FnPtr>
bool loadAlProc(const char* name, FnPtr& outFn) {
    void* raw = alGetProcAddress(name);
    if (raw == nullptr) {
        outFn = nullptr;
        return false;
    }
    static_assert(sizeof(FnPtr) == sizeof(void*), "Function pointer and void* size mismatch");
    std::memcpy(&outFn, &raw, sizeof(FnPtr));
    return outFn != nullptr;
}

void clearAlErrors() {
    while (alGetError() != AL_NO_ERROR) {
    }
}

struct EfxProcs {
    LPALGENEFFECTS alGenEffects = nullptr;
    LPALDELETEEFFECTS alDeleteEffects = nullptr;
    LPALEFFECTI alEffecti = nullptr;
    LPALEFFECTF alEffectf = nullptr;
    LPALGENAUXILIARYEFFECTSLOTS alGenAuxiliaryEffectSlots = nullptr;
    LPALDELETEAUXILIARYEFFECTSLOTS alDeleteAuxiliaryEffectSlots = nullptr;
    LPALAUXILIARYEFFECTSLOTI alAuxiliaryEffectSloti = nullptr;

    bool load() {
        return loadAlProc("alGenEffects", alGenEffects) &&
               loadAlProc("alDeleteEffects", alDeleteEffects) &&
               loadAlProc("alEffecti", alEffecti) &&
               loadAlProc("alEffectf", alEffectf) &&
               loadAlProc("alGenAuxiliaryEffectSlots", alGenAuxiliaryEffectSlots) &&
               loadAlProc("alDeleteAuxiliaryEffectSlots", alDeleteAuxiliaryEffectSlots) &&
               loadAlProc("alAuxiliaryEffectSloti", alAuxiliaryEffectSloti);
    }

    void reset() {
        *this = EfxProcs{};
    }
};

struct OneShotSlot {
    ALuint source = 0;
    uint64_t playOrder = 0;
};

struct LoopChannel {
    ALuint source = 0;
    SoundId soundId = SoundId::Count;
    bool is3D = false;
    bool applyReverb = false;
};

} // namespace

struct AudioEngine::Impl {
    ALCdevice* device = nullptr;
    ALCcontext* context = nullptr;
    bool available = false;
    bool efxAvailable = false;
    float masterVolume = 0.85f;

    EfxProcs efx;
    ALuint reverbEffect = 0;
    ALuint reverbSlot = 0;

    std::array<ALuint, SOUND_COUNT> buffers{};
    std::vector<OneShotSlot> oneShotPool;
    std::size_t poolCursor = 0;
    uint64_t nextPlayOrder = 1;

    std::unordered_map<int, LoopChannel> loops;
    int nextLoopHandle = 1;

    void configureReverbSend(ALuint source, bool enable) const {
        if (!efxAvailable) {
            return;
        }
        const ALint slot = enable ? static_cast<ALint>(reverbSlot) : static_cast<ALint>(AL_EFFECTSLOT_NULL);
        alSource3i(source, AL_AUXILIARY_SEND_FILTER, slot, 0, AL_FILTER_NULL);
    }

    bool initEfx() {
        if (device == nullptr || alcIsExtensionPresent(device, ALC_EXT_EFX_NAME) != AL_TRUE) {
            return false;
        }
        if (!efx.load()) {
            efx.reset();
            return false;
        }

        clearAlErrors();
        efx.alGenEffects(1, &reverbEffect);
        if (alGetError() != AL_NO_ERROR || reverbEffect == 0) {
            cleanupEfx();
            return false;
        }

        efx.alEffecti(reverbEffect, AL_EFFECT_TYPE, AL_EFFECT_REVERB);
        if (alGetError() != AL_NO_ERROR) {
            cleanupEfx();
            return false;
        }

        // Damp underground concrete bunker corridor acoustics (~2.2s decay, subtle HF damping).
        efx.alEffectf(reverbEffect, AL_REVERB_DENSITY, 0.85f);
        efx.alEffectf(reverbEffect, AL_REVERB_DIFFUSION, 0.78f);
        efx.alEffectf(reverbEffect, AL_REVERB_GAIN, 0.42f);
        efx.alEffectf(reverbEffect, AL_REVERB_GAINHF, 0.62f);
        efx.alEffectf(reverbEffect, AL_REVERB_DECAY_TIME, 2.20f);
        efx.alEffectf(reverbEffect, AL_REVERB_DECAY_HFRATIO, 0.65f);
        efx.alEffectf(reverbEffect, AL_REVERB_REFLECTIONS_GAIN, 0.18f);
        efx.alEffectf(reverbEffect, AL_REVERB_REFLECTIONS_DELAY, 0.014f);
        efx.alEffectf(reverbEffect, AL_REVERB_LATE_REVERB_GAIN, 1.15f);
        efx.alEffectf(reverbEffect, AL_REVERB_LATE_REVERB_DELAY, 0.024f);
        efx.alEffectf(reverbEffect, AL_REVERB_AIR_ABSORPTION_GAINHF, 0.985f);
        efx.alEffectf(reverbEffect, AL_REVERB_ROOM_ROLLOFF_FACTOR, 0.0f);
        efx.alEffecti(reverbEffect, AL_REVERB_DECAY_HFLIMIT, AL_TRUE);

        efx.alGenAuxiliaryEffectSlots(1, &reverbSlot);
        if (alGetError() != AL_NO_ERROR || reverbSlot == 0) {
            cleanupEfx();
            return false;
        }

        efx.alAuxiliaryEffectSloti(reverbSlot, AL_EFFECTSLOT_EFFECT, static_cast<ALint>(reverbEffect));
        if (alGetError() != AL_NO_ERROR) {
            cleanupEfx();
            return false;
        }

        return true;
    }

    void cleanupEfx() {
        if (reverbSlot != 0 && efx.alDeleteAuxiliaryEffectSlots != nullptr) {
            if (efx.alAuxiliaryEffectSloti != nullptr) {
                efx.alAuxiliaryEffectSloti(reverbSlot, AL_EFFECTSLOT_EFFECT, AL_EFFECT_NULL);
            }
            efx.alDeleteAuxiliaryEffectSlots(1, &reverbSlot);
        }
        if (reverbEffect != 0 && efx.alDeleteEffects != nullptr) {
            efx.alDeleteEffects(1, &reverbEffect);
        }
        reverbSlot = 0;
        reverbEffect = 0;
        efxAvailable = false;
        efx.reset();
    }

    OneShotSlot* acquireOneShotSlot() {
        if (oneShotPool.empty()) {
            return nullptr;
        }

        const std::size_t count = oneShotPool.size();
        for (std::size_t step = 0; step < count; ++step) {
            const std::size_t idx = (poolCursor + step) % count;
            ALint state = AL_STOPPED;
            alGetSourcei(oneShotPool[idx].source, AL_SOURCE_STATE, &state);
            if (state != AL_PLAYING) {
                poolCursor = (idx + 1) % count;
                return &oneShotPool[idx];
            }
        }

        // All sources busy: steal the oldest active one-shot.
        std::size_t oldestIdx = 0;
        uint64_t oldestOrder = oneShotPool[0].playOrder;
        for (std::size_t i = 1; i < count; ++i) {
            if (oneShotPool[i].playOrder < oldestOrder) {
                oldestOrder = oneShotPool[i].playOrder;
                oldestIdx = i;
            }
        }

        alSourceStop(oneShotPool[oldestIdx].source);
        alSourcei(oneShotPool[oldestIdx].source, AL_BUFFER, 0);
        poolCursor = (oldestIdx + 1) % count;
        return &oneShotPool[oldestIdx];
    }

    void destroyAllLoopsInternal() {
        for (auto& [handle, ch] : loops) {
            (void)handle;
            if (ch.source != 0) {
                alSourceStop(ch.source);
                configureReverbSend(ch.source, false);
                alSourcei(ch.source, AL_BUFFER, 0);
                alDeleteSources(1, &ch.source);
            }
        }
        loops.clear();
    }

    void shutdownInternal() {
        if (context != nullptr) {
            alcMakeContextCurrent(context);
            destroyAllLoopsInternal();

            for (auto& slot : oneShotPool) {
                if (slot.source != 0) {
                    alSourceStop(slot.source);
                    configureReverbSend(slot.source, false);
                    alSourcei(slot.source, AL_BUFFER, 0);
                    alDeleteSources(1, &slot.source);
                    slot.source = 0;
                }
            }
            oneShotPool.clear();

            cleanupEfx();

            for (ALuint& buf : buffers) {
                if (buf != 0) {
                    alDeleteBuffers(1, &buf);
                    buf = 0;
                }
            }

            alcMakeContextCurrent(nullptr);
            alcDestroyContext(context);
            context = nullptr;
        }

        if (device != nullptr) {
            alcCloseDevice(device);
            device = nullptr;
        }

        available = false;
        efxAvailable = false;
        poolCursor = 0;
        nextPlayOrder = 1;
        nextLoopHandle = 1;
    }
};

AudioEngine::AudioEngine() : impl_(std::make_unique<Impl>()) {}

AudioEngine::~AudioEngine() {
    if (impl_) {
        impl_->shutdownInternal();
    }
}

AudioEngine::AudioEngine(AudioEngine&&) noexcept = default;
AudioEngine& AudioEngine::operator=(AudioEngine&&) noexcept = default;

bool AudioEngine::init(const std::string& overrideDir) {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    if (impl_->available || impl_->device != nullptr || impl_->context != nullptr) {
        shutdown();
    }

    impl_->device = alcOpenDevice(nullptr);
    if (impl_->device == nullptr) {
        LOG_WARN("AUDIO", "OpenAL Ausgabegerät nicht verfügbar – starte im Silent-Modus.");
        return false;
    }
    const ALCchar* devName = alcGetString(impl_->device, ALC_DEVICE_SPECIFIER);
    LOG_INFO("AUDIO", "OpenAL Ausgabegerät: " << (devName != nullptr ? devName : "(default)"));

    const bool hasEfxExt = (alcIsExtensionPresent(impl_->device, ALC_EXT_EFX_NAME) == AL_TRUE);
    if (hasEfxExt) {
        const ALCint attrs[] = {ALC_MAX_AUXILIARY_SENDS, 2, 0};
        impl_->context = alcCreateContext(impl_->device, attrs);
    }
    if (impl_->context == nullptr) {
        impl_->context = alcCreateContext(impl_->device, nullptr);
    }

    if (impl_->context == nullptr || alcMakeContextCurrent(impl_->context) != ALC_TRUE) {
        std::cerr << "[AudioEngine] Warning: Failed to create/activate OpenAL context; running in silent mode.\n";
        impl_->shutdownInternal();
        return false;
    }

    clearAlErrors();
    alDistanceModel(AL_INVERSE_DISTANCE_CLAMPED);
    alDopplerFactor(0.0f);
    alListenerf(AL_GAIN, std::clamp(impl_->masterVolume, 0.0f, 2.0f));
    alListener3f(AL_POSITION, 0.0f, 0.0f, 0.0f);
    alListener3f(AL_VELOCITY, 0.0f, 0.0f, 0.0f);
    const ALfloat defaultOrientation[6] = {0.0f, 0.0f, -1.0f, 0.0f, 1.0f, 0.0f};
    alListenerfv(AL_ORIENTATION, defaultOrientation);

    // Initialize EFX concrete bunker reverb if supported; gracefully continue without if unavailable.
    impl_->efxAvailable = impl_->initEfx();

    // Generate and upload all SoundId PCM buffers.
    for (std::size_t i = 0; i < SOUND_COUNT; ++i) {
        const auto id = static_cast<SoundId>(i);
        const PcmBuffer pcm = loadOrSynthesize(id, overrideDir);
        ALuint buf = 0;
        clearAlErrors();
        alGenBuffers(1, &buf);
        if (alGetError() == AL_NO_ERROR && buf != 0 && !pcm.samples.empty()) {
            const ALenum format = (pcm.channels == 2) ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16;
            const auto byteSize = static_cast<ALsizei>(pcm.samples.size() * sizeof(int16_t));
            alBufferData(buf, format, pcm.samples.data(), byteSize, pcm.sampleRate);
            if (alGetError() != AL_NO_ERROR) {
                alDeleteBuffers(1, &buf);
                buf = 0;
            }
        } else if (buf != 0) {
            alDeleteBuffers(1, &buf);
            buf = 0;
        }
        impl_->buffers[i] = buf;
    }

    // Pre-allocate one-shot source pool.
    impl_->oneShotPool.reserve(kOneShotPoolSize);
    for (std::size_t i = 0; i < kOneShotPoolSize; ++i) {
        ALuint src = 0;
        clearAlErrors();
        alGenSources(1, &src);
        if (alGetError() != AL_NO_ERROR || src == 0) {
            break;
        }
        alSourcei(src, AL_LOOPING, AL_FALSE);
        alSource3f(src, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
        impl_->oneShotPool.push_back(OneShotSlot{src, 0});
    }

    impl_->available = true;
    return true;
}

void AudioEngine::shutdown() {
    if (impl_) {
        impl_->shutdownInternal();
    }
}

bool AudioEngine::isAvailable() const {
    return impl_ && impl_->available;
}

bool AudioEngine::isReverbAvailable() const {
    return impl_ && impl_->available && impl_->efxAvailable;
}

unsigned int AudioEngine::reverbAuxSlot() const {
    if (!impl_ || !impl_->available || !impl_->efxAvailable) {
        return 0u;
    }
    return static_cast<unsigned int>(impl_->reverbSlot);
}

void AudioEngine::setMasterVolume(float vol) {
    if (!impl_) {
        return;
    }
    const float safeVol = std::isfinite(vol) ? std::clamp(vol, 0.0f, 2.0f) : 0.85f;
    impl_->masterVolume = safeVol;
    if (impl_->available) {
        alListenerf(AL_GAIN, safeVol);
    }
}

float AudioEngine::masterVolume() const {
    return impl_ ? impl_->masterVolume : 0.0f;
}

void AudioEngine::updateListener(const glm::vec3& pos, const glm::vec3& forward, const glm::vec3& up) {
    if (!isAvailable()) {
        return;
    }

    const glm::vec3 safePos = isFiniteVec3(pos) ? pos : glm::vec3(0.0f);

    glm::vec3 fwd = isFiniteVec3(forward) ? forward : glm::vec3(0.0f, 0.0f, -1.0f);
    const float fwdLenSq = fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z;
    if (fwdLenSq < 1e-8f) {
        fwd = glm::vec3(0.0f, 0.0f, -1.0f);
    } else {
        const float invLen = 1.0f / std::sqrt(fwdLenSq);
        fwd *= invLen;
    }

    glm::vec3 upVec = isFiniteVec3(up) ? up : glm::vec3(0.0f, 1.0f, 0.0f);
    const float upLenSq = upVec.x * upVec.x + upVec.y * upVec.y + upVec.z * upVec.z;
    if (upLenSq < 1e-8f) {
        upVec = glm::vec3(0.0f, 1.0f, 0.0f);
    } else {
        const float invLen = 1.0f / std::sqrt(upLenSq);
        upVec *= invLen;
    }

    // Guard against parallel forward/up vectors.
    const float dot = fwd.x * upVec.x + fwd.y * upVec.y + fwd.z * upVec.z;
    if (std::abs(dot) > 0.999f) {
        upVec = (std::abs(fwd.y) < 0.9f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
    }

    const ALfloat orientation[6] = {fwd.x, fwd.y, fwd.z, upVec.x, upVec.y, upVec.z};
    alListener3f(AL_POSITION, safePos.x, safePos.y, safePos.z);
    alListener3f(AL_VELOCITY, 0.0f, 0.0f, 0.0f);
    alListenerfv(AL_ORIENTATION, orientation);
}

void AudioEngine::play2D(SoundId id, float gain, float pitch) {
    if (!isAvailable() || !isValidSoundId(id)) {
        return;
    }
    const ALuint buf = impl_->buffers[static_cast<std::size_t>(id)];
    if (buf == 0) {
        return;
    }

    OneShotSlot* slot = impl_->acquireOneShotSlot();
    if (slot == nullptr) {
        return;
    }

    const float safeGain = std::isfinite(gain) ? std::clamp(gain, 0.0f, 4.0f) : 1.0f;
    const float safePitch = std::isfinite(pitch) ? std::clamp(pitch, 0.25f, 4.0f) : 1.0f;

    const ALuint src = slot->source;
    alSourceStop(src);
    alSourcei(src, AL_BUFFER, static_cast<ALint>(buf));
    alSourcei(src, AL_LOOPING, AL_FALSE);
    alSourcei(src, AL_SOURCE_RELATIVE, AL_TRUE);
    alSource3f(src, AL_POSITION, 0.0f, 0.0f, 0.0f);
    alSource3f(src, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
    alSourcef(src, AL_ROLLOFF_FACTOR, 0.0f);
    alSourcef(src, AL_REFERENCE_DISTANCE, 1.0f);
    alSourcef(src, AL_MAX_DISTANCE, 100.0f);
    alSourcef(src, AL_GAIN, safeGain);
    alSourcef(src, AL_PITCH, safePitch);
    impl_->configureReverbSend(src, false);

    slot->playOrder = impl_->nextPlayOrder++;
    alSourcePlay(src);
}

void AudioEngine::play3D(SoundId id,
                         const glm::vec3& pos,
                         float gain,
                         float pitch,
                         float refDist,
                         float maxDist,
                         bool applyReverb) {
    if (!isAvailable() || !isValidSoundId(id)) {
        return;
    }
    const ALuint buf = impl_->buffers[static_cast<std::size_t>(id)];
    if (buf == 0) {
        return;
    }

    OneShotSlot* slot = impl_->acquireOneShotSlot();
    if (slot == nullptr) {
        return;
    }

    const glm::vec3 safePos = isFiniteVec3(pos) ? pos : glm::vec3(0.0f);
    const float safeGain = std::isfinite(gain) ? std::clamp(gain, 0.0f, 4.0f) : 1.0f;
    const float safePitch = std::isfinite(pitch) ? std::clamp(pitch, 0.25f, 4.0f) : 1.0f;
    const float safeRef = std::isfinite(refDist) ? std::max(0.1f, refDist) : 2.5f;
    const float safeMax = std::isfinite(maxDist) ? std::max(safeRef + 0.1f, maxDist) : 28.0f;

    const ALuint src = slot->source;
    alSourceStop(src);
    alSourcei(src, AL_BUFFER, static_cast<ALint>(buf));
    alSourcei(src, AL_LOOPING, AL_FALSE);
    alSourcei(src, AL_SOURCE_RELATIVE, AL_FALSE);
    alSource3f(src, AL_POSITION, safePos.x, safePos.y, safePos.z);
    alSource3f(src, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
    alSourcef(src, AL_ROLLOFF_FACTOR, kDefaultRolloff);
    alSourcef(src, AL_REFERENCE_DISTANCE, safeRef);
    alSourcef(src, AL_MAX_DISTANCE, safeMax);
    alSourcef(src, AL_GAIN, safeGain);
    alSourcef(src, AL_PITCH, safePitch);
    impl_->configureReverbSend(src, applyReverb);

    slot->playOrder = impl_->nextPlayOrder++;
    alSourcePlay(src);
}

int AudioEngine::createLoop(SoundId id,
                            bool is3D,
                            bool applyReverb,
                            float refDist,
                            float maxDist) {
    if (!isAvailable() || !isValidSoundId(id)) {
        return -1;
    }
    const ALuint buf = impl_->buffers[static_cast<std::size_t>(id)];
    if (buf == 0) {
        return -1;
    }

    ALuint src = 0;
    clearAlErrors();
    alGenSources(1, &src);
    if (alGetError() != AL_NO_ERROR || src == 0) {
        return -1;
    }

    const float safeRef = std::isfinite(refDist) ? std::max(0.1f, refDist) : 2.5f;
    const float safeMax = std::isfinite(maxDist) ? std::max(safeRef + 0.1f, maxDist) : 28.0f;

    alSourcei(src, AL_BUFFER, static_cast<ALint>(buf));
    alSourcei(src, AL_LOOPING, AL_TRUE);
    alSource3f(src, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
    alSourcef(src, AL_GAIN, 0.0f);
    alSourcef(src, AL_PITCH, 1.0f);

    if (is3D) {
        alSourcei(src, AL_SOURCE_RELATIVE, AL_FALSE);
        alSource3f(src, AL_POSITION, 0.0f, 0.0f, 0.0f);
        alSourcef(src, AL_ROLLOFF_FACTOR, kDefaultRolloff);
        alSourcef(src, AL_REFERENCE_DISTANCE, safeRef);
        alSourcef(src, AL_MAX_DISTANCE, safeMax);
    } else {
        alSourcei(src, AL_SOURCE_RELATIVE, AL_TRUE);
        alSource3f(src, AL_POSITION, 0.0f, 0.0f, 0.0f);
        alSourcef(src, AL_ROLLOFF_FACTOR, 0.0f);
        alSourcef(src, AL_REFERENCE_DISTANCE, 1.0f);
        alSourcef(src, AL_MAX_DISTANCE, 100.0f);
    }

    impl_->configureReverbSend(src, applyReverb);

    const int handle = impl_->nextLoopHandle++;
    impl_->loops.emplace(handle, LoopChannel{src, id, is3D, applyReverb});
    return handle;
}

void AudioEngine::updateLoop(int handle,
                             bool playing,
                             const glm::vec3& pos,
                             float gain,
                             float pitch) {
    if (!isAvailable() || handle < 0) {
        return;
    }
    const auto it = impl_->loops.find(handle);
    if (it == impl_->loops.end()) {
        return;
    }

    const LoopChannel& ch = it->second;
    const float safeGain = std::isfinite(gain) ? std::clamp(gain, 0.0f, 4.0f) : 0.0f;
    const float safePitch = std::isfinite(pitch) ? std::clamp(pitch, 0.25f, 4.0f) : 1.0f;

    if (ch.is3D && isFiniteVec3(pos)) {
        alSource3f(ch.source, AL_POSITION, pos.x, pos.y, pos.z);
    }
    alSourcef(ch.source, AL_GAIN, safeGain);
    alSourcef(ch.source, AL_PITCH, safePitch);

    ALint state = AL_STOPPED;
    alGetSourcei(ch.source, AL_SOURCE_STATE, &state);
    if (playing) {
        if (state != AL_PLAYING) {
            alSourcePlay(ch.source);
        }
    } else {
        if (state == AL_PLAYING) {
            alSourceStop(ch.source);
        }
    }
}

void AudioEngine::destroyLoop(int handle) {
    if (!isAvailable() || handle < 0) {
        return;
    }
    const auto it = impl_->loops.find(handle);
    if (it == impl_->loops.end()) {
        return;
    }
    const ALuint src = it->second.source;
    if (src != 0) {
        alSourceStop(src);
        impl_->configureReverbSend(src, false);
        alSourcei(src, AL_BUFFER, 0);
        alDeleteSources(1, &src);
    }
    impl_->loops.erase(it);
}

void AudioEngine::stopAllLoops() {
    if (!isAvailable()) {
        return;
    }
    for (auto& [handle, ch] : impl_->loops) {
        (void)handle;
        if (ch.source != 0) {
            alSourceStop(ch.source);
            alSourcef(ch.source, AL_GAIN, 0.0f);
        }
    }
}

void AudioEngine::destroyAllLoops() {
    if (!isAvailable()) {
        return;
    }
    impl_->destroyAllLoopsInternal();
}

void AudioEngine::stopAllOneShots() {
    if (!isAvailable()) {
        return;
    }
    for (auto& slot : impl_->oneShotPool) {
        if (slot.source != 0) {
            alSourceStop(slot.source);
        }
    }
}

} // namespace horror

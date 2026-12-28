#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace horror {

enum class SoundId : uint32_t {
    FootstepWalk = 0,
    FootstepSprint,
    FootstepCrouch,
    HeavyBreathing,
    Heartbeat,
    FlashlightClick,
    GlowstickSnap,
    ItemPickup,
    CorePickup,
    DoorOpen,
    DoorSlam,
    DoorBash,
    LockerUse,
    AmbientDrone,
    LightHum,
    ExitAlarm,
    SentinelStep,
    SentinelGrowl,
    SentinelAlert,
    ListenerClick,
    ListenerShriek,
    VhsStatic,
    Jumpscare,
    UiClick,
    RadioClickOn,
    RadioClickOff,
    RadioPing,
    MimicFakePing,
    MimicStaticVoice,
    DistressBeep,
    ReviveComplete,
    DualConsoleLock,
    VaultOpen,
    LoreTapeStatic,
    LoreDistantMorse,
    FlashbangBang,
    StoneScrape,
    Count
};

constexpr std::size_t SOUND_COUNT = static_cast<std::size_t>(SoundId::Count);

struct PcmBuffer {
    std::vector<int16_t> samples;
    int sampleRate = 44100;
    int channels = 1;
};

const char* soundIdToFilename(SoundId id);

PcmBuffer synthesizeSound(SoundId id);

PcmBuffer loadOrSynthesize(SoundId id, const std::string& overrideDir = "assets/audio");

} // namespace horror

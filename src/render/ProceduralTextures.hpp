#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace horror {

enum class TextureId : uint32_t {
    WallSectorA = 0,
    WallSectorB,
    WallSectorC,
    WallSectorD,
    FloorConcrete,
    FloorGrate,
    CeilingPanel,
    DoorMetal,
    ExitGateLocked,
    ExitGateOpen,
    LockerFront,
    LockerSide,
    SignSectorA,
    SignSectorB,
    SignSectorC,
    SignSectorD,
    SignExit,
    CoreCrystal,
    BatteryPack,
    Glowstick,
    SentinelBody,
    ListenerBody,
    PipeRust,
    ServerRack,
    SurvivorSuitHost,
    SurvivorSuitClient,
    MimicRevealed,
    DualConsolePanel,
    VaultDoorMetal,
    GraffitiDontAnswer,
    GraffitiTallyMarks,
    GraffitiNotHisVoice,
    GraffitiNoExit,
    GraffitiTwoSignatures,
    GraffitiCountSteps,
    LoreBrokenTerminal,
    LoreCassetteTape,
    LoreIdBadge,
    LoreLockerScratch,
    LoreCrackedVisor,
    LoreOilRustStain,
    Count
};

inline constexpr std::size_t TEXTURE_COUNT = static_cast<std::size_t>(TextureId::Count);

// Pure CPU RGBA8 image buffer.
// Row layout matches OpenGL glTexImage2D bottom-up convention:
// row 0 = visual bottom (v = 0.0), row (height - 1) = visual top (v = 1.0).
// Intended to be uploaded with GL_NEAREST filtering for crisp PS1 visuals.
struct TextureData {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;

    bool valid() const noexcept {
        return width > 0 && height > 0 &&
               rgba.size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    }
};

// Deterministically generates a gritty retro PS1 texture (64x64 or 128x128 RGBA8) on CPU.
TextureData generateTexture(TextureId id);

// Human-readable debug name for a TextureId.
const char* textureIdName(TextureId id);

// Returns true for alpha-cutout decal textures (wall graffiti, scratches, floor oil stains)
// that contain transparent background pixels (a = 0) discarded in the scene fragment shader.
bool textureUsesAlphaCutout(TextureId id) noexcept;

} // namespace horror

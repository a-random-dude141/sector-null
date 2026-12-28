#include <gtest/gtest.h>

#include "audio/SoundSynth.hpp"
#include "render/ProceduralTextures.hpp"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace horror {
namespace {

struct ScopedTempDir {
    std::filesystem::path path;

    explicit ScopedTempDir(const std::string& suffix) {
        path = std::filesystem::temp_directory_path() /
               ("sector_null_test_" + suffix + "_" + std::to_string(static_cast<long>(::getpid())));
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }

    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

double computeRms(const std::vector<int16_t>& samples) {
    if (samples.empty()) {
        return 0.0;
    }
    double sumSq = 0.0;
    for (int16_t s : samples) {
        const double v = static_cast<double>(s);
        sumSq += v * v;
    }
    return std::sqrt(sumSq / static_cast<double>(samples.size()));
}

int computePeakAbs(const std::vector<int16_t>& samples) {
    int peak = 0;
    for (int16_t s : samples) {
        peak = std::max(peak, std::abs(static_cast<int>(s)));
    }
    return peak;
}

TEST(ProceduralAudioTest, AllSoundIdsSynthesizeValidDeterministicPcm) {
    std::set<std::string> seenFilenames;

    for (std::size_t i = 0; i < SOUND_COUNT; ++i) {
        const auto id = static_cast<SoundId>(i);
        const char* filename = soundIdToFilename(id);
        ASSERT_NE(filename, nullptr);
        const std::string fname(filename);
        SCOPED_TRACE(::testing::Message() << "SoundId=" << i << " filename=" << fname);

        EXPECT_FALSE(fname.empty());
        ASSERT_GE(fname.size(), 5u);
        EXPECT_EQ(fname.substr(fname.size() - 4), ".wav");
        EXPECT_TRUE(seenFilenames.insert(fname).second) << "Duplicate filename: " << fname;

        const PcmBuffer buf1 = synthesizeSound(id);
        EXPECT_EQ(buf1.sampleRate, 44100);
        EXPECT_EQ(buf1.channels, 1);
        EXPECT_GT(buf1.samples.size(), 1000u) << "Sound too short";

        const int peak = computePeakAbs(buf1.samples);
        const double rms = computeRms(buf1.samples);
        EXPECT_GT(peak, 2000) << "Peak amplitude unexpectedly near-silent";
        EXPECT_LE(peak, 32767) << "Peak exceeds symmetric int16 range";
        EXPECT_TRUE(std::isfinite(rms));
        EXPECT_GT(rms, 100.0) << "RMS energy unexpectedly near-zero";

        // Determinism: second call yields bit-for-bit identical output.
        const PcmBuffer buf2 = synthesizeSound(id);
        EXPECT_EQ(buf1.sampleRate, buf2.sampleRate);
        EXPECT_EQ(buf1.channels, buf2.channels);
        EXPECT_EQ(buf1.samples, buf2.samples);
    }

    // Invalid sentinel SoundId::Count handled safely.
    EXPECT_STREQ(soundIdToFilename(SoundId::Count), "");
    const PcmBuffer invalidBuf = synthesizeSound(SoundId::Count);
    EXPECT_TRUE(invalidBuf.samples.empty());
    EXPECT_EQ(invalidBuf.sampleRate, 44100);
    EXPECT_EQ(invalidBuf.channels, 1);
}

TEST(ProceduralAudioTest, FootstepLoudnessOrdering) {
    const PcmBuffer crouch = synthesizeSound(SoundId::FootstepCrouch);
    const PcmBuffer walk = synthesizeSound(SoundId::FootstepWalk);
    const PcmBuffer sprint = synthesizeSound(SoundId::FootstepSprint);

    EXPECT_LT(computePeakAbs(crouch.samples), computePeakAbs(walk.samples));
    EXPECT_LT(computePeakAbs(walk.samples), computePeakAbs(sprint.samples));
}

TEST(ProceduralAudioTest, WavOverrideLoadsAndDownmixesStereoToMonoWithFallback) {
    ScopedTempDir tmp("wav_override");
    ASSERT_TRUE(std::filesystem::exists(tmp.path));

    // Write a known stereo 48000 Hz 16-bit PCM WAV overriding SoundId::UiClick.
    const std::filesystem::path wavPath = tmp.path / soundIdToFilename(SoundId::UiClick);
    constexpr int kFrames = 256;
    constexpr int kRate = 48000;
    constexpr int kChannels = 2;

    std::vector<int16_t> stereoData(static_cast<std::size_t>(kFrames * kChannels));
    for (int f = 0; f < kFrames; ++f) {
        // Left = +16384 (~+0.5), Right = +3276 (~+0.1) => mono downmix ~+0.3 (~+9830)
        // Alternate sign every 32 frames to verify non-constant sample fidelity.
        const int16_t sign = ((f / 32) % 2 == 0) ? 1 : -1;
        stereoData[static_cast<std::size_t>(f * 2 + 0)] = static_cast<int16_t>(sign * 16384);
        stereoData[static_cast<std::size_t>(f * 2 + 1)] = static_cast<int16_t>(sign * 3276);
    }

    // Write standard little-endian 44-byte RIFF/WAVE PCM16 header + interleaved samples.
    {
        auto writeLe16 = [](std::ofstream& os, uint16_t v) {
            const char b[2] = {static_cast<char>(v & 0xFFu), static_cast<char>((v >> 8u) & 0xFFu)};
            os.write(b, 2);
        };
        auto writeLe32 = [](std::ofstream& os, uint32_t v) {
            const char b[4] = {
                static_cast<char>(v & 0xFFu),
                static_cast<char>((v >> 8u) & 0xFFu),
                static_cast<char>((v >> 16u) & 0xFFu),
                static_cast<char>((v >> 24u) & 0xFFu)
            };
            os.write(b, 4);
        };
        const uint32_t dataBytes = static_cast<uint32_t>(stereoData.size() * sizeof(int16_t));
        std::ofstream wav(wavPath, std::ios::binary);
        ASSERT_TRUE(wav.is_open());
        wav.write("RIFF", 4);
        writeLe32(wav, 36u + dataBytes);
        wav.write("WAVE", 4);
        wav.write("fmt ", 4);
        writeLe32(wav, 16u);
        writeLe16(wav, 1u); // PCM
        writeLe16(wav, static_cast<uint16_t>(kChannels));
        writeLe32(wav, static_cast<uint32_t>(kRate));
        writeLe32(wav, static_cast<uint32_t>(kRate * kChannels * 2));
        writeLe16(wav, static_cast<uint16_t>(kChannels * 2));
        writeLe16(wav, 16u);
        wav.write("data", 4);
        writeLe32(wav, dataBytes);
        for (int16_t s : stereoData) {
            writeLe16(wav, static_cast<uint16_t>(s));
        }
        ASSERT_TRUE(wav.good());
    }

    // 1. Existing override file is loaded and downmixed to mono.
    const PcmBuffer loaded = loadOrSynthesize(SoundId::UiClick, tmp.path.string());
    EXPECT_EQ(loaded.sampleRate, kRate);
    EXPECT_EQ(loaded.channels, 1);
    ASSERT_EQ(loaded.samples.size(), static_cast<std::size_t>(kFrames));

    for (int f = 0; f < kFrames; ++f) {
        const int sign = ((f / 32) % 2 == 0) ? 1 : -1;
        const int expected = sign * 9830;
        EXPECT_NEAR(static_cast<int>(loaded.samples[static_cast<std::size_t>(f)]), expected, 4);
    }

    // 2. Missing override file seamlessly falls back to procedural synthesis.
    const PcmBuffer fallback = loadOrSynthesize(SoundId::FlashlightClick, tmp.path.string());
    const PcmBuffer synth = synthesizeSound(SoundId::FlashlightClick);
    EXPECT_EQ(fallback.sampleRate, synth.sampleRate);
    EXPECT_EQ(fallback.channels, synth.channels);
    EXPECT_EQ(fallback.samples, synth.samples);

    // 3. Corrupted override file safely falls back to procedural synthesis without crashing.
    const std::filesystem::path badPath = tmp.path / soundIdToFilename(SoundId::DoorOpen);
    {
        std::ofstream bad(badPath, std::ios::binary);
        bad << "NOT_A_VALID_WAV_HEADER_12345";
    }
    const PcmBuffer badFallback = loadOrSynthesize(SoundId::DoorOpen, tmp.path.string());
    const PcmBuffer doorSynth = synthesizeSound(SoundId::DoorOpen);
    EXPECT_EQ(badFallback.sampleRate, doorSynth.sampleRate);
    EXPECT_EQ(badFallback.channels, doorSynth.channels);
    EXPECT_EQ(badFallback.samples, doorSynth.samples);
}

TEST(ProceduralTexturesTest, AllTextureIdsGenerateValidNonUniformDeterministicRgba) {
    std::set<std::string> seenNames;

    for (std::size_t i = 0; i < TEXTURE_COUNT; ++i) {
        const auto id = static_cast<TextureId>(i);
        const char* name = textureIdName(id);
        ASSERT_NE(name, nullptr);
        const std::string nameStr(name);
        SCOPED_TRACE(::testing::Message() << "TextureId=" << i << " name=" << nameStr);

        EXPECT_FALSE(nameStr.empty());
        EXPECT_NE(nameStr, "Unknown");
        EXPECT_TRUE(seenNames.insert(nameStr).second) << "Duplicate texture name: " << nameStr;

        const TextureData tex1 = generateTexture(id);
        ASSERT_TRUE(tex1.valid());
        EXPECT_TRUE(tex1.width == 64 || tex1.width == 128);
        EXPECT_TRUE(tex1.height == 64 || tex1.height == 128);
        EXPECT_EQ(tex1.rgba.size(),
                  static_cast<std::size_t>(tex1.width) * static_cast<std::size_t>(tex1.height) * 4u);

        const std::size_t pixelCount =
            static_cast<std::size_t>(tex1.width) * static_cast<std::size_t>(tex1.height);

        const bool isCutout = textureUsesAlphaCutout(id);
        std::size_t transparentPixels = 0;
        std::size_t opaquePixels = 0;

        double lumaSum = 0.0;
        double lumaSqSum = 0.0;
        double minLuma = 255.0;
        double maxLuma = 0.0;

        for (std::size_t p = 0; p < pixelCount; ++p) {
            const uint8_t r = tex1.rgba[p * 4 + 0];
            const uint8_t g = tex1.rgba[p * 4 + 1];
            const uint8_t b = tex1.rgba[p * 4 + 2];
            const uint8_t a = tex1.rgba[p * 4 + 3];
            if (isCutout) {
                EXPECT_TRUE(a == 0u || a == 255u)
                    << "Cutout decal pixel should have binary alpha (0 or 255), got " << static_cast<int>(a);
                if (a == 0u) {
                    ++transparentPixels;
                } else if (a == 255u) {
                    ++opaquePixels;
                }
            } else {
                EXPECT_EQ(a, 255u);
            }

            const double luma = 0.299 * r + 0.587 * g + 0.114 * b;
            lumaSum += luma;
            lumaSqSum += luma * luma;
            minLuma = std::min(minLuma, luma);
            maxLuma = std::max(maxLuma, luma);
        }

        if (isCutout) {
            EXPECT_GT(transparentPixels, 0u) << "Alpha-cutout texture lacks transparent (a=0) background pixels";
            EXPECT_GT(opaquePixels, 0u) << "Alpha-cutout texture lacks opaque (a=255) painted pixels";
        }

        const double mean = lumaSum / static_cast<double>(pixelCount);
        const double variance = std::max(0.0, lumaSqSum / static_cast<double>(pixelCount) - mean * mean);
        const double stddev = std::sqrt(variance);

        EXPECT_GT(mean, 10.0) << "Texture appears almost completely black";
        EXPECT_GT(maxLuma - minLuma, 20.0) << "Texture lacks dynamic range";
        EXPECT_GT(stddev, 5.0) << "Texture pixel variance too low (nearly uniform)";

        // Determinism: second generation matches bit-for-bit.
        const TextureData tex2 = generateTexture(id);
        EXPECT_EQ(tex1.width, tex2.width);
        EXPECT_EQ(tex1.height, tex2.height);
        EXPECT_EQ(tex1.rgba, tex2.rgba);
    }

    EXPECT_STREQ(textureIdName(TextureId::Count), "Unknown");
}

TEST(ProceduralTexturesTest, SectorWallsAndExitStatesAreDistinct) {
    const TextureData wallA = generateTexture(TextureId::WallSectorA);
    const TextureData wallB = generateTexture(TextureId::WallSectorB);
    const TextureData wallC = generateTexture(TextureId::WallSectorC);
    const TextureData wallD = generateTexture(TextureId::WallSectorD);

    EXPECT_NE(wallA.rgba, wallB.rgba);
    EXPECT_NE(wallA.rgba, wallC.rgba);
    EXPECT_NE(wallA.rgba, wallD.rgba);
    EXPECT_NE(wallB.rgba, wallC.rgba);
    EXPECT_NE(wallB.rgba, wallD.rgba);
    EXPECT_NE(wallC.rgba, wallD.rgba);

    const TextureData locked = generateTexture(TextureId::ExitGateLocked);
    const TextureData open = generateTexture(TextureId::ExitGateOpen);
    EXPECT_NE(locked.rgba, open.rgba);

    // Locked exit gate should have more red signal; open exit gate should have more green signal.
    uint64_t lockedRed = 0, lockedGreen = 0;
    uint64_t openRed = 0, openGreen = 0;
    for (std::size_t i = 0; i < locked.rgba.size(); i += 4) {
        lockedRed += locked.rgba[i + 0];
        lockedGreen += locked.rgba[i + 1];
    }
    for (std::size_t i = 0; i < open.rgba.size(); i += 4) {
        openRed += open.rgba[i + 0];
        openGreen += open.rgba[i + 1];
    }
    EXPECT_GT(lockedRed, lockedGreen);
    EXPECT_GT(openGreen, openRed);
}

} // namespace
} // namespace horror

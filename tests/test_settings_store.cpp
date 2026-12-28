#include "core/SettingsStore.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <unistd.h>

using namespace horror;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        std::string tmpl = (fs::temp_directory_path() / "sn-settings-XXXXXX").string();
        path = ::mkdtemp(tmpl.data());
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

} // namespace

TEST(SettingsStore, RoundTripAllFieldsExceptDebugOverlay) {
    TempDir dir;
    const fs::path file = dir.path / "nested" / "settings.cfg";
    GameSettings s;
    s.mouseSensitivity = 0.0031f;
    s.masterVolume = 0.35f;
    s.vhsIntensity = 2.0f;
    s.ps1VertexSnap = false;
    s.fovDegrees = 90.0f;
    s.invertY = true;
    s.showDebugOverlay = true;
    s.micThreshold = 0.05f;
    s.voiceVolume = 2.5f;
    s.micMuted = true;
    s.coopPort = 9000;
    s.lastJoinAddress = "10.0.0.7:9000";
    s.playerCallsign = "AGENT=7";
    s.gamepadSensitivity = 1.75f;
    ASSERT_TRUE(s.bindings.bindKey(InputAction::Interact, 0, 9));
    ASSERT_TRUE(s.bindings.bindPad(InputAction::Decoy, kPadSouth));
    ASSERT_TRUE(saveSettings(file, s));

    GameSettings r;
    loadSettings(file, r);
    EXPECT_EQ(serializeSettings(r), serializeSettings(s));
    EXPECT_EQ(r.bindings, s.bindings);
    EXPECT_FALSE(r.showDebugOverlay);
    int entries = 0;
    for ([[maybe_unused]] const auto& e : fs::directory_iterator(file.parent_path())) ++entries;
    EXPECT_EQ(entries, 1); // no temp file left behind
}

TEST(SettingsStore, CorruptAndPartialValuesFallBackPerKey) {
    TempDir dir;
    const fs::path file = dir.path / "settings.cfg";
    std::ofstream(file) << "version=99\nmaster_volume=nan\nmouse_sensitivity=inf\nvoice_volume=2,5\n"
                        << "fov_degrees=1000\ncoop_port=70000\ninvert_y=yes\ngarbage\n=x\nfuture=1\n"
                        << "key.forward=abc\nkey.back=82,0,0\nkey.left=4\npad.interact=1x\n"
                        << "player_callsign=" << std::string(100, 'A') << "\nvhs_intensity=0\n\x01\x02";
    GameSettings s;
    loadSettings(file, s);
    const GameSettings d;
    EXPECT_EQ(s.masterVolume, d.masterVolume);
    EXPECT_EQ(s.mouseSensitivity, d.mouseSensitivity);
    EXPECT_EQ(s.voiceVolume, d.voiceVolume);
    EXPECT_EQ(s.fovDegrees, 100.0f); // clamped
    EXPECT_EQ(s.coopPort, d.coopPort);
    EXPECT_EQ(s.invertY, d.invertY);
    EXPECT_EQ(s.playerCallsign, d.playerCallsign);
    EXPECT_EQ(s.vhsIntensity, 0.0f);
    EXPECT_EQ(s.bindings.key(InputAction::Forward), d.bindings.key(InputAction::Forward));
    EXPECT_EQ(s.bindings.key(InputAction::Back), 82);
    EXPECT_EQ(s.bindings.key(InputAction::Left), d.bindings.key(InputAction::Left));
    EXPECT_EQ(s.bindings.padButton(InputAction::Interact), kPadSouth);
}

TEST(SettingsStore, MissingOversizedAndUnwritable) {
    TempDir dir;
    GameSettings s;
    loadSettings(dir.path / "missing.cfg", s);
    loadSettings(dir.path, s); // a directory, not a file
    const fs::path big = dir.path / "big.cfg";
    std::ofstream(big) << "master_volume=0.1\n" << std::string(kMaxStoreFileBytes, '#');
    loadSettings(big, s);
    EXPECT_EQ(s.masterVolume, GameSettings{}.masterVolume);

    // A regular file used as directory cannot be written, even by root
    EXPECT_FALSE(saveSettings(big / "sub" / "settings.cfg", s));
    EXPECT_FALSE(saveSettings({}, s));
}

TEST(SettingsStore, ConfigDirectoryFromEnvironment) {
    const char* oldXdg = std::getenv("XDG_CONFIG_HOME");
    const char* oldHome = std::getenv("HOME");
    const std::string xdg = oldXdg ? oldXdg : "";
    const std::string home = oldHome ? oldHome : "";

    ::setenv("XDG_CONFIG_HOME", "/x", 1);
    EXPECT_EQ(defaultConfigDirectory(), fs::path("/x/sector-null"));
    ::unsetenv("XDG_CONFIG_HOME");
    ::setenv("HOME", "/h", 1);
    EXPECT_EQ(defaultConfigDirectory(), fs::path("/h/.config/sector-null"));
    ::unsetenv("HOME");
    EXPECT_TRUE(defaultConfigDirectory().empty());

    if (oldXdg) ::setenv("XDG_CONFIG_HOME", xdg.c_str(), 1);
    if (oldHome) ::setenv("HOME", home.c_str(), 1);
}

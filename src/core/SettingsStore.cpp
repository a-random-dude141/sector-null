#include "core/SettingsStore.hpp"

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <system_error>
#include <unistd.h>

namespace horror {

namespace {

template <typename T>
bool parseNumber(const std::string& text, T& out) {
    T value{};
    const char* end = text.data() + text.size();
    const auto res = std::from_chars(text.data(), end, value);
    if (res.ec != std::errc{} || res.ptr != end) {
        return false;
    }
    out = value;
    return true;
}

std::string formatFloat(float value) {
    char buf[64];
    const auto res = std::to_chars(buf, buf + sizeof(buf), value);
    return std::string(buf, res.ptr);
}

std::string cleanText(const std::string& text, std::size_t maxLen) {
    std::string out;
    for (const char c : text) {
        if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F && out.size() < maxLen) {
            out.push_back(c);
        }
    }
    return out;
}

void readFloat(const KeyValueMap& v, const char* key, float& out) {
    const auto it = v.find(key);
    float value = 0.0f;
    if (it != v.end() && parseNumber(it->second, value) && std::isfinite(value)) {
        out = value;
    }
}

void readBool(const KeyValueMap& v, const char* key, bool& out) {
    const auto it = v.find(key);
    if (it != v.end() && (it->second == "0" || it->second == "1")) {
        out = (it->second == "1");
    }
}

void readText(const KeyValueMap& v, const char* key, std::size_t maxLen, std::string& out) {
    const auto it = v.find(key);
    if (it != v.end() && !it->second.empty() && it->second.size() <= maxLen) {
        out = cleanText(it->second, maxLen);
    }
}

} // namespace

std::filesystem::path defaultConfigDirectory() {
    // The XDG spec requires absolute paths; relative values are ignored
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg != nullptr && xdg[0] == '/') {
        return std::filesystem::path(xdg) / "sector-null";
    }
    const char* home = std::getenv("HOME");
    if (home != nullptr && home[0] == '/') {
        return std::filesystem::path(home) / ".config" / "sector-null";
    }
    return {};
}

KeyValueMap readKeyValueFile(const std::filesystem::path& file) {
    KeyValueMap values;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        return values;
    }
    const auto size = std::filesystem::file_size(file, ec);
    if (ec || size > kMaxStoreFileBytes) {
        return values;
    }
    std::ifstream in(file, std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos || eq == 0) {
            continue;
        }
        values[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return values;
}

bool writeFileAtomic(const std::filesystem::path& file, const std::string& content) {
    if (file.empty()) {
        return false;
    }
    std::error_code ec;
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path(), ec);
        if (ec) {
            return false;
        }
    }
    std::filesystem::path tmp = file;
    tmp += ".tmp." + std::to_string(::getpid());
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << content;
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    std::filesystem::rename(tmp, file, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

std::string serializeSettings(const GameSettings& s) {
    std::string out = "version=1\n";
    const auto put = [&out](const std::string& key, const std::string& value) {
        out += key + '=' + value + '\n';
    };
    put("mouse_sensitivity", formatFloat(s.mouseSensitivity));
    put("master_volume", formatFloat(s.masterVolume));
    put("vhs_intensity", formatFloat(s.vhsIntensity));
    put("ps1_vertex_snap", s.ps1VertexSnap ? "1" : "0");
    put("fov_degrees", formatFloat(s.fovDegrees));
    put("invert_y", s.invertY ? "1" : "0");
    put("mic_threshold", formatFloat(s.micThreshold));
    put("voice_volume", formatFloat(s.voiceVolume));
    put("mic_muted", s.micMuted ? "1" : "0");
    put("coop_port", std::to_string(s.coopPort));
    put("last_join_address", cleanText(s.lastJoinAddress, 48));
    put("player_callsign", cleanText(s.playerCallsign, 24));
    put("gamepad_sensitivity", formatFloat(s.gamepadSensitivity));
    for (int i = 0; i < kInputActionCount; ++i) {
        const std::string id = inputActionId(static_cast<InputAction>(i));
        std::string keys;
        for (int slot = 0; slot < kKeySlots; ++slot) {
            keys += (slot ? "," : "") + std::to_string(s.bindings.keys[i][slot]);
        }
        put("key." + id, keys);
        put("pad." + id, std::to_string(s.bindings.pad[i]));
    }
    return out;
}

void applySettings(const KeyValueMap& v, GameSettings& s) {
    readFloat(v, "mouse_sensitivity", s.mouseSensitivity);
    readFloat(v, "master_volume", s.masterVolume);
    readFloat(v, "vhs_intensity", s.vhsIntensity);
    readBool(v, "ps1_vertex_snap", s.ps1VertexSnap);
    readFloat(v, "fov_degrees", s.fovDegrees);
    readBool(v, "invert_y", s.invertY);
    readFloat(v, "mic_threshold", s.micThreshold);
    readFloat(v, "voice_volume", s.voiceVolume);
    readBool(v, "mic_muted", s.micMuted);
    readText(v, "last_join_address", 48, s.lastJoinAddress);
    readText(v, "player_callsign", 24, s.playerCallsign);
    readFloat(v, "gamepad_sensitivity", s.gamepadSensitivity);

    if (const auto it = v.find("coop_port"); it != v.end()) {
        uint16_t port = 0;
        if (parseNumber(it->second, port) && port != 0) {
            s.coopPort = port;
        }
    }

    for (int i = 0; i < kInputActionCount; ++i) {
        const std::string id = inputActionId(static_cast<InputAction>(i));
        if (const auto it = v.find("key." + id); it != v.end()) {
            std::array<int, kKeySlots> keys{};
            std::size_t pos = 0;
            bool ok = true;
            for (int slot = 0; slot < kKeySlots && ok; ++slot) {
                const std::size_t comma = it->second.find(',', pos);
                ok = (slot == kKeySlots - 1) == (comma == std::string::npos) &&
                     parseNumber(it->second.substr(pos, comma - pos), keys[slot]);
                pos = comma + 1;
            }
            if (ok && keys[0] != kKeyNone) {
                s.bindings.keys[i] = keys;
            }
        }
        if (const auto it = v.find("pad." + id); it != v.end()) {
            int code = kPadNone;
            if (parseNumber(it->second, code)) {
                s.bindings.pad[i] = code;
            }
        }
    }
    s.sanitize();
}

void loadSettings(const std::filesystem::path& file, GameSettings& settings) {
    applySettings(readKeyValueFile(file), settings);
}

bool saveSettings(const std::filesystem::path& file, const GameSettings& settings) {
    return writeFileAtomic(file, serializeSettings(settings));
}

} // namespace horror

#pragma once

#include "core/Settings.hpp"

#include <filesystem>
#include <map>
#include <string>

// Headless persistence of user preferences as a small "key=value" text file.

namespace horror {

using KeyValueMap = std::map<std::string, std::string>;

inline constexpr std::size_t kMaxStoreFileBytes = 64 * 1024;

// $XDG_CONFIG_HOME/sector-null or ~/.config/sector-null; empty if neither is set
std::filesystem::path defaultConfigDirectory();

// Missing, oversized or unreadable files yield an empty map; malformed lines are skipped
KeyValueMap readKeyValueFile(const std::filesystem::path& file);
// Atomic replace (temp file + rename), creating the directory; false on failure
bool writeFileAtomic(const std::filesystem::path& file, const std::string& content);

std::string serializeSettings(const GameSettings& settings);
// Overwrites only the fields with a valid value; the result is sanitized
void applySettings(const KeyValueMap& values, GameSettings& settings);

void loadSettings(const std::filesystem::path& file, GameSettings& settings);
bool saveSettings(const std::filesystem::path& file, const GameSettings& settings);

} // namespace horror

// Settings persistence and run records of Application.

#include "app/Application.hpp"

#include "core/Logger.hpp"
#include "core/SettingsStore.hpp"

namespace horror {

std::string Application::persistableSettings() const {
    // A --join address on the command line is not a preference
    GameSettings copy = settings_;
    copy.lastJoinAddress = savedJoinAddress_;
    return serializeSettings(copy);
}

void Application::loadPersistentData(const ApplicationConfig& config) {
    settings_ = GameSettings{};
    records_ = RunRecords{};
    persist_ = false;
    recordsSaveFailed_ = false;
    saveWarned_ = false;
    saveDebounce_ = 0.0f;

    // Smoke tests never touch the user's files
    if (!config.smokeTest && !config.coopSmokeTest) {
        const std::filesystem::path dir = config.configDir.empty()
            ? defaultConfigDirectory()
            : std::filesystem::path(config.configDir);
        if (dir.empty()) {
            LOG_WARN("CONFIG", "HOME nicht gesetzt – Einstellungen werden nicht gespeichert.");
        } else {
            persist_ = true;
            settingsPath_ = dir / "settings.cfg";
            recordsPath_ = dir / "records.txt";
            loadSettings(settingsPath_, settings_);
            records_.load(recordsPath_);
        }
    }
    savedJoinAddress_ = settings_.lastJoinAddress;
    savedSettingsText_ = persistableSettings();
    ui_.setRunRecords(&records_);
}

void Application::savePersistentDataIfChanged() {
    if (!persist_) {
        return;
    }
    std::string text = persistableSettings();
    if (text == savedSettingsText_) {
        return;
    }
    if (!writeFileAtomic(settingsPath_, text) && !saveWarned_) {
        saveWarned_ = true;
        LOG_WARN("CONFIG", "Einstellungen nicht speicherbar: " << settingsPath_.string());
    }
    savedSettingsText_ = std::move(text); // retried on the next change
}

void Application::observeRunOutcome() {
    const std::optional<bool> escaped = runTracker_.observe(session_.state());
    if (!escaped) {
        return;
    }
    // Pick up results of a second instance, unless our own data could not be written
    std::error_code ec;
    if (persist_ && !recordsSaveFailed_ && std::filesystem::exists(recordsPath_, ec)) {
        records_.load(recordsPath_);
    }
    const Difficulty diff = session_.difficulty();
    const ChallengeMode mode = session_.challengeMode();
    const bool coop = session_.isCoop();
    const bool newRecord = records_.record(diff, mode, coop, *escaped, session_.elapsedTime());
    ui_.setRunResult(records_.cell(diff, mode, coop).bestEscapeSec, newRecord);
    if (persist_) {
        recordsSaveFailed_ = !records_.save(recordsPath_);
        if (recordsSaveFailed_) {
            LOG_WARN("CONFIG", "Statistik nicht speicherbar: " << recordsPath_.string());
        }
    }
}

void Application::beginRecordedRun() {
    runTracker_.arm();
    ui_.setRunResult(0.0f, false);
}

} // namespace horror

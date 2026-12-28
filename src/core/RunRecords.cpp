#include "core/RunRecords.hpp"

#include "core/SettingsStore.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace horror {

namespace {

std::string cellKey(int i) {
    return "cell." + std::to_string(i);
}

// Parses "runs,escapes,deaths,best"; rejects anything partial or implausible
bool parseCell(const std::string& text, RunRecord& out) {
    RunRecord r{};
    const char* p = text.data();
    const char* end = p + text.size();
    const auto number = [&](auto& value, bool last) {
        const auto res = std::from_chars(p, end, value);
        if (res.ec != std::errc{}) {
            return false;
        }
        p = res.ptr;
        if (last) {
            return p == end;
        }
        return p != end && *p++ == ',';
    };
    if (!number(r.runs, false) || !number(r.escapes, false) || !number(r.deaths, false) ||
        !number(r.bestEscapeSec, true)) {
        return false;
    }
    if (!std::isfinite(r.bestEscapeSec) || r.bestEscapeSec < 0.0f || r.bestEscapeSec > 1.0e7f) {
        return false;
    }
    out = r;
    return true;
}

} // namespace

int RunRecords::index(Difficulty d, ChallengeMode m, bool coop) noexcept {
    const int di = std::min(2, static_cast<int>(d));
    const int mi = std::min(2, static_cast<int>(m));
    return (coop ? 9 : 0) + di * 3 + mi;
}

bool RunRecords::record(Difficulty d, ChallengeMode m, bool coop, bool escaped, float seconds) noexcept {
    RunRecord& r = cells[index(d, m, coop)];
    ++r.runs;
    if (!escaped) {
        ++r.deaths;
        return false;
    }
    ++r.escapes;
    if (!std::isfinite(seconds) || seconds <= 0.0f) {
        return false;
    }
    if (r.bestEscapeSec > 0.0f && seconds >= r.bestEscapeSec) {
        return false;
    }
    r.bestEscapeSec = seconds;
    return true;
}

RunRecord RunRecords::totals() const noexcept {
    RunRecord t{};
    for (const RunRecord& r : cells) {
        t.runs += r.runs;
        t.escapes += r.escapes;
        t.deaths += r.deaths;
    }
    return t;
}

void RunRecords::load(const std::filesystem::path& file) {
    const KeyValueMap values = readKeyValueFile(file);
    for (int i = 0; i < static_cast<int>(cells.size()); ++i) {
        cells[i] = RunRecord{};
        if (const auto it = values.find(cellKey(i)); it != values.end()) {
            parseCell(it->second, cells[i]);
        }
    }
}

bool RunRecords::save(const std::filesystem::path& file) const {
    std::string out = "version=1\n# cell.<index>=runs,escapes,deaths,best_seconds\n";
    for (int i = 0; i < static_cast<int>(cells.size()); ++i) {
        const RunRecord& r = cells[i];
        char best[64];
        const auto res = std::to_chars(best, best + sizeof(best), r.bestEscapeSec);
        out += cellKey(i) + '=' + std::to_string(r.runs) + ',' + std::to_string(r.escapes) + ',' +
               std::to_string(r.deaths) + ',' + std::string(best, res.ptr) + '\n';
    }
    return writeFileAtomic(file, out);
}

std::optional<bool> RunOutcomeTracker::observe(GameState state) noexcept {
    if (state == GameState::Title) {
        armed_ = false;
    }
    if (!armed_ || (state != GameState::Dead && state != GameState::Escaped)) {
        return std::nullopt;
    }
    armed_ = false;
    return state == GameState::Escaped;
}

} // namespace horror

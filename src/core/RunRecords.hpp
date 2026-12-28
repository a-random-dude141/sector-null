#pragma once

#include "core/Types.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>

// Headless run statistics per map size x challenge mode x (singleplayer / co-op).

namespace horror {

struct RunRecord {
    uint32_t runs = 0;
    uint32_t escapes = 0;
    uint32_t deaths = 0;
    float bestEscapeSec = 0.0f; // 0 = no escape yet
};

struct RunRecords {
    std::array<RunRecord, 3 * 3 * 2> cells{};

    static int index(Difficulty d, ChallengeMode m, bool coop) noexcept;
    const RunRecord& cell(Difficulty d, ChallengeMode m, bool coop) const noexcept {
        return cells[index(d, m, coop)];
    }
    // Returns true if this escape set a new best time (the first escape counts)
    bool record(Difficulty d, ChallengeMode m, bool coop, bool escaped, float seconds) noexcept;
    RunRecord totals() const noexcept; // bestEscapeSec stays 0: times are not comparable

    void load(const std::filesystem::path& file);
    bool save(const std::filesystem::path& file) const;
};

// Turns the stream of game states into exactly one outcome per started run.
class RunOutcomeTracker {
public:
    void arm() noexcept { armed_ = true; }
    // true = escaped, false = died; nullopt if there is nothing to record
    std::optional<bool> observe(GameState state) noexcept;

private:
    bool armed_ = false;
};

} // namespace horror

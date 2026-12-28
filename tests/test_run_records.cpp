#include "core/RunRecords.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <unistd.h>

using namespace horror;
namespace fs = std::filesystem;

TEST(RunRecords, BestTimeOnlyFromFasterEscapes) {
    RunRecords r;
    const auto d = Difficulty::Small;
    const auto m = ChallengeMode::Normal;
    EXPECT_FALSE(r.record(d, m, false, false, 5.0f));
    EXPECT_EQ(r.cell(d, m, false).bestEscapeSec, 0.0f);
    EXPECT_TRUE(r.record(d, m, false, true, 90.0f));
    EXPECT_FALSE(r.record(d, m, false, true, 95.0f));
    EXPECT_FALSE(r.record(d, m, false, true, 90.0f));
    EXPECT_TRUE(r.record(d, m, false, true, 80.0f));
    EXPECT_EQ(r.cell(d, m, false).bestEscapeSec, 80.0f);
    EXPECT_EQ(r.cell(d, m, true).runs, 0u);
    r.record(Difficulty::Large, ChallengeMode::Nightmare, true, false, 1.0f);
    EXPECT_EQ(r.totals().runs, 6u);
    EXPECT_EQ(r.totals().escapes, 4u);
    EXPECT_EQ(r.totals().deaths, 2u);
}

TEST(RunRecords, ExactlyOncePerRun) {
    RunOutcomeTracker t;
    EXPECT_FALSE(t.observe(GameState::Dead)); // never armed
    t.arm();
    EXPECT_FALSE(t.observe(GameState::Playing));
    EXPECT_FALSE(t.observe(GameState::Paused));
    EXPECT_EQ(t.observe(GameState::Escaped), std::optional<bool>(true));
    EXPECT_FALSE(t.observe(GameState::Escaped));
    EXPECT_FALSE(t.observe(GameState::Dead));
    t.arm();
    EXPECT_FALSE(t.observe(GameState::Title)); // left mid-run
    EXPECT_FALSE(t.observe(GameState::Dead));
    t.arm();
    EXPECT_EQ(t.observe(GameState::Dead), std::optional<bool>(false));
}

TEST(RunRecords, RoundTripCorruptAndUnwritable) {
    std::string tmpl = (fs::temp_directory_path() / "sn-records-XXXXXX").string();
    const fs::path dir = ::mkdtemp(tmpl.data());
    const fs::path file = dir / "records.txt";

    RunRecords r;
    r.record(Difficulty::Medium, ChallengeMode::Easy, true, true, 123.5f);
    ASSERT_TRUE(r.save(file));
    RunRecords loaded;
    loaded.load(file);
    EXPECT_EQ(loaded.cell(Difficulty::Medium, ChallengeMode::Easy, true).bestEscapeSec, 123.5f);
    EXPECT_EQ(loaded.totals().runs, 1u);

    std::ofstream(file) << "version=1\ncell.0=1,1,0,nan\ncell.1=-1,0,0,0\ncell.2=1,2\n"
                        << "cell.3=99999999999,0,0,0\ncell.4=2,1,1,inf\ncell.5=1,0,1,0,7\n"
                        << "cell.6=3,1,2,44\ncell.400=1,1,1,1\n";
    loaded.load(file);
    EXPECT_EQ(loaded.totals().runs, 3u); // only cell.6 is valid
    loaded.load(dir / "missing");
    EXPECT_EQ(loaded.totals().runs, 0u);

    EXPECT_FALSE(r.save(file / "sub" / "records.txt"));
    fs::remove_all(dir);
}

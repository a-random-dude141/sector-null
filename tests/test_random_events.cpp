#include <gtest/gtest.h>

#include "core/Settings.hpp"
#include "gameplay/GameSession.hpp"
#include "net/NetProtocol.hpp"
#include "server/DedicatedServer.hpp"

#include <algorithm>
#include <vector>

namespace horror {
namespace {

constexpr float kDt = 0.1f;

struct Started {
    float time;
    RandomEventType type;
    SectorId sector;
};

std::vector<Started> record(uint64_t seed, ChallengeMode mode, float seconds) {
    GameSession s;
    s.startNewRun(seed, Difficulty::Medium, mode);
    std::vector<Started> out;
    RandomEventDirector director;
    director.reset(seed, mode);
    NoiseBus noise;
    std::vector<SoundEvent> sounds;
    RandomEventType last = RandomEventType::None;
    for (float t = 0.0f; t < seconds; t += kDt) {
        noise.clear();
        director.update(kDt, s.map(), s.interactables(), {s.player().position()}, noise, sounds);
        s.interactables().update(kDt, s.map(), noise, sounds);
        const RandomEventState& st = director.state();
        if (st.type != last && st.type != RandomEventType::None) {
            out.push_back(Started{t, st.type, st.sector});
        }
        last = st.type;
    }
    return out;
}

TEST(RandomEventsTest, SeededTimingAndDeterminism) {
    const auto a = record(42, ChallengeMode::Normal, 900.0f);
    const auto b = record(42, ChallengeMode::Normal, 900.0f);
    ASSERT_GE(a.size(), 4u);
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].time, b[i].time);
        EXPECT_EQ(a[i].type, b[i].type);
        EXPECT_EQ(a[i].sector, b[i].sector);
    }
    EXPECT_GE(a.front().time, RANDOM_EVENT_MIN_FIRST_SEC);
    for (std::size_t i = 1; i < a.size(); ++i) {
        EXPECT_GE(a[i].time - a[i - 1].time, 70.0f);
    }
    EXPECT_LT(record(42, ChallengeMode::Easy, 900.0f).size(),
              record(42, ChallengeMode::Nightmare, 900.0f).size());
}

TEST(RandomEventsTest, JammedDoorsBlockPlayersNotMonstersAndExpire) {
    GameSession s;
    s.startNewRun(8, Difficulty::Large, ChallengeMode::Normal);
    const glm::vec3 playerPos = s.player().position();
    bool staged = false;
    for (int sec = 0; sec < 4 && !staged; ++sec) {
        staged = s.randomEvents().trigger(RandomEventType::JammedDoors, static_cast<SectorId>(sec),
                                          s.map(), s.interactables(), {playerPos});
    }
    ASSERT_TRUE(staged);
    int jammedId = -1;
    int jammed = 0;
    for (const auto& d : s.interactables().doors()) {
        if (d.jamTimer > 0.0f) {
            ++jammed;
            jammedId = d.id;
            EXPECT_FALSE(d.isVaultDoor);
            EXPECT_GE(distXZ(d.worldPos, playerPos), DOOR_JAM_PLAYER_CLEARANCE);
        }
    }
    ASSERT_GT(jammed, 0);
    EXPECT_LE(jammed, DOOR_JAM_MAX_DOORS);
    NoiseBus noise;
    std::vector<SoundEvent> sounds;
    EXPECT_FALSE(s.interactables().toggleDoor(jammedId, false, noise, sounds));
    EXPECT_TRUE(s.interactables().applyMonsterDoorBash(jammedId, 10.0f, noise, sounds));
    s.interactables().setDoorOpenImmediate(jammedId, false);
    for (float t = 0.0f; t < DOOR_JAM_DURATION_SEC + 0.5f; t += kDt) {
        s.interactables().update(kDt, s.map(), noise, sounds);
    }
    EXPECT_TRUE(s.interactables().toggleDoor(jammedId, false, noise, sounds));
}

TEST(RandomEventsTest, AlarmEmitsNoiseAndStateResetsBetweenRuns) {
    GameSession s;
    s.startNewRun(8, Difficulty::Medium, ChallengeMode::Normal);
    s.monsters().monsters().clear();
    ASSERT_TRUE(s.randomEvents().trigger(RandomEventType::Alarm, SectorId::SectorB,
                                         s.map(), s.interactables(), {s.player().position()}));
    s.update(kDt, PlayerInput{}, GameSettings{});
    const auto& events = s.noiseBus().events();
    EXPECT_TRUE(std::any_of(events.begin(), events.end(),
                            [](const NoiseEvent& e) { return e.type == NoiseType::AlarmSiren; }));
    for (float t = 0.0f; t < ALARM_DURATION_SEC + 0.5f; t += kDt) {
        s.update(kDt, PlayerInput{}, GameSettings{});
    }
    EXPECT_EQ(s.randomEvents().state().type, RandomEventType::None);

    s.randomEvents().trigger(RandomEventType::Blackout, SectorId::SectorA, s.map(), s.interactables(), {});
    s.startTitleShowcase();
    EXPECT_EQ(s.randomEvents().state().type, RandomEventType::None);
}

TEST(RandomEventsTest, SnapshotRoundTripCarriesGadgetsEventAndJams) {
    GameSession s;
    s.startCoopRun(8, Difficulty::Large, GameMode::CoopHost, 0, ChallengeMode::Nightmare);
    s.player(0).setThrowables(3, 2);
    s.player(1).setThrowables(1, 3);
    bool staged = false;
    for (int sec = 0; sec < 4 && !staged; ++sec) {
        staged = s.randomEvents().trigger(RandomEventType::JammedDoors, static_cast<SectorId>(sec),
                                          s.map(), s.interactables(), {s.player(0).position()});
    }
    ASSERT_TRUE(staged);
    std::vector<SoundEvent> sounds;
    s.interactables().throwProjectile(s.player(0).eyePosition(), glm::vec3(0.0f), ProjectileKind::Decoy, 0, sounds);

    const auto bytes = serializeWorldSnapshot(DedicatedServer::packWorldSnapshot(s, 1));
    NetWorldSnapshot out;
    ASSERT_TRUE(deserializeWorldSnapshot(bytes.data(), bytes.size(), out));
    EXPECT_EQ(out.players[0].decoys, 3);
    EXPECT_EQ(out.players[0].flashbangs, 2);
    EXPECT_EQ(out.players[1].flashbangs, 3);
    EXPECT_EQ(out.eventType, static_cast<uint8_t>(RandomEventType::JammedDoors));
    EXPECT_NEAR(out.eventRemaining, DOOR_JAM_DURATION_SEC, 0.01f);
    EXPECT_TRUE(std::any_of(out.doors.begin(), out.doors.end(),
                            [](const NetDoorState& d) { return (d.state & DOOR_STATE_JAMMED_BIT) != 0; }));
    ASSERT_EQ(out.glowsticks.size(), 1u);
    EXPECT_NE(out.glowsticks[0].flags & GFLAG_DECOY, 0);
}

TEST(RandomEventsTest, OversizedSnapshotTrimsOldestPlainGlowsticksOnly) {
    NetWorldSnapshot snap;
    snap.doors.resize(120);
    snap.monsters.resize(8);
    snap.glowsticks.resize(40);
    for (std::size_t i = 0; i < snap.glowsticks.size(); ++i) {
        snap.glowsticks[i].id = static_cast<uint16_t>(i + 1);
    }
    snap.glowsticks[0].flags = GFLAG_DECOY;
    const auto bytes = serializeWorldSnapshot(snap);
    EXPECT_LE(bytes.size(), MAX_PACKET_SIZE);
    NetWorldSnapshot out;
    ASSERT_TRUE(deserializeWorldSnapshot(bytes.data(), bytes.size(), out));
    ASSERT_LT(out.glowsticks.size(), 40u);
    ASSERT_GT(out.glowsticks.size(), 2u);
    EXPECT_EQ(out.glowsticks.front().id, 1);
    EXPECT_EQ(out.glowsticks.back().id, 40);
}

TEST(RandomEventsTest, WorstCaseLargeCoopSnapshotFitsOnePacket) {
    for (uint64_t seed : {1ULL, 8ULL, 1337ULL, 9001ULL, 123456ULL}) {
        GameSession s;
        s.startCoopRun(seed, Difficulty::Large, GameMode::CoopHost, 0, ChallengeMode::Nightmare);
        std::vector<SoundEvent> sounds;
        // Projectiles first: they are the oldest entries and must survive trimming.
        for (int i = 0; i < 4; ++i) {
            s.interactables().throwProjectile(s.player(0).eyePosition(), glm::vec3(0.0f),
                                              ProjectileKind::Flashbang, 0, sounds);
        }
        NoiseBus noise;
        for (int i = 0; i < 36; ++i) {
            s.interactables().dropGlowstick(s.player(0).eyePosition(), glm::vec3(0.0f), noise, sounds);
        }
        const auto bytes = serializeWorldSnapshot(DedicatedServer::packWorldSnapshot(s, 1));
        ASSERT_FALSE(bytes.empty());
        EXPECT_LE(bytes.size(), MAX_PACKET_SIZE) << "seed " << seed;
        NetWorldSnapshot out;
        ASSERT_TRUE(deserializeWorldSnapshot(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.monsters.size(), s.monsters().monsters().size());
        EXPECT_EQ(std::count_if(out.glowsticks.begin(), out.glowsticks.end(), [](const NetGlowstickState& g) {
                      return (g.flags & GFLAG_FLASHBANG) != 0;
                  }), 4);
        std::printf("seed %llu: %zu bytes, %zu doors, %zu/40 sticks\n",
                    static_cast<unsigned long long>(seed), bytes.size(), out.doors.size(), out.glowsticks.size());
    }
}

} // namespace
} // namespace horror

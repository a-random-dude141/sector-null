#include <gtest/gtest.h>

#include "core/Settings.hpp"
#include "gameplay/GameSession.hpp"

namespace horror {
namespace {

constexpr float kDt = 1.0f / 60.0f;

// Open corridor along +X with a single Watcher at its far end.
struct Fixture {
    GameSession session;

    explicit Fixture(bool coop = false) {
        if (coop) {
            session.startCoopRun(3, Difficulty::Medium, GameMode::CoopHost, 0, ChallengeMode::Normal);
        } else {
            session.startNewRun(3, Difficulty::Medium, ChallengeMode::Normal);
        }
        BunkerMap& map = session.map();
        map = BunkerMap{};
        map.resize(16, 3, CellType::Wall);
        for (int gx = 1; gx <= 14; ++gx) {
            map.setCell(gx, 1, CellType::Floor);
            map.patrolWaypoints.push_back(GridCoord{gx, 1});
        }
        map.spawnCell = GridCoord{1, 1};
        map.spawnPos = tileToWorld(1, 1, 0.0f);
        map.exitCell = GridCoord{14, 1};
        map.exitPos = tileToWorld(14, 1, 0.0f);
        session.interactables().init(map, session.config(), session.challengeMode());

        session.monsters().monsters().clear();
        Monster m;
        m.id = 0;
        m.type = MonsterType::Watcher;
        m.active = true;
        m.pos = tileToWorld(6, 1, 0.0f);
        session.monsters().monsters().push_back(m);
        for (int p = 0; p < 2; ++p) {
            place(p, 1);
            look(p, 1.0f);
        }
    }

    void place(int p, int gx) { session.player(p).setPosition(tileToWorld(gx, 1, 0.0f)); }
    void look(int p, float dirX) { session.player(p).setLookDirection(glm::vec3(dirX, 0.0f, 0.0f)); }
    const Monster& watcher() { return session.monsters().monsters().front(); }

    void run(float seconds) {
        const GameSettings settings;
        for (float t = 0.0f; t < seconds; t += kDt) {
            if (session.isCoop()) {
                session.updateCoopHost(kDt, PlayerInput{}, PlayerInput{}, settings);
            } else {
                session.update(kDt, PlayerInput{}, settings);
            }
        }
    }
};

TEST(WatcherTest, FrozenWhileWatchedMovesWhenNot) {
    Fixture f;
    const glm::vec3 start = f.watcher().pos;
    f.run(3.0f);
    EXPECT_EQ(distXZ(f.watcher().pos, start), 0.0f);
    EXPECT_EQ(f.watcher().animPhase, 0.0f);
    f.look(0, -1.0f);
    f.run(1.0f);
    EXPECT_GT(distXZ(f.watcher().pos, start), 2.0f);
    EXPECT_LT(distXZ(f.watcher().pos, f.session.player().position()), distXZ(start, f.session.player().position()));
}

TEST(WatcherTest, NoCatchWhileObservedCatchWhenNot) {
    Fixture f;
    f.session.monsters().monsters().front().pos = tileToWorld(1, 1, 0.0f) + glm::vec3(0.7f, 0.0f, 0.0f);
    f.run(2.0f);
    EXPECT_EQ(f.session.player().health(), f.session.player().maxHealth());
    f.look(0, -1.0f);
    f.run(0.6f);
    EXPECT_LT(f.session.player().health(), f.session.player().maxHealth());
}

TEST(WatcherTest, EitherCoopPlayerFreezesItAndDownedOrHiddenPlayersDoNot) {
    for (int watcherPlayer = 0; watcherPlayer < 2; ++watcherPlayer) {
        Fixture f(true);
        f.look(1 - watcherPlayer, -1.0f);
        const glm::vec3 start = f.watcher().pos;
        f.run(2.0f);
        EXPECT_EQ(distXZ(f.watcher().pos, start), 0.0f);

        Player& observer = f.session.player(watcherPlayer);
        EXPECT_TRUE(MonsterManager::isObservedBy(
            observer, f.watcher(), f.session.map(), f.session.interactables().buildClosedDoorMask()));
        observer.setLifeState(PlayerLifeState::Downed);
        EXPECT_FALSE(MonsterManager::isObservedBy(
            observer, f.watcher(), f.session.map(), f.session.interactables().buildClosedDoorMask()));
        observer.setLifeState(PlayerLifeState::Alive);
        observer.setLockerStateDirect(true, 0);
        EXPECT_FALSE(MonsterManager::isObservedBy(
            observer, f.watcher(), f.session.map(), f.session.interactables().buildClosedDoorMask()));
    }
}

TEST(WatcherTest, ConeEdgeHasHysteresis) {
    Fixture f;
    Player& p = f.session.player();
    const auto observed = [&](Monster m, float deg) {
        p.setLookDirection(glm::vec3(std::cos(deg * DEG_TO_RAD), 0.0f, std::sin(deg * DEG_TO_RAD)));
        return MonsterManager::isObservedBy(p, m, f.session.map(), {});
    };
    Monster m = f.watcher();
    EXPECT_FALSE(observed(m, 55.0f));
    m.observed = true;
    EXPECT_TRUE(observed(m, 55.0f));
    EXPECT_FALSE(observed(m, 70.0f));
}

TEST(WatcherTest, LongStareMakesItRetreatOnceUnobserved) {
    Fixture f;
    const glm::vec3 start = f.watcher().pos;
    f.run(WATCHER_STARE_LIMIT_SEC + 0.5f);
    EXPECT_EQ(distXZ(f.watcher().pos, start), 0.0f);
    f.look(0, -1.0f);
    f.run(1.0f);
    EXPECT_GT(distXZ(f.watcher().pos, f.session.player().position()), 24.0f);
    EXPECT_EQ(f.session.player().health(), f.session.player().maxHealth());
}

TEST(WatcherTest, RosterAtMostOneInactiveAndNotOnEasyOrSmall) {
    const auto watchers = [](Difficulty diff, ChallengeMode mode, bool coop) {
        GameSession session;
        if (coop) {
            session.startCoopRun(11, diff, GameMode::CoopHost, 0, mode);
        } else {
            session.startNewRun(11, diff, mode);
        }
        int count = 0;
        for (const auto& m : session.monsters().monsters()) {
            if (m.type == MonsterType::Watcher) {
                EXPECT_FALSE(m.active);
                EXPECT_EQ(m.activationWave, 1);
                ++count;
            }
        }
        return count;
    };
    for (bool coop : {false, true}) {
        EXPECT_EQ(watchers(Difficulty::Medium, ChallengeMode::Normal, coop), 1);
        EXPECT_EQ(watchers(Difficulty::Large, ChallengeMode::Nightmare, coop), 1);
        EXPECT_EQ(watchers(Difficulty::Small, ChallengeMode::Nightmare, coop), 0);
        EXPECT_EQ(watchers(Difficulty::Large, ChallengeMode::Easy, coop), 0);
    }
}

TEST(WatcherTest, JumpscareAndDeathText) {
    Fixture f;
    f.session.startNewRun(3, Difficulty::Medium, ChallengeMode::Nightmare);
    f.session.monsters().monsters().clear();
    Monster m;
    m.id = 0;
    m.type = MonsterType::Watcher;
    m.active = true;
    Player& p = f.session.player();
    p.setLookDirection(glm::vec3(1.0f, 0.0f, 0.0f));
    m.pos = p.position() + glm::vec3(-0.5f, 0.0f, 0.0f);
    f.session.monsters().monsters().push_back(m);
    for (int i = 0; i < 30 && f.session.state() == GameState::Playing; ++i) {
        f.run(kDt);
    }
    EXPECT_EQ(f.session.state(), GameState::Jumpscare);
    EXPECT_NE(f.session.deathCause().find("STARRER"), std::string::npos);
    f.run(2.0f);
    EXPECT_EQ(f.session.state(), GameState::Dead);
}

} // namespace
} // namespace horror

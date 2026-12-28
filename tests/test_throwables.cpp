#include <gtest/gtest.h>

#include "core/Settings.hpp"
#include "world/MazeGenerator.hpp"
#include "gameplay/GameSession.hpp"

#include <algorithm>

namespace horror {
namespace {

constexpr float kDt = 1.0f / 60.0f;

// Straight corridor along +X.
BunkerMap corridor(int cols) {
    BunkerMap map;
    map.resize(cols + 2, 3, CellType::Wall);
    for (int gx = 1; gx <= cols; ++gx) {
        map.setCell(gx, 1, CellType::Floor);
        map.patrolWaypoints.push_back(GridCoord{gx, 1});
    }
    map.spawnCell = GridCoord{1, 1};
    map.spawnPos = tileToWorld(1, 1, 0.0f);
    map.coopSpawnPos2 = tileToWorld(1, 1, 0.0f);
    map.exitCell = GridCoord{cols, 1};
    map.exitPos = tileToWorld(cols, 1, 0.0f);
    return map;
}

void useCorridor(GameSession& session, int cols) {
    session.map() = corridor(cols);
    session.interactables().init(session.map(), session.config(), session.challengeMode());
    session.monsters().monsters().clear();
    for (int p = 0; p < 2; ++p) {
        session.player(p).setPosition(tileToWorld(1, 1, 0.0f));
        session.player(p).setLookDirection(glm::vec3(1.0f, 0.0f, 0.0f));
    }
}

Monster& addMonster(GameSession& session, MonsterType type, const glm::vec3& pos) {
    Monster m;
    m.id = static_cast<int>(session.monsters().monsters().size());
    m.type = type;
    m.active = true;
    m.pos = pos;
    m.targetPos = pos;
    m.lastKnownPlayerPos = pos;
    session.monsters().monsters().push_back(m);
    return session.monsters().monsters().back();
}

void run(GameSession& session, float seconds, const PlayerInput& first = {}) {
    const GameSettings settings;
    PlayerInput in = first;
    for (float t = 0.0f; t < seconds; t += kDt) {
        if (session.isCoop()) {
            session.updateCoopHost(kDt, in, PlayerInput{}, settings);
        } else {
            session.update(kDt, in, settings);
        }
        in = PlayerInput{};
    }
}

TEST(ThrowablesTest, ListenerWalksToTheDecoyAndTheDecoyExpires) {
    GameSession session;
    session.startNewRun(5, Difficulty::Medium, ChallengeMode::Normal);
    useCorridor(session, 14);
    addMonster(session, MonsterType::Listener, tileToWorld(13, 1, 0.0f));

    PlayerInput in;
    in.decoyPressed = true;
    run(session, kDt, in);
    EXPECT_EQ(session.player().decoys(), 0);
    ASSERT_EQ(session.interactables().glowsticks().size(), 1u);

    // Keep the thrower out of the Listener's way.
    session.player().setLifeState(PlayerLifeState::DeadSpectator);
    run(session, 2.0f);
    ASSERT_EQ(session.interactables().glowsticks().size(), 1u);
    const glm::vec3 decoy = session.interactables().glowsticks().front().pos;
    EXPECT_GT(decoy.x, tileToWorld(2, 1, 0.0f).x);
    EXPECT_LT(decoy.x, tileToWorld(13, 1, 0.0f).x);

    run(session, 8.0f);
    EXPECT_TRUE(session.interactables().glowsticks().empty());
    const Monster& listener = session.monsters().monsters().front();
    EXPECT_LT(distXZ(listener.pos, decoy), 4.0f);
}

TEST(ThrowablesTest, NoThrowWithoutStockWhenDownedOrInLocker) {
    GameSession session;
    session.startNewRun(5, Difficulty::Medium);
    useCorridor(session, 8);
    PlayerInput in;
    in.flashbangPressed = true; // none in stock
    run(session, kDt, in);
    session.player().setLifeState(PlayerLifeState::Downed);
    in.decoyPressed = true;
    session.player().setThrowables(1, 1);
    run(session, kDt, in);
    session.player().setLifeState(PlayerLifeState::Alive);
    session.player().setLockerStateDirect(true, 0);
    run(session, kDt, in);
    EXPECT_TRUE(session.interactables().glowsticks().empty());
    EXPECT_EQ(session.player().decoys(), 1);
    session.player().setThrowables(9, -2);
    EXPECT_EQ(session.player().decoys(), MAX_THROWABLES_PER_TYPE);
    EXPECT_EQ(session.player().flashbangs(), 0);
}

void flashbangStuns(bool coop) {
    GameSession session;
    if (coop) {
        session.startCoopRun(5, Difficulty::Medium, GameMode::CoopHost, 0, ChallengeMode::Normal);
    } else {
        session.startNewRun(5, Difficulty::Medium, ChallengeMode::Normal);
    }
    useCorridor(session, 14);
    addMonster(session, MonsterType::Sentinel, tileToWorld(4, 1, 0.0f));
    addMonster(session, MonsterType::Listener, tileToWorld(4, 1, 0.0f));
    if (coop) {
        Monster& mimic = addMonster(session, MonsterType::Mimic, tileToWorld(4, 1, 0.0f));
        mimic.state = MonsterState::MimicLure;
        mimic.mimicDisguised = true;
        session.player(1).setLifeState(PlayerLifeState::DeadSpectator);
    }
    for (auto& m : session.monsters().monsters()) {
        m.stunTimer = 0.05f; // stand still until the throw
    }
    session.player().setThrowables(0, 1);
    PlayerInput in;
    in.flashbangPressed = true;
    run(session, kDt, in);
    // Hold everyone in place during the fuse.
    float waited = 0.0f;
    while (!session.interactables().glowsticks().empty() && waited < 2.0f) {
        for (auto& m : session.monsters().monsters()) {
            m.pos = tileToWorld(4, 1, 0.0f);
            m.stunTimer = std::max(m.stunTimer, 0.0f);
        }
        session.player().setPosition(tileToWorld(1, 1, 0.0f));
        session.player().setReviveGraceTimer(10.0f);
        run(session, kDt);
        waited += kDt;
    }
    EXPECT_NEAR(waited, FLASHBANG_FUSE_SEC, 0.15f);
    EXPECT_GT(session.flashGlare(), 0.5f);

    const auto& monsters = session.monsters().monsters();
    EXPECT_NEAR(monsters[0].stunTimer, FLASHBANG_STUN_SEC, 0.1f);
    EXPECT_NEAR(monsters[1].stunTimer, FLASHBANG_STUN_SEC * 0.5f, 0.1f);
    if (coop) {
        EXPECT_GT(monsters[2].stunTimer, 3.0f);
        EXPECT_FALSE(monsters[2].mimicDisguised);
    }
    // A stunned monster cannot catch.
    session.player().setReviveGraceTimer(0.0f);
    session.player().setPosition(monsters[0].pos);
    run(session, 1.0f);
    EXPECT_EQ(session.state(), GameState::Playing);
    EXPECT_TRUE(session.player().isAlive());
    EXPECT_EQ(session.player().health(), session.player().maxHealth());

    session.player().setPosition(tileToWorld(14, 1, 0.0f));
    run(session, 3.0f);
    for (const auto& m : session.monsters().monsters()) {
        EXPECT_EQ(m.stunTimer, 0.0f);
    }
}

TEST(ThrowablesTest, FlashbangStunsInSingleplayer) { flashbangStuns(false); }
TEST(ThrowablesTest, FlashbangStunsInCoopIncludingMimic) { flashbangStuns(true); }

TEST(ThrowablesTest, PickupsAreAppendedAfterAllOtherItemsDeterministically) {
    for (bool coop : {false, true}) {
        const auto make = [&] {
            return coop ? MazeGenerator::generateCoop(77, Difficulty::Large, ChallengeMode::Easy)
                        : MazeGenerator::generate(77, Difficulty::Large, ChallengeMode::Easy);
        };
        const BunkerMap a = make();
        const BunkerMap b = make();
        ASSERT_EQ(a.itemSpawns.size(), b.itemSpawns.size());
        bool gadgetSeen = false;
        int gadgets = 0;
        for (std::size_t i = 0; i < a.itemSpawns.size(); ++i) {
            EXPECT_EQ(a.itemSpawns[i].cell, b.itemSpawns[i].cell);
            const bool gadget = a.itemSpawns[i].type == ItemType::NoiseDecoy ||
                                a.itemSpawns[i].type == ItemType::Flashbang;
            EXPECT_TRUE(!gadgetSeen || gadget);
            gadgetSeen = gadgetSeen || gadget;
            gadgets += gadget ? 1 : 0;
        }
        EXPECT_EQ(gadgets, coop ? 6 : 4);
    }
}

} // namespace
} // namespace horror

#include <gtest/gtest.h>

#include "ai/Monster.hpp"
#include "ai/MonsterManager.hpp"
#include "core/Math.hpp"
#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "gameplay/GameSession.hpp"
#include "gameplay/Interactables.hpp"
#include "gameplay/Player.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace horror {
namespace {

constexpr float kDt = 1.0f / 60.0f;

std::size_t utf8CodepointLength(const std::string& text) {
    std::size_t count = 0;
    for (unsigned char c : text) {
        if ((c & 0xC0u) != 0x80u) {
            ++count;
        }
    }
    return count;
}

bool hasOnlyBitmapFontChars(const std::string& text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char b0 = static_cast<unsigned char>(text[i]);
        if (b0 >= 0x20u && b0 <= 0x7Eu) {
            ++i;
            continue;
        }
        if ((b0 & 0xE0u) == 0xC0u && i + 1 < text.size()) {
            const uint32_t cp =
                (static_cast<uint32_t>(b0 & 0x1Fu) << 6) |
                static_cast<uint32_t>(static_cast<unsigned char>(text[i + 1]) & 0x3Fu);
            i += 2;
            const bool supported =
                (cp == 0x00C4u || cp == 0x00D6u || cp == 0x00DCu || // Ä Ö Ü
                 cp == 0x00E4u || cp == 0x00F6u || cp == 0x00FCu || // ä ö ü
                 cp == 0x00DFu || cp == 0x00B0u);                   // ß °
            if (!supported) {
                return false;
            }
            continue;
        }
        if ((b0 & 0xF0u) == 0xE0u && i + 2 < text.size()) {
            const uint32_t cp =
                (static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                (static_cast<uint32_t>(static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 6) |
                static_cast<uint32_t>(static_cast<unsigned char>(text[i + 2]) & 0x3Fu);
            i += 3;
            const bool supported =
                (cp == 0x2013u || cp == 0x25CFu || cp == 0x25BAu ||
                 cp == 0x25C4u || cp == 0x25A0u);
            if (!supported) {
                return false;
            }
            continue;
        }
        return false;
    }
    return true;
}

// Finds a walkable world position near `anchor` (within [minDist, maxDist]) that has a valid path
// on the map so placed monsters are never embedded inside walls.
glm::vec3 findNearbyWalkablePos(const BunkerMap& map,
                                const glm::vec3& anchor,
                                float minDist,
                                float maxDist) {
    glm::vec3 bestPos = anchor;
    float bestScore = 1e9f;
    const float mid = 0.5f * (minDist + maxDist);
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (!map.isWalkable(gx, gz)) {
                continue;
            }
            const glm::vec3 pos = tileToWorld(gx, gz, 0.0f);
            const float d = distXZ(pos, anchor);
            if (d >= minDist && d <= maxDist) {
                const float score = std::abs(d - mid);
                if (score < bestScore) {
                    bestScore = score;
                    bestPos = pos;
                }
            }
        }
    }
    return bestPos;
}

// Finds a walkable position far from `avoid` (useful to park Co-op Partner 1 out of sight/hearing).
glm::vec3 findDistantWalkablePos(const BunkerMap& map, const glm::vec3& avoid) {
    glm::vec3 bestPos = map.exitPos;
    float bestDist = -1.0f;
    for (const GridCoord wp : map.patrolWaypoints) {
        const glm::vec3 pos = tileToWorld(wp, 0.0f);
        const float d = distXZ(pos, avoid);
        if (d > bestDist) {
            bestDist = d;
            bestPos = pos;
        }
    }
    return bestPos;
}

Monster makeActiveMonster(int id, MonsterType type, const glm::vec3& pos, MonsterState state) {
    Monster m{};
    m.id = id;
    m.type = type;
    m.active = true;
    m.state = state;
    m.pos = pos;
    m.targetPos = pos;
    m.lastKnownPlayerPos = pos;
    if (state == MonsterState::Search) {
        m.stateTimer = 6.0f;
    }
    if (type == MonsterType::Mimic) {
        m.mimicDisguised = (state == MonsterState::MimicLure);
        m.mimicFlashlightOn = m.mimicDisguised;
    }
    return m;
}

// =============================================================================
// 1. Locker Anti-Camping (ALL 3 modes: Easy, Normal, Nightmare) in SP & Co-op
// =============================================================================

TEST(AntiCampAndIntroTest, UnseenLockerDispersesMonstersInSingleplayerAllModes) {
    const GameSettings settings{};
    const std::array<ChallengeMode, 3> modes = {
        ChallengeMode::Easy, ChallengeMode::Normal, ChallengeMode::Nightmare
    };
    const std::array<MonsterType, 3> types = {
        MonsterType::Sentinel, MonsterType::Listener, MonsterType::Watcher
    };

    for (ChallengeMode mode : modes) {
        for (MonsterType type : types) {
            GameSession session;
            session.startNewRun(2026ULL, Difficulty::Medium, mode);
            session.skipIntro();

            ASSERT_FALSE(session.interactables().lockers().empty());
            LockerRuntime& locker = session.interactables().lockers().front();
            const glm::vec3 lockerPos = locker.worldPos;

            // Hide player UNSEEN inside the locker
            Player& p = session.player();
            p.setPosition(locker.standPos);
            p.setLockerStateDirect(true, locker.id);
            p.setSeenEnteringLocker(false);
            locker.occupied = true;

            // Place a single monster right outside the unseen locker in Search/Patrol
            const glm::vec3 startNearLocker =
                findNearbyWalkablePos(session.map(), locker.standPos, 1.5f, 4.5f);
            session.monsters().monsters().clear();
            Monster m = makeActiveMonster(
                0,
                type,
                startNearLocker,
                (type == MonsterType::Watcher) ? MonsterState::Patrol : MonsterState::Search);
            m.lastKnownPlayerPos = locker.standPos;
            session.monsters().monsters().push_back(m);

            // Simulate 15 seconds while player stays hidden unseen in the locker
            bool sawZeroLockerNoise = true;
            float maxDistReached = 0.0f;
            float curNear7_5m = 0.0f;
            float maxNear7_5m = 0.0f;
            bool everDispersed = false;
            const int totalSteps = static_cast<int>(15.0f / kDt);
            for (int step = 0; step < totalSteps; ++step) {
                session.update(kDt, PlayerInput{}, settings);
                ASSERT_EQ(session.state(), GameState::Playing)
                    << "Player hidden unseen in locker must never be killed (mode="
                    << challengeModeName(mode) << ", type=" << static_cast<int>(type) << ")";
                EXPECT_TRUE(session.player().inLocker());
                EXPECT_FALSE(session.player().seenEnteringLocker());

                // Hidden player must not emit any NoiseBus events while inside locker
                for (const auto& evt : session.noiseBus().events()) {
                    if (evt.type != NoiseType::DoorSlam &&
                        evt.type != NoiseType::DoorOpen &&
                        evt.type != NoiseType::AlarmSiren &&
                        distXZ(evt.pos, lockerPos) < 2.0f) {
                        sawZeroLockerNoise = false;
                    }
                }

                const Monster& mon = session.monsters().monsters().front();
                const float d = distXZ(mon.pos, lockerPos);
                maxDistReached = std::max(maxDistReached, d);
                if (d < 7.5f) {
                    curNear7_5m += kDt;
                    maxNear7_5m = std::max(maxNear7_5m, curNear7_5m);
                } else {
                    curNear7_5m = 0.0f;
                }
                if (mon.disperseTimer > 0.0f) {
                    everDispersed = true;
                }
            }

            const Monster& finalMon = session.monsters().monsters().front();
            const float finalDist = distXZ(finalMon.pos, lockerPos);

            EXPECT_TRUE(sawZeroLockerNoise)
                << "Hidden unseen player inside locker must emit zero NoiseBus events";
            EXPECT_LT(maxNear7_5m, 6.5f)
                << "Monster lingered too long within 7.5m of unseen locker (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(type)
                << ", maxNear=" << maxNear7_5m << "s)";
            EXPECT_TRUE(everDispersed || maxDistReached >= 12.0f)
                << "Monster failed to trigger dispersion from unseen locker (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(type)
                << ", maxDist=" << maxDistReached << "m, finalDist=" << finalDist << "m)";
            EXPECT_TRUE(finalDist >= 12.0f || finalMon.disperseTimer > 0.0f ||
                        distXZ(finalMon.targetPos, lockerPos) >= 18.0f)
                << "Monster camped near unseen locker after 15s (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(type)
                << ", finalDist=" << finalDist << "m, disperseTimer=" << finalMon.disperseTimer << ")";
        }
    }
}

TEST(AntiCampAndIntroTest, UnseenLockerDispersesMonstersInCoopAllModes) {
    const GameSettings settings{};
    const std::array<ChallengeMode, 3> modes = {
        ChallengeMode::Easy, ChallengeMode::Normal, ChallengeMode::Nightmare
    };
    struct CoopLockerCase {
        MonsterType type;
        MonsterState initState;
    };
    const std::array<CoopLockerCase, 5> cases = {{
        {MonsterType::Sentinel, MonsterState::Search},
        {MonsterType::Listener, MonsterState::Search},
        {MonsterType::Watcher,  MonsterState::Patrol},
        {MonsterType::Mimic,    MonsterState::MimicLure},
        {MonsterType::Mimic,    MonsterState::Search},
    }};

    for (ChallengeMode mode : modes) {
        for (const auto& tc : cases) {
            const MonsterType type = tc.type;
            GameSession session;
            session.startCoopRun(3030ULL, Difficulty::Medium, GameMode::CoopHost, 0, mode);
            session.skipIntro();

            ASSERT_FALSE(session.interactables().lockers().empty());
            LockerRuntime& locker = session.interactables().lockers().front();
            const glm::vec3 lockerPos = locker.worldPos;

            // Player 0 hidden UNSEEN in locker; Player 1 parked safely far away looking away
            session.player(0).setPosition(locker.standPos);
            session.player(0).setLockerStateDirect(true, locker.id);
            session.player(0).setSeenEnteringLocker(false);
            locker.occupied = true;

            const glm::vec3 farPos = findDistantWalkablePos(session.map(), lockerPos);
            session.player(1).setPosition(farPos);
            session.player(1).setFlashlightOn(false);

            const glm::vec3 startNearLocker =
                findNearbyWalkablePos(session.map(), locker.standPos, 1.5f, 4.5f);
            session.monsters().monsters().clear();
            Monster m = makeActiveMonster(0, type, startNearLocker, tc.initState);
            m.lastKnownPlayerPos = locker.standPos;
            session.monsters().monsters().push_back(m);

            float maxDistReached = 0.0f;
            float curNear7_5m = 0.0f;
            float maxNear7_5m = 0.0f;
            bool everDispersed = false;
            const int totalSteps = static_cast<int>(15.0f / kDt);
            for (int step = 0; step < totalSteps; ++step) {
                session.updateCoopHost(kDt, PlayerInput{}, PlayerInput{}, settings);
                ASSERT_EQ(session.state(), GameState::Playing);
                ASSERT_TRUE(session.player(0).isAlive());
                ASSERT_TRUE(session.player(0).inLocker());

                const Monster& mon = session.monsters().monsters().front();
                const float d = distXZ(mon.pos, lockerPos);
                maxDistReached = std::max(maxDistReached, d);
                if (d < 7.5f) {
                    curNear7_5m += kDt;
                    maxNear7_5m = std::max(maxNear7_5m, curNear7_5m);
                } else {
                    curNear7_5m = 0.0f;
                }
                if (mon.disperseTimer > 0.0f) {
                    everDispersed = true;
                }
            }

            const Monster& finalMon = session.monsters().monsters().front();
            const float finalDist = distXZ(finalMon.pos, lockerPos);
            EXPECT_LT(maxNear7_5m, 6.5f)
                << "Co-op monster lingered too long within 7.5m of unseen locker (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(type)
                << ", maxNear=" << maxNear7_5m << "s)";
            EXPECT_GE(maxDistReached, 12.0f)
                << "Co-op monster never dispersed >= 12m away from unseen locker (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(type)
                << ", maxDist=" << maxDistReached << "m)";
            EXPECT_TRUE(finalDist >= 12.0f || finalMon.disperseTimer > 0.0f ||
                        distXZ(finalMon.targetPos, lockerPos) >= 18.0f)
                << "Co-op monster camped near unseen locker after 15s (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(type)
                << ", maxDist=" << maxDistReached << "m, everDispersed=" << everDispersed
                << ", finalDist=" << finalDist << "m, disperseTimer=" << finalMon.disperseTimer
                << ", state=" << static_cast<int>(finalMon.state)
                << ", targetDist=" << distXZ(finalMon.targetPos, lockerPos)
                << ", pathLen=" << finalMon.path.size() << ")";
        }
    }
}

TEST(AntiCampAndIntroTest, CompromisedLockerIsStillProperlyAttacked) {
    const GameSettings settings{};
    const std::array<ChallengeMode, 3> modes = {
        ChallengeMode::Easy, ChallengeMode::Normal, ChallengeMode::Nightmare
    };

    for (ChallengeMode mode : modes) {
        GameSession session;
        session.startNewRun(4040ULL, Difficulty::Medium, mode);
        session.skipIntro();

        ASSERT_FALSE(session.interactables().lockers().empty());
        LockerRuntime& locker = session.interactables().lockers().front();

        // Player enters locker SEEN by monster (compromised stealth!)
        Player& p = session.player();
        p.setPosition(locker.standPos);
        p.setLockerStateDirect(true, locker.id);
        p.setSeenEnteringLocker(true);
        locker.occupied = true;

        const glm::vec3 startNearLocker =
            findNearbyWalkablePos(session.map(), locker.standPos, 2.0f, 5.0f);
        session.monsters().monsters().clear();
        Monster m = makeActiveMonster(0, MonsterType::Sentinel, startNearLocker, MonsterState::Chase);
        m.targetLockerId = locker.id;
        m.lastKnownPlayerPos = locker.standPos;
        m.targetPos = locker.standPos;
        session.monsters().monsters().push_back(m);

        const int startHealth = p.health();
        bool attacked = false;
        const int maxSteps = static_cast<int>(8.0f / kDt);
        for (int step = 0; step < maxSteps; ++step) {
            session.update(kDt, PlayerInput{}, settings);
            if (session.state() == GameState::Jumpscare ||
                session.state() == GameState::Dead ||
                session.player().health() < startHealth ||
                !session.player().inLocker()) {
                attacked = true;
                break;
            }
        }

        EXPECT_TRUE(attacked)
            << "Compromised locker (seenEnteringLocker == true) MUST still be attacked on "
            << challengeModeName(mode);
    }
}

// =============================================================================
// 2. Co-op Downed-Body Anti-Camping (ALL 3 modes: Easy, Normal, Nightmare)
// =============================================================================

TEST(AntiCampAndIntroTest, CoopCatchingMonsterDispersesFromDownedBodyAllModes) {
    const GameSettings settings{};
    const std::array<ChallengeMode, 3> modes = {
        ChallengeMode::Easy, ChallengeMode::Normal, ChallengeMode::Nightmare
    };
    const std::array<MonsterType, 4> types = {
        MonsterType::Sentinel, MonsterType::Listener, MonsterType::Mimic, MonsterType::Watcher
    };

    for (ChallengeMode mode : modes) {
        for (MonsterType type : types) {
            GameSession session;
            session.startCoopRun(5050ULL, Difficulty::Medium, GameMode::CoopHost, 0, mode);
            session.skipIntro();

            const glm::vec3 p0Pos = session.player(0).position();
            const glm::vec3 p1Far = findDistantWalkablePos(session.map(), p0Pos);
            session.player(1).setPosition(p1Far);
            session.player(1).setFlashlightOn(false);

            // Make Player 0 face away from monster so Watcher is unobserved and catches cleanly
            session.player(0).setLookDirection(glm::vec3(-1.0f, 0.0f, 0.0f));

            session.monsters().monsters().clear();
            Monster m = makeActiveMonster(0, type, p0Pos + glm::vec3(0.35f, 0.0f, 0.0f), MonsterState::Chase);
            m.mimicDisguised = false;
            m.unobservedTime = 1.0f;
            session.monsters().monsters().push_back(m);

            // Step until Player 0 is downed (within <= 0.5s)
            bool downed = false;
            for (int step = 0; step < 30; ++step) {
                session.updateCoopHost(kDt, PlayerInput{}, PlayerInput{}, settings);
                if (session.player(0).isDowned()) {
                    downed = true;
                    break;
                }
            }
            ASSERT_TRUE(downed)
                << "Expected catching monster to down Player 0 (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(type) << ")";

            const glm::vec3 downedPos = session.player(0).position();

            // Verify downed player emits zero NoiseBus events & catching monster disperses >= 12m within 8s
            bool downedEmittedNoise = false;
            float maxDistWithin8s = 0.0f;
            const int steps8s = static_cast<int>(8.0f / kDt);
            for (int step = 0; step < steps8s; ++step) {
                session.updateCoopHost(kDt, PlayerInput{}, PlayerInput{}, settings);
                ASSERT_EQ(session.state(), GameState::Playing);
                ASSERT_TRUE(session.player(0).isDowned());

                for (const auto& evt : session.noiseBus().events()) {
                    if (evt.type != NoiseType::DoorSlam &&
                        evt.type != NoiseType::DoorOpen &&
                        evt.type != NoiseType::AlarmSiren &&
                        distXZ(evt.pos, downedPos) < 2.0f) {
                        downedEmittedNoise = true;
                    }
                }

                const Monster& mon = session.monsters().monsters().front();
                maxDistWithin8s = std::max(maxDistWithin8s, distXZ(mon.pos, downedPos));
            }

            const Monster& finalMon = session.monsters().monsters().front();
            const float finalDist = distXZ(finalMon.pos, downedPos);

            EXPECT_FALSE(downedEmittedNoise)
                << "Downed player distress beep must NOT emit NoiseBus events";
            EXPECT_GE(maxDistWithin8s, 12.0f)
                << "Catching monster did not disperse >= 12m within 8s of downing Player 0 (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(type)
                << ", maxDist=" << maxDistWithin8s << "m, finalDist=" << finalDist << "m)";
            EXPECT_GE(finalDist, 12.0f)
                << "Catching monster returned to camp downed body at 8s (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(type)
                << ", finalDist=" << finalDist << "m)";
        }
    }
}

TEST(AntiCampAndIntroTest, CoopOtherPatrollingMonstersDoNotCampDownedBodyAllModes) {
    const GameSettings settings{};
    const std::array<ChallengeMode, 3> modes = {
        ChallengeMode::Easy, ChallengeMode::Normal, ChallengeMode::Nightmare
    };

    for (ChallengeMode mode : modes) {
        GameSession session;
        session.startCoopRun(6060ULL, Difficulty::Medium, GameMode::CoopHost, 0, mode);
        session.skipIntro();

        // Player 0 is already Downed; Player 1 is safely far away
        const glm::vec3 downedPos = session.player(0).position();
        session.player(0).enterDowned(nullptr);
        const glm::vec3 p1Far = findDistantWalkablePos(session.map(), downedPos);
        session.player(1).setPosition(p1Far);
        session.player(1).setFlashlightOn(false);

        // Place Sentinel, Listener, Mimic, AND Watcher UNIT-13 near the downed body
        const glm::vec3 nearA = findNearbyWalkablePos(session.map(), downedPos, 2.0f, 5.5f);
        const glm::vec3 nearB = findNearbyWalkablePos(session.map(), downedPos, 3.0f, 6.5f);
        session.monsters().monsters().clear();
        session.monsters().monsters().push_back(
            makeActiveMonster(0, MonsterType::Sentinel, nearA, MonsterState::Patrol));
        session.monsters().monsters().push_back(
            makeActiveMonster(1, MonsterType::Listener, nearB, MonsterState::Search));
        session.monsters().monsters().push_back(
            makeActiveMonster(2, MonsterType::Mimic, nearA, MonsterState::MimicLure));
        Monster watcher = makeActiveMonster(3, MonsterType::Watcher, nearB, MonsterState::Patrol);
        watcher.unobservedTime = 1.0f;
        session.monsters().monsters().push_back(watcher);

        // Simulate 15 seconds and track consecutive time spent within 8m of the downed body
        std::array<float, 4> maxConsecutiveNear8m{0.0f, 0.0f, 0.0f, 0.0f};
        std::array<float, 4> curConsecutiveNear8m{0.0f, 0.0f, 0.0f, 0.0f};

        const int totalSteps = static_cast<int>(15.0f / kDt);
        for (int step = 0; step < totalSteps; ++step) {
            session.updateCoopHost(kDt, PlayerInput{}, PlayerInput{}, settings);
            ASSERT_EQ(session.state(), GameState::Playing);
            ASSERT_TRUE(session.player(0).isDowned());

            const auto& mons = session.monsters().monsters();
            for (std::size_t i = 0; i < mons.size(); ++i) {
                const float d = distXZ(mons[i].pos, downedPos);
                if (d < 8.0f) {
                    curConsecutiveNear8m[i] += kDt;
                    maxConsecutiveNear8m[i] = std::max(maxConsecutiveNear8m[i], curConsecutiveNear8m[i]);
                } else {
                    curConsecutiveNear8m[i] = 0.0f;
                }
            }
        }

        const auto& finalMons = session.monsters().monsters();
        for (std::size_t i = 0; i < finalMons.size(); ++i) {
            const float finalDist = distXZ(finalMons[i].pos, downedPos);
            // Allow initial 1.8s reaction + brief travel out of the 8m radius (~5.5s total max),
            // never camping for the 15s window, and end well outside 8m!
            EXPECT_LT(maxConsecutiveNear8m[i], 6.0f)
                << "Patrolling monster lingered too long within 8m of downed body (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(finalMons[i].type)
                << ", maxConsecNear8m=" << maxConsecutiveNear8m[i] << "s)";
            EXPECT_GE(finalDist, 8.0f)
                << "Patrolling monster still within 8m of downed body at 15s (mode="
                << challengeModeName(mode) << ", type=" << static_cast<int>(finalMons[i].type)
                << ", finalDist=" << finalDist << "m)";
        }
    }
}

// =============================================================================
// 3. Cryptic Run-Start VHS Intro Sequence
// =============================================================================

TEST(AntiCampAndIntroTest, RunIntroLifecycleSkipTimingAndTitleShowcase) {
    const GameSettings settings{};

    // Title showcase must NEVER activate run intro
    {
        GameSession titleSession;
        titleSession.startTitleShowcase(1337ULL, ChallengeMode::Normal);
        EXPECT_EQ(titleSession.state(), GameState::Title);
        EXPECT_FALSE(titleSession.isIntroActive());
        EXPECT_FALSE(titleSession.canSkipIntro());
        EXPECT_FLOAT_EQ(titleSession.introDuration(), RUN_INTRO_DURATION_SEC);
    }

    // Singleplayer natural expiration + queued mission banner flush
    {
        GameSession sp;
        sp.startNewRun(42ULL, Difficulty::Medium, ChallengeMode::Normal);
        EXPECT_EQ(sp.state(), GameState::Playing);
        EXPECT_TRUE(sp.isIntroActive());
        EXPECT_FALSE(sp.canSkipIntro());
        EXPECT_NEAR(sp.introElapsed(), 0.0f, 1e-4f);
        EXPECT_NEAR(sp.introProgress(), 0.0f, 1e-4f);
        EXPECT_TRUE(sp.statusBanner().empty()) << "Mission banner should stay quiet during intro";

        // Step 0.50s -> still locked (< 0.65s)
        for (int i = 0; i < 30; ++i) {
            sp.update(kDt, PlayerInput{}, settings);
        }
        EXPECT_TRUE(sp.isIntroActive());
        EXPECT_FALSE(sp.canSkipIntro());

        // Step another 0.25s (total 0.75s >= 0.65s) -> skip unlocks
        for (int i = 0; i < 15; ++i) {
            sp.update(kDt, PlayerInput{}, settings);
        }
        EXPECT_TRUE(sp.isIntroActive());
        EXPECT_TRUE(sp.canSkipIntro());
        EXPECT_GT(sp.introProgress(), 0.1f);
        EXPECT_LT(sp.introProgress(), 0.5f);

        // Pausing must make isIntroActive() false while preserving intro timer on resume
        sp.setState(GameState::Paused);
        EXPECT_FALSE(sp.isIntroActive());
        EXPECT_FALSE(sp.canSkipIntro());
        sp.setState(GameState::Playing);
        EXPECT_TRUE(sp.isIntroActive());
        EXPECT_TRUE(sp.canSkipIntro());

        // Advance past 5.2s total -> intro expires cleanly and flushes mission banner
        for (int i = 0; i < 300; ++i) {
            sp.update(kDt, PlayerInput{}, settings);
        }
        EXPECT_FALSE(sp.isIntroActive());
        EXPECT_FALSE(sp.canSkipIntro());
        EXPECT_NEAR(sp.introElapsed(), RUN_INTRO_DURATION_SEC, 1e-4f);
        EXPECT_NEAR(sp.introProgress(), 1.0f, 1e-4f);
        EXPECT_FALSE(sp.statusBanner().empty()) << "Mission banner should flush once intro finishes";
    }

    // Singleplayer & Co-op immediate skipIntro()
    {
        GameSession sp;
        sp.startNewRun(99ULL, Difficulty::Small, ChallengeMode::Easy);
        EXPECT_TRUE(sp.isIntroActive());
        sp.skipIntro();
        EXPECT_FALSE(sp.isIntroActive());
        EXPECT_FALSE(sp.canSkipIntro());
        EXPECT_FALSE(sp.statusBanner().empty());

        GameSession coopHost;
        coopHost.startCoopRun(99ULL, Difficulty::Small, GameMode::CoopHost, 0, ChallengeMode::Normal);
        EXPECT_TRUE(coopHost.isIntroActive());
        EXPECT_FALSE(coopHost.canSkipIntro());
        for (int i = 0; i < 45; ++i) {
            coopHost.updateCoopHost(kDt, PlayerInput{}, PlayerInput{}, settings);
        }
        EXPECT_TRUE(coopHost.canSkipIntro());
        coopHost.skipIntro();
        EXPECT_FALSE(coopHost.isIntroActive());
        EXPECT_FALSE(coopHost.statusBanner().empty());

        GameSession coopClient;
        coopClient.startCoopRun(99ULL, Difficulty::Small, GameMode::CoopClient, 1, ChallengeMode::Normal);
        EXPECT_TRUE(coopClient.isIntroActive());
        for (int i = 0; i < 45; ++i) {
            coopClient.updateCoopClient(kDt, PlayerInput{}, settings);
        }
        EXPECT_TRUE(coopClient.canSkipIntro());
        for (int i = 0; i < 300; ++i) {
            coopClient.updateCoopClient(kDt, PlayerInput{}, settings);
        }
        EXPECT_FALSE(coopClient.isIntroActive());
    }
}

TEST(AntiCampAndIntroTest, RunIntroVariantsAreDeterministicCrispAndModeThemed) {
    std::set<std::string> spVariants;
    std::set<std::string> coopVariants;

    for (uint64_t seed = 1ULL; seed <= 48ULL; ++seed) {
        GameSession sp1;
        GameSession sp2;
        sp1.startNewRun(seed, Difficulty::Small, ChallengeMode::Normal);
        sp2.startNewRun(seed, Difficulty::Small, ChallengeMode::Normal);

        const RunIntroData& d1 = sp1.introData();
        const RunIntroData& d2 = sp2.introData();
        EXPECT_EQ(d1.header, d2.header);
        EXPECT_EQ(d1.line1, d2.line1);
        EXPECT_EQ(d1.line2, d2.line2);
        EXPECT_EQ(d1.line3, d2.line3);

        EXPECT_FALSE(d1.header.empty());
        EXPECT_FALSE(d1.line1.empty());
        EXPECT_FALSE(d1.line2.empty());
        EXPECT_LE(utf8CodepointLength(d1.line1), 48u);
        EXPECT_LE(utf8CodepointLength(d1.line2), 48u);
        EXPECT_LE(utf8CodepointLength(d1.line3), 48u);
        EXPECT_TRUE(hasOnlyBitmapFontChars(d1.header)) << "Unsupported glyph in SP header: " << d1.header;
        EXPECT_TRUE(hasOnlyBitmapFontChars(d1.line1)) << "Unsupported glyph in SP line1: " << d1.line1;
        EXPECT_TRUE(hasOnlyBitmapFontChars(d1.line2)) << "Unsupported glyph in SP line2: " << d1.line2;
        EXPECT_TRUE(hasOnlyBitmapFontChars(d1.line3)) << "Unsupported glyph in SP line3: " << d1.line3;
        spVariants.insert(d1.line1 + "|" + d1.line2 + "|" + d1.line3);

        GameSession coop1;
        GameSession coop2;
        coop1.startCoopRun(seed, Difficulty::Small, GameMode::CoopHost, 0, ChallengeMode::Normal);
        coop2.startCoopRun(seed, Difficulty::Small, GameMode::CoopClient, 1, ChallengeMode::Normal);

        const RunIntroData& c1 = coop1.introData();
        const RunIntroData& c2 = coop2.introData();
        EXPECT_EQ(c1.header, c2.header);
        EXPECT_EQ(c1.line1, c2.line1);
        EXPECT_EQ(c1.line2, c2.line2);
        EXPECT_EQ(c1.line3, c2.line3);

        EXPECT_NE(c1.header.find("CO-OP"), std::string::npos)
            << "Expected Co-op intro header to carry Co-op theme: " << c1.header;
        EXPECT_NE(c1.line1, d1.line1)
            << "Expected Co-op intro pool to be distinct from SP intro pool";
        EXPECT_FALSE(c1.line1.empty());
        EXPECT_FALSE(c1.line2.empty());
        EXPECT_LE(utf8CodepointLength(c1.line1), 48u);
        EXPECT_LE(utf8CodepointLength(c1.line2), 48u);
        EXPECT_LE(utf8CodepointLength(c1.line3), 48u);
        EXPECT_TRUE(hasOnlyBitmapFontChars(c1.header)) << "Unsupported glyph in Co-op header: " << c1.header;
        EXPECT_TRUE(hasOnlyBitmapFontChars(c1.line1)) << "Unsupported glyph in Co-op line1: " << c1.line1;
        EXPECT_TRUE(hasOnlyBitmapFontChars(c1.line2)) << "Unsupported glyph in Co-op line2: " << c1.line2;
        EXPECT_TRUE(hasOnlyBitmapFontChars(c1.line3)) << "Unsupported glyph in Co-op line3: " << c1.line3;
        coopVariants.insert(c1.line1 + "|" + c1.line2 + "|" + c1.line3);
    }

    EXPECT_GE(spVariants.size(), 5u) << "Expected diverse SP cold-open variants across seeds";
    EXPECT_GE(coopVariants.size(), 4u) << "Expected diverse Co-op cold-open variants across seeds";
}

} // namespace
} // namespace horror

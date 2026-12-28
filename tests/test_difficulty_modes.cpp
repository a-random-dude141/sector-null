#include <gtest/gtest.h>

#include "ai/Monster.hpp"
#include "ai/MonsterManager.hpp"
#include "core/Math.hpp"
#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "gameplay/GameSession.hpp"
#include "gameplay/Interactables.hpp"
#include "gameplay/NoiseBus.hpp"
#include "gameplay/Player.hpp"
#include "net/CoopPeer.hpp"
#include "net/NetProtocol.hpp"
#include "server/DedicatedServer.hpp"
#include "world/MazeGenerator.hpp"
#include "world/Pathfinder.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace horror {
namespace {

int countItemsOfType(const BunkerMap& map, ItemType type) {
    int count = 0;
    for (const auto& item : map.itemSpawns) {
        if (item.type == type) {
            ++count;
        }
    }
    return count;
}

void pumpServerAndClients(DedicatedServer& server,
                          CoopPeer& c0,
                          CoopPeer& c1,
                          int steps,
                          float dt = DedicatedServer::FIXED_DT,
                          int sleepMs = 1) {
    for (int i = 0; i < steps; ++i) {
        server.step(dt);
        c0.update(dt);
        c1.update(dt);
        if (sleepMs > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
        }
    }
}

// =============================================================================
// 1. ChallengeMode metadata, speed invariants, escalation caps & monster rosters
// =============================================================================

TEST(DifficultyModesTest, MetadataAndSprintAlwaysOutrunsMaxEscalatedMonstersOnEasyAndNormal) {
    EXPECT_EQ(DEFAULT_CHALLENGE_MODE, ChallengeMode::Normal);
    EXPECT_EQ(clampChallengeMode(0u), ChallengeMode::Easy);
    EXPECT_EQ(clampChallengeMode(1u), ChallengeMode::Normal);
    EXPECT_EQ(clampChallengeMode(2u), ChallengeMode::Nightmare);
    EXPECT_EQ(clampChallengeMode(3u), ChallengeMode::Normal);
    EXPECT_EQ(clampChallengeMode(255u), ChallengeMode::Normal);

    EXPECT_STREQ(challengeModeName(ChallengeMode::Easy), "LEICHT");
    EXPECT_STREQ(challengeModeName(ChallengeMode::Normal), "NORMAL");
    EXPECT_STREQ(challengeModeName(ChallengeMode::Nightmare), "NIGHTMARE");
    EXPECT_GT(std::string(challengeModeSummary(ChallengeMode::Easy)).size(), 10u);
    EXPECT_GT(std::string(challengeModeSummary(ChallengeMode::Normal)).size(), 10u);
    EXPECT_GT(std::string(challengeModeSummary(ChallengeMode::Nightmare)).size(), 10u);

    const std::array<Difficulty, 3> allDiffs = {
        Difficulty::Small, Difficulty::Medium, Difficulty::Large
    };
    const std::array<ChallengeMode, 3> allModes = {
        ChallengeMode::Easy, ChallengeMode::Normal, ChallengeMode::Nightmare
    };

    for (bool isCoop : {false, true}) {
        for (Difficulty diff : allDiffs) {
            const DifficultyConfig cfg = isCoop
                ? getCoopDifficultyConfig(diff)
                : getDifficultyConfig(diff);

            for (ChallengeMode mode : allModes) {
                const BalanceProfile prof = getBalanceProfile(mode);

                // Verify actual MonsterManager escalation and roster counts
                const BunkerMap map = isCoop
                    ? MazeGenerator::generateCoop(1337ULL, diff, mode)
                    : MazeGenerator::generate(1337ULL, diff, mode);

                MonsterManager mm;
                mm.init(map, cfg, 1337ULL, mode);

                const MonsterCountLimits expectedLimits =
                    getChallengeMonsterCounts(diff, isCoop, mode);
                EXPECT_EQ(mm.activeCount(), expectedLimits.initialCount)
                    << "isCoop=" << isCoop << " diff=" << static_cast<int>(diff)
                    << " mode=" << static_cast<int>(mode);
                // UNIT-13 is appended on top of the roster on Medium/Large (not Easy).
                const int watcher =
                    (mode != ChallengeMode::Easy && diff != Difficulty::Small) ? 1 : 0;
                EXPECT_EQ(static_cast<int>(mm.monsters().size()), expectedLimits.maxCount + watcher)
                    << "isCoop=" << isCoop << " diff=" << static_cast<int>(diff)
                    << " mode=" << static_cast<int>(mode);

                if (isCoop) {
                    bool mimicActive = false;
                    for (const auto& m : mm.monsters()) {
                        if (m.type == MonsterType::Mimic && m.active) {
                            mimicActive = true;
                        }
                    }
                    EXPECT_TRUE(mimicActive)
                        << "Co-op Mimic UNIT-09 must stay active initially in all modes";
                }

                // Collect every core to reach maximum escalation
                std::vector<SoundEvent> sfx;
                std::array<Player, 2> dummyPlayers;
                dummyPlayers[0].initAtSpawn(map, cfg, map.spawnPos, 0, isCoop, mode);
                dummyPlayers[1].initAtSpawn(map, cfg, isCoop ? map.coopSpawnPos2 : map.spawnPos, 1, isCoop, mode);
                for (int c = 1; c <= cfg.coreCount; ++c) {
                    if (isCoop) {
                        mm.onCoreCollectedCoop(c, cfg.coreCount, dummyPlayers, map, sfx);
                    } else {
                        mm.onCoreCollected(c, cfg.coreCount, dummyPlayers[0].position(), map, sfx);
                    }
                }

                const float esc = mm.escalationMultiplier();
                const float maxSentinelChase = cfg.baseSentinelSpeed * prof.monsterSpeedScale * esc;
                const float maxListenerChase = cfg.baseListenerSpeed * prof.monsterSpeedScale * esc;
                const float maxMimicChase = MIMIC_CHASE_SPEED * prof.monsterSpeedScale * esc;

                if (mode == ChallengeMode::Easy || mode == ChallengeMode::Normal) {
                    EXPECT_LE(esc, prof.maxEscalationMul + 1e-4f);
                    EXPECT_LT(maxSentinelChase, prof.sprintSpeed - 0.35f)
                        << "Sentinel must never outrun player sprint on Easy/Normal";
                    EXPECT_LT(maxListenerChase, prof.sprintSpeed - 0.35f)
                        << "Listener must never outrun player sprint on Easy/Normal";
                    if (isCoop) {
                        EXPECT_LT(maxMimicChase, prof.sprintSpeed - 0.35f)
                            << "Mimic must never outrun player sprint on Easy/Normal";
                    }
                } else {
                    // Nightmare preserves exact uncapped legacy escalation parity
                    const float expectedLegacyEsc =
                        1.0f + (isCoop ? 0.05f : 0.06f) * static_cast<float>(cfg.coreCount);
                    EXPECT_NEAR(esc, expectedLegacyEsc, 1e-4f);
                    EXPECT_FLOAT_EQ(prof.sprintSpeed, PLAYER_SPRINT_SPEED);
                    EXPECT_FLOAT_EQ(prof.walkSpeed, PLAYER_WALK_SPEED);
                    EXPECT_FLOAT_EQ(prof.crouchSpeed, PLAYER_CROUCH_SPEED);
                    EXPECT_FLOAT_EQ(prof.staminaDrain, PLAYER_STAMINA_DRAIN);
                }
            }
        }
    }
}

// =============================================================================
// 2. Singleplayer Multi-Hit Survival, Adrenaline, Monster Stun & Safe Recovery
// =============================================================================

TEST(DifficultyModesTest, SingleplayerMultiHitAdrenalineStunAndSafeHeal) {
    GameSettings settings{};

    // --- A. Nightmare: 1-hit instant fatal Jumpscare ---
    {
        GameSession session;
        session.startNewRun(777ULL, Difficulty::Small, ChallengeMode::Nightmare);
        EXPECT_EQ(session.challengeMode(), ChallengeMode::Nightmare);
        EXPECT_EQ(session.player().maxHealth(), 1);
        EXPECT_EQ(session.player().health(), 1);

        ASSERT_FALSE(session.monsters().monsters().empty());
        Monster& m = session.monsters().monsters()[0];
        m.active = true;
        m.state = MonsterState::Chase;
        m.pos = session.player().position() + glm::vec3(0.25f, 0.0f, 0.0f);

        session.update(1.0f / 60.0f, PlayerInput{}, settings);
        EXPECT_EQ(session.state(), GameState::Jumpscare);
        EXPECT_EQ(session.player().health(), 0);
    }

    // --- B. Normal: 2-hit survival + adrenaline + monster stun + 45s safe heal ---
    {
        GameSession session;
        session.startNewRun(777ULL, Difficulty::Small, ChallengeMode::Normal);
        EXPECT_EQ(session.challengeMode(), ChallengeMode::Normal);
        EXPECT_EQ(session.player().maxHealth(), 2);
        EXPECT_EQ(session.player().health(), 2);
        EXPECT_FALSE(session.player().isInjured());

        // Exhaust player stamina first to verify adrenaline burst clears exhaustion & adds +45
        session.player().setStamina(10.0f);

        ASSERT_FALSE(session.monsters().monsters().empty());
        Monster& m = session.monsters().monsters()[0];
        m.active = true;
        m.state = MonsterState::Chase;
        m.pos = session.player().position() + glm::vec3(0.25f, 0.0f, 0.0f);

        // Hit 1 -> survives!
        session.update(1.0f / 60.0f, PlayerInput{}, settings);
        EXPECT_EQ(session.state(), GameState::Playing);
        EXPECT_EQ(session.player().health(), 1);
        EXPECT_TRUE(session.player().isInjured());
        EXPECT_FALSE(session.player().isExhausted());
        EXPECT_NEAR(session.player().stamina(), 55.0f, 1.5f);
        EXPECT_GT(session.player().hitGraceTimer(), 3.0f);
        EXPECT_GT(session.player().damageFlashTimer(), 0.7f);
        EXPECT_GT(m.stunTimer, 2.2f);
        EXPECT_NE(session.statusBanner().find("VERLETZT"), std::string::npos);

        // During grace/stun window, standing right next to monster must NOT deal a second hit
        for (int i = 0; i < 20; ++i) {
            m.pos = session.player().position() + glm::vec3(0.25f, 0.0f, 0.0f);
            session.update(0.05f, PlayerInput{}, settings);
            ASSERT_EQ(session.state(), GameState::Playing);
            ASSERT_EQ(session.player().health(), 1);
        }

        // Move all monsters far away (> 10m) and put them on Patrol -> safe heal after 45s
        for (auto& mon : session.monsters().monsters()) {
            mon.stunTimer = 0.0f;
            mon.state = MonsterState::Patrol;
            mon.pos = session.map().exitPos;
            if (distXZ(mon.pos, session.player().position()) < 14.0f) {
                mon.pos = session.player().position() + glm::vec3(18.0f, 0.0f, 18.0f);
            }
        }
        // Tick 40s -> not healed yet on Normal (requires 45s)
        for (int i = 0; i < 400; ++i) {
            for (auto& mon : session.monsters().monsters()) {
                mon.state = MonsterState::Patrol;
                mon.pos = session.player().position() + glm::vec3(20.0f, 0.0f, 20.0f);
            }
            session.update(0.1f, PlayerInput{}, settings);
        }
        EXPECT_EQ(session.player().health(), 1);

        // Tick another 6s (total 46s > 45s) -> healed back to 2/2 HP!
        for (int i = 0; i < 60; ++i) {
            for (auto& mon : session.monsters().monsters()) {
                mon.state = MonsterState::Patrol;
                mon.pos = session.player().position() + glm::vec3(20.0f, 0.0f, 20.0f);
            }
            session.update(0.1f, PlayerInput{}, settings);
        }
        EXPECT_EQ(session.player().health(), 2);
        EXPECT_FALSE(session.player().isInjured());

        // Now take Hit 1 -> wait for grace + stun to expire -> take Hit 2 -> fatal Jumpscare!
        m.pos = session.player().position() + glm::vec3(0.25f, 0.0f, 0.0f);
        m.state = MonsterState::Chase;
        session.update(1.0f / 60.0f, PlayerInput{}, settings);
        ASSERT_EQ(session.state(), GameState::Playing);
        ASSERT_EQ(session.player().health(), 1);

        // Expire grace & stun safely
        for (int i = 0; i < 40; ++i) {
            m.pos = session.player().position() + glm::vec3(16.0f, 0.0f, 0.0f);
            session.update(0.1f, PlayerInput{}, settings);
        }
        ASSERT_EQ(session.player().health(), 1);
        ASSERT_LE(session.player().hitGraceTimer(), 0.01f);

        m.stunTimer = 0.0f;
        m.state = MonsterState::Chase;
        m.pos = session.player().position() + glm::vec3(0.25f, 0.0f, 0.0f);
        session.update(1.0f / 60.0f, PlayerInput{}, settings);
        EXPECT_EQ(session.state(), GameState::Jumpscare);
        EXPECT_EQ(session.player().health(), 0);
    }

    // --- C. Easy: 3-hit survival + 22s safe heal + non-fatal locker pull ---
    {
        GameSession session;
        session.startNewRun(777ULL, Difficulty::Small, ChallengeMode::Easy);
        EXPECT_EQ(session.player().maxHealth(), 3);
        EXPECT_EQ(session.player().health(), 3);

        ASSERT_FALSE(session.interactables().lockers().empty());
        LockerRuntime& lk = session.interactables().lockers()[0];
        NoiseBus dummyNoise;
        std::vector<SoundEvent> dummySfx;
        session.player().enterLocker(lk, /*witnessed=*/true, dummyNoise, dummySfx);
        ASSERT_TRUE(session.player().inLocker());

        Monster& m = session.monsters().monsters()[0];
        m.active = true;
        m.state = MonsterState::Chase;
        m.targetLockerId = lk.id;
        m.pos = lk.standPos;

        // Pulled from locker on Easy: survives with 2/3 HP and exited locker!
        session.update(1.0f / 60.0f, PlayerInput{}, settings);
        EXPECT_EQ(session.state(), GameState::Playing);
        EXPECT_FALSE(session.player().inLocker());
        EXPECT_EQ(session.player().health(), 2);
        EXPECT_GT(session.player().hitGraceTimer(), 3.6f);
        EXPECT_GT(m.stunTimer, 3.0f);

        // Safe heal recovers +1 HP within 22.5s on Easy
        for (int i = 0; i < 230; ++i) {
            for (auto& mon : session.monsters().monsters()) {
                mon.stunTimer = 0.0f;
                mon.state = MonsterState::Patrol;
                mon.pos = session.player().position() + glm::vec3(20.0f, 0.0f, 20.0f);
            }
            session.update(0.1f, PlayerInput{}, settings);
        }
        EXPECT_EQ(session.player().health(), 3);
    }
}

// =============================================================================
// 3. Co-op Downed Timers, Revive Durations, Solo Override & Sector Hint Banner
// =============================================================================

TEST(DifficultyModesTest, CoopDownedReviveSoloOverrideAndSectorHint) {
    GameSettings settings{};

    struct CoopModeCase {
        ChallengeMode mode;
        float expectedDowned;
        float expectedRevive;
        float expectedReviveGrace;
        float expectedSoloOverride;
        bool expectSectorHint;
    };

    const std::array<CoopModeCase, 3> cases = {{
        {ChallengeMode::Easy,      150.0f, 2.5f, 4.5f, 3.5f, true},
        {ChallengeMode::Normal,    110.0f, 3.0f, 3.5f, 4.5f, true},
        {ChallengeMode::Nightmare,  60.0f, 4.0f, 2.5f, 6.0f, false}
    }};

    for (const auto& tc : cases) {
        GameSession session;
        session.startCoopRun(424242ULL, Difficulty::Small, GameMode::CoopHost, 0, tc.mode);
        ASSERT_EQ(session.challengeMode(), tc.mode);
        (void)session.consumeCoopEvents();

        // Trigger a monster catch on remote player (Slot 1)
        Player& p1 = session.player(1);
        ASSERT_FALSE(session.monsters().monsters().empty());
        Monster& catcher = session.monsters().monsters()[0];
        catcher.active = true;
        catcher.state = MonsterState::Chase;
        catcher.pos = p1.position() + glm::vec3(0.25f, 0.0f, 0.0f);

        session.updateCoopHost(1.0f / 60.0f, PlayerInput{}, PlayerInput{}, settings);
        ASSERT_TRUE(p1.isDowned());
        EXPECT_NEAR(p1.downedTimer(), tc.expectedDowned, 0.2f);
        EXPECT_EQ(catcher.state, MonsterState::Search);

        // Verify PlayerDowned CoopEventNotice & HUD status banner sector hint
        const SectorId downedSec = session.map().getSector(worldToTile(p1.position()));
        const auto events = session.consumeCoopEvents();
        bool foundDownedEvent = false;
        for (const auto& ev : events) {
            if (ev.type == static_cast<uint8_t>(CoopEventType::PlayerDowned)) {
                foundDownedEvent = true;
                EXPECT_EQ(ev.actorId, 1u);
                EXPECT_EQ(ev.param, static_cast<uint32_t>(downedSec));
            }
        }
        EXPECT_TRUE(foundDownedEvent);

        const std::string banner = session.statusBanner();
        const std::string secLbl = sectorLabel(downedSec);
        if (tc.expectSectorHint) {
            EXPECT_NE(banner.find(secLbl), std::string::npos)
                << "Expected sector hint '" << secLbl << "' in banner: " << banner;
        } else {
            EXPECT_EQ(banner.find("SEKTOR"), std::string::npos)
                << "Nightmare must NOT show sector hint in banner: " << banner;
        }

        // Move all monsters safely away and test revive duration!
        for (auto& mon : session.monsters().monsters()) {
            mon.pos = session.map().exitPos;
            mon.state = MonsterState::Patrol;
        }
        Player& p0 = session.player(0);
        p0.setPosition(p1.position() + glm::vec3(0.9f, 0.0f, 0.0f));
        p0.setLookDirection(p1.position() - p0.position());

        PlayerInput holdInteract{};
        holdInteract.interactHeld = true;

        // Tick to just under expectedRevive -> should STILL be downed
        const float preTime = tc.expectedRevive - 0.25f;
        const int preSteps = static_cast<int>(std::floor(preTime / 0.05f));
        for (int i = 0; i < preSteps; ++i) {
            for (auto& mon : session.monsters().monsters()) {
                mon.pos = session.map().exitPos;
                mon.state = MonsterState::Patrol;
            }
            session.updateCoopHost(0.05f, holdInteract, PlayerInput{}, settings);
        }
        EXPECT_TRUE(p1.isDowned()) << "Revive finished too early for mode " << static_cast<int>(tc.mode);

        // Tick remaining ~0.45s -> should now be revived with mode's reviveGraceDuration!
        for (int i = 0; i < 10 && p1.isDowned(); ++i) {
            for (auto& mon : session.monsters().monsters()) {
                mon.pos = session.map().exitPos;
                mon.state = MonsterState::Patrol;
            }
            session.updateCoopHost(0.05f, holdInteract, PlayerInput{}, settings);
        }
        ASSERT_TRUE(p1.isAlive()) << "Revive failed to complete for mode " << static_cast<int>(tc.mode);
        EXPECT_NEAR(p1.reviveGraceTimer(), tc.expectedReviveGrace, 0.2f);

        // Test Solo Emergency Override duration on a Supply Vault DualConsole when partner is DeadSpectator!
        ASSERT_FALSE(session.interactables().dualConsoles().empty());
        DualConsoleRuntime* vaultConsole = nullptr;
        for (auto& dc : session.interactables().dualConsoles()) {
            if (!dc.isExit && !dc.unlocked) {
                vaultConsole = &dc;
                break;
            }
        }
        ASSERT_NE(vaultConsole, nullptr);

        p1.enterDeadSpectator();
        p0.setPosition(vaultConsole->posA + vaultConsole->facingA * 0.85f);
        p0.setLookDirection(vaultConsole->posA - p0.position());

        // Tick to just under expectedSoloOverride -> should STILL be locked
        const float preSolo = tc.expectedSoloOverride - 0.30f;
        const int preSoloSteps = static_cast<int>(std::floor(preSolo / 0.05f));
        for (int i = 0; i < preSoloSteps; ++i) {
            for (auto& mon : session.monsters().monsters()) {
                mon.pos = session.map().exitPos;
                mon.state = MonsterState::Patrol;
            }
            session.updateCoopHost(0.05f, holdInteract, PlayerInput{}, settings);
        }
        EXPECT_FALSE(vaultConsole->unlocked)
            << "Solo override unlocked too early for mode " << static_cast<int>(tc.mode);

        // Tick another 0.5s -> unlocked!
        for (int i = 0; i < 12 && !vaultConsole->unlocked; ++i) {
            for (auto& mon : session.monsters().monsters()) {
                mon.pos = session.map().exitPos;
                mon.state = MonsterState::Patrol;
            }
            session.updateCoopHost(0.05f, holdInteract, PlayerInput{}, settings);
        }
        EXPECT_TRUE(vaultConsole->unlocked)
            << "Solo override did not unlock in time for mode " << static_cast<int>(tc.mode);
    }
}

// =============================================================================
// 4. Battery Drain Scaling, Pickup Charge & 0% Emergency Light
// =============================================================================

TEST(DifficultyModesTest, BatteryDrainPickupAmountsAndEmergencyLightAtZero) {
    GameSettings settings{};
    const DifficultyConfig medCfg = getDifficultyConfig(Difficulty::Medium);

    struct BatteryCase {
        ChallengeMode mode;
        float expectedDrainScale;
        float expectedPickupPct;
        std::string expectedBannerSubstr;
        bool expectEmergencyLight;
    };

    const std::array<BatteryCase, 3> cases = {{
        {ChallengeMode::Easy,      0.35f, 60.0f, "+60%", true},
        {ChallengeMode::Normal,    0.55f, 50.0f, "+50%", true},
        {ChallengeMode::Nightmare, 1.00f, 40.0f, "+40%", false}
    }};

    for (const auto& tc : cases) {
        GameSession session;
        session.startNewRun(9001ULL, Difficulty::Medium, tc.mode);
        Player& p = session.player();

        // Check drain rate scaling
        EXPECT_NEAR(p.batteryDrainPerSec(), medCfg.batteryDrainPerSec * tc.expectedDrainScale, 1e-4f);

        // Check Battery pickup charge & banner
        PickupRuntime* batPickup = nullptr;
        for (auto& pk : session.interactables().pickups()) {
            if (pk.type == ItemType::Battery && !pk.collected) {
                batPickup = &pk;
                break;
            }
        }
        ASSERT_NE(batPickup, nullptr);

        p.setBattery(20.0f);
        p.setFlashlightOn(false);
        p.setPosition(glm::vec3(batPickup->worldPos.x, 0.0f, batPickup->worldPos.z));
        p.setLookDirection(glm::vec3(0.0f, -0.9f, -0.1f));

        // Move monsters away so they don't interrupt
        for (auto& mon : session.monsters().monsters()) {
            mon.pos = session.map().exitPos;
            mon.state = MonsterState::Patrol;
        }

        PlayerInput interactIn{};
        interactIn.interactPressed = true;
        session.update(1.0f / 60.0f, interactIn, settings);
        ASSERT_TRUE(batPickup->collected);
        EXPECT_NEAR(p.battery(), 20.0f + tc.expectedPickupPct, 0.1f);
        EXPECT_NE(session.statusBanner().find(tc.expectedBannerSubstr), std::string::npos)
            << "Expected '" << tc.expectedBannerSubstr << "' in banner: " << session.statusBanner();

        // Drain battery down to 0% while flashlight is ON
        p.setFlashlightOn(true);
        p.setBattery(0.05f);
        session.update(0.1f, PlayerInput{}, settings);
        session.update(0.1f, PlayerInput{}, settings);

        EXPECT_FLOAT_EQ(p.battery(), 0.0f);
        if (tc.expectEmergencyLight) {
            EXPECT_TRUE(p.flashlightOn()) << "Emergency light should keep flashlight active at 0%";
            EXPECT_TRUE(p.emergencyLightActive());
            EXPECT_GT(p.flashlightFlicker(), 0.0f);

            // Can toggle off and back on into emergency light mode
            PlayerInput toggle{};
            toggle.flashlightPressed = true;
            session.update(1.0f / 60.0f, toggle, settings);
            EXPECT_FALSE(p.flashlightOn());
            EXPECT_FALSE(p.emergencyLightActive());
            session.update(1.0f / 60.0f, toggle, settings);
            EXPECT_TRUE(p.flashlightOn());
            EXPECT_TRUE(p.emergencyLightActive());
        } else {
            EXPECT_FALSE(p.flashlightOn()) << "Nightmare must hard-disable flashlight at 0%";
            EXPECT_FALSE(p.emergencyLightActive());
            PlayerInput toggle{};
            toggle.flashlightPressed = true;
            session.update(1.0f / 60.0f, toggle, settings);
            EXPECT_FALSE(p.flashlightOn());
        }
    }
}

// =============================================================================
// 5. Door Bash Duration & Sentinel/Listener Sensory Scaling
// =============================================================================

TEST(DifficultyModesTest, DoorBashDurationAndSentinelListenerSensesScaleByMode) {
    const BunkerMap map = MazeGenerator::generate(12345ULL, Difficulty::Small, ChallengeMode::Normal);
    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Small);

    // 1. Door bash duration: Easy 5.0s, Normal 4.0s, Nightmare 2.8s
    for (const auto& [mode, expectedDur] : std::array<std::pair<ChallengeMode, float>, 3>{{
             {ChallengeMode::Easy, 5.0f},
             {ChallengeMode::Normal, 4.0f},
             {ChallengeMode::Nightmare, 2.8f}
         }}) {
        const BalanceProfile prof = getBalanceProfile(mode);
        EXPECT_FLOAT_EQ(prof.doorForceDuration, expectedDur);

        WorldInteractables interactables;
        interactables.init(map, cfg, mode);
        ASSERT_FALSE(interactables.doors().empty());
        const int doorId = interactables.doors()[0].id;
        interactables.setDoorOpenImmediate(doorId, false);

        NoiseBus noise;
        std::vector<SoundEvent> sfx;

        // Bash for (expectedDur - 0.3s) -> must NOT burst open yet
        bool opened = false;
        const int preSteps = static_cast<int>(std::floor((expectedDur - 0.3f) / 0.1f));
        for (int i = 0; i < preSteps; ++i) {
            opened = interactables.applyMonsterDoorBash(doorId, 0.1f, noise, sfx, prof.doorForceDuration);
            ASSERT_FALSE(opened) << "Door broke too early for mode " << static_cast<int>(mode);
        }

        // Bash another 0.5s -> must burst open now
        for (int i = 0; i < 6 && !opened; ++i) {
            opened = interactables.applyMonsterDoorBash(doorId, 0.1f, noise, sfx, prof.doorForceDuration);
        }
        EXPECT_TRUE(opened) << "Door failed to break after expected duration for mode "
                            << static_cast<int>(mode);
    }

    // 2. Sentinel vision range & cone scaling
    const BalanceProfile easyProf = getBalanceProfile(ChallengeMode::Easy);
    const BalanceProfile normProf = getBalanceProfile(ChallengeMode::Normal);
    const BalanceProfile nightProf = getBalanceProfile(ChallengeMode::Nightmare);

    EXPECT_NEAR(Monster::sentinelVisionRange(true, false, easyProf), 16.0f * 0.70f, 1e-3f);
    EXPECT_NEAR(Monster::sentinelVisionRange(true, false, normProf), 16.0f * 0.82f, 1e-3f);
    EXPECT_NEAR(Monster::sentinelVisionRange(true, false, nightProf), 16.0f, 1e-3f);
    EXPECT_LT(easyProf.sentinelVisionHalfAngleDeg, normProf.sentinelVisionHalfAngleDeg);
    EXPECT_LT(normProf.sentinelVisionHalfAngleDeg, nightProf.sentinelVisionHalfAngleDeg);

    // 3. Listener WalkStep hearing dampening vs SprintStep
    Monster listener{};
    listener.type = MonsterType::Listener;
    listener.active = true;
    listener.pos = glm::vec3(0.0f, 0.0f, 0.0f);

    // Base WalkStep radius is ~7.5m; Listener hearingMultiplier = 1.15 -> ~8.625m on Nightmare,
    // ~5.04m on Normal (0.78 * 0.75), ~2.67m on Easy (0.62 * 0.50).
    NoiseEvent walkAt6m{};
    walkAt6m.type = NoiseType::WalkStep;
    walkAt6m.pos = glm::vec3(6.0f, 0.0f, 0.0f);
    walkAt6m.radius = NoiseBus::defaultRadius(NoiseType::WalkStep);

    EXPECT_TRUE(listener.canHearNoise(walkAt6m, nullptr, nightProf));
    EXPECT_FALSE(listener.canHearNoise(walkAt6m, nullptr, normProf));
    EXPECT_FALSE(listener.canHearNoise(walkAt6m, nullptr, easyProf));

    NoiseEvent walkAt4m = walkAt6m;
    walkAt4m.pos = glm::vec3(4.0f, 0.0f, 0.0f);
    EXPECT_TRUE(listener.canHearNoise(walkAt4m, nullptr, normProf));
    EXPECT_FALSE(listener.canHearNoise(walkAt4m, nullptr, easyProf));

    // Loud SprintStep at 8m should STILL alert the Listener on Normal and Easy!
    NoiseEvent sprintAt8m{};
    sprintAt8m.type = NoiseType::SprintStep;
    sprintAt8m.pos = glm::vec3(8.0f, 0.0f, 0.0f);
    sprintAt8m.radius = NoiseBus::defaultRadius(NoiseType::SprintStep);
    EXPECT_TRUE(listener.canHearNoise(sprintAt8m, nullptr, nightProf));
    EXPECT_TRUE(listener.canHearNoise(sprintAt8m, nullptr, normProf));
    EXPECT_TRUE(listener.canHearNoise(sprintAt8m, nullptr, easyProf));
}

// =============================================================================
// 6. Identical Maze Geometry Across All Modes + Deterministic Bonus Supplies
// =============================================================================

TEST(DifficultyModesTest, SameSeedProducesIdenticalMazeGeometryAndDeterministicBonusSupplies) {
    constexpr uint64_t kSeed = 551199ULL;

    for (bool isCoop : {false, true}) {
        const Difficulty diff = isCoop ? Difficulty::Small : Difficulty::Medium;
        const BunkerMap mapNight = isCoop
            ? MazeGenerator::generateCoop(kSeed, diff, ChallengeMode::Nightmare)
            : MazeGenerator::generate(kSeed, diff, ChallengeMode::Nightmare);
        const BunkerMap mapNorm = isCoop
            ? MazeGenerator::generateCoop(kSeed, diff, ChallengeMode::Normal)
            : MazeGenerator::generate(kSeed, diff, ChallengeMode::Normal);
        const BunkerMap mapEasy = isCoop
            ? MazeGenerator::generateCoop(kSeed, diff, ChallengeMode::Easy)
            : MazeGenerator::generate(kSeed, diff, ChallengeMode::Easy);
        const BunkerMap mapEasyRepeat = isCoop
            ? MazeGenerator::generateCoop(kSeed, diff, ChallengeMode::Easy)
            : MazeGenerator::generate(kSeed, diff, ChallengeMode::Easy);

        // Layout, rooms, doors, lockers, dualConsoles, loreClues, spawns MUST be bit-identical
        for (const BunkerMap* other : {&mapNorm, &mapEasy}) {
            EXPECT_EQ(other->width, mapNight.width);
            EXPECT_EQ(other->height, mapNight.height);
            EXPECT_EQ(other->cells, mapNight.cells);
            EXPECT_EQ(other->spawnCell, mapNight.spawnCell);
            EXPECT_EQ(other->coopSpawnCell2, mapNight.coopSpawnCell2);
            EXPECT_EQ(other->exitCell, mapNight.exitCell);
            EXPECT_EQ(other->rooms.size(), mapNight.rooms.size());
            EXPECT_EQ(other->doors.size(), mapNight.doors.size());
            EXPECT_EQ(other->lockers.size(), mapNight.lockers.size());
            EXPECT_EQ(other->dualConsoles.size(), mapNight.dualConsoles.size());
            EXPECT_EQ(other->loreClues.size(), mapNight.loreClues.size());
            EXPECT_EQ(countItemsOfType(*other, ItemType::EnergyCore),
                      countItemsOfType(mapNight, ItemType::EnergyCore));
        }

        // Bonus batteries & glowstick packs scale strictly Easy > Normal > Nightmare
        const int batNight = countItemsOfType(mapNight, ItemType::Battery);
        const int batNorm = countItemsOfType(mapNorm, ItemType::Battery);
        const int batEasy = countItemsOfType(mapEasy, ItemType::Battery);
        EXPECT_GT(batNorm, batNight);
        EXPECT_GT(batEasy, batNorm);

        const int glowNight = countItemsOfType(mapNight, ItemType::GlowstickPack);
        const int glowNorm = countItemsOfType(mapNorm, ItemType::GlowstickPack);
        const int glowEasy = countItemsOfType(mapEasy, ItemType::GlowstickPack);
        EXPECT_EQ(glowNorm, glowNight + 1);
        EXPECT_EQ(glowEasy, glowNight + 2);

        // Determinism check: repeating Easy generates exact same item spawns
        ASSERT_EQ(mapEasy.itemSpawns.size(), mapEasyRepeat.itemSpawns.size());
        for (std::size_t i = 0; i < mapEasy.itemSpawns.size(); ++i) {
            EXPECT_EQ(mapEasy.itemSpawns[i].type, mapEasyRepeat.itemSpawns[i].type);
            EXPECT_EQ(mapEasy.itemSpawns[i].cell, mapEasyRepeat.itemSpawns[i].cell);
        }

        // Bonus supplies must sit on walkable, non-vault cells
        for (std::size_t i = mapNight.itemSpawns.size(); i < mapEasy.itemSpawns.size(); ++i) {
            const auto& bonus = mapEasy.itemSpawns[i];
            EXPECT_TRUE(mapEasy.isWalkable(bonus.cell));
            const RoomInfo* room = mapEasy.findRoomAt(bonus.cell.x, bonus.cell.z);
            EXPECT_TRUE(room == nullptr || !room->isVault);
        }
    }
}

// =============================================================================
// 7. DedicatedServer <-> 2x CoopPeer ChallengeMode Sync Roundtrip
// =============================================================================

TEST(DifficultyModesTest, DedicatedServerSyncsChallengeModeAcrossLobbyStartRunAndWorldSnapshot) {
    DedicatedServer server;
    ServerConfig cfg{};
    cfg.port = 0;
    cfg.defaultDifficulty = Difficulty::Medium;
    cfg.defaultChallengeMode = ChallengeMode::Normal;
    cfg.fixedSeed = 0;
    cfg.serverName = "MODE-SYNC-SRV";
    cfg.advertiseLan = false;
    ASSERT_TRUE(server.init(cfg));
    EXPECT_EQ(server.currentChallengeMode(), ChallengeMode::Normal);

    CoopPeer c0;
    CoopPeer c1;
    const uint16_t port = server.boundPort();
    ASSERT_GT(port, 0u);
    ASSERT_TRUE(c0.startClient("127.0.0.1", port, "ALPHA"));
    for (int i = 0; i < 60 && !c0.isConnected(); ++i) {
        server.step(DedicatedServer::FIXED_DT);
        c0.update(DedicatedServer::FIXED_DT);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_TRUE(c0.isConnected());
    EXPECT_EQ(c0.lobbyChallengeMode(), static_cast<uint8_t>(ChallengeMode::Normal));

    ASSERT_TRUE(c1.startClient("127.0.0.1", port, "BRAVO"));
    for (int i = 0; i < 60 && !c1.isConnected(); ++i) {
        server.step(DedicatedServer::FIXED_DT);
        c0.update(DedicatedServer::FIXED_DT);
        c1.update(DedicatedServer::FIXED_DT);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_TRUE(c1.isConnected());
    EXPECT_EQ(c1.lobbyChallengeMode(), static_cast<uint8_t>(ChallengeMode::Normal));

    // Slot 0 switches config to Small + Easy + fixed seed
    constexpr uint64_t kSeedEasy = 314159ULL;
    NetLobbyAction setEasy{};
    setEasy.type = NetLobbyActionType::SetConfig;
    setEasy.difficulty = static_cast<uint8_t>(Difficulty::Small);
    setEasy.challengeMode = static_cast<uint8_t>(ChallengeMode::Easy);
    setEasy.seed = kSeedEasy;
    setEasy.autoRandomSeed = false;
    ASSERT_TRUE(c0.sendLobbyAction(setEasy));
    pumpServerAndClients(server, c0, c1, 12);

    // Slot 1 unauthorized attempt to switch to Nightmare must be ignored while Slot 0 is connected
    NetLobbyAction badSet{};
    badSet.type = NetLobbyActionType::SetConfig;
    badSet.difficulty = static_cast<uint8_t>(Difficulty::Large);
    badSet.challengeMode = static_cast<uint8_t>(ChallengeMode::Nightmare);
    badSet.seed = 999ULL;
    badSet.autoRandomSeed = false;
    ASSERT_TRUE(c1.sendLobbyAction(badSet));
    pumpServerAndClients(server, c0, c1, 12);

    EXPECT_EQ(server.currentChallengeMode(), ChallengeMode::Easy);
    NetLobbyState ls0{}, ls1{};
    ASSERT_TRUE(c0.takeLatestLobbyState(ls0));
    ASSERT_TRUE(c1.takeLatestLobbyState(ls1));
    EXPECT_EQ(ls0.challengeMode, static_cast<uint8_t>(ChallengeMode::Easy));
    EXPECT_EQ(ls1.challengeMode, static_cast<uint8_t>(ChallengeMode::Easy));

    // Both ready -> StartRun + WorldSnapshot carry ChallengeMode::Easy
    NetLobbyAction readyAct{};
    readyAct.type = NetLobbyActionType::ToggleReady;
    ASSERT_TRUE(c0.sendLobbyAction(readyAct));
    ASSERT_TRUE(c1.sendLobbyAction(readyAct));

    bool c0StartOk = false;
    bool c1StartOk = false;
    bool c0SnapOk = false;
    bool c1SnapOk = false;

    for (int i = 0; i < 40; ++i) {
        pumpServerAndClients(server, c0, c1, 1);
        for (const auto& ev : c0.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun) {
                EXPECT_EQ(ev.modeParam, static_cast<uint8_t>(ChallengeMode::Easy));
                EXPECT_EQ(ev.param64, kSeedEasy);
                c0StartOk = true;
            }
        }
        for (const auto& ev : c1.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun) {
                EXPECT_EQ(ev.modeParam, static_cast<uint8_t>(ChallengeMode::Easy));
                EXPECT_EQ(ev.param64, kSeedEasy);
                c1StartOk = true;
            }
        }
        NetWorldSnapshot snap{};
        if (c0.takeLatestSnapshot(snap) && snap.challengeMode == static_cast<uint8_t>(ChallengeMode::Easy)) {
            c0SnapOk = true;
        }
        if (c1.takeLatestSnapshot(snap) && snap.challengeMode == static_cast<uint8_t>(ChallengeMode::Easy)) {
            c1SnapOk = true;
        }
        if (c0StartOk && c1StartOk && c0SnapOk && c1SnapOk) {
            break;
        }
    }

    EXPECT_TRUE(c0StartOk);
    EXPECT_TRUE(c1StartOk);
    EXPECT_TRUE(c0SnapOk);
    EXPECT_TRUE(c1SnapOk);
    EXPECT_EQ(server.session().challengeMode(), ChallengeMode::Easy);
    EXPECT_FLOAT_EQ(server.session().balanceProfile().downedDuration, 150.0f);

    // Return to lobby, switch to Nightmare, launch Run 2
    NetLobbyAction retAct{};
    retAct.type = NetLobbyActionType::RequestReturnToLobby;
    ASSERT_TRUE(c0.sendLobbyAction(retAct));
    pumpServerAndClients(server, c0, c1, 20);
    ASSERT_EQ(server.serverState(), DedicatedServer::ServerState::Lobby);
    (void)c0.consumeReliableEvents();
    (void)c1.consumeReliableEvents();

    NetLobbyAction setNight{};
    setNight.type = NetLobbyActionType::SetConfig;
    setNight.difficulty = static_cast<uint8_t>(Difficulty::Small);
    setNight.challengeMode = static_cast<uint8_t>(ChallengeMode::Nightmare);
    setNight.seed = 271828ULL;
    setNight.autoRandomSeed = false;
    ASSERT_TRUE(c0.sendLobbyAction(setNight));
    pumpServerAndClients(server, c0, c1, 10);

    ASSERT_TRUE(c0.sendLobbyAction(readyAct));
    ASSERT_TRUE(c1.sendLobbyAction(readyAct));

    bool c0NightStart = false;
    bool c1NightSnap = false;
    for (int i = 0; i < 40; ++i) {
        pumpServerAndClients(server, c0, c1, 1);
        for (const auto& ev : c0.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun &&
                ev.modeParam == static_cast<uint8_t>(ChallengeMode::Nightmare)) {
                c0NightStart = true;
            }
        }
        NetWorldSnapshot snap{};
        if (c1.takeLatestSnapshot(snap) &&
            snap.seed == 271828ULL &&
            snap.challengeMode == static_cast<uint8_t>(ChallengeMode::Nightmare)) {
            c1NightSnap = true;
        }
        if (c0NightStart && c1NightSnap) {
            break;
        }
    }

    EXPECT_TRUE(c0NightStart);
    EXPECT_TRUE(c1NightSnap);
    EXPECT_EQ(server.session().challengeMode(), ChallengeMode::Nightmare);
    EXPECT_FLOAT_EQ(server.session().balanceProfile().downedDuration, 60.0f);
}

} // namespace
} // namespace horror

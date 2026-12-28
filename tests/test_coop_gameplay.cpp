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
#include "world/BunkerMap.hpp"
#include "world/MazeGenerator.hpp"
#include "world/Pathfinder.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <glm/vec3.hpp>
#include <vector>

namespace horror {
namespace {

BunkerMap buildCorridorWithIsolatedChamber() {
    BunkerMap map;
    map.seed = 4242ULL;
    map.difficulty = Difficulty::Small;
    map.isCoop = true;
    map.resize(25, 9, CellType::Wall);

    // Straight open corridor: x in [1..23], z = 2 (69m long, clear LOS)
    for (int gx = 1; gx <= 23; ++gx) {
        map.setCell(gx, 2, CellType::Floor);
    }

    // Separate wall-isolated chamber: x in [2..6], z = 6 (zero LOS to z = 2)
    for (int gx = 2; gx <= 6; ++gx) {
        map.setCell(gx, 6, CellType::RoomFloor);
    }

    map.assignDefaultSectors();
    map.spawnCell = GridCoord{2, 2};
    map.spawnPos = tileToWorld(map.spawnCell, 0.0f);
    map.coopSpawnCell2 = GridCoord{22, 2};
    map.coopSpawnPos2 = tileToWorld(map.coopSpawnCell2, 0.0f);
    map.exitCell = GridCoord{23, 2};
    map.setCell(map.exitCell, CellType::ExitAirlock);
    map.exitPos = tileToWorld(map.exitCell, 0.0f);
    map.exitFacingDir = glm::vec3(-1.0f, 0.0f, 0.0f);
    map.patrolWaypoints = {
        GridCoord{3, 2}, GridCoord{8, 2}, GridCoord{13, 2}, GridCoord{18, 2}, GridCoord{21, 2}
    };
    map.rebuildDoorLookup();
    return map;
}

void deactivateAllMonsters(GameSession& session) {
    for (auto& m : session.monsters().monsters()) {
        m.active = false;
    }
}

bool hasSound(const std::vector<SoundEvent>& sounds, SoundId id) {
    for (const auto& s : sounds) {
        if (s.id == id) {
            return true;
        }
    }
    return false;
}

bool hasCoopEvent(const std::vector<CoopEventNotice>& events, CoopEventType type, int actorFilter = -1) {
    for (const auto& ev : events) {
        if (ev.type == static_cast<uint8_t>(type) &&
            (actorFilter < 0 || ev.actorId == static_cast<uint8_t>(actorFilter))) {
            return true;
        }
    }
    return false;
}

void collectAllEnergyCores(GameSession& session, const GameSettings& settings) {
    PlayerInput idle{};
    PlayerInput pick{};
    pick.interactPressed = true;

    const auto pickupsCopy = session.interactables().pickups();
    for (const auto& p : pickupsCopy) {
        if (p.type != ItemType::EnergyCore || p.collected) {
            continue;
        }
        // Stand directly at the core's tile center and look straight down at y=1.05m.
        session.player(0).setPosition(glm::vec3(p.worldPos.x, 0.0f, p.worldPos.z));
        session.player(0).setYawPitch(0.0f, -1.45f);
        session.updateCoopHost(0.016f, pick, idle, settings);
    }
}

// =============================================================================
// 1. Downed (60s), Partner 4s Revive, Grace Period & Distress Beep
// =============================================================================

TEST(CoopGameplayTest, MonsterCatchDownsPlayer60sAndPartner4sReviveWithGrace) {
    GameSession session;
    session.startCoopRun(11001ULL, Difficulty::Small, GameMode::CoopHost);
    ASSERT_EQ(session.mode(), GameMode::CoopHost);
    ASSERT_TRUE(session.isCoop());
    ASSERT_EQ(session.state(), GameState::Playing);
    ASSERT_EQ(session.localPlayerIndex(), 0);
    ASSERT_EQ(session.remotePlayerIndex(), 1);

    const GameSettings settings{};
    PlayerInput idle{};

    // Keep only one Sentinel active and place it right on Client (P1) while Host (P0) is safely alive elsewhere.
    Monster* sentinel = nullptr;
    for (auto& m : session.monsters().monsters()) {
        if (m.type == MonsterType::Sentinel && sentinel == nullptr) {
            sentinel = &m;
            m.active = true;
            m.state = MonsterState::Chase;
            m.pos = session.player(1).position() + glm::vec3(0.25f, 0.0f, 0.0f);
            m.targetPos = session.player(1).position();
            m.lastKnownPlayerPos = session.player(1).position();
        } else {
            m.active = false;
        }
    }
    ASSERT_NE(sentinel, nullptr);

    session.consumeSoundEvents();
    session.consumeCoopEvents();

    // Tick: Sentinel catches Client -> Client enters Downed (60s), NOT Game Over!
    session.updateCoopHost(0.05f, idle, idle, settings);
    EXPECT_EQ(session.state(), GameState::Playing);
    EXPECT_TRUE(session.player(0).isAlive());
    EXPECT_TRUE(session.player(1).isDowned());
    EXPECT_NEAR(session.player(1).downedTimer(), PLAYER_DOWNED_DURATION, 0.25f);

    const auto downEvents = session.consumeCoopEvents();
    EXPECT_TRUE(hasCoopEvent(downEvents, CoopEventType::JumpscareTrigger, 1));
    EXPECT_TRUE(hasCoopEvent(downEvents, CoopEventType::PlayerDowned, 1));

    // Deactivate monster so we can verify DistressBeep & 4.0s revive cleanly.
    sentinel->active = false;
    session.consumeSoundEvents();

    // Advance 3.2s -> eyeHeight drops toward PLAYER_EYE_HEIGHT_DOWNED and DistressBeep triggers.
    bool sawDistressBeep = false;
    for (int i = 0; i < 32; ++i) {
        session.updateCoopHost(0.1f, idle, idle, settings);
        if (hasSound(session.consumeSoundEvents(), SoundId::DistressBeep)) {
            sawDistressBeep = true;
        }
    }
    EXPECT_TRUE(sawDistressBeep);
    EXPECT_NEAR(session.player(1).eyeHeight(), PLAYER_EYE_HEIGHT_DOWNED, 0.08f);
    EXPECT_LT(session.player(1).downedTimer(), 58.0f);

    // Move Host next to Downed Client (same walkable cell, 0.9m offset or same spot) and hold [E].
    const glm::vec3 downedPos = session.player(1).position();
    session.player(0).setPosition(downedPos);
    session.player(0).setYawPitch(0.0f, -0.4f);

    PlayerInput reviveHold{};
    reviveHold.interactHeld = true;

    const float timerBeforeRevive = session.player(1).downedTimer();

    // Hold for 2.0s (~50% progress): still Downed, timer paused while actively reviving!
    for (int i = 0; i < 20; ++i) {
        session.updateCoopHost(0.1f, reviveHold, idle, settings);
    }
    EXPECT_TRUE(session.player(1).isDowned());
    EXPECT_NEAR(session.player(1).reviveProgress(), 0.50f, 0.06f);
    EXPECT_FLOAT_EQ(session.player(1).downedTimer(), timerBeforeRevive);
    EXPECT_NEAR(session.revivePromptProgress(), 0.50f, 0.06f);

    // Hold another 2.2s (> 4.0s total): Client revives cleanly with grace timer!
    session.consumeSoundEvents();
    session.consumeCoopEvents();
    for (int i = 0; i < 22; ++i) {
        session.updateCoopHost(0.1f, reviveHold, idle, settings);
    }
    EXPECT_TRUE(session.player(1).isAlive());
    EXPECT_GT(session.player(1).reviveGraceTimer(), 1.5f);
    EXPECT_TRUE(hasSound(session.consumeSoundEvents(), SoundId::ReviveComplete));
    EXPECT_TRUE(hasCoopEvent(session.consumeCoopEvents(), CoopEventType::PlayerRevived, 0));

    // Verify post-revive grace protects Client from instant re-downing by a monster on top of them.
    sentinel->active = true;
    sentinel->state = MonsterState::Chase;
    sentinel->pos = session.player(1).position();
    // Move Host far away so Sentinel doesn't catch Host instead.
    session.player(0).setPosition(session.map().spawnPos);
    session.updateCoopHost(0.05f, idle, idle, settings);
    EXPECT_TRUE(session.player(1).isAlive()) << "Revive grace period must prevent immediate re-downing";
}

// =============================================================================
// 2. 60s Bleed-out -> Spectator -> 6s Solo Emergency Override (Zero Soft-Lock)
// =============================================================================

TEST(CoopGameplayTest, BleedoutToSpectatorEnablesSoloEmergencyOverrideAndPreventsSoftLock) {
    GameSession session;
    session.startCoopRun(11002ULL, Difficulty::Small, GameMode::CoopHost);
    deactivateAllMonsters(session);

    const GameSettings settings{};
    PlayerInput idle{};

    // Put Client into Downed state and let the full 60s countdown bleed out.
    session.player(1).enterDowned();
    ASSERT_TRUE(session.player(1).isDowned());
    session.consumeCoopEvents();

    for (int i = 0; i < 610; ++i) {
        session.updateCoopHost(0.1f, idle, idle, settings);
        if (session.player(1).isDeadSpectator()) {
            break;
        }
    }

    EXPECT_TRUE(session.player(1).isDeadSpectator());
    EXPECT_EQ(session.state(), GameState::Playing);
    EXPECT_TRUE(hasCoopEvent(session.consumeCoopEvents(), CoopEventType::PlayerDied, 1));

    // Verify locked Supply Vault door refuses manual toggle AND monster bashing.
    ASSERT_GE(session.interactables().dualConsoles().size(), 2u);
    const DualConsoleRuntime& vaultConsole = session.interactables().dualConsoles()[1];
    ASSERT_FALSE(vaultConsole.isExit);
    const int vaultDoorId = vaultConsole.vaultDoorId;
    ASSERT_GE(vaultDoorId, 0);

    {
        NoiseBus dummyNoise;
        std::vector<SoundEvent> dummySounds;
        EXPECT_FALSE(session.interactables().toggleDoor(vaultDoorId, false, dummyNoise, dummySounds));
        for (int i = 0; i < 40; ++i) {
            EXPECT_FALSE(session.interactables().applyMonsterDoorBash(vaultDoorId, 0.1f, dummyNoise, dummySounds));
        }
        const DoorRuntime* vd = session.interactables().getDoor(vaultDoorId);
        ASSERT_NE(vd, nullptr);
        EXPECT_TRUE(vd->isVaultDoor);
        EXPECT_FALSE(vd->vaultUnlocked);
        EXPECT_EQ(vd->state, DoorState::Closed);
    }

    // Surviving Host uses 6.0s Solo Emergency Override at Vault Console A!
    session.player(0).setPosition(vaultConsole.posA);
    session.player(0).setLookDirection(-vaultConsole.facingA);

    PlayerInput holdE{};
    holdE.interactHeld = true;

    bool sawSoloAlarmNoise = false;
    // Hold 3.0s (~50%) -> still locked, SoloOverrideAlarm emitted!
    for (int i = 0; i < 30; ++i) {
        session.updateCoopHost(0.1f, holdE, idle, settings);
        for (const auto& ne : session.noiseBus().events()) {
            if (ne.type == NoiseType::SoloOverrideAlarm) {
                sawSoloAlarmNoise = true;
            }
        }
    }
    EXPECT_TRUE(sawSoloAlarmNoise);
    EXPECT_FALSE(session.interactables().dualConsoles()[1].unlocked);
    EXPECT_TRUE(session.interactables().dualConsoles()[1].soloOverrideActive);
    EXPECT_NEAR(session.interactables().dualConsoles()[1].soloProgress, 0.50f, 0.06f);

    // Hold remaining 3.2s (> 6.0s total) -> Supply Vault unlocks & opens!
    session.consumeCoopEvents();
    for (int i = 0; i < 32; ++i) {
        session.updateCoopHost(0.1f, holdE, idle, settings);
    }
    EXPECT_TRUE(session.interactables().dualConsoles()[1].unlocked);
    const DoorRuntime* openedVault = session.interactables().getDoor(vaultDoorId);
    ASSERT_NE(openedVault, nullptr);
    EXPECT_TRUE(openedVault->vaultUnlocked);
    EXPECT_TRUE(openedVault->state == DoorState::Opening || openedVault->state == DoorState::Open);
    EXPECT_TRUE(hasCoopEvent(session.consumeCoopEvents(), CoopEventType::VaultOpened));

    // Now collect all 6 Energy Cores and Solo Emergency Override the Exit Airlock Dual Console!
    collectAllEnergyCores(session, settings);
    ASSERT_EQ(session.coresCollected(), session.coresRequired());
    EXPECT_FALSE(session.isExitUnlocked()) << "Co-op exit must stay locked until Dual Console is activated";

    const DualConsoleRuntime& exitConsole = session.interactables().dualConsoles()[0];
    ASSERT_TRUE(exitConsole.isExit);
    session.player(0).setPosition(exitConsole.posA);
    session.player(0).setLookDirection(-exitConsole.facingA);

    session.consumeCoopEvents();
    for (int i = 0; i < 65; ++i) {
        session.updateCoopHost(0.1f, holdE, idle, settings);
    }
    EXPECT_TRUE(session.interactables().dualConsoles()[0].unlocked);
    EXPECT_TRUE(session.isExitUnlocked());
    EXPECT_TRUE(hasCoopEvent(session.consumeCoopEvents(), CoopEventType::ExitUnlocked));

    // Solo survivor steps into unlocked Exit Airlock -> Escaped (no soft-lock)!
    session.player(0).setPosition(session.interactables().exitGate().worldPos);
    session.updateCoopHost(0.05f, idle, idle, settings);
    EXPECT_EQ(session.state(), GameState::Escaped);
    EXPECT_TRUE(hasCoopEvent(session.consumeCoopEvents(), CoopEventType::GameEnded));
}

// =============================================================================
// 3. Team Game Over ONLY When BOTH Players Are Downed/Dead
// =============================================================================

TEST(CoopGameplayTest, TeamGameOverOccursOnlyWhenBothPlayersAreDownedOrDead) {
    // Case A: Client already Downed -> Host caught -> Jumpscare -> Dead.
    {
        GameSession session;
        session.startCoopRun(11003ULL, Difficulty::Small, GameMode::CoopHost);
        const GameSettings settings{};
        PlayerInput idle{};

        session.player(1).enterDowned();
        Monster* sentinel = nullptr;
        for (auto& m : session.monsters().monsters()) {
            if (m.type == MonsterType::Sentinel && sentinel == nullptr) {
                sentinel = &m;
                m.active = true;
                m.state = MonsterState::Chase;
                m.pos = session.player(0).position() + glm::vec3(0.2f, 0.0f, 0.0f);
            } else {
                m.active = false;
            }
        }
        ASSERT_NE(sentinel, nullptr);

        session.updateCoopHost(0.05f, idle, idle, settings);
        EXPECT_EQ(session.state(), GameState::Jumpscare);

        for (int i = 0; i < 20 && session.state() == GameState::Jumpscare; ++i) {
            session.updateCoopHost(0.1f, idle, idle, settings);
        }
        EXPECT_EQ(session.state(), GameState::Dead);
    }

    // Case B: Host already Downed -> Client caught -> Immediate Team Game Over (Dead).
    {
        GameSession session;
        session.startCoopRun(11004ULL, Difficulty::Small, GameMode::CoopHost);
        const GameSettings settings{};
        PlayerInput idle{};

        session.player(0).enterDowned();
        Monster* sentinel = nullptr;
        for (auto& m : session.monsters().monsters()) {
            if (m.type == MonsterType::Sentinel && sentinel == nullptr) {
                sentinel = &m;
                m.active = true;
                m.state = MonsterState::Chase;
                m.pos = session.player(1).position() + glm::vec3(0.2f, 0.0f, 0.0f);
            } else {
                m.active = false;
            }
        }
        ASSERT_NE(sentinel, nullptr);

        session.consumeCoopEvents();
        session.updateCoopHost(0.05f, idle, idle, settings);
        EXPECT_EQ(session.state(), GameState::Dead);
        EXPECT_TRUE(hasCoopEvent(session.consumeCoopEvents(), CoopEventType::GameEnded));
    }
}

// =============================================================================
// 4. Synchronous Dual Consoles (2 Distinct Players, 2.5s Window, Exit + Vault)
// =============================================================================

TEST(CoopGameplayTest, DualConsolesRequireTwoDistinctPlayersWithinSyncWindow) {
    GameSession session;
    session.startCoopRun(11005ULL, Difficulty::Small, GameMode::CoopHost);
    deactivateAllMonsters(session);

    const GameSettings settings{};
    PlayerInput idle{};
    PlayerInput pressE{};
    pressE.interactPressed = true;

    ASSERT_GE(session.interactables().dualConsoles().size(), 2u);
    const glm::vec3 vaultPosA = session.interactables().dualConsoles()[1].posA;
    const glm::vec3 vaultPosB = session.interactables().dualConsoles()[1].posB;
    const glm::vec3 vaultFace = -session.interactables().dualConsoles()[1].facingA;

    // 1. Single player toggling A then B within 2.5s must NOT unlock!
    session.player(0).setPosition(vaultPosA);
    session.player(0).setLookDirection(vaultFace);
    session.updateCoopHost(0.05f, pressE, idle, settings);
    EXPECT_TRUE(session.interactables().dualConsoles()[1].consoleAActive);
    EXPECT_FALSE(session.interactables().dualConsoles()[1].unlocked);

    session.player(0).setPosition(vaultPosB);
    session.updateCoopHost(0.05f, pressE, idle, settings);
    EXPECT_FALSE(session.interactables().dualConsoles()[1].unlocked)
        << "One player alone must NOT be able to unlock a Dual Console while partner is alive";
    EXPECT_FALSE(session.interactables().dualConsoles()[1].consoleAActive);
    EXPECT_TRUE(session.interactables().dualConsoles()[1].consoleBActive);

    // 2. Wait past 2.5s sync window without partner -> resets to inactive.
    for (int i = 0; i < 28; ++i) {
        session.updateCoopHost(0.1f, idle, idle, settings);
    }
    EXPECT_FALSE(session.interactables().dualConsoles()[1].consoleBActive);
    EXPECT_FLOAT_EQ(session.interactables().dualConsoles()[1].syncTimer, 0.0f);

    // 3. Both distinct players activate A and B within 2.5s -> Vault opens immediately!
    session.consumeSoundEvents();
    session.consumeCoopEvents();

    session.player(0).setPosition(vaultPosA);
    session.player(1).setPosition(vaultPosB);
    session.updateCoopHost(0.05f, pressE, idle, settings);
    EXPECT_TRUE(session.interactables().dualConsoles()[1].consoleAActive);
    EXPECT_FALSE(session.interactables().dualConsoles()[1].unlocked);

    // 1.0s later (inside 2.5s window), Client activates Console B.
    for (int i = 0; i < 10; ++i) {
        session.updateCoopHost(0.1f, idle, idle, settings);
    }
    session.updateCoopHost(0.05f, idle, pressE, settings);

    EXPECT_TRUE(session.interactables().dualConsoles()[1].unlocked);
    const auto sounds = session.consumeSoundEvents();
    EXPECT_TRUE(hasSound(sounds, SoundId::DualConsoleLock));
    EXPECT_TRUE(hasSound(sounds, SoundId::VaultOpen));
    EXPECT_TRUE(hasCoopEvent(session.consumeCoopEvents(), CoopEventType::VaultOpened));

    // 4. Exit Dual Console refuses activation BEFORE all cores are collected.
    const glm::vec3 exitPosA = session.interactables().dualConsoles()[0].posA;
    const glm::vec3 exitPosB = session.interactables().dualConsoles()[0].posB;
    const glm::vec3 exitFaceOut = session.interactables().dualConsoles()[0].facingA;
    session.player(0).setPosition(exitPosA);
    session.player(0).setLookDirection(-exitFaceOut);
    session.player(1).setPosition(exitPosB);
    session.player(1).setLookDirection(-exitFaceOut);
    session.updateCoopHost(0.05f, pressE, pressE, settings);
    EXPECT_FALSE(session.interactables().dualConsoles()[0].unlocked);
    EXPECT_FALSE(session.isExitUnlocked());

    // 5. Collect all cores -> both players activate Exit Dual Consoles directly at posA/posB ->
    //    Exit unlocks without prematurely escaping before players walk into the airlock!
    collectAllEnergyCores(session, settings);
    session.player(0).setPosition(exitPosA);
    session.player(0).setLookDirection(-exitFaceOut);
    session.player(1).setPosition(exitPosB);
    session.player(1).setLookDirection(-exitFaceOut);
    session.consumeCoopEvents();
    session.updateCoopHost(0.05f, pressE, pressE, settings);
    EXPECT_TRUE(session.interactables().dualConsoles()[0].unlocked);
    EXPECT_TRUE(session.isExitUnlocked());
    EXPECT_EQ(session.state(), GameState::Playing);
    EXPECT_TRUE(hasCoopEvent(session.consumeCoopEvents(), CoopEventType::ExitUnlocked));

    // 6. One living player alone at Exit while partner is far away does NOT end the run prematurely.
    session.player(0).setPosition(session.interactables().exitGate().worldPos);
    session.player(1).setPosition(session.map().coopSpawnPos2);
    session.updateCoopHost(0.05f, idle, idle, settings);
    EXPECT_EQ(session.state(), GameState::Playing);

    // Once BOTH living players reach the Exit Airlock -> Escaped!
    session.player(1).setPosition(session.interactables().exitGate().worldPos);
    session.updateCoopHost(0.05f, idle, idle, settings);
    EXPECT_EQ(session.state(), GameState::Escaped);
}

// =============================================================================
// 5. Distinct Host (Green) vs Client (Amber) Glowsticks
// =============================================================================

TEST(CoopGameplayTest, HostAndClientThrowDistinctGlowstickColors) {
    GameSession session;
    session.startCoopRun(11006ULL, Difficulty::Small, GameMode::CoopHost);
    deactivateAllMonsters(session);

    const GameSettings settings{};
    PlayerInput throwStick{};
    throwStick.glowstickPressed = true;
    PlayerInput idle{};

    session.updateCoopHost(0.05f, throwStick, idle, settings);
    ASSERT_EQ(session.interactables().glowsticks().size(), 1u);
    EXPECT_EQ(session.interactables().glowsticks()[0].ownerId, 0u);
    EXPECT_FALSE(session.interactables().glowsticks()[0].isFakeMimic);
    EXPECT_FLOAT_EQ(session.interactables().glowsticks()[0].color.x, COOP_HOST_GLOWSTICK_COLOR.x);
    EXPECT_FLOAT_EQ(session.interactables().glowsticks()[0].color.y, COOP_HOST_GLOWSTICK_COLOR.y);
    EXPECT_FLOAT_EQ(session.interactables().glowsticks()[0].color.z, COOP_HOST_GLOWSTICK_COLOR.z);

    session.updateCoopHost(0.05f, idle, throwStick, settings);
    ASSERT_EQ(session.interactables().glowsticks().size(), 2u);
    EXPECT_EQ(session.interactables().glowsticks()[1].ownerId, 1u);
    EXPECT_FALSE(session.interactables().glowsticks()[1].isFakeMimic);
    EXPECT_FLOAT_EQ(session.interactables().glowsticks()[1].color.x, COOP_CLIENT_GLOWSTICK_COLOR.x);
    EXPECT_FLOAT_EQ(session.interactables().glowsticks()[1].color.y, COOP_CLIENT_GLOWSTICK_COLOR.y);
    EXPECT_FLOAT_EQ(session.interactables().glowsticks()[1].color.z, COOP_CLIENT_GLOWSTICK_COLOR.z);
}

// =============================================================================
// 6. Mimic UNIT-09 Full AI Cycle: Disguise, Bait, Fake Glowstick, Reveal, Chase & Re-Disguise
// =============================================================================

TEST(CoopGameplayTest, MimicUnit09DisguiseBaitStareAndCloseRevealChaseAndRedisguise) {
    // Part A: Verify real startCoopRun spawns an active disguised Mimic UNIT-09.
    {
        GameSession session;
        session.startCoopRun(11007ULL, Difficulty::Small, GameMode::CoopHost);
        const Monster* mimic = nullptr;
        for (const auto& m : session.monsters().monsters()) {
            if (m.type == MonsterType::Mimic) {
                mimic = &m;
                break;
            }
        }
        ASSERT_NE(mimic, nullptr);
        EXPECT_STREQ(monsterDisplayName(mimic->type), "UNIT-09");
        EXPECT_TRUE(mimic->active);
        EXPECT_EQ(mimic->state, MonsterState::MimicLure);
        EXPECT_TRUE(mimic->mimicDisguised);
        EXPECT_TRUE(mimic->mimicFlashlightOn);
    }

    // Part B: Controlled straight corridor tests for exact bait, unmask, chase, and re-disguise behavior.
    BunkerMap map = buildCorridorWithIsolatedChamber();
    const DifficultyConfig cfg = getCoopDifficultyConfig(Difficulty::Small);

    MonsterSpawnPoint mimicSp{};
    mimicSp.type = MonsterType::Mimic;
    mimicSp.cell = GridCoord{10, 2};
    mimicSp.pos = tileToWorld(mimicSp.cell, 0.0f);
    mimicSp.escalationWave = 0;
    map.monsterSpawnCells = {mimicSp};

    WorldInteractables interactables;
    interactables.init(map, cfg);

    MonsterManager mgr;
    mgr.init(map, cfg, 777ULL);
    ASSERT_EQ(mgr.monsters().size(), 1u);

    std::array<Player, 2> players;
    players[0].initAtSpawn(map, cfg, tileToWorld(GridCoord{4, 2}, 0.0f), 0, true);
    players[1].initAtSpawn(map, cfg, tileToWorld(GridCoord{22, 2}, 0.0f), 1, true);
    players[0].setFlashlightOn(true);
    players[0].setLookDirection(glm::vec3(1.0f, 0.0f, 0.0f)); // looking down +X toward Mimic

    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;

    // 1. Bait cycle at 18m (x=4 -> x=10 is 6 tiles = 18m): Voice Replay + Fake Glowstick, then Fake Radio Ping!
    Monster& mimic = mgr.monsters()[0];
    mimic.pos = tileToWorld(GridCoord{10, 2}, 0.0f); // 18m from P0 (within 10..34m)
    mimic.mimicBaitTimer = 0.05f;
    mimic.mimicGlowstickTimer = 0.05f;
    mimic.mimicNextBaitIsVoice = true;

    MonsterUpdateResult res1 = mgr.updateCoop(0.1f, map, interactables, players, noiseBus, sounds);
    ASSERT_EQ(res1.mimicBaitEvents.size(), 1u);
    EXPECT_TRUE(res1.mimicBaitEvents[0].isVoiceReplay);
    EXPECT_EQ(mimic.state, MonsterState::MimicLure);
    EXPECT_TRUE(mimic.mimicDisguised);

    // Fake partner-colored glowstick dropped by Mimic!
    ASSERT_EQ(interactables.glowsticks().size(), 1u);
    EXPECT_TRUE(interactables.glowsticks()[0].isFakeMimic);
    EXPECT_EQ(interactables.glowsticks()[0].ownerId, 1u); // Disguised as P0's partner (P1)
    EXPECT_FLOAT_EQ(interactables.glowsticks()[0].color.x, COOP_CLIENT_GLOWSTICK_COLOR.x);

    // Next bait alternates to MimicFakePing + MimicFakePing 3D sound!
    sounds.clear();
    mimic.pos = tileToWorld(GridCoord{10, 2}, 0.0f);
    mimic.mimicBaitTimer = 0.05f;
    MonsterUpdateResult res2 = mgr.updateCoop(0.1f, map, interactables, players, noiseBus, sounds);
    ASSERT_EQ(res2.mimicBaitEvents.size(), 1u);
    EXPECT_FALSE(res2.mimicBaitEvents[0].isVoiceReplay);
    EXPECT_TRUE(hasSound(sounds, SoundId::MimicFakePing));

    // 2. Unmask Trigger 1: Direct flashlight stare > 2.2s within 11m (place at 7.5m, outside 3.8m close unmask).
    mimic.pos = players[0].position() + glm::vec3(7.5f, 0.0f, 0.0f);
    mimic.mimicStareTimer = 0.0f;
    players[0].setFlashlightOn(true);
    players[0].setLookDirection(glm::vec3(1.0f, 0.0f, 0.0f));

    // Keep mimic at 7.5m while shining flashlight for 1.0s: still disguised.
    for (int i = 0; i < 10; ++i) {
        mimic.pos = players[0].position() + glm::vec3(7.5f, 0.0f, 0.0f);
        mgr.updateCoop(0.1f, map, interactables, players, noiseBus, sounds);
    }
    EXPECT_EQ(mimic.state, MonsterState::MimicLure);
    EXPECT_TRUE(mimic.mimicDisguised);

    // Continue staring past 2.2s -> snaps into MimicReveal!
    sounds.clear();
    for (int i = 0; i < 16 && mimic.state == MonsterState::MimicLure; ++i) {
        mimic.pos = players[0].position() + glm::vec3(7.5f, 0.0f, 0.0f);
        mgr.updateCoop(0.1f, map, interactables, players, noiseBus, sounds);
    }
    EXPECT_EQ(mimic.state, MonsterState::MimicReveal);
    EXPECT_FALSE(mimic.mimicDisguised);
    EXPECT_FALSE(mimic.mimicFlashlightOn);
    EXPECT_TRUE(hasSound(sounds, SoundId::ListenerShriek) || hasSound(sounds, SoundId::SentinelAlert));

    // After MIMIC_REVEAL_DURATION (0.45s) -> fast Chase toward target player!
    for (int i = 0; i < 6; ++i) {
        mgr.updateCoop(0.1f, map, interactables, players, noiseBus, sounds);
    }
    EXPECT_EQ(mimic.state, MonsterState::Chase);
    const float chaseSpeed = std::hypot(mimic.vel.x, mimic.vel.z);
    EXPECT_GT(chaseSpeed, 4.5f) << "Revealed Mimic should sprint in Chase (~5.4 m/s)";

    // 3. Re-disguise after >= 8.0s out of sight of BOTH players (place in isolated chamber at z=6).
    mimic.pos = tileToWorld(GridCoord{4, 6}, 0.0f);
    mimic.state = MonsterState::Patrol;
    mimic.mimicOutOfSightTimer = 0.0f;
    for (int i = 0; i < 85 && mimic.state != MonsterState::MimicLure; ++i) {
        mimic.pos = tileToWorld(GridCoord{4, 6}, 0.0f);
        mgr.updateCoop(0.1f, map, interactables, players, noiseBus, sounds);
    }
    EXPECT_EQ(mimic.state, MonsterState::MimicLure);
    EXPECT_TRUE(mimic.mimicDisguised);
    EXPECT_TRUE(mimic.mimicFlashlightOn);

    // 4. Unmask Trigger 2: Close approach (< 3.8m with LOS), even with flashlight OFF!
    players[0].setFlashlightOn(false);
    mimic.pos = players[0].position() + glm::vec3(3.0f, 0.0f, 0.0f);
    mgr.updateCoop(0.05f, map, interactables, players, noiseBus, sounds);
    EXPECT_EQ(mimic.state, MonsterState::MimicReveal);
    EXPECT_FALSE(mimic.mimicDisguised);
}

TEST(CoopGameplayTest, MimicGlitchFactorActivatesWhenLookingDirectlyAtDisguisedMimic) {
    GameSession session;
    session.startCoopRun(11008ULL, Difficulty::Small, GameMode::CoopHost);

    // Carve an isolated guaranteed LOS check by placing disguised Mimic 6m away in a clear corridor or room,
    // or directly adjacent on the same tile (+1.0m within open floor) where LOS is guaranteed.
    Monster* mimic = nullptr;
    for (auto& m : session.monsters().monsters()) {
        if (m.type == MonsterType::Mimic) {
            mimic = &m;
            m.active = true;
            m.state = MonsterState::MimicLure;
            m.mimicDisguised = true;
        } else {
            m.active = false;
        }
    }
    ASSERT_NE(mimic, nullptr);

    // Find a walkable neighbor 2 tiles away with unobstructed LOS from Host.
    const GridCoord pCell = worldToTile(session.player(0).position());
    const auto closedMask = session.interactables().buildClosedDoorMask();
    glm::vec3 spot = session.player(0).position();
    bool foundSpot = false;
    for (int r = 2; r <= 4 && !foundSpot; ++r) {
        const std::array<GridCoord, 4> dirs = {{{r, 0}, {-r, 0}, {0, r}, {0, -r}}};
        for (const GridCoord d : dirs) {
            const GridCoord cand{pCell.x + d.x, pCell.z + d.z};
            if (!session.map().isWalkable(cand)) continue;
            const glm::vec3 wp = tileToWorld(cand, 0.0f);
            if (distXZ(session.player(0).position(), wp) > 4.2f &&
                distXZ(session.player(0).position(), wp) < 11.5f &&
                Pathfinder::hasLineOfSight(session.map(), closedMask, session.player(0).position(), wp)) {
                spot = wp;
                foundSpot = true;
                break;
            }
        }
    }
    // Fallback: pick any two walkable cells in LOS ~5m apart.
    if (!foundSpot) {
        for (int gz = 1; gz < session.map().height - 1 && !foundSpot; ++gz) {
            for (int gx = 1; gx < session.map().width - 1 && !foundSpot; ++gx) {
                if (!session.map().isWalkable(gx, gz)) continue;
                const glm::vec3 a = tileToWorld(gx, gz, 0.0f);
                const GridCoord bCell{gx + 2, gz};
                if (session.map().isWalkable(bCell)) {
                    const glm::vec3 b = tileToWorld(bCell, 0.0f);
                    if (Pathfinder::hasLineOfSight(session.map(), closedMask, a, b)) {
                        session.player(0).setPosition(a);
                        spot = b;
                        foundSpot = true;
                    }
                }
            }
        }
    }
    ASSERT_TRUE(foundSpot);

    const GameSettings settings{};
    PlayerInput idle{};
    session.player(0).setFlashlightOn(false);

    // Looking directly at disguised Mimic -> mimicGlitchFactor > 0!
    mimic->pos = spot;
    const glm::vec3 toMimic(spot.x - session.player(0).position().x,
                            mimic->eyeHeight() - session.player(0).eyePosition().y,
                            spot.z - session.player(0).position().z);
    session.player(0).setLookDirection(toMimic);
    session.updateCoopHost(0.05f, idle, idle, settings);
    EXPECT_GT(session.mimicGlitchFactor(), 0.0f);

    // Looking directly away -> mimicGlitchFactor == 0!
    mimic->pos = spot;
    session.player(0).setLookDirection(-toMimic);
    session.updateCoopHost(0.05f, idle, idle, settings);
    EXPECT_FLOAT_EQ(session.mimicGlitchFactor(), 0.0f);
}

// =============================================================================
// 7. Loud Voice, Walkie-Talkie [V] & Radio Ping [Q] Feed NoiseBus & Attract Listener
// =============================================================================

TEST(CoopGameplayTest, LoudVoiceWalkieTalkieAndRadioPingFeedNoiseBusAndAttractListener) {
    GameSession session;
    session.startCoopRun(11009ULL, Difficulty::Small, GameMode::CoopHost);

    // Keep only one Listener active, positioned at exact known distance from Host/Client.
    Monster* listener = nullptr;
    for (auto& m : session.monsters().monsters()) {
        if (m.type == MonsterType::Listener && listener == nullptr) {
            listener = &m;
            m.active = true;
            m.state = MonsterState::Patrol;
        } else {
            m.active = false;
        }
    }
    ASSERT_NE(listener, nullptr);

    const GameSettings settings{};
    PlayerInput idle{};

    // Pick a walkable cell ~12m away from Host (well outside Listener's 2.2m vision,
    // inside VoiceLoud 19*1.15=21.85m, WalkieTalkie 14*1.15=16.1m, RadioPing 11*1.15=12.65m).
    auto findWalkableAtDist = [&](const glm::vec3& origin, float minD, float maxD) -> glm::vec3 {
        for (int gz = 1; gz < session.map().height - 1; ++gz) {
            for (int gx = 1; gx < session.map().width - 1; ++gx) {
                if (!session.map().isWalkable(gx, gz)) continue;
                const glm::vec3 p = tileToWorld(gx, gz, 0.0f);
                const float d = distXZ(origin, p);
                if (d >= minD && d <= maxD) {
                    return p;
                }
            }
        }
        return origin + glm::vec3(minD, 0.0f, 0.0f);
    };

    const glm::vec3 hostPos = session.player(0).position();
    const glm::vec3 clientPos = session.player(1).position();
    const glm::vec3 nearHostSpot = findWalkableAtDist(hostPos, 8.0f, 11.5f);
    const glm::vec3 nearClientSpot = findWalkableAtDist(clientPos, 8.0f, 13.0f);

    // 1. Quiet speech below threshold -> NO VoiceLoud noise, Listener stays in Patrol.
    listener->pos = nearHostSpot;
    listener->state = MonsterState::Patrol;
    PlayerInput quietVoice{};
    quietVoice.voiceLevel = 0.04f;
    session.updateCoopHost(0.05f, quietVoice, idle, settings);
    EXPECT_EQ(listener->state, MonsterState::Patrol);

    // 2. Loud voice -> VoiceLoud emitted -> Listener snaps into Alert toward Host!
    PlayerInput loudVoice{};
    loudVoice.voiceLevel = 0.30f;
    session.updateCoopHost(0.05f, loudVoice, idle, settings);
    bool sawVoiceNoise = false;
    for (const auto& ne : session.noiseBus().events()) {
        if (ne.type == NoiseType::VoiceLoud) sawVoiceNoise = true;
    }
    EXPECT_TRUE(sawVoiceNoise);
    EXPECT_EQ(listener->state, MonsterState::Alert);
    EXPECT_LT(distXZ(listener->lastKnownPlayerPos, hostPos), 0.5f);

    // 3. Walkie-Talkie [V] by Host emits RadioClickOn AND WalkieTalkie noise at BOTH Host & Partner!
    // Put Listener near the PARTNER (far from Host) to prove Partner's radio speaker attracts Listener!
    listener->pos = nearClientSpot;
    listener->state = MonsterState::Patrol;
    session.consumeSoundEvents();

    PlayerInput walkieOn{};
    walkieOn.walkieTalkieHeld = true;
    session.updateCoopHost(0.05f, walkieOn, idle, settings);

    int walkieNoiseCount = 0;
    for (const auto& ne : session.noiseBus().events()) {
        if (ne.type == NoiseType::WalkieTalkie) ++walkieNoiseCount;
    }
    EXPECT_EQ(walkieNoiseCount, 2) << "Walkie-Talkie static must emit noise on BOTH players' radios";
    EXPECT_TRUE(hasSound(session.consumeSoundEvents(), SoundId::RadioClickOn));
    EXPECT_EQ(listener->state, MonsterState::Alert);
    EXPECT_LT(distXZ(listener->lastKnownPlayerPos, clientPos), 0.5f);

    // Releasing Walkie-Talkie emits RadioClickOff.
    session.updateCoopHost(0.05f, idle, idle, settings);
    EXPECT_TRUE(hasSound(session.consumeSoundEvents(), SoundId::RadioClickOff));

    // 4. Radio Ping [Q] emits NoiseType::RadioPing, SoundId::RadioPing, CoopEventType::RadioPing,
    //    updates HUD sector indicator, and attracts Listener!
    listener->pos = nearHostSpot;
    listener->state = MonsterState::Patrol;
    session.consumeSoundEvents();
    session.consumeCoopEvents();

    PlayerInput pingPress{};
    pingPress.radioPingPressed = true;
    session.updateCoopHost(0.05f, pingPress, idle, settings);

    bool sawPingNoise = false;
    for (const auto& ne : session.noiseBus().events()) {
        if (ne.type == NoiseType::RadioPing) sawPingNoise = true;
    }
    EXPECT_TRUE(sawPingNoise);
    EXPECT_TRUE(hasSound(session.consumeSoundEvents(), SoundId::RadioPing));
    EXPECT_TRUE(hasCoopEvent(session.consumeCoopEvents(), CoopEventType::RadioPing, 0));
    EXPECT_EQ(session.lastRadioPingSector(), session.map().getSector(worldToTile(hostPos)));
    EXPECT_FALSE(session.lastRadioPingWasFake());
    EXPECT_FLOAT_EQ(session.lastRadioPingAge(), 0.0f);
    EXPECT_EQ(listener->state, MonsterState::Alert);
}

// =============================================================================
// 8. Co-op Client Local Prediction & Settings Sanitization
// =============================================================================

TEST(CoopGameplayTest, CoopClientPredictionAndSettingsSanitize) {
    GameSession clientSession;
    clientSession.startCoopRun(11010ULL, Difficulty::Small, GameMode::CoopClient);
    EXPECT_EQ(clientSession.mode(), GameMode::CoopClient);
    EXPECT_TRUE(clientSession.isCoop());
    EXPECT_EQ(clientSession.localPlayerIndex(), 1);
    EXPECT_EQ(clientSession.remotePlayerIndex(), 0);
    EXPECT_EQ(&clientSession.localPlayer(), &clientSession.player(1));
    EXPECT_EQ(&clientSession.remotePlayer(), &clientSession.player(0));

    GameSettings settings{};
    settings.micThreshold = -1.0f;
    settings.voiceVolume = 5.0f;
    settings.coopPort = 0;
    settings.playerCallsign = "THIS_CALLSIGN_IS_WAY_TOO_LONG_FOR_HUD_DISPLAY";
    settings.sanitize();
    EXPECT_GE(settings.micThreshold, 0.005f);
    EXPECT_LE(settings.voiceVolume, 3.0f);
    EXPECT_EQ(settings.coopPort, 7777u);
    EXPECT_LE(settings.playerCallsign.size(), 24u);

    // Client local prediction suppresses local glowstick spawning (Host snapshot is authoritative)
    // and plays local Walkie-Talkie clicks immediately.
    PlayerInput in{};
    in.glowstickPressed = true;
    in.walkieTalkieHeld = true;
    clientSession.consumeSoundEvents();
    clientSession.updateCoopClient(0.05f, in, settings);
    EXPECT_TRUE(clientSession.interactables().glowsticks().empty());
    EXPECT_TRUE(hasSound(clientSession.consumeSoundEvents(), SoundId::RadioClickOn));
}

} // namespace
} // namespace horror

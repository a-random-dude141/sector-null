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

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace horror {
namespace {

BunkerMap makeCorridorMap(int interiorCols, bool withCenterDoor = false) {
    BunkerMap map;
    const int w = interiorCols + 2;
    const int h = 3;
    map.resize(w, h, CellType::Wall);

    for (int gx = 1; gx <= interiorCols; ++gx) {
        map.setCell(gx, 1, CellType::Floor);
        map.patrolWaypoints.push_back(GridCoord{gx, 1});
    }

    map.spawnCell = GridCoord{1, 1};
    map.spawnPos = tileToWorld(1, 1, 0.0f);
    map.exitCell = GridCoord{interiorCols, 1};
    map.exitPos = tileToWorld(interiorCols, 1, 0.0f);

    if (withCenterDoor && interiorCols >= 3) {
        const int midX = 1 + interiorCols / 2;
        map.setCell(midX, 1, CellType::Doorway);
        DoorData door;
        door.id = 0;
        door.cell = GridCoord{midX, 1};
        door.orientation = DoorOrientation::EastWest;
        door.initialState = DoorState::Closed;
        door.worldPos = tileToWorld(midX, 1, 0.0f);
        door.sector = map.getSector(midX, 1);
        map.doors.push_back(door);
        map.rebuildDoorLookup();
    }

    return map;
}

bool hasSound(const std::vector<SoundEvent>& events, SoundId id) {
    return std::any_of(events.begin(), events.end(), [id](const SoundEvent& e) {
        return e.id == id;
    });
}

bool hasNoise(const NoiseBus& bus, NoiseType type) {
    return std::any_of(bus.events().begin(), bus.events().end(), [type](const NoiseEvent& e) {
        return e.type == type;
    });
}

TEST(MonsterAiTest, SentinelVisionDependsOnFlashlightCrouchConeAndDoors) {
    // 10 walkable tiles = 30m straight East-West corridor, with a door at x=5.
    BunkerMap map = makeCorridorMap(10, /*withCenterDoor=*/true);
    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Medium);
    WorldInteractables interactables;
    interactables.init(map, cfg);
    Player player;
    player.init(map, cfg);

    // Start with the center door OPEN so we test pure vision distances first.
    interactables.setDoorOpenImmediate(0, true);
    auto openMask = interactables.buildClosedDoorMask();

    Monster sentinel;
    sentinel.id = 0;
    sentinel.type = MonsterType::Sentinel;
    sentinel.active = true;
    sentinel.pos = tileToWorld(1, 1, 0.0f); // x = 4.5m, z = 4.5m
    sentinel.yaw = HALF_PI;                 // forwardDir = (+1, 0, 0) (looking East)

    auto placePlayerAtDist = [&](float distMeters, bool flashlightOn, bool crouching) {
        player.setPosition(glm::vec3(sentinel.pos.x + distMeters, 0.0f, sentinel.pos.z));
        player.setBattery(100.0f);
        player.setFlashlightOn(flashlightOn);
        player.setCrouching(crouching);
    };

    // 1. Flashlight ON + Standing: sees up to 16.0m.
    placePlayerAtDist(14.5f, true, false);
    EXPECT_TRUE(sentinel.canSeePlayer(player, map, openMask));
    placePlayerAtDist(17.5f, true, false);
    EXPECT_FALSE(sentinel.canSeePlayer(player, map, openMask));

    // 2. Flashlight ON + Crouched: sees up to 12.5m.
    placePlayerAtDist(11.5f, true, true);
    EXPECT_TRUE(sentinel.canSeePlayer(player, map, openMask));
    placePlayerAtDist(14.0f, true, true);
    EXPECT_FALSE(sentinel.canSeePlayer(player, map, openMask));

    // 3. Flashlight OFF + Standing: sees up to 8.5m.
    placePlayerAtDist(7.5f, false, false);
    EXPECT_TRUE(sentinel.canSeePlayer(player, map, openMask));
    placePlayerAtDist(10.0f, false, false);
    EXPECT_FALSE(sentinel.canSeePlayer(player, map, openMask));

    // 4. Flashlight OFF + Crouched: sees up to 5.5m.
    placePlayerAtDist(4.5f, false, true);
    EXPECT_TRUE(sentinel.canSeePlayer(player, map, openMask));
    placePlayerAtDist(7.0f, false, true);
    EXPECT_FALSE(sentinel.canSeePlayer(player, map, openMask));

    // 5. Vision cone: facing away (-X) at 5.0m cannot see player even with flashlight ON.
    placePlayerAtDist(5.0f, true, false);
    sentinel.yaw = -HALF_PI; // looking West (-1, 0, 0)
    EXPECT_FALSE(sentinel.canSeePlayer(player, map, openMask));

    // 6. Closed door between Sentinel (x=4.5) and Player (x=19.5, dist=15.0m; door at x=19.5? wait: cell 6 center=19.5)
    // Door is at cell (6, 1) -> x in [18, 21], slab at x = 19.5m.
    // Place Sentinel at x = 16.5m (cell 5) looking East, Player at x = 22.5m (cell 7) -> dist = 6.0m across door!
    sentinel.pos = tileToWorld(5, 1, 0.0f);
    sentinel.yaw = HALF_PI;
    player.setPosition(tileToWorld(7, 1, 0.0f));
    player.setFlashlightOn(true);
    player.setCrouching(false);

    EXPECT_TRUE(sentinel.canSeePlayer(player, map, openMask));

    interactables.setDoorOpenImmediate(0, false);
    const auto closedMask = interactables.buildClosedDoorMask();
    EXPECT_FALSE(sentinel.canSeePlayer(player, map, closedMask))
        << "Closed door must block Sentinel line of sight";
}

TEST(MonsterAiTest, ListenerBlindAtRangeReactsToSprintAndDoorSlamIgnoresCrouch) {
    // 10-tile corridor (30m). Listener spawns at cell (9,1), Player at cell (2,1) (~21m apart).
    BunkerMap map = makeCorridorMap(10, false);
    map.monsterSpawnCells.push_back(MonsterSpawnPoint{
        MonsterType::Listener,
        GridCoord{9, 1},
        tileToWorld(9, 1, 0.0f),
        0
    });

    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Small);
    WorldInteractables interactables;
    interactables.init(map, cfg);
    Player player;
    player.init(map, cfg);
    MonsterManager manager;
    manager.init(map, cfg, 42ULL);

    ASSERT_EQ(manager.monsters().size(), 1u);
    Monster& listener = manager.monsters()[0];
    ASSERT_TRUE(listener.active);
    listener.pos = tileToWorld(8, 1, 0.0f); // x = 25.5m
    listener.yaw = -HALF_PI;                // facing player (-X)

    const auto mask = interactables.buildClosedDoorMask();

    // 1. Nearly blind: cannot see player at 4.0m even with flashlight ON.
    player.setPosition(glm::vec3(listener.pos.x - 4.0f, 0.0f, listener.pos.z));
    player.setFlashlightOn(true);
    EXPECT_FALSE(listener.canSeePlayer(player, map, mask));

    // Only detects visually up close (<= 2.2m with flashlight, <= 1.15m dark proximity).
    player.setPosition(glm::vec3(listener.pos.x - 1.8f, 0.0f, listener.pos.z));
    EXPECT_TRUE(listener.canSeePlayer(player, map, mask));
    player.setFlashlightOn(false);
    EXPECT_FALSE(listener.canSeePlayer(player, map, mask));
    player.setPosition(glm::vec3(listener.pos.x - 1.0f, 0.0f, listener.pos.z));
    EXPECT_TRUE(listener.canSeePlayer(player, map, mask));

    // 2. Crouch stealth: CrouchStep at 5.0m away is ignored (outside 2.0 * 1.15 = 2.3m).
    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;
    player.setPosition(glm::vec3(listener.pos.x - 5.0f, 0.0f, listener.pos.z));
    player.setCrouching(true);
    noiseBus.emit(player.position(), NoiseType::CrouchStep);
    EXPECT_FALSE(listener.canHearNoise(noiseBus.events().back()));

    manager.update(0.05f, map, interactables, player, noiseBus, sounds);
    EXPECT_EQ(listener.state, MonsterState::Patrol)
        << "Listener must ignore crouched footsteps outside minimal hearing radius";

    // CrouchStep at 1.8m (inside 2.3m) IS heard.
    NoiseEvent veryCloseCrouch{glm::vec3(listener.pos.x - 1.8f, 0.0f, listener.pos.z),
                               NoiseBus::defaultRadius(NoiseType::CrouchStep),
                               NoiseBus::defaultLoudness(NoiseType::CrouchStep),
                               NoiseType::CrouchStep};
    EXPECT_TRUE(listener.canHearNoise(veryCloseCrouch));

    // 3. SprintStep at 15.0m away triggers Alert -> Chase toward noise origin!
    noiseBus.clear();
    sounds.clear();
    listener.pos = tileToWorld(9, 1, 0.0f);
    listener.state = MonsterState::Patrol;
    const glm::vec3 sprintOrigin(listener.pos.x - 15.0f, 0.0f, listener.pos.z);
    player.setPosition(tileToWorld(1, 1, 0.0f)); // player far away
    noiseBus.emit(sprintOrigin, NoiseType::SprintStep);
    EXPECT_TRUE(listener.canHearNoise(noiseBus.events().back()));

    manager.update(0.05f, map, interactables, player, noiseBus, sounds);
    EXPECT_EQ(listener.state, MonsterState::Alert);
    EXPECT_TRUE(hasSound(sounds, SoundId::ListenerShriek));

    // Advance past LISTENER_ALERT_DURATION (0.45s) -> enters Chase and rushes toward sprintOrigin.
    noiseBus.clear();
    const float startX = listener.pos.x;
    for (int i = 0; i < 60; ++i) {
        manager.update(1.0f / 60.0f, map, interactables, player, noiseBus, sounds);
    }
    EXPECT_EQ(listener.state, MonsterState::Chase);
    EXPECT_LT(listener.pos.x, startX - 1.5f) << "Listener should rush toward sprint noise source";

    // 4. DoorSlam at 20.0m away (<= 22.0 * 1.15 = 25.3m) also alerts Listener.
    listener.pos = tileToWorld(9, 1, 0.0f);
    listener.state = MonsterState::Patrol;
    noiseBus.clear();
    sounds.clear();
    noiseBus.emit(glm::vec3(listener.pos.x - 20.0f, 0.0f, listener.pos.z), NoiseType::DoorSlam);
    manager.update(0.05f, map, interactables, player, noiseBus, sounds);
    EXPECT_EQ(listener.state, MonsterState::Alert);
}

TEST(MonsterAiTest, ChasingMonsterBashesThroughClosedDoor) {
    // 7-tile corridor with closed EastWest door at cell (4,1).
    BunkerMap map = makeCorridorMap(7, /*withCenterDoor=*/true);
    map.monsterSpawnCells.push_back(MonsterSpawnPoint{
        MonsterType::Sentinel,
        GridCoord{2, 1},
        tileToWorld(2, 1, 0.0f),
        0
    });

    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Medium);
    WorldInteractables interactables;
    interactables.init(map, cfg);
    Player player;
    player.init(map, cfg);
    player.setPosition(tileToWorld(6, 1, 0.0f)); // East side of closed door

    MonsterManager manager;
    manager.init(map, cfg, 77ULL);

    Monster& sentinel = manager.monsters()[0];
    sentinel.pos = tileToWorld(3, 1, 0.0f); // Just west of closed door at (4,1)
    sentinel.state = MonsterState::Chase;
    sentinel.lastKnownPlayerPos = player.position();
    sentinel.targetPos = player.position();
    sentinel.repathTimer = 0.0f;

    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;
    bool enteredBreakDoor = false;
    bool doorBroken = false;

    // Simulate up to 5 seconds (~2.8s bash duration + approach).
    for (int i = 0; i < 300; ++i) {
        interactables.update(1.0f / 60.0f, map, noiseBus, sounds);
        manager.update(1.0f / 60.0f, map, interactables, player, noiseBus, sounds);
        if (sentinel.state == MonsterState::BreakDoor) {
            enteredBreakDoor = true;
        }
        const DoorRuntime* door = interactables.getDoor(0);
        if (door != nullptr && door->state == DoorState::Open && door->openAmount >= 0.99f) {
            doorBroken = true;
            break;
        }
    }

    EXPECT_TRUE(enteredBreakDoor) << "Chasing monster must transition to BreakDoor at closed door";
    EXPECT_TRUE(doorBroken) << "Monster must force closed door open after ~2.8s bashing";
    EXPECT_TRUE(hasSound(sounds, SoundId::DoorBash));
    EXPECT_TRUE(hasSound(sounds, SoundId::DoorSlam));
    EXPECT_EQ(sentinel.state, MonsterState::Chase);
}

TEST(MonsterAiTest, LockerStealthUnseenIsSafeAndSeenTriggersRipOpenKill) {
    // 5x3 open room with a locker at (3,1) backed against north wall (z=0), facing +Z.
    BunkerMap map;
    map.resize(5, 4, CellType::Wall);
    for (int gz = 1; gz <= 2; ++gz) {
        for (int gx = 1; gx <= 3; ++gx) {
            map.setCell(gx, gz, CellType::RoomFloor);
            map.patrolWaypoints.push_back(GridCoord{gx, gz});
        }
    }
    map.spawnCell = GridCoord{1, 2};
    map.spawnPos = tileToWorld(1, 2, 0.0f);
    map.exitCell = GridCoord{3, 2};
    map.exitPos = tileToWorld(3, 2, 0.0f);

    LockerData lockerData;
    lockerData.id = 0;
    lockerData.cell = GridCoord{3, 1};
    lockerData.facingDir = glm::vec3(0.0f, 0.0f, 1.0f);
    lockerData.worldPos = tileToWorld(3, 1, 0.0f) + glm::vec3(0.0f, 0.0f, -(TILE_SIZE * 0.5f - 0.36f));
    lockerData.standPos = tileToWorld(3, 1, 0.0f);
    lockerData.sector = SectorId::SectorA;
    map.lockers.push_back(lockerData);

    map.monsterSpawnCells.push_back(MonsterSpawnPoint{
        MonsterType::Sentinel,
        GridCoord{1, 1},
        tileToWorld(1, 1, 0.0f),
        0
    });

    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Small);
    WorldInteractables interactables;
    interactables.init(map, cfg);
    Player player;
    player.init(map, cfg);
    MonsterManager manager;
    manager.init(map, cfg, 99ULL);

    LockerRuntime& locker = interactables.lockers()[0];
    Monster& sentinel = manager.monsters()[0];
    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;
    const auto mask = interactables.buildClosedDoorMask();

    // --- PART A: UNSEEN LOCKER ENTRY => SAFE ---
    // Sentinel facing AWAY (-X) at (1,1) while player enters locker at (3,1).
    player.setPosition(locker.standPos);
    sentinel.pos = tileToWorld(1, 1, 0.0f);
    sentinel.yaw = -HALF_PI; // looking West, away from player
    sentinel.state = MonsterState::Patrol;

    const bool witnessedA = manager.witnessLockerEntry(locker.id, locker, player, map, mask);
    EXPECT_FALSE(witnessedA);
    player.enterLocker(locker, witnessedA, noiseBus, sounds);
    noiseBus.clear();

    // Move Sentinel directly in front of the locker facing straight at it!
    sentinel.pos = locker.standPos;
    sentinel.yaw = PI; // looking North toward locker
    EXPECT_FALSE(sentinel.canSeePlayer(player, map, mask));

    for (int i = 0; i < 60; ++i) {
        const MonsterUpdateResult res = manager.update(1.0f / 60.0f, map, interactables, player, noiseBus, sounds);
        EXPECT_FALSE(res.playerCaught) << "Unseen player inside locker must never be killed";
    }

    player.exitLocker(locker, noiseBus, sounds);
    noiseBus.clear();

    // --- PART B: SEEN LOCKER ENTRY => MONSTER RIPS OPEN LOCKER & KILLS ---
    player.setPosition(locker.standPos);
    player.setFlashlightOn(true);
    sentinel.pos = tileToWorld(1, 1, 0.0f);
    sentinel.yaw = HALF_PI; // facing East directly at player entering locker!
    sentinel.state = MonsterState::Patrol;

    const bool witnessedB = manager.witnessLockerEntry(locker.id, locker, player, map, mask);
    EXPECT_TRUE(witnessedB);
    player.enterLocker(locker, witnessedB, noiseBus, sounds);
    noiseBus.clear();

    bool caught = false;
    bool ripped = false;
    for (int i = 0; i < 180; ++i) {
        const MonsterUpdateResult res = manager.update(1.0f / 60.0f, map, interactables, player, noiseBus, sounds);
        if (res.playerCaught) {
            caught = true;
            ripped = res.rippedFromLocker;
            break;
        }
    }
    EXPECT_TRUE(caught) << "Monster witnessing locker entry must rush and kill player";
    EXPECT_TRUE(ripped) << "Kill should be flagged as rippedFromLocker";
}

TEST(MonsterAiTest, OneHitKillJumpscareTransitionsToDead) {
    GameSession session;
    session.startNewRun(1337ULL, Difficulty::Small);
    ASSERT_EQ(session.state(), GameState::Playing);

    // Place first active monster right in front of the player (< 0.95m, same walkable tile -> clear LOS).
    Monster* killer = nullptr;
    for (auto& m : session.monsters().monsters()) {
        if (m.active) {
            killer = &m;
            break;
        }
    }
    ASSERT_NE(killer, nullptr);
    killer->pos = session.player().position() + glm::vec3(0.5f, 0.0f, 0.0f);

    GameSettings settings;
    PlayerInput idleIn;
    session.update(1.0f / 60.0f, idleIn, settings);

    EXPECT_EQ(session.state(), GameState::Jumpscare);
    EXPECT_FLOAT_EQ(session.fearLevel(), 1.0f);
    EXPECT_FALSE(session.deathCause().empty());
    EXPECT_TRUE(hasSound(session.soundEvents(), SoundId::Jumpscare));

    // Advance past JUMPSCARE_DURATION_SEC (1.4s) -> Dead screen.
    for (int i = 0; i < 100; ++i) {
        session.update(1.0f / 60.0f, idleIn, settings);
    }
    EXPECT_EQ(session.state(), GameState::Dead);
}

TEST(MonsterAiTest, EscalationCoreCollectionWaveSpawnsAndExitEscape) {
    // Medium difficulty: 4 cores required, 2 initial monsters, 3 max monsters (+1 Sentinel at 2 cores).
    GameSession session;
    session.startNewRun(4242ULL, Difficulty::Medium);
    ASSERT_EQ(session.state(), GameState::Playing);
    ASSERT_EQ(session.coresRequired(), 4);
    EXPECT_EQ(session.coresCollected(), 0);
    EXPECT_EQ(session.monsters().activeCount(), 2);
    EXPECT_FLOAT_EQ(session.monsters().escalationMultiplier(), 1.0f);
    EXPECT_FALSE(session.isExitUnlocked());

    // Keep active monsters far away in Patrol while we systematically test core pickups & escalation.
    auto parkMonstersFarAway = [&]() {
        for (auto& m : session.monsters().monsters()) {
            if (m.active && distXZ(m.pos, session.player().position()) < 8.0f) {
                // Move to a distant walkable tile (spawn or exit, whichever is farther)
                const float dSpawn = distXZ(session.map().spawnPos, session.player().position());
                const float dExit = distXZ(session.map().exitPos, session.player().position());
                m.pos = (dSpawn > dExit) ? session.map().spawnPos : session.map().exitPos;
                m.state = MonsterState::Patrol;
            }
        }
    };

    GameSettings settings;
    PlayerInput interactIn;
    interactIn.interactPressed = true;

    // 1. Attempting to use Exit Gate before collecting all cores leaves it locked.
    {
        const auto& gate = session.interactables().exitGate();
        const glm::vec3 approachPos = gate.worldPos + gate.facingDir * 1.2f;
        session.player().setPosition(approachPos);
        session.player().setLookDirection(
            glm::vec3(gate.worldPos.x, 1.40f, gate.worldPos.z) - session.player().eyePosition());
        parkMonstersFarAway();
        session.update(1.0f / 60.0f, interactIn, settings);
        EXPECT_EQ(session.state(), GameState::Playing);
        EXPECT_FALSE(session.isExitUnlocked());
    }

    // 2. Collect all 4 Energy Cores one by one.
    std::vector<int> coreIds;
    for (const auto& p : session.interactables().pickups()) {
        if (p.type == ItemType::EnergyCore) {
            coreIds.push_back(p.id);
        }
    }
    ASSERT_EQ(coreIds.size(), 4u);

    float prevEscalation = session.monsters().escalationMultiplier();
    for (std::size_t i = 0; i < coreIds.size(); ++i) {
        const PickupRuntime* core = session.interactables().getPickup(coreIds[i]);
        ASSERT_NE(core, nullptr);
        ASSERT_FALSE(core->collected);

        // Stand slightly offset on the same walkable tile and look straight at the core crystal.
        session.player().setPosition(core->worldPos + glm::vec3(0.45f, 0.0f, 0.0f));
        session.player().setLookDirection(
            glm::vec3(core->worldPos.x, 1.05f, core->worldPos.z) - session.player().eyePosition());
        parkMonstersFarAway();
        session.consumeSoundEvents();

        session.update(1.0f / 60.0f, interactIn, settings);

        EXPECT_EQ(session.coresCollected(), static_cast<int>(i + 1));
        EXPECT_GT(session.monsters().escalationMultiplier(), prevEscalation);
        prevEscalation = session.monsters().escalationMultiplier();
        EXPECT_TRUE(hasNoise(session.noiseBus(), NoiseType::CorePickup));
        EXPECT_TRUE(hasSound(session.soundEvents(), SoundId::CorePickup));

        if (i + 1 == 2) {
            EXPECT_EQ(session.monsters().activeCount(), 4) // +UNIT-13
                << "Wave 1 hunter should activate at half cores (2/4 on Medium)";
        }
        if (i + 1 < coreIds.size()) {
            EXPECT_FALSE(session.isExitUnlocked());
        } else {
            EXPECT_TRUE(session.isExitUnlocked());
            EXPECT_TRUE(session.interactables().exitGate().alarmActive);
            EXPECT_TRUE(session.monsters().isExitUnlocked());
            EXPECT_TRUE(hasSound(session.soundEvents(), SoundId::ExitAlarm));
        }
    }

    // 3. Entering unlocked Exit Airlock triggers Escaped victory state!
    const auto& gate = session.interactables().exitGate();
    session.player().setPosition(gate.worldPos);
    parkMonstersFarAway();
    PlayerInput idleIn;
    session.update(1.0f / 60.0f, idleIn, settings);
    EXPECT_EQ(session.state(), GameState::Escaped);

    // 4. Verify Large difficulty activates both Wave 1 (at 2 cores) and Wave 2 (at 4 cores -> 4 active).
    GameSession largeSession;
    largeSession.startNewRun(9001ULL, Difficulty::Large);
    ASSERT_EQ(largeSession.monsters().activeCount(), 2);
    std::vector<SoundEvent> waveSounds;
    largeSession.monsters().onCoreCollected(2, 5, largeSession.player().position(),
                                            largeSession.map(), waveSounds);
    EXPECT_EQ(largeSession.monsters().activeCount(), 4); // +UNIT-13
    largeSession.monsters().onCoreCollected(4, 5, largeSession.player().position(),
                                            largeSession.map(), waveSounds);
    EXPECT_EQ(largeSession.monsters().activeCount(), 5);
}

} // namespace
} // namespace horror

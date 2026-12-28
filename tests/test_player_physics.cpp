#include <gtest/gtest.h>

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

BunkerMap makeTestMap(const std::vector<std::string>& rows) {
    BunkerMap map;
    const int h = static_cast<int>(rows.size());
    const int w = h > 0 ? static_cast<int>(rows[0].size()) : 0;
    map.resize(w, h, CellType::Wall);

    for (int gz = 0; gz < h; ++gz) {
        for (int gx = 0; gx < w; ++gx) {
            const char ch = rows[static_cast<std::size_t>(gz)][static_cast<std::size_t>(gx)];
            if (ch == '.' || ch == 'S' || ch == 'L') {
                map.setCell(gx, gz, CellType::Floor);
                if (ch == 'S') {
                    map.spawnCell = GridCoord{gx, gz};
                    map.spawnPos = tileToWorld(gx, gz, 0.0f);
                } else if (ch == 'L') {
                    // Place locker backed against north wall (z-1), facing +Z.
                    LockerData locker;
                    locker.id = static_cast<int>(map.lockers.size());
                    locker.cell = GridCoord{gx, gz};
                    locker.facingDir = glm::vec3(0.0f, 0.0f, 1.0f);
                    locker.worldPos = tileToWorld(gx, gz, 0.0f) +
                                      glm::vec3(0.0f, 0.0f, -(TILE_SIZE * 0.5f - 0.36f));
                    locker.standPos = tileToWorld(gx, gz, 0.0f);
                    locker.sector = map.getSector(gx, gz);
                    map.lockers.push_back(locker);
                }
            } else if (ch == 'N' || ch == 'E') {
                map.setCell(gx, gz, CellType::Doorway);
                DoorData door;
                door.id = static_cast<int>(map.doors.size());
                door.cell = GridCoord{gx, gz};
                door.orientation = (ch == 'N') ? DoorOrientation::NorthSouth : DoorOrientation::EastWest;
                door.initialState = DoorState::Closed;
                door.worldPos = tileToWorld(gx, gz, 0.0f);
                door.sector = map.getSector(gx, gz);
                map.doors.push_back(door);
            }
        }
    }
    map.rebuildDoorLookup();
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

TEST(PlayerPhysicsTest, WallCollisionAndSmoothWallSliding) {
    const BunkerMap map = makeTestMap({
        "#####",
        "#...#",
        "#...#",
        "#.S.#",
        "#...#",
        "#####"
    });
    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Medium);
    WorldInteractables interactables;
    interactables.init(map, cfg);
    Player player;
    player.init(map, cfg);

    GameSettings settings;
    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;
    const std::vector<bool> closedMask = interactables.buildClosedDoorMask();

    // 1. Face East (+X) and push directly into East wall at x = 4 * TILE_SIZE = 12.0m.
    player.setLookDirection(glm::vec3(1.0f, 0.0f, 0.0f));
    PlayerInput walkFwd;
    walkFwd.forward = 1.0f;
    for (int i = 0; i < 120; ++i) {
        player.update(1.0f / 60.0f, walkFwd, settings, map, interactables, closedMask, noiseBus, sounds);
    }

    const float eastWallX = 4.0f * TILE_SIZE;
    EXPECT_LE(player.position().x, eastWallX - PLAYER_RADIUS + 1e-3f);
    EXPECT_GE(player.position().x, eastWallX - PLAYER_RADIUS - 0.05f);

    // 2. Push diagonally into East wall + South (+X and +Z): player must slide along Z without penetrating X.
    const float startZ = player.position().z;
    PlayerInput diagInput;
    diagInput.forward = 1.0f; // +X (into wall)
    diagInput.right = 1.0f;   // +Z (along wall)
    for (int i = 0; i < 60; ++i) {
        player.update(1.0f / 60.0f, diagInput, settings, map, interactables, closedMask, noiseBus, sounds);
    }

    const float southWallZ = 5.0f * TILE_SIZE;
    EXPECT_LE(player.position().x, eastWallX - PLAYER_RADIUS + 1e-3f);
    EXPECT_GT(player.position().z - startZ, 1.5f) << "Player should slide smoothly along wall";
    EXPECT_LE(player.position().z, southWallZ - PLAYER_RADIUS + 1e-3f);
}

TEST(PlayerPhysicsTest, ClosedDoorBlocksAndOpenDoorAllowsPassage) {
    // NorthSouth door at (1,2) separating (1,1) and (1,3).
    const BunkerMap nsMap = makeTestMap({
        "###",
        "#S#",
        "#N#",
        "#.#",
        "###"
    });
    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Medium);
    WorldInteractables interactables;
    interactables.init(nsMap, cfg);
    Player player;
    player.init(nsMap, cfg);

    GameSettings settings;
    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;

    const int doorId = nsMap.findDoorAt(1, 2);
    ASSERT_GE(doorId, 0);

    // Face South (+Z) toward the closed door and walk continuously for 1.5s.
    player.setLookDirection(glm::vec3(0.0f, 0.0f, 1.0f));
    PlayerInput walkFwd;
    walkFwd.forward = 1.0f;
    for (int i = 0; i < 90; ++i) {
        const auto mask = interactables.buildClosedDoorMask();
        player.update(1.0f / 60.0f, walkFwd, settings, nsMap, interactables, mask, noiseBus, sounds);
    }

    const float doorMidZ = 2.5f * TILE_SIZE;
    EXPECT_LE(player.position().z, doorMidZ - DOOR_HALF_THICKNESS - PLAYER_RADIUS + 2e-3f)
        << "Closed NorthSouth door must block player passage";

    // Open the door and let it finish opening animation.
    ASSERT_TRUE(interactables.toggleDoor(doorId, false, noiseBus, sounds));
    for (int i = 0; i < 40; ++i) {
        interactables.update(1.0f / 60.0f, nsMap, noiseBus, sounds);
    }
    const auto openMask = interactables.buildClosedDoorMask();
    ASSERT_FALSE(openMask[static_cast<std::size_t>(doorId)]);

    // Walk straight through the opened doorway into cell (1,3).
    for (int i = 0; i < 90; ++i) {
        player.update(1.0f / 60.0f, walkFwd, settings, nsMap, interactables, openMask, noiseBus, sounds);
    }
    EXPECT_EQ(worldToTile(player.position()), (GridCoord{1, 3}));

    // Also verify EastWest door blocks X passage when closed and allows when open.
    const BunkerMap ewMap = makeTestMap({
        "#####",
        "#SE.#",
        "#####"
    });
    WorldInteractables ewInter;
    ewInter.init(ewMap, cfg);
    Player ewPlayer;
    ewPlayer.init(ewMap, cfg);
    ewPlayer.setLookDirection(glm::vec3(1.0f, 0.0f, 0.0f));

    const int ewDoorId = ewMap.findDoorAt(2, 1);
    ASSERT_GE(ewDoorId, 0);

    for (int i = 0; i < 90; ++i) {
        const auto mask = ewInter.buildClosedDoorMask();
        ewPlayer.update(1.0f / 60.0f, walkFwd, settings, ewMap, ewInter, mask, noiseBus, sounds);
    }
    const float doorMidX = 2.5f * TILE_SIZE;
    EXPECT_LE(ewPlayer.position().x, doorMidX - DOOR_HALF_THICKNESS - PLAYER_RADIUS + 2e-3f)
        << "Closed EastWest door must block player passage";

    ewInter.setDoorOpenImmediate(ewDoorId, true);
    const auto ewOpenMask = ewInter.buildClosedDoorMask();
    for (int i = 0; i < 90; ++i) {
        ewPlayer.update(1.0f / 60.0f, walkFwd, settings, ewMap, ewInter, ewOpenMask, noiseBus, sounds);
    }
    EXPECT_EQ(worldToTile(ewPlayer.position()), (GridCoord{3, 1}));
}

TEST(PlayerPhysicsTest, WalkSprintCrouchSpeedsEyeHeightStaminaAndFootsteps) {
    const BunkerMap map = makeTestMap({
        "##############",
        "#S...........#",
        "##############"
    });
    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Medium);
    WorldInteractables interactables;
    interactables.init(map, cfg);
    Player player;
    player.init(map, cfg);

    GameSettings settings;
    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;
    const auto mask = interactables.buildClosedDoorMask();
    player.setLookDirection(glm::vec3(1.0f, 0.0f, 0.0f));

    // 1. Walk for 1.0s -> ~3.4m moved, emits WalkStep & FootstepWalk.
    const float x0 = player.position().x;
    PlayerInput walkIn;
    walkIn.forward = 1.0f;
    for (int i = 0; i < 60; ++i) {
        player.update(1.0f / 60.0f, walkIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_NEAR(player.position().x - x0, PLAYER_WALK_SPEED * 1.0f, 0.08f);
    EXPECT_TRUE(hasNoise(noiseBus, NoiseType::WalkStep));
    EXPECT_TRUE(hasSound(sounds, SoundId::FootstepWalk));

    // 2. Crouch for 1.0s -> ~1.85m moved, eye height drops toward 1.05m, emits CrouchStep.
    noiseBus.clear();
    sounds.clear();
    const float x1 = player.position().x;
    PlayerInput crouchIn;
    crouchIn.forward = 1.0f;
    crouchIn.crouch = true;
    for (int i = 0; i < 60; ++i) {
        player.update(1.0f / 60.0f, crouchIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_NEAR(player.position().x - x1, PLAYER_CROUCH_SPEED * 1.0f, 0.08f);
    EXPECT_LT(player.eyeHeight(), 1.10f);
    EXPECT_NEAR(player.eyeHeight(), PLAYER_EYE_HEIGHT_CROUCH, 0.03f);
    EXPECT_TRUE(hasNoise(noiseBus, NoiseType::CrouchStep));
    EXPECT_TRUE(hasSound(sounds, SoundId::FootstepCrouch));

    // Stand back up -> eye height smoothly recovers toward 1.65m.
    PlayerInput idleIn;
    for (int i = 0; i < 60; ++i) {
        player.update(1.0f / 60.0f, idleIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_NEAR(player.eyeHeight(), PLAYER_EYE_HEIGHT_STAND, 0.03f);

    // 3. Sprint -> ~6.0m/s, drains stamina, emits SprintStep, hits exhaustion at 0 stamina.
    noiseBus.clear();
    sounds.clear();
    player.setPosition(map.spawnPos);
    const float x2 = player.position().x;
    PlayerInput sprintIn;
    sprintIn.forward = 1.0f;
    sprintIn.sprint = true;
    for (int i = 0; i < 60; ++i) {
        player.update(1.0f / 60.0f, sprintIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_NEAR(player.position().x - x2, PLAYER_SPRINT_SPEED * 1.0f, 0.12f);
    EXPECT_NEAR(player.stamina(), PLAYER_STAMINA_MAX - PLAYER_STAMINA_DRAIN * 1.0f, 0.5f);
    EXPECT_TRUE(hasNoise(noiseBus, NoiseType::SprintStep));
    EXPECT_TRUE(hasSound(sounds, SoundId::FootstepSprint));

    // Keep sprinting until the exact frame exhaustion triggers (~3.17s more).
    int sprintSteps = 0;
    while (!player.isExhausted() && sprintSteps < 300) {
        player.update(1.0f / 60.0f, sprintIn, settings, map, interactables, mask, noiseBus, sounds);
        ++sprintSteps;
    }
    EXPECT_LT(sprintSteps, 220);
    EXPECT_TRUE(player.isExhausted());
    EXPECT_TRUE(player.heavyBreathing());
    EXPECT_FALSE(player.isSprinting());
    EXPECT_FLOAT_EQ(player.stamina(), 0.0f);

    // While exhausted, holding sprint still limits speed to walk speed (3.4 m/s),
    // and during the 1.1s regen delay (~0.9s = 54 frames) stamina remains 0.
    player.setPosition(map.spawnPos);
    const float xExhaustStart = player.position().x;
    for (int i = 0; i < 54; ++i) {
        player.update(1.0f / 60.0f, sprintIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_NEAR(player.position().x - xExhaustStart, PLAYER_WALK_SPEED * (54.0f / 60.0f), 0.08f);
    EXPECT_FLOAT_EQ(player.stamina(), 0.0f);
    EXPECT_TRUE(player.isExhausted());

    // After another 2.0s resting, stamina climbs past 20% and clears exhaustion.
    for (int i = 0; i < 120; ++i) {
        player.update(1.0f / 60.0f, idleIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_GE(player.stamina(), PLAYER_STAMINA_EXHAUST_RECOVERY);
    EXPECT_FALSE(player.isExhausted());
}

TEST(PlayerPhysicsTest, FlashlightBatteryDrainShutoffFlickerAndPickup) {
    const BunkerMap map = makeTestMap({
        "#####",
        "#.S.#",
        "#####"
    });
    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Medium);
    WorldInteractables interactables;
    interactables.init(map, cfg);
    Player player;
    player.init(map, cfg);

    GameSettings settings;
    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;
    const auto mask = interactables.buildClosedDoorMask();

    ASSERT_TRUE(player.flashlightOn());
    ASSERT_FLOAT_EQ(player.battery(), 100.0f);

    // 1. Toggle OFF: battery must not drain while off.
    PlayerInput toggleIn;
    toggleIn.flashlightPressed = true;
    player.update(0.1f, toggleIn, settings, map, interactables, mask, noiseBus, sounds);
    EXPECT_FALSE(player.flashlightOn());
    EXPECT_TRUE(hasSound(sounds, SoundId::FlashlightClick));

    PlayerInput idleIn;
    for (int i = 0; i < 50; ++i) {
        player.update(0.1f, idleIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_FLOAT_EQ(player.battery(), 100.0f);

    // 2. Toggle ON: drains at cfg.batteryDrainPerSec.
    player.update(0.1f, toggleIn, settings, map, interactables, mask, noiseBus, sounds);
    EXPECT_TRUE(player.flashlightOn());
    const float afterToggleBat = player.battery();
    for (int i = 0; i < 100; ++i) {
        player.update(0.1f, idleIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_NEAR(afterToggleBat - player.battery(), cfg.batteryDrainPerSec * 10.0f, 0.05f);

    // 3. Low battery (<20%) causes flicker dips < 1.0.
    player.setBattery(10.0f);
    float minFlicker = 1.0f;
    for (int i = 0; i < 120; ++i) {
        player.updateFlashlightFlicker(1.0f / 30.0f, 0.0f, static_cast<float>(i) / 30.0f);
        minFlicker = std::min(minFlicker, player.flashlightFlicker());
    }
    EXPECT_LT(minFlicker, 0.85f) << "Low battery should produce realistic flicker dips";

    // 4. Draining to 0% shuts flashlight off; toggling at 0% keeps it off.
    player.setBattery(0.2f);
    for (int i = 0; i < 10; ++i) {
        player.update(0.1f, idleIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_FLOAT_EQ(player.battery(), 0.0f);
    EXPECT_FALSE(player.flashlightOn());

    player.update(0.1f, toggleIn, settings, map, interactables, mask, noiseBus, sounds);
    EXPECT_FALSE(player.flashlightOn());

    // 5. Battery pickup adds +40% (clamped to 100%) and allows turning flashlight back on.
    player.addBattery(40.0f);
    EXPECT_FLOAT_EQ(player.battery(), 40.0f);
    player.update(0.1f, toggleIn, settings, map, interactables, mask, noiseBus, sounds);
    EXPECT_TRUE(player.flashlightOn());
    player.addBattery(90.0f);
    EXPECT_FLOAT_EQ(player.battery(), 100.0f);
}

TEST(PlayerPhysicsTest, GlowstickThrowPhysicsAndInventoryLimit) {
    const BunkerMap map = makeTestMap({
        "#######",
        "#S....#",
        "#######"
    });
    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Small); // startGlowsticks = 8
    WorldInteractables interactables;
    interactables.init(map, cfg);
    Player player;
    player.init(map, cfg);

    GameSettings settings;
    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;
    const auto mask = interactables.buildClosedDoorMask();
    player.setLookDirection(glm::vec3(1.0f, 0.0f, 0.0f));

    ASSERT_EQ(player.glowsticks(), cfg.startGlowsticks);

    // Throw 1 glowstick and simulate until it bounces & settles on the floor.
    PlayerInput throwIn;
    throwIn.glowstickPressed = true;
    player.update(1.0f / 60.0f, throwIn, settings, map, interactables, mask, noiseBus, sounds);

    EXPECT_EQ(player.glowsticks(), cfg.startGlowsticks - 1);
    ASSERT_EQ(interactables.glowsticks().size(), 1u);
    EXPECT_TRUE(hasNoise(noiseBus, NoiseType::GlowstickDrop));
    EXPECT_TRUE(hasSound(sounds, SoundId::GlowstickSnap));

    for (int i = 0; i < 180; ++i) {
        interactables.update(1.0f / 60.0f, map, noiseBus, sounds);
    }
    const auto& gs = interactables.glowsticks()[0];
    EXPECT_TRUE(gs.settled);
    EXPECT_NEAR(gs.pos.y, 0.06f, 0.01f);
    EXPECT_TRUE(map.isWalkable(worldToTile(gs.pos)));

    // Exhaust all remaining glowsticks plus 3 extra presses -> inventory stops at 0.
    for (int i = 0; i < cfg.startGlowsticks + 3; ++i) {
        player.update(1.0f / 60.0f, throwIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_EQ(player.glowsticks(), 0);
    EXPECT_EQ(static_cast<int>(interactables.glowsticks().size()), cfg.startGlowsticks);

    // Adding a glowstick pack (+3) allows throwing again.
    player.addGlowsticks(3);
    EXPECT_EQ(player.glowsticks(), 3);
    player.update(1.0f / 60.0f, throwIn, settings, map, interactables, mask, noiseBus, sounds);
    EXPECT_EQ(player.glowsticks(), 2);
    EXPECT_EQ(static_cast<int>(interactables.glowsticks().size()), cfg.startGlowsticks + 1);
}

TEST(PlayerPhysicsTest, LockerHidingClampsCameraDisablesFlashlightAndExitsCleanly) {
    const BunkerMap map = makeTestMap({
        "#####",
        "#SL.#",
        "#...#",
        "#####"
    });
    const DifficultyConfig cfg = getDifficultyConfig(Difficulty::Medium);
    WorldInteractables interactables;
    interactables.init(map, cfg);
    Player player;
    player.init(map, cfg);

    ASSERT_EQ(interactables.lockers().size(), 1u);
    LockerRuntime& locker = interactables.lockers()[0];

    GameSettings settings;
    NoiseBus noiseBus;
    std::vector<SoundEvent> sounds;
    const auto mask = interactables.buildClosedDoorMask();

    player.enterLocker(locker, /*witnessed=*/false, noiseBus, sounds);
    EXPECT_TRUE(player.inLocker());
    EXPECT_EQ(player.activeLockerId(), locker.id);
    EXPECT_FALSE(player.seenEnteringLocker());
    EXPECT_FALSE(player.flashlightOn());
    EXPECT_TRUE(locker.occupied);
    EXPECT_TRUE(hasNoise(noiseBus, NoiseType::LockerUse));
    EXPECT_TRUE(hasSound(sounds, SoundId::LockerUse));

    const float baseYaw = player.yaw();

    // Attempt huge mouse spin + movement + flashlight toggle inside locker.
    PlayerInput wildIn;
    wildIn.forward = 1.0f;
    wildIn.right = 1.0f;
    wildIn.mouseDeltaX = 5000.0f;
    wildIn.mouseDeltaY = -5000.0f;
    wildIn.flashlightPressed = true;
    for (int i = 0; i < 30; ++i) {
        player.update(1.0f / 60.0f, wildIn, settings, map, interactables, mask, noiseBus, sounds);
    }

    EXPECT_FALSE(player.flashlightOn());
    EXPECT_NEAR(player.position().x, locker.worldPos.x, 1e-4f);
    EXPECT_NEAR(player.position().z, locker.worldPos.z, 1e-4f);
    EXPECT_GT(player.lockerMask(), 0.95f);

    const float relYaw = std::abs(normalizeAngle(player.yaw() - baseYaw));
    EXPECT_LE(relYaw, PLAYER_LOCKER_MAX_YAW_OFFSET_DEG * DEG_TO_RAD + 1e-3f);
    EXPECT_LE(std::abs(player.pitch()), PLAYER_LOCKER_MAX_PITCH_DEG * DEG_TO_RAD + 1e-3f);

    // Exit locker: returns to standPos and clears occupied + lockerMask.
    player.exitLocker(locker, noiseBus, sounds);
    EXPECT_FALSE(player.inLocker());
    EXPECT_FALSE(locker.occupied);
    EXPECT_NEAR(player.position().x, locker.standPos.x, 1e-4f);
    EXPECT_NEAR(player.position().z, locker.standPos.z, 1e-4f);

    PlayerInput idleIn;
    for (int i = 0; i < 20; ++i) {
        player.update(1.0f / 60.0f, idleIn, settings, map, interactables, mask, noiseBus, sounds);
    }
    EXPECT_FLOAT_EQ(player.lockerMask(), 0.0f);
}

} // namespace
} // namespace horror

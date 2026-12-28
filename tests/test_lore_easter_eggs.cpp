#include <gtest/gtest.h>

#include "audio/SoundSynth.hpp"
#include "core/Math.hpp"
#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "gameplay/GameSession.hpp"
#include "gameplay/Interactables.hpp"
#include "render/ProceduralTextures.hpp"
#include "world/BunkerMap.hpp"
#include "world/MazeGenerator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <set>
#include <string>
#include <vector>

namespace horror {
namespace {

std::size_t countUtf8Codepoints(const char* s) {
    if (s == nullptr) {
        return 0u;
    }
    std::size_t count = 0u;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p != 0u; ++p) {
        if ((*p & 0xC0u) != 0x80u) {
            ++count;
        }
    }
    return count;
}

std::vector<int> computeReachableFromSpawn(const BunkerMap& map) {
    const std::size_t total = static_cast<std::size_t>(map.width * map.height);
    std::vector<int> dist(total, -1);
    if (!map.isWalkable(map.spawnCell)) {
        return dist;
    }
    static constexpr int kDx[4] = {0, 1, 0, -1};
    static constexpr int kDz[4] = {-1, 0, 1, 0};

    std::queue<GridCoord> q;
    dist[static_cast<std::size_t>(map.spawnCell.z * map.width + map.spawnCell.x)] = 0;
    q.push(map.spawnCell);
    while (!q.empty()) {
        const GridCoord cur = q.front();
        q.pop();
        const int curD = dist[static_cast<std::size_t>(cur.z * map.width + cur.x)];
        for (int d = 0; d < 4; ++d) {
            const int nx = cur.x + kDx[d];
            const int nz = cur.z + kDz[d];
            if (!map.isWalkable(nx, nz)) {
                continue;
            }
            const std::size_t idx = static_cast<std::size_t>(nz * map.width + nx);
            if (dist[idx] < 0) {
                dist[idx] = curD + 1;
                q.push(GridCoord{nx, nz});
            }
        }
    }
    return dist;
}

// Positions a player right in front of a lore clue, staring directly at its interaction point,
// while clearing/deactivating monsters and hiding any interfering survival objects.
void aimPlayerAtClue(Player& player, const LoreClueData& clue, const BunkerMap& map) {
    const bool isWallClue = (clue.propType == LorePropType::BrokenTerminal ||
                             clue.propType == LorePropType::LockerScratch);
    if (isWallClue) {
        const glm::vec3 standPos(
            clue.pos.x + clue.normal.x * 1.15f,
            0.0f,
            clue.pos.z + clue.normal.z * 1.15f);
        player.setPosition(standPos);
        player.setLookDirection(clue.pos - player.eyePosition());
    } else {
        const glm::vec3 cellCenter = tileToWorld(clue.cell, 0.0f);
        glm::vec3 standPos = cellCenter;
        if (distXZ(standPos, clue.pos) < 0.20f) {
            standPos = clue.pos + glm::vec3(0.45f, 0.0f, 0.0f);
            if (!map.isWalkable(worldToTile(standPos))) {
                standPos = cellCenter;
            }
        }
        player.setPosition(standPos);
        const glm::vec3 targetPos(clue.pos.x, 0.14f, clue.pos.z);
        player.setLookDirection(targetPos - player.eyePosition());
    }
}

void neutralizeMonstersForStealthTest(GameSession& session) {
    for (auto& m : session.monsters().monsters()) {
        m.active = false;
    }
}

double computePcmRms(const std::vector<int16_t>& samples) {
    if (samples.empty()) {
        return 0.0;
    }
    double sumSq = 0.0;
    for (int16_t s : samples) {
        const double v = static_cast<double>(s);
        sumSq += v * v;
    }
    return std::sqrt(sumSq / static_cast<double>(samples.size()));
}

int computePcmPeak(const std::vector<int16_t>& samples) {
    int peak = 0;
    for (int16_t s : samples) {
        peak = std::max(peak, std::abs(static_cast<int>(s)));
    }
    return peak;
}

// =============================================================================
// 1. Deterministic Lore Placement & Budgets Across SP and Co-op Difficulties
// =============================================================================

TEST(EnvironmentalLoreTest, DeterministicPlacementAndBudgetsAcrossAllSpAndCoopDifficulties) {
    const std::array<Difficulty, 3> diffs = {Difficulty::Small, Difficulty::Medium, Difficulty::Large};
    const std::array<uint64_t, 3> seeds = {1337ULL, 9001ULL, 0xCAFE55AAULL};

    for (bool isCoop : {false, true}) {
        for (Difficulty diff : diffs) {
            for (uint64_t seed : seeds) {
                SCOPED_TRACE(::testing::Message()
                             << "mode=" << (isCoop ? "Coop" : "SP")
                             << " diff=" << difficultyName(diff)
                             << " seed=" << seed);

                const BunkerMap mapA = isCoop
                    ? MazeGenerator::generateCoop(seed, diff)
                    : MazeGenerator::generate(seed, diff);
                const BunkerMap mapB = isCoop
                    ? MazeGenerator::generateCoop(seed, diff)
                    : MazeGenerator::generate(seed, diff);

                // Count budgets: 3-6 graffiti, 4-7 micro-clues, 4-6 visual props.
                EXPECT_GE(mapA.loreGraffiti.size(), 3u);
                EXPECT_LE(mapA.loreGraffiti.size(), 6u);
                EXPECT_GE(mapA.loreClues.size(), 4u);
                EXPECT_LE(mapA.loreClues.size(), 7u);
                EXPECT_GE(mapA.loreVisualProps.size(), 4u);
                EXPECT_LE(mapA.loreVisualProps.size(), 6u);

                // Bit-for-bit determinism across repeated generation.
                ASSERT_EQ(mapA.loreGraffiti.size(), mapB.loreGraffiti.size());
                for (std::size_t i = 0; i < mapA.loreGraffiti.size(); ++i) {
                    EXPECT_EQ(mapA.loreGraffiti[i].type, mapB.loreGraffiti[i].type);
                    EXPECT_FLOAT_EQ(mapA.loreGraffiti[i].pos.x, mapB.loreGraffiti[i].pos.x);
                    EXPECT_FLOAT_EQ(mapA.loreGraffiti[i].pos.y, mapB.loreGraffiti[i].pos.y);
                    EXPECT_FLOAT_EQ(mapA.loreGraffiti[i].pos.z, mapB.loreGraffiti[i].pos.z);
                    EXPECT_FLOAT_EQ(mapA.loreGraffiti[i].yaw, mapB.loreGraffiti[i].yaw);
                    EXPECT_EQ(mapA.loreGraffiti[i].sector, mapB.loreGraffiti[i].sector);
                }

                ASSERT_EQ(mapA.loreClues.size(), mapB.loreClues.size());
                for (std::size_t i = 0; i < mapA.loreClues.size(); ++i) {
                    EXPECT_EQ(mapA.loreClues[i].id, mapB.loreClues[i].id);
                    EXPECT_EQ(mapA.loreClues[i].clueIndex, mapB.loreClues[i].clueIndex);
                    EXPECT_EQ(mapA.loreClues[i].propType, mapB.loreClues[i].propType);
                    EXPECT_EQ(mapA.loreClues[i].cell, mapB.loreClues[i].cell);
                    EXPECT_FLOAT_EQ(mapA.loreClues[i].pos.x, mapB.loreClues[i].pos.x);
                    EXPECT_FLOAT_EQ(mapA.loreClues[i].pos.y, mapB.loreClues[i].pos.y);
                    EXPECT_FLOAT_EQ(mapA.loreClues[i].pos.z, mapB.loreClues[i].pos.z);
                }

                ASSERT_EQ(mapA.loreVisualProps.size(), mapB.loreVisualProps.size());
                for (std::size_t i = 0; i < mapA.loreVisualProps.size(); ++i) {
                    EXPECT_EQ(mapA.loreVisualProps[i].type, mapB.loreVisualProps[i].type);
                    EXPECT_FLOAT_EQ(mapA.loreVisualProps[i].pos.x, mapB.loreVisualProps[i].pos.x);
                    EXPECT_FLOAT_EQ(mapA.loreVisualProps[i].pos.y, mapB.loreVisualProps[i].pos.y);
                    EXPECT_FLOAT_EQ(mapA.loreVisualProps[i].pos.z, mapB.loreVisualProps[i].pos.z);
                    EXPECT_FLOAT_EQ(mapA.loreVisualProps[i].yaw, mapB.loreVisualProps[i].yaw);
                }

                // Zero duplicate graffiti types on the same map.
                std::set<uint8_t> seenGraffitiTypes;
                for (const auto& g : mapA.loreGraffiti) {
                    EXPECT_TRUE(seenGraffitiTypes.insert(static_cast<uint8_t>(g.type)).second)
                        << "Duplicate graffiti type spawned on same map";
                }

                // All micro-clues have distinct clueIndex, valid lookup, and are reachable from spawn.
                const std::vector<int> bfs = computeReachableFromSpawn(mapA);
                std::set<uint8_t> seenClueIndices;
                for (std::size_t i = 0; i < mapA.loreClues.size(); ++i) {
                    const LoreClueData& clue = mapA.loreClues[i];
                    EXPECT_EQ(clue.id, static_cast<int>(i));
                    ASSERT_NE(mapA.getLoreClue(clue.id), nullptr);
                    EXPECT_TRUE(seenClueIndices.insert(clue.clueIndex).second)
                        << "Duplicate clueIndex spawned on same map";
                    ASSERT_TRUE(mapA.inBounds(clue.cell));
                    EXPECT_TRUE(mapA.isWalkable(clue.cell));
                    EXPECT_GE(bfs[static_cast<std::size_t>(clue.cell.z * mapA.width + clue.cell.x)], 0)
                        << "Lore clue is unreachable from spawn";
                    EXPECT_NE(clue.cell, mapA.spawnCell);
                    EXPECT_NE(clue.cell, mapA.exitCell);
                    if (isCoop) {
                        EXPECT_NE(clue.cell, mapA.coopSpawnCell2);
                        const RoomInfo* room = mapA.findRoomAt(clue.cell.x, clue.cell.z);
                        EXPECT_FALSE(room != nullptr && room->isVault)
                            << "Lore clue must not spawn inside a locked Co-op vault";
                    }
                }
                EXPECT_EQ(mapA.getLoreClue(-1), nullptr);
                EXPECT_EQ(mapA.getLoreClue(static_cast<int>(mapA.loreClues.size())), nullptr);
            }
        }
    }
}

// =============================================================================
// 2. SP vs Co-op Lore Gating & Crisp Micro-Clue Catalog Verification
// =============================================================================

TEST(EnvironmentalLoreTest, SpNeverSpawnsCoopCluesAndCoopIncludesCoopClues) {
    const std::array<Difficulty, 3> diffs = {Difficulty::Small, Difficulty::Medium, Difficulty::Large};

    // Across 24 SP maps (8 seeds x 3 sizes), ZERO Co-op/Mimic-only clues may ever spawn.
    for (Difficulty diff : diffs) {
        for (uint64_t seed = 100ULL; seed < 108ULL; ++seed) {
            const BunkerMap spMap = MazeGenerator::generate(seed, diff);
            ASSERT_FALSE(spMap.loreClues.empty());
            for (const auto& clue : spMap.loreClues) {
                const LoreClueEntry& entry = getLoreClueEntry(clue.clueIndex);
                EXPECT_FALSE(entry.isCoopOnly)
                    << "Singleplayer map spawned Co-op-only clue id=" << static_cast<int>(entry.id);
            }
        }
    }

    // Across Co-op maps, Co-op/Mimic-only clues are always included (1+ Small, 2+ Medium, 3+ Large).
    for (Difficulty diff : diffs) {
        const int expectedMinCoop = (diff == Difficulty::Small) ? 1 : ((diff == Difficulty::Medium) ? 2 : 3);
        for (uint64_t seed = 200ULL; seed < 204ULL; ++seed) {
            const BunkerMap coopMap = MazeGenerator::generateCoop(seed, diff);
            int coopCount = 0;
            for (const auto& clue : coopMap.loreClues) {
                if (getLoreClueEntry(clue.clueIndex).isCoopOnly) {
                    ++coopCount;
                }
            }
            EXPECT_GE(coopCount, expectedMinCoop)
                << "Co-op map diff=" << difficultyName(diff) << " seed=" << seed
                << " missing Co-op-only clues";
        }
    }
}

TEST(EnvironmentalLoreTest, AllCatalogEntriesHaveCrispShortLinesAndValidPrompts) {
    ASSERT_EQ(LORE_CLUE_CATALOG_COUNT, 14u);

    int coopOnlyCount = 0;
    int generalCount = 0;
    std::set<uint8_t> seenIds;

    for (std::size_t i = 0; i < LORE_CLUE_CATALOG_COUNT; ++i) {
        const LoreClueEntry& e = LORE_CLUE_CATALOG[i];
        EXPECT_TRUE(seenIds.insert(e.id).second);
        EXPECT_EQ(e.id, static_cast<uint8_t>(i));

        ASSERT_NE(e.promptLabel, nullptr);
        ASSERT_NE(e.line1, nullptr);
        ASSERT_NE(e.line2, nullptr);

        const std::string prompt(e.promptLabel);
        const std::string line1(e.line1);
        const std::string line2(e.line2);

        EXPECT_FALSE(prompt.empty());
        EXPECT_EQ(prompt.rfind("[E] ", 0), 0u) << "Prompt should begin with [E] : " << prompt;

        // 1-2 crisp lines, each <= 48 chars, NEVER multi-paragraph (zero embedded newlines).
        EXPECT_FALSE(line1.empty());
        EXPECT_EQ(line1.find('\n'), std::string::npos);
        EXPECT_EQ(line1.find('\r'), std::string::npos);
        EXPECT_LE(countUtf8Codepoints(e.line1), 48u) << "line1 too long: " << line1;

        EXPECT_EQ(line2.find('\n'), std::string::npos);
        EXPECT_EQ(line2.find('\r'), std::string::npos);
        if (!line2.empty()) {
            EXPECT_LE(countUtf8Codepoints(e.line2), 48u) << "line2 too long: " << line2;
        }

        if (e.isCoopOnly) {
            ++coopOnlyCount;
        } else {
            ++generalCount;
        }
    }

    EXPECT_GT(coopOnlyCount, 0);
    EXPECT_GT(generalCount, 0);

    // Out-of-bounds index wraps safely without UB.
    const LoreClueEntry& wrapped = getLoreClueEntry(255u);
    EXPECT_NE(wrapped.line1, nullptr);
    EXPECT_NE(wrapped.promptLabel, nullptr);
}

// =============================================================================
// 3. Stealth Safety (Zero NoiseBus), Non-Blocking & Local SP + Slot 0/1 Co-op Inspect
// =============================================================================

TEST(EnvironmentalLoreTest, InspectionEmitsZeroNoiseNeverPausesAndWorksInSpAndBothCoopSlots) {
    GameSettings settings{};
    settings.sanitize();

    // A. Singleplayer local inspection
    {
        GameSession sp;
        sp.startNewRun(1337ULL, Difficulty::Medium);
        neutralizeMonstersForStealthTest(sp);
        ASSERT_FALSE(sp.map().loreClues.empty());

        const LoreClueData& clue = sp.map().loreClues.front();
        const LoreClueEntry& entry = getLoreClueEntry(clue.clueIndex);
        aimPlayerAtClue(sp.player(), clue, sp.map());

        // Clear initial sound events from startNewRun
        (void)sp.consumeSoundEvents();

        PlayerInput inspectInput{};
        inspectInput.interactPressed = true;
        sp.update(1.0f / 60.0f, inspectInput, settings);

        EXPECT_EQ(sp.state(), GameState::Playing) << "Lore inspection must NEVER pause gameplay";
        EXPECT_TRUE(sp.noiseBus().empty()) << "Lore inspection must emit ZERO NoiseBus events";
        ASSERT_TRUE(sp.hasLoreOverlay());
        EXPECT_EQ(sp.loreOverlayLine1(), std::string(entry.line1));
        EXPECT_EQ(sp.loreOverlayLine2(), std::string(entry.line2));
        EXPECT_EQ(sp.loreOverlayPropType(), clue.propType);
        EXPECT_GT(sp.loreOverlayTimer(), 4.0f);
        EXPECT_LE(sp.loreOverlayTimer(), sp.loreOverlayDuration());

        // Verify local 2D cosmetic audio feedback (never 3D loud alert).
        const auto sounds = sp.consumeSoundEvents();
        bool sawLocalLoreSound = false;
        for (const auto& s : sounds) {
            if (!s.is3D && (s.id == SoundId::LoreTapeStatic || s.id == SoundId::UiClick)) {
                sawLocalLoreSound = true;
            }
        }
        EXPECT_TRUE(sawLocalLoreSound);

        // Player stays responsive & overlay fades out automatically over LORE_OVERLAY_DURATION_SEC.
        PlayerInput idle{};
        for (int i = 0; i < 60; ++i) {
            sp.update(0.1f, idle, settings);
        }
        EXPECT_EQ(sp.state(), GameState::Playing);
        EXPECT_FALSE(sp.hasLoreOverlay());
    }

    // B. Symmetric Co-op Client Slot 0 AND Slot 1 local inspection (zero network events!)
    for (int assignedSlot : {0, 1}) {
        SCOPED_TRACE(::testing::Message() << "CoopClient assignedSlot=" << assignedSlot);

        GameSession client;
        client.startCoopRun(4242ULL, Difficulty::Small, GameMode::CoopClient, assignedSlot);
        neutralizeMonstersForStealthTest(client);
        ASSERT_EQ(client.localPlayerIndex(), assignedSlot);
        ASSERT_FALSE(client.map().loreClues.empty());

        // Move remote partner far away so partner doesn't trigger revive or overlap.
        client.remotePlayer().setPosition(client.map().exitPos);

        const LoreClueData& clue = client.map().loreClues.front();
        const LoreClueEntry& entry = getLoreClueEntry(clue.clueIndex);
        aimPlayerAtClue(client.localPlayer(), clue, client.map());
        (void)client.consumeSoundEvents();
        (void)client.consumeCoopEvents();

        PlayerInput inspectInput{};
        inspectInput.interactPressed = true;
        client.updateCoopClient(1.0f / 60.0f, inspectInput, settings);

        EXPECT_EQ(client.state(), GameState::Playing);
        EXPECT_TRUE(client.noiseBus().empty()) << "Co-op lore inspection must emit ZERO NoiseBus events";
        EXPECT_TRUE(client.coopEvents().empty()) << "Co-op lore inspection must require ZERO extra net events";
        ASSERT_TRUE(client.hasLoreOverlay());
        EXPECT_EQ(client.loreOverlayLine1(), std::string(entry.line1));
        EXPECT_EQ(client.loreOverlayLine2(), std::string(entry.line2));
        EXPECT_EQ(client.loreOverlayPropType(), clue.propType);
    }
}

// =============================================================================
// 4. Strict Lowest Interaction Priority (Survival ALWAYS Beats Co-Located Lore!)
// =============================================================================

TEST(EnvironmentalLoreTest, SurvivalInteractablesAlwaysBeatCoLocatedLoreClue) {
    GameSession session;
    session.startNewRun(2026ULL, Difficulty::Small);
    BunkerMap& map = session.map();
    WorldInteractables& inter = session.interactables();

    ASSERT_FALSE(inter.pickups().empty());
    ASSERT_FALSE(inter.doors().empty());
    ASSERT_FALSE(inter.lockers().empty());

    // 1. Co-located Pickup vs LoreClue -> Pickup MUST win; once collected, LoreClue becomes targetable.
    {
        const PickupRuntime& pickup = inter.pickups().front();
        map.loreClues.clear();
        LoreClueData colClue{};
        colClue.id = 0;
        colClue.clueIndex = 2u; // CassetteTape (floor)
        colClue.propType = LorePropType::CassetteTape;
        colClue.cell = pickup.gridPos;
        colClue.pos = glm::vec3(pickup.worldPos.x, 0.0f, pickup.worldPos.z);
        colClue.normal = glm::vec3(0.0f, 1.0f, 0.0f);
        map.loreClues.push_back(colClue);

        const glm::vec3 eye(pickup.worldPos.x + 0.75f, PLAYER_EYE_HEIGHT_STAND, pickup.worldPos.z);
        const glm::vec3 lookAtPickup = glm::vec3(pickup.worldPos.x, 0.35f, pickup.worldPos.z) - eye;

        const InteractTarget beforeCollect = inter.findBestInteractTarget(eye, lookAtPickup, map);
        EXPECT_EQ(beforeCollect.type, InteractType::Pickup)
            << "Pickup MUST strictly beat co-located LoreClue";

        ItemType dummy{};
        ASSERT_TRUE(inter.collectPickup(pickup.id, dummy));

        const glm::vec3 lookAtClue = glm::vec3(colClue.pos.x, 0.14f, colClue.pos.z) - eye;
        const InteractTarget afterCollect = inter.findBestInteractTarget(eye, lookAtClue, map);
        EXPECT_EQ(afterCollect.type, InteractType::LoreClue)
            << "After survival pickup is gone, co-located LoreClue should become inspectable";
    }

    // 2. Co-located Door vs LoreClue -> Door MUST win.
    {
        const DoorRuntime& door = inter.doors().front();
        const glm::vec3 approachDir = (door.orientation == DoorOrientation::NorthSouth)
            ? glm::vec3(0.0f, 0.0f, 1.0f)
            : glm::vec3(1.0f, 0.0f, 0.0f);

        map.loreClues.clear();
        LoreClueData colClue{};
        colClue.id = 0;
        colClue.clueIndex = 0u; // BrokenTerminal (wall-style)
        colClue.propType = LorePropType::BrokenTerminal;
        colClue.cell = door.gridPos;
        colClue.pos = glm::vec3(door.worldPos.x, 1.35f, door.worldPos.z);
        colClue.normal = approachDir;
        map.loreClues.push_back(colClue);

        const glm::vec3 eye = glm::vec3(door.worldPos.x, PLAYER_EYE_HEIGHT_STAND, door.worldPos.z) +
                              approachDir * 1.15f;
        const glm::vec3 fwd = colClue.pos - eye;

        const InteractTarget t = inter.findBestInteractTarget(eye, fwd, map);
        EXPECT_EQ(t.type, InteractType::Door) << "Door MUST strictly beat co-located LoreClue";
    }

    // 3. Co-located Locker vs LoreClue -> Locker MUST win.
    {
        const LockerRuntime& locker = inter.lockers().front();
        map.loreClues.clear();
        LoreClueData colClue{};
        colClue.id = 0;
        colClue.clueIndex = 4u; // LockerScratch right on locker front
        colClue.propType = LorePropType::LockerScratch;
        colClue.cell = locker.gridPos;
        colClue.pos = glm::vec3(locker.worldPos.x, 1.25f, locker.worldPos.z);
        colClue.normal = locker.facingDir;
        map.loreClues.push_back(colClue);

        const glm::vec3 eye(locker.standPos.x, PLAYER_EYE_HEIGHT_STAND, locker.standPos.z);
        const glm::vec3 fwd = colClue.pos - eye;

        const InteractTarget t = inter.findBestInteractTarget(eye, fwd, map);
        EXPECT_EQ(t.type, InteractType::Locker) << "Locker MUST strictly beat co-located LoreClue";
    }

    // 4. Co-located Downed Partner vs LoreClue in Co-op -> RevivePartner MUST win.
    {
        const glm::vec3 pPos = map.spawnPos;
        map.loreClues.clear();
        LoreClueData colClue{};
        colClue.id = 0;
        colClue.clueIndex = 12u; // CassetteTape right beneath downed partner
        colClue.propType = LorePropType::CassetteTape;
        colClue.cell = map.spawnCell;
        colClue.pos = pPos;
        colClue.normal = glm::vec3(0.0f, 1.0f, 0.0f);
        map.loreClues.push_back(colClue);

        const glm::vec3 eye(pPos.x + 0.8f, PLAYER_EYE_HEIGHT_STAND, pPos.z);
        const glm::vec3 fwd = glm::vec3(pPos.x, 0.35f, pPos.z) - eye;

        const InteractTarget t = inter.findBestInteractTargetCoop(
            eye, fwd, map, false, -1, /*partnerDowned=*/true, pPos, false);
        EXPECT_EQ(t.type, InteractType::RevivePartner)
            << "Downed Partner Revive MUST strictly beat co-located LoreClue";
    }
}

// =============================================================================
// 5. Procedural Lore Sounds & Alpha-Cutout Texture Invariants
// =============================================================================

TEST(EnvironmentalLoreTest, LoreAudioSoundsSynthesizeValidBoundedDeterministicMono44100Pcm) {
    const std::array<SoundId, 2> loreSounds = {
        SoundId::LoreTapeStatic,
        SoundId::LoreDistantMorse
    };

    std::vector<std::vector<int16_t>> waves;
    for (SoundId id : loreSounds) {
        const char* fn = soundIdToFilename(id);
        ASSERT_NE(fn, nullptr);
        const std::string name(fn);
        EXPECT_FALSE(name.empty());
        ASSERT_GE(name.size(), 5u);
        EXPECT_EQ(name.substr(name.size() - 4u), ".wav");

        const PcmBuffer pcm1 = synthesizeSound(id);
        const PcmBuffer pcm2 = synthesizeSound(id);
        EXPECT_EQ(pcm1.sampleRate, 44100);
        EXPECT_EQ(pcm1.channels, 1);
        EXPECT_GT(pcm1.samples.size(), 44100u) << "Expected >1.0s atmospheric lore audio clip";
        EXPECT_EQ(pcm1.samples, pcm2.samples) << "Lore sound synthesis must be deterministic";

        const int peak = computePcmPeak(pcm1.samples);
        const double rms = computePcmRms(pcm1.samples);
        EXPECT_GT(peak, 2000);
        EXPECT_LE(peak, 32767);
        EXPECT_TRUE(std::isfinite(rms));
        EXPECT_GT(rms, 100.0);

        waves.push_back(pcm1.samples);
    }

    EXPECT_NE(waves[0], waves[1]);
}

TEST(EnvironmentalLoreTest, AlphaCutoutFlagAndPixelAlphaInvariantsMatchAll12LoreTextures) {
    const std::array<TextureId, 8> expectedCutouts = {
        TextureId::GraffitiDontAnswer,
        TextureId::GraffitiTallyMarks,
        TextureId::GraffitiNotHisVoice,
        TextureId::GraffitiNoExit,
        TextureId::GraffitiTwoSignatures,
        TextureId::GraffitiCountSteps,
        TextureId::LoreLockerScratch,
        TextureId::LoreOilRustStain
    };

    const std::array<TextureId, 4> expectedOpaqueLore = {
        TextureId::LoreBrokenTerminal,
        TextureId::LoreCassetteTape,
        TextureId::LoreIdBadge,
        TextureId::LoreCrackedVisor
    };

    for (TextureId id : expectedCutouts) {
        SCOPED_TRACE(textureIdName(id));
        EXPECT_TRUE(textureUsesAlphaCutout(id));
        const TextureData tex = generateTexture(id);
        ASSERT_TRUE(tex.valid());

        const std::size_t pxCount = static_cast<std::size_t>(tex.width * tex.height);
        std::size_t alphaZero = 0;
        std::size_t alphaFull = 0;
        for (std::size_t p = 0; p < pxCount; ++p) {
            const uint8_t a = tex.rgba[p * 4 + 3];
            EXPECT_TRUE(a == 0u || a == 255u);
            if (a == 0u) ++alphaZero;
            if (a == 255u) ++alphaFull;
        }
        EXPECT_GT(alphaZero, pxCount / 5u) << "Cutout decal should have substantial transparent background";
        EXPECT_GT(alphaFull, pxCount / 40u) << "Cutout decal should have visible opaque painted detail";
    }

    for (TextureId id : expectedOpaqueLore) {
        SCOPED_TRACE(textureIdName(id));
        EXPECT_FALSE(textureUsesAlphaCutout(id));
        const TextureData tex = generateTexture(id);
        ASSERT_TRUE(tex.valid());
        const std::size_t pxCount = static_cast<std::size_t>(tex.width * tex.height);
        for (std::size_t p = 0; p < pxCount; ++p) {
            EXPECT_EQ(tex.rgba[p * 4 + 3], 255u);
        }
    }
}

TEST(EnvironmentalLoreTest, CalmCorridorTriggersFaint3dAmbientMorseWithZeroNoiseBus) {
    GameSettings settings{};
    settings.sanitize();

    GameSession sp;
    sp.startNewRun(7777ULL, Difficulty::Medium);
    neutralizeMonstersForStealthTest(sp);
    (void)sp.consumeSoundEvents();

    PlayerInput idle{};
    bool sawAmbientMorse = false;
    // Ambient lore timer starts in [75, 120] seconds; simulate up to 130s in 0.1s calm steps.
    for (int i = 0; i < 1300; ++i) {
        sp.update(0.1f, idle, settings);
        ASSERT_TRUE(sp.noiseBus().empty()) << "Calm ambient lore audio must never emit NoiseBus";
        for (const auto& ev : sp.consumeSoundEvents()) {
            if (ev.id == SoundId::LoreDistantMorse) {
                EXPECT_TRUE(ev.is3D);
                EXPECT_LE(ev.gain, 0.35f);
                sawAmbientMorse = true;
            }
        }
        if (sawAmbientMorse) {
            break;
        }
    }
    EXPECT_TRUE(sawAmbientMorse) << "Expected faint 3D LoreDistantMorse Easter egg during calm corridor exploration";
}

} // namespace
} // namespace horror

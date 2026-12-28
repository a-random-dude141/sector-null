#include <gtest/gtest.h>

#include "core/Math.hpp"
#include "core/Types.hpp"
#include "world/BunkerMap.hpp"
#include "world/MazeGenerator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <set>
#include <unordered_set>
#include <utility>
#include <vector>

namespace horror {
namespace {

constexpr int kDirX[4] = {0, 1, 0, -1};
constexpr int kDirZ[4] = {-1, 0, 1, 0};

std::size_t cellIdx(int gx, int gz, int width) noexcept {
    return static_cast<std::size_t>(gz * width + gx);
}

bool isVaultCell(const BunkerMap& map, int gx, int gz) noexcept {
    const RoomInfo* room = map.findRoomAt(gx, gz);
    return room != nullptr && room->isVault;
}

bool isVaultDoorCell(const BunkerMap& map, int gx, int gz) noexcept {
    const int doorId = map.findDoorAt(gx, gz);
    if (doorId < 0) {
        return false;
    }
    const DoorData* door = map.getDoor(doorId);
    return door != nullptr && door->isVaultDoor;
}

std::vector<int> bfsFrom(const BunkerMap& map, GridCoord start, bool allowVault) {
    std::vector<int> dist(static_cast<std::size_t>(map.width * map.height), -1);
    if (!map.isWalkable(start)) {
        return dist;
    }
    if (!allowVault && (isVaultCell(map, start.x, start.z) || isVaultDoorCell(map, start.x, start.z))) {
        return dist;
    }

    std::queue<GridCoord> q;
    dist[cellIdx(start.x, start.z, map.width)] = 0;
    q.push(start);
    while (!q.empty()) {
        const GridCoord cur = q.front();
        q.pop();
        const int curDist = dist[cellIdx(cur.x, cur.z, map.width)];
        for (int d = 0; d < 4; ++d) {
            const int nx = cur.x + kDirX[d];
            const int nz = cur.z + kDirZ[d];
            if (!map.isWalkable(nx, nz)) {
                continue;
            }
            if (!allowVault && (isVaultCell(map, nx, nz) || isVaultDoorCell(map, nx, nz))) {
                continue;
            }
            const std::size_t idx = cellIdx(nx, nz, map.width);
            if (dist[idx] < 0) {
                dist[idx] = curDist + 1;
                q.push(GridCoord{nx, nz});
            }
        }
    }
    return dist;
}

int computeMacroCycleCount(const BunkerMap& map, const std::vector<int>& bfsDist) {
    const int numRooms = static_cast<int>(map.rooms.size());
    std::vector<int> nodeOfCell(static_cast<std::size_t>(map.width * map.height), -1);

    int nextNode = numRooms;
    std::vector<bool> roomPresent(static_cast<std::size_t>(numRooms), false);

    for (int gz = 0; gz < map.height; ++gz) {
        for (int gx = 0; gx < map.width; ++gx) {
            const std::size_t idx = cellIdx(gx, gz, map.width);
            if (!map.isWalkable(gx, gz) || bfsDist[idx] < 0) {
                continue;
            }
            const RoomInfo* room = map.findRoomAt(gx, gz);
            if (room != nullptr) {
                nodeOfCell[idx] = room->id;
                roomPresent[static_cast<std::size_t>(room->id)] = true;
            } else {
                nodeOfCell[idx] = nextNode++;
            }
        }
    }

    int vertices = 0;
    for (bool p : roomPresent) {
        if (p) {
            ++vertices;
        }
    }
    vertices += (nextNode - numRooms);

    std::set<std::pair<int, int>> edges;
    for (int gz = 0; gz < map.height; ++gz) {
        for (int gx = 0; gx < map.width; ++gx) {
            const int u = nodeOfCell[cellIdx(gx, gz, map.width)];
            if (u < 0) {
                continue;
            }
            const std::array<GridCoord, 2> fwd = {{{gx + 1, gz}, {gx, gz + 1}}};
            for (const GridCoord nb : fwd) {
                if (!map.inBounds(nb)) {
                    continue;
                }
                const int v = nodeOfCell[cellIdx(nb.x, nb.z, map.width)];
                if (v >= 0 && v != u) {
                    edges.insert(u < v ? std::make_pair(u, v) : std::make_pair(v, u));
                }
            }
        }
    }

    if (vertices <= 0) {
        return 0;
    }
    return static_cast<int>(edges.size()) - vertices + 1;
}

void expectVec3Eq(const glm::vec3& a, const glm::vec3& b) {
    EXPECT_FLOAT_EQ(a.x, b.x);
    EXPECT_FLOAT_EQ(a.y, b.y);
    EXPECT_FLOAT_EQ(a.z, b.z);
}

void expectCoopMapsIdentical(const BunkerMap& a, const BunkerMap& b) {
    EXPECT_EQ(a.seed, b.seed);
    EXPECT_EQ(a.difficulty, b.difficulty);
    EXPECT_EQ(a.isCoop, b.isCoop);
    EXPECT_EQ(a.width, b.width);
    EXPECT_EQ(a.height, b.height);
    EXPECT_EQ(a.cells, b.cells);
    EXPECT_EQ(a.sectors, b.sectors);
    EXPECT_EQ(a.doorIdGrid, b.doorIdGrid);
    EXPECT_EQ(a.spawnCell, b.spawnCell);
    expectVec3Eq(a.spawnPos, b.spawnPos);
    EXPECT_EQ(a.coopSpawnCell2, b.coopSpawnCell2);
    expectVec3Eq(a.coopSpawnPos2, b.coopSpawnPos2);
    EXPECT_EQ(a.exitCell, b.exitCell);
    expectVec3Eq(a.exitPos, b.exitPos);
    expectVec3Eq(a.exitFacingDir, b.exitFacingDir);
    EXPECT_EQ(a.patrolWaypoints, b.patrolWaypoints);

    ASSERT_EQ(a.rooms.size(), b.rooms.size());
    for (std::size_t i = 0; i < a.rooms.size(); ++i) {
        EXPECT_EQ(a.rooms[i].id, b.rooms[i].id);
        EXPECT_EQ(a.rooms[i].x, b.rooms[i].x);
        EXPECT_EQ(a.rooms[i].z, b.rooms[i].z);
        EXPECT_EQ(a.rooms[i].w, b.rooms[i].w);
        EXPECT_EQ(a.rooms[i].h, b.rooms[i].h);
        EXPECT_EQ(a.rooms[i].isExit, b.rooms[i].isExit);
        EXPECT_EQ(a.rooms[i].isVault, b.rooms[i].isVault);
    }

    ASSERT_EQ(a.doors.size(), b.doors.size());
    for (std::size_t i = 0; i < a.doors.size(); ++i) {
        EXPECT_EQ(a.doors[i].id, b.doors[i].id);
        EXPECT_EQ(a.doors[i].cell, b.doors[i].cell);
        EXPECT_EQ(a.doors[i].orientation, b.doors[i].orientation);
        EXPECT_EQ(a.doors[i].isVaultDoor, b.doors[i].isVaultDoor);
    }

    ASSERT_EQ(a.dualConsoles.size(), b.dualConsoles.size());
    for (std::size_t i = 0; i < a.dualConsoles.size(); ++i) {
        EXPECT_EQ(a.dualConsoles[i].id, b.dualConsoles[i].id);
        EXPECT_EQ(a.dualConsoles[i].isExit, b.dualConsoles[i].isExit);
        EXPECT_EQ(a.dualConsoles[i].vaultDoorId, b.dualConsoles[i].vaultDoorId);
        EXPECT_EQ(a.dualConsoles[i].cellA, b.dualConsoles[i].cellA);
        EXPECT_EQ(a.dualConsoles[i].cellB, b.dualConsoles[i].cellB);
        expectVec3Eq(a.dualConsoles[i].posA, b.dualConsoles[i].posA);
        expectVec3Eq(a.dualConsoles[i].posB, b.dualConsoles[i].posB);
    }

    ASSERT_EQ(a.itemSpawns.size(), b.itemSpawns.size());
    for (std::size_t i = 0; i < a.itemSpawns.size(); ++i) {
        EXPECT_EQ(a.itemSpawns[i].type, b.itemSpawns[i].type);
        EXPECT_EQ(a.itemSpawns[i].cell, b.itemSpawns[i].cell);
    }

    ASSERT_EQ(a.monsterSpawnCells.size(), b.monsterSpawnCells.size());
    for (std::size_t i = 0; i < a.monsterSpawnCells.size(); ++i) {
        EXPECT_EQ(a.monsterSpawnCells[i].type, b.monsterSpawnCells[i].type);
        EXPECT_EQ(a.monsterSpawnCells[i].cell, b.monsterSpawnCells[i].cell);
        EXPECT_EQ(a.monsterSpawnCells[i].escalationWave, b.monsterSpawnCells[i].escalationWave);
    }
}

void verifyCoopMapInvariants(uint64_t seed, Difficulty difficulty) {
    SCOPED_TRACE(::testing::Message()
                 << "seed=" << seed << " coop_difficulty=" << difficultyName(difficulty));

    const DifficultyConfig cfg = getCoopDifficultyConfig(difficulty);
    const BunkerMap map = MazeGenerator::generateCoop(seed, difficulty);

    // 1. Dimensions, Co-op metadata, and solid outer perimeter walls.
    EXPECT_TRUE(map.isCoop);
    EXPECT_EQ(map.seed, seed);
    EXPECT_EQ(map.difficulty, difficulty);
    ASSERT_EQ(map.width, cfg.gridWidth);
    ASSERT_EQ(map.height, cfg.gridHeight);
    ASSERT_EQ(map.cells.size(), static_cast<std::size_t>(cfg.gridWidth * cfg.gridHeight));
    ASSERT_EQ(map.sectors.size(), static_cast<std::size_t>(cfg.gridWidth * cfg.gridHeight));
    ASSERT_EQ(map.doorIdGrid.size(), static_cast<std::size_t>(cfg.gridWidth * cfg.gridHeight));

    for (int gx = 0; gx < map.width; ++gx) {
        EXPECT_TRUE(map.isWall(gx, 0));
        EXPECT_TRUE(map.isWall(gx, map.height - 1));
    }
    for (int gz = 0; gz < map.height; ++gz) {
        EXPECT_TRUE(map.isWall(0, gz));
        EXPECT_TRUE(map.isWall(map.width - 1, gz));
    }

    // 2. Two separated spawns in distinct sectors, >= 45% map diagonal apart, outside Exit & Vaults.
    ASSERT_TRUE(map.inBounds(map.spawnCell));
    ASSERT_TRUE(map.isWalkable(map.spawnCell));
    ASSERT_TRUE(map.inBounds(map.coopSpawnCell2));
    ASSERT_TRUE(map.isWalkable(map.coopSpawnCell2));
    EXPECT_NE(map.spawnCell, map.coopSpawnCell2);
    EXPECT_NE(map.spawnCell, map.exitCell);
    EXPECT_NE(map.coopSpawnCell2, map.exitCell);
    EXPECT_FALSE(isVaultCell(map, map.spawnCell.x, map.spawnCell.z));
    EXPECT_FALSE(isVaultCell(map, map.coopSpawnCell2.x, map.coopSpawnCell2.z));

    const RoomInfo* roomP0 = map.findRoomAt(map.spawnCell.x, map.spawnCell.z);
    const RoomInfo* roomP1 = map.findRoomAt(map.coopSpawnCell2.x, map.coopSpawnCell2.z);
    if (roomP0 != nullptr) {
        EXPECT_FALSE(roomP0->isExit);
    }
    if (roomP1 != nullptr) {
        EXPECT_FALSE(roomP1->isExit);
    }

    EXPECT_NE(map.getSector(map.spawnCell), map.getSector(map.coopSpawnCell2))
        << "Co-op players must spawn in different sectors";

    const float mapDiagonal = std::hypot(map.worldWidth(), map.worldDepth());
    const float spawnSeparation = distXZ(map.spawnPos, map.coopSpawnPos2);
    EXPECT_GE(spawnSeparation, 0.45f * mapDiagonal - 0.05f)
        << "Spawn separation " << spawnSeparation << "m < 45% of diagonal " << mapDiagonal << "m";

    // Exit cell validity
    ASSERT_TRUE(map.inBounds(map.exitCell));
    EXPECT_EQ(map.cellAt(map.exitCell), CellType::ExitAirlock);
    int exitRoomCount = 0;
    int vaultRoomCount = 0;
    for (const auto& r : map.rooms) {
        if (r.isExit) ++exitRoomCount;
        if (r.isVault) ++vaultRoomCount;
    }
    EXPECT_EQ(exitRoomCount, 1);
    EXPECT_EQ(vaultRoomCount, cfg.supplyVaultCount);

    // 3. Non-vault BFS from BOTH spawns and full BFS (allowing vault doors).
    const std::vector<int> bfs1 = bfsFrom(map, map.spawnCell, /*allowVault=*/false);
    const std::vector<int> bfs2 = bfsFrom(map, map.coopSpawnCell2, /*allowVault=*/false);
    const std::vector<int> bfsFull = bfsFrom(map, map.spawnCell, /*allowVault=*/true);

    EXPECT_GE(bfs1[cellIdx(map.coopSpawnCell2.x, map.coopSpawnCell2.z, map.width)], 0)
        << "Player 2 spawn unreachable from Player 1 without passing a vault";
    EXPECT_GE(bfs1[cellIdx(map.exitCell.x, map.exitCell.z, map.width)], 0);
    EXPECT_GE(bfs2[cellIdx(map.exitCell.x, map.exitCell.z, map.width)], 0);

    // 4. Supply Vault structural integrity: single sealed vault door, never core-blocking, bonus loot inside.
    int vaultDoorCount = 0;
    for (std::size_t i = 0; i < map.doors.size(); ++i) {
        const auto& d = map.doors[i];
        EXPECT_EQ(d.id, static_cast<int>(i));
        EXPECT_EQ(map.cellAt(d.cell), CellType::Doorway);
        EXPECT_EQ(map.findDoorAt(d.cell), d.id);
        if (d.isVaultDoor) {
            ++vaultDoorCount;
        }
        if (d.orientation == DoorOrientation::NorthSouth) {
            EXPECT_TRUE(map.isWalkable(d.cell.x, d.cell.z - 1));
            EXPECT_TRUE(map.isWalkable(d.cell.x, d.cell.z + 1));
            EXPECT_TRUE(map.isWall(d.cell.x - 1, d.cell.z));
            EXPECT_TRUE(map.isWall(d.cell.x + 1, d.cell.z));
        } else {
            EXPECT_TRUE(map.isWalkable(d.cell.x - 1, d.cell.z));
            EXPECT_TRUE(map.isWalkable(d.cell.x + 1, d.cell.z));
            EXPECT_TRUE(map.isWall(d.cell.x, d.cell.z - 1));
            EXPECT_TRUE(map.isWall(d.cell.x, d.cell.z + 1));
        }
    }
    EXPECT_EQ(vaultDoorCount, cfg.supplyVaultCount);

    for (const auto& r : map.rooms) {
        if (!r.isVault) {
            continue;
        }
        // Count all boundary openings leading out of this vault room.
        std::set<GridCoord> exitOpenings;
        for (int gz = r.z; gz < r.z + r.h; ++gz) {
            for (int gx = r.x; gx < r.x + r.w; ++gx) {
                // Vault interior must NOT be reachable without passing a vault door.
                EXPECT_LT(bfs1[cellIdx(gx, gz, map.width)], 0)
                    << "Sealed Supply Vault leaked into non-vault BFS at (" << gx << "," << gz << ")";
                EXPECT_GE(bfsFull[cellIdx(gx, gz, map.width)], 0)
                    << "Supply Vault unreachable even when vault door is unlocked";

                for (int d = 0; d < 4; ++d) {
                    const int nx = gx + kDirX[d];
                    const int nz = gz + kDirZ[d];
                    if (!r.contains(nx, nz) && map.isWalkable(nx, nz)) {
                        exitOpenings.insert(GridCoord{nx, nz});
                    }
                }
            }
        }
        ASSERT_EQ(exitOpenings.size(), 1u) << "Supply Vault must have exactly 1 sealed entrance door";
        const GridCoord entryCell = *exitOpenings.begin();
        EXPECT_TRUE(isVaultDoorCell(map, entryCell.x, entryCell.z));

        // Verify vault contains bonus Batteries & GlowstickPacks and ZERO Energy Cores.
        int vaultCores = 0;
        int vaultBatteries = 0;
        int vaultGlowPacks = 0;
        for (const auto& it : map.itemSpawns) {
            if (r.contains(it.cell.x, it.cell.z)) {
                if (it.type == ItemType::EnergyCore) ++vaultCores;
                if (it.type == ItemType::Battery) ++vaultBatteries;
                if (it.type == ItemType::GlowstickPack) ++vaultGlowPacks;
            }
        }
        EXPECT_EQ(vaultCores, 0) << "Energy Core must NEVER be locked inside a Supply Vault";
        EXPECT_GE(vaultBatteries, 2);
        EXPECT_GE(vaultGlowPacks, 2);
    }

    // 5. Dual Consoles: Index 0 = Exit, Indices 1..N = Supply Vaults, all reachable from both spawns.
    ASSERT_EQ(static_cast<int>(map.dualConsoles.size()), 1 + cfg.supplyVaultCount);
    std::set<int> linkedVaultDoors;
    for (std::size_t i = 0; i < map.dualConsoles.size(); ++i) {
        const auto& dc = map.dualConsoles[i];
        EXPECT_EQ(dc.id, static_cast<int>(i));
        EXPECT_EQ(map.getDualConsole(dc.id), &map.dualConsoles[i]);
        ASSERT_TRUE(map.inBounds(dc.cellA));
        ASSERT_TRUE(map.inBounds(dc.cellB));
        EXPECT_TRUE(map.isWalkable(dc.cellA));
        EXPECT_TRUE(map.isWalkable(dc.cellB));
        EXPECT_FALSE(isVaultCell(map, dc.cellA.x, dc.cellA.z));
        EXPECT_FALSE(isVaultCell(map, dc.cellB.x, dc.cellB.z));
        EXPECT_GE(distXZ(dc.posA, dc.posB), 1.5f);
        EXPECT_GE(bfs1[cellIdx(dc.cellA.x, dc.cellA.z, map.width)], 0);
        EXPECT_GE(bfs1[cellIdx(dc.cellB.x, dc.cellB.z, map.width)], 0);
        EXPECT_GE(bfs2[cellIdx(dc.cellA.x, dc.cellA.z, map.width)], 0);
        EXPECT_GE(bfs2[cellIdx(dc.cellB.x, dc.cellB.z, map.width)], 0);

        if (i == 0u) {
            EXPECT_TRUE(dc.isExit);
            EXPECT_EQ(dc.vaultDoorId, -1);
            EXPECT_LE(distXZ(dc.posA, map.exitPos), 6.0f);
            EXPECT_LE(distXZ(dc.posB, map.exitPos), 6.0f);
        } else {
            EXPECT_FALSE(dc.isExit);
            const DoorData* vd = map.getDoor(dc.vaultDoorId);
            ASSERT_NE(vd, nullptr);
            EXPECT_TRUE(vd->isVaultDoor);
            EXPECT_TRUE(linkedVaultDoors.insert(dc.vaultDoorId).second);
            EXPECT_LE(distXZ(dc.posA, vd->worldPos), 6.0f);
            EXPECT_LE(distXZ(dc.posB, vd->worldPos), 6.0f);
        }
    }

    // 6. Energy Cores (6/7/8) & items: all cores reachable WITHOUT vaults from BOTH spawns, across all 4 sectors.
    int coreCount = 0;
    int nonVaultBatteries = 0;
    int nonVaultGlowPacks = 0;
    std::set<int> coreSectors;
    std::unordered_set<GridCoord> itemCells;

    for (const auto& it : map.itemSpawns) {
        ASSERT_TRUE(map.inBounds(it.cell));
        EXPECT_TRUE(map.isWalkable(it.cell));
        EXPECT_NE(it.cell, map.spawnCell);
        EXPECT_NE(it.cell, map.coopSpawnCell2);
        EXPECT_NE(it.cell, map.exitCell);
        EXPECT_TRUE(itemCells.insert(it.cell).second);

        const bool inVault = isVaultCell(map, it.cell.x, it.cell.z);
        if (!inVault) {
            EXPECT_GE(bfs1[cellIdx(it.cell.x, it.cell.z, map.width)], 0);
            EXPECT_GE(bfs2[cellIdx(it.cell.x, it.cell.z, map.width)], 0);
        } else {
            EXPECT_GE(bfsFull[cellIdx(it.cell.x, it.cell.z, map.width)], 0);
        }

        if (it.type == ItemType::EnergyCore) {
            EXPECT_FALSE(inVault);
            ++coreCount;
            coreSectors.insert(it.sector);
        } else if (it.type == ItemType::Battery && !inVault) {
            ++nonVaultBatteries;
        } else if (it.type == ItemType::GlowstickPack && !inVault) {
            ++nonVaultGlowPacks;
        }
    }

    EXPECT_EQ(coreCount, cfg.coreCount);
    EXPECT_EQ(coreSectors.size(), 4u) << "Co-op Energy Cores should span all 4 sectors";
    EXPECT_GE(nonVaultBatteries, cfg.batterySpawns);
    EXPECT_GE(nonVaultGlowPacks, cfg.glowstickPackSpawns);

    // 7. Lockers outside vaults & reachable from both spawns.
    EXPECT_GE(static_cast<int>(map.lockers.size()), cfg.lockerCount);
    for (std::size_t i = 0; i < map.lockers.size(); ++i) {
        const auto& l = map.lockers[i];
        EXPECT_EQ(l.id, static_cast<int>(i));
        EXPECT_FALSE(isVaultCell(map, l.cell.x, l.cell.z));
        EXPECT_GE(bfs1[cellIdx(l.cell.x, l.cell.z, map.width)], 0);
        EXPECT_GE(bfs2[cellIdx(l.cell.x, l.cell.z, map.width)], 0);
    }

    // 8. Monsters: Sentinel + Listener + Mimic UNIT-09 in Wave 0, ALL >= 18m from BOTH spawns.
    ASSERT_EQ(static_cast<int>(map.monsterSpawnCells.size()), cfg.maxMonsterCount);
    bool hasWave0Sentinel = false;
    bool hasWave0Listener = false;
    bool hasWave0Mimic = false;
    int wave0Count = 0;

    for (const auto& ms : map.monsterSpawnCells) {
        ASSERT_TRUE(map.inBounds(ms.cell));
        EXPECT_TRUE(map.isWalkable(ms.cell));
        EXPECT_FALSE(isVaultCell(map, ms.cell.x, ms.cell.z));
        EXPECT_GE(bfs1[cellIdx(ms.cell.x, ms.cell.z, map.width)], 0);
        EXPECT_GE(bfs2[cellIdx(ms.cell.x, ms.cell.z, map.width)], 0);

        const float dP0 = distXZ(ms.pos, map.spawnPos);
        const float dP1 = distXZ(ms.pos, map.coopSpawnPos2);
        EXPECT_GE(dP0, 18.0f) << "Monster spawn too close to P0 spawn: " << dP0 << "m";
        EXPECT_GE(dP1, 18.0f) << "Monster spawn too close to P1 spawn: " << dP1 << "m";

        if (ms.escalationWave == 0) {
            ++wave0Count;
            if (ms.type == MonsterType::Sentinel) hasWave0Sentinel = true;
            if (ms.type == MonsterType::Listener) hasWave0Listener = true;
            if (ms.type == MonsterType::Mimic) hasWave0Mimic = true;
        }
    }
    EXPECT_EQ(wave0Count, cfg.initialMonsterCount);
    EXPECT_TRUE(hasWave0Sentinel);
    EXPECT_TRUE(hasWave0Listener);
    EXPECT_TRUE(hasWave0Mimic) << "Co-op map must spawn Mimic UNIT-09 in Wave 0";

    // 9. Braiding / escape loops check across Mega-Maze.
    const int macroCycles = computeMacroCycleCount(map, bfs1);
    EXPECT_GE(macroCycles, 4) << "Mega-Maze must have rich braided escape loops";
}

TEST(CoopMazeGeneratorTest, DifficultyConfigsMatchPlanAndSingleplayerUnchanged) {
    // Co-op configs
    const DifficultyConfig cSmall = getCoopDifficultyConfig(Difficulty::Small);
    EXPECT_EQ(cSmall.gridWidth, 35);
    EXPECT_EQ(cSmall.gridHeight, 35);
    EXPECT_EQ(cSmall.coreCount, 6);
    EXPECT_EQ(cSmall.initialMonsterCount, 3);
    EXPECT_EQ(cSmall.maxMonsterCount, 4);
    EXPECT_EQ(cSmall.supplyVaultCount, 1);
    EXPECT_TRUE(cSmall.hasMimic);

    const DifficultyConfig cMed = getCoopDifficultyConfig(Difficulty::Medium);
    EXPECT_EQ(cMed.gridWidth, 45);
    EXPECT_EQ(cMed.gridHeight, 45);
    EXPECT_EQ(cMed.coreCount, 7);
    EXPECT_EQ(cMed.initialMonsterCount, 4);
    EXPECT_EQ(cMed.maxMonsterCount, 5);
    EXPECT_EQ(cMed.supplyVaultCount, 2);
    EXPECT_TRUE(cMed.hasMimic);

    const DifficultyConfig cLarge = getCoopDifficultyConfig(Difficulty::Large);
    EXPECT_EQ(cLarge.gridWidth, 55);
    EXPECT_EQ(cLarge.gridHeight, 55);
    EXPECT_EQ(cLarge.coreCount, 8);
    EXPECT_EQ(cLarge.initialMonsterCount, 5);
    EXPECT_EQ(cLarge.maxMonsterCount, 7);
    EXPECT_EQ(cLarge.supplyVaultCount, 2);
    EXPECT_TRUE(cLarge.hasMimic);

    // Singleplayer configs bit-exact unchanged
    const DifficultyConfig spSmall = getDifficultyConfig(Difficulty::Small);
    EXPECT_EQ(spSmall.gridWidth, 19);
    EXPECT_EQ(spSmall.gridHeight, 19);
    EXPECT_EQ(spSmall.coreCount, 3);
    EXPECT_EQ(spSmall.supplyVaultCount, 0);
    EXPECT_FALSE(spSmall.hasMimic);

    const DifficultyConfig spMed = getDifficultyConfig(Difficulty::Medium);
    EXPECT_EQ(spMed.gridWidth, 25);
    EXPECT_EQ(spMed.gridHeight, 25);
    EXPECT_EQ(spMed.coreCount, 4);
    EXPECT_EQ(spMed.supplyVaultCount, 0);
    EXPECT_FALSE(spMed.hasMimic);

    const DifficultyConfig spLarge = getDifficultyConfig(Difficulty::Large);
    EXPECT_EQ(spLarge.gridWidth, 31);
    EXPECT_EQ(spLarge.gridHeight, 31);
    EXPECT_EQ(spLarge.coreCount, 5);
    EXPECT_EQ(spLarge.supplyVaultCount, 0);
    EXPECT_FALSE(spLarge.hasMimic);
}

TEST(CoopMazeGeneratorTest, DeterministicForSameSeedAndRandomizesSeparatedSpawnsAcrossSeeds) {
    const std::array<uint64_t, 4> seeds = {42ULL, 1337ULL, 987654ULL, 0xC00B12345678ULL};
    const std::array<Difficulty, 3> diffs = {Difficulty::Small, Difficulty::Medium, Difficulty::Large};

    for (Difficulty diff : diffs) {
        for (uint64_t seed : seeds) {
            const BunkerMap first = MazeGenerator::generateCoop(seed, diff);
            const BunkerMap second = MazeGenerator::generateCoop(seed, diff);
            expectCoopMapsIdentical(first, second);
        }
    }

    // Verify different seeds vary both layouts and separated spawn cells.
    std::set<GridCoord> uniqueSpawn1;
    std::set<GridCoord> uniqueSpawn2;
    for (uint64_t i = 0; i < 8; ++i) {
        const BunkerMap m = MazeGenerator::generateCoop(5000ULL + i * 7919ULL, Difficulty::Small);
        uniqueSpawn1.insert(m.spawnCell);
        uniqueSpawn2.insert(m.coopSpawnCell2);
    }
    EXPECT_GE(uniqueSpawn1.size(), 4u) << "Co-op P0 spawn should vary randomly across seeds";
    EXPECT_GE(uniqueSpawn2.size(), 4u) << "Co-op P1 spawn should vary randomly across seeds";
}

TEST(CoopMazeGeneratorTest, Small35x35InvariantsAcross10Seeds) {
    for (uint64_t i = 0; i < 10; ++i) {
        verifyCoopMapInvariants(11000ULL + i * 7919ULL, Difficulty::Small);
    }
}

TEST(CoopMazeGeneratorTest, Medium45x45InvariantsAcross10Seeds) {
    for (uint64_t i = 0; i < 10; ++i) {
        verifyCoopMapInvariants(22000ULL + i * 104729ULL, Difficulty::Medium);
    }
}

TEST(CoopMazeGeneratorTest, Large55x55InvariantsAcross8Seeds) {
    for (uint64_t i = 0; i < 8; ++i) {
        verifyCoopMapInvariants(33000ULL + i * 15485863ULL, Difficulty::Large);
    }
}

TEST(CoopMazeGeneratorTest, SingleplayerGenerationRemainsCompletelyUnchanged) {
    const std::array<Difficulty, 3> diffs = {Difficulty::Small, Difficulty::Medium, Difficulty::Large};
    for (Difficulty diff : diffs) {
        const DifficultyConfig spCfg = getDifficultyConfig(diff);
        const BunkerMap spA = MazeGenerator::generate(1337ULL, diff);
        const BunkerMap spB = MazeGenerator::generate(1337ULL, diff);

        EXPECT_FALSE(spA.isCoop);
        EXPECT_EQ(spA.width, spCfg.gridWidth);
        EXPECT_EQ(spA.height, spCfg.gridHeight);
        EXPECT_TRUE(spA.dualConsoles.empty());
        EXPECT_EQ(spA.cells, spB.cells);
        EXPECT_EQ(spA.spawnCell, spB.spawnCell);
        EXPECT_EQ(spA.exitCell, spB.exitCell);

        for (const auto& r : spA.rooms) {
            EXPECT_FALSE(r.isVault);
        }
        for (const auto& d : spA.doors) {
            EXPECT_FALSE(d.isVaultDoor);
        }
        for (const auto& ms : spA.monsterSpawnCells) {
            EXPECT_NE(ms.type, MonsterType::Mimic);
        }
    }
}

} // namespace
} // namespace horror

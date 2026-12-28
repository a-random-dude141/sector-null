#include <gtest/gtest.h>

#include "core/Math.hpp"
#include "core/Types.hpp"
#include "world/BunkerMap.hpp"
#include "world/MazeGenerator.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <set>
#include <unordered_set>
#include <vector>

namespace horror {
namespace {

constexpr int kDirX[4] = {0, 1, 0, -1};
constexpr int kDirZ[4] = {-1, 0, 1, 0};

std::size_t cellIdx(int gx, int gz, int width) noexcept {
    return static_cast<std::size_t>(gz * width + gx);
}

std::vector<int> bfsFrom(const BunkerMap& map, GridCoord start) {
    std::vector<int> dist(static_cast<std::size_t>(map.width * map.height), -1);
    if (!map.isWalkable(start)) {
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
            const std::size_t idx = cellIdx(nx, nz, map.width);
            if (dist[idx] < 0) {
                dist[idx] = curDist + 1;
                q.push(GridCoord{nx, nz});
            }
        }
    }
    return dist;
}

void expectVec3Eq(const glm::vec3& a, const glm::vec3& b) {
    EXPECT_FLOAT_EQ(a.x, b.x);
    EXPECT_FLOAT_EQ(a.y, b.y);
    EXPECT_FLOAT_EQ(a.z, b.z);
}

void expectMapsIdentical(const BunkerMap& a, const BunkerMap& b) {
    EXPECT_EQ(a.seed, b.seed);
    EXPECT_EQ(a.difficulty, b.difficulty);
    EXPECT_EQ(a.width, b.width);
    EXPECT_EQ(a.height, b.height);
    EXPECT_EQ(a.cells, b.cells);
    EXPECT_EQ(a.sectors, b.sectors);
    EXPECT_EQ(a.doorIdGrid, b.doorIdGrid);
    EXPECT_EQ(a.spawnCell, b.spawnCell);
    expectVec3Eq(a.spawnPos, b.spawnPos);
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
        EXPECT_EQ(a.rooms[i].sector, b.rooms[i].sector);
        EXPECT_EQ(a.rooms[i].isSpawn, b.rooms[i].isSpawn);
        EXPECT_EQ(a.rooms[i].isExit, b.rooms[i].isExit);
    }

    ASSERT_EQ(a.doors.size(), b.doors.size());
    for (std::size_t i = 0; i < a.doors.size(); ++i) {
        EXPECT_EQ(a.doors[i].id, b.doors[i].id);
        EXPECT_EQ(a.doors[i].cell, b.doors[i].cell);
        EXPECT_EQ(a.doors[i].orientation, b.doors[i].orientation);
        EXPECT_EQ(a.doors[i].initialState, b.doors[i].initialState);
        expectVec3Eq(a.doors[i].worldPos, b.doors[i].worldPos);
        EXPECT_EQ(a.doors[i].sector, b.doors[i].sector);
    }

    ASSERT_EQ(a.lockers.size(), b.lockers.size());
    for (std::size_t i = 0; i < a.lockers.size(); ++i) {
        EXPECT_EQ(a.lockers[i].id, b.lockers[i].id);
        EXPECT_EQ(a.lockers[i].cell, b.lockers[i].cell);
        expectVec3Eq(a.lockers[i].worldPos, b.lockers[i].worldPos);
        expectVec3Eq(a.lockers[i].facingDir, b.lockers[i].facingDir);
        expectVec3Eq(a.lockers[i].standPos, b.lockers[i].standPos);
        EXPECT_EQ(a.lockers[i].sector, b.lockers[i].sector);
    }

    ASSERT_EQ(a.itemSpawns.size(), b.itemSpawns.size());
    for (std::size_t i = 0; i < a.itemSpawns.size(); ++i) {
        EXPECT_EQ(a.itemSpawns[i].type, b.itemSpawns[i].type);
        EXPECT_EQ(a.itemSpawns[i].cell, b.itemSpawns[i].cell);
        expectVec3Eq(a.itemSpawns[i].pos, b.itemSpawns[i].pos);
        EXPECT_EQ(a.itemSpawns[i].sector, b.itemSpawns[i].sector);
    }

    ASSERT_EQ(a.ceilingLights.size(), b.ceilingLights.size());
    for (std::size_t i = 0; i < a.ceilingLights.size(); ++i) {
        expectVec3Eq(a.ceilingLights[i].pos, b.ceilingLights[i].pos);
        expectVec3Eq(a.ceilingLights[i].color, b.ceilingLights[i].color);
        EXPECT_FLOAT_EQ(a.ceilingLights[i].intensity, b.ceilingLights[i].intensity);
        EXPECT_EQ(a.ceilingLights[i].flickering, b.ceilingLights[i].flickering);
        EXPECT_FLOAT_EQ(a.ceilingLights[i].phase, b.ceilingLights[i].phase);
        EXPECT_EQ(a.ceilingLights[i].isEmergency, b.ceilingLights[i].isEmergency);
    }

    ASSERT_EQ(a.props.size(), b.props.size());
    for (std::size_t i = 0; i < a.props.size(); ++i) {
        EXPECT_EQ(a.props[i].type, b.props[i].type);
        expectVec3Eq(a.props[i].pos, b.props[i].pos);
        expectVec3Eq(a.props[i].normal, b.props[i].normal);
        EXPECT_FLOAT_EQ(a.props[i].yaw, b.props[i].yaw);
        expectVec3Eq(a.props[i].scale, b.props[i].scale);
        EXPECT_EQ(a.props[i].sector, b.props[i].sector);
    }

    ASSERT_EQ(a.monsterSpawnCells.size(), b.monsterSpawnCells.size());
    for (std::size_t i = 0; i < a.monsterSpawnCells.size(); ++i) {
        EXPECT_EQ(a.monsterSpawnCells[i].type, b.monsterSpawnCells[i].type);
        EXPECT_EQ(a.monsterSpawnCells[i].cell, b.monsterSpawnCells[i].cell);
        expectVec3Eq(a.monsterSpawnCells[i].pos, b.monsterSpawnCells[i].pos);
        EXPECT_EQ(a.monsterSpawnCells[i].escalationWave, b.monsterSpawnCells[i].escalationWave);
    }
}

// Collapses each multi-cell room into a single supernode so internal 2x2 room tiles
// don't artificially inflate cycle counts; returns the cyclomatic number (E - V + C)
// of the resulting macro bunker graph.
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
    // Reachable subgraph is 1 connected component by construction (filtered by bfsDist >= 0).
    return static_cast<int>(edges.size()) - vertices + 1;
}

void verifyMapInvariants(uint64_t seed, Difficulty difficulty) {
    SCOPED_TRACE(::testing::Message()
                 << "seed=" << seed << " difficulty=" << difficultyName(difficulty));

    const DifficultyConfig cfg = getDifficultyConfig(difficulty);
    const BunkerMap map = MazeGenerator::generate(seed, difficulty);

    // 1. Basic dimensions, metadata, and solid outer perimeter.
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

    // 2. Spawn & Exit validity and separation.
    ASSERT_TRUE(map.inBounds(map.spawnCell));
    ASSERT_TRUE(map.isWalkable(map.spawnCell));
    ASSERT_TRUE(map.inBounds(map.exitCell));
    EXPECT_EQ(map.cellAt(map.exitCell), CellType::ExitAirlock);
    EXPECT_NE(map.spawnCell, map.exitCell);

    int spawnRooms = 0;
    int exitRooms = 0;
    for (const auto& r : map.rooms) {
        if (r.isSpawn) ++spawnRooms;
        if (r.isExit) ++exitRooms;
    }
    EXPECT_EQ(spawnRooms, 1);
    EXPECT_EQ(exitRooms, 1);

    const std::vector<int> bfs = bfsFrom(map, map.spawnCell);
    const int exitBfs = bfs[cellIdx(map.exitCell.x, map.exitCell.z, map.width)];
    EXPECT_GE(exitBfs, cfg.gridWidth) << "Exit is too close to spawn in BFS steps";

    const float exitWorldDist = distXZ(map.spawnPos, map.exitPos);
    EXPECT_GE(exitWorldDist, static_cast<float>(cfg.gridWidth - 6) * TILE_SIZE)
        << "Exit is not placed far from spawn";

    // 3. 100% BFS reachability and count validation for items.
    int coreCount = 0;
    int batteryCount = 0;
    int glowstickPackCount = 0;
    std::unordered_set<GridCoord> itemCells;
    std::set<int> coreSectors;

    for (const auto& item : map.itemSpawns) {
        ASSERT_TRUE(map.inBounds(item.cell));
        EXPECT_TRUE(map.isWalkable(item.cell));
        EXPECT_GE(bfs[cellIdx(item.cell.x, item.cell.z, map.width)], 0)
            << "Item unreachable at (" << item.cell.x << "," << item.cell.z << ")";
        EXPECT_NE(item.cell, map.spawnCell);
        EXPECT_NE(item.cell, map.exitCell);
        EXPECT_TRUE(itemCells.insert(item.cell).second)
            << "Duplicate item spawn at (" << item.cell.x << "," << item.cell.z << ")";
        EXPECT_EQ(item.sector, static_cast<int>(map.getSector(item.cell)));

        switch (item.type) {
            case ItemType::EnergyCore:
                ++coreCount;
                coreSectors.insert(item.sector);
                break;
            case ItemType::Battery:
                ++batteryCount;
                break;
            case ItemType::GlowstickPack:
                ++glowstickPackCount;
                break;
            case ItemType::NoiseDecoy:
            case ItemType::Flashbang:
                break;
        }
    }

    EXPECT_EQ(coreCount, cfg.coreCount);
    EXPECT_EQ(batteryCount, cfg.batterySpawns);
    EXPECT_EQ(glowstickPackCount, cfg.glowstickPackSpawns);

    // Energy Cores must be distributed across multiple sectors (3+ distinct sectors).
    EXPECT_GE(static_cast<int>(coreSectors.size()), std::min(cfg.coreCount, 3))
        << "Energy cores should be spread across multiple sectors";

    // 4. Lockers: minimum count, reachability, valid backing wall.
    EXPECT_GE(static_cast<int>(map.lockers.size()), cfg.lockerCount);
    for (std::size_t i = 0; i < map.lockers.size(); ++i) {
        const auto& l = map.lockers[i];
        EXPECT_EQ(l.id, static_cast<int>(i));
        ASSERT_TRUE(map.inBounds(l.cell));
        EXPECT_TRUE(map.isWalkable(l.cell));
        EXPECT_GE(bfs[cellIdx(l.cell.x, l.cell.z, map.width)], 0)
            << "Locker unreachable at (" << l.cell.x << "," << l.cell.z << ")";

        const GridCoord standCell = worldToTile(l.standPos);
        EXPECT_TRUE(map.isWalkable(standCell));
        EXPECT_GE(bfs[cellIdx(standCell.x, standCell.z, map.width)], 0);

        const int backX = l.cell.x - static_cast<int>(std::lround(l.facingDir.x));
        const int backZ = l.cell.z - static_cast<int>(std::lround(l.facingDir.z));
        EXPECT_TRUE(map.isWall(backX, backZ)) << "Locker must sit flush against a backing wall";
    }

    // 5. Doors: reachable, properly indexed, valid doorway orientation.
    EXPECT_GT(map.doors.size(), 0u);
    for (std::size_t i = 0; i < map.doors.size(); ++i) {
        const auto& d = map.doors[i];
        EXPECT_EQ(d.id, static_cast<int>(i));
        ASSERT_TRUE(map.inBounds(d.cell));
        EXPECT_EQ(map.cellAt(d.cell), CellType::Doorway);
        EXPECT_EQ(map.findDoorAt(d.cell), d.id);
        EXPECT_GE(bfs[cellIdx(d.cell.x, d.cell.z, map.width)], 0);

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

    // 6. Monster spawns: count, reachability, separation >= 18m from player spawn.
    ASSERT_EQ(static_cast<int>(map.monsterSpawnCells.size()), cfg.maxMonsterCount);
    bool hasWave0Sentinel = false;
    bool hasWave0Listener = false;
    for (const auto& ms : map.monsterSpawnCells) {
        ASSERT_TRUE(map.inBounds(ms.cell));
        EXPECT_TRUE(map.isWalkable(ms.cell));
        EXPECT_GE(bfs[cellIdx(ms.cell.x, ms.cell.z, map.width)], 0)
            << "Monster spawn unreachable at (" << ms.cell.x << "," << ms.cell.z << ")";
        const float dSpawn = distXZ(ms.pos, map.spawnPos);
        EXPECT_GE(dSpawn, 18.0f)
            << "Monster spawn too close to player spawn: " << dSpawn << "m";

        if (ms.escalationWave == 0 && ms.type == MonsterType::Sentinel) hasWave0Sentinel = true;
        if (ms.escalationWave == 0 && ms.type == MonsterType::Listener) hasWave0Listener = true;
    }
    EXPECT_TRUE(hasWave0Sentinel);
    EXPECT_TRUE(hasWave0Listener);

    // 7. Patrol waypoints, ceiling lights, and signage props exist & are valid.
    EXPECT_GE(map.patrolWaypoints.size(), 4u);
    for (const GridCoord wp : map.patrolWaypoints) {
        ASSERT_TRUE(map.inBounds(wp));
        EXPECT_GE(bfs[cellIdx(wp.x, wp.z, map.width)], 0);
    }
    EXPECT_GT(map.ceilingLights.size(), 0u);
    bool hasExitSign = false;
    for (const auto& p : map.props) {
        if (p.type == PropType::ExitSign) {
            hasExitSign = true;
        }
    }
    EXPECT_TRUE(hasExitSign);

    // 8. Braiding / loops check: macro bunker graph has real escape loops, and
    //    dead-end ratio among corridor tiles is bounded (not a pure dead-end tree).
    const int macroCycles = computeMacroCycleCount(map, bfs);
    EXPECT_GE(macroCycles, 2) << "Bunker must contain multiple escape loops after braiding";

    int corridorCells = 0;
    int deadEndCells = 0;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) == CellType::Floor) {
                ++corridorCells;
                if (map.walkableNeighbors(GridCoord{gx, gz}).size() == 1u) {
                    ++deadEndCells;
                }
            }
        }
    }
    ASSERT_GT(corridorCells, 0);
    const float deadEndRatio = static_cast<float>(deadEndCells) / static_cast<float>(corridorCells);
    EXPECT_LT(deadEndRatio, 0.25f)
        << "Dead-end ratio too high (" << deadEndCells << "/" << corridorCells << ")";
}

TEST(MazeGeneratorTest, DeterministicForSameSeedAndDifficulty) {
    const std::array<uint64_t, 5> seeds = {0ULL, 1ULL, 1337ULL, 424242ULL, 0xDEADBEEFCAFEULL};
    const std::array<Difficulty, 3> diffs = {Difficulty::Small, Difficulty::Medium, Difficulty::Large};

    for (Difficulty diff : diffs) {
        for (uint64_t seed : seeds) {
            const BunkerMap first = MazeGenerator::generate(seed, diff);
            const BunkerMap second = MazeGenerator::generate(seed, diff);
            expectMapsIdentical(first, second);
        }
    }
}

TEST(MazeGeneratorTest, DifferentSeedsProduceDistinctLayouts) {
    const BunkerMap a = MazeGenerator::generate(1001ULL, Difficulty::Medium);
    const BunkerMap b = MazeGenerator::generate(1002ULL, Difficulty::Medium);
    EXPECT_NE(a.cells, b.cells);
}

TEST(MazeGeneratorTest, SmallDifficultyInvariantsAcross20Seeds) {
    for (uint64_t i = 0; i < 20; ++i) {
        const uint64_t seed = 10000ULL + i * 7919ULL;
        verifyMapInvariants(seed, Difficulty::Small);
    }
}

TEST(MazeGeneratorTest, MediumDifficultyInvariantsAcross20Seeds) {
    for (uint64_t i = 0; i < 20; ++i) {
        const uint64_t seed = 20000ULL + i * 104729ULL;
        verifyMapInvariants(seed, Difficulty::Medium);
    }
}

TEST(MazeGeneratorTest, LargeDifficultyInvariantsAcross20Seeds) {
    for (uint64_t i = 0; i < 20; ++i) {
        const uint64_t seed = 30000ULL + i * 15485863ULL;
        verifyMapInvariants(seed, Difficulty::Large);
    }
}

} // namespace
} // namespace horror

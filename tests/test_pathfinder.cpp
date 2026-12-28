#include <gtest/gtest.h>

#include "core/Math.hpp"
#include "core/Types.hpp"
#include "world/BunkerMap.hpp"
#include "world/MazeGenerator.hpp"
#include "world/Pathfinder.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace horror {
namespace {

// Builds a BunkerMap from an ASCII diagram:
//   '#' = Wall
//   '.' = Floor
//   'N' = NorthSouth Doorway (corridor along Z, walls at X-1/X+1)
//   'E' = EastWest Doorway   (corridor along X, walls at Z-1/Z+1)
BunkerMap makeMapFromAscii(const std::vector<std::string>& rows) {
    BunkerMap map;
    const int h = static_cast<int>(rows.size());
    const int w = h > 0 ? static_cast<int>(rows[0].size()) : 0;
    map.resize(w, h, CellType::Wall);

    for (int gz = 0; gz < h; ++gz) {
        for (int gx = 0; gx < w; ++gx) {
            const char ch = rows[static_cast<std::size_t>(gz)][static_cast<std::size_t>(gx)];
            if (ch == '.') {
                map.setCell(gx, gz, CellType::Floor);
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

void verifyValidPath(const BunkerMap& map, const std::vector<GridCoord>& path,
                     GridCoord start, GridCoord goal) {
    ASSERT_FALSE(path.empty());
    EXPECT_EQ(path.front(), start);
    EXPECT_EQ(path.back(), goal);
    for (std::size_t i = 0; i < path.size(); ++i) {
        EXPECT_TRUE(map.isWalkable(path[i]));
        if (i > 0) {
            EXPECT_EQ(manhattanDist(path[i - 1], path[i]), 1);
        }
    }
}

bool pathContains(const std::vector<GridCoord>& path, GridCoord cell) {
    return std::find(path.begin(), path.end(), cell) != path.end();
}

TEST(PathfinderTest, ShortestPathAroundObstacle) {
    const BunkerMap map = makeMapFromAscii({
        "#########",
        "#...#...#",
        "#.#.#.#.#",
        "#.#...#.#",
        "#.#.###.#",
        "#.......#",
        "#########"
    });
    const std::vector<bool> noDoors;
    const GridCoord start{1, 1};
    const GridCoord goal{7, 1};

    const auto path = Pathfinder::findPath(map, noDoors, start, goal);
    verifyValidPath(map, path, start, goal);

    // Shortest route: (1,1)->(2,1)->(3,1)->(3,2)->(3,3)->(4,3)->(5,3)->(5,2)->(5,1)->(6,1)->(7,1)
    // = 10 steps = 11 cells.
    EXPECT_EQ(path.size(), 11u);
}

TEST(PathfinderTest, TrivialAndInvalidTargets) {
    const BunkerMap map = makeMapFromAscii({
        "#######",
        "#..#..#",
        "#..#..#",
        "#######"
    });
    const std::vector<bool> noDoors;

    // Start == Goal returns single-element path.
    const auto same = Pathfinder::findPath(map, noDoors, GridCoord{1, 1}, GridCoord{1, 1});
    ASSERT_EQ(same.size(), 1u);
    EXPECT_EQ(same[0], (GridCoord{1, 1}));

    // Unreachable disconnected pocket.
    EXPECT_TRUE(Pathfinder::findPath(map, noDoors, GridCoord{1, 1}, GridCoord{5, 1}).empty());

    // Start or goal on wall.
    EXPECT_TRUE(Pathfinder::findPath(map, noDoors, GridCoord{0, 0}, GridCoord{1, 1}).empty());
    EXPECT_TRUE(Pathfinder::findPath(map, noDoors, GridCoord{1, 1}, GridCoord{3, 1}).empty());

    // Out-of-bounds coordinates.
    EXPECT_TRUE(Pathfinder::findPath(map, noDoors, GridCoord{-1, 1}, GridCoord{1, 1}).empty());
    EXPECT_TRUE(Pathfinder::findPath(map, noDoors, GridCoord{1, 1}, GridCoord{99, 99}).empty());
}

TEST(PathfinderTest, ClosedDoorTakesShortOpenDetour) {
    // NorthSouth door 'N' at (2,2) flanked by walls at (1,2) and (3,2).
    // Start (2,1) -> Goal (3,3):
    //   Direct through door: (2,1)->(2,2)->(2,3)->(3,3) = 3 steps (open=3.0, closed=7.0).
    //   Open detour:         (2,1)->(3,1)->(4,1)->(4,2)->(4,3)->(3,3) = 5 steps (cost=5.0).
    // With default closedDoorPenalty = 4.0f:
    //   - Door OPEN   -> takes 3-step direct route through door.
    //   - Door CLOSED -> takes 5-step open detour avoiding door.
    const BunkerMap cleanMap = makeMapFromAscii({
        "#######",
        "#....##",
        "##N#.##",
        "#....##",
        "#######"
    });
    const GridCoord start{2, 1};
    const GridCoord goal{3, 3};
    const GridCoord doorCell{2, 2};
    ASSERT_GE(cleanMap.findDoorAt(doorCell), 0);

    const std::vector<bool> openMask(cleanMap.doors.size(), false);
    const auto openPath = Pathfinder::findPath(cleanMap, openMask, start, goal);
    verifyValidPath(cleanMap, openPath, start, goal);
    EXPECT_EQ(openPath.size(), 4u); // 3 steps
    EXPECT_TRUE(pathContains(openPath, doorCell));

    const std::vector<bool> closedMask(cleanMap.doors.size(), true);
    const auto closedPath = Pathfinder::findPath(cleanMap, closedMask, start, goal);
    verifyValidPath(cleanMap, closedPath, start, goal);
    EXPECT_EQ(closedPath.size(), 6u); // 5 steps
    EXPECT_FALSE(pathContains(closedPath, doorCell));
}

TEST(PathfinderTest, ClosedDoorUsedWhenOnlyOrMuchShorterRoute) {
    // Direct through 'N' door at (2,2): (2,1)->(2,2)->(2,3) = 2 steps (closed cost = 6.0).
    // Long detour around right corridor: 14 steps (cost = 14.0 > 6.0).
    const BunkerMap map = makeMapFromAscii({
        "##########",
        "#........#",
        "##N#####.#",
        "#........#",
        "##########"
    });

    const GridCoord start{2, 1};
    const GridCoord goal{2, 3};
    const GridCoord doorCell{2, 2};
    ASSERT_GE(map.findDoorAt(doorCell), 0);

    const std::vector<bool> closedMask(map.doors.size(), true);

    // Default penalty (4.0): 6.0 < 14.0 -> goes through the closed door!
    const auto throughDoor = Pathfinder::findPath(map, closedMask, start, goal);
    verifyValidPath(map, throughDoor, start, goal);
    EXPECT_EQ(throughDoor.size(), 3u);
    EXPECT_TRUE(pathContains(throughDoor, doorCell));

    // Very high penalty (20.0): 22.0 > 14.0 -> takes the long open detour instead.
    const auto highPenalty = Pathfinder::findPath(map, closedMask, start, goal, 20.0f);
    verifyValidPath(map, highPenalty, start, goal);
    EXPECT_FALSE(pathContains(highPenalty, doorCell));
    EXPECT_EQ(highPenalty.size(), 15u);

    // Single-route closed door: passable with finite penalty, impassable with negative or +inf penalty.
    const BunkerMap singleRoute = makeMapFromAscii({
        "#####",
        "#...#",
        "##N##",
        "#...#",
        "#####"
    });
    const std::vector<bool> singleClosed(singleRoute.doors.size(), true);
    const auto forcedPath = Pathfinder::findPath(singleRoute, singleClosed, GridCoord{2, 1}, GridCoord{2, 3});
    verifyValidPath(singleRoute, forcedPath, GridCoord{2, 1}, GridCoord{2, 3});
    EXPECT_TRUE(pathContains(forcedPath, GridCoord{2, 2}));

    EXPECT_TRUE(Pathfinder::findPath(singleRoute, singleClosed, GridCoord{2, 1}, GridCoord{2, 3}, -1.0f).empty());
    EXPECT_TRUE(Pathfinder::findPath(singleRoute, singleClosed, GridCoord{2, 1}, GridCoord{2, 3},
                                     std::numeric_limits<float>::infinity()).empty());
}

TEST(PathfinderTest, LineOfSightClearCorridorAndWalls) {
    const BunkerMap map = makeMapFromAscii({
        "#######",
        "#.....#",
        "#.###.#",
        "#.....#",
        "#######"
    });
    const std::vector<bool> noDoors;

    // Clear horizontal corridor.
    EXPECT_TRUE(Pathfinder::hasLineOfSight(map, noDoors, tileToWorld(1, 1, 1.5f), tileToWorld(5, 1, 1.5f)));
    // Clear vertical corridor.
    EXPECT_TRUE(Pathfinder::hasLineOfSight(map, noDoors, tileToWorld(1, 1, 1.5f), tileToWorld(1, 3, 1.5f)));
    // Same point on walkable cell.
    EXPECT_TRUE(Pathfinder::hasLineOfSight(map, noDoors, tileToWorld(1, 1, 1.5f), tileToWorld(1, 1, 1.5f)));

    // Wall directly between (3,1) and (3,3) at (3,2).
    EXPECT_FALSE(Pathfinder::hasLineOfSight(map, noDoors, tileToWorld(3, 1, 1.5f), tileToWorld(3, 3, 1.5f)));
    // Diagonal blocked by center wall block.
    EXPECT_FALSE(Pathfinder::hasLineOfSight(map, noDoors, tileToWorld(1, 1, 1.5f), tileToWorld(5, 3, 1.5f)));

    // Endpoints inside wall or out of bounds always return false.
    EXPECT_FALSE(Pathfinder::hasLineOfSight(map, noDoors, tileToWorld(0, 0, 1.5f), tileToWorld(1, 1, 1.5f)));
    EXPECT_FALSE(Pathfinder::hasLineOfSight(map, noDoors, tileToWorld(1, 1, 1.5f), tileToWorld(3, 2, 1.5f)));
    EXPECT_FALSE(Pathfinder::hasLineOfSight(map, noDoors, glm::vec3(-5.0f, 1.5f, 4.5f), tileToWorld(1, 1, 1.5f)));
}

TEST(PathfinderTest, LineOfSightClosedAndOpenDoorsBothOrientations) {
    // NorthSouth door at (2,2) (flanked by walls X=1,3); EastWest door at (5,2) (flanked by walls Z=1,3).
    const BunkerMap doorMap = makeMapFromAscii({
        "#########",
        "#...##.##",
        "##N#.E..#",
        "#...##.##",
        "#########"
    });

    const int nsDoor = doorMap.findDoorAt(2, 2);
    const int ewDoor = doorMap.findDoorAt(5, 2);
    ASSERT_GE(nsDoor, 0);
    ASSERT_GE(ewDoor, 0);

    std::vector<bool> closedMask(doorMap.doors.size(), true);
    std::vector<bool> openMask(doorMap.doors.size(), false);

    // NorthSouth door: blocks when closed, allows when open.
    const glm::vec3 nsFrom = tileToWorld(2, 1, 1.5f);
    const glm::vec3 nsTo = tileToWorld(2, 3, 1.5f);
    EXPECT_FALSE(Pathfinder::hasLineOfSight(doorMap, closedMask, nsFrom, nsTo));
    EXPECT_TRUE(Pathfinder::hasLineOfSight(doorMap, openMask, nsFrom, nsTo));

    const RaycastHit nsHit = Pathfinder::raycast(doorMap, closedMask, nsFrom, glm::vec3(0.0f, 0.0f, 1.0f), 20.0f);
    EXPECT_TRUE(nsHit.hit);
    EXPECT_EQ(nsHit.doorId, nsDoor);
    EXPECT_EQ(nsHit.cell, (GridCoord{2, 2}));
    EXPECT_NEAR(nsHit.distance, TILE_SIZE - 0.14f, 0.05f);

    // EastWest door: blocks when closed, allows when open.
    const glm::vec3 ewFrom = tileToWorld(4, 2, 1.5f);
    const glm::vec3 ewTo = tileToWorld(6, 2, 1.5f);
    EXPECT_FALSE(Pathfinder::hasLineOfSight(doorMap, closedMask, ewFrom, ewTo));
    EXPECT_TRUE(Pathfinder::hasLineOfSight(doorMap, openMask, ewFrom, ewTo));

    const RaycastHit ewHit = Pathfinder::raycast(doorMap, closedMask, ewFrom, glm::vec3(1.0f, 0.0f, 0.0f), 20.0f);
    EXPECT_TRUE(ewHit.hit);
    EXPECT_EQ(ewHit.doorId, ewDoor);
    EXPECT_EQ(ewHit.cell, (GridCoord{5, 2}));
    EXPECT_NEAR(ewHit.distance, TILE_SIZE - 0.14f, 0.05f);
}

TEST(PathfinderTest, LineOfSightBlocksDiagonalCornerCrack) {
    // Diagonal corner-crack test: (1,1) and (2,2) only touch at a vertex; (2,1) and (1,2) are walls.
    const BunkerMap crackMap = makeMapFromAscii({
        "####",
        "#.##",
        "##.#",
        "####"
    });
    const std::vector<bool> noDoors;

    EXPECT_FALSE(Pathfinder::hasLineOfSight(crackMap, noDoors, tileToWorld(1, 1, 1.5f), tileToWorld(2, 2, 1.5f)));
    EXPECT_FALSE(Pathfinder::hasLineOfSight(crackMap, noDoors, tileToWorld(2, 2, 1.5f), tileToWorld(1, 1, 1.5f)));

    // Slight perturbations near the diagonal must also remain blocked.
    const glm::vec3 from = tileToWorld(1, 1, 1.5f) + glm::vec3(0.001f, 0.0f, -0.001f);
    const glm::vec3 to = tileToWorld(2, 2, 1.5f) + glm::vec3(-0.001f, 0.0f, 0.001f);
    EXPECT_FALSE(Pathfinder::hasLineOfSight(crackMap, noDoors, from, to));

    // Contrast: open 2x2 room allows diagonal LOS cleanly.
    const BunkerMap openRoom = makeMapFromAscii({
        "####",
        "#..#",
        "#..#",
        "####"
    });
    EXPECT_TRUE(Pathfinder::hasLineOfSight(openRoom, noDoors, tileToWorld(1, 1, 1.5f), tileToWorld(2, 2, 1.5f)));
}

TEST(PathfinderTest, RaycastWallDistanceAccuracyAndClamping) {
    const BunkerMap map = makeMapFromAscii({
        "#######",
        "#.....#",
        "#######"
    });
    // Origin at center of (1,1) => x = 1.5 * TILE_SIZE = 4.5m.
    // East wall starts at x = 6 * TILE_SIZE = 18.0m => exact distance = 13.5m.
    const glm::vec3 origin = tileToWorld(1, 1, 1.5f);
    const float distEast = Pathfinder::raycastWallDistance(map, origin, glm::vec3(1.0f, 0.0f, 0.0f), 50.0f);
    EXPECT_NEAR(distEast, 4.5f * TILE_SIZE, 1e-3f);

    // Clamped to maxDistance when wall is farther.
    const float clamped = Pathfinder::raycastWallDistance(map, origin, glm::vec3(1.0f, 0.0f, 0.0f), 5.0f);
    EXPECT_NEAR(clamped, 5.0f, 1e-3f);

    // West wall starts at x = 1 * TILE_SIZE = 3.0m => exact distance = 1.5m.
    const float distWest = Pathfinder::raycastWallDistance(map, origin, glm::vec3(-1.0f, 0.0f, 0.0f), 50.0f);
    EXPECT_NEAR(distWest, 0.5f * TILE_SIZE, 1e-3f);
}

TEST(PathfinderTest, GeneratedMapReachableWithOpenAndClosedDoors) {
    const BunkerMap map = MazeGenerator::generate(1337ULL, Difficulty::Medium);
    const std::vector<bool> allOpen(map.doors.size(), false);
    const std::vector<bool> allClosed(map.doors.size(), true);

    const auto pathOpen = Pathfinder::findPath(map, allOpen, map.spawnCell, map.exitCell);
    verifyValidPath(map, pathOpen, map.spawnCell, map.exitCell);

    const auto pathClosed = Pathfinder::findPath(map, allClosed, map.spawnCell, map.exitCell);
    verifyValidPath(map, pathClosed, map.spawnCell, map.exitCell);

    for (const auto& item : map.itemSpawns) {
        if (item.type == ItemType::EnergyCore) {
            const auto p = Pathfinder::findPath(map, allClosed, map.spawnCell, item.cell);
            verifyValidPath(map, p, map.spawnCell, item.cell);
        }
    }
}

} // namespace
} // namespace horror

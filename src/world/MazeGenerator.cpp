#include "world/MazeGenerator.hpp"

#include "core/Math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <queue>
#include <vector>

namespace horror {
namespace {

constexpr int kDirX[4] = {0, 1, 0, -1};
constexpr int kDirZ[4] = {-1, 0, 1, 0};

struct UnionFind {
    std::vector<int> parent;
    std::vector<int> rank;

    explicit UnionFind(int n) : parent(static_cast<std::size_t>(n)), rank(static_cast<std::size_t>(n), 0) {
        for (int i = 0; i < n; ++i) {
            parent[static_cast<std::size_t>(i)] = i;
        }
    }

    int find(int a) {
        while (parent[static_cast<std::size_t>(a)] != a) {
            parent[static_cast<std::size_t>(a)] = parent[static_cast<std::size_t>(parent[static_cast<std::size_t>(a)])];
            a = parent[static_cast<std::size_t>(a)];
        }
        return a;
    }

    bool unite(int a, int b) {
        a = find(a);
        b = find(b);
        if (a == b) {
            return false;
        }
        if (rank[static_cast<std::size_t>(a)] < rank[static_cast<std::size_t>(b)]) {
            std::swap(a, b);
        }
        parent[static_cast<std::size_t>(b)] = a;
        if (rank[static_cast<std::size_t>(a)] == rank[static_cast<std::size_t>(b)]) {
            ++rank[static_cast<std::size_t>(a)];
        }
        return true;
    }
};

std::size_t cellIndex(int gx, int gz, int width) noexcept {
    return static_cast<std::size_t>(gz * width + gx);
}

int countWalkableNeighbors(const BunkerMap& map, int gx, int gz) noexcept {
    int count = 0;
    for (int d = 0; d < 4; ++d) {
        if (map.isWalkable(gx + kDirX[d], gz + kDirZ[d])) {
            ++count;
        }
    }
    return count;
}

bool roomsOverlapWithGap(const RoomInfo& a, int bx, int bz, int bw, int bh) noexcept {
    return bx < a.x + a.w + 1 && bx + bw + 1 > a.x &&
           bz < a.z + a.h + 1 && bz + bh + 1 > a.z;
}

bool canPlaceRoom(const BunkerMap& map, int rx, int rz, int rw, int rh) noexcept {
    if (rx < 1 || rz < 1 || rx + rw > map.width - 1 || rz + rh > map.height - 1) {
        return false;
    }
    for (const auto& existing : map.rooms) {
        if (roomsOverlapWithGap(existing, rx, rz, rw, rh)) {
            return false;
        }
    }
    return true;
}

RoomInfo& addRoom(BunkerMap& map, int rx, int rz, int rw, int rh, bool isSpawn, bool isExit) {
    RoomInfo room;
    room.id = static_cast<int>(map.rooms.size());
    room.x = rx;
    room.z = rz;
    room.w = rw;
    room.h = rh;
    room.isSpawn = isSpawn;
    room.isExit = isExit;
    room.sector = map.getSector(room.center());

    for (int gz = rz; gz < rz + rh; ++gz) {
        for (int gx = rx; gx < rx + rw; ++gx) {
            map.setCell(gx, gz, CellType::RoomFloor);
        }
    }
    map.rooms.push_back(room);
    return map.rooms.back();
}

std::vector<int> computeBfsDistances(const BunkerMap& map, GridCoord start) {
    const std::size_t total = static_cast<std::size_t>(map.width * map.height);
    std::vector<int> dist(total, -1);
    if (!map.isWalkable(start)) {
        return dist;
    }
    std::queue<GridCoord> q;
    dist[cellIndex(start.x, start.z, map.width)] = 0;
    q.push(start);
    while (!q.empty()) {
        const GridCoord cur = q.front();
        q.pop();
        const int curDist = dist[cellIndex(cur.x, cur.z, map.width)];
        for (int d = 0; d < 4; ++d) {
            const int nx = cur.x + kDirX[d];
            const int nz = cur.z + kDirZ[d];
            if (!map.isWalkable(nx, nz)) {
                continue;
            }
            const std::size_t nIdx = cellIndex(nx, nz, map.width);
            if (dist[nIdx] < 0) {
                dist[nIdx] = curDist + 1;
                q.push(GridCoord{nx, nz});
            }
        }
    }
    return dist;
}

void carveCorridors(BunkerMap& map, Rng& rng) {
    const std::size_t total = static_cast<std::size_t>(map.width * map.height);
    std::vector<uint8_t> visited(total, 0);

    std::vector<GridCoord> oddCells;
    for (int gz = 1; gz < map.height - 1; gz += 2) {
        for (int gx = 1; gx < map.width - 1; gx += 2) {
            if (map.isWalkable(gx, gz)) {
                visited[cellIndex(gx, gz, map.width)] = 1;
            } else {
                oddCells.push_back(GridCoord{gx, gz});
            }
        }
    }
    rng.shuffle(oddCells);

    std::vector<GridCoord> stack;
    std::array<int, 4> dirs = {0, 1, 2, 3};

    for (const GridCoord seedCell : oddCells) {
        if (visited[cellIndex(seedCell.x, seedCell.z, map.width)]) {
            continue;
        }
        visited[cellIndex(seedCell.x, seedCell.z, map.width)] = 1;
        map.setCell(seedCell, CellType::Floor);
        stack.clear();
        stack.push_back(seedCell);

        while (!stack.empty()) {
            const GridCoord cur = stack.back();

            // Shuffle 4 cardinal directions deterministically
            for (int i = 3; i > 0; --i) {
                const int j = rng.rangeInt(0, i);
                std::swap(dirs[static_cast<std::size_t>(i)], dirs[static_cast<std::size_t>(j)]);
            }

            bool carved = false;
            for (int dirIdx : dirs) {
                const int nx = cur.x + kDirX[dirIdx] * 2;
                const int nz = cur.z + kDirZ[dirIdx] * 2;
                if (nx <= 0 || nx >= map.width - 1 || nz <= 0 || nz >= map.height - 1) {
                    continue;
                }
                if (visited[cellIndex(nx, nz, map.width)]) {
                    continue;
                }
                const int mx = cur.x + kDirX[dirIdx];
                const int mz = cur.z + kDirZ[dirIdx];
                visited[cellIndex(nx, nz, map.width)] = 1;
                map.setCell(mx, mz, CellType::Floor);
                map.setCell(nx, nz, CellType::Floor);
                stack.push_back(GridCoord{nx, nz});
                carved = true;
                break;
            }
            if (!carved) {
                stack.pop_back();
            }
        }
    }
}

struct Connector {
    GridCoord wall{};
    GridCoord a{};
    GridCoord b{};
    int compA = -1;
    int compB = -1;
    int roomId = -1; // >= 0 if adjacent to a room
    bool touchesExitCell = false;
};

void connectAllRegions(BunkerMap& map, Rng& rng) {
    const std::size_t total = static_cast<std::size_t>(map.width * map.height);
    std::vector<int> comp(total, -1);
    int compCount = 0;

    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            const std::size_t idx = cellIndex(gx, gz, map.width);
            if (!map.isWalkable(gx, gz) || comp[idx] >= 0) {
                continue;
            }
            std::queue<GridCoord> q;
            comp[idx] = compCount;
            q.push(GridCoord{gx, gz});
            while (!q.empty()) {
                const GridCoord cur = q.front();
                q.pop();
                for (int d = 0; d < 4; ++d) {
                    const int nx = cur.x + kDirX[d];
                    const int nz = cur.z + kDirZ[d];
                    if (!map.isWalkable(nx, nz)) {
                        continue;
                    }
                    const std::size_t nIdx = cellIndex(nx, nz, map.width);
                    if (comp[nIdx] < 0) {
                        comp[nIdx] = compCount;
                        q.push(GridCoord{nx, nz});
                    }
                }
            }
            ++compCount;
        }
    }

    if (compCount <= 1) {
        return;
    }

    std::vector<Connector> connectors;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (!map.isWall(gx, gz)) {
                continue;
            }
            // North-South passage through wall (gx, gz)
            const bool ns = map.isWalkable(gx, gz - 1) && map.isWalkable(gx, gz + 1) &&
                            map.isWall(gx - 1, gz) && map.isWall(gx + 1, gz);
            // East-West passage through wall (gx, gz)
            const bool ew = map.isWalkable(gx - 1, gz) && map.isWalkable(gx + 1, gz) &&
                            map.isWall(gx, gz - 1) && map.isWall(gx, gz + 1);
            if (!ns && !ew) {
                continue;
            }

            Connector conn;
            conn.wall = GridCoord{gx, gz};
            if (ns) {
                conn.a = GridCoord{gx, gz - 1};
                conn.b = GridCoord{gx, gz + 1};
            } else {
                conn.a = GridCoord{gx - 1, gz};
                conn.b = GridCoord{gx + 1, gz};
            }
            conn.compA = comp[cellIndex(conn.a.x, conn.a.z, map.width)];
            conn.compB = comp[cellIndex(conn.b.x, conn.b.z, map.width)];
            conn.touchesExitCell = (conn.a == map.exitCell || conn.b == map.exitCell);

            const RoomInfo* ra = map.findRoomAt(conn.a.x, conn.a.z);
            const RoomInfo* rb = map.findRoomAt(conn.b.x, conn.b.z);
            if (ra != nullptr) {
                conn.roomId = ra->id;
            } else if (rb != nullptr) {
                conn.roomId = rb->id;
            }
            connectors.push_back(conn);
        }
    }

    rng.shuffle(connectors);
    // Prefer connectors that do not directly punch into the exit airlock cell itself.
    std::stable_sort(connectors.begin(), connectors.end(), [](const Connector& lhs, const Connector& rhs) {
        return lhs.touchesExitCell < rhs.touchesExitCell;
    });

    UnionFind uf(compCount);
    std::vector<GridCoord> carvedConnectors;
    std::vector<int> roomEntranceCount(map.rooms.size(), 0);

    auto hasAdjacentCarved = [&](GridCoord c) {
        for (const auto& prev : carvedConnectors) {
            if (manhattanDist(prev, c) <= 1) {
                return true;
            }
        }
        return false;
    };

    // Pass 1: Spanning tree uniting all regions (avoid adjacent connectors when possible).
    for (int relax = 0; relax < 2; ++relax) {
        for (const auto& conn : connectors) {
            if (uf.find(conn.compA) == uf.find(conn.compB)) {
                continue;
            }
            if (relax == 0 && hasAdjacentCarved(conn.wall)) {
                continue;
            }
            if (!map.isWall(conn.wall)) {
                continue;
            }
            uf.unite(conn.compA, conn.compB);
            map.setCell(conn.wall, CellType::Floor);
            carvedConnectors.push_back(conn.wall);
            if (conn.roomId >= 0) {
                ++roomEntranceCount[static_cast<std::size_t>(conn.roomId)];
            }
        }
    }

    // Pass 2: Add a 2nd entrance to rooms (and spawn room) for escape loops.
    for (const auto& conn : connectors) {
        if (conn.roomId < 0 || conn.touchesExitCell || !map.isWall(conn.wall)) {
            continue;
        }
        const RoomInfo& room = map.rooms[static_cast<std::size_t>(conn.roomId)];
        const int targetEntrances = room.isExit ? 2 : (room.isSpawn ? 2 : (rng.chance(0.80f) ? 2 : 1));
        if (roomEntranceCount[static_cast<std::size_t>(conn.roomId)] >= targetEntrances) {
            continue;
        }
        bool tooClose = false;
        for (const auto& prev : carvedConnectors) {
            if (manhattanDist(prev, conn.wall) < 3) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) {
            continue;
        }
        // Keep connector clean (still flanked by walls perpendicularly).
        const bool cleanNS = map.isWalkable(conn.wall.x, conn.wall.z - 1) &&
                             map.isWalkable(conn.wall.x, conn.wall.z + 1) &&
                             map.isWall(conn.wall.x - 1, conn.wall.z) &&
                             map.isWall(conn.wall.x + 1, conn.wall.z);
        const bool cleanEW = map.isWalkable(conn.wall.x - 1, conn.wall.z) &&
                             map.isWalkable(conn.wall.x + 1, conn.wall.z) &&
                             map.isWall(conn.wall.x, conn.wall.z - 1) &&
                             map.isWall(conn.wall.x, conn.wall.z + 1);
        if (!cleanNS && !cleanEW) {
            continue;
        }
        map.setCell(conn.wall, CellType::Floor);
        carvedConnectors.push_back(conn.wall);
        ++roomEntranceCount[static_cast<std::size_t>(conn.roomId)];
    }
}

void braidDeadEnds(BunkerMap& map, Rng& rng) {
    std::vector<GridCoord> deadEnds;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) == CellType::Floor && countWalkableNeighbors(map, gx, gz) == 1) {
                deadEnds.push_back(GridCoord{gx, gz});
            }
        }
    }
    if (deadEnds.empty()) {
        return;
    }

    rng.shuffle(deadEnds);
    const int targetBraids = std::max(1, static_cast<int>(std::round(static_cast<float>(deadEnds.size()) * 0.45f)));
    int braided = 0;

    for (const GridCoord de : deadEnds) {
        if (braided >= targetBraids) {
            break;
        }
        // Re-check: an earlier braid might already have connected into this dead end.
        if (countWalkableNeighbors(map, de.x, de.z) != 1) {
            continue;
        }

        struct BraidCandidate {
            GridCoord wall{};
            int score = 0;
        };
        std::vector<BraidCandidate> candidates;

        for (int d = 0; d < 4; ++d) {
            const int wx = de.x + kDirX[d];
            const int wz = de.z + kDirZ[d];
            const int nx = de.x + kDirX[d] * 2;
            const int nz = de.z + kDirZ[d] * 2;
            if (wx <= 0 || wx >= map.width - 1 || wz <= 0 || wz >= map.height - 1) {
                continue;
            }
            if (!map.isWall(wx, wz) || !map.isWalkable(nx, nz)) {
                continue;
            }
            if (GridCoord{nx, nz} == map.exitCell) {
                continue;
            }
            // Check perpendicular neighbors of (wx, wz) are walls to keep corridors crisp (no 2x2 blobs).
            const int px = kDirZ[d];
            const int pz = kDirX[d];
            if (!map.isWall(wx + px, wz + pz) || !map.isWall(wx - px, wz - pz)) {
                continue;
            }

            int score = 10;
            if (map.cellAt(nx, nz) == CellType::Floor) {
                score += 10;
                if (countWalkableNeighbors(map, nx, nz) == 1) {
                    score += 20; // Linking two dead ends forms a super clean loop!
                }
            }
            score += rng.rangeInt(0, 5);
            candidates.push_back(BraidCandidate{GridCoord{wx, wz}, score});
        }

        if (candidates.empty()) {
            continue;
        }
        std::sort(candidates.begin(), candidates.end(), [](const BraidCandidate& a, const BraidCandidate& b) {
            return a.score > b.score;
        });
        map.setCell(candidates.front().wall, CellType::Floor);
        ++braided;
    }
}

void placeDoors(BunkerMap& map, const DifficultyConfig& cfg, Rng& rng) {
    struct DoorCandidate {
        GridCoord cell{};
        DoorOrientation orientation = DoorOrientation::NorthSouth;
        int priority = 0;
    };

    std::vector<DoorCandidate> candidates;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            const GridCoord c{gx, gz};
            if (c == map.spawnCell || c == map.exitCell || manhattanDist(c, map.exitCell) <= 1) {
                continue;
            }

            const bool ns = map.isWalkable(gx, gz - 1) && map.isWalkable(gx, gz + 1) &&
                            map.isWall(gx - 1, gz) && map.isWall(gx + 1, gz);
            const bool ew = map.isWalkable(gx - 1, gz) && map.isWalkable(gx + 1, gz) &&
                            map.isWall(gx, gz - 1) && map.isWall(gx, gz + 1);
            if (!ns && !ew) {
                continue;
            }

            const DoorOrientation orient = ns ? DoorOrientation::NorthSouth : DoorOrientation::EastWest;
            const GridCoord sideA = ns ? GridCoord{gx, gz - 1} : GridCoord{gx - 1, gz};
            const GridCoord sideB = ns ? GridCoord{gx, gz + 1} : GridCoord{gx + 1, gz};

            const bool touchesRoom = (map.cellAt(sideA) == CellType::RoomFloor ||
                                      map.cellAt(sideB) == CellType::RoomFloor);
            const bool sideIsDeadEnd = (countWalkableNeighbors(map, sideA.x, sideA.z) <= 1 ||
                                        countWalkableNeighbors(map, sideB.x, sideB.z) <= 1);
            if (sideIsDeadEnd && !touchesRoom) {
                continue;
            }

            int priority = touchesRoom ? 100 : 40;
            const RoomInfo* ra = map.findRoomAt(sideA.x, sideA.z);
            const RoomInfo* rb = map.findRoomAt(sideB.x, sideB.z);
            if ((ra && ra->isExit) || (rb && rb->isExit)) {
                priority += 60; // Always guard exit room entrance with a security door!
            }
            if ((ra && ra->isSpawn) || (rb && rb->isSpawn)) {
                priority += 30;
            }
            priority += rng.rangeInt(0, 25);
            candidates.push_back(DoorCandidate{c, orient, priority});
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const DoorCandidate& a, const DoorCandidate& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.cell < b.cell;
    });

    const int targetDoors = (cfg.difficulty == Difficulty::Small) ? 8
                          : (cfg.difficulty == Difficulty::Medium) ? 13 : 18;

    for (const auto& cand : candidates) {
        if (static_cast<int>(map.doors.size()) >= targetDoors) {
            break;
        }
        bool tooClose = false;
        for (const auto& existing : map.doors) {
            if (manhattanDist(existing.cell, cand.cell) < 3) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) {
            continue;
        }

        DoorData door;
        door.id = static_cast<int>(map.doors.size());
        door.cell = cand.cell;
        door.orientation = cand.orientation;
        door.initialState = rng.chance(0.65f) ? DoorState::Closed : DoorState::Open;
        door.worldPos = tileToWorld(cand.cell, 0.0f);
        door.sector = map.getSector(cand.cell);

        map.setCell(cand.cell, CellType::Doorway);
        map.doors.push_back(door);
    }

    map.rebuildDoorLookup();
}

void placeLockers(BunkerMap& map, const DifficultyConfig& cfg, Rng& rng) {
    struct LockerCandidate {
        GridCoord cell{};
        int wallDx = 0;
        int wallDz = 0;
        SectorId sector = SectorId::SectorA;
        int score = 0;
    };

    auto nearDoorOrExit = [&](GridCoord c) {
        if (c == map.spawnCell || c == map.exitCell || manhattanDist(c, map.exitCell) <= 1) {
            return true;
        }
        for (int d = 0; d < 4; ++d) {
            if (map.cellAt(c.x + kDirX[d], c.z + kDirZ[d]) == CellType::Doorway) {
                return true;
            }
        }
        return false;
    };

    std::vector<LockerCandidate> candidates;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            const CellType ct = map.cellAt(gx, gz);
            if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                continue;
            }
            const GridCoord c{gx, gz};
            if (nearDoorOrExit(c)) {
                continue;
            }
            const RoomInfo* room = map.findRoomAt(gx, gz);
            if (room != nullptr && room->isExit) {
                continue;
            }

            // Pick a valid backing wall for this cell
            std::vector<int> wallDirs;
            for (int d = 0; d < 4; ++d) {
                if (map.isWall(gx + kDirX[d], gz + kDirZ[d])) {
                    wallDirs.push_back(d);
                }
            }
            if (wallDirs.empty()) {
                continue;
            }

            // Prefer wall whose opposite side is open walkable floor (so locker looks out into open space!)
            int chosenDir = wallDirs[static_cast<std::size_t>(rng.rangeInt(0, static_cast<int>(wallDirs.size()) - 1))];
            for (int d : wallDirs) {
                if (map.isWalkable(gx - kDirX[d], gz - kDirZ[d])) {
                    chosenDir = d;
                    break;
                }
            }

            int score = (ct == CellType::RoomFloor) ? 45 : 25;
            if (room != nullptr && room->isSpawn) {
                score -= 20; // Prefer lockers outside spawn, though 1 near spawn is okay as fallback
            }
            if (map.isWalkable(gx - kDirX[chosenDir], gz - kDirZ[chosenDir])) {
                score += 15;
            }
            score += rng.rangeInt(0, 12);

            candidates.push_back(LockerCandidate{
                c, kDirX[chosenDir], kDirZ[chosenDir], map.getSector(c), score
            });
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const LockerCandidate& a, const LockerCandidate& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.cell < b.cell;
    });

    auto cellUsedByLocker = [&](GridCoord c, int minSpacing) {
        for (const auto& l : map.lockers) {
            if (l.cell == c || manhattanDist(l.cell, c) < minSpacing) {
                return true;
            }
        }
        return false;
    };

    const std::array<SectorId, 4> sectorOrder = {
        SectorId::SectorA, SectorId::SectorB, SectorId::SectorC, SectorId::SectorD
    };

    for (int minSpacing : {4, 3, 2, 1}) {
        int sectorCursor = 0;
        int stagnantRounds = 0;
        while (static_cast<int>(map.lockers.size()) < cfg.lockerCount && stagnantRounds < 4) {
            const SectorId targetSec = sectorOrder[static_cast<std::size_t>(sectorCursor % 4)];
            ++sectorCursor;

            bool placed = false;
            for (const auto& cand : candidates) {
                if (cand.sector != targetSec || cellUsedByLocker(cand.cell, minSpacing)) {
                    continue;
                }
                const glm::vec3 tc = tileToWorld(cand.cell, 0.0f);
                const glm::vec3 wallDir(static_cast<float>(cand.wallDx), 0.0f, static_cast<float>(cand.wallDz));
                LockerData locker;
                locker.id = static_cast<int>(map.lockers.size());
                locker.cell = cand.cell;
                locker.facingDir = -wallDir;
                locker.worldPos = tc + wallDir * (TILE_SIZE * 0.5f - 0.36f);
                locker.standPos = tc;
                locker.sector = cand.sector;
                map.lockers.push_back(locker);
                placed = true;
                break;
            }
            stagnantRounds = placed ? 0 : (stagnantRounds + 1);
        }
        if (static_cast<int>(map.lockers.size()) >= cfg.lockerCount) {
            break;
        }
    }
}

void placeItems(BunkerMap& map, const DifficultyConfig& cfg, const std::vector<int>& bfsDist, Rng& rng) {
    const std::size_t total = static_cast<std::size_t>(map.width * map.height);
    std::vector<uint8_t> occupied(total, 0);
    occupied[cellIndex(map.spawnCell.x, map.spawnCell.z, map.width)] = 1;
    occupied[cellIndex(map.exitCell.x, map.exitCell.z, map.width)] = 1;

    std::vector<uint8_t> hasLocker(total, 0);
    for (const auto& l : map.lockers) {
        hasLocker[cellIndex(l.cell.x, l.cell.z, map.width)] = 1;
    }

    int maxBfsDist = 1;
    for (int d : bfsDist) {
        if (d > maxBfsDist) {
            maxBfsDist = d;
        }
    }

    const SectorId spawnSector = map.getSector(map.spawnCell);
    std::vector<SectorId> nonSpawnSectors;
    for (int s = 0; s < 4; ++s) {
        const auto sec = static_cast<SectorId>(s);
        if (sec != spawnSector) {
            nonSpawnSectors.push_back(sec);
        }
    }
    rng.shuffle(nonSpawnSectors);

    // Build target sector sequence for Energy Cores (maximally distinct sectors, prioritizing non-spawn sectors).
    std::vector<SectorId> coreSectors;
    for (int i = 0; i < cfg.coreCount; ++i) {
        if (i < 3) {
            coreSectors.push_back(nonSpawnSectors[static_cast<std::size_t>(i)]);
        } else if (i == 3) {
            coreSectors.push_back(spawnSector);
        } else {
            coreSectors.push_back(nonSpawnSectors[static_cast<std::size_t>((i - 4) % 3)]);
        }
    }

    std::vector<GridCoord> placedCores;
    for (const SectorId targetSec : coreSectors) {
        GridCoord bestCell{-1, -1};
        float bestScore = -1e9f;

        for (int pass = 0; pass < 4 && bestCell.x < 0; ++pass) {
            const bool strictSector = (pass < 3);
            const bool avoidSpecialRooms = (pass < 3);
            const int minDistFromSpawn = (pass == 0) ? std::max(7, maxBfsDist / 3)
                                       : (pass == 1) ? 4
                                       : 2;
            const int minCoreSpacing = (pass == 0) ? 5 : ((pass == 1) ? 3 : 1);

            for (int gz = 1; gz < map.height - 1; ++gz) {
                for (int gx = 1; gx < map.width - 1; ++gx) {
                    const CellType ct = map.cellAt(gx, gz);
                    if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                        continue;
                    }
                    const std::size_t idx = cellIndex(gx, gz, map.width);
                    if (occupied[idx] || bfsDist[idx] < minDistFromSpawn) {
                        continue;
                    }
                    if (strictSector && map.getSector(gx, gz) != targetSec) {
                        continue;
                    }
                    const RoomInfo* room = map.findRoomAt(gx, gz);
                    if (avoidSpecialRooms && room != nullptr && (room->isSpawn || room->isExit)) {
                        continue;
                    }
                    if (pass == 0 && hasLocker[idx]) {
                        continue;
                    }

                    const GridCoord c{gx, gz};
                    int minCoreDist = 100;
                    for (const auto& pc : placedCores) {
                        minCoreDist = std::min(minCoreDist, manhattanDist(c, pc));
                    }
                    if (minCoreDist < minCoreSpacing) {
                        continue;
                    }

                    float score = static_cast<float>(bfsDist[idx]) * 1.4f;
                    score += static_cast<float>(std::min(minCoreDist, 14)) * 1.5f;
                    if (ct == CellType::RoomFloor) {
                        score += 16.0f;
                    } else if (countWalkableNeighbors(map, gx, gz) == 1) {
                        score += 10.0f;
                    }
                    if (hasLocker[idx]) {
                        score -= 10.0f;
                    }
                    score += rng.rangeFloat(0.0f, 3.0f);

                    if (score > bestScore) {
                        bestScore = score;
                        bestCell = c;
                    }
                }
            }
        }

        if (bestCell.x >= 0) {
            occupied[cellIndex(bestCell.x, bestCell.z, map.width)] = 1;
            placedCores.push_back(bestCell);
            map.itemSpawns.push_back(ItemSpawn{
                ItemType::EnergyCore,
                bestCell,
                tileToWorld(bestCell, 0.0f),
                static_cast<int>(map.getSector(bestCell))
            });
        }
    }

    auto placeResourceBatch = [&](ItemType type, int count, float deadEndBonus, int minSpawnBfs) {
        std::vector<SectorId> sectorPool = {
            SectorId::SectorA, SectorId::SectorB, SectorId::SectorC, SectorId::SectorD
        };
        rng.shuffle(sectorPool);

        for (int i = 0; i < count; ++i) {
            const SectorId targetSec = sectorPool[static_cast<std::size_t>(i % 4)];
            GridCoord bestCell{-1, -1};
            float bestScore = -1e9f;

            for (int pass = 0; pass < 3 && bestCell.x < 0; ++pass) {
                const bool strictSector = (pass == 0);
                for (int gz = 1; gz < map.height - 1; ++gz) {
                    for (int gx = 1; gx < map.width - 1; ++gx) {
                        const CellType ct = map.cellAt(gx, gz);
                        if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                            continue;
                        }
                        const std::size_t idx = cellIndex(gx, gz, map.width);
                        if (occupied[idx] || bfsDist[idx] < ((pass < 2) ? minSpawnBfs : 1)) {
                            continue;
                        }
                        if (strictSector && map.getSector(gx, gz) != targetSec) {
                            continue;
                        }
                        if (pass == 0 && hasLocker[idx]) {
                            continue;
                        }
                        const RoomInfo* room = map.findRoomAt(gx, gz);
                        if (pass < 2 && room != nullptr && (room->isSpawn || room->isExit)) {
                            continue;
                        }

                        const GridCoord c{gx, gz};
                        int minItemDist = 100;
                        for (const auto& item : map.itemSpawns) {
                            minItemDist = std::min(minItemDist, manhattanDist(c, item.cell));
                        }
                        if (pass == 0 && minItemDist < 3) {
                            continue;
                        }

                        float score = static_cast<float>(std::min(minItemDist, 10)) * 2.0f;
                        if (ct == CellType::Floor && countWalkableNeighbors(map, gx, gz) == 1) {
                            score += deadEndBonus;
                        } else if (ct == CellType::RoomFloor) {
                            score += 12.0f;
                        }
                        if (hasLocker[idx]) {
                            score -= 8.0f;
                        }
                        score += rng.rangeFloat(0.0f, 6.0f);

                        if (score > bestScore) {
                            bestScore = score;
                            bestCell = c;
                        }
                    }
                }
            }

            if (bestCell.x >= 0) {
                occupied[cellIndex(bestCell.x, bestCell.z, map.width)] = 1;
                map.itemSpawns.push_back(ItemSpawn{
                    type,
                    bestCell,
                    tileToWorld(bestCell, 0.0f),
                    static_cast<int>(map.getSector(bestCell))
                });
            }
        }
    };

    placeResourceBatch(ItemType::Battery, cfg.batterySpawns, 18.0f, 4);
    placeResourceBatch(ItemType::GlowstickPack, cfg.glowstickPackSpawns, 14.0f, 3);
}

void placeMonsterSpawnsAndWaypoints(BunkerMap& map, const DifficultyConfig& cfg,
                                    const std::vector<int>& bfsDist, Rng& rng) {
    struct MonsterRequest {
        MonsterType type;
        int wave;
    };

    std::vector<MonsterRequest> requests;
    requests.push_back({MonsterType::Sentinel, 0});
    requests.push_back({MonsterType::Listener, 0});
    if (cfg.maxMonsterCount >= 3) {
        requests.push_back({MonsterType::Sentinel, 1});
    }
    if (cfg.maxMonsterCount >= 4) {
        requests.push_back({MonsterType::Listener, 2});
    }

    const SectorId spawnSector = map.getSector(map.spawnCell);
    std::vector<SectorId> prefSectors;
    for (int s = 0; s < 4; ++s) {
        if (static_cast<SectorId>(s) != spawnSector) {
            prefSectors.push_back(static_cast<SectorId>(s));
        }
    }
    rng.shuffle(prefSectors);

    for (std::size_t i = 0; i < requests.size(); ++i) {
        const SectorId targetSec = prefSectors[i % prefSectors.size()];
        GridCoord bestCell{-1, -1};
        float bestScore = -1e9f;

        for (int pass = 0; pass < 3 && bestCell.x < 0; ++pass) {
            const float minWorldDist = (pass == 0) ? 22.0f : 18.2f;
            const bool strictSector = (pass == 0);

            for (int gz = 1; gz < map.height - 1; ++gz) {
                for (int gx = 1; gx < map.width - 1; ++gx) {
                    const CellType ct = map.cellAt(gx, gz);
                    if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                        continue;
                    }
                    const std::size_t idx = cellIndex(gx, gz, map.width);
                    if (bfsDist[idx] < 0) {
                        continue;
                    }
                    if (strictSector && map.getSector(gx, gz) != targetSec) {
                        continue;
                    }
                    const RoomInfo* room = map.findRoomAt(gx, gz);
                    if (pass < 2 && room != nullptr && (room->isSpawn || room->isExit)) {
                        continue;
                    }

                    const glm::vec3 worldPos = tileToWorld(gx, gz, 0.0f);
                    const float dSpawn = distXZ(worldPos, map.spawnPos);
                    if (dSpawn < minWorldDist) {
                        continue;
                    }

                    float minMonsterDist = 1000.0f;
                    bool exactDup = false;
                    for (const auto& existing : map.monsterSpawnCells) {
                        if (existing.cell.x == gx && existing.cell.z == gz) {
                            exactDup = true;
                            break;
                        }
                        minMonsterDist = std::min(minMonsterDist, distXZ(worldPos, existing.pos));
                    }
                    if (exactDup) {
                        continue;
                    }
                    if (pass == 0 && minMonsterDist < 12.0f) {
                        continue;
                    }

                    float score = std::min(dSpawn, 45.0f) * 0.8f +
                                  std::min(minMonsterDist, 30.0f) * 1.2f +
                                  static_cast<float>(countWalkableNeighbors(map, gx, gz)) * 4.0f +
                                  rng.rangeFloat(0.0f, 5.0f);
                    if (score > bestScore) {
                        bestScore = score;
                        bestCell = GridCoord{gx, gz};
                    }
                }
            }
        }

        if (bestCell.x >= 0) {
            map.monsterSpawnCells.push_back(MonsterSpawnPoint{
                requests[i].type,
                bestCell,
                tileToWorld(bestCell, 0.0f),
                requests[i].wave
            });
        }
    }

    // Build patrol waypoints covering room centers and major corridor junctions across all sectors.
    for (const auto& room : map.rooms) {
        if (room.isSpawn) {
            continue;
        }
        const GridCoord c = room.center();
        if (map.isWalkable(c) && bfsDist[cellIndex(c.x, c.z, map.width)] >= 0) {
            map.patrolWaypoints.push_back(c);
        }
    }
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            if (countWalkableNeighbors(map, gx, gz) < 3) {
                continue;
            }
            if (bfsDist[cellIndex(gx, gz, map.width)] < 0) {
                continue;
            }
            const GridCoord c{gx, gz};
            bool tooClose = false;
            for (const auto& wp : map.patrolWaypoints) {
                if (manhattanDist(wp, c) < 4) {
                    tooClose = true;
                    break;
                }
            }
            if (!tooClose) {
                map.patrolWaypoints.push_back(c);
            }
        }
    }
}

void placeLightsAndProps(BunkerMap& map, Rng& rng) {
    // 1. Ceiling lights in rooms
    for (const auto& room : map.rooms) {
        const glm::vec3 center = tileToWorld(room.center(), WALL_HEIGHT - 0.14f);
        if (room.isSpawn) {
            map.ceilingLights.push_back(CeilingLight{
                center, glm::vec3(0.76f, 0.84f, 0.78f), 0.90f, false, 0.0f, false
            });
        } else if (room.isExit) {
            map.ceilingLights.push_back(CeilingLight{
                center, glm::vec3(0.95f, 0.24f, 0.16f), 0.95f, true, rng.rangeFloat(0.0f, TWO_PI), true
            });
        } else {
            const bool flick = rng.chance(0.30f);
            map.ceilingLights.push_back(CeilingLight{
                center, glm::vec3(0.64f, 0.76f, 0.70f), 0.65f, flick, rng.rangeFloat(0.0f, TWO_PI), false
            });
        }
    }

    // 2. Flickering red emergency lights at corridor junctions & sparse dim corridor lights
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            const int deg = countWalkableNeighbors(map, gx, gz);
            if (deg < 3) {
                continue;
            }
            const glm::vec3 pos = tileToWorld(gx, gz, WALL_HEIGHT - 0.14f);
            bool tooClose = false;
            for (const auto& l : map.ceilingLights) {
                if (distXZ(l.pos, pos) < TILE_SIZE * 3.5f) {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose) {
                continue;
            }
            const bool emergency = rng.chance(0.65f);
            if (emergency) {
                map.ceilingLights.push_back(CeilingLight{
                    pos, glm::vec3(0.96f, 0.14f, 0.10f), 0.85f, true, rng.rangeFloat(0.0f, TWO_PI), true
                });
            } else {
                map.ceilingLights.push_back(CeilingLight{
                    pos, glm::vec3(0.60f, 0.72f, 0.66f), 0.52f, rng.chance(0.40f),
                    rng.rangeFloat(0.0f, TWO_PI), false
                });
            }
        }
    }

    // 3. Sector wall signs near junctions and sector boundaries
    std::vector<GridCoord> signCells;
    auto canPlaceSignAt = [&](GridCoord c) {
        for (const auto& prev : signCells) {
            if (manhattanDist(prev, c) < 4) {
                return false;
            }
        }
        return true;
    };

    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            const GridCoord c{gx, gz};
            const SectorId sec = map.getSector(c);
            bool nearBorderOrJunction = (countWalkableNeighbors(map, gx, gz) >= 3);
            for (int d = 0; d < 4 && !nearBorderOrJunction; ++d) {
                const int nx = gx + kDirX[d];
                const int nz = gz + kDirZ[d];
                if (map.isWalkable(nx, nz) && map.getSector(nx, nz) != sec) {
                    nearBorderOrJunction = true;
                }
            }
            if (!nearBorderOrJunction || !canPlaceSignAt(c)) {
                continue;
            }

            // Find an adjacent wall face that isn't hosting a locker
            bool lockerHere = false;
            for (const auto& l : map.lockers) {
                if (l.cell == c) {
                    lockerHere = true;
                    break;
                }
            }
            if (lockerHere) {
                continue;
            }

            for (int d = 0; d < 4; ++d) {
                if (!map.isWall(gx + kDirX[d], gz + kDirZ[d])) {
                    continue;
                }
                const glm::vec3 wallDir(static_cast<float>(kDirX[d]), 0.0f, static_cast<float>(kDirZ[d]));
                const glm::vec3 normal = -wallDir;
                const glm::vec3 pos = tileToWorld(gx, gz, 2.05f) + wallDir * (TILE_SIZE * 0.5f - 0.03f);
                const float yaw = std::atan2(normal.x, normal.z);
                map.props.push_back(PropPlacement{
                    PropType::SectorSign,
                    pos,
                    normal,
                    yaw,
                    glm::vec3(1.1f, 0.45f, 0.05f),
                    sec
                });
                signCells.push_back(c);
                break;
            }
        }
    }

    // 4. Exit sign mounted above the airlock backing wall
    {
        const glm::vec3 wallDir = -map.exitFacingDir;
        const glm::vec3 pos = tileToWorld(map.exitCell, 2.45f) + wallDir * (TILE_SIZE * 0.5f - 0.03f);
        const float yaw = std::atan2(map.exitFacingDir.x, map.exitFacingDir.z);
        map.props.push_back(PropPlacement{
            PropType::ExitSign,
            pos,
            map.exitFacingDir,
            yaw,
            glm::vec3(1.2f, 0.45f, 0.05f),
            map.getSector(map.exitCell)
        });
    }

    // 5. Server racks & pillars in side rooms
    auto cellBlockedForProp = [&](GridCoord c) {
        if (c == map.spawnCell || c == map.exitCell) return true;
        for (const auto& l : map.lockers) {
            if (l.cell == c) return true;
        }
        for (const auto& it : map.itemSpawns) {
            if (it.cell == c) return true;
        }
        for (int d = 0; d < 4; ++d) {
            if (map.cellAt(c.x + kDirX[d], c.z + kDirZ[d]) == CellType::Doorway) {
                return true;
            }
        }
        return false;
    };

    for (const auto& room : map.rooms) {
        if (room.isSpawn || room.isExit) {
            continue;
        }
        int racksPlaced = 0;
        for (int gz = room.z; gz < room.z + room.h && racksPlaced < 2; ++gz) {
            for (int gx = room.x; gx < room.x + room.w && racksPlaced < 2; ++gx) {
                const GridCoord c{gx, gz};
                if (cellBlockedForProp(c)) {
                    continue;
                }
                for (int d = 0; d < 4; ++d) {
                    if (!map.isWall(gx + kDirX[d], gz + kDirZ[d])) {
                        continue;
                    }
                    if (!rng.chance(0.45f)) {
                        continue;
                    }
                    const glm::vec3 wallDir(static_cast<float>(kDirX[d]), 0.0f, static_cast<float>(kDirZ[d]));
                    const glm::vec3 normal = -wallDir;
                    const glm::vec3 pos = tileToWorld(gx, gz, 0.0f) + wallDir * (TILE_SIZE * 0.5f - 0.34f);
                    const float yaw = std::atan2(normal.x, normal.z);
                    map.props.push_back(PropPlacement{
                        PropType::ServerRack,
                        pos,
                        normal,
                        yaw,
                        glm::vec3(0.90f, 2.25f, 0.62f),
                        room.sector
                    });
                    ++racksPlaced;
                    break;
                }
            }
        }

        // Decorative corner pillars in larger rooms
        if (room.w >= 5 || room.h >= 5) {
            const GridCoord center = room.center();
            const glm::vec3 cPos = tileToWorld(center, 0.0f);
            const float off = TILE_SIZE * 0.85f;
            for (float sx : {-1.0f, 1.0f}) {
                for (float sz : {-1.0f, 1.0f}) {
                    if (rng.chance(0.50f)) {
                        map.props.push_back(PropPlacement{
                            PropType::Pillar,
                            glm::vec3(cPos.x + sx * off, 0.0f, cPos.z + sz * off),
                            glm::vec3(0.0f, 0.0f, 1.0f),
                            0.0f,
                            glm::vec3(0.32f, WALL_HEIGHT, 0.32f),
                            room.sector
                        });
                    }
                }
            }
        }
    }

    // 6. Ceiling pipes along straight corridor segments
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            const bool nsCorridor = map.isWalkable(gx, gz - 1) && map.isWalkable(gx, gz + 1) &&
                                    map.isWall(gx - 1, gz) && map.isWall(gx + 1, gz);
            const bool ewCorridor = map.isWalkable(gx - 1, gz) && map.isWalkable(gx + 1, gz) &&
                                    map.isWall(gx, gz - 1) && map.isWall(gx, gz + 1);
            if (!nsCorridor && !ewCorridor) {
                continue;
            }
            if ((gx + gz) % 2 != 0) {
                continue;
            }
            const float yaw = nsCorridor ? 0.0f : HALF_PI;
            const glm::vec3 offset = nsCorridor ? glm::vec3(0.85f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 0.85f);
            map.props.push_back(PropPlacement{
                PropType::CeilingPipe,
                tileToWorld(gx, gz, WALL_HEIGHT - 0.22f) + offset,
                glm::vec3(0.0f, -1.0f, 0.0f),
                yaw,
                glm::vec3(0.16f, 0.16f, TILE_SIZE),
                map.getSector(gx, gz)
            });
        }
    }
}

void ensureFullReachability(BunkerMap& map) {
    // Safety net: verify BFS reaches exit, all items, all monsters, and all lockers from spawn.
    // Carve an L-bridge toward spawn if anything were ever disconnected.
    auto bridgeToReachable = [&](GridCoord target, const std::vector<int>& dist) {
        if (!map.inBounds(target) || dist[cellIndex(target.x, target.z, map.width)] >= 0) {
            return;
        }
        GridCoord cur = target;
        while (cur != map.spawnCell) {
            if (cur.x != map.spawnCell.x) {
                cur.x += (map.spawnCell.x > cur.x) ? 1 : -1;
            } else if (cur.z != map.spawnCell.z) {
                cur.z += (map.spawnCell.z > cur.z) ? 1 : -1;
            }
            if (map.isWall(cur)) {
                map.setCell(cur, CellType::Floor);
            }
            if (dist[cellIndex(cur.x, cur.z, map.width)] >= 0) {
                break;
            }
        }
    };

    std::vector<int> dist = computeBfsDistances(map, map.spawnCell);
    bool repaired = false;
    auto checkAndRepair = [&](GridCoord c) {
        if (map.inBounds(c) && dist[cellIndex(c.x, c.z, map.width)] < 0) {
            bridgeToReachable(c, dist);
            repaired = true;
        }
    };

    checkAndRepair(map.exitCell);
    for (const auto& item : map.itemSpawns) checkAndRepair(item.cell);
    for (const auto& ms : map.monsterSpawnCells) checkAndRepair(ms.cell);
    for (const auto& l : map.lockers) checkAndRepair(l.cell);
    for (const auto& d : map.doors) checkAndRepair(d.cell);

    if (repaired) {
        map.rebuildDoorLookup();
    }
}

int dirIndexFromVecXZ(const glm::vec3& v) noexcept {
    if (std::abs(v.x) > std::abs(v.z)) {
        return (v.x > 0.0f) ? 1 : 3;
    }
    return (v.z > 0.0f) ? 2 : 0;
}

void placeEnvironmentalLore(BunkerMap& map, uint64_t seed) {
    map.loreClues.clear();
    map.loreGraffiti.clear();
    map.loreVisualProps.clear();

    if (map.width <= 2 || map.height <= 2 || map.cells.empty()) {
        return;
    }

    // Separate derived RNG guarantees ZERO perturbation to existing bunker layout/spawns!
    Rng loreRng(seed ^ 0x4C4F524553454330ULL);

    const std::size_t total = static_cast<std::size_t>(map.width * map.height);

    auto inVault = [&](int gx, int gz) noexcept -> bool {
        const RoomInfo* r = map.findRoomAt(gx, gz);
        return (r != nullptr && r->isVault);
    };
    auto isVaultDoorCell = [&](int gx, int gz) noexcept -> bool {
        const int doorId = map.findDoorAt(gx, gz);
        if (doorId < 0) {
            return false;
        }
        const DoorData* d = map.getDoor(doorId);
        return (d != nullptr && d->isVaultDoor);
    };

    // BFS reachability from spawnCell (excluding locked Co-op vaults so every clue is accessible).
    std::vector<int> bfs(total, -1);
    if (map.isWalkable(map.spawnCell)) {
        std::queue<GridCoord> q;
        bfs[cellIndex(map.spawnCell.x, map.spawnCell.z, map.width)] = 0;
        q.push(map.spawnCell);
        while (!q.empty()) {
            const GridCoord cur = q.front();
            q.pop();
            const int curDist = bfs[cellIndex(cur.x, cur.z, map.width)];
            for (int d = 0; d < 4; ++d) {
                const int nx = cur.x + kDirX[d];
                const int nz = cur.z + kDirZ[d];
                if (!map.isWalkable(nx, nz)) {
                    continue;
                }
                if (map.isCoop && (inVault(nx, nz) || isVaultDoorCell(nx, nz))) {
                    continue;
                }
                const std::size_t nIdx = cellIndex(nx, nz, map.width);
                if (bfs[nIdx] < 0) {
                    bfs[nIdx] = curDist + 1;
                    q.push(GridCoord{nx, nz});
                }
            }
        }
    }

    // Track already-used wall faces (cellIdx * 4 + wallDirIdx) so nothing overlaps lockers/signs/racks.
    std::vector<uint8_t> wallFaceUsed(total * 4u, 0);
    auto markWallUsed = [&](GridCoord c, int dirIdx) {
        if (map.inBounds(c) && dirIdx >= 0 && dirIdx < 4) {
            wallFaceUsed[cellIndex(c.x, c.z, map.width) * 4u + static_cast<std::size_t>(dirIdx)] = 1;
        }
    };
    auto isWallUsed = [&](GridCoord c, int dirIdx) noexcept -> bool {
        if (!map.inBounds(c) || dirIdx < 0 || dirIdx >= 4) {
            return true;
        }
        return wallFaceUsed[cellIndex(c.x, c.z, map.width) * 4u + static_cast<std::size_t>(dirIdx)] != 0;
    };

    // Track cells occupied by major gameplay objects (spawn, exit, doors, items, lockers, consoles).
    std::vector<uint8_t> cellHasMajor(total, 0);
    std::vector<uint8_t> cellHasLocker(total, 0);
    auto markMajor = [&](GridCoord c) {
        if (map.inBounds(c)) {
            cellHasMajor[cellIndex(c.x, c.z, map.width)] = 1;
        }
    };

    markMajor(map.spawnCell);
    if (map.isCoop) {
        markMajor(map.coopSpawnCell2);
    }
    markMajor(map.exitCell);
    markWallUsed(map.exitCell, dirIndexFromVecXZ(-map.exitFacingDir));

    for (const auto& door : map.doors) {
        markMajor(door.cell);
    }
    for (const auto& item : map.itemSpawns) {
        markMajor(item.cell);
    }
    for (const auto& dc : map.dualConsoles) {
        markMajor(dc.cellA);
        markMajor(dc.cellB);
    }
    for (const auto& locker : map.lockers) {
        markMajor(locker.cell);
        if (map.inBounds(locker.cell)) {
            cellHasLocker[cellIndex(locker.cell.x, locker.cell.z, map.width)] = 1;
        }
        markWallUsed(locker.cell, dirIndexFromVecXZ(-locker.facingDir));
    }
    for (const auto& prop : map.props) {
        if (prop.type == PropType::SectorSign ||
            prop.type == PropType::ExitSign ||
            prop.type == PropType::ServerRack) {
            const GridCoord c = worldToTile(prop.pos);
            markWallUsed(c, dirIndexFromVecXZ(-prop.normal));
        }
    }

    auto touchesDoorway = [&](GridCoord c) noexcept -> bool {
        if (map.cellAt(c) == CellType::Doorway) {
            return true;
        }
        for (int d = 0; d < 4; ++d) {
            if (map.cellAt(c.x + kDirX[d], c.z + kDirZ[d]) == CellType::Doorway) {
                return true;
            }
        }
        return false;
    };

    std::vector<GridCoord> placedLoreCells;
    auto minDistToPlacedLore = [&](GridCoord c) noexcept -> int {
        int best = 999;
        for (const auto& p : placedLoreCells) {
            best = std::min(best, manhattanDist(c, p));
        }
        return best;
    };

    // -------------------------------------------------------------------------
    // A. Wall Graffiti Decals (3-6 per run, zero duplicates, eye-level walls)
    // -------------------------------------------------------------------------
    int targetGraffiti = 4;
    if (!map.isCoop) {
        targetGraffiti = (map.difficulty == Difficulty::Small) ? 3
                       : (map.difficulty == Difficulty::Medium) ? 4 : 5;
    } else {
        targetGraffiti = (map.difficulty == Difficulty::Small) ? 4
                       : (map.difficulty == Difficulty::Medium) ? 5 : 6;
    }

    std::vector<LoreGraffitiType> graffitiPool = {
        LoreGraffitiType::DontAnswer,
        LoreGraffitiType::TallyMarks,
        LoreGraffitiType::NotHisVoice,
        LoreGraffitiType::NoExit,
        LoreGraffitiType::TwoSignatures,
        LoreGraffitiType::CountSteps
    };
    loreRng.shuffle(graffitiPool);
    if (map.isCoop) {
        // Prioritize Co-op-resonant decals ("NICHT SEINE STIMME", "2 REIN / 3 RAUS") first.
        auto hoist = [&](LoreGraffitiType t) {
            auto it = std::find(graffitiPool.begin(), graffitiPool.end(), t);
            if (it != graffitiPool.end()) {
                std::rotate(graffitiPool.begin(), it, it + 1);
            }
        };
        hoist(LoreGraffitiType::TwoSignatures);
        hoist(LoreGraffitiType::NotHisVoice);
    }

    const int graffitiCount = std::min<int>(targetGraffiti, static_cast<int>(graffitiPool.size()));
    for (int gi = 0; gi < graffitiCount; ++gi) {
        const LoreGraffitiType gType = graffitiPool[static_cast<std::size_t>(gi)];
        GridCoord bestCell{-1, -1};
        int bestDir = -1;
        float bestScore = -1e9f;

        for (int pass = 0; pass < 3 && bestCell.x < 0; ++pass) {
            const int minSpacing = (pass == 0) ? 4 : ((pass == 1) ? 2 : 1);
            for (int gz = 1; gz < map.height - 1; ++gz) {
                for (int gx = 1; gx < map.width - 1; ++gx) {
                    const CellType ct = map.cellAt(gx, gz);
                    if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                        continue;
                    }
                    const std::size_t idx = cellIndex(gx, gz, map.width);
                    if (bfs[idx] < 0) {
                        continue;
                    }
                    if (map.isCoop && inVault(gx, gz)) {
                        continue;
                    }
                    const GridCoord c{gx, gz};
                    if (c == map.spawnCell || c == map.exitCell ||
                        (map.isCoop && c == map.coopSpawnCell2)) {
                        continue;
                    }
                    if (pass < 2 && (cellHasLocker[idx] || touchesDoorway(c))) {
                        continue;
                    }
                    if (minDistToPlacedLore(c) < minSpacing) {
                        continue;
                    }

                    const int deg = countWalkableNeighbors(map, gx, gz);
                    const SectorId sec = map.getSector(c);
                    const int distExit = manhattanDist(c, map.exitCell);

                    for (int d = 0; d < 4; ++d) {
                        if (!map.isWall(gx + kDirX[d], gz + kDirZ[d]) || isWallUsed(c, d)) {
                            continue;
                        }
                        float score = 10.0f + loreRng.rangeFloat(0.0f, 8.0f);
                        // Prefer wall visible from open floor opposite it
                        if (map.isWalkable(gx - kDirX[d], gz - kDirZ[d])) {
                            score += 6.0f;
                        }

                        switch (gType) {
                            case LoreGraffitiType::DontAnswer:
                                if (deg >= 2 && ct == CellType::Floor) score += 10.0f;
                                break;
                            case LoreGraffitiType::TallyMarks:
                                if (deg == 1) score += 18.0f;
                                if (sec == SectorId::SectorA) score += 12.0f;
                                break;
                            case LoreGraffitiType::NotHisVoice:
                                if (ct == CellType::Floor && deg >= 3) score += 15.0f;
                                else if (ct == CellType::Floor) score += 8.0f;
                                break;
                            case LoreGraffitiType::NoExit:
                                if (sec == SectorId::SectorB || sec == SectorId::SectorC) score += 10.0f;
                                score += std::max(0.0f, 18.0f - static_cast<float>(distExit));
                                break;
                            case LoreGraffitiType::TwoSignatures:
                                if (sec == SectorId::SectorA || sec == SectorId::SectorC) score += 10.0f;
                                for (const auto& dc : map.dualConsoles) {
                                    const int dDc = manhattanDist(c, dc.cellA);
                                    if (dDc >= 2 && dDc <= 7) {
                                        score += 18.0f;
                                    }
                                }
                                break;
                            case LoreGraffitiType::CountSteps:
                                if (ct == CellType::Floor && deg == 2) score += 12.0f;
                                if (sec == SectorId::SectorC || sec == SectorId::SectorD) score += 12.0f;
                                break;
                        }

                        if (score > bestScore) {
                            bestScore = score;
                            bestCell = c;
                            bestDir = d;
                        }
                    }
                }
            }
        }

        if (bestCell.x >= 0 && bestDir >= 0) {
            const glm::vec3 wallDir(static_cast<float>(kDirX[bestDir]), 0.0f, static_cast<float>(kDirZ[bestDir]));
            const glm::vec3 normal = -wallDir;
            const bool isWide = (gType == LoreGraffitiType::DontAnswer ||
                                 gType == LoreGraffitiType::CountSteps);
            const float decalW = isWide ? 1.32f : 1.16f;
            const float decalH = isWide ? 0.66f : 1.16f;
            const float eyeY = loreRng.rangeFloat(1.48f, 1.62f);

            LoreGraffitiData g;
            g.type = gType;
            g.pos = tileToWorld(bestCell, eyeY) + wallDir * (TILE_SIZE * 0.5f - 0.025f);
            g.normal = normal;
            g.yaw = std::atan2(normal.x, normal.z);
            g.width = decalW;
            g.height = decalH;
            g.sector = map.getSector(bestCell);

            map.loreGraffiti.push_back(g);
            markWallUsed(bestCell, bestDir);
            placedLoreCells.push_back(bestCell);
        }
    }

    // -------------------------------------------------------------------------
    // B. Optional Inspectable Micro-Clues (4-7 per run, distinct clueIndex)
    // -------------------------------------------------------------------------
    int targetClues = 5;
    int minCoopOnly = 0;
    if (!map.isCoop) {
        targetClues = (map.difficulty == Difficulty::Small) ? 4
                    : (map.difficulty == Difficulty::Medium) ? 5 : 6;
    } else {
        targetClues = (map.difficulty == Difficulty::Small) ? 5
                    : (map.difficulty == Difficulty::Medium) ? 6 : 7;
        minCoopOnly = (map.difficulty == Difficulty::Small) ? 1
                    : (map.difficulty == Difficulty::Medium) ? 2 : 3;
    }

    std::vector<uint8_t> generalClueIds;
    std::vector<uint8_t> coopClueIds;
    for (std::size_t i = 0; i < LORE_CLUE_CATALOG_COUNT; ++i) {
        if (LORE_CLUE_CATALOG[i].isCoopOnly) {
            coopClueIds.push_back(LORE_CLUE_CATALOG[i].id);
        } else {
            generalClueIds.push_back(LORE_CLUE_CATALOG[i].id);
        }
    }
    loreRng.shuffle(generalClueIds);
    loreRng.shuffle(coopClueIds);

    std::vector<uint8_t> selectedClueIds;
    selectedClueIds.reserve(static_cast<std::size_t>(targetClues));
    if (map.isCoop) {
        const int takeCoop = std::min<int>(minCoopOnly, static_cast<int>(coopClueIds.size()));
        for (int i = 0; i < takeCoop; ++i) {
            selectedClueIds.push_back(coopClueIds[static_cast<std::size_t>(i)]);
        }
    }
    for (uint8_t gid : generalClueIds) {
        if (static_cast<int>(selectedClueIds.size()) >= targetClues) {
            break;
        }
        selectedClueIds.push_back(gid);
    }

    for (uint8_t clueIdx : selectedClueIds) {
        const LoreClueEntry& entry = getLoreClueEntry(clueIdx);
        GridCoord bestCell{-1, -1};
        int bestDir = -1;
        float bestScore = -1e9f;

        const bool isWallProp = (entry.propType == LorePropType::BrokenTerminal ||
                                 entry.propType == LorePropType::LockerScratch);

        for (int pass = 0; pass < 3 && bestCell.x < 0; ++pass) {
            const bool strictSector = (pass == 0 && !entry.preferAnySector);
            const int minSpacing = (pass == 0) ? 3 : ((pass == 1) ? 2 : 1);

            for (int gz = 1; gz < map.height - 1; ++gz) {
                for (int gx = 1; gx < map.width - 1; ++gx) {
                    const CellType ct = map.cellAt(gx, gz);
                    if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                        continue;
                    }
                    const std::size_t idx = cellIndex(gx, gz, map.width);
                    if (bfs[idx] < 0) {
                        continue;
                    }
                    if (map.isCoop && inVault(gx, gz)) {
                        continue;
                    }
                    const GridCoord c{gx, gz};
                    if (c == map.spawnCell || c == map.exitCell ||
                        (map.isCoop && c == map.coopSpawnCell2)) {
                        continue;
                    }
                    const RoomInfo* room = map.findRoomAt(gx, gz);
                    if (pass < 2 && room != nullptr && (room->isExit || room->isVault)) {
                        continue;
                    }
                    const SectorId sec = map.getSector(c);
                    if (strictSector && sec != entry.preferredSector) {
                        continue;
                    }
                    if (minDistToPlacedLore(c) < minSpacing) {
                        continue;
                    }

                    if (isWallProp) {
                        if (entry.propType == LorePropType::BrokenTerminal && pass < 2 &&
                            (cellHasLocker[idx] || touchesDoorway(c))) {
                            continue;
                        }

                        int nearestLockerDist = 999;
                        if (entry.propType == LorePropType::LockerScratch) {
                            for (const auto& l : map.lockers) {
                                nearestLockerDist = std::min(nearestLockerDist, manhattanDist(c, l.cell));
                            }
                        }

                        for (int d = 0; d < 4; ++d) {
                            if (!map.isWall(gx + kDirX[d], gz + kDirZ[d]) || isWallUsed(c, d)) {
                                continue;
                            }
                            float score = 10.0f + loreRng.rangeFloat(0.0f, 6.0f);
                            if (entry.propType == LorePropType::BrokenTerminal) {
                                if (ct == CellType::RoomFloor) score += 22.0f;
                                if (room != nullptr && !room->isSpawn) score += 6.0f;
                                if (!cellHasMajor[idx]) score += 8.0f;
                            } else {
                                // LockerScratch: strongly prefer adjacent to/beside a locker (without overlapping locker front!)
                                if (nearestLockerDist == 1) {
                                    score += 28.0f;
                                } else if (nearestLockerDist == 0) {
                                    score += 22.0f; // Perpendicular side wall in a corner locker cell!
                                } else if (nearestLockerDist == 2) {
                                    score += 14.0f;
                                } else if (countWalkableNeighbors(map, gx, gz) == 1) {
                                    score += 10.0f; // Dead-end alcove fallback
                                }
                                if (touchesDoorway(c)) {
                                    score -= 10.0f;
                                }
                            }
                            if (score > bestScore) {
                                bestScore = score;
                                bestCell = c;
                                bestDir = d;
                            }
                        }
                    } else {
                        // Floor prop (CassetteTape, IdBadge)
                        if (pass < 2 && (cellHasMajor[idx] || touchesDoorway(c))) {
                            continue;
                        }
                        if (cellHasMajor[idx] && pass == 2) {
                            continue;
                        }

                        // Find an adjacent wall to tuck slightly off-center (optional)
                        int adjWallDir = -1;
                        int wallCount = 0;
                        for (int d = 0; d < 4; ++d) {
                            if (map.isWall(gx + kDirX[d], gz + kDirZ[d])) {
                                if (adjWallDir < 0 || loreRng.chance(0.4f)) {
                                    adjWallDir = d;
                                }
                                ++wallCount;
                            }
                        }

                        float score = 10.0f + loreRng.rangeFloat(0.0f, 8.0f);
                        if (ct == CellType::RoomFloor) score += 12.0f;
                        if (wallCount >= 1) score += 6.0f;
                        if (wallCount == 2) score += 5.0f; // Corner!
                        if (countWalkableNeighbors(map, gx, gz) == 1) score += 8.0f;

                        if (score > bestScore) {
                            bestScore = score;
                            bestCell = c;
                            bestDir = adjWallDir;
                        }
                    }
                }
            }
        }

        if (bestCell.x >= 0) {
            LoreClueData clue;
            clue.id = static_cast<int>(map.loreClues.size());
            clue.clueIndex = entry.id;
            clue.propType = entry.propType;
            clue.cell = bestCell;
            clue.sector = map.getSector(bestCell);

            if (entry.propType == LorePropType::BrokenTerminal && bestDir >= 0) {
                const glm::vec3 wallDir(static_cast<float>(kDirX[bestDir]), 0.0f, static_cast<float>(kDirZ[bestDir]));
                clue.normal = -wallDir;
                clue.pos = tileToWorld(bestCell, 1.35f) + wallDir * (TILE_SIZE * 0.5f - 0.12f);
                clue.yaw = std::atan2(clue.normal.x, clue.normal.z);
                markWallUsed(bestCell, bestDir);
            } else if (entry.propType == LorePropType::LockerScratch && bestDir >= 0) {
                const glm::vec3 wallDir(static_cast<float>(kDirX[bestDir]), 0.0f, static_cast<float>(kDirZ[bestDir]));
                clue.normal = -wallDir;
                clue.pos = tileToWorld(bestCell, 1.30f) + wallDir * (TILE_SIZE * 0.5f - 0.025f);
                clue.yaw = std::atan2(clue.normal.x, clue.normal.z);
                markWallUsed(bestCell, bestDir);
            } else {
                // Floor placement (CassetteTape / IdBadge): cleanly tucked off-center toward wall/corner
                glm::vec3 offset(0.0f);
                if (bestDir >= 0) {
                    const glm::vec3 wallDir(static_cast<float>(kDirX[bestDir]), 0.0f, static_cast<float>(kDirZ[bestDir]));
                    const glm::vec3 tangent(-wallDir.z, 0.0f, wallDir.x);
                    offset = wallDir * loreRng.rangeFloat(0.55f, 0.85f) +
                             tangent * loreRng.rangeFloat(-0.45f, 0.45f);
                } else {
                    const float ang = loreRng.rangeFloat(0.0f, TWO_PI);
                    const float rad = loreRng.rangeFloat(0.35f, 0.65f);
                    offset = glm::vec3(std::cos(ang) * rad, 0.0f, std::sin(ang) * rad);
                }
                clue.pos = tileToWorld(bestCell, 0.0f) + offset;
                clue.normal = glm::vec3(0.0f, 1.0f, 0.0f);
                clue.yaw = loreRng.rangeFloat(0.0f, TWO_PI);
            }

            map.loreClues.push_back(clue);
            placedLoreCells.push_back(bestCell);
        }
    }

    // -------------------------------------------------------------------------
    // C. Pure-Visual Easter-Egg Props (4-6 per run: CrackedVisor, OilRustStain, DeadGlowstick)
    // -------------------------------------------------------------------------
    std::vector<LoreVisualPropType> visualPlan;
    if (!map.isCoop) {
        if (map.difficulty == Difficulty::Small) {
            visualPlan = {
                LoreVisualPropType::CrackedVisor,
                LoreVisualPropType::OilRustStain,
                LoreVisualPropType::DeadGlowstick,
                LoreVisualPropType::DeadGlowstick
            };
        } else {
            visualPlan = {
                LoreVisualPropType::CrackedVisor,
                LoreVisualPropType::CrackedVisor,
                LoreVisualPropType::OilRustStain,
                LoreVisualPropType::OilRustStain,
                LoreVisualPropType::DeadGlowstick,
                LoreVisualPropType::DeadGlowstick
            };
        }
    } else {
        if (map.difficulty == Difficulty::Small) {
            visualPlan = {
                LoreVisualPropType::CrackedVisor,
                LoreVisualPropType::OilRustStain,
                LoreVisualPropType::OilRustStain,
                LoreVisualPropType::DeadGlowstick,
                LoreVisualPropType::DeadGlowstick
            };
        } else {
            visualPlan = {
                LoreVisualPropType::CrackedVisor,
                LoreVisualPropType::CrackedVisor,
                LoreVisualPropType::OilRustStain,
                LoreVisualPropType::OilRustStain,
                LoreVisualPropType::DeadGlowstick,
                LoreVisualPropType::DeadGlowstick
            };
        }
    }

    for (LoreVisualPropType vType : visualPlan) {
        GridCoord bestCell{-1, -1};
        int bestDir = -1;
        float bestScore = -1e9f;

        for (int pass = 0; pass < 3 && bestCell.x < 0; ++pass) {
            const int minSpacing = (pass == 0) ? 3 : ((pass == 1) ? 2 : 1);

            for (int gz = 1; gz < map.height - 1; ++gz) {
                for (int gx = 1; gx < map.width - 1; ++gx) {
                    const CellType ct = map.cellAt(gx, gz);
                    if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                        continue;
                    }
                    const std::size_t idx = cellIndex(gx, gz, map.width);
                    if (bfs[idx] < 0) {
                        continue;
                    }
                    if (map.isCoop && inVault(gx, gz)) {
                        continue;
                    }
                    const GridCoord c{gx, gz};
                    if (c == map.spawnCell || c == map.exitCell ||
                        (map.isCoop && c == map.coopSpawnCell2)) {
                        continue;
                    }
                    if (minDistToPlacedLore(c) < minSpacing) {
                        continue;
                    }

                    const SectorId sec = map.getSector(c);
                    const int deg = countWalkableNeighbors(map, gx, gz);

                    if (vType == LoreVisualPropType::OilRustStain) {
                        if (pass < 2 && (cellHasMajor[idx] || touchesDoorway(c))) {
                            continue;
                        }
                        for (int d = 0; d < 4; ++d) {
                            if (!map.isWall(gx + kDirX[d], gz + kDirZ[d]) || isWallUsed(c, d)) {
                                continue;
                            }
                            float score = 10.0f + loreRng.rangeFloat(0.0f, 8.0f);
                            if (sec == SectorId::SectorC || sec == SectorId::SectorD) score += 16.0f;
                            if (map.isWalkable(gx - kDirX[d], gz - kDirZ[d])) score += 6.0f;
                            if (score > bestScore) {
                                bestScore = score;
                                bestCell = c;
                                bestDir = d;
                            }
                        }
                    } else {
                        // CrackedVisor or DeadGlowstick (floor corner/dead-end/near-door scatter)
                        if (pass < 2 && cellHasMajor[idx]) {
                            continue;
                        }
                        int adjWallDir = -1;
                        int wallCount = 0;
                        for (int d = 0; d < 4; ++d) {
                            if (map.isWall(gx + kDirX[d], gz + kDirZ[d])) {
                                if (adjWallDir < 0 || loreRng.chance(0.5f)) {
                                    adjWallDir = d;
                                }
                                ++wallCount;
                            }
                        }

                        float score = 10.0f + loreRng.rangeFloat(0.0f, 8.0f);
                        if (vType == LoreVisualPropType::CrackedVisor) {
                            if (sec != SectorId::SectorA) score += 14.0f;
                            if (ct == CellType::RoomFloor && wallCount >= 1) score += 14.0f;
                            if (deg == 1) score += 16.0f;
                            if (wallCount >= 2) score += 8.0f;
                        } else {
                            // DeadGlowstick: T-junctions, dead-ends, corners, near lockers/doors
                            if (deg >= 3) score += 14.0f;
                            if (deg == 1) score += 12.0f;
                            if (touchesDoorway(c)) score += 6.0f;
                            if (wallCount >= 1) score += 5.0f;
                        }

                        if (score > bestScore) {
                            bestScore = score;
                            bestCell = c;
                            bestDir = adjWallDir;
                        }
                    }
                }
            }
        }

        if (bestCell.x >= 0) {
            LoreVisualPropData vp;
            vp.type = vType;
            vp.sector = map.getSector(bestCell);

            if (vType == LoreVisualPropType::OilRustStain && bestDir >= 0) {
                const glm::vec3 wallDir(static_cast<float>(kDirX[bestDir]), 0.0f, static_cast<float>(kDirZ[bestDir]));
                const glm::vec3 normal = -wallDir;
                vp.pos = tileToWorld(bestCell, 0.0f) + wallDir * (TILE_SIZE * 0.5f);
                vp.yaw = std::atan2(normal.x, normal.z);
                markWallUsed(bestCell, bestDir);
            } else {
                glm::vec3 offset(0.0f);
                if (bestDir >= 0) {
                    const glm::vec3 wallDir(static_cast<float>(kDirX[bestDir]), 0.0f, static_cast<float>(kDirZ[bestDir]));
                    const glm::vec3 tangent(-wallDir.z, 0.0f, wallDir.x);
                    offset = wallDir * loreRng.rangeFloat(0.62f, 0.90f) +
                             tangent * loreRng.rangeFloat(-0.48f, 0.48f);
                } else {
                    const float ang = loreRng.rangeFloat(0.0f, TWO_PI);
                    const float rad = loreRng.rangeFloat(0.55f, 0.78f);
                    offset = glm::vec3(std::cos(ang) * rad, 0.0f, std::sin(ang) * rad);
                }
                vp.pos = tileToWorld(bestCell, 0.0f) + offset;
                vp.yaw = loreRng.rangeFloat(0.0f, TWO_PI);
            }

            map.loreVisualProps.push_back(vp);
            placedLoreCells.push_back(bestCell);
        }
    }
}

void placeChallengeBonusSupplies(BunkerMap& map,
                                 uint64_t seed,
                                 const DifficultyConfig& cfg,
                                 ChallengeMode challengeMode) {
    const BalanceProfile profile = getBalanceProfile(challengeMode);
    const int extraBatteries = std::max(
        0, static_cast<int>(std::round(static_cast<float>(cfg.batterySpawns) * profile.bonusBatteryRatio)));
    const int extraGlowsticks = std::max(0, profile.bonusGlowstickPacks);
    if (extraBatteries <= 0 && extraGlowsticks <= 0) {
        return;
    }

    Rng bonusRng(seed ^ 0xBA77E410C0FFEE11ULL);
    const std::size_t total = static_cast<std::size_t>(map.width * map.height);

    auto inVault = [&](int gx, int gz) noexcept -> bool {
        const RoomInfo* r = map.findRoomAt(gx, gz);
        return (r != nullptr && r->isVault);
    };
    auto isVaultDoorCell = [&](int gx, int gz) noexcept -> bool {
        const int doorId = map.findDoorAt(gx, gz);
        if (doorId < 0) {
            return false;
        }
        const DoorData* d = map.getDoor(doorId);
        return (d != nullptr && d->isVaultDoor);
    };

    // Reachability BFS from spawnCell (excluding locked Co-op vaults & vault doors).
    std::vector<int> bfs(total, -1);
    if (map.isWalkable(map.spawnCell)) {
        std::queue<GridCoord> q;
        bfs[cellIndex(map.spawnCell.x, map.spawnCell.z, map.width)] = 0;
        q.push(map.spawnCell);
        while (!q.empty()) {
            const GridCoord cur = q.front();
            q.pop();
            const int curDist = bfs[cellIndex(cur.x, cur.z, map.width)];
            for (int d = 0; d < 4; ++d) {
                const int nx = cur.x + kDirX[d];
                const int nz = cur.z + kDirZ[d];
                if (!map.isWalkable(nx, nz)) {
                    continue;
                }
                if (map.isCoop && (inVault(nx, nz) || isVaultDoorCell(nx, nz))) {
                    continue;
                }
                const std::size_t nIdx = cellIndex(nx, nz, map.width);
                if (bfs[nIdx] < 0) {
                    bfs[nIdx] = curDist + 1;
                    q.push(GridCoord{nx, nz});
                }
            }
        }
    }

    std::vector<uint8_t> occupied(total, 0);
    std::vector<uint8_t> hasLocker(total, 0);
    auto markOccupied = [&](GridCoord c) {
        if (map.inBounds(c)) {
            occupied[cellIndex(c.x, c.z, map.width)] = 1;
        }
    };
    markOccupied(map.spawnCell);
    markOccupied(map.exitCell);
    if (map.isCoop) {
        markOccupied(map.coopSpawnCell2);
    }
    for (const auto& item : map.itemSpawns) {
        markOccupied(item.cell);
    }
    for (const auto& dc : map.dualConsoles) {
        markOccupied(dc.cellA);
        markOccupied(dc.cellB);
    }
    for (const auto& door : map.doors) {
        markOccupied(door.cell);
    }
    for (const auto& locker : map.lockers) {
        if (map.inBounds(locker.cell)) {
            hasLocker[cellIndex(locker.cell.x, locker.cell.z, map.width)] = 1;
        }
    }

    auto placeBonusBatch = [&](ItemType type, int count, int minSpawnBfs) {
        std::vector<SectorId> sectorPool = {
            SectorId::SectorA, SectorId::SectorB, SectorId::SectorC, SectorId::SectorD
        };
        bonusRng.shuffle(sectorPool);

        for (int i = 0; i < count; ++i) {
            const SectorId targetSec = sectorPool[static_cast<std::size_t>(i % 4)];
            GridCoord bestCell{-1, -1};
            float bestScore = -1e9f;

            for (int pass = 0; pass < 3 && bestCell.x < 0; ++pass) {
                const bool strictSector = (pass == 0);
                const int minPickupDist = (pass == 0) ? 3 : ((pass == 1) ? 2 : 1);

                for (int gz = 1; gz < map.height - 1; ++gz) {
                    for (int gx = 1; gx < map.width - 1; ++gx) {
                        const CellType ct = map.cellAt(gx, gz);
                        if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                            continue;
                        }
                        const std::size_t idx = cellIndex(gx, gz, map.width);
                        if (occupied[idx] || bfs[idx] < ((pass < 2) ? minSpawnBfs : 1)) {
                            continue;
                        }
                        if (map.isCoop && inVault(gx, gz)) {
                            continue;
                        }
                        if (strictSector && map.getSector(gx, gz) != targetSec) {
                            continue;
                        }
                        if (pass == 0 && hasLocker[idx]) {
                            continue;
                        }
                        const RoomInfo* room = map.findRoomAt(gx, gz);
                        if (room != nullptr && room->isVault) {
                            continue;
                        }
                        if (pass < 2 && room != nullptr && (room->isSpawn || room->isExit)) {
                            continue;
                        }

                        const GridCoord c{gx, gz};
                        int nearestPickup = 100;
                        for (const auto& item : map.itemSpawns) {
                            nearestPickup = std::min(nearestPickup, manhattanDist(c, item.cell));
                        }
                        if (nearestPickup < minPickupDist) {
                            continue;
                        }

                        float score = static_cast<float>(std::min(nearestPickup, 12)) * 2.0f;
                        if (ct == CellType::RoomFloor) {
                            score += 11.0f;
                        } else if (countWalkableNeighbors(map, gx, gz) == 1) {
                            score += 14.0f;
                        }
                        if (hasLocker[idx]) {
                            score -= 8.0f;
                        }
                        score += bonusRng.rangeFloat(0.0f, 6.0f);

                        if (score > bestScore) {
                            bestScore = score;
                            bestCell = c;
                        }
                    }
                }
            }

            if (bestCell.x >= 0) {
                occupied[cellIndex(bestCell.x, bestCell.z, map.width)] = 1;
                map.itemSpawns.push_back(ItemSpawn{
                    type,
                    bestCell,
                    tileToWorld(bestCell, 0.0f),
                    static_cast<int>(map.getSector(bestCell))
                });
            }
        }
    };

    placeBonusBatch(ItemType::Battery, extraBatteries, 3);
    placeBonusBatch(ItemType::GlowstickPack, extraGlowsticks, 3);
}

// Throwables are appended after every other pickup with their own Rng, so layouts and
// the order of existing items stay identical for a given seed.
void placeThrowableSupplies(BunkerMap& map, uint64_t seed, const DifficultyConfig& cfg) {
    Rng rng(seed ^ 0x7580A81E5EEDULL);
    const std::vector<int> bfs = computeBfsDistances(map, map.spawnCell);

    std::vector<GridCoord> cells;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            const CellType ct = map.cellAt(gx, gz);
            const RoomInfo* room = map.findRoomAt(gx, gz);
            if ((ct != CellType::Floor && ct != CellType::RoomFloor) ||
                bfs[cellIndex(gx, gz, map.width)] < 4 || map.findDoorAt(gx, gz) >= 0 ||
                (room != nullptr && (room->isVault || room->isSpawn || room->isExit))) {
                continue;
            }
            cells.push_back(GridCoord{gx, gz});
        }
    }
    rng.shuffle(cells);

    const int coopBonus = map.isCoop ? 1 : 0;
    const int decoys = ((cfg.difficulty == Difficulty::Small) ? 1 : 2) + coopBonus;
    const int flashbangs = ((cfg.difficulty == Difficulty::Large) ? 2 : 1) + coopBonus;

    int placed = 0;
    for (const GridCoord c : cells) {
        if (placed >= decoys + flashbangs) {
            break;
        }
        const bool crowded =
            std::any_of(map.itemSpawns.begin(), map.itemSpawns.end(),
                        [&](const ItemSpawn& item) { return manhattanDist(c, item.cell) < 3; }) ||
            std::any_of(map.dualConsoles.begin(), map.dualConsoles.end(),
                        [&](const auto& dc) { return dc.cellA == c || dc.cellB == c; });
        if (crowded) {
            continue;
        }
        map.itemSpawns.push_back(ItemSpawn{
            (placed < decoys) ? ItemType::NoiseDecoy : ItemType::Flashbang,
            c,
            tileToWorld(c, 0.0f),
            static_cast<int>(map.getSector(c))
        });
        ++placed;
    }
}

} // namespace

BunkerMap MazeGenerator::generate(uint64_t seed, Difficulty difficulty, ChallengeMode challengeMode) {
    const DifficultyConfig cfg = getDifficultyConfig(difficulty);
    Rng rng(seed);

    BunkerMap map;
    map.seed = seed;
    map.difficulty = difficulty;
    map.resize(cfg.gridWidth, cfg.gridHeight, CellType::Wall);

    // 1. Place Spawn room and diagonally opposite Exit room in opposite corner quadrants.
    const int spawnCorner = rng.rangeInt(0, 3);
    const int maxCornerX = map.width - 4;
    const int maxCornerZ = map.height - 4;

    const std::array<GridCoord, 4> corners = {{
        GridCoord{1, 1},
        GridCoord{maxCornerX, 1},
        GridCoord{1, maxCornerZ},
        GridCoord{maxCornerX, maxCornerZ}
    }};
    const int exitCorner = 3 - spawnCorner;

    const RoomInfo spawnRoom = addRoom(map, corners[static_cast<std::size_t>(spawnCorner)].x,
                                       corners[static_cast<std::size_t>(spawnCorner)].z,
                                       3, 3, true, false);
    const RoomInfo exitRoom = addRoom(map, corners[static_cast<std::size_t>(exitCorner)].x,
                                      corners[static_cast<std::size_t>(exitCorner)].z,
                                      3, 3, false, true);

    map.spawnCell = spawnRoom.center();
    map.spawnPos = tileToWorld(map.spawnCell, 0.0f);

    if (exitRoom.x > map.width / 2) {
        map.exitCell = GridCoord{exitRoom.x + exitRoom.w - 1, exitRoom.z + exitRoom.h / 2};
        map.exitFacingDir = glm::vec3(-1.0f, 0.0f, 0.0f);
    } else {
        map.exitCell = GridCoord{exitRoom.x, exitRoom.z + exitRoom.h / 2};
        map.exitFacingDir = glm::vec3(1.0f, 0.0f, 0.0f);
    }
    map.setCell(map.exitCell, CellType::ExitAirlock);
    map.exitPos = tileToWorld(map.exitCell, 0.0f);

    // 2. Punch side rooms across all 4 sectors.
    const int targetSideRooms = (difficulty == Difficulty::Small) ? 5
                              : (difficulty == Difficulty::Medium) ? 9 : 14;

    auto tryPlaceRoomInBounds = [&](int minX, int maxX, int minZ, int maxZ, bool allowLarge) -> bool {
        for (int attempt = 0; attempt < 50; ++attempt) {
            int rw = 3;
            int rh = 3;
            if (allowLarge && rng.chance(0.35f)) {
                if (rng.chance(0.5f)) {
                    rw = 5;
                } else {
                    rh = 5;
                }
            }
            const int hiX = std::min(maxX, map.width - 1 - rw);
            const int hiZ = std::min(maxZ, map.height - 1 - rh);
            if (hiX < minX || hiZ < minZ) {
                continue;
            }
            // Snap to odd coordinates to align with the corridor lattice.
            int rx = rng.rangeInt(minX, hiX);
            int rz = rng.rangeInt(minZ, hiZ);
            if ((rx & 1) == 0) rx = (rx + 1 <= hiX) ? (rx + 1) : (rx - 1);
            if ((rz & 1) == 0) rz = (rz + 1 <= hiZ) ? (rz + 1) : (rz - 1);
            if (rx < 1 || rz < 1) {
                continue;
            }
            if (canPlaceRoom(map, rx, rz, rw, rh)) {
                addRoom(map, rx, rz, rw, rh, false, false);
                return true;
            }
        }
        return false;
    };

    // First guarantee at least 1 side room in each quadrant where space permits.
    const int midX = map.width / 2;
    const int midZ = map.height / 2;
    tryPlaceRoomInBounds(1, midX - 2, 1, midZ - 2, false);
    tryPlaceRoomInBounds(midX, map.width - 4, 1, midZ - 2, false);
    tryPlaceRoomInBounds(1, midX - 2, midZ, map.height - 4, false);
    tryPlaceRoomInBounds(midX, map.width - 4, midZ, map.height - 4, false);

    // Fill remaining side rooms anywhere in the bunker.
    const bool allowLargeRooms = (difficulty != Difficulty::Small);
    while (static_cast<int>(map.rooms.size()) < targetSideRooms + 2) {
        if (!tryPlaceRoomInBounds(1, map.width - 4, 1, map.height - 4, allowLargeRooms)) {
            break;
        }
    }

    // 3. Carve randomized recursive-backtracker corridors around rooms.
    carveCorridors(map, rng);

    // 4. Connect all rooms & corridor pockets into a single connected graph + extra room exits.
    connectAllRegions(map, rng);

    // 5. Braid ~45% of dead ends into escape loops.
    braidDeadEnds(map, rng);

    // 6. Place security doors at room doorways and strategic corridor chokepoints.
    placeDoors(map, cfg, rng);

    // 7. Place hiding lockers against valid walls facing open floor.
    placeLockers(map, cfg, rng);

    // 8. Compute BFS distance map from spawnCell for guaranteed reachable placements.
    const std::vector<int> bfsDist = computeBfsDistances(map, map.spawnCell);

    // 9. Place Energy Cores in distinct distant sectors + Batteries + Glowstick Packs.
    placeItems(map, cfg, bfsDist, rng);

    // 10. Place well-separated monster spawns (>= 18m from spawn) and patrol waypoints.
    placeMonsterSpawnsAndWaypoints(map, cfg, bfsDist, rng);

    // 11. Place ceiling lights (dim industrial + flickering red emergency) and architectural props.
    placeLightsAndProps(map, rng);

    // 12. Final BFS validation & repair safety net.
    ensureFullReachability(map);

    // 13. Deterministic environmental storytelling pass (separate RNG, zero layout impact).
    placeEnvironmentalLore(map, seed);

    // 14. Deterministic challenge-mode bonus supplies pass (separate RNG; no-op on Nightmare).
    placeChallengeBonusSupplies(map, seed, cfg, challengeMode);

    // Thrown gadgets (noise decoys & flashbangs), appended last.
    placeThrowableSupplies(map, seed, cfg);

    return map;
}

namespace {

struct CoopVaultPlacement {
    int vaultRoomId = -1;
    int anteRoomId = -1;
    GridCoord doorCell{};
    DoorOrientation orientation = DoorOrientation::NorthSouth;
    glm::vec3 outwardDir{0.0f, 0.0f, 1.0f};
};

bool isCellInVaultRoom(const BunkerMap& map, int gx, int gz) noexcept {
    const RoomInfo* r = map.findRoomAt(gx, gz);
    return (r != nullptr && r->isVault);
}

bool isCellVaultDoor(const BunkerMap& map, int gx, int gz) noexcept {
    const int doorId = map.findDoorAt(gx, gz);
    if (doorId < 0) {
        return false;
    }
    const DoorData* door = map.getDoor(doorId);
    return (door != nullptr && door->isVaultDoor);
}

std::vector<int> computeBfsDistancesNoVault(const BunkerMap& map, GridCoord start) {
    const std::size_t total = static_cast<std::size_t>(map.width * map.height);
    std::vector<int> dist(total, -1);
    if (!map.isWalkable(start) || isCellInVaultRoom(map, start.x, start.z) ||
        isCellVaultDoor(map, start.x, start.z)) {
        return dist;
    }
    std::queue<GridCoord> q;
    dist[cellIndex(start.x, start.z, map.width)] = 0;
    q.push(start);
    while (!q.empty()) {
        const GridCoord cur = q.front();
        q.pop();
        const int curDist = dist[cellIndex(cur.x, cur.z, map.width)];
        for (int d = 0; d < 4; ++d) {
            const int nx = cur.x + kDirX[d];
            const int nz = cur.z + kDirZ[d];
            if (!map.isWalkable(nx, nz) ||
                isCellInVaultRoom(map, nx, nz) ||
                isCellVaultDoor(map, nx, nz)) {
                continue;
            }
            const std::size_t nIdx = cellIndex(nx, nz, map.width);
            if (dist[nIdx] < 0) {
                dist[nIdx] = curDist + 1;
                q.push(GridCoord{nx, nz});
            }
        }
    }
    return dist;
}

void connectAllRegionsCoop(BunkerMap& map, Rng& rng) {
    const std::size_t total = static_cast<std::size_t>(map.width * map.height);
    std::vector<int> comp(total, -1);
    int compCount = 0;

    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            const std::size_t idx = cellIndex(gx, gz, map.width);
            if (!map.isWalkable(gx, gz) || comp[idx] >= 0 || isCellInVaultRoom(map, gx, gz)) {
                continue;
            }
            std::queue<GridCoord> q;
            comp[idx] = compCount;
            q.push(GridCoord{gx, gz});
            while (!q.empty()) {
                const GridCoord cur = q.front();
                q.pop();
                for (int d = 0; d < 4; ++d) {
                    const int nx = cur.x + kDirX[d];
                    const int nz = cur.z + kDirZ[d];
                    if (!map.isWalkable(nx, nz) || isCellInVaultRoom(map, nx, nz)) {
                        continue;
                    }
                    const std::size_t nIdx = cellIndex(nx, nz, map.width);
                    if (comp[nIdx] < 0) {
                        comp[nIdx] = compCount;
                        q.push(GridCoord{nx, nz});
                    }
                }
            }
            ++compCount;
        }
    }

    if (compCount <= 1) {
        return;
    }

    std::vector<Connector> connectors;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (!map.isWall(gx, gz)) {
                continue;
            }
            const bool ns = map.isWalkable(gx, gz - 1) && map.isWalkable(gx, gz + 1) &&
                            map.isWall(gx - 1, gz) && map.isWall(gx + 1, gz);
            const bool ew = map.isWalkable(gx - 1, gz) && map.isWalkable(gx + 1, gz) &&
                            map.isWall(gx, gz - 1) && map.isWall(gx, gz + 1);
            if (!ns && !ew) {
                continue;
            }

            Connector conn;
            conn.wall = GridCoord{gx, gz};
            if (ns) {
                conn.a = GridCoord{gx, gz - 1};
                conn.b = GridCoord{gx, gz + 1};
            } else {
                conn.a = GridCoord{gx - 1, gz};
                conn.b = GridCoord{gx + 1, gz};
            }
            // Never punch through into sealed Supply Vault rooms!
            if (isCellInVaultRoom(map, conn.a.x, conn.a.z) ||
                isCellInVaultRoom(map, conn.b.x, conn.b.z)) {
                continue;
            }

            conn.compA = comp[cellIndex(conn.a.x, conn.a.z, map.width)];
            conn.compB = comp[cellIndex(conn.b.x, conn.b.z, map.width)];
            if (conn.compA < 0 || conn.compB < 0) {
                continue;
            }
            conn.touchesExitCell = (conn.a == map.exitCell || conn.b == map.exitCell);

            const RoomInfo* ra = map.findRoomAt(conn.a.x, conn.a.z);
            const RoomInfo* rb = map.findRoomAt(conn.b.x, conn.b.z);
            if (ra != nullptr) {
                conn.roomId = ra->id;
            } else if (rb != nullptr) {
                conn.roomId = rb->id;
            }
            connectors.push_back(conn);
        }
    }

    rng.shuffle(connectors);
    std::stable_sort(connectors.begin(), connectors.end(), [](const Connector& lhs, const Connector& rhs) {
        return lhs.touchesExitCell < rhs.touchesExitCell;
    });

    UnionFind uf(compCount);
    std::vector<GridCoord> carvedConnectors;
    std::vector<int> roomEntranceCount(map.rooms.size(), 0);

    auto hasAdjacentCarved = [&](GridCoord c) {
        for (const auto& prev : carvedConnectors) {
            if (manhattanDist(prev, c) <= 1) {
                return true;
            }
        }
        return false;
    };

    for (int relax = 0; relax < 2; ++relax) {
        for (const auto& conn : connectors) {
            if (uf.find(conn.compA) == uf.find(conn.compB)) {
                continue;
            }
            if (relax == 0 && hasAdjacentCarved(conn.wall)) {
                continue;
            }
            if (!map.isWall(conn.wall)) {
                continue;
            }
            uf.unite(conn.compA, conn.compB);
            map.setCell(conn.wall, CellType::Floor);
            carvedConnectors.push_back(conn.wall);
            if (conn.roomId >= 0) {
                ++roomEntranceCount[static_cast<std::size_t>(conn.roomId)];
            }
        }
    }

    for (const auto& conn : connectors) {
        if (conn.roomId < 0 || conn.touchesExitCell || !map.isWall(conn.wall)) {
            continue;
        }
        const RoomInfo& room = map.rooms[static_cast<std::size_t>(conn.roomId)];
        if (room.isVault) {
            continue;
        }
        const int targetEntrances = room.isExit ? 2 : (rng.chance(0.82f) ? 2 : 1);
        if (roomEntranceCount[static_cast<std::size_t>(conn.roomId)] >= targetEntrances) {
            continue;
        }
        bool tooClose = false;
        for (const auto& prev : carvedConnectors) {
            if (manhattanDist(prev, conn.wall) < 3) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) {
            continue;
        }
        const bool cleanNS = map.isWalkable(conn.wall.x, conn.wall.z - 1) &&
                             map.isWalkable(conn.wall.x, conn.wall.z + 1) &&
                             map.isWall(conn.wall.x - 1, conn.wall.z) &&
                             map.isWall(conn.wall.x + 1, conn.wall.z);
        const bool cleanEW = map.isWalkable(conn.wall.x - 1, conn.wall.z) &&
                             map.isWalkable(conn.wall.x + 1, conn.wall.z) &&
                             map.isWall(conn.wall.x, conn.wall.z - 1) &&
                             map.isWall(conn.wall.x, conn.wall.z + 1);
        if (!cleanNS && !cleanEW) {
            continue;
        }
        map.setCell(conn.wall, CellType::Floor);
        carvedConnectors.push_back(conn.wall);
        ++roomEntranceCount[static_cast<std::size_t>(conn.roomId)];
    }
}

void braidDeadEndsCoop(BunkerMap& map, Rng& rng, const std::vector<CoopVaultPlacement>& vaults) {
    auto isVaultDoorNeighbor = [&](int gx, int gz) {
        for (const auto& vp : vaults) {
            if (manhattanDist(vp.doorCell, GridCoord{gx, gz}) <= 1) {
                return true;
            }
        }
        return false;
    };

    std::vector<GridCoord> deadEnds;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) == CellType::Floor && countWalkableNeighbors(map, gx, gz) == 1) {
                deadEnds.push_back(GridCoord{gx, gz});
            }
        }
    }
    if (deadEnds.empty()) {
        return;
    }

    rng.shuffle(deadEnds);
    const int targetBraids = std::max(1, static_cast<int>(std::round(static_cast<float>(deadEnds.size()) * 0.45f)));
    int braided = 0;

    for (const GridCoord de : deadEnds) {
        if (braided >= targetBraids) {
            break;
        }
        if (countWalkableNeighbors(map, de.x, de.z) != 1) {
            continue;
        }

        struct BraidCandidate {
            GridCoord wall{};
            int score = 0;
        };
        std::vector<BraidCandidate> candidates;

        for (int d = 0; d < 4; ++d) {
            const int wx = de.x + kDirX[d];
            const int wz = de.z + kDirZ[d];
            const int nx = de.x + kDirX[d] * 2;
            const int nz = de.z + kDirZ[d] * 2;
            if (wx <= 0 || wx >= map.width - 1 || wz <= 0 || wz >= map.height - 1) {
                continue;
            }
            if (!map.isWall(wx, wz) || !map.isWalkable(nx, nz)) {
                continue;
            }
            if (GridCoord{nx, nz} == map.exitCell ||
                isCellInVaultRoom(map, nx, nz) ||
                isVaultDoorNeighbor(wx, wz)) {
                continue;
            }
            const int px = kDirZ[d];
            const int pz = kDirX[d];
            if (!map.isWall(wx + px, wz + pz) || !map.isWall(wx - px, wz - pz)) {
                continue;
            }

            int score = 10;
            if (map.cellAt(nx, nz) == CellType::Floor) {
                score += 10;
                if (countWalkableNeighbors(map, nx, nz) == 1) {
                    score += 20;
                }
            }
            score += rng.rangeInt(0, 5);
            candidates.push_back(BraidCandidate{GridCoord{wx, wz}, score});
        }

        if (candidates.empty()) {
            continue;
        }
        std::sort(candidates.begin(), candidates.end(), [](const BraidCandidate& a, const BraidCandidate& b) {
            return a.score > b.score;
        });
        map.setCell(candidates.front().wall, CellType::Floor);
        ++braided;
    }
}

void placeDoorsCoop(BunkerMap& map, const DifficultyConfig& cfg, Rng& rng) {
    struct DoorCandidate {
        GridCoord cell{};
        DoorOrientation orientation = DoorOrientation::NorthSouth;
        int priority = 0;
    };

    std::vector<DoorCandidate> candidates;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            const GridCoord c{gx, gz};
            if (c == map.exitCell || manhattanDist(c, map.exitCell) <= 1) {
                continue;
            }
            const bool ns = map.isWalkable(gx, gz - 1) && map.isWalkable(gx, gz + 1) &&
                            map.isWall(gx - 1, gz) && map.isWall(gx + 1, gz);
            const bool ew = map.isWalkable(gx - 1, gz) && map.isWalkable(gx + 1, gz) &&
                            map.isWall(gx, gz - 1) && map.isWall(gx, gz + 1);
            if (!ns && !ew) {
                continue;
            }

            const DoorOrientation orient = ns ? DoorOrientation::NorthSouth : DoorOrientation::EastWest;
            const GridCoord sideA = ns ? GridCoord{gx, gz - 1} : GridCoord{gx - 1, gz};
            const GridCoord sideB = ns ? GridCoord{gx, gz + 1} : GridCoord{gx + 1, gz};

            if (isCellInVaultRoom(map, sideA.x, sideA.z) || isCellInVaultRoom(map, sideB.x, sideB.z)) {
                continue;
            }

            const bool touchesRoom = (map.cellAt(sideA) == CellType::RoomFloor ||
                                      map.cellAt(sideB) == CellType::RoomFloor);
            const bool sideIsDeadEnd = (countWalkableNeighbors(map, sideA.x, sideA.z) <= 1 ||
                                        countWalkableNeighbors(map, sideB.x, sideB.z) <= 1);
            if (sideIsDeadEnd && !touchesRoom) {
                continue;
            }

            int priority = touchesRoom ? 100 : 40;
            const RoomInfo* ra = map.findRoomAt(sideA.x, sideA.z);
            const RoomInfo* rb = map.findRoomAt(sideB.x, sideB.z);
            if ((ra && ra->isExit) || (rb && rb->isExit)) {
                priority += 60;
            }
            priority += rng.rangeInt(0, 25);
            candidates.push_back(DoorCandidate{c, orient, priority});
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const DoorCandidate& a, const DoorCandidate& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.cell < b.cell;
    });

    const int targetRegularDoors = (cfg.difficulty == Difficulty::Small) ? 20
                                 : (cfg.difficulty == Difficulty::Medium) ? 30 : 40;
    const int targetTotalDoors = static_cast<int>(map.doors.size()) + targetRegularDoors;

    for (const auto& cand : candidates) {
        if (static_cast<int>(map.doors.size()) >= targetTotalDoors) {
            break;
        }
        bool tooClose = false;
        for (const auto& existing : map.doors) {
            if (manhattanDist(existing.cell, cand.cell) < 3) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) {
            continue;
        }

        DoorData door;
        door.id = static_cast<int>(map.doors.size());
        door.cell = cand.cell;
        door.orientation = cand.orientation;
        door.initialState = rng.chance(0.60f) ? DoorState::Closed : DoorState::Open;
        door.worldPos = tileToWorld(cand.cell, 0.0f);
        door.sector = map.getSector(cand.cell);
        door.isVaultDoor = false;

        map.setCell(cand.cell, CellType::Doorway);
        map.doors.push_back(door);
    }

    map.rebuildDoorLookup();
}

void pickCoopSeparatedSpawns(BunkerMap& map, const std::vector<int>& mainBfs, Rng& rng) {
    const float mapDiag = std::hypot(map.worldWidth(), map.worldDepth());
    const float minSep = 0.45f * mapDiag + 1.0f;

    auto isNearConsoleOrDoor = [&](GridCoord c) {
        if (c == map.exitCell || manhattanDist(c, map.exitCell) <= 3) {
            return true;
        }
        for (const auto& dc : map.dualConsoles) {
            if (manhattanDist(c, dc.cellA) <= 1 || manhattanDist(c, dc.cellB) <= 1) {
                return true;
            }
        }
        for (int d = 0; d < 4; ++d) {
            if (map.cellAt(c.x + kDirX[d], c.z + kDirZ[d]) == CellType::Doorway) {
                return true;
            }
        }
        return false;
    };

    std::vector<GridCoord> candidates;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            const CellType ct = map.cellAt(gx, gz);
            if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                continue;
            }
            if (mainBfs[cellIndex(gx, gz, map.width)] < 0) {
                continue;
            }
            const RoomInfo* room = map.findRoomAt(gx, gz);
            if (room != nullptr && (room->isExit || room->isVault)) {
                continue;
            }
            const GridCoord c{gx, gz};
            if (isNearConsoleOrDoor(c)) {
                continue;
            }
            if (countWalkableNeighbors(map, gx, gz) < 2) {
                continue;
            }
            candidates.push_back(c);
        }
    }

    // Fallback if somehow strict filters left too few candidates
    if (candidates.size() < 2) {
        candidates.clear();
        for (int gz = 1; gz < map.height - 1; ++gz) {
            for (int gx = 1; gx < map.width - 1; ++gx) {
                const CellType ct = map.cellAt(gx, gz);
                if ((ct != CellType::Floor && ct != CellType::RoomFloor) ||
                    mainBfs[cellIndex(gx, gz, map.width)] < 0) {
                    continue;
                }
                const RoomInfo* room = map.findRoomAt(gx, gz);
                if (room != nullptr && (room->isExit || room->isVault)) {
                    continue;
                }
                candidates.push_back(GridCoord{gx, gz});
            }
        }
    }

    rng.shuffle(candidates);

    GridCoord chosenA = candidates.front();
    GridCoord chosenB = candidates.back();
    bool found = false;

    // Pass 0: random pair in distinct sectors >= minSep apart, both >= 14m from Exit
    // Pass 1: relax exit distance requirement
    for (int pass = 0; pass < 2 && !found; ++pass) {
        const float minExitDist = (pass == 0) ? 14.0f : 4.0f;
        const std::size_t maxOuter = std::min<std::size_t>(candidates.size(), 220u);
        for (std::size_t i = 0; i < maxOuter && !found; ++i) {
            const GridCoord a = candidates[i];
            const glm::vec3 posA = tileToWorld(a, 0.0f);
            if (distXZ(posA, map.exitPos) < minExitDist) {
                continue;
            }
            const SectorId secA = map.getSector(a);
            for (std::size_t j = i + 1; j < candidates.size(); ++j) {
                const GridCoord b = candidates[j];
                if (map.getSector(b) == secA) {
                    continue;
                }
                const glm::vec3 posB = tileToWorld(b, 0.0f);
                if (distXZ(posB, map.exitPos) < minExitDist) {
                    continue;
                }
                const float d = distXZ(posA, posB);
                if (d >= minSep) {
                    chosenA = a;
                    chosenB = b;
                    found = true;
                    break;
                }
            }
        }
    }

    // Ultimate deterministic fallback: maximize separation across different sectors
    if (!found) {
        float bestDist = -1.0f;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            const GridCoord a = candidates[i];
            const glm::vec3 posA = tileToWorld(a, 0.0f);
            const SectorId secA = map.getSector(a);
            for (std::size_t j = i + 1; j < candidates.size(); ++j) {
                const GridCoord b = candidates[j];
                if (map.getSector(b) == secA) {
                    continue;
                }
                const float d = distXZ(posA, tileToWorld(b, 0.0f));
                if (d > bestDist) {
                    bestDist = d;
                    chosenA = a;
                    chosenB = b;
                }
            }
        }
    }

    map.spawnCell = chosenA;
    map.spawnPos = tileToWorld(chosenA, 0.0f);
    map.coopSpawnCell2 = chosenB;
    map.coopSpawnPos2 = tileToWorld(chosenB, 0.0f);
}

void placeLockersCoop(BunkerMap& map, const DifficultyConfig& cfg,
                      const std::vector<int>& mainBfs, Rng& rng) {
    struct LockerCandidate {
        GridCoord cell{};
        int wallDx = 0;
        int wallDz = 0;
        SectorId sector = SectorId::SectorA;
        int score = 0;
    };

    auto blockedForLocker = [&](GridCoord c) {
        if (c == map.spawnCell || c == map.coopSpawnCell2 ||
            c == map.exitCell || manhattanDist(c, map.exitCell) <= 1) {
            return true;
        }
        for (const auto& dc : map.dualConsoles) {
            if (manhattanDist(c, dc.cellA) <= 1 || manhattanDist(c, dc.cellB) <= 1) {
                return true;
            }
        }
        for (int d = 0; d < 4; ++d) {
            if (map.cellAt(c.x + kDirX[d], c.z + kDirZ[d]) == CellType::Doorway) {
                return true;
            }
        }
        return false;
    };

    std::vector<LockerCandidate> candidates;
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            const CellType ct = map.cellAt(gx, gz);
            if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                continue;
            }
            if (mainBfs[cellIndex(gx, gz, map.width)] < 0) {
                continue;
            }
            const RoomInfo* room = map.findRoomAt(gx, gz);
            if (room != nullptr && (room->isExit || room->isVault)) {
                continue;
            }
            const GridCoord c{gx, gz};
            if (blockedForLocker(c)) {
                continue;
            }

            std::vector<int> wallDirs;
            for (int d = 0; d < 4; ++d) {
                if (map.isWall(gx + kDirX[d], gz + kDirZ[d])) {
                    wallDirs.push_back(d);
                }
            }
            if (wallDirs.empty()) {
                continue;
            }

            int chosenDir = wallDirs[static_cast<std::size_t>(
                rng.rangeInt(0, static_cast<int>(wallDirs.size()) - 1))];
            for (int d : wallDirs) {
                if (map.isWalkable(gx - kDirX[d], gz - kDirZ[d])) {
                    chosenDir = d;
                    break;
                }
            }

            int score = (ct == CellType::RoomFloor) ? 45 : 25;
            if (map.isWalkable(gx - kDirX[chosenDir], gz - kDirZ[chosenDir])) {
                score += 15;
            }
            score += rng.rangeInt(0, 12);

            candidates.push_back(LockerCandidate{
                c, kDirX[chosenDir], kDirZ[chosenDir], map.getSector(c), score
            });
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const LockerCandidate& a, const LockerCandidate& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.cell < b.cell;
    });

    auto cellUsedByLocker = [&](GridCoord c, int minSpacing) {
        for (const auto& l : map.lockers) {
            if (l.cell == c || manhattanDist(l.cell, c) < minSpacing) {
                return true;
            }
        }
        return false;
    };

    const std::array<SectorId, 4> sectorOrder = {
        SectorId::SectorA, SectorId::SectorB, SectorId::SectorC, SectorId::SectorD
    };

    for (int minSpacing : {5, 4, 3, 2, 1}) {
        int sectorCursor = 0;
        int stagnantRounds = 0;
        while (static_cast<int>(map.lockers.size()) < cfg.lockerCount && stagnantRounds < 4) {
            const SectorId targetSec = sectorOrder[static_cast<std::size_t>(sectorCursor % 4)];
            ++sectorCursor;

            bool placed = false;
            for (const auto& cand : candidates) {
                if (cand.sector != targetSec || cellUsedByLocker(cand.cell, minSpacing)) {
                    continue;
                }
                const glm::vec3 tc = tileToWorld(cand.cell, 0.0f);
                const glm::vec3 wallDir(static_cast<float>(cand.wallDx), 0.0f, static_cast<float>(cand.wallDz));
                LockerData locker;
                locker.id = static_cast<int>(map.lockers.size());
                locker.cell = cand.cell;
                locker.facingDir = -wallDir;
                locker.worldPos = tc + wallDir * (TILE_SIZE * 0.5f - 0.36f);
                locker.standPos = tc;
                locker.sector = cand.sector;
                map.lockers.push_back(locker);
                placed = true;
                break;
            }
            stagnantRounds = placed ? 0 : (stagnantRounds + 1);
        }
        if (static_cast<int>(map.lockers.size()) >= cfg.lockerCount) {
            break;
        }
    }
}

void placeItemsCoop(BunkerMap& map, const DifficultyConfig& cfg,
                    const std::vector<int>& bfs1, const std::vector<int>& bfs2, Rng& rng) {
    const std::size_t total = static_cast<std::size_t>(map.width * map.height);
    std::vector<uint8_t> occupied(total, 0);
    occupied[cellIndex(map.spawnCell.x, map.spawnCell.z, map.width)] = 1;
    occupied[cellIndex(map.coopSpawnCell2.x, map.coopSpawnCell2.z, map.width)] = 1;
    occupied[cellIndex(map.exitCell.x, map.exitCell.z, map.width)] = 1;
    for (const auto& dc : map.dualConsoles) {
        if (map.inBounds(dc.cellA)) occupied[cellIndex(dc.cellA.x, dc.cellA.z, map.width)] = 1;
        if (map.inBounds(dc.cellB)) occupied[cellIndex(dc.cellB.x, dc.cellB.z, map.width)] = 1;
    }

    std::vector<uint8_t> hasLocker(total, 0);
    for (const auto& l : map.lockers) {
        hasLocker[cellIndex(l.cell.x, l.cell.z, map.width)] = 1;
    }

    // 1. Place all 6/7/8 Energy Cores across all 4 sectors OUTSIDE vaults, reachable from BOTH spawns
    std::vector<SectorId> sectorCycle = {
        SectorId::SectorA, SectorId::SectorB, SectorId::SectorC, SectorId::SectorD
    };
    rng.shuffle(sectorCycle);

    std::vector<GridCoord> placedCores;
    for (int i = 0; i < cfg.coreCount; ++i) {
        const SectorId targetSec = sectorCycle[static_cast<std::size_t>(i % 4)];
        GridCoord bestCell{-1, -1};
        float bestScore = -1e9f;

        for (int pass = 0; pass < 4 && bestCell.x < 0; ++pass) {
            const bool strictSector = (pass < 3);
            const int minSpawnBfs = (pass == 0) ? 7 : ((pass == 1) ? 4 : 2);
            const int minCoreSpacing = (pass == 0) ? 7 : ((pass == 1) ? 4 : 2);

            for (int gz = 1; gz < map.height - 1; ++gz) {
                for (int gx = 1; gx < map.width - 1; ++gx) {
                    const CellType ct = map.cellAt(gx, gz);
                    if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                        continue;
                    }
                    const std::size_t idx = cellIndex(gx, gz, map.width);
                    if (occupied[idx] || bfs1[idx] < minSpawnBfs || bfs2[idx] < minSpawnBfs) {
                        continue;
                    }
                    if (strictSector && map.getSector(gx, gz) != targetSec) {
                        continue;
                    }
                    const RoomInfo* room = map.findRoomAt(gx, gz);
                    if (room != nullptr && (room->isExit || room->isVault)) {
                        continue;
                    }
                    if (pass == 0 && hasLocker[idx]) {
                        continue;
                    }

                    const GridCoord c{gx, gz};
                    int minCoreDist = 100;
                    for (const auto& pc : placedCores) {
                        minCoreDist = std::min(minCoreDist, manhattanDist(c, pc));
                    }
                    if (minCoreDist < minCoreSpacing) {
                        continue;
                    }

                    const int minBothSpawn = std::min(bfs1[idx], bfs2[idx]);
                    float score = static_cast<float>(std::min(minBothSpawn, 28)) * 1.4f;
                    score += static_cast<float>(std::min(minCoreDist, 18)) * 1.6f;
                    if (ct == CellType::RoomFloor) {
                        score += 16.0f;
                    } else if (countWalkableNeighbors(map, gx, gz) == 1) {
                        score += 10.0f;
                    }
                    if (hasLocker[idx]) {
                        score -= 10.0f;
                    }
                    score += rng.rangeFloat(0.0f, 3.0f);

                    if (score > bestScore) {
                        bestScore = score;
                        bestCell = c;
                    }
                }
            }
        }

        if (bestCell.x >= 0) {
            occupied[cellIndex(bestCell.x, bestCell.z, map.width)] = 1;
            placedCores.push_back(bestCell);
            map.itemSpawns.push_back(ItemSpawn{
                ItemType::EnergyCore,
                bestCell,
                tileToWorld(bestCell, 0.0f),
                static_cast<int>(map.getSector(bestCell))
            });
        }
    }

    // 2. Place regular Batteries and Glowstick Packs outside Supply Vaults
    auto placeResourceBatch = [&](ItemType type, int count, float deadEndBonus, int minSpawnBfs) {
        std::vector<SectorId> sectorPool = {
            SectorId::SectorA, SectorId::SectorB, SectorId::SectorC, SectorId::SectorD
        };
        rng.shuffle(sectorPool);

        for (int i = 0; i < count; ++i) {
            const SectorId targetSec = sectorPool[static_cast<std::size_t>(i % 4)];
            GridCoord bestCell{-1, -1};
            float bestScore = -1e9f;

            for (int pass = 0; pass < 3 && bestCell.x < 0; ++pass) {
                const bool strictSector = (pass == 0);
                for (int gz = 1; gz < map.height - 1; ++gz) {
                    for (int gx = 1; gx < map.width - 1; ++gx) {
                        const CellType ct = map.cellAt(gx, gz);
                        if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                            continue;
                        }
                        const std::size_t idx = cellIndex(gx, gz, map.width);
                        if (occupied[idx] || bfs1[idx] < 0 || bfs2[idx] < 0) {
                            continue;
                        }
                        if (pass < 2 && std::min(bfs1[idx], bfs2[idx]) < minSpawnBfs) {
                            continue;
                        }
                        if (strictSector && map.getSector(gx, gz) != targetSec) {
                            continue;
                        }
                        if (pass == 0 && hasLocker[idx]) {
                            continue;
                        }
                        const RoomInfo* room = map.findRoomAt(gx, gz);
                        if (room != nullptr && (room->isExit || room->isVault)) {
                            continue;
                        }

                        const GridCoord c{gx, gz};
                        int minItemDist = 100;
                        for (const auto& item : map.itemSpawns) {
                            minItemDist = std::min(minItemDist, manhattanDist(c, item.cell));
                        }
                        if (pass == 0 && minItemDist < 4) {
                            continue;
                        }

                        float score = static_cast<float>(std::min(minItemDist, 12)) * 2.0f;
                        if (ct == CellType::Floor && countWalkableNeighbors(map, gx, gz) == 1) {
                            score += deadEndBonus;
                        } else if (ct == CellType::RoomFloor) {
                            score += 12.0f;
                        }
                        if (hasLocker[idx]) {
                            score -= 8.0f;
                        }
                        score += rng.rangeFloat(0.0f, 6.0f);

                        if (score > bestScore) {
                            bestScore = score;
                            bestCell = c;
                        }
                    }
                }
            }

            if (bestCell.x >= 0) {
                occupied[cellIndex(bestCell.x, bestCell.z, map.width)] = 1;
                map.itemSpawns.push_back(ItemSpawn{
                    type,
                    bestCell,
                    tileToWorld(bestCell, 0.0f),
                    static_cast<int>(map.getSector(bestCell))
                });
            }
        }
    };

    placeResourceBatch(ItemType::Battery, cfg.batterySpawns, 18.0f, 4);
    placeResourceBatch(ItemType::GlowstickPack, cfg.glowstickPackSpawns, 14.0f, 3);

    // 3. Populate each Co-op Supply Vault room with 2 bonus Batteries + 2 bonus Glowstick Packs
    for (const auto& room : map.rooms) {
        if (!room.isVault) {
            continue;
        }
        const std::array<GridCoord, 4> corners = {{
            GridCoord{room.x, room.z},
            GridCoord{room.x + room.w - 1, room.z},
            GridCoord{room.x, room.z + room.h - 1},
            GridCoord{room.x + room.w - 1, room.z + room.h - 1}
        }};
        const std::array<ItemType, 4> vaultLoot = {
            ItemType::Battery,
            ItemType::GlowstickPack,
            ItemType::GlowstickPack,
            ItemType::Battery
        };
        for (std::size_t i = 0; i < 4; ++i) {
            const GridCoord c = corners[i];
            if (map.isWalkable(c) && !occupied[cellIndex(c.x, c.z, map.width)]) {
                occupied[cellIndex(c.x, c.z, map.width)] = 1;
                map.itemSpawns.push_back(ItemSpawn{
                    vaultLoot[i],
                    c,
                    tileToWorld(c, 0.0f),
                    static_cast<int>(map.getSector(c))
                });
            }
        }
    }
}

void placeMonsterSpawnsAndWaypointsCoop(BunkerMap& map, const DifficultyConfig& cfg,
                                        const std::vector<int>& bfs1, const std::vector<int>& bfs2,
                                        Rng& rng) {
    struct MonsterRequest {
        MonsterType type;
        int wave;
    };

    std::vector<MonsterRequest> requests;
    switch (cfg.difficulty) {
        case Difficulty::Small:
            // 3 initial (1 Sentinel + 1 Listener + 1 Mimic), 4 max
            requests.push_back({MonsterType::Sentinel, 0});
            requests.push_back({MonsterType::Listener, 0});
            requests.push_back({MonsterType::Mimic, 0});
            requests.push_back({MonsterType::Sentinel, 1});
            break;
        case Difficulty::Medium:
            // 4 initial (2 Sentinel + 1 Listener + 1 Mimic), 5 max
            requests.push_back({MonsterType::Sentinel, 0});
            requests.push_back({MonsterType::Sentinel, 0});
            requests.push_back({MonsterType::Listener, 0});
            requests.push_back({MonsterType::Mimic, 0});
            requests.push_back({MonsterType::Listener, 1});
            break;
        case Difficulty::Large:
            // 5 initial (2 Sentinel + 2 Listener + 1 Mimic), 7 max
            requests.push_back({MonsterType::Sentinel, 0});
            requests.push_back({MonsterType::Sentinel, 0});
            requests.push_back({MonsterType::Listener, 0});
            requests.push_back({MonsterType::Listener, 0});
            requests.push_back({MonsterType::Mimic, 0});
            requests.push_back({MonsterType::Sentinel, 1});
            requests.push_back({MonsterType::Listener, 2});
            break;
    }

    std::vector<SectorId> sectorPool = {
        SectorId::SectorA, SectorId::SectorB, SectorId::SectorC, SectorId::SectorD
    };
    rng.shuffle(sectorPool);
    const glm::vec3 midpoint = (map.spawnPos + map.coopSpawnPos2) * 0.5f;

    for (std::size_t i = 0; i < requests.size(); ++i) {
        const SectorId targetSec = sectorPool[i % sectorPool.size()];
        GridCoord bestCell{-1, -1};
        float bestScore = -1e9f;

        for (int pass = 0; pass < 3 && bestCell.x < 0; ++pass) {
            const float minWorldDist = (pass == 0) ? 22.0f : ((pass == 1) ? 18.5f : 18.05f);
            const bool strictSector = (pass == 0 && requests[i].type != MonsterType::Mimic);

            for (int gz = 1; gz < map.height - 1; ++gz) {
                for (int gx = 1; gx < map.width - 1; ++gx) {
                    const CellType ct = map.cellAt(gx, gz);
                    if (ct != CellType::Floor && ct != CellType::RoomFloor) {
                        continue;
                    }
                    const std::size_t idx = cellIndex(gx, gz, map.width);
                    if (bfs1[idx] < 0 || bfs2[idx] < 0) {
                        continue;
                    }
                    if (strictSector && map.getSector(gx, gz) != targetSec) {
                        continue;
                    }
                    const RoomInfo* room = map.findRoomAt(gx, gz);
                    if (room != nullptr && (room->isExit || room->isVault)) {
                        continue;
                    }

                    const glm::vec3 worldPos = tileToWorld(gx, gz, 0.0f);
                    const float d1 = distXZ(worldPos, map.spawnPos);
                    const float d2 = distXZ(worldPos, map.coopSpawnPos2);
                    const float minSpawnDist = std::min(d1, d2);
                    if (minSpawnDist < minWorldDist) {
                        continue;
                    }

                    float minMonsterDist = 1000.0f;
                    bool exactDup = false;
                    for (const auto& existing : map.monsterSpawnCells) {
                        if (existing.cell.x == gx && existing.cell.z == gz) {
                            exactDup = true;
                            break;
                        }
                        minMonsterDist = std::min(minMonsterDist, distXZ(worldPos, existing.pos));
                    }
                    if (exactDup) {
                        continue;
                    }
                    if (pass == 0 && minMonsterDist < 12.0f) {
                        continue;
                    }

                    float score = std::min(minSpawnDist, 45.0f) * 0.7f +
                                  std::min(minMonsterDist, 32.0f) * 1.2f +
                                  static_cast<float>(countWalkableNeighbors(map, gx, gz)) * 4.0f +
                                  rng.rangeFloat(0.0f, 5.0f);
                    if (requests[i].type == MonsterType::Mimic) {
                        // Prefer central corridor between both players so Mimic can intercept either
                        const float dMid = distXZ(worldPos, midpoint);
                        score += clamp(36.0f - dMid, 0.0f, 36.0f) * 0.8f;
                    }
                    if (score > bestScore) {
                        bestScore = score;
                        bestCell = GridCoord{gx, gz};
                    }
                }
            }
        }

        if (bestCell.x >= 0) {
            map.monsterSpawnCells.push_back(MonsterSpawnPoint{
                requests[i].type,
                bestCell,
                tileToWorld(bestCell, 0.0f),
                requests[i].wave
            });
        }
    }

    // Build patrol waypoints covering non-vault rooms and major corridor junctions
    for (const auto& room : map.rooms) {
        if (room.isVault) {
            continue;
        }
        const GridCoord c = room.center();
        if (map.isWalkable(c) && bfs1[cellIndex(c.x, c.z, map.width)] >= 0) {
            map.patrolWaypoints.push_back(c);
        }
    }
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            if (countWalkableNeighbors(map, gx, gz) < 3) {
                continue;
            }
            if (bfs1[cellIndex(gx, gz, map.width)] < 0) {
                continue;
            }
            const GridCoord c{gx, gz};
            bool tooClose = false;
            for (const auto& wp : map.patrolWaypoints) {
                if (manhattanDist(wp, c) < 5) {
                    tooClose = true;
                    break;
                }
            }
            if (!tooClose) {
                map.patrolWaypoints.push_back(c);
            }
        }
    }
}

void placeLightsAndPropsCoop(BunkerMap& map, Rng& rng) {
    // 1. Ceiling lights in rooms
    for (const auto& room : map.rooms) {
        const glm::vec3 center = tileToWorld(room.center(), WALL_HEIGHT - 0.14f);
        if (room.isExit) {
            map.ceilingLights.push_back(CeilingLight{
                center, glm::vec3(0.95f, 0.24f, 0.16f), 0.95f, true, rng.rangeFloat(0.0f, TWO_PI), true
            });
        } else if (room.isVault) {
            map.ceilingLights.push_back(CeilingLight{
                center, glm::vec3(0.96f, 0.72f, 0.26f), 0.85f, false, 0.0f, false
            });
        } else {
            const bool flick = rng.chance(0.30f);
            map.ceilingLights.push_back(CeilingLight{
                center, glm::vec3(0.64f, 0.76f, 0.70f), 0.65f, flick, rng.rangeFloat(0.0f, TWO_PI), false
            });
        }
    }

    // 2. Flickering red emergency lights at corridor junctions & sparse dim corridor lights
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            if (countWalkableNeighbors(map, gx, gz) < 3) {
                continue;
            }
            const glm::vec3 pos = tileToWorld(gx, gz, WALL_HEIGHT - 0.14f);
            bool tooClose = false;
            for (const auto& l : map.ceilingLights) {
                if (distXZ(l.pos, pos) < TILE_SIZE * 4.0f) {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose) {
                continue;
            }
            if (rng.chance(0.65f)) {
                map.ceilingLights.push_back(CeilingLight{
                    pos, glm::vec3(0.96f, 0.14f, 0.10f), 0.85f, true, rng.rangeFloat(0.0f, TWO_PI), true
                });
            } else {
                map.ceilingLights.push_back(CeilingLight{
                    pos, glm::vec3(0.60f, 0.72f, 0.66f), 0.52f, rng.chance(0.40f),
                    rng.rangeFloat(0.0f, TWO_PI), false
                });
            }
        }
    }

    // 3. Sector wall signs near junctions and sector boundaries
    std::vector<GridCoord> signCells;
    auto canPlaceSignAt = [&](GridCoord c) {
        for (const auto& prev : signCells) {
            if (manhattanDist(prev, c) < 5) {
                return false;
            }
        }
        return true;
    };

    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            const GridCoord c{gx, gz};
            const SectorId sec = map.getSector(c);
            bool nearBorderOrJunction = (countWalkableNeighbors(map, gx, gz) >= 3);
            for (int d = 0; d < 4 && !nearBorderOrJunction; ++d) {
                const int nx = gx + kDirX[d];
                const int nz = gz + kDirZ[d];
                if (map.isWalkable(nx, nz) && map.getSector(nx, nz) != sec) {
                    nearBorderOrJunction = true;
                }
            }
            if (!nearBorderOrJunction || !canPlaceSignAt(c)) {
                continue;
            }
            bool lockerHere = false;
            for (const auto& l : map.lockers) {
                if (l.cell == c) {
                    lockerHere = true;
                    break;
                }
            }
            if (lockerHere) {
                continue;
            }
            for (int d = 0; d < 4; ++d) {
                if (!map.isWall(gx + kDirX[d], gz + kDirZ[d])) {
                    continue;
                }
                const glm::vec3 wallDir(static_cast<float>(kDirX[d]), 0.0f, static_cast<float>(kDirZ[d]));
                const glm::vec3 normal = -wallDir;
                const glm::vec3 pos = tileToWorld(gx, gz, 2.05f) + wallDir * (TILE_SIZE * 0.5f - 0.03f);
                const float yaw = std::atan2(normal.x, normal.z);
                map.props.push_back(PropPlacement{
                    PropType::SectorSign,
                    pos,
                    normal,
                    yaw,
                    glm::vec3(1.1f, 0.45f, 0.05f),
                    sec
                });
                signCells.push_back(c);
                break;
            }
        }
    }

    // 4. Exit sign mounted above the airlock backing wall
    {
        const glm::vec3 wallDir = -map.exitFacingDir;
        const glm::vec3 pos = tileToWorld(map.exitCell, 2.45f) + wallDir * (TILE_SIZE * 0.5f - 0.03f);
        const float yaw = std::atan2(map.exitFacingDir.x, map.exitFacingDir.z);
        map.props.push_back(PropPlacement{
            PropType::ExitSign,
            pos,
            map.exitFacingDir,
            yaw,
            glm::vec3(1.2f, 0.45f, 0.05f),
            map.getSector(map.exitCell)
        });
    }

    // 5. Server racks & pillars in non-special side rooms
    auto cellBlockedForProp = [&](GridCoord c) {
        if (c == map.spawnCell || c == map.coopSpawnCell2 || c == map.exitCell) return true;
        for (const auto& dc : map.dualConsoles) {
            if (manhattanDist(c, dc.cellA) <= 1 || manhattanDist(c, dc.cellB) <= 1) return true;
        }
        for (const auto& l : map.lockers) {
            if (l.cell == c) return true;
        }
        for (const auto& it : map.itemSpawns) {
            if (it.cell == c) return true;
        }
        for (int d = 0; d < 4; ++d) {
            if (map.cellAt(c.x + kDirX[d], c.z + kDirZ[d]) == CellType::Doorway) {
                return true;
            }
        }
        return false;
    };

    for (const auto& room : map.rooms) {
        if (room.isExit || room.isVault) {
            continue;
        }
        int racksPlaced = 0;
        for (int gz = room.z; gz < room.z + room.h && racksPlaced < 2; ++gz) {
            for (int gx = room.x; gx < room.x + room.w && racksPlaced < 2; ++gx) {
                const GridCoord c{gx, gz};
                if (cellBlockedForProp(c)) {
                    continue;
                }
                for (int d = 0; d < 4; ++d) {
                    if (!map.isWall(gx + kDirX[d], gz + kDirZ[d])) {
                        continue;
                    }
                    if (!rng.chance(0.42f)) {
                        continue;
                    }
                    const glm::vec3 wallDir(static_cast<float>(kDirX[d]), 0.0f, static_cast<float>(kDirZ[d]));
                    const glm::vec3 normal = -wallDir;
                    const glm::vec3 pos = tileToWorld(gx, gz, 0.0f) + wallDir * (TILE_SIZE * 0.5f - 0.34f);
                    const float yaw = std::atan2(normal.x, normal.z);
                    map.props.push_back(PropPlacement{
                        PropType::ServerRack,
                        pos,
                        normal,
                        yaw,
                        glm::vec3(0.90f, 2.25f, 0.62f),
                        room.sector
                    });
                    ++racksPlaced;
                    break;
                }
            }
        }

        if (room.w >= 5 || room.h >= 5) {
            const GridCoord center = room.center();
            const glm::vec3 cPos = tileToWorld(center, 0.0f);
            const float off = TILE_SIZE * 0.85f;
            for (float sx : {-1.0f, 1.0f}) {
                for (float sz : {-1.0f, 1.0f}) {
                    if (rng.chance(0.45f)) {
                        map.props.push_back(PropPlacement{
                            PropType::Pillar,
                            glm::vec3(cPos.x + sx * off, 0.0f, cPos.z + sz * off),
                            glm::vec3(0.0f, 0.0f, 1.0f),
                            0.0f,
                            glm::vec3(0.32f, WALL_HEIGHT, 0.32f),
                            room.sector
                        });
                    }
                }
            }
        }
    }

    // 6. Ceiling pipes along straight corridor segments
    for (int gz = 1; gz < map.height - 1; ++gz) {
        for (int gx = 1; gx < map.width - 1; ++gx) {
            if (map.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            const bool nsCorridor = map.isWalkable(gx, gz - 1) && map.isWalkable(gx, gz + 1) &&
                                    map.isWall(gx - 1, gz) && map.isWall(gx + 1, gz);
            const bool ewCorridor = map.isWalkable(gx - 1, gz) && map.isWalkable(gx + 1, gz) &&
                                    map.isWall(gx, gz - 1) && map.isWall(gx, gz + 1);
            if (!nsCorridor && !ewCorridor) {
                continue;
            }
            if ((gx + gz) % 2 != 0) {
                continue;
            }
            const float yaw = nsCorridor ? 0.0f : HALF_PI;
            const glm::vec3 offset = nsCorridor ? glm::vec3(0.85f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 0.85f);
            map.props.push_back(PropPlacement{
                PropType::CeilingPipe,
                tileToWorld(gx, gz, WALL_HEIGHT - 0.22f) + offset,
                glm::vec3(0.0f, -1.0f, 0.0f),
                yaw,
                glm::vec3(0.16f, 0.16f, TILE_SIZE),
                map.getSector(gx, gz)
            });
        }
    }
}

void ensureFullReachabilityCoop(BunkerMap& map) {
    // Safety net: ensure main non-vault BFS reaches P1, exit, cores, consoles, lockers, monsters.
    auto bridgeToReachable = [&](GridCoord target, const std::vector<int>& dist) {
        if (!map.inBounds(target) || dist[cellIndex(target.x, target.z, map.width)] >= 0) {
            return;
        }
        GridCoord cur = target;
        while (cur != map.spawnCell) {
            if (cur.x != map.spawnCell.x) {
                cur.x += (map.spawnCell.x > cur.x) ? 1 : -1;
            } else if (cur.z != map.spawnCell.z) {
                cur.z += (map.spawnCell.z > cur.z) ? 1 : -1;
            }
            if (map.isWall(cur) && !isCellInVaultRoom(map, cur.x, cur.z)) {
                map.setCell(cur, CellType::Floor);
            }
            if (dist[cellIndex(cur.x, cur.z, map.width)] >= 0) {
                break;
            }
        }
    };

    std::vector<int> dist = computeBfsDistancesNoVault(map, map.spawnCell);
    bool repaired = false;
    auto checkAndRepair = [&](GridCoord c) {
        if (map.inBounds(c) && !isCellInVaultRoom(map, c.x, c.z) &&
            dist[cellIndex(c.x, c.z, map.width)] < 0) {
            bridgeToReachable(c, dist);
            repaired = true;
        }
    };

    checkAndRepair(map.coopSpawnCell2);
    checkAndRepair(map.exitCell);
    for (const auto& dc : map.dualConsoles) {
        checkAndRepair(dc.cellA);
        checkAndRepair(dc.cellB);
    }
    for (const auto& item : map.itemSpawns) {
        if (!isCellInVaultRoom(map, item.cell.x, item.cell.z)) {
            checkAndRepair(item.cell);
        }
    }
    for (const auto& ms : map.monsterSpawnCells) checkAndRepair(ms.cell);
    for (const auto& l : map.lockers) checkAndRepair(l.cell);

    if (repaired) {
        map.rebuildDoorLookup();
    }
}

} // namespace

BunkerMap MazeGenerator::generateCoop(uint64_t seed, Difficulty difficulty, ChallengeMode challengeMode) {
    const DifficultyConfig cfg = getCoopDifficultyConfig(difficulty);
    Rng rng(seed);

    BunkerMap map;
    map.seed = seed;
    map.difficulty = difficulty;
    map.isCoop = true;
    map.resize(cfg.gridWidth, cfg.gridHeight, CellType::Wall);

    // 1. Place Exit Room in one randomly chosen corner quadrant.
    const int exitCorner = rng.rangeInt(0, 3);
    const int maxCornerX = map.width - 4;
    const int maxCornerZ = map.height - 4;
    const std::array<GridCoord, 4> corners = {{
        GridCoord{1, 1},
        GridCoord{maxCornerX, 1},
        GridCoord{1, maxCornerZ},
        GridCoord{maxCornerX, maxCornerZ}
    }};

    const RoomInfo exitRoom = addRoom(
        map,
        corners[static_cast<std::size_t>(exitCorner)].x,
        corners[static_cast<std::size_t>(exitCorner)].z,
        3, 3, false, true);

    if (exitRoom.x > map.width / 2) {
        map.exitCell = GridCoord{exitRoom.x + exitRoom.w - 1, exitRoom.z + exitRoom.h / 2};
        map.exitFacingDir = glm::vec3(-1.0f, 0.0f, 0.0f);
    } else {
        map.exitCell = GridCoord{exitRoom.x, exitRoom.z + exitRoom.h / 2};
        map.exitFacingDir = glm::vec3(1.0f, 0.0f, 0.0f);
    }
    map.setCell(map.exitCell, CellType::ExitAirlock);
    map.exitPos = tileToWorld(map.exitCell, 0.0f);

    // Index 0 Dual Console Pair: Exit Airlock Dual Consoles (~2.2m apart on walkable floor right in front of airlock).
    {
        const glm::vec3 perp(0.0f, 0.0f, 1.0f);
        const glm::vec3 basePos = map.exitPos + map.exitFacingDir * 1.85f;
        DualConsolePairData exitConsoles;
        exitConsoles.id = 0;
        exitConsoles.isExit = true;
        exitConsoles.vaultDoorId = -1;
        exitConsoles.posA = basePos - perp * 1.10f;
        exitConsoles.posB = basePos + perp * 1.10f;
        exitConsoles.cellA = worldToTile(exitConsoles.posA);
        exitConsoles.cellB = worldToTile(exitConsoles.posB);
        exitConsoles.facingA = map.exitFacingDir;
        exitConsoles.facingB = map.exitFacingDir;
        exitConsoles.sector = map.getSector(exitConsoles.cellA);
        map.dualConsoles.push_back(exitConsoles);
    }

    // 2. Place Supply Vault complexes ([3x3 sealed vault] | [1 wall w/ vault door] | [3x3 antechamber]).
    std::vector<CoopVaultPlacement> vaults;
    const int midX = map.width / 2;
    const int midZ = map.height / 2;
    std::vector<int> vaultQuadrants = {0, 1, 2, 3};
    vaultQuadrants.erase(
        std::remove(vaultQuadrants.begin(), vaultQuadrants.end(), exitCorner),
        vaultQuadrants.end());
    rng.shuffle(vaultQuadrants);

    auto tryPlaceVaultComplex = [&](int minX, int maxX, int minZ, int maxZ) -> bool {
        for (int attempt = 0; attempt < 120; ++attempt) {
            const bool horizontal = rng.chance(0.5f);
            const bool flipSide = rng.chance(0.5f);
            const int totalW = horizontal ? 7 : 3;
            const int totalH = horizontal ? 3 : 7;

            const int margin = (attempt < 80) ? 3 : 1;
            const int loX = std::max(margin, minX);
            const int loZ = std::max(margin, minZ);
            const int hiX = std::min(maxX, map.width - margin - totalW);
            const int hiZ = std::min(maxZ, map.height - margin - totalH);
            if (hiX < loX || hiZ < loZ) {
                continue;
            }

            int rx = rng.rangeInt(loX, hiX);
            int rz = rng.rangeInt(loZ, hiZ);
            if ((rx & 1) == 0) rx = (rx + 1 <= hiX) ? (rx + 1) : (rx - 1);
            if ((rz & 1) == 0) rz = (rz + 1 <= hiZ) ? (rz + 1) : (rz - 1);
            if (rx < 1 || rz < 1 || !canPlaceRoom(map, rx, rz, totalW, totalH)) {
                continue;
            }

            int vx = rx, vz = rz, ax = rx, az = rz;
            GridCoord doorCell{};
            DoorOrientation orient = DoorOrientation::EastWest;
            glm::vec3 outwardDir{1.0f, 0.0f, 0.0f};

            if (horizontal) {
                orient = DoorOrientation::EastWest;
                if (!flipSide) {
                    vx = rx; vz = rz;
                    ax = rx + 4; az = rz;
                    doorCell = GridCoord{rx + 3, rz + 1};
                    outwardDir = glm::vec3(1.0f, 0.0f, 0.0f);
                } else {
                    ax = rx; az = rz;
                    vx = rx + 4; vz = rz;
                    doorCell = GridCoord{rx + 3, rz + 1};
                    outwardDir = glm::vec3(-1.0f, 0.0f, 0.0f);
                }
            } else {
                orient = DoorOrientation::NorthSouth;
                if (!flipSide) {
                    vx = rx; vz = rz;
                    ax = rx; az = rz + 4;
                    doorCell = GridCoord{rx + 1, rz + 3};
                    outwardDir = glm::vec3(0.0f, 0.0f, 1.0f);
                } else {
                    ax = rx; az = rz;
                    vx = rx; vz = rz + 4;
                    doorCell = GridCoord{rx + 1, rz + 3};
                    outwardDir = glm::vec3(0.0f, 0.0f, -1.0f);
                }
            }

            RoomInfo& vr = addRoom(map, vx, vz, 3, 3, false, false);
            vr.isVault = true;
            const int vrId = vr.id;
            RoomInfo& ar = addRoom(map, ax, az, 3, 3, false, false);
            const int arId = ar.id;

            vaults.push_back(CoopVaultPlacement{vrId, arId, doorCell, orient, outwardDir});
            return true;
        }
        return false;
    };

    for (int v = 0; v < cfg.supplyVaultCount; ++v) {
        const int quad = vaultQuadrants[static_cast<std::size_t>(v % vaultQuadrants.size())];
        const int qMinX = (quad == 1 || quad == 3) ? midX : 1;
        const int qMaxX = (quad == 1 || quad == 3) ? (map.width - 2) : (midX - 1);
        const int qMinZ = (quad == 2 || quad == 3) ? midZ : 1;
        const int qMaxZ = (quad == 2 || quad == 3) ? (map.height - 2) : (midZ - 1);

        if (!tryPlaceVaultComplex(qMinX, qMaxX, qMinZ, qMaxZ)) {
            tryPlaceVaultComplex(1, map.width - 2, 1, map.height - 2);
        }
    }

    // 3. Punch side rooms across all 4 sectors for the Mega-Maze.
    const int targetSideRooms = (difficulty == Difficulty::Small) ? 16
                              : (difficulty == Difficulty::Medium) ? 24 : 34;

    auto tryPlaceSideRoom = [&](int minX, int maxX, int minZ, int maxZ, bool allowLarge) -> bool {
        for (int attempt = 0; attempt < 50; ++attempt) {
            int rw = 3;
            int rh = 3;
            if (allowLarge && rng.chance(0.40f)) {
                const float roll = rng.nextFloat();
                if (roll < 0.42f) {
                    rw = 5;
                } else if (roll < 0.84f) {
                    rh = 5;
                } else {
                    rw = 5;
                    rh = 5;
                }
            }
            const int hiX = std::min(maxX, map.width - 1 - rw);
            const int hiZ = std::min(maxZ, map.height - 1 - rh);
            if (hiX < minX || hiZ < minZ) {
                continue;
            }
            int rx = rng.rangeInt(minX, hiX);
            int rz = rng.rangeInt(minZ, hiZ);
            if ((rx & 1) == 0) rx = (rx + 1 <= hiX) ? (rx + 1) : (rx - 1);
            if ((rz & 1) == 0) rz = (rz + 1 <= hiZ) ? (rz + 1) : (rz - 1);
            if (rx < 1 || rz < 1) {
                continue;
            }
            if (canPlaceRoom(map, rx, rz, rw, rh)) {
                addRoom(map, rx, rz, rw, rh, false, false);
                return true;
            }
        }
        return false;
    };

    // Guarantee at least 2 regular rooms per quadrant.
    for (int rep = 0; rep < 2; ++rep) {
        tryPlaceSideRoom(1, midX - 2, 1, midZ - 2, false);
        tryPlaceSideRoom(midX, map.width - 4, 1, midZ - 2, false);
        tryPlaceSideRoom(1, midX - 2, midZ, map.height - 4, false);
        tryPlaceSideRoom(midX, map.width - 4, midZ, map.height - 4, false);
    }

    const int targetTotalRooms = static_cast<int>(map.rooms.size()) + targetSideRooms;
    while (static_cast<int>(map.rooms.size()) < targetTotalRooms) {
        if (!tryPlaceSideRoom(1, map.width - 4, 1, map.height - 4, true)) {
            break;
        }
    }

    // 4. Carve corridors around rooms (sealed vaults remain untouched).
    carveCorridors(map, rng);

    // 5. Connect all non-vault rooms & corridors into 1 single graph + escape loops.
    connectAllRegionsCoop(map, rng);

    // 6. Braid ~45% of dead ends into loops (without breaching sealed vaults).
    braidDeadEndsCoop(map, rng, vaults);

    // 7. Open the single sealed vault entrance door & place flanking Dual Console pairs outside each vault.
    for (const auto& vp : vaults) {
        map.setCell(vp.doorCell, CellType::Doorway);

        DoorData vaultDoor;
        vaultDoor.id = static_cast<int>(map.doors.size());
        vaultDoor.cell = vp.doorCell;
        vaultDoor.orientation = vp.orientation;
        vaultDoor.initialState = DoorState::Closed;
        vaultDoor.worldPos = tileToWorld(vp.doorCell, 0.0f);
        vaultDoor.sector = map.getSector(vp.doorCell);
        vaultDoor.isVaultDoor = true;
        map.doors.push_back(vaultDoor);

        const glm::vec3 perp = (vp.orientation == DoorOrientation::EastWest)
                                   ? glm::vec3(0.0f, 0.0f, 1.0f)
                                   : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 basePos = vaultDoor.worldPos + vp.outwardDir * 2.15f;

        DualConsolePairData dc;
        dc.id = static_cast<int>(map.dualConsoles.size());
        dc.isExit = false;
        dc.vaultDoorId = vaultDoor.id;
        dc.posA = basePos - perp * 1.10f;
        dc.posB = basePos + perp * 1.10f;
        dc.cellA = worldToTile(dc.posA);
        dc.cellB = worldToTile(dc.posB);
        dc.facingA = vp.outwardDir;
        dc.facingB = vp.outwardDir;
        dc.sector = map.getSector(dc.cellA);
        map.dualConsoles.push_back(dc);
    }

    // 8. Place regular security doors across the Mega-Maze.
    placeDoorsCoop(map, cfg, rng);

    // 9. Compute non-vault main connectivity and pick random separated player spawns in distinct sectors.
    const std::vector<int> mainBfs = computeBfsDistancesNoVault(map, exitRoom.center());
    pickCoopSeparatedSpawns(map, mainBfs, rng);

    const std::vector<int> bfs1 = computeBfsDistancesNoVault(map, map.spawnCell);
    const std::vector<int> bfs2 = computeBfsDistancesNoVault(map, map.coopSpawnCell2);

    // 10. Place hiding lockers across all 4 sectors outside vaults.
    placeLockersCoop(map, cfg, bfs1, rng);

    // 11. Place 6/7/8 Energy Cores (outside vaults, reachable from BOTH spawns) + Batteries/Glowsticks + Vault Loot.
    placeItemsCoop(map, cfg, bfs1, bfs2, rng);

    // 12. Place Sentinel, Listener, and Mimic UNIT-09 spawns (>= 18m from BOTH player spawns) & patrol waypoints.
    placeMonsterSpawnsAndWaypointsCoop(map, cfg, bfs1, bfs2, rng);

    // 13. Place industrial ceiling lights, emergency lights, sector signs, exit sign, and props.
    placeLightsAndPropsCoop(map, rng);

    // 14. Final non-vault reachability validation safety net.
    ensureFullReachabilityCoop(map);

    // 15. Deterministic environmental storytelling pass (separate RNG, zero layout impact).
    placeEnvironmentalLore(map, seed);

    // 16. Deterministic challenge-mode bonus supplies pass (separate RNG; no-op on Nightmare).
    placeChallengeBonusSupplies(map, seed, cfg, challengeMode);

    // Thrown gadgets (noise decoys & flashbangs), appended last.
    placeThrowableSupplies(map, seed, cfg);

    return map;
}

} // namespace horror

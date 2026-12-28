#include "world/Pathfinder.hpp"

#include "core/Math.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <queue>
#include <vector>

namespace horror {
namespace {

constexpr int kDirX[4] = {1, -1, 0, 0};
constexpr int kDirZ[4] = {0, 0, 1, -1};

struct OpenNode {
    float f = 0.0f;
    float g = 0.0f;
    int idx = 0;

    bool operator>(const OpenNode& other) const noexcept {
        if (f != other.f) return f > other.f;
        if (g != other.g) return g < other.g;
        return idx > other.idx;
    }
};

struct SlabHit {
    bool hit = false;
    float t = 0.0f;
    glm::vec3 normal{0.0f};
};

// Exact 2D ray-AABB intersection in XZ over [tMinAllowed, tMaxAllowed].
SlabHit intersectRayAabbXZ(float ox, float oz, float dx, float dz,
                           float minX, float maxX, float minZ, float maxZ,
                           float tMinAllowed, float tMaxAllowed) noexcept {
    constexpr float kEps = 1e-7f;
    float tNear = tMinAllowed;
    float tFar = tMaxAllowed;
    glm::vec3 nearNormal(0.0f);

    // X slab
    if (std::abs(dx) < kEps) {
        if (ox < minX || ox > maxX) {
            return {};
        }
    } else {
        const float invDx = 1.0f / dx;
        float tx1 = (minX - ox) * invDx;
        float tx2 = (maxX - ox) * invDx;
        glm::vec3 nx(-1.0f, 0.0f, 0.0f);
        if (tx1 > tx2) {
            std::swap(tx1, tx2);
            nx = glm::vec3(1.0f, 0.0f, 0.0f);
        }
        if (tx1 > tNear) {
            tNear = tx1;
            nearNormal = nx;
        }
        if (tx2 < tFar) {
            tFar = tx2;
        }
        if (tNear > tFar) {
            return {};
        }
    }

    // Z slab
    if (std::abs(dz) < kEps) {
        if (oz < minZ || oz > maxZ) {
            return {};
        }
    } else {
        const float invDz = 1.0f / dz;
        float tz1 = (minZ - oz) * invDz;
        float tz2 = (maxZ - oz) * invDz;
        glm::vec3 nz(0.0f, 0.0f, -1.0f);
        if (tz1 > tz2) {
            std::swap(tz1, tz2);
            nz = glm::vec3(0.0f, 0.0f, 1.0f);
        }
        if (tz1 > tNear) {
            tNear = tz1;
            nearNormal = nz;
        }
        if (tz2 < tFar) {
            tFar = tz2;
        }
        if (tNear > tFar) {
            return {};
        }
    }

    if (tNear < tMinAllowed || tNear > tMaxAllowed) {
        return {};
    }

    // If ray started inside the slab, pick a sensible outward normal opposing ray direction.
    if (nearNormal.x == 0.0f && nearNormal.z == 0.0f) {
        if (std::abs(dx) >= std::abs(dz)) {
            nearNormal = glm::vec3((dx >= 0.0f) ? -1.0f : 1.0f, 0.0f, 0.0f);
        } else {
            nearNormal = glm::vec3(0.0f, 0.0f, (dz >= 0.0f) ? -1.0f : 1.0f);
        }
    }

    return SlabHit{true, tNear, nearNormal};
}

SlabHit testClosedDoorInCell(const BunkerMap& map,
                             const std::vector<bool>& doorClosedById,
                             int gx, int gz,
                             float ox, float oz, float dx, float dz,
                             float tEntry, float tExit,
                             int& outDoorId) noexcept {
    const int doorId = map.findDoorAt(gx, gz);
    if (doorId < 0) {
        return {};
    }
    if (static_cast<std::size_t>(doorId) >= doorClosedById.size() ||
        !doorClosedById[static_cast<std::size_t>(doorId)]) {
        return {};
    }

    const DoorData* door = map.getDoor(doorId);
    const float cellMinX = static_cast<float>(gx) * TILE_SIZE;
    const float cellMaxX = static_cast<float>(gx + 1) * TILE_SIZE;
    const float cellMinZ = static_cast<float>(gz) * TILE_SIZE;
    const float cellMaxZ = static_cast<float>(gz + 1) * TILE_SIZE;

    float minX = cellMinX;
    float maxX = cellMaxX;
    float minZ = cellMinZ;
    float maxZ = cellMaxZ;

    if (door != nullptr) {
        constexpr float kDoorHalfThickness = 0.14f;
        if (door->orientation == DoorOrientation::NorthSouth) {
            // Use precise centered slab when flanked by walls; fall back to full cell otherwise.
            if (map.isWall(gx - 1, gz) && map.isWall(gx + 1, gz)) {
                const float midZ = (static_cast<float>(gz) + 0.5f) * TILE_SIZE;
                minZ = midZ - kDoorHalfThickness;
                maxZ = midZ + kDoorHalfThickness;
            }
        } else {
            if (map.isWall(gx, gz - 1) && map.isWall(gx, gz + 1)) {
                const float midX = (static_cast<float>(gx) + 0.5f) * TILE_SIZE;
                minX = midX - kDoorHalfThickness;
                maxX = midX + kDoorHalfThickness;
            }
        }
    }

    const SlabHit hit = intersectRayAabbXZ(ox, oz, dx, dz, minX, maxX, minZ, maxZ, tEntry, tExit);
    if (hit.hit) {
        outDoorId = doorId;
    }
    return hit;
}

} // namespace

std::vector<GridCoord> Pathfinder::findPath(
    const BunkerMap& map,
    const std::vector<bool>& doorClosedById,
    GridCoord start,
    GridCoord goal,
    float closedDoorPenalty) {

    if (!map.isWalkable(start) || !map.isWalkable(goal)) {
        return {};
    }
    if (start == goal) {
        return {start};
    }

    const int width = map.width;
    const int height = map.height;
    const std::size_t total = static_cast<std::size_t>(width * height);
    const float kInf = std::numeric_limits<float>::infinity();

    std::vector<float> gScore(total, kInf);
    std::vector<int> cameFrom(total, -1);
    std::vector<uint8_t> closed(total, 0);

    const int startIdx = start.z * width + start.x;
    const int goalIdx = goal.z * width + goal.x;
    const bool closedDoorImpassable = (closedDoorPenalty < 0.0f) || std::isinf(closedDoorPenalty);

    std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> openSet;
    gScore[static_cast<std::size_t>(startIdx)] = 0.0f;
    openSet.push(OpenNode{static_cast<float>(manhattanDist(start, goal)), 0.0f, startIdx});

    while (!openSet.empty()) {
        const OpenNode cur = openSet.top();
        openSet.pop();

        if (closed[static_cast<std::size_t>(cur.idx)]) {
            continue;
        }
        if (cur.idx == goalIdx) {
            std::vector<GridCoord> path;
            int trace = goalIdx;
            while (trace != -1) {
                path.push_back(GridCoord{trace % width, trace / width});
                trace = cameFrom[static_cast<std::size_t>(trace)];
            }
            std::reverse(path.begin(), path.end());
            return path;
        }

        closed[static_cast<std::size_t>(cur.idx)] = 1;
        const int cx = cur.idx % width;
        const int cz = cur.idx / width;

        for (int d = 0; d < 4; ++d) {
            const int nx = cx + kDirX[d];
            const int nz = cz + kDirZ[d];
            if (!map.isWalkable(nx, nz)) {
                continue;
            }
            const int nIdx = nz * width + nx;
            if (closed[static_cast<std::size_t>(nIdx)]) {
                continue;
            }

            float stepCost = 1.0f;
            if (map.isDoorClosedAt(nx, nz, doorClosedById)) {
                if (closedDoorImpassable) {
                    continue;
                }
                stepCost += closedDoorPenalty;
            }

            const float tentativeG = cur.g + stepCost;
            if (tentativeG < gScore[static_cast<std::size_t>(nIdx)]) {
                gScore[static_cast<std::size_t>(nIdx)] = tentativeG;
                cameFrom[static_cast<std::size_t>(nIdx)] = cur.idx;
                const float h = static_cast<float>(manhattanDist(GridCoord{nx, nz}, goal));
                openSet.push(OpenNode{tentativeG + h, tentativeG, nIdx});
            }
        }
    }

    return {};
}

RaycastHit Pathfinder::raycast(
    const BunkerMap& map,
    const std::vector<bool>& doorClosedById,
    const glm::vec3& origin,
    const glm::vec3& dir,
    float maxDistance) {

    RaycastHit result;
    result.distance = std::max(0.0f, maxDistance);
    result.hitPos = origin;

    const float dirLen = std::hypot(dir.x, dir.z);
    if (dirLen < 1e-7f || maxDistance <= 0.0f || map.width <= 0 || map.height <= 0) {
        result.distance = 0.0f;
        return result;
    }

    const float dx = dir.x / dirLen;
    const float dz = dir.z / dirLen;
    const float ox = origin.x;
    const float oz = origin.z;

    int cx = static_cast<int>(std::floor(ox / TILE_SIZE));
    int cz = static_cast<int>(std::floor(oz / TILE_SIZE));

    if (map.isWall(cx, cz)) {
        result.hit = true;
        result.distance = 0.0f;
        result.cell = GridCoord{cx, cz};
        result.hitPos = origin;
        result.hitNormal = glm::vec3(-dx, 0.0f, -dz);
        result.doorId = -1;
        return result;
    }

    const float kInf = std::numeric_limits<float>::infinity();
    const int stepX = (dx > 1e-7f) ? 1 : ((dx < -1e-7f) ? -1 : 0);
    const int stepZ = (dz > 1e-7f) ? 1 : ((dz < -1e-7f) ? -1 : 0);

    const float tDeltaX = (stepX != 0) ? (TILE_SIZE / std::abs(dx)) : kInf;
    const float tDeltaZ = (stepZ != 0) ? (TILE_SIZE / std::abs(dz)) : kInf;

    float tMaxX = kInf;
    if (stepX > 0) {
        tMaxX = (static_cast<float>(cx + 1) * TILE_SIZE - ox) / dx;
    } else if (stepX < 0) {
        tMaxX = (static_cast<float>(cx) * TILE_SIZE - ox) / dx;
    }

    float tMaxZ = kInf;
    if (stepZ > 0) {
        tMaxZ = (static_cast<float>(cz + 1) * TILE_SIZE - oz) / dz;
    } else if (stepZ < 0) {
        tMaxZ = (static_cast<float>(cz) * TILE_SIZE - oz) / dz;
    }

    // Check closed door inside starting cell before first boundary crossing.
    {
        const float tExit = std::min(maxDistance, std::min(tMaxX, tMaxZ));
        int doorId = -1;
        const SlabHit doorHit = testClosedDoorInCell(map, doorClosedById, cx, cz,
                                                     ox, oz, dx, dz, 0.0f, tExit, doorId);
        if (doorHit.hit) {
            result.hit = true;
            result.distance = doorHit.t;
            result.cell = GridCoord{cx, cz};
            result.hitPos = glm::vec3(ox + dx * doorHit.t, origin.y, oz + dz * doorHit.t);
            result.hitNormal = doorHit.normal;
            result.doorId = doorId;
            return result;
        }
    }

    constexpr float kCornerEps = 1e-5f;
    const int maxSteps = (map.width + map.height) * 4 + 16;

    for (int step = 0; step < maxSteps; ++step) {
        const float nextT = std::min(tMaxX, tMaxZ);
        if (nextT > maxDistance) {
            break;
        }

        float tEnter = nextT;
        glm::vec3 hitNormal(0.0f);

        if (stepX != 0 && stepZ != 0 && std::abs(tMaxX - tMaxZ) <= kCornerEps) {
            // Exact corner crossing: block if either orthogonally adjacent corner cell is a wall,
            // preventing diagonal line-of-sight leaks through wall corners.
            const bool wallX = map.isWall(cx + stepX, cz);
            const bool wallZ = map.isWall(cx, cz + stepZ);
            if (wallX || wallZ) {
                result.hit = true;
                result.distance = tEnter;
                result.cell = wallX ? GridCoord{cx + stepX, cz} : GridCoord{cx, cz + stepZ};
                result.hitPos = glm::vec3(ox + dx * tEnter, origin.y, oz + dz * tEnter);
                result.hitNormal = wallX ? glm::vec3(static_cast<float>(-stepX), 0.0f, 0.0f)
                                         : glm::vec3(0.0f, 0.0f, static_cast<float>(-stepZ));
                result.doorId = -1;
                return result;
            }
            cx += stepX;
            tMaxX += tDeltaX;
            cz += stepZ;
            tMaxZ += tDeltaZ;
            hitNormal = glm::vec3(static_cast<float>(-stepX), 0.0f, static_cast<float>(-stepZ));
        } else if (tMaxX < tMaxZ) {
            tEnter = tMaxX;
            cx += stepX;
            tMaxX += tDeltaX;
            hitNormal = glm::vec3(static_cast<float>(-stepX), 0.0f, 0.0f);
        } else {
            tEnter = tMaxZ;
            cz += stepZ;
            tMaxZ += tDeltaZ;
            hitNormal = glm::vec3(0.0f, 0.0f, static_cast<float>(-stepZ));
        }

        if (map.isWall(cx, cz)) {
            result.hit = true;
            result.distance = tEnter;
            result.cell = GridCoord{cx, cz};
            result.hitPos = glm::vec3(ox + dx * tEnter, origin.y, oz + dz * tEnter);
            result.hitNormal = hitNormal;
            result.doorId = -1;
            return result;
        }

        const float tExit = std::min(maxDistance, std::min(tMaxX, tMaxZ));
        int doorId = -1;
        const SlabHit doorHit = testClosedDoorInCell(map, doorClosedById, cx, cz,
                                                     ox, oz, dx, dz, tEnter, tExit, doorId);
        if (doorHit.hit) {
            result.hit = true;
            result.distance = doorHit.t;
            result.cell = GridCoord{cx, cz};
            result.hitPos = glm::vec3(ox + dx * doorHit.t, origin.y, oz + dz * doorHit.t);
            result.hitNormal = doorHit.normal;
            result.doorId = doorId;
            return result;
        }
    }

    result.hit = false;
    result.distance = maxDistance;
    result.hitPos = glm::vec3(ox + dx * maxDistance, origin.y, oz + dz * maxDistance);
    return result;
}

bool Pathfinder::hasLineOfSight(
    const BunkerMap& map,
    const std::vector<bool>& doorClosedById,
    const glm::vec3& from,
    const glm::vec3& to) {

    const GridCoord fromCell = worldToTile(from);
    const GridCoord toCell = worldToTile(to);
    if (map.isWall(fromCell) || map.isWall(toCell)) {
        return false;
    }

    const glm::vec3 delta = to - from;
    const float dist = std::hypot(delta.x, delta.z);
    if (dist < 1e-5f) {
        return true;
    }

    const RaycastHit hit = raycast(map, doorClosedById, from, delta, dist);
    return !hit.hit || hit.distance >= dist - 1e-4f;
}

float Pathfinder::raycastWallDistance(
    const BunkerMap& map,
    const std::vector<bool>& doorClosedById,
    const glm::vec3& origin,
    const glm::vec3& dir,
    float maxDistance) {

    return raycast(map, doorClosedById, origin, dir, maxDistance).distance;
}

float Pathfinder::raycastWallDistance(
    const BunkerMap& map,
    const glm::vec3& origin,
    const glm::vec3& dir,
    float maxDistance) {

    static const std::vector<bool> kNoDoors;
    return raycast(map, kNoDoors, origin, dir, maxDistance).distance;
}

} // namespace horror

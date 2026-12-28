#pragma once

#include "core/Types.hpp"
#include "world/BunkerMap.hpp"

#include <glm/vec3.hpp>
#include <vector>

namespace horror {

struct RaycastHit {
    bool hit = false;
    float distance = 0.0f;
    GridCoord cell{};
    glm::vec3 hitPos{0.0f};
    glm::vec3 hitNormal{0.0f};
    int doorId = -1; // >= 0 if blocked by a closed door, -1 if wall or out-of-bounds
};

class Pathfinder {
public:
    // A* shortest path on the 4-connected 2D bunker grid with Manhattan heuristic.
    // Returns cells from start to goal inclusive, or an empty vector if unreachable.
    // Closed doors add closedDoorPenalty to the normal step cost (1.0f).
    // Passing a negative or infinite closedDoorPenalty treats closed doors as impassable.
    static std::vector<GridCoord> findPath(
        const BunkerMap& map,
        const std::vector<bool>& doorClosedById,
        GridCoord start,
        GridCoord goal,
        float closedDoorPenalty = DEFAULT_CLOSED_DOOR_PENALTY);

    // Exact 2D DDA grid raycast testing unobstructed line of sight between from and to (XZ plane).
    // Blocked by walls, out-of-bounds, and closed doors.
    static bool hasLineOfSight(
        const BunkerMap& map,
        const std::vector<bool>& doorClosedById,
        const glm::vec3& from,
        const glm::vec3& to);

    // Casts a 2D ray in the XZ plane and returns distance to nearest wall or closed door,
    // clamped to maxDistance.
    static float raycastWallDistance(
        const BunkerMap& map,
        const std::vector<bool>& doorClosedById,
        const glm::vec3& origin,
        const glm::vec3& dir,
        float maxDistance = 64.0f);

    // Convenience overload ignoring doors (walls only).
    static float raycastWallDistance(
        const BunkerMap& map,
        const glm::vec3& origin,
        const glm::vec3& dir,
        float maxDistance = 64.0f);

    // Full 2D DDA raycast returning hit distance, position, surface normal, cell, and doorId.
    static RaycastHit raycast(
        const BunkerMap& map,
        const std::vector<bool>& doorClosedById,
        const glm::vec3& origin,
        const glm::vec3& dir,
        float maxDistance = 64.0f);
};

} // namespace horror

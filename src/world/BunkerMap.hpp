#pragma once

#include "core/Types.hpp"

#include <cstdint>
#include <glm/vec3.hpp>
#include <vector>

namespace horror {

struct RoomInfo {
    int id = 0;
    int x = 0;
    int z = 0;
    int w = 0;
    int h = 0;
    SectorId sector = SectorId::SectorA;
    bool isSpawn = false;
    bool isExit = false;
    bool isVault = false;

    constexpr GridCoord center() const noexcept {
        return GridCoord{x + w / 2, z + h / 2};
    }

    constexpr bool contains(int gx, int gz) const noexcept {
        return gx >= x && gx < x + w && gz >= z && gz < z + h;
    }
};

struct DoorData {
    int id = -1;
    GridCoord cell{};
    DoorOrientation orientation = DoorOrientation::NorthSouth;
    DoorState initialState = DoorState::Closed;
    glm::vec3 worldPos{0.0f};
    SectorId sector = SectorId::SectorA;
    bool isVaultDoor = false;
};

struct DualConsolePairData {
    int id = -1;
    bool isExit = false;
    int vaultDoorId = -1;
    GridCoord cellA{};
    GridCoord cellB{};
    glm::vec3 posA{0.0f};
    glm::vec3 posB{0.0f};
    glm::vec3 facingA{0.0f, 0.0f, 1.0f};
    glm::vec3 facingB{0.0f, 0.0f, 1.0f};
    SectorId sector = SectorId::SectorA;
};

struct LockerData {
    int id = -1;
    GridCoord cell{};
    glm::vec3 worldPos{0.0f};   // Center of locker body flush against backing wall
    glm::vec3 facingDir{0.0f, 0.0f, 1.0f}; // Unit direction looking out of locker vents
    glm::vec3 standPos{0.0f};   // Walkable floor point directly in front of locker
    SectorId sector = SectorId::SectorA;
};

struct ItemSpawn {
    ItemType type = ItemType::EnergyCore;
    GridCoord cell{};
    glm::vec3 pos{0.0f};
    int sector = 0; // static_cast<int>(SectorId)
};

struct CeilingLight {
    glm::vec3 pos{0.0f};
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    bool flickering = false;
    float phase = 0.0f;
    bool isEmergency = false;
};

struct PropPlacement {
    PropType type = PropType::Pillar;
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    float yaw = 0.0f;
    glm::vec3 scale{1.0f};
    SectorId sector = SectorId::SectorA;
};

struct MonsterSpawnPoint {
    MonsterType type = MonsterType::Sentinel;
    GridCoord cell{};
    glm::vec3 pos{0.0f};
    int escalationWave = 0; // 0 = start, 1 = mid-run escalation, 2 = late-run escalation
};

struct LoreClueData {
    int id = -1;
    uint8_t clueIndex = 0;
    LorePropType propType = LorePropType::BrokenTerminal;
    GridCoord cell{};
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    float yaw = 0.0f;
    SectorId sector = SectorId::SectorA;
};

struct LoreGraffitiData {
    LoreGraffitiType type = LoreGraffitiType::DontAnswer;
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    float yaw = 0.0f;
    float width = 1.28f;
    float height = 0.64f;
    SectorId sector = SectorId::SectorA;
};

struct LoreVisualPropData {
    LoreVisualPropType type = LoreVisualPropType::CrackedVisor;
    glm::vec3 pos{0.0f};
    float yaw = 0.0f;
    SectorId sector = SectorId::SectorA;
};

struct BunkerMap {
    uint64_t seed = 0;
    Difficulty difficulty = Difficulty::Medium;
    int width = 0;
    int height = 0;

    // Row-major grids indexed by (gz * width + gx)
    std::vector<CellType> cells;
    std::vector<SectorId> sectors;
    std::vector<int> doorIdGrid; // -1 if no door at cell, else index into doors

    std::vector<RoomInfo> rooms;
    std::vector<DoorData> doors;
    std::vector<LockerData> lockers;
    std::vector<ItemSpawn> itemSpawns;
    std::vector<CeilingLight> ceilingLights;
    std::vector<PropPlacement> props;

    GridCoord spawnCell{};
    glm::vec3 spawnPos{0.0f};
    bool isCoop = false;
    GridCoord coopSpawnCell2{};
    glm::vec3 coopSpawnPos2{0.0f};
    GridCoord exitCell{};
    glm::vec3 exitPos{0.0f};
    glm::vec3 exitFacingDir{0.0f, 0.0f, 1.0f};
    std::vector<DualConsolePairData> dualConsoles;

    std::vector<MonsterSpawnPoint> monsterSpawnCells;
    std::vector<GridCoord> patrolWaypoints;

    std::vector<LoreClueData> loreClues;
    std::vector<LoreGraffitiData> loreGraffiti;
    std::vector<LoreVisualPropData> loreVisualProps;

    void resize(int w, int h, CellType fillCell = CellType::Wall);
    void assignDefaultSectors();
    void rebuildDoorLookup();

    bool inBounds(int gx, int gz) const noexcept;
    bool inBounds(GridCoord c) const noexcept { return inBounds(c.x, c.z); }

    CellType cellAt(int gx, int gz) const noexcept;
    CellType cellAt(GridCoord c) const noexcept { return cellAt(c.x, c.z); }
    void setCell(int gx, int gz, CellType type);
    void setCell(GridCoord c, CellType type) { setCell(c.x, c.z, type); }

    bool isWalkable(int gx, int gz) const noexcept;
    bool isWalkable(GridCoord c) const noexcept { return isWalkable(c.x, c.z); }

    bool isWall(int gx, int gz) const noexcept;
    bool isWall(GridCoord c) const noexcept { return isWall(c.x, c.z); }

    SectorId getSector(int gx, int gz) const noexcept;
    SectorId getSector(GridCoord c) const noexcept { return getSector(c.x, c.z); }

    int findDoorAt(int gx, int gz) const noexcept;
    int findDoorAt(GridCoord c) const noexcept { return findDoorAt(c.x, c.z); }

    const DoorData* getDoor(int doorId) const noexcept;
    const LockerData* getLocker(int lockerId) const noexcept;
    const DualConsolePairData* getDualConsole(int consoleId) const noexcept;
    const LoreClueData* getLoreClue(int clueId) const noexcept;
    const RoomInfo* findRoomAt(int gx, int gz) const noexcept;

    bool isDoorClosedAt(int gx, int gz, const std::vector<bool>& doorClosedById) const noexcept;
    std::vector<GridCoord> walkableNeighbors(GridCoord c) const;

    float worldWidth() const noexcept { return static_cast<float>(width) * TILE_SIZE; }
    float worldDepth() const noexcept { return static_cast<float>(height) * TILE_SIZE; }
};

} // namespace horror

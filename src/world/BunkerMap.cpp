#include "world/BunkerMap.hpp"

#include <algorithm>
#include <cstddef>

namespace horror {

void BunkerMap::resize(int w, int h, CellType fillCell) {
    width = std::max(0, w);
    height = std::max(0, h);
    const std::size_t total = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    cells.assign(total, fillCell);
    sectors.assign(total, SectorId::SectorA);
    doorIdGrid.assign(total, -1);
    assignDefaultSectors();
}

void BunkerMap::assignDefaultSectors() {
    if (width <= 0 || height <= 0) {
        return;
    }
    const int midX = width / 2;
    const int midZ = height / 2;
    for (int gz = 0; gz < height; ++gz) {
        for (int gx = 0; gx < width; ++gx) {
            SectorId sec = SectorId::SectorA;
            if (gx >= midX && gz < midZ) {
                sec = SectorId::SectorB;
            } else if (gx < midX && gz >= midZ) {
                sec = SectorId::SectorC;
            } else if (gx >= midX && gz >= midZ) {
                sec = SectorId::SectorD;
            }
            sectors[static_cast<std::size_t>(gz * width + gx)] = sec;
        }
    }
}

void BunkerMap::rebuildDoorLookup() {
    const std::size_t total = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    doorIdGrid.assign(total, -1);
    for (std::size_t i = 0; i < doors.size(); ++i) {
        doors[i].id = static_cast<int>(i);
        const GridCoord c = doors[i].cell;
        if (inBounds(c)) {
            doorIdGrid[static_cast<std::size_t>(c.z * width + c.x)] = doors[i].id;
        }
    }
}

bool BunkerMap::inBounds(int gx, int gz) const noexcept {
    return gx >= 0 && gx < width && gz >= 0 && gz < height;
}

CellType BunkerMap::cellAt(int gx, int gz) const noexcept {
    if (!inBounds(gx, gz)) {
        return CellType::Wall;
    }
    return cells[static_cast<std::size_t>(gz * width + gx)];
}

void BunkerMap::setCell(int gx, int gz, CellType type) {
    if (!inBounds(gx, gz)) {
        return;
    }
    cells[static_cast<std::size_t>(gz * width + gx)] = type;
}

bool BunkerMap::isWalkable(int gx, int gz) const noexcept {
    if (!inBounds(gx, gz)) {
        return false;
    }
    return cells[static_cast<std::size_t>(gz * width + gx)] != CellType::Wall;
}

bool BunkerMap::isWall(int gx, int gz) const noexcept {
    return !isWalkable(gx, gz);
}

SectorId BunkerMap::getSector(int gx, int gz) const noexcept {
    if (!inBounds(gx, gz) || sectors.empty()) {
        return SectorId::SectorA;
    }
    return sectors[static_cast<std::size_t>(gz * width + gx)];
}

int BunkerMap::findDoorAt(int gx, int gz) const noexcept {
    if (!inBounds(gx, gz)) {
        return -1;
    }
    const std::size_t idx = static_cast<std::size_t>(gz * width + gx);
    if (idx < doorIdGrid.size()) {
        const int id = doorIdGrid[idx];
        if (id >= 0) {
            return id;
        }
    }
    // Fallback linear scan in case a caller edited `doors` directly without calling rebuildDoorLookup().
    for (std::size_t i = 0; i < doors.size(); ++i) {
        if (doors[i].cell.x == gx && doors[i].cell.z == gz) {
            return (doors[i].id >= 0) ? doors[i].id : static_cast<int>(i);
        }
    }
    return -1;
}

const DoorData* BunkerMap::getDoor(int doorId) const noexcept {
    if (doorId < 0 || static_cast<std::size_t>(doorId) >= doors.size()) {
        return nullptr;
    }
    return &doors[static_cast<std::size_t>(doorId)];
}

const LockerData* BunkerMap::getLocker(int lockerId) const noexcept {
    if (lockerId < 0 || static_cast<std::size_t>(lockerId) >= lockers.size()) {
        return nullptr;
    }
    return &lockers[static_cast<std::size_t>(lockerId)];
}

const DualConsolePairData* BunkerMap::getDualConsole(int consoleId) const noexcept {
    if (consoleId < 0 || static_cast<std::size_t>(consoleId) >= dualConsoles.size()) {
        return nullptr;
    }
    return &dualConsoles[static_cast<std::size_t>(consoleId)];
}

const LoreClueData* BunkerMap::getLoreClue(int clueId) const noexcept {
    if (clueId < 0 || static_cast<std::size_t>(clueId) >= loreClues.size()) {
        return nullptr;
    }
    return &loreClues[static_cast<std::size_t>(clueId)];
}

const RoomInfo* BunkerMap::findRoomAt(int gx, int gz) const noexcept {
    for (const auto& room : rooms) {
        if (room.contains(gx, gz)) {
            return &room;
        }
    }
    return nullptr;
}

bool BunkerMap::isDoorClosedAt(int gx, int gz, const std::vector<bool>& doorClosedById) const noexcept {
    const int doorId = findDoorAt(gx, gz);
    if (doorId < 0) {
        return false;
    }
    const std::size_t idx = static_cast<std::size_t>(doorId);
    return idx < doorClosedById.size() && doorClosedById[idx];
}

std::vector<GridCoord> BunkerMap::walkableNeighbors(GridCoord c) const {
    static constexpr int kDx[4] = {1, -1, 0, 0};
    static constexpr int kDz[4] = {0, 0, 1, -1};
    std::vector<GridCoord> result;
    result.reserve(4);
    for (int d = 0; d < 4; ++d) {
        const int nx = c.x + kDx[d];
        const int nz = c.z + kDz[d];
        if (isWalkable(nx, nz)) {
            result.push_back(GridCoord{nx, nz});
        }
    }
    return result;
}

} // namespace horror

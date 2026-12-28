#pragma once

#include "core/Types.hpp"
#include "world/BunkerMap.hpp"

#include <cstdint>

namespace horror {

class MazeGenerator {
public:
    // Deterministically generates a connected, braided bunker layout for the given seed and difficulty.
    // Guarantees reachability of exit, all energy cores, all pickups, lockers, and monster spawns.
    static BunkerMap generate(uint64_t seed,
                              Difficulty difficulty,
                              ChallengeMode challengeMode = ChallengeMode::Nightmare);

    // Deterministically generates a 2-player Co-op Mega-Maze (35x35 / 45x45 / 55x55) with
    // random separated spawns in different sectors, Exit + Supply Vault Dual Consoles,
    // 6/7/8 Energy Cores outside vaults, and Sentinel/Listener/Mimic spawns.
    static BunkerMap generateCoop(uint64_t seed,
                                  Difficulty difficulty,
                                  ChallengeMode challengeMode = ChallengeMode::Nightmare);
};

} // namespace horror

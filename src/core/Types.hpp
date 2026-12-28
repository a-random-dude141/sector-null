#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <glm/vec3.hpp>

namespace horror {

// World spatial constants (Right-handed Y-up OpenGL, meters).
inline constexpr float TILE_SIZE = 3.0f;
inline constexpr float WALL_HEIGHT = 3.2f;
inline constexpr float PLAYER_EYE_HEIGHT_STAND = 1.65f;
inline constexpr float PLAYER_EYE_HEIGHT_CROUCH = 1.05f;
inline constexpr float PLAYER_EYE_HEIGHT_DOWNED = 0.42f;
inline constexpr float PLAYER_RADIUS = 0.38f;
inline constexpr float DEFAULT_CLOSED_DOOR_PENALTY = 4.0f;
inline constexpr int MAX_THROWABLES_PER_TYPE = 3;

inline constexpr glm::vec3 COOP_HOST_GLOWSTICK_COLOR{0.20f, 1.00f, 0.55f};
inline constexpr glm::vec3 COOP_CLIENT_GLOWSTICK_COLOR{1.00f, 0.62f, 0.18f};

enum class GameMode : uint8_t {
    Singleplayer = 0,
    CoopHost = 1,
    CoopClient = 2
};

enum class PlayerLifeState : uint8_t {
    Alive = 0,
    Downed = 1,
    DeadSpectator = 2
};

enum class Difficulty : uint8_t {
    Small = 0,
    Medium = 1,
    Large = 2
};

inline constexpr const char* difficultyName(Difficulty difficulty) noexcept {
    switch (difficulty) {
        case Difficulty::Small:  return "KLEIN";
        case Difficulty::Medium: return "MITTEL";
        case Difficulty::Large:  return "GROSS";
    }
    return "MITTEL";
}

struct DifficultyConfig {
    Difficulty difficulty = Difficulty::Medium;
    int gridWidth = 25;
    int gridHeight = 25;
    int coreCount = 4;
    int startGlowsticks = 10;
    int batterySpawns = 6;
    int glowstickPackSpawns = 4;
    int lockerCount = 9;
    int initialMonsterCount = 2;
    int maxMonsterCount = 3;
    float baseSentinelSpeed = 4.9f;
    float baseListenerSpeed = 5.3f;
    float sentinelPatrolSpeed = 2.3f;
    float listenerPatrolSpeed = 2.0f;
    float batteryDrainPerSec = 0.75f; // Percentage points per second (0..100 scale)
    int supplyVaultCount = 0;
    bool hasMimic = false;
};

inline constexpr DifficultyConfig getDifficultyConfig(Difficulty difficulty) noexcept {
    switch (difficulty) {
        case Difficulty::Small:
            return DifficultyConfig{
                Difficulty::Small,
                19, 19,
                3,   // coreCount
                8,   // startGlowsticks
                4,   // batterySpawns
                3,   // glowstickPackSpawns
                6,   // lockerCount
                2,   // initialMonsterCount (1 Sentinel + 1 Listener)
                2,   // maxMonsterCount
                4.7f,
                5.1f,
                2.2f,
                1.9f,
                0.68f,
                0,
                false
            };
        case Difficulty::Medium:
            return DifficultyConfig{
                Difficulty::Medium,
                25, 25,
                4,   // coreCount
                10,  // startGlowsticks
                6,   // batterySpawns
                4,   // glowstickPackSpawns
                9,   // lockerCount
                2,   // initialMonsterCount
                3,   // maxMonsterCount (+1 Sentinel at 2 cores)
                4.9f,
                5.3f,
                2.3f,
                2.0f,
                0.75f,
                0,
                false
            };
        case Difficulty::Large:
            return DifficultyConfig{
                Difficulty::Large,
                31, 31,
                5,   // coreCount
                12,  // startGlowsticks
                8,   // batterySpawns
                5,   // glowstickPackSpawns
                12,  // lockerCount
                2,   // initialMonsterCount
                4,   // maxMonsterCount (+1 Sentinel at 2 cores, +1 Listener at 4 cores)
                5.15f,
                5.55f,
                2.4f,
                2.1f,
                0.85f,
                0,
                false
            };
    }
    return getDifficultyConfig(Difficulty::Medium);
}

inline constexpr DifficultyConfig getCoopDifficultyConfig(Difficulty difficulty) noexcept {
    switch (difficulty) {
        case Difficulty::Small:
            return DifficultyConfig{
                Difficulty::Small,
                35, 35,
                6,   // coreCount
                12,  // startGlowsticks
                10,  // batterySpawns
                6,   // glowstickPackSpawns
                14,  // lockerCount
                3,   // initialMonsterCount (1 Sentinel + 1 Listener + 1 Mimic)
                4,   // maxMonsterCount
                4.7f,
                5.1f,
                2.2f,
                1.9f,
                0.65f,
                1,   // supplyVaultCount
                true // hasMimic
            };
        case Difficulty::Medium:
            return DifficultyConfig{
                Difficulty::Medium,
                45, 45,
                7,   // coreCount
                14,  // startGlowsticks
                14,  // batterySpawns
                8,   // glowstickPackSpawns
                18,  // lockerCount
                4,   // initialMonsterCount (2 Sentinel + 1 Listener + 1 Mimic)
                5,   // maxMonsterCount
                4.9f,
                5.3f,
                2.3f,
                2.0f,
                0.72f,
                2,   // supplyVaultCount
                true // hasMimic
            };
        case Difficulty::Large:
            return DifficultyConfig{
                Difficulty::Large,
                55, 55,
                8,   // coreCount
                16,  // startGlowsticks
                18,  // batterySpawns
                10,  // glowstickPackSpawns
                24,  // lockerCount
                5,   // initialMonsterCount (2 Sentinel + 2 Listener + 1 Mimic)
                7,   // maxMonsterCount
                5.15f,
                5.55f,
                2.4f,
                2.1f,
                0.80f,
                2,   // supplyVaultCount
                true // hasMimic
            };
    }
    return getCoopDifficultyConfig(Difficulty::Medium);
}

enum class ChallengeMode : uint8_t {
    Easy = 0,
    Normal = 1,
    Nightmare = 2
};

inline constexpr ChallengeMode DEFAULT_CHALLENGE_MODE = ChallengeMode::Normal;

inline constexpr ChallengeMode clampChallengeMode(uint8_t raw) noexcept {
    switch (raw) {
        case 0: return ChallengeMode::Easy;
        case 1: return ChallengeMode::Normal;
        case 2: return ChallengeMode::Nightmare;
        default: return DEFAULT_CHALLENGE_MODE;
    }
}

inline constexpr const char* challengeModeName(ChallengeMode mode) noexcept {
    switch (mode) {
        case ChallengeMode::Easy:      return "LEICHT";
        case ChallengeMode::Normal:    return "NORMAL";
        case ChallengeMode::Nightmare: return "NIGHTMARE";
    }
    return "NORMAL";
}

inline constexpr const char* challengeModeSummary(ChallengeMode mode) noexcept {
    switch (mode) {
        case ChallengeMode::Easy:      return "3 TREFFER | LANGSAMES TEMPO | LANGE BATTERIE";
        case ChallengeMode::Normal:    return "2 TREFFER | FAIRE JAGD | STANDARD";
        case ChallengeMode::Nightmare: return "1-HIT-TOD | BRUTALES TEMPO | ORIGINAL";
    }
    return "2 TREFFER | FAIRE JAGD | STANDARD";
}

struct BalanceProfile {
    ChallengeMode mode = ChallengeMode::Normal;

    // Singleplayer survivability & escape window
    int spMaxHits = 2;
    float spHitGraceSec = 3.2f;
    float spAdrenalineStaminaBonus = 45.0f;
    float spAdrenalineSpeedMul = 1.12f;
    float spAdrenalineDurationSec = 2.4f;
    float spMonsterStunSec = 2.4f;
    float spSafeHealSec = 45.0f;

    // Co-op downed, revive & rescue balance
    float downedDuration = 110.0f;
    float reviveDuration = 3.0f;
    float reviveGraceDuration = 3.5f;
    float soloOverrideDuration = 4.5f;
    bool showDownedSectorHint = true;
    float coopPostHitBackoffSec = 5.0f;

    // Player locomotion, stamina & door defense
    float walkSpeed = 3.6f;
    float sprintSpeed = 6.3f;
    float crouchSpeed = 1.95f;
    float staminaDrain = 17.0f;
    float staminaRegen = 22.0f;
    float staminaRegenDelay = 0.8f;
    float staminaExhaustRecovery = 15.0f;
    float doorForceDuration = 4.0f;

    // Monster speed, capped escalation, senses & Mimic fairness
    float monsterSpeedScale = 0.87f;
    float patrolSpeedScale = 0.90f;
    float escalationPerCoreSp = 0.025f;
    float escalationPerCoreCoop = 0.025f;
    float maxEscalationMul = 1.12f;
    float visionScale = 0.82f;
    float sentinelVisionHalfAngleDeg = 44.0f;
    float hearingScale = 0.78f;
    float listenerWalkHearingScale = 0.75f;
    float alertDurationScale = 1.5f;
    float searchDurationScale = 0.78f;
    float mimicUnmaskCloseDist = 3.4f;
    float mimicRevealDuration = 0.75f;

    // Flashlight, battery, bonus supplies & atmosphere
    float batteryDrainScale = 0.55f;
    float batteryPickupPercent = 50.0f;
    float bonusBatteryRatio = 0.25f;
    int bonusGlowstickPacks = 1;
    float emergencyLightRange = 4.2f;
    float emergencyLightIntensity = 0.15f;
    glm::vec3 ambientColor{0.043f, 0.053f, 0.056f};
    float fogDensity = 0.125f;
    float flashRange = 21.2f;
    float flashInnerDeg = 15.8f;
    float flashOuterDeg = 31.5f;
};

inline constexpr BalanceProfile getBalanceProfile(ChallengeMode mode) noexcept {
    switch (mode) {
        case ChallengeMode::Easy:
            return BalanceProfile{
                ChallengeMode::Easy,
                3,      // spMaxHits
                3.8f,   // spHitGraceSec
                60.0f,  // spAdrenalineStaminaBonus
                1.15f,  // spAdrenalineSpeedMul
                2.8f,   // spAdrenalineDurationSec
                3.2f,   // spMonsterStunSec
                22.0f,  // spSafeHealSec
                150.0f, // downedDuration
                2.5f,   // reviveDuration
                4.5f,   // reviveGraceDuration
                3.5f,   // soloOverrideDuration
                true,   // showDownedSectorHint
                7.0f,   // coopPostHitBackoffSec
                3.8f,   // walkSpeed
                6.5f,   // sprintSpeed
                2.05f,  // crouchSpeed
                13.0f,  // staminaDrain
                28.0f,  // staminaRegen
                0.6f,   // staminaRegenDelay
                12.0f,  // staminaExhaustRecovery
                5.0f,   // doorForceDuration
                0.76f,  // monsterSpeedScale
                0.80f,  // patrolSpeedScale
                0.015f, // escalationPerCoreSp
                0.015f, // escalationPerCoreCoop
                1.08f,  // maxEscalationMul
                0.70f,  // visionScale
                40.0f,  // sentinelVisionHalfAngleDeg
                0.62f,  // hearingScale
                0.50f,  // listenerWalkHearingScale
                2.0f,   // alertDurationScale
                0.60f,  // searchDurationScale
                3.0f,   // mimicUnmaskCloseDist
                1.05f,  // mimicRevealDuration
                0.35f,  // batteryDrainScale
                60.0f,  // batteryPickupPercent
                0.50f,  // bonusBatteryRatio
                2,      // bonusGlowstickPacks
                5.5f,   // emergencyLightRange
                0.22f,  // emergencyLightIntensity
                glm::vec3{0.056f, 0.068f, 0.072f}, // ambientColor
                0.105f, // fogDensity
                23.0f,  // flashRange
                17.0f,  // flashInnerDeg
                34.0f   // flashOuterDeg
            };
        case ChallengeMode::Normal:
            return BalanceProfile{
                ChallengeMode::Normal,
                2,      // spMaxHits
                3.2f,   // spHitGraceSec
                45.0f,  // spAdrenalineStaminaBonus
                1.12f,  // spAdrenalineSpeedMul
                2.4f,   // spAdrenalineDurationSec
                2.4f,   // spMonsterStunSec
                45.0f,  // spSafeHealSec
                110.0f, // downedDuration
                3.0f,   // reviveDuration
                3.5f,   // reviveGraceDuration
                4.5f,   // soloOverrideDuration
                true,   // showDownedSectorHint
                5.0f,   // coopPostHitBackoffSec
                3.6f,   // walkSpeed
                6.3f,   // sprintSpeed
                1.95f,  // crouchSpeed
                17.0f,  // staminaDrain
                22.0f,  // staminaRegen
                0.8f,   // staminaRegenDelay
                15.0f,  // staminaExhaustRecovery
                4.0f,   // doorForceDuration
                0.87f,  // monsterSpeedScale
                0.90f,  // patrolSpeedScale
                0.025f, // escalationPerCoreSp
                0.025f, // escalationPerCoreCoop
                1.12f,  // maxEscalationMul
                0.82f,  // visionScale
                44.0f,  // sentinelVisionHalfAngleDeg
                0.78f,  // hearingScale
                0.75f,  // listenerWalkHearingScale
                1.5f,   // alertDurationScale
                0.78f,  // searchDurationScale
                3.4f,   // mimicUnmaskCloseDist
                0.75f,  // mimicRevealDuration
                0.55f,  // batteryDrainScale
                50.0f,  // batteryPickupPercent
                0.25f,  // bonusBatteryRatio
                1,      // bonusGlowstickPacks
                4.2f,   // emergencyLightRange
                0.15f,  // emergencyLightIntensity
                glm::vec3{0.043f, 0.053f, 0.056f}, // ambientColor
                0.125f, // fogDensity
                21.2f,  // flashRange
                15.8f,  // flashInnerDeg
                31.5f   // flashOuterDeg
            };
        case ChallengeMode::Nightmare:
            return BalanceProfile{
                ChallengeMode::Nightmare,
                1,      // spMaxHits
                0.0f,   // spHitGraceSec
                0.0f,   // spAdrenalineStaminaBonus
                1.0f,   // spAdrenalineSpeedMul
                0.0f,   // spAdrenalineDurationSec
                0.0f,   // spMonsterStunSec
                0.0f,   // spSafeHealSec
                60.0f,  // downedDuration
                4.0f,   // reviveDuration
                2.5f,   // reviveGraceDuration
                6.0f,   // soloOverrideDuration
                false,  // showDownedSectorHint
                3.0f,   // coopPostHitBackoffSec
                3.4f,   // walkSpeed
                6.0f,   // sprintSpeed
                1.85f,  // crouchSpeed
                24.0f,  // staminaDrain
                16.0f,  // staminaRegen
                1.1f,   // staminaRegenDelay
                20.0f,  // staminaExhaustRecovery
                2.8f,   // doorForceDuration
                1.0f,   // monsterSpeedScale
                1.0f,   // patrolSpeedScale
                0.06f,  // escalationPerCoreSp
                0.05f,  // escalationPerCoreCoop
                99.0f,  // maxEscalationMul
                1.0f,   // visionScale
                47.5f,  // sentinelVisionHalfAngleDeg
                1.0f,   // hearingScale
                1.0f,   // listenerWalkHearingScale
                1.0f,   // alertDurationScale
                1.0f,   // searchDurationScale
                3.8f,   // mimicUnmaskCloseDist
                0.45f,  // mimicRevealDuration
                1.0f,   // batteryDrainScale
                40.0f,  // batteryPickupPercent
                0.0f,   // bonusBatteryRatio
                0,      // bonusGlowstickPacks
                0.0f,   // emergencyLightRange
                0.0f,   // emergencyLightIntensity
                glm::vec3{0.030f, 0.038f, 0.040f}, // ambientColor
                0.145f, // fogDensity
                19.5f,  // flashRange
                14.5f,  // flashInnerDeg
                29.0f   // flashOuterDeg
            };
    }
    return getBalanceProfile(ChallengeMode::Normal);
}

struct MonsterCountLimits {
    int initialCount = 2;
    int maxCount = 3;
};

inline constexpr MonsterCountLimits getChallengeMonsterCounts(Difficulty diff,
                                                              bool isCoop,
                                                              ChallengeMode mode) noexcept {
    if (!isCoop) {
        switch (mode) {
            case ChallengeMode::Easy:
                switch (diff) {
                    case Difficulty::Small:  return MonsterCountLimits{1, 1};
                    case Difficulty::Medium: return MonsterCountLimits{1, 2};
                    case Difficulty::Large:  return MonsterCountLimits{2, 2};
                }
                break;
            case ChallengeMode::Normal:
                switch (diff) {
                    case Difficulty::Small:  return MonsterCountLimits{2, 2};
                    case Difficulty::Medium: return MonsterCountLimits{2, 2};
                    case Difficulty::Large:  return MonsterCountLimits{2, 3};
                }
                break;
            case ChallengeMode::Nightmare:
                switch (diff) {
                    case Difficulty::Small:  return MonsterCountLimits{2, 2};
                    case Difficulty::Medium: return MonsterCountLimits{2, 3};
                    case Difficulty::Large:  return MonsterCountLimits{2, 4};
                }
                break;
        }
    } else {
        switch (mode) {
            case ChallengeMode::Easy:
                switch (diff) {
                    case Difficulty::Small:  return MonsterCountLimits{2, 2};
                    case Difficulty::Medium: return MonsterCountLimits{2, 3};
                    case Difficulty::Large:  return MonsterCountLimits{3, 3};
                }
                break;
            case ChallengeMode::Normal:
                switch (diff) {
                    case Difficulty::Small:  return MonsterCountLimits{3, 3};
                    case Difficulty::Medium: return MonsterCountLimits{3, 4};
                    case Difficulty::Large:  return MonsterCountLimits{4, 5};
                }
                break;
            case ChallengeMode::Nightmare:
                switch (diff) {
                    case Difficulty::Small:  return MonsterCountLimits{3, 4};
                    case Difficulty::Medium: return MonsterCountLimits{4, 5};
                    case Difficulty::Large:  return MonsterCountLimits{5, 7};
                }
                break;
        }
    }
    return MonsterCountLimits{2, 2};
}

enum class GameState : uint8_t {
    Title = 0,
    Playing,
    Paused,
    Jumpscare,
    Dead,
    Escaped
};

enum class SectorId : uint8_t {
    SectorA = 0,
    SectorB = 1,
    SectorC = 2,
    SectorD = 3
};

inline constexpr const char* sectorName(SectorId sector) noexcept {
    switch (sector) {
        case SectorId::SectorA: return "SEC-A";
        case SectorId::SectorB: return "SEC-B";
        case SectorId::SectorC: return "SEC-C";
        case SectorId::SectorD: return "SEC-D";
    }
    return "SEC-A";
}

inline constexpr const char* sectorLabel(SectorId sector) noexcept {
    switch (sector) {
        case SectorId::SectorA: return "SEKTOR A";
        case SectorId::SectorB: return "SEKTOR B";
        case SectorId::SectorC: return "SEKTOR C";
        case SectorId::SectorD: return "SEKTOR D";
    }
    return "SEKTOR A";
}

inline glm::vec3 sectorAccentColor(SectorId sector) noexcept {
    switch (sector) {
        case SectorId::SectorA: return glm::vec3(0.20f, 0.72f, 0.78f); // Muted Cyan
        case SectorId::SectorB: return glm::vec3(0.88f, 0.62f, 0.16f); // Warning Amber
        case SectorId::SectorC: return glm::vec3(0.82f, 0.24f, 0.20f); // Rust Red
        case SectorId::SectorD: return glm::vec3(0.45f, 0.76f, 0.24f); // Toxic Olive/Green
    }
    return glm::vec3(0.20f, 0.72f, 0.78f);
}

enum class CellType : uint8_t {
    Wall = 0,
    Floor = 1,
    RoomFloor = 2,
    Doorway = 3,
    ExitAirlock = 4
};

struct GridCoord {
    int x = 0;
    int z = 0;

    constexpr bool operator==(const GridCoord& other) const noexcept {
        return x == other.x && z == other.z;
    }

    constexpr bool operator!=(const GridCoord& other) const noexcept {
        return !(*this == other);
    }

    constexpr bool operator<(const GridCoord& other) const noexcept {
        return (x != other.x) ? (x < other.x) : (z < other.z);
    }
};

struct GridCoordHash {
    std::size_t operator()(const GridCoord& c) const noexcept {
        const uint64_t ux = static_cast<uint32_t>(c.x);
        const uint64_t uz = static_cast<uint32_t>(c.z);
        return std::hash<uint64_t>{}((ux << 32) | uz);
    }
};

// Door passage orientation:
// - NorthSouth: walkable corridor runs along Z (-Z <-> +Z), walls flank at X-1 and X+1,
//               door leaf spans across X (blocking Z travel).
// - EastWest:   walkable corridor runs along X (-X <-> +X), walls flank at Z-1 and Z+1,
//               door leaf spans across Z (blocking X travel).
enum class DoorOrientation : uint8_t {
    NorthSouth = 0,
    EastWest = 1
};

enum class DoorState : uint8_t {
    Closed = 0,
    Open,
    Opening,
    Closing,
    BeingForced
};

enum class ItemType : uint8_t {
    EnergyCore = 0,
    Battery,
    GlowstickPack,
    NoiseDecoy,
    Flashbang
};

enum class MonsterType : uint8_t {
    Sentinel = 0,
    Listener = 1,
    Mimic = 2,
    Watcher = 3 // UNIT-13 "STARRER": moves only while unobserved
};

inline constexpr const char* monsterDisplayName(MonsterType type) noexcept {
    switch (type) {
        case MonsterType::Sentinel: return "UNIT-01";
        case MonsterType::Listener: return "SUBJECT-04";
        case MonsterType::Mimic:    return "UNIT-09";
        case MonsterType::Watcher:  return "UNIT-13";
    }
    return "UNKNOWN";
}

enum class MonsterState : uint8_t {
    Patrol = 0,
    Alert,
    Chase,
    BreakDoor,
    Search,
    MimicLure,
    MimicReveal
};

inline constexpr const char* monsterStateName(MonsterState state) noexcept {
    switch (state) {
        case MonsterState::Patrol:      return "PATROL";
        case MonsterState::Alert:       return "ALERT";
        case MonsterState::Chase:       return "CHASE";
        case MonsterState::BreakDoor:   return "BREAK_DOOR";
        case MonsterState::Search:      return "SEARCH";
        case MonsterState::MimicLure:   return "MIMIC_LURE";
        case MonsterState::MimicReveal: return "MIMIC_REVEAL";
    }
    return "PATROL";
}

enum class NoiseType : uint8_t {
    CrouchStep = 0,
    WalkStep,
    SprintStep,
    DoorOpen,
    DoorSlam,
    GlowstickDrop,
    CorePickup,
    LockerUse,
    VoiceLoud,
    WalkieTalkie,
    RadioPing,
    SoloOverrideAlarm,
    DecoyBeep,
    FlashbangBang,
    AlarmSiren
};

enum class PropType : uint8_t {
    Pillar = 0,
    CeilingPipe,
    ServerRack,
    SectorSign,
    ExitSign
};

enum class LorePropType : uint8_t {
    BrokenTerminal = 0,
    CassetteTape,
    IdBadge,
    LockerScratch
};

enum class LoreGraffitiType : uint8_t {
    DontAnswer = 0,
    TallyMarks,
    NotHisVoice,
    NoExit,
    TwoSignatures,
    CountSteps
};

enum class LoreVisualPropType : uint8_t {
    CrackedVisor = 0,
    OilRustStain,
    DeadGlowstick
};

struct LoreClueEntry {
    uint8_t id = 0;
    LorePropType propType = LorePropType::BrokenTerminal;
    SectorId preferredSector = SectorId::SectorA;
    bool preferAnySector = false;
    bool isCoopOnly = false;
    const char* promptLabel = "";
    const char* line1 = "";
    const char* line2 = "";
};

inline constexpr std::size_t LORE_CLUE_CATALOG_COUNT = 14u;

inline constexpr std::array<LoreClueEntry, LORE_CLUE_CATALOG_COUNT> LORE_CLUE_CATALOG = {{
    {0, LorePropType::BrokenTerminal, SectorId::SectorA, false, false,
     "[E] DEFEKTES TERMINAL",
     "LOG #0419: STIMME PASST. PULS NICHT.",
     "[SEKTOR 0 GELÖSCHT // BACKUP AKTIV]"},
    {1, LorePropType::IdBadge, SectorId::SectorA, false, false,
     "[E] AUSWEIS PRÜFEN",
     "AUSWEIS: OPERATIVE-02 // AUSGESTELLT: HEUTE",
     "RÜCKSEITE: FOTO ZERKRATZT. SPIND: 04"},
    {2, LorePropType::CassetteTape, SectorId::SectorA, false, false,
     "[E] ALTE KASSETTE",
     "BAND CAM-04 [ÜBERSPIELT 17x]: \"...NOCHMAL?\"",
     "\"[RAUSCHEN] ...DIE SCHLEUSE FÜHRT RUNTER.\""},
    {3, LorePropType::BrokenTerminal, SectorId::SectorB, false, false,
     "[E] DEFEKTES TERMINAL",
     "KERN-ZÄHLER: 4/4 -> SEKTOR-NEUSTART OK",
     "WARNUNG: EINHEITEN BLEIBEN IM LABYRINTH."},
    {4, LorePropType::LockerScratch, SectorId::SectorB, false, false,
     "[E] KRATZSPUREN",
     "ZÄHL DIE KNICKLICHTER. ICH HATTE NUR 8.",
     "WER HAT DIE ANDEREN GEWORFEN?"},
    {5, LorePropType::IdBadge, SectorId::SectorB, false, false,
     "[E] AUSWEIS PRÜFEN",
     "WARTUNG BKR-NULL // SCHICHT 09-B",
     "NOTIZ: \"AUFZUG SEIT 1996 ZUGESCHWEISST.\""},
    {6, LorePropType::BrokenTerminal, SectorId::SectorC, false, false,
     "[E] DEFEKTES TERMINAL",
     "UNIT-01 OPTIK-LOG: ZIEL TRÄGT LAMPE.",
     "STATUS: KEINE FREIGABE // AUFNAHME LÄUFT"},
    {7, LorePropType::CassetteTape, SectorId::SectorC, false, false,
     "[E] ALTE KASSETTE",
     "TONBAND 04: \"...LICHT AUS. ES BRENNT NOCH.\"",
     "[SCHNELLES KLICKEN] \"HÖRST DU MICH?\""},
    {8, LorePropType::LockerScratch, SectorId::SectorC, false, false,
     "[E] KRATZSPUREN",
     "ATME NICHT. ES STEHT VOR SPIND 04.",
     "ALLE SPINDE SIND 04."},
    {9, LorePropType::CassetteTape, SectorId::SectorD, false, false,
     "[E] ALTE KASSETTE",
     "ARCHIV-BAND: 01 WÄCHTER. 04 BLIND. 09 ???",
     "WO SIND 02 BIS 08? [BAND GERISSEN]"},
    {10, LorePropType::IdBadge, SectorId::SectorD, false, false,
     "[E] AUSWEIS PRÜFEN",
     "DR. K. VOGEL // SEKTOR D // FREIGABE: --",
     "STEMPEL: [UMKLASSIFIZIERT -> SUBJEKT]"},
    {11, LorePropType::BrokenTerminal, SectorId::SectorD, false, true,
     "[E] DEFEKTES TERMINAL",
     "TEST 09: ES HAT MEINEN NAMEN GESAGT.",
     "ABER ICH HABE IHN HIER NIE GENANNT."},
    {12, LorePropType::CassetteTape, SectorId::SectorA, true, true,
     "[E] ALTE KASSETTE",
     "FUNK-MITSCHNITT: \"BIN IN SEC-B, KOMM HER!\"",
     "ZEITSTEMPEL: 4 MIN NACH SEINEM PULSVERLUST."},
    {13, LorePropType::LockerScratch, SectorId::SectorA, true, true,
     "[E] KRATZSPUREN",
     "WIR WAREN BEIDE AN DER KONSOLE.",
     "ABER SEINE LAMPE WAR AUS."}
}};

inline constexpr const LoreClueEntry& getLoreClueEntry(uint8_t clueIndex) noexcept {
    return LORE_CLUE_CATALOG[static_cast<std::size_t>(clueIndex) % LORE_CLUE_CATALOG_COUNT];
}

} // namespace horror

namespace std {
template <>
struct hash<horror::GridCoord> {
    std::size_t operator()(const horror::GridCoord& c) const noexcept {
        return horror::GridCoordHash{}(c);
    }
};
} // namespace std

#include "gameplay/GameSession.hpp"

#include "core/Math.hpp"
#include "world/MazeGenerator.hpp"
#include "world/Pathfinder.hpp"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace horror {
namespace {

struct RunIntroTemplate {
    const char* line1;
    const char* line2;
    const char* line3;
};

constexpr std::array<RunIntroTemplate, 6> kSpRunIntros = {{
    {
        "BAND ÜBERSPIELT // SEKTOR 0 GELÖSCHT",
        "DER AUFZUG NACH OBEN IST SEIT 1996 ZU.",
        "HOL DIE KERNE. DIESMAL BLEIB IM LICHT."
    },
    {
        "AUSWEIS: OPERATIVE-01 // DATUM: HEUTE",
        "WARUM TRÄGT DEIN SPIND SCHON DIE 04?",
        "UNIT-01 ZEICHNET AUF. VERSTECK DICH."
    },
    {
        "OPTIK-SPERRE AKTIV // STROM: NOTBETRIEB",
        "SUBJECT-04 SIEHT NICHT. ES HÖRT ALLES.",
        "ZÄHL DIE SCHRITTE. ATME IM SPIND NICHT."
    },
    {
        "PROTOKOLL: 01 WÄCHTER. 04 BLIND. 13 ...",
        "WO SIND 02 BIS 08? ARCHIV UNVOLLSTÄNDIG.",
        "WENN ETWAS IM FLUR STEHT: SIEH NICHT WEG."
    },
    {
        "WIEDERHERSTELLUNG // SEKTOR-NEUSTART",
        "AM BODEN LIEGEN FREMDE KNICKLICHTER.",
        "DIE SCHLEUSE ÖFFNET ERST MIT ALLEN KERNEN."
    },
    {
        "BIOMETRIE: STIMME OK // PULS UNKLAR",
        "EINHEITEN VERBLEIBEN NACH NEUSTART.",
        "FIND DIE KERNE. TRAU KEINEM GERÄUSCH."
    }
}};

constexpr std::array<RunIntroTemplate, 5> kCoopRunIntros = {{
    {
        "LOG-EINTRAG: 2 REIN // 3 RAUS [UNKLAR]",
        "IHR SEID GETRENNT. HALTET FUNK-KONTAKT.",
        "DOCH NICHT JEDE STIMME IM FUNK IST ECHT."
    },
    {
        "TESTLAUF UNIT-09 // ZWEI SIGNALE AKTIV",
        "ES TRÄGT EUREN ANZUG. ES KENNT EURE FARBE.",
        "PRÜF DAS LICHT. PRÜF DAS FLIMMERN."
    },
    {
        "FUNK-WARNUNG // ECHO IN SEKTOR B",
        "DER LETZTE PING KAM NACH PULSVERLUST.",
        "FINDET EUCH. DIE SCHLEUSE BRAUCHT BEIDE."
    },
    {
        "DOPPEL-KONSOLE GESPERRT // AUSWEIS: HEUTE",
        "WER HAT DIE KNICKLICHTER VOR EUCH GEWORFEN?",
        "SAMMELT ALLE KERNE. LASST NIEMANDEN ZURÜCK."
    },
    {
        "STIMMEN-ABGLEICH: 2 AGENTEN // 3 ECHOS",
        "WIR STANDEN AN DER KONSOLE. SEIN LICHT AUS.",
        "REDE LEISE. SUBJECT-04 UND UNIT-09 HÖREN."
    }
}};

uint64_t mixIntroSeed(uint64_t seed, bool isCoopRun) noexcept {
    uint64_t h = seed ^ (isCoopRun ? 0x9E3779B97F4A7C15ULL : 0x517CC1B727220A95ULL);
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ULL;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBULL;
    return h ^ (h >> 31);
}

std::string buildDeathCauseText(MonsterType type, bool rippedFromLocker) {
    switch (type) {
        case MonsterType::Sentinel:
            return rippedFromLocker
                       ? "AUS SPIND GEZERRT VON UNIT-01 (SENTINEL)"
                       : "ERFASST VON UNIT-01 (SENTINEL)";
        case MonsterType::Listener:
            return rippedFromLocker
                       ? "AUS SPIND GEZERRT VON SUBJECT-04 (LISTENER)"
                       : "ERFASST VON SUBJECT-04 (LISTENER)";
        case MonsterType::Mimic:
            return rippedFromLocker
                       ? "AUS SPIND GEZERRT VON UNIT-09 (MIMIC)"
                       : "GETÄUSCHT UND ERFASST VON UNIT-09 (MIMIC)";
        case MonsterType::Watcher:
            return rippedFromLocker
                       ? "AUS SPIND GEZERRT VOM STARRER (UNIT-13)"
                       : "VOM STARRER ERFASST (UNIT-13) – SIEH NICHT WEG";
    }
    return "ERFASST IM BUNKER";
}

} // namespace

GameSession::GameSession() = default;

void GameSession::startNewRun(uint64_t seed, Difficulty diff, ChallengeMode challengeMode) {
    mode_ = GameMode::Singleplayer;
    localPlayerIndex_ = 0;
    seed_ = seed;
    difficulty_ = diff;
    challengeMode_ = challengeMode;
    balance_ = getBalanceProfile(challengeMode_);
    config_ = getDifficultyConfig(diff);

    map_ = MazeGenerator::generate(seed_, difficulty_, challengeMode_);
    interactables_.init(map_, config_, challengeMode_);
    players_[0].init(map_, config_, challengeMode_);
    players_[1].init(map_, config_, challengeMode_);
    monsters_.init(map_, config_, seed_, challengeMode_);
    noiseBus_.clear();
    soundEvents_.clear();
    coopEvents_.clear();

    state_ = GameState::Playing;
    elapsedTime_ = 0.0f;
    fearLevel_ = 0.0f;
    playerFearLevels_ = {0.0f, 0.0f};
    jumpscareTimer_ = 0.0f;
    jumpscareMonsterId_ = -1;
    jumpscareMonsterType_ = MonsterType::Sentinel;
    localCoopJumpscareTimer_ = 0.0f;
    deathCause_.clear();
    interactPrompt_.clear();
    currentInteractTarget_ = InteractTarget{};

    coresCollected_ = 0;
    coresRequired_ = config_.coreCount;
    nearestMonsterDistance_ = 999.0f;
    anyMonsterChasing_ = false;

    lastRadioPingSector_ = SectorId::SectorA;
    lastRadioPingAge_ = 999.0f;
    lastRadioPingWasFake_ = false;
    radioPingCooldown_ = {0.0f, 0.0f};
    prevWalkieActive_ = {false, false};
    walkieNoiseTimer_ = {0.0f, 0.0f};
    revivePromptProgress_ = 0.0f;
    consolePromptProgress_ = 0.0f;
    mimicGlitchFactor_ = 0.0f;
    resetLoreState(seed_);
    resetGadgetState();
    randomEvents_.reset(seed_, challengeMode_);
    initRunIntro(seed_, false);

    statusBanner_.clear();
    statusBannerTimer_ = 0.0f;
    pendingIntroBanner_ =
        "MISSION: SAMMLE " + std::to_string(coresRequired_) + " ENERGIEKERNE UND ERREICHE DEN AUSGANG";
    pendingIntroBannerDuration_ = 5.5f;
}

void GameSession::startCoopRun(uint64_t seed,
                               Difficulty diff,
                               GameMode mode,
                               int assignedLocalPlayerIndex,
                               ChallengeMode challengeMode) {
    if (mode == GameMode::Singleplayer) {
        startNewRun(seed, diff, challengeMode);
        return;
    }

    mode_ = mode;
    if (assignedLocalPlayerIndex == 0 || assignedLocalPlayerIndex == 1) {
        localPlayerIndex_ = assignedLocalPlayerIndex;
    } else {
        localPlayerIndex_ = (mode == GameMode::CoopClient) ? 1 : 0;
    }
    seed_ = seed;
    difficulty_ = diff;
    challengeMode_ = challengeMode;
    balance_ = getBalanceProfile(challengeMode_);
    config_ = getCoopDifficultyConfig(diff);

    map_ = MazeGenerator::generateCoop(seed_, difficulty_, challengeMode_);
    interactables_.init(map_, config_, challengeMode_);
    players_[0].initAtSpawn(map_, config_, map_.spawnPos, 0, true, challengeMode_);
    players_[1].initAtSpawn(map_, config_, map_.coopSpawnPos2, 1, true, challengeMode_);
    monsters_.init(map_, config_, seed_, challengeMode_);
    noiseBus_.clear();
    soundEvents_.clear();
    coopEvents_.clear();

    state_ = GameState::Playing;
    elapsedTime_ = 0.0f;
    fearLevel_ = 0.0f;
    playerFearLevels_ = {0.0f, 0.0f};
    jumpscareTimer_ = 0.0f;
    jumpscareMonsterId_ = -1;
    jumpscareMonsterType_ = MonsterType::Sentinel;
    localCoopJumpscareTimer_ = 0.0f;
    deathCause_.clear();
    interactPrompt_.clear();
    currentInteractTarget_ = InteractTarget{};

    coresCollected_ = 0;
    coresRequired_ = config_.coreCount;
    nearestMonsterDistance_ = 999.0f;
    anyMonsterChasing_ = false;

    lastRadioPingSector_ = SectorId::SectorA;
    lastRadioPingAge_ = 999.0f;
    lastRadioPingWasFake_ = false;
    radioPingCooldown_ = {0.0f, 0.0f};
    prevWalkieActive_ = {false, false};
    walkieNoiseTimer_ = {0.0f, 0.0f};
    revivePromptProgress_ = 0.0f;
    consolePromptProgress_ = 0.0f;
    mimicGlitchFactor_ = 0.0f;
    resetLoreState(seed_);
    resetGadgetState();
    randomEvents_.reset(seed_, challengeMode_);
    initRunIntro(seed_, true);

    statusBanner_.clear();
    statusBannerTimer_ = 0.0f;
    pendingIntroBanner_ =
        "CO-OP: FINDET EUCH – SAMMELT " + std::to_string(coresRequired_) +
        " ENERGIEKERNE & ÖFFNET BEIDE AUSGANGS-KONSOLEN!";
    pendingIntroBannerDuration_ = 6.0f;
}

void GameSession::startTitleShowcase(uint64_t seed, ChallengeMode challengeMode) {
    mode_ = GameMode::Singleplayer;
    localPlayerIndex_ = 0;
    seed_ = seed;
    difficulty_ = Difficulty::Medium;
    challengeMode_ = challengeMode;
    balance_ = getBalanceProfile(challengeMode_);
    config_ = getDifficultyConfig(difficulty_);

    map_ = MazeGenerator::generate(seed_, difficulty_, challengeMode_);
    interactables_.init(map_, config_, challengeMode_);
    players_[0].init(map_, config_, challengeMode_);
    players_[1].init(map_, config_, challengeMode_);
    monsters_.init(map_, config_, seed_, challengeMode_);
    noiseBus_.clear();
    soundEvents_.clear();
    coopEvents_.clear();

    state_ = GameState::Title;
    elapsedTime_ = 0.0f;
    titleShowcaseTime_ = 0.0f;
    fearLevel_ = 0.12f;
    playerFearLevels_ = {0.12f, 0.0f};
    jumpscareTimer_ = 0.0f;
    jumpscareMonsterId_ = -1;
    localCoopJumpscareTimer_ = 0.0f;
    deathCause_.clear();
    interactPrompt_.clear();
    statusBanner_.clear();
    statusBannerTimer_ = 0.0f;
    coresCollected_ = 0;
    coresRequired_ = config_.coreCount;
    nearestMonsterDistance_ = 999.0f;
    anyMonsterChasing_ = false;
    lastRadioPingAge_ = 999.0f;
    lastRadioPingWasFake_ = false;
    revivePromptProgress_ = 0.0f;
    consolePromptProgress_ = 0.0f;
    mimicGlitchFactor_ = 0.0f;
    resetLoreState(seed_);
    resetGadgetState();
    randomEvents_.clear();
    clearRunIntro();

    // Pick a dramatic long corridor vantage point for the live 3D title background
    static constexpr glm::vec3 kDirs[4] = {
        glm::vec3(0.0f, 0.0f, -1.0f),
        glm::vec3(1.0f, 0.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.0f),
        glm::vec3(-1.0f, 0.0f, 0.0f)
    };
    const std::vector<bool> closedMask = interactables_.buildClosedDoorMask();

    glm::vec3 bestPos = map_.spawnPos;
    glm::vec3 bestDir(0.0f, 0.0f, -1.0f);
    float bestScore = -1.0f;

    for (int gz = 1; gz < map_.height - 1; ++gz) {
        for (int gx = 1; gx < map_.width - 1; ++gx) {
            if (map_.cellAt(gx, gz) != CellType::Floor) {
                continue;
            }
            const glm::vec3 p = tileToWorld(gx, gz, 0.0f);
            for (const auto& dir : kDirs) {
                const float dist = Pathfinder::raycastWallDistance(map_, closedMask, p, dir, 36.0f);
                if (dist > bestScore) {
                    bestScore = dist;
                    bestPos = p;
                    bestDir = dir;
                }
            }
        }
    }

    showcaseBasePos_ = glm::vec3(bestPos.x, 0.0f, bestPos.z);
    players_[0].setPosition(showcaseBasePos_);
    players_[0].setLookDirection(bestDir);
    showcaseBaseYaw_ = players_[0].yaw();
    players_[0].setFlashlightOn(true);
}

void GameSession::resetGadgetState() {
    glareTimer_ = 0.0f;
    watcherScrapePhase_ = 0.0f;
    clientSirenTimer_ = 0.0f;
}

float GameSession::flashGlare() const noexcept {
    return clamp(glareTimer_ / (FLASHBANG_GLARE_SEC * 0.6f), 0.0f, 1.0f);
}

void GameSession::applyFlashbangGlare(const glm::vec3& pos) {
    const Player& p = localPlayer();
    if (p.isDeadSpectator() || p.inLocker()) {
        return;
    }
    const float dist = distXZ(p.position(), pos);
    if (dist > FLASHBANG_GLARE_RADIUS ||
        !Pathfinder::hasLineOfSight(map_, interactables_.buildClosedDoorMask(), p.position(), pos)) {
        return;
    }
    const glm::vec3 fwd = p.forwardDirXZ();
    const bool facing = dist < 1.5f ||
                        (fwd.x * (pos.x - p.position().x) + fwd.z * (pos.z - p.position().z)) / dist > 0.35f;
    if (facing) {
        glareTimer_ = FLASHBANG_GLARE_SEC;
    }
}

void GameSession::updateThrowables(float dt) {
    auto& items = interactables_.glowsticks();
    for (std::size_t i = 0; i < items.size();) {
        GlowstickRuntime& g = items[i];
        bool expired = false;
        if (g.kind == ProjectileKind::Decoy) {
            if (g.settleAge < 0.0f && (g.settled || g.age >= 3.0f)) {
                g.settleAge = g.age;
                noiseBus_.emit(g.pos, NoiseType::DecoyBeep);
                soundEvents_.push_back(makeSound3D(SoundId::DistressBeep, g.pos, 0.80f, 1.6f, 3.0f, 30.0f));
            } else if (g.settleAge >= 0.0f) {
                if (std::floor(g.age / DECOY_BEEP_INTERVAL_SEC) !=
                    std::floor((g.age - dt) / DECOY_BEEP_INTERVAL_SEC)) {
                    noiseBus_.emit(g.pos, NoiseType::DecoyBeep);
                    soundEvents_.push_back(makeSound3D(SoundId::DistressBeep, g.pos, 0.80f, 1.6f, 3.0f, 30.0f));
                }
                expired = (g.age - g.settleAge) >= DECOY_ACTIVE_SEC;
            }
        } else if (g.kind == ProjectileKind::Flashbang && g.age >= FLASHBANG_FUSE_SEC) {
            const glm::vec3 pos = g.pos;
            noiseBus_.emit(pos, NoiseType::FlashbangBang);
            soundEvents_.push_back(makeSound3D(SoundId::FlashbangBang, pos, 1.0f, 1.0f, 6.0f, 45.0f));
            monsters_.stunInRadius(pos, FLASHBANG_STUN_RADIUS, FLASHBANG_STUN_SEC, map_,
                                   interactables_.buildClosedDoorMask());
            applyFlashbangGlare(pos);
            expired = true;
        }
        if (expired) {
            items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

void GameSession::updateRandomEvents(float dt) {
    std::vector<glm::vec3> positions;
    for (int p = 0; p < (isCoop() ? 2 : 1); ++p) {
        const Player& pl = players_[static_cast<std::size_t>(p)];
        if (!pl.isDeadSpectator()) {
            positions.push_back(pl.position());
        }
    }
    if (positions.empty()) {
        return;
    }
    const RandomEventType started =
        randomEvents_.update(dt, map_, interactables_, positions, noiseBus_, soundEvents_);
    if (started != RandomEventType::None) {
        showStatusBanner(randomEventBanner(started, randomEvents_.state().sector), 5.0f);
    }
}

void GameSession::syncRandomEvent(const RandomEventState& state) {
    const RandomEventState& old = randomEvents_.state();
    if (state.type != RandomEventType::None && (old.type != state.type || old.sector != state.sector)) {
        showStatusBanner(randomEventBanner(state.type, state.sector), 5.0f);
        clientSirenTimer_ = 0.0f;
    }
    randomEvents_.setReplicated(state);
}

void GameSession::setState(GameState newState) {
    state_ = newState;
    if (state_ == GameState::Paused) {
        interactPrompt_.clear();
    } else if (state_ != GameState::Playing) {
        clearRunIntro();
    }
}

void GameSession::showStatusBanner(const std::string& message, float durationSec) {
    statusBanner_ = message;
    statusBannerTimer_ = std::max(0.0f, durationSec);
    pendingIntroBanner_.clear();
    pendingIntroBannerDuration_ = 0.0f;
}

void GameSession::skipIntro() noexcept {
    introTimer_ = 0.0f;
    if (!pendingIntroBanner_.empty()) {
        if (statusBanner_.empty()) {
            statusBanner_ = std::move(pendingIntroBanner_);
            statusBannerTimer_ = pendingIntroBannerDuration_;
        }
        pendingIntroBanner_.clear();
        pendingIntroBannerDuration_ = 0.0f;
    }
}

void GameSession::initRunIntro(uint64_t seed, bool isCoopRun) {
    const uint64_t h = mixIntroSeed(seed, isCoopRun);
    const int tapeNum = 11 + static_cast<int>((h >> 16) % 88ULL);
    const std::string tapeStr = std::to_string(tapeNum);

    if (isCoopRun) {
        const std::size_t idx = static_cast<std::size_t>(h % kCoopRunIntros.size());
        const RunIntroTemplate& tpl = kCoopRunIntros[idx];
        introData_.header = "CAM-04 // BAND #" + tapeStr + " // CO-OP BKR-NULL";
        introData_.line1 = tpl.line1;
        introData_.line2 = tpl.line2;
        introData_.line3 = tpl.line3;
    } else {
        const std::size_t idx = static_cast<std::size_t>(h % kSpRunIntros.size());
        const RunIntroTemplate& tpl = kSpRunIntros[idx];
        introData_.header = "CAM-04 // BAND #" + tapeStr + " // BKR-NULL";
        introData_.line1 = tpl.line1;
        introData_.line2 = tpl.line2;
        introData_.line3 = tpl.line3;
    }

    introTimer_ = RUN_INTRO_DURATION_SEC;
}

void GameSession::tickRunIntro(float dt) {
    if (introTimer_ <= 0.0f) {
        return;
    }
    introTimer_ = std::max(0.0f, introTimer_ - dt);
    if (introTimer_ <= 0.0f && !pendingIntroBanner_.empty()) {
        if (statusBanner_.empty()) {
            statusBanner_ = std::move(pendingIntroBanner_);
            statusBannerTimer_ = pendingIntroBannerDuration_;
        }
        pendingIntroBanner_.clear();
        pendingIntroBannerDuration_ = 0.0f;
    }
}

void GameSession::clearRunIntro() noexcept {
    introTimer_ = 0.0f;
    pendingIntroBanner_.clear();
    pendingIntroBannerDuration_ = 0.0f;
}

std::vector<SoundEvent> GameSession::consumeSoundEvents() {
    std::vector<SoundEvent> out;
    out.swap(soundEvents_);
    return out;
}

std::vector<CoopEventNotice> GameSession::consumeCoopEvents() {
    std::vector<CoopEventNotice> out;
    out.swap(coopEvents_);
    return out;
}

void GameSession::notifyRadioPing(SectorId sector, bool isFake) {
    lastRadioPingSector_ = sector;
    lastRadioPingAge_ = 0.0f;
    lastRadioPingWasFake_ = isFake;
}

void GameSession::triggerLocalCoopJumpscare(int monsterId, MonsterType type, const std::string& cause) {
    localCoopJumpscareTimer_ = JUMPSCARE_DURATION_SEC;
    jumpscareMonsterId_ = monsterId;
    jumpscareMonsterType_ = type;
    if (!cause.empty()) {
        deathCause_ = cause;
    }
    fearLevel_ = 1.0f;
    playerFearLevels_[static_cast<std::size_t>(localPlayerIndex_)] = 1.0f;
    soundEvents_.push_back(makeSound2D(SoundId::Jumpscare, 1.0f, 1.0f));
    soundEvents_.push_back(makeSound2D(SoundId::VhsStatic, 0.75f, 1.0f));
}

float GameSession::localCoopJumpscareProgress() const noexcept {
    if (localCoopJumpscareTimer_ <= 0.0f) {
        return 0.0f;
    }
    return clamp(1.0f - (localCoopJumpscareTimer_ / JUMPSCARE_DURATION_SEC), 0.0f, 1.0f);
}

void GameSession::setPlayerFearLevel(int idx, float fear) noexcept {
    const std::size_t i = static_cast<std::size_t>((idx <= 0) ? 0 : 1);
    playerFearLevels_[i] = clamp(fear, 0.0f, 1.0f);
    if (static_cast<int>(i) == localPlayerIndex_) {
        fearLevel_ = playerFearLevels_[i];
    }
}

void GameSession::setCoresCollected(int count) noexcept {
    coresCollected_ = std::max(0, count);
    interactables_.exitGate().coresCollected = coresCollected_;
}

float GameSession::jumpscareProgress() const noexcept {
    if (state_ == GameState::Jumpscare || state_ == GameState::Dead) {
        return clamp(jumpscareTimer_ / JUMPSCARE_DURATION_SEC, 0.0f, 1.0f);
    }
    if (isCoop() && localCoopJumpscareTimer_ > 0.0f) {
        return localCoopJumpscareProgress();
    }
    return 0.0f;
}

float GameSession::jumpscareFlash() const noexcept {
    if (state_ == GameState::Jumpscare) {
        const float p = jumpscareProgress();
        const float strobe = 0.5f + 0.5f * std::sin(jumpscareTimer_ * 48.0f);
        const float envelope = 1.0f - smoothstep(0.65f, 1.0f, p);
        return clamp(envelope * (0.45f + 0.55f * strobe), 0.0f, 1.0f);
    }
    if (isCoop() && localCoopJumpscareTimer_ > 0.0f) {
        const float p = localCoopJumpscareProgress();
        const float elapsed = JUMPSCARE_DURATION_SEC - localCoopJumpscareTimer_;
        const float strobe = 0.5f + 0.5f * std::sin(elapsed * 48.0f);
        const float envelope = 1.0f - smoothstep(0.65f, 1.0f, p);
        return clamp(envelope * (0.45f + 0.55f * strobe), 0.0f, 1.0f);
    }
    return 0.0f;
}

float GameSession::damageVignette() const noexcept {
    if (state_ == GameState::Jumpscare || state_ == GameState::Dead) {
        return 1.0f;
    }
    float vignette = 0.0f;
    if (isCoop()) {
        if (localCoopJumpscareTimer_ > 0.0f) {
            return 1.0f;
        }
        if (localPlayer().isDowned()) {
            const float maxDowned = std::max(1.0f, balance_.downedDuration);
            const float bleedUrgency = 1.0f - clamp(localPlayer().downedTimer() / maxDowned, 0.0f, 1.0f);
            return clamp(0.68f + 0.27f * bleedUrgency, 0.0f, 0.95f);
        }
    } else {
        const Player& p = localPlayer();
        if (p.damageFlashTimer() > 0.0f) {
            const float flash = clamp(p.damageFlashTimer() / 0.85f, 0.0f, 1.0f);
            vignette = std::max(vignette, 0.55f + 0.45f * flash);
        }
        if (p.isInjured()) {
            const bool critical = (p.health() <= 1);
            const float pulseRate = critical ? 4.4f : 2.6f;
            const float pulse = 0.5f + 0.5f * std::sin(elapsedTime_ * pulseRate);
            const float base = critical ? 0.36f : 0.20f;
            const float amp = critical ? 0.22f : 0.12f;
            vignette = std::max(vignette, base + amp * pulse);
        }
    }
    if (fearLevel_ > 0.35f) {
        vignette = std::max(vignette, clamp((fearLevel_ - 0.35f) / 0.65f, 0.0f, 0.85f));
    }
    return clamp(vignette, 0.0f, 1.0f);
}

const Monster* GameSession::jumpscareMonster() const noexcept {
    return monsters_.getMonster(jumpscareMonsterId_);
}

SectorId GameSession::currentSector() const noexcept {
    return map_.getSector(worldToTile(localPlayer().position()));
}

void GameSession::updateTitleShowcase(float dt) {
    titleShowcaseTime_ += dt;
    elapsedTime_ += dt;

    const float swayYaw = std::sin(titleShowcaseTime_ * 0.28f) * (15.0f * DEG_TO_RAD);
    const float swayPitch = std::sin(titleShowcaseTime_ * 0.43f) * (3.5f * DEG_TO_RAD);
    players_[0].setPosition(showcaseBasePos_);
    players_[0].setYawPitch(showcaseBaseYaw_ + swayYaw, swayPitch);
    players_[0].updateFlashlightFlicker(dt, 0.48f, titleShowcaseTime_);

    // Keep pickup bobbing and lights alive in background
    interactables_.update(dt, map_, noiseBus_, soundEvents_);
    noiseBus_.clear();
}

void GameSession::triggerJumpscare(const MonsterUpdateResult& catchInfo) {
    state_ = GameState::Jumpscare;
    clearRunIntro();
    jumpscareTimer_ = 0.0f;
    jumpscareMonsterId_ = catchInfo.catchingMonsterId;
    jumpscareMonsterType_ = catchInfo.catchingMonsterType;
    fearLevel_ = 1.0f;
    interactPrompt_.clear();
    loreOverlayLine1_.clear();
    loreOverlayLine2_.clear();
    loreOverlayTimer_ = 0.0f;

    Player& local = localPlayer();
    if (local.inLocker()) {
        LockerRuntime* locker = interactables_.getLocker(local.activeLockerId());
        local.forceExitLockerOnKill(locker);
    }

    deathCause_ = buildDeathCauseText(catchInfo.catchingMonsterType, catchInfo.rippedFromLocker);

    // Frame the lunging monster cleanly in front of the player without wall clipping
    if (Monster* m = monsters_.getMonster(jumpscareMonsterId_)) {
        glm::vec3 dirToMonster = m->pos - local.position();
        dirToMonster.y = 0.0f;
        float dist = std::hypot(dirToMonster.x, dirToMonster.z);
        if (dist < 1e-4f) {
            dirToMonster = local.forwardDirXZ();
            dist = 1.0f;
        } else {
            dirToMonster.x /= dist;
            dirToMonster.z /= dist;
        }

        const float startDist = clamp(dist, 0.72f, 1.10f);
        jumpscareStartMonsterPos_ = local.position() + dirToMonster * startDist;
        jumpscareTargetMonsterPos_ = local.position() + dirToMonster * 0.56f;
        m->pos = jumpscareStartMonsterPos_;
        m->vel = glm::vec3(0.0f);
        m->yaw = std::atan2(-dirToMonster.x, -dirToMonster.z);
        m->alertIntensity = 1.0f;

        const glm::vec3 monsterFace(m->pos.x, m->eyeHeight(), m->pos.z);
        local.setLookDirection(monsterFace - local.eyePosition());
    }

    soundEvents_.push_back(makeSound2D(SoundId::Jumpscare, 1.0f, 1.0f));
    soundEvents_.push_back(makeSound2D(SoundId::VhsStatic, 0.75f, 1.0f));
}

void GameSession::updateJumpscare(float dt) {
    jumpscareTimer_ += dt;
    elapsedTime_ += dt;
    fearLevel_ = 1.0f;

    Player& local = localPlayer();
    const float p = jumpscareProgress();
    if (Monster* m = monsters_.getMonster(jumpscareMonsterId_)) {
        const float lungeT = smoothstep(0.0f, 0.55f, p);
        m->pos = lerp(jumpscareStartMonsterPos_, jumpscareTargetMonsterPos_, lungeT);
        m->animPhase += dt * 18.0f;
        m->headTwitch = std::sin(jumpscareTimer_ * 52.0f) * 0.42f;
        m->alertIntensity = 1.0f;

        // Shake camera violently while locked onto monster's face
        const glm::vec3 monsterFace(
            m->pos.x,
            m->eyeHeight() + std::sin(jumpscareTimer_ * 42.0f) * 0.06f,
            m->pos.z);
        const glm::vec3 lookDir = monsterFace - local.eyePosition();
        local.setLookDirection(lookDir);
        const float shakeYaw = std::sin(jumpscareTimer_ * 63.0f) * 0.055f;
        const float shakePitch = std::cos(jumpscareTimer_ * 57.0f) * 0.045f;
        local.setYawPitch(local.yaw() + shakeYaw, local.pitch() + shakePitch);
    }

    if (jumpscareTimer_ >= JUMPSCARE_DURATION_SEC) {
        state_ = GameState::Dead;
        local.setFlashlightOn(false);
        if (isCoop()) {
            coopEvents_.push_back(CoopEventNotice{
                static_cast<uint8_t>(CoopEventType::GameEnded),
                static_cast<uint8_t>(localPlayerIndex_),
                -1,
                local.position(),
                0u, // 0 = Dead
                deathCause_
            });
        }
    }
}

void GameSession::resetLoreState(uint64_t seed) {
    loreOverlayLine1_.clear();
    loreOverlayLine2_.clear();
    loreOverlayTimer_ = 0.0f;
    loreOverlayPropType_ = LorePropType::BrokenTerminal;
    ambientLoreRng_ = Rng(seed ^ 0x4D4F525345303039ULL);
    ambientLoreTimer_ = ambientLoreRng_.rangeFloat(75.0f, 120.0f);
    ambientLoreTriggers_ = 0;
}

void GameSession::inspectLoreClue(int clueId) {
    const LoreClueData* clue = map_.getLoreClue(clueId);
    if (clue == nullptr) {
        return;
    }
    const LoreClueEntry& entry = getLoreClueEntry(clue->clueIndex);
    loreOverlayLine1_ = entry.line1;
    loreOverlayLine2_ = entry.line2;
    loreOverlayPropType_ = clue->propType;
    loreOverlayTimer_ = LORE_OVERLAY_DURATION_SEC;

    // Strictly local cosmetic audio; NEVER emits NoiseBus events, NEVER pauses/blocks survival!
    switch (clue->propType) {
        case LorePropType::BrokenTerminal:
            soundEvents_.push_back(makeSound2D(SoundId::LoreTapeStatic, 0.28f, 0.94f));
            break;
        case LorePropType::CassetteTape:
            soundEvents_.push_back(makeSound2D(SoundId::LoreTapeStatic, 0.28f, 1.0f));
            break;
        case LorePropType::IdBadge:
            soundEvents_.push_back(makeSound2D(SoundId::UiClick, 0.52f, 0.82f));
            break;
        case LorePropType::LockerScratch:
            soundEvents_.push_back(makeSound2D(SoundId::UiClick, 0.48f, 0.68f));
            break;
    }
}

void GameSession::updateLoreOverlay(float dt) {
    if (loreOverlayTimer_ > 0.0f) {
        loreOverlayTimer_ = std::max(0.0f, loreOverlayTimer_ - dt);
        if (loreOverlayTimer_ <= 0.0f) {
            loreOverlayLine1_.clear();
            loreOverlayLine2_.clear();
        }
    }
}

void GameSession::updateAmbientLoreAudio(float dt) {
    if (state_ != GameState::Playing || localPlayer().isDeadSpectator()) {
        return;
    }
    ambientLoreTimer_ -= dt;
    if (ambientLoreTimer_ > 0.0f) {
        return;
    }

    // Never mask monster chases or peak-terror sequences; quietly defer until corridors calm down.
    if (anyMonsterChasing_ || fearLevel_ >= 0.35f) {
        ambientLoreTimer_ = ambientLoreRng_.rangeFloat(14.0f, 24.0f);
        return;
    }

    const glm::vec3 listenerPos = localPlayer().position();
    std::vector<GridCoord> distantCorridors;
    std::vector<GridCoord> fallbackCells;
    for (int gz = 1; gz < map_.height - 1; ++gz) {
        for (int gx = 1; gx < map_.width - 1; ++gx) {
            if (!map_.isWalkable(gx, gz)) {
                continue;
            }
            const glm::vec3 p = tileToWorld(gx, gz, 0.0f);
            const float d = distXZ(listenerPos, p);
            if (d >= 14.0f && d <= 22.0f) {
                if (map_.cellAt(gx, gz) == CellType::Floor) {
                    distantCorridors.push_back(GridCoord{gx, gz});
                } else {
                    fallbackCells.push_back(GridCoord{gx, gz});
                }
            } else if (d >= 11.0f && d <= 26.0f) {
                fallbackCells.push_back(GridCoord{gx, gz});
            }
        }
    }

    const auto& pool = !distantCorridors.empty() ? distantCorridors : fallbackCells;
    if (!pool.empty()) {
        const std::size_t pick = static_cast<std::size_t>(
            ambientLoreRng_.rangeInt(0, static_cast<int>(pool.size()) - 1));
        const glm::vec3 emitPos = tileToWorld(pool[pick], 1.85f);

        // First trigger is always the eerie distant "NULL" Morse telemetry; later triggers
        // occasionally echo distant warped VHS tape static down an unvisited corridor.
        const bool playTapeEcho = (ambientLoreTriggers_ > 0) && ambientLoreRng_.chance(0.30f);
        if (playTapeEcho) {
            soundEvents_.push_back(makeSound3D(
                SoundId::LoreTapeStatic, emitPos, 0.22f, 0.92f, 4.0f, 26.0f));
        } else {
            soundEvents_.push_back(makeSound3D(
                SoundId::LoreDistantMorse, emitPos, 0.28f, 1.0f, 5.0f, 30.0f));
        }
        ++ambientLoreTriggers_;
    }

    ambientLoreTimer_ = ambientLoreRng_.rangeFloat(75.0f, 120.0f);
}

void GameSession::handleInteraction(const std::vector<bool>& closedDoorMask) {
    Player& p = players_[0];
    if (p.inLocker()) {
        if (LockerRuntime* locker = interactables_.getLocker(p.activeLockerId())) {
            p.exitLocker(*locker, noiseBus_, soundEvents_);
        }
        return;
    }

    const InteractTarget target = interactables_.findBestInteractTarget(
        p.eyePosition(), p.forwardDir(), map_, false, -1);

    switch (target.type) {
        case InteractType::None:
        case InteractType::DualConsoleA:
        case InteractType::DualConsoleB:
        case InteractType::RevivePartner:
            break;

        case InteractType::Door: {
            const bool slam = !p.isCrouching();
            interactables_.toggleDoor(target.id, slam, noiseBus_, soundEvents_);
            break;
        }

        case InteractType::Locker: {
            if (LockerRuntime* locker = interactables_.getLocker(target.id)) {
                const bool witnessed = monsters_.witnessLockerEntry(
                    locker->id, *locker, p, map_, closedDoorMask);
                p.enterLocker(*locker, witnessed, noiseBus_, soundEvents_);
                if (witnessed) {
                    showStatusBanner("DU WURDEST GESEHEN!", 2.5f);
                }
            }
            break;
        }

        case InteractType::Pickup: {
            ItemType pickedType = ItemType::EnergyCore;
            const PickupRuntime* candidate = interactables_.getPickup(target.id);
            if (candidate != nullptr &&
                ((candidate->type == ItemType::NoiseDecoy && p.decoys() >= MAX_THROWABLES_PER_TYPE) ||
                 (candidate->type == ItemType::Flashbang && p.flashbangs() >= MAX_THROWABLES_PER_TYPE))) {
                if (p.playerIndex() == localPlayerIndex_) {
                    showStatusBanner("KEIN PLATZ MEHR (MAX. 3)", 2.0f);
                }
                break;
            }
            if (!interactables_.collectPickup(target.id, pickedType)) {
                break;
            }
            const PickupRuntime* pickup = interactables_.getPickup(target.id);
            const glm::vec3 pickupPos = (pickup != nullptr) ? pickup->worldPos : p.position();

            switch (pickedType) {
                case ItemType::EnergyCore: {
                    ++coresCollected_;
                    interactables_.exitGate().coresCollected = coresCollected_;
                    noiseBus_.emit(pickupPos, NoiseType::CorePickup);
                    soundEvents_.push_back(makeSound2D(SoundId::CorePickup, 0.95f, 1.0f));

                    const int newlyActivated = monsters_.onCoreCollected(
                        coresCollected_, coresRequired_, p.position(), map_, soundEvents_);

                    if (coresCollected_ >= coresRequired_) {
                        interactables_.unlockExitGate(soundEvents_);
                        showStatusBanner(
                            "ALLE ENERGIEKERNE GESAMMELT – AUSGANGS-LUFTSCHLEUSE ENTSPERRT!",
                            6.0f);
                    } else if (newlyActivated > 0) {
                        showStatusBanner(
                            "ENERGIEKERN " + std::to_string(coresCollected_) + "/" +
                                std::to_string(coresRequired_) + " – WARNUNG: NEUER JÄGER AKTIV!",
                            5.0f);
                    } else {
                        showStatusBanner(
                            "ENERGIEKERN GESAMMELT (" + std::to_string(coresCollected_) + "/" +
                                std::to_string(coresRequired_) + ")",
                            3.5f);
                    }
                    break;
                }

                case ItemType::Battery: {
                    const float charge = balance_.batteryPickupPercent;
                    const int chargePct = static_cast<int>(std::round(charge));
                    p.addBattery(charge);
                    soundEvents_.push_back(makeSound2D(SoundId::ItemPickup, 0.85f, 1.05f));
                    showStatusBanner("BATTERIE AUFGENOMMEN (+" + std::to_string(chargePct) + "%)", 2.5f);
                    break;
                }

                case ItemType::GlowstickPack:
                    p.addGlowsticks(3);
                    soundEvents_.push_back(makeSound2D(SoundId::ItemPickup, 0.85f, 1.15f));
                    showStatusBanner("KNICKLICHT-PACK AUFGENOMMEN (+3)", 2.5f);
                    break;

                case ItemType::NoiseDecoy:
                    p.setThrowables(p.decoys() + 1, p.flashbangs());
                    soundEvents_.push_back(makeSound2D(SoundId::ItemPickup, 0.85f, 0.95f));
                    showStatusBanner("GERÄUSCHKÖDER AUFGENOMMEN", 2.5f);
                    break;

                case ItemType::Flashbang:
                    p.setThrowables(p.decoys(), p.flashbangs() + 1);
                    soundEvents_.push_back(makeSound2D(SoundId::ItemPickup, 0.85f, 0.90f));
                    showStatusBanner("BLENDGRANATE AUFGENOMMEN", 2.5f);
                    break;
            }
            break;
        }

        case InteractType::ExitGate: {
            if (interactables_.exitGate().unlocked) {
                state_ = GameState::Escaped;
                clearRunIntro();
                interactPrompt_.clear();
                soundEvents_.push_back(makeSound2D(SoundId::CorePickup, 0.90f, 1.25f));
                showStatusBanner("LUFTSCHLEUSE PASSIERT – FLUCHT GELUNGEN!", 5.0f);
            } else {
                const int remaining = std::max(0, coresRequired_ - coresCollected_);
                soundEvents_.push_back(makeSound2D(SoundId::UiClick, 0.70f, 0.68f));
                showStatusBanner(
                    "AUSGANG GESPERRT – NOCH " + std::to_string(remaining) +
                        (remaining == 1 ? " ENERGIEKERN BENÖTIGT" : " ENERGIEKERNE BENÖTIGT"),
                    3.0f);
            }
            break;
        }

        case InteractType::LoreClue: {
            inspectLoreClue(target.id);
            break;
        }
    }
}

void GameSession::update(float dt, const PlayerInput& input, const GameSettings& settings) {
    const float clampedDt = clamp(dt, 0.0f, 0.1f);
    if (clampedDt <= 0.0f) {
        return;
    }

    switch (state_) {
        case GameState::Title:
            updateTitleShowcase(clampedDt);
            return;

        case GameState::Paused:
        case GameState::Dead:
        case GameState::Escaped:
            return;

        case GameState::Jumpscare:
            updateJumpscare(clampedDt);
            return;

        case GameState::Playing:
            break;
    }

    elapsedTime_ += clampedDt;
    tickRunIntro(clampedDt);
    if (statusBannerTimer_ > 0.0f) {
        statusBannerTimer_ = std::max(0.0f, statusBannerTimer_ - clampedDt);
        if (statusBannerTimer_ <= 0.0f) {
            statusBanner_.clear();
        }
    }
    updateLoreOverlay(clampedDt);

    // Clear previous tick's noise events at start of Playing tick so callers/tests
    // can inspect events emitted during this frame after update() returns.
    noiseBus_.clear();

    std::vector<bool> closedDoorMask = interactables_.buildClosedDoorMask();
    Player& p = players_[0];

    // 1. Update player movement, stamina, flashlight, glowsticks
    p.update(clampedDt, input, settings, map_, interactables_, closedDoorMask,
             noiseBus_, soundEvents_);

    // 2. Process context-sensitive interaction ([E])
    if (input.interactPressed) {
        handleInteraction(closedDoorMask);
        if (state_ != GameState::Playing) {
            return;
        }
    }

    // 3. Check automatic walk-through victory on unlocked exit airlock
    if (interactables_.exitGate().unlocked && !p.inLocker()) {
        if (distXZ(p.position(), interactables_.exitGate().worldPos) < 1.25f) {
            state_ = GameState::Escaped;
            clearRunIntro();
            interactPrompt_.clear();
            soundEvents_.push_back(makeSound2D(SoundId::CorePickup, 0.90f, 1.25f));
            showStatusBanner("LUFTSCHLEUSE PASSIERT – FLUCHT GELUNGEN!", 5.0f);
            return;
        }
    }

    // 4. Advance interactable animations & glowstick physics
    interactables_.update(clampedDt, map_, noiseBus_, soundEvents_);
    glareTimer_ = std::max(0.0f, glareTimer_ - clampedDt);
    updateThrowables(clampedDt);
    updateRandomEvents(clampedDt);

    // 5. Update Monster AI (sensing, pathfinding, door breaking, hit / jumpscare kill)
    const MonsterUpdateResult aiResult = monsters_.update(
        clampedDt, map_, interactables_, p, noiseBus_, soundEvents_);

    nearestMonsterDistance_ = aiResult.nearestMonsterDist;
    anyMonsterChasing_ = aiResult.anyChasing;

    bool survivedHitThisTick = false;
    if (aiResult.playerCaught) {
        LockerRuntime* locker = p.inLocker()
                                    ? interactables_.getLocker(p.activeLockerId())
                                    : nullptr;
        const bool fatal = p.applySingleplayerHit(locker);
        if (fatal) {
            triggerJumpscare(aiResult);
            return;
        }

        survivedHitThisTick = true;
        if (Monster* m = monsters_.getMonster(aiResult.catchingMonsterId)) {
            m->stunTimer = balance_.spMonsterStunSec;
            m->vel = glm::vec3(0.0f);
            m->targetLockerId = -1;
            m->breakingDoorId = -1;
            m->alertIntensity = 0.85f;
        }

        // Brief camera knock/jolt + muffled impact audio + survival warning banner
        p.setYawPitch(p.yaw() + 0.14f, p.pitch() + 0.10f);
        soundEvents_.push_back(makeSound2D(SoundId::Jumpscare, 0.55f, 0.86f));
        soundEvents_.push_back(makeSound2D(SoundId::VhsStatic, 0.55f, 1.0f));
        fearLevel_ = 1.0f;
        playerFearLevels_[0] = 1.0f;

        if (p.health() <= 1) {
            showStatusBanner("VERLETZT! FLIEH & VERSTECK DICH – NÄCHSTER TREFFER TÖDLICH!", 4.5f);
        } else {
            showStatusBanner(
                "VERLETZT (" + std::to_string(p.health()) + "/" +
                    std::to_string(p.maxHealth()) + ") – FLIEH & VERSTECK DICH!",
                4.0f);
        }
    } else {
        // Recover +1 HP after remaining undetected & far from monsters (Easy / Normal)
        const bool safeFromMonsters = !anyMonsterChasing_ && (nearestMonsterDistance_ >= 10.0f);
        if (p.tickSingleplayerRecovery(clampedDt, safeFromMonsters)) {
            showStatusBanner("ATEM BERUHIGT – ZUSTAND STABILISIERT", 3.5f);
            soundEvents_.push_back(makeSound2D(SoundId::ItemPickup, 0.55f, 0.88f));
        }
    }

    // 6. Compute smooth fearLevel (0..1) driving heartbeat, VHS distortion & flashlight flicker
    const float proximityFear = 1.0f - smoothstep(2.2f, 15.0f, aiResult.nearestMonsterDist);
    float targetFear = proximityFear;
    if (aiResult.anyChasing) {
        targetFear += 0.32f;
    } else if (aiResult.anyAlert) {
        targetFear += 0.14f;
    }
    if (interactables_.exitGate().alarmActive) {
        targetFear = std::max(targetFear, 0.22f);
    }
    if (survivedHitThisTick) {
        targetFear = 1.0f;
    }
    targetFear = clamp(targetFear, 0.0f, 1.0f);

    const float fearRate = (targetFear > fearLevel_) ? 4.0f : 0.90f;
    fearLevel_ = lerp(fearLevel_, targetFear, clamp(fearRate * clampedDt, 0.0f, 1.0f));
    playerFearLevels_[0] = fearLevel_;

    // 7. Update flashlight flicker from battery & fear
    p.updateFlashlightFlicker(clampedDt, fearLevel_, elapsedTime_);

    // 8. Refresh HUD interact prompt & rare ambient audio Easter egg
    currentInteractTarget_ = interactables_.findBestInteractTarget(
        p.eyePosition(),
        p.forwardDir(),
        map_,
        p.inLocker(),
        p.activeLockerId());
    interactPrompt_ = currentInteractTarget_.prompt;
    updateAmbientLoreAudio(clampedDt);
}

// =============================================================================
// CO-OP AUTHORITATIVE HOST & CLIENT SIMULATION
// =============================================================================

void GameSession::handleCoopInteraction(int playerIdx, const std::vector<bool>& closedDoorMask) {
    const std::size_t pi = static_cast<std::size_t>(clamp(playerIdx, 0, 1));
    const std::size_t otherIdx = 1u - pi;
    Player& p = players_[pi];
    const Player& partner = players_[otherIdx];
    const bool isLocal = (playerIdx == localPlayerIndex_);

    if (!p.isAlive()) {
        return;
    }

    if (p.inLocker()) {
        if (LockerRuntime* locker = interactables_.getLocker(p.activeLockerId())) {
            p.exitLocker(*locker, noiseBus_, soundEvents_);
        }
        return;
    }

    const bool soloOverrideEligible = partner.isDeadSpectator();
    const InteractTarget target = interactables_.findBestInteractTargetCoop(
        p.eyePosition(), p.forwardDir(), map_, false, -1,
        partner.isDowned(), partner.position(), soloOverrideEligible);

    switch (target.type) {
        case InteractType::None:
        case InteractType::DualConsoleA:
        case InteractType::DualConsoleB:
        case InteractType::RevivePartner:
            break;

        case InteractType::Door: {
            const DoorRuntime* door = interactables_.getDoor(target.id);
            if (door != nullptr && door->isVaultDoor && !door->vaultUnlocked) {
                if (isLocal) {
                    soundEvents_.push_back(makeSound2D(SoundId::UiClick, 0.70f, 0.65f));
                    showStatusBanner("TRESOR GESPERRT – AKTIVIERT BEIDE KONSOLEN!", 3.0f);
                }
                break;
            }
            const bool slam = !p.isCrouching();
            interactables_.toggleDoor(target.id, slam, noiseBus_, soundEvents_);
            break;
        }

        case InteractType::Locker: {
            if (LockerRuntime* locker = interactables_.getLocker(target.id)) {
                const bool witnessed = monsters_.witnessLockerEntry(
                    locker->id, *locker, p, map_, closedDoorMask);
                p.enterLocker(*locker, witnessed, noiseBus_, soundEvents_);
                if (witnessed && isLocal) {
                    showStatusBanner("DU WURDEST GESEHEN!", 2.5f);
                }
            }
            break;
        }

        case InteractType::Pickup: {
            ItemType pickedType = ItemType::EnergyCore;
            const PickupRuntime* candidate = interactables_.getPickup(target.id);
            if (candidate != nullptr &&
                ((candidate->type == ItemType::NoiseDecoy && p.decoys() >= MAX_THROWABLES_PER_TYPE) ||
                 (candidate->type == ItemType::Flashbang && p.flashbangs() >= MAX_THROWABLES_PER_TYPE))) {
                if (p.playerIndex() == localPlayerIndex_) {
                    showStatusBanner("KEIN PLATZ MEHR (MAX. 3)", 2.0f);
                }
                break;
            }
            if (!interactables_.collectPickup(target.id, pickedType)) {
                break;
            }
            const PickupRuntime* pickup = interactables_.getPickup(target.id);
            const glm::vec3 pickupPos = (pickup != nullptr) ? pickup->worldPos : p.position();

            switch (pickedType) {
                case ItemType::EnergyCore: {
                    ++coresCollected_;
                    interactables_.exitGate().coresCollected = coresCollected_;
                    noiseBus_.emit(pickupPos, NoiseType::CorePickup);
                    soundEvents_.push_back(makeSound2D(SoundId::CorePickup, 0.95f, 1.0f));

                    const int newlyActivated = monsters_.onCoreCollectedCoop(
                        coresCollected_, coresRequired_, players_, map_, soundEvents_);

                    coopEvents_.push_back(CoopEventNotice{
                        static_cast<uint8_t>(CoopEventType::CoreCollected),
                        static_cast<uint8_t>(playerIdx),
                        static_cast<int16_t>(target.id),
                        pickupPos,
                        static_cast<uint32_t>(coresCollected_),
                        "ENERGIEKERN " + std::to_string(coresCollected_) + "/" + std::to_string(coresRequired_)
                    });

                    if (coresCollected_ >= coresRequired_) {
                        interactables_.exitGate().alarmActive = true;
                        soundEvents_.push_back(makeSound2D(SoundId::ExitAlarm, 0.72f, 1.0f));
                        showStatusBanner(
                            "ALLE ENERGIEKERNE GESAMMELT – AKTIVIERT BEIDE AUSGANGS-KONSOLEN!",
                            6.0f);
                    } else if (newlyActivated > 0) {
                        showStatusBanner(
                            "ENERGIEKERN " + std::to_string(coresCollected_) + "/" +
                                std::to_string(coresRequired_) + " – WARNUNG: NEUER JÄGER AKTIV!",
                            5.0f);
                    } else {
                        showStatusBanner(
                            "ENERGIEKERN GESAMMELT (" + std::to_string(coresCollected_) + "/" +
                                std::to_string(coresRequired_) + ")",
                            3.5f);
                    }
                    break;
                }

                case ItemType::Battery: {
                    const float charge = balance_.batteryPickupPercent;
                    const int chargePct = static_cast<int>(std::round(charge));
                    p.addBattery(charge);
                    if (isLocal) {
                        soundEvents_.push_back(makeSound2D(SoundId::ItemPickup, 0.85f, 1.05f));
                        showStatusBanner("BATTERIE AUFGENOMMEN (+" + std::to_string(chargePct) + "%)", 2.5f);
                    } else {
                        soundEvents_.push_back(makeSound3D(SoundId::ItemPickup, pickupPos, 0.70f, 1.05f, 2.5f, 18.0f));
                    }
                    break;
                }

                case ItemType::GlowstickPack:
                    p.addGlowsticks(3);
                    if (isLocal) {
                        soundEvents_.push_back(makeSound2D(SoundId::ItemPickup, 0.85f, 1.15f));
                        showStatusBanner("KNICKLICHT-PACK AUFGENOMMEN (+3)", 2.5f);
                    } else {
                        soundEvents_.push_back(makeSound3D(SoundId::ItemPickup, pickupPos, 0.70f, 1.15f, 2.5f, 18.0f));
                    }
                    break;

                case ItemType::NoiseDecoy:
                case ItemType::Flashbang: {
                    const bool isDecoy = (pickedType == ItemType::NoiseDecoy);
                    p.setThrowables(p.decoys() + (isDecoy ? 1 : 0), p.flashbangs() + (isDecoy ? 0 : 1));
                    if (isLocal) {
                        soundEvents_.push_back(makeSound2D(SoundId::ItemPickup, 0.85f, 0.95f));
                        showStatusBanner(isDecoy ? "GERÄUSCHKÖDER AUFGENOMMEN" : "BLENDGRANATE AUFGENOMMEN", 2.5f);
                    } else {
                        soundEvents_.push_back(makeSound3D(SoundId::ItemPickup, pickupPos, 0.70f, 0.95f, 2.5f, 18.0f));
                    }
                    break;
                }
            }
            break;
        }

        case InteractType::ExitGate: {
            if (interactables_.exitGate().unlocked) {
                const bool partnerBlockingDowned = partner.isDowned();
                const bool partnerReady =
                    partner.isDeadSpectator() ||
                    (partner.isAlive() && !partner.inLocker() &&
                     distXZ(partner.position(), interactables_.exitGate().worldPos) <= 4.5f);
                if (!partnerBlockingDowned && partnerReady) {
                    state_ = GameState::Escaped;
                    clearRunIntro();
                    interactPrompt_.clear();
                    soundEvents_.push_back(makeSound2D(SoundId::CorePickup, 0.90f, 1.25f));
                    showStatusBanner("LUFTSCHLEUSE PASSIERT – CO-OP FLUCHT GELUNGEN!", 5.0f);
                    coopEvents_.push_back(CoopEventNotice{
                        static_cast<uint8_t>(CoopEventType::GameEnded),
                        static_cast<uint8_t>(playerIdx),
                        -1,
                        interactables_.exitGate().worldPos,
                        1u, // 1 = Escaped
                        "FLUCHT GELUNGEN"
                    });
                } else if (isLocal) {
                    showStatusBanner(
                        partnerBlockingDowned
                            ? "PARTNER IST AM BODEN – RETTE IHN ZUERST!"
                            : "WARTE AUF PARTNER AN DER LUFTSCHLEUSE!",
                        3.0f);
                }
            } else if (isLocal) {
                soundEvents_.push_back(makeSound2D(SoundId::UiClick, 0.70f, 0.68f));
                if (coresCollected_ >= coresRequired_) {
                    showStatusBanner("AUSGANG GESPERRT – BEIDE AUSGANGS-KONSOLEN AKTIVIEREN!", 3.5f);
                } else {
                    const int remaining = std::max(0, coresRequired_ - coresCollected_);
                    showStatusBanner(
                        "AUSGANG GESPERRT – NOCH " + std::to_string(remaining) +
                            (remaining == 1 ? " ENERGIEKERN BENÖTIGT" : " ENERGIEKERNE BENÖTIGT"),
                        3.0f);
                }
            }
            break;
        }

        case InteractType::LoreClue: {
            if (isLocal) {
                inspectLoreClue(target.id);
            }
            break;
        }
    }
}

void GameSession::updateCoopVoiceAndRadio(float dt,
                                          const std::array<PlayerInput, 2>& inputs,
                                          const GameSettings& settings) {
    lastRadioPingAge_ = std::min(999.0f, lastRadioPingAge_ + dt);

    for (int p = 0; p < 2; ++p) {
        const std::size_t pi = static_cast<std::size_t>(p);
        Player& pl = players_[pi];
        const PlayerInput& in = inputs[pi];

        radioPingCooldown_[pi] = std::max(0.0f, radioPingCooldown_[pi] - dt);
        walkieNoiseTimer_[pi] = std::max(0.0f, walkieNoiseTimer_[pi] - dt);

        if (pl.isDeadSpectator()) {
            prevWalkieActive_[pi] = false;
            continue;
        }

        // 1. Loud Voice Proximity -> NoiseBus (attracts Listener & Sentinel!)
        const float loudVoiceThreshold = std::max(settings.micThreshold * 1.8f, 0.10f);
        if (in.voiceLevel >= loudVoiceThreshold && pl.voiceNoiseCooldown() <= 0.0f) {
            const float radiusScale = clamp(in.voiceLevel / 0.25f, 0.70f, 1.35f);
            const float loudScale = clamp(in.voiceLevel * 2.5f, 0.55f, 1.0f);
            noiseBus_.emit(pl.position(), NoiseType::VoiceLoud, radiusScale, loudScale);
            pl.setVoiceNoiseCooldown(0.45f);
        }

        // 2. Walkie-Talkie [V] -> Clicks + audible static noise on BOTH radios!
        const bool walkieNow = in.walkieTalkieHeld;
        if (walkieNow && !prevWalkieActive_[pi]) {
            if (p == localPlayerIndex_) {
                soundEvents_.push_back(makeSound2D(SoundId::RadioClickOn, 0.75f, 1.0f));
            } else {
                soundEvents_.push_back(makeSound2D(SoundId::RadioClickOn, 0.65f, 0.94f));
            }
            noiseBus_.emit(pl.position(), NoiseType::WalkieTalkie);
            const Player& other = players_[1u - pi];
            if (!other.isDeadSpectator()) {
                noiseBus_.emit(other.position(), NoiseType::WalkieTalkie);
            }
            walkieNoiseTimer_[pi] = 0.90f;
        } else if (!walkieNow && prevWalkieActive_[pi]) {
            soundEvents_.push_back(makeSound2D(SoundId::RadioClickOff, 0.70f, 1.0f));
        } else if (walkieNow && walkieNoiseTimer_[pi] <= 0.0f) {
            noiseBus_.emit(pl.position(), NoiseType::WalkieTalkie);
            const Player& other = players_[1u - pi];
            if (!other.isDeadSpectator()) {
                noiseBus_.emit(other.position(), NoiseType::WalkieTalkie);
            }
            walkieNoiseTimer_[pi] = 0.90f;
        }
        prevWalkieActive_[pi] = walkieNow;

        // 3. Digital Radio Ping [Q] -> NoiseBus + 3D/2D Ping + HUD Sector Notice
        if (in.radioPingPressed && radioPingCooldown_[pi] <= 0.0f) {
            radioPingCooldown_[pi] = 2.5f;
            const SectorId sec = map_.getSector(worldToTile(pl.position()));
            noiseBus_.emit(pl.position(), NoiseType::RadioPing);
            soundEvents_.push_back(makeSound3D(SoundId::RadioPing, pl.eyePosition(), 0.90f, 1.0f, 4.0f, 36.0f));
            if (p == localPlayerIndex_) {
                soundEvents_.push_back(makeSound2D(SoundId::RadioPing, 0.50f, 1.04f));
            } else {
                soundEvents_.push_back(makeSound2D(SoundId::RadioPing, 0.62f, 0.96f));
            }

            lastRadioPingSector_ = sec;
            lastRadioPingAge_ = 0.0f;
            lastRadioPingWasFake_ = false;

            coopEvents_.push_back(CoopEventNotice{
                static_cast<uint8_t>(CoopEventType::RadioPing),
                static_cast<uint8_t>(p),
                -1,
                pl.position(),
                static_cast<uint32_t>(sec),
                sectorLabel(sec)
            });
        }
    }
}

void GameSession::updateCoopDownedAndRevive(float dt,
                                            const std::array<PlayerInput, 2>& inputs,
                                            const std::vector<bool>& closedDoorMask) {
    for (int downedIdx = 0; downedIdx < 2; ++downedIdx) {
        const std::size_t di = static_cast<std::size_t>(downedIdx);
        const std::size_t ri = 1u - di;
        Player& downed = players_[di];
        const Player& reviver = players_[ri];

        if (!downed.isDowned()) {
            continue;
        }

        bool activelyReviving = false;
        if (reviver.isAlive() && !reviver.inLocker() && inputs[ri].interactHeld) {
            const float dist = distXZ(reviver.position(), downed.position());
            if (dist <= 2.40f &&
                Pathfinder::hasLineOfSight(map_, closedDoorMask, reviver.position(), downed.position())) {
                bool facingEnough = (dist <= 1.65f);
                if (!facingEnough && dist > 1e-4f) {
                    const glm::vec3 toDowned(
                        (downed.position().x - reviver.position().x) / dist,
                        0.0f,
                        (downed.position().z - reviver.position().z) / dist);
                    const glm::vec3 fwd = reviver.forwardDirXZ();
                    facingEnough = (fwd.x * toDowned.x + fwd.z * toDowned.z) >= 0.25f;
                }
                if (facingEnough) {
                    activelyReviving = true;
                }
            }
        }

        if (activelyReviving) {
            const float reviveDur = std::max(0.1f, balance_.reviveDuration);
            const float nextProg = clamp(downed.reviveProgress() + dt / reviveDur, 0.0f, 1.0f);
            downed.setReviveProgress(nextProg);
            if (nextProg >= 1.0f) {
                downed.revive();
                soundEvents_.push_back(makeSound2D(SoundId::ReviveComplete, 0.92f, 1.0f));
                soundEvents_.push_back(makeSound3D(SoundId::ReviveComplete, downed.position(), 0.90f, 1.0f, 3.0f, 24.0f));
                coopEvents_.push_back(CoopEventNotice{
                    static_cast<uint8_t>(CoopEventType::PlayerRevived),
                    static_cast<uint8_t>(1 - downedIdx),
                    static_cast<int16_t>(downedIdx),
                    downed.position(),
                    0u,
                    "PARTNER WIEDERBELEBT!"
                });
                showStatusBanner(
                    (downedIdx == localPlayerIndex_)
                        ? "DU WURDEST WIEDERBELEBT!"
                        : "PARTNER WIEDERBELEBT!",
                    3.5f);
            }
        } else {
            // Smoothly decay revive progress and tick 60s bleed-out countdown
            downed.setReviveProgress(std::max(0.0f, downed.reviveProgress() - dt * 0.65f));
            const float remaining = std::max(0.0f, downed.downedTimer() - dt);
            downed.setDownedTimer(remaining);
            if (remaining <= 0.0f) {
                downed.enterDeadSpectator();
                coopEvents_.push_back(CoopEventNotice{
                    static_cast<uint8_t>(CoopEventType::PlayerDied),
                    static_cast<uint8_t>(downedIdx),
                    -1,
                    downed.position(),
                    0u,
                    "VERBLUTET"
                });
                showStatusBanner(
                    (downedIdx == localPlayerIndex_)
                        ? "VERBLUTET – SPECTATOR-KAMERA AKTIV"
                        : "PARTNER VERBLUTET – SOLO-NOTFALL-OVERRIDE AKTIV!",
                    4.5f);
            }
        }
    }
}

void GameSession::updateCoopDualConsoles(float dt,
                                         const std::array<PlayerInput, 2>& inputs,
                                         const std::vector<bool>& closedDoorMask) {
    const bool soloOverrideEligible = players_[0].isDeadSpectator() || players_[1].isDeadSpectator();

    auto isPlayerAtConsole = [&](int pIdx, const glm::vec3& consolePos) -> bool {
        const Player& pl = players_[static_cast<std::size_t>(pIdx)];
        if (!pl.isAlive() || pl.inLocker()) {
            return false;
        }
        const float dist = distXZ(pl.position(), consolePos);
        if (dist > 2.55f) {
            return false;
        }
        if (!Pathfinder::hasLineOfSight(map_, closedDoorMask, pl.position(), consolePos)) {
            return false;
        }
        if (dist <= 1.35f) {
            return true;
        }
        const glm::vec3 toConsole(
            (consolePos.x - pl.position().x) / dist,
            0.0f,
            (consolePos.z - pl.position().z) / dist);
        const glm::vec3 fwd = pl.forwardDirXZ();
        return (fwd.x * toConsole.x + fwd.z * toConsole.z) >= 0.30f;
    };

    for (auto& dc : interactables_.dualConsoles()) {
        if (dc.unlocked) {
            continue;
        }
        if (dc.isExit && coresCollected_ < coresRequired_) {
            dc.consoleAActive = false;
            dc.consoleBActive = false;
            dc.holderA = -1;
            dc.holderB = -1;
            dc.syncTimer = 0.0f;
            dc.soloOverrideActive = false;
            dc.soloProgress = 0.0f;
            continue;
        }

        bool shouldUnlock = false;

        if (soloOverrideEligible) {
            // 6.0s Hold-[E] Solo Emergency Override emitting loud SoloOverrideAlarm!
            bool holdingOverride = false;
            glm::vec3 activePos = dc.posA;
            bool onA = false;
            bool onB = false;

            for (int p = 0; p < 2; ++p) {
                const std::size_t pi = static_cast<std::size_t>(p);
                if (!players_[pi].isAlive() || !inputs[pi].interactHeld) {
                    continue;
                }
                const bool nearA = isPlayerAtConsole(p, dc.posA);
                const bool nearB = isPlayerAtConsole(p, dc.posB);
                if (nearA || nearB) {
                    holdingOverride = true;
                    onA = nearA;
                    onB = !nearA && nearB;
                    activePos = onA ? dc.posA : dc.posB;
                    break;
                }
            }

            if (holdingOverride) {
                const float soloDur = std::max(0.1f, balance_.soloOverrideDuration);
                dc.soloOverrideActive = true;
                dc.consoleAActive = onA;
                dc.consoleBActive = onB;
                dc.soloProgress = clamp(dc.soloProgress + dt / soloDur, 0.0f, 1.0f);
                dc.alarmEmitTimer -= dt;
                if (dc.alarmEmitTimer <= 0.0f) {
                    noiseBus_.emit(activePos, NoiseType::SoloOverrideAlarm);
                    soundEvents_.push_back(makeSound3D(SoundId::ExitAlarm, activePos, 0.90f, 1.15f, 4.0f, 38.0f));
                    dc.alarmEmitTimer = 1.2f;
                }
                if (dc.soloProgress >= 1.0f) {
                    shouldUnlock = true;
                }
            } else {
                dc.soloOverrideActive = false;
                dc.consoleAActive = false;
                dc.consoleBActive = false;
                dc.soloProgress = std::max(0.0f, dc.soloProgress - dt * 0.40f);
                dc.alarmEmitTimer = 0.0f;
            }
        } else {
            // Standard 2-player Dual-Console sync (2.5s sync window; distinct players required!)
            dc.soloOverrideActive = false;
            dc.soloProgress = 0.0f;
            dc.alarmEmitTimer = 0.0f;

            for (int p = 0; p < 2; ++p) {
                const std::size_t pi = static_cast<std::size_t>(p);
                const bool wantsAct = inputs[pi].interactPressed || inputs[pi].interactHeld;
                if (!wantsAct) {
                    continue;
                }
                const bool atA = isPlayerAtConsole(p, dc.posA);
                const bool atB = isPlayerAtConsole(p, dc.posB);
                if (!atA && !atB) {
                    continue;
                }
                // If within range of both, pick whichever console is closer to player
                bool chooseA = atA;
                if (atA && atB) {
                    chooseA = distXZ(players_[pi].position(), dc.posA) <= distXZ(players_[pi].position(), dc.posB);
                }

                if (chooseA) {
                    if (dc.holderB == p) {
                        dc.consoleBActive = false;
                        dc.holderB = -1;
                    }
                    const bool freshLock = (!dc.consoleAActive || dc.holderA != p);
                    dc.consoleAActive = true;
                    dc.holderA = p;
                    dc.syncTimer = DUAL_CONSOLE_SYNC_WINDOW_SEC;
                    if (freshLock) {
                        soundEvents_.push_back(makeSound3D(SoundId::DualConsoleLock, dc.posA, 0.90f, 1.0f, 3.5f, 26.0f));
                    }
                } else {
                    if (dc.holderA == p) {
                        dc.consoleAActive = false;
                        dc.holderA = -1;
                    }
                    const bool freshLock = (!dc.consoleBActive || dc.holderB != p);
                    dc.consoleBActive = true;
                    dc.holderB = p;
                    dc.syncTimer = DUAL_CONSOLE_SYNC_WINDOW_SEC;
                    if (freshLock) {
                        soundEvents_.push_back(makeSound3D(SoundId::DualConsoleLock, dc.posB, 0.90f, 1.06f, 3.5f, 26.0f));
                    }
                }
            }

            if (dc.consoleAActive && dc.consoleBActive &&
                dc.holderA >= 0 && dc.holderB >= 0 && dc.holderA != dc.holderB) {
                shouldUnlock = true;
            } else if (dc.syncTimer > 0.0f) {
                dc.syncTimer = std::max(0.0f, dc.syncTimer - dt);
                if (dc.syncTimer <= 0.0f) {
                    dc.consoleAActive = false;
                    dc.consoleBActive = false;
                    dc.holderA = -1;
                    dc.holderB = -1;
                }
            }
        }

        if (shouldUnlock) {
            dc.unlocked = true;
            dc.consoleAActive = true;
            dc.consoleBActive = true;
            dc.soloOverrideActive = false;
            dc.syncTimer = 0.0f;

            if (dc.isExit) {
                interactables_.unlockExitGate(soundEvents_);
                soundEvents_.push_back(makeSound2D(SoundId::DualConsoleLock, 0.95f, 1.10f));
                showStatusBanner("AUSGANGS-LUFTSCHLEUSE ENTSPERRT – ALLE ZUM AUSGANG!", 6.0f);
                coopEvents_.push_back(CoopEventNotice{
                    static_cast<uint8_t>(CoopEventType::ExitUnlocked),
                    0u,
                    static_cast<int16_t>(dc.id),
                    interactables_.exitGate().worldPos,
                    0u,
                    "AUSGANGS-LUFTSCHLEUSE ENTSPERRT!"
                });
            } else {
                interactables_.unlockVaultDoor(dc.vaultDoorId, soundEvents_);
                soundEvents_.push_back(makeSound2D(SoundId::DualConsoleLock, 0.85f, 1.05f));
                showStatusBanner("CO-OP VORRATSKAMMER GEÖFFNET!", 4.5f);
                const DoorRuntime* vDoor = interactables_.getDoor(dc.vaultDoorId);
                const glm::vec3 vPos = (vDoor != nullptr) ? vDoor->worldPos : dc.posA;
                coopEvents_.push_back(CoopEventNotice{
                    static_cast<uint8_t>(CoopEventType::VaultOpened),
                    0u,
                    static_cast<int16_t>(dc.vaultDoorId),
                    vPos,
                    static_cast<uint32_t>(dc.id),
                    "VORRATSKAMMER GEÖFFNET!"
                });
            }
        }
    }
}

void GameSession::refreshCoopLocalHudAndMimicTell(const std::vector<bool>& closedDoorMask) {
    const Player& local = localPlayer();
    const Player& partner = remotePlayer();
    const bool soloOverrideEligible = partner.isDeadSpectator();

    if (local.isAlive()) {
        currentInteractTarget_ = interactables_.findBestInteractTargetCoop(
            local.eyePosition(),
            local.forwardDir(),
            map_,
            local.inLocker(),
            local.activeLockerId(),
            partner.isDowned(),
            partner.position(),
            soloOverrideEligible);
        interactPrompt_ = currentInteractTarget_.prompt;
    } else if (local.isDowned()) {
        currentInteractTarget_ = InteractTarget{};
        interactPrompt_ = "AM BODEN – WARTE AUF PARTNER";
    } else {
        currentInteractTarget_ = InteractTarget{};
        interactPrompt_ = "SPECTATOR-MODUS";
    }

    // Revive progress for HUD bar (either local reviving partner, or partner reviving local)
    revivePromptProgress_ = 0.0f;
    if (partner.isDowned() && partner.reviveProgress() > 0.0f) {
        revivePromptProgress_ = partner.reviveProgress();
    } else if (local.isDowned() && local.reviveProgress() > 0.0f) {
        revivePromptProgress_ = local.reviveProgress();
    }

    // Console progress for HUD bar (Solo override progress OR active sync timer ratio)
    consolePromptProgress_ = 0.0f;
    for (const auto& dc : interactables_.dualConsoles()) {
        if (dc.unlocked) {
            continue;
        }
        const float nearDist = std::min(distXZ(local.position(), dc.posA), distXZ(local.position(), dc.posB));
        if (nearDist <= 4.0f) {
            if (dc.soloOverrideActive && dc.soloProgress > 0.0f) {
                consolePromptProgress_ = std::max(consolePromptProgress_, dc.soloProgress);
            } else if ((dc.consoleAActive || dc.consoleBActive) && dc.syncTimer > 0.0f) {
                consolePromptProgress_ = std::max(
                    consolePromptProgress_,
                    clamp(dc.syncTimer / DUAL_CONSOLE_SYNC_WINDOW_SEC, 0.0f, 1.0f));
            }
        }
    }

    // Fair subtle micro-VHS glitch tell when looking straight at a disguised Mimic UNIT-09 within 12m!
    float glitch = 0.0f;
    if (!local.isDeadSpectator()) {
        const glm::vec3 eye = local.eyePosition();
        const glm::vec3 fwd = local.forwardDir();
        for (const auto& m : monsters_.monsters()) {
            if (!m.active || m.type != MonsterType::Mimic) {
                continue;
            }
            const float d = distXZ(local.position(), m.pos);
            if (d > 12.0f || d < 1e-3f) {
                continue;
            }
            if (!Pathfinder::hasLineOfSight(map_, closedDoorMask, local.position(), m.pos)) {
                continue;
            }
            const glm::vec3 mimicHead(m.pos.x, m.eyeHeight(), m.pos.z);
            const glm::vec3 delta = mimicHead - eye;
            const float len = glm::length(delta);
            if (len < 1e-4f) {
                continue;
            }
            const float align = glm::dot(fwd, delta / len);
            if (m.state == MonsterState::MimicReveal) {
                glitch = std::max(glitch, 0.95f);
            } else if (m.mimicDisguised && align > 0.82f) {
                const float distFactor = 1.0f - smoothstep(2.5f, 12.0f, d);
                const float angleFactor = smoothstep(0.82f, 0.985f, align);
                const float microPulse = 0.42f + 0.58f * std::abs(std::sin(elapsedTime_ * 11.0f));
                glitch = std::max(glitch, clamp(distFactor * angleFactor * microPulse, 0.0f, 0.85f));
            }
        }
    }
    mimicGlitchFactor_ = glitch;
}

void GameSession::updateCoopHost(float dt,
                                 const PlayerInput& hostInput,
                                 const PlayerInput& clientInput,
                                 const GameSettings& settings) {
    const float clampedDt = clamp(dt, 0.0f, 0.1f);
    if (clampedDt <= 0.0f) {
        return;
    }

    if (state_ == GameState::Jumpscare) {
        updateJumpscare(clampedDt);
        return;
    }
    if (state_ != GameState::Playing) {
        return;
    }

    elapsedTime_ += clampedDt;
    tickRunIntro(clampedDt);
    if (statusBannerTimer_ > 0.0f) {
        statusBannerTimer_ = std::max(0.0f, statusBannerTimer_ - clampedDt);
        if (statusBannerTimer_ <= 0.0f) {
            statusBanner_.clear();
        }
    }
    if (localCoopJumpscareTimer_ > 0.0f) {
        localCoopJumpscareTimer_ = std::max(0.0f, localCoopJumpscareTimer_ - clampedDt);
    }
    updateLoreOverlay(clampedDt);

    noiseBus_.clear();
    const std::array<PlayerInput, 2> inputs = {hostInput, clientInput};
    std::vector<bool> closedDoorMask = interactables_.buildClosedDoorMask();

    // 1. Update BOTH players authoritatively
    for (int p = 0; p < 2; ++p) {
        const std::size_t pi = static_cast<std::size_t>(p);
        players_[pi].update(clampedDt, inputs[pi], settings, map_, interactables_,
                            closedDoorMask, noiseBus_, soundEvents_);
    }

    // 2. Process context-sensitive [E] interactions for both players
    for (int p = 0; p < 2; ++p) {
        if (inputs[static_cast<std::size_t>(p)].interactPressed) {
            handleCoopInteraction(p, closedDoorMask);
            if (state_ != GameState::Playing) {
                return;
            }
        }
    }

    // 3. Process VoiceLoud, Walkie-Talkie [V], and Radio Ping [Q]
    updateCoopVoiceAndRadio(clampedDt, inputs, settings);

    // 4. Process 60s Downed countdown & 4s Hold-[E] Revive
    updateCoopDownedAndRevive(clampedDt, inputs, closedDoorMask);

    // 5. Process Dual Consoles (Exit + Supply Vaults) & 6s Solo Emergency Override
    updateCoopDualConsoles(clampedDt, inputs, closedDoorMask);

    // 6. Check automatic walk-through victory on unlocked Exit Airlock
    if (interactables_.exitGate().unlocked) {
        const glm::vec3 exitPos = interactables_.exitGate().worldPos;
        const bool p0Alive = players_[0].isAlive();
        const bool p1Alive = players_[1].isAlive();
        const bool anyDowned = players_[0].isDowned() || players_[1].isDowned();

        bool allLivingAtExit = false;
        if (!anyDowned) {
            if (p0Alive && p1Alive) {
                // Keep walk-through radius (< 2.15m console offset) inside the airlock threshold
                // so unlocking the Exit Dual Consoles does not prematurely escape before walking in.
                allLivingAtExit = !players_[0].inLocker() && !players_[1].inLocker() &&
                                  distXZ(players_[0].position(), exitPos) <= 1.65f &&
                                  distXZ(players_[1].position(), exitPos) <= 1.65f;
            } else if (p0Alive && players_[1].isDeadSpectator()) {
                allLivingAtExit = !players_[0].inLocker() &&
                                  distXZ(players_[0].position(), exitPos) <= 1.45f;
            } else if (p1Alive && players_[0].isDeadSpectator()) {
                allLivingAtExit = !players_[1].inLocker() &&
                                  distXZ(players_[1].position(), exitPos) <= 1.45f;
            }
        }

        if (allLivingAtExit) {
            state_ = GameState::Escaped;
            clearRunIntro();
            interactPrompt_.clear();
            soundEvents_.push_back(makeSound2D(SoundId::CorePickup, 0.90f, 1.25f));
            showStatusBanner("LUFTSCHLEUSE PASSIERT – CO-OP FLUCHT GELUNGEN!", 5.0f);
            coopEvents_.push_back(CoopEventNotice{
                static_cast<uint8_t>(CoopEventType::GameEnded),
                0u,
                -1,
                exitPos,
                1u,
                "CO-OP FLUCHT GELUNGEN!"
            });
            return;
        }
    }

    // 7. Advance interactables & glowstick physics
    interactables_.update(clampedDt, map_, noiseBus_, soundEvents_);
    glareTimer_ = std::max(0.0f, glareTimer_ - clampedDt);
    updateThrowables(clampedDt);
    updateRandomEvents(clampedDt);

    // 8. Update multi-player Monster AI + Mimic UNIT-09
    const MonsterUpdateResult aiResult = monsters_.updateCoop(
        clampedDt, map_, interactables_, players_, noiseBus_, soundEvents_);

    // Forward Mimic bait events (Voice Replay & Fake Radio Ping) into CoopEvents + HUD
    for (const auto& bait : aiResult.mimicBaitEvents) {
        if (bait.isVoiceReplay) {
            coopEvents_.push_back(CoopEventNotice{
                static_cast<uint8_t>(CoopEventType::MimicVoiceReplay),
                2u,
                static_cast<int16_t>(bait.monsterId),
                bait.pos,
                bait.clipSeed,
                ""
            });
        } else {
            lastRadioPingSector_ = bait.fakeSector;
            lastRadioPingAge_ = 0.0f;
            lastRadioPingWasFake_ = true;
            coopEvents_.push_back(CoopEventNotice{
                static_cast<uint8_t>(CoopEventType::MimicFakePing),
                2u,
                static_cast<int16_t>(bait.monsterId),
                bait.pos,
                static_cast<uint32_t>(bait.fakeSector),
                sectorLabel(bait.fakeSector)
            });
        }
    }

    // 9. Handle per-player catches -> Downed (or Team Game Over if BOTH players are Downed/Dead!)
    bool localJustCaught = false;
    MonsterUpdateResult localCatchSummary{};

    for (int p = 0; p < 2; ++p) {
        const std::size_t pi = static_cast<std::size_t>(p);
        if (!aiResult.playerCaughtByIndex[pi] || !players_[pi].isAlive()) {
            continue;
        }

        LockerRuntime* locker = players_[pi].inLocker()
                                    ? interactables_.getLocker(players_[pi].activeLockerId())
                                    : nullptr;
        players_[pi].enterDowned(locker);

        const std::string cause = buildDeathCauseText(
            aiResult.catchingMonsterTypeByIndex[pi],
            aiResult.rippedFromLockerByIndex[pi]);
        deathCause_ = cause;

        const SectorId downedSector = map_.getSector(worldToTile(players_[pi].position()));
        const int downedSecs = static_cast<int>(std::round(balance_.downedDuration));
        std::string downedNoticeText = cause;
        if (balance_.showDownedSectorHint) {
            downedNoticeText = "PARTNER AM BODEN IN " + std::string(sectorLabel(downedSector)) +
                               "! RETTE IHN (" + std::to_string(downedSecs) + "s)!";
        }

        coopEvents_.push_back(CoopEventNotice{
            static_cast<uint8_t>(CoopEventType::JumpscareTrigger),
            static_cast<uint8_t>(p),
            static_cast<int16_t>(aiResult.catchingMonsterIdByIndex[pi]),
            players_[pi].position(),
            static_cast<uint32_t>(aiResult.catchingMonsterTypeByIndex[pi]),
            cause
        });
        coopEvents_.push_back(CoopEventNotice{
            static_cast<uint8_t>(CoopEventType::PlayerDowned),
            static_cast<uint8_t>(p),
            static_cast<int16_t>(aiResult.catchingMonsterIdByIndex[pi]),
            players_[pi].position(),
            static_cast<uint32_t>(downedSector),
            downedNoticeText
        });

        if (p == localPlayerIndex_) {
            localJustCaught = true;
            localCatchSummary.playerCaught = true;
            localCatchSummary.catchingMonsterId = aiResult.catchingMonsterIdByIndex[pi];
            localCatchSummary.catchingMonsterType = aiResult.catchingMonsterTypeByIndex[pi];
            localCatchSummary.rippedFromLocker = aiResult.rippedFromLockerByIndex[pi];
            triggerLocalCoopJumpscare(
                aiResult.catchingMonsterIdByIndex[pi],
                aiResult.catchingMonsterTypeByIndex[pi],
                cause);
            showStatusBanner(
                "SCHWER VERLETZT! WARTE AUF PARTNER-WIEDERBELEBUNG (" +
                    std::to_string(downedSecs) + "s)!",
                5.0f);
        } else if (balance_.showDownedSectorHint) {
            showStatusBanner(
                "PARTNER AM BODEN IN " + std::string(sectorLabel(downedSector)) +
                    "! RETTE IHN (" + std::to_string(downedSecs) + "s)!",
                6.0f);
        } else {
            showStatusBanner(
                "PARTNER AM BODEN! RETTE IHN INNERHALB VON " +
                    std::to_string(downedSecs) + "s!",
                5.0f);
        }
    }

    // Team Game Over ONLY when BOTH players are Downed or DeadSpectator!
    if (!players_[0].isAlive() && !players_[1].isAlive()) {
        if (localJustCaught) {
            triggerJumpscare(localCatchSummary);
        } else {
            state_ = GameState::Dead;
            clearRunIntro();
            interactPrompt_.clear();
            coopEvents_.push_back(CoopEventNotice{
                static_cast<uint8_t>(CoopEventType::GameEnded),
                0u,
                -1,
                localPlayer().position(),
                0u,
                deathCause_.empty() ? "BEIDE AGENTEN AUSGEFALLEN" : deathCause_
            });
        }
        return;
    }

    // 10. Compute per-player smooth fear levels & flashlight flicker
    for (int p = 0; p < 2; ++p) {
        const std::size_t pi = static_cast<std::size_t>(p);
        const float dist = aiResult.nearestMonsterDistByIndex[pi];
        const float proximityFear = 1.0f - smoothstep(2.2f, 15.0f, dist);
        float targetFear = proximityFear;
        if (aiResult.anyChasingByIndex[pi]) {
            targetFear += 0.32f;
        } else if (aiResult.anyAlertByIndex[pi]) {
            targetFear += 0.14f;
        }
        if (interactables_.exitGate().alarmActive) {
            targetFear = std::max(targetFear, 0.22f);
        }
        if (players_[pi].isDowned()) {
            targetFear = std::max(targetFear, 0.85f);
        }
        targetFear = clamp(targetFear, 0.0f, 1.0f);

        const float fearRate = (targetFear > playerFearLevels_[pi]) ? 4.0f : 0.90f;
        playerFearLevels_[pi] = lerp(
            playerFearLevels_[pi], targetFear, clamp(fearRate * clampedDt, 0.0f, 1.0f));
        players_[pi].updateFlashlightFlicker(clampedDt, playerFearLevels_[pi], elapsedTime_);
    }

    const std::size_t li = static_cast<std::size_t>(localPlayerIndex_);
    fearLevel_ = playerFearLevels_[li];
    nearestMonsterDistance_ = aiResult.nearestMonsterDistByIndex[li];
    anyMonsterChasing_ = aiResult.anyChasingByIndex[li];

    // 11. Refresh Co-op HUD prompts, progress bars, subtle Mimic VHS glitch tell & rare ambient audio
    closedDoorMask = interactables_.buildClosedDoorMask();
    refreshCoopLocalHudAndMimicTell(closedDoorMask);
    updateAmbientLoreAudio(clampedDt);
}

void GameSession::updateCoopClient(float dt,
                                   const PlayerInput& localInput,
                                   const GameSettings& settings) {
    const float clampedDt = clamp(dt, 0.0f, 0.1f);
    if (clampedDt <= 0.0f) {
        return;
    }

    if (state_ == GameState::Jumpscare) {
        updateJumpscare(clampedDt);
        return;
    }
    if (state_ != GameState::Playing) {
        return;
    }

    elapsedTime_ += clampedDt;
    tickRunIntro(clampedDt);
    lastRadioPingAge_ = std::min(999.0f, lastRadioPingAge_ + clampedDt);
    if (statusBannerTimer_ > 0.0f) {
        statusBannerTimer_ = std::max(0.0f, statusBannerTimer_ - clampedDt);
        if (statusBannerTimer_ <= 0.0f) {
            statusBanner_.clear();
        }
    }
    if (localCoopJumpscareTimer_ > 0.0f) {
        localCoopJumpscareTimer_ = std::max(0.0f, localCoopJumpscareTimer_ - clampedDt);
    }
    updateLoreOverlay(clampedDt);

    noiseBus_.clear();
    std::vector<bool> closedDoorMask = interactables_.buildClosedDoorMask();

    // Predict local player (Slot 0 or Slot 1) movement, camera, flashlight, and stamina smoothly.
    // Suppress local glowstick spawn because Host/Server snapshot replicates authoritative glowsticks.
    const std::size_t li = static_cast<std::size_t>(localPlayerIndex_);
    PlayerInput predictedInput = localInput;
    predictedInput.glowstickPressed = false;
    predictedInput.decoyPressed = false;
    predictedInput.flashbangPressed = false;
    players_[li].update(
        clampedDt, predictedInput, settings, map_, interactables_,
        closedDoorMask, noiseBus_, soundEvents_);

    // Purely local optional LoreClue inspection directly from the deterministic BunkerMap
    // (zero extra network packets, never overrides survival interactables or emits noise!).
    if (localInput.interactPressed && players_[li].isAlive() && !players_[li].inLocker()) {
        const Player& partner = remotePlayer();
        const InteractTarget localTarget = interactables_.findBestInteractTargetCoop(
            players_[li].eyePosition(),
            players_[li].forwardDir(),
            map_,
            false,
            -1,
            partner.isDowned(),
            partner.position(),
            partner.isDeadSpectator());
        if (localTarget.type == InteractType::LoreClue) {
            inspectLoreClue(localTarget.id);
        }
    }

    // Smooth local animations (doors, pickups, glowsticks) between snapshots
    interactables_.update(clampedDt, map_, noiseBus_, soundEvents_);

    // Audio/visual cues the server does not send: decoy beeps, siren, Watcher scraping.
    glareTimer_ = std::max(0.0f, glareTimer_ - clampedDt);
    for (const auto& g : interactables_.glowsticks()) {
        if (g.kind == ProjectileKind::Decoy && g.settled &&
            std::floor(g.age / DECOY_BEEP_INTERVAL_SEC) !=
                std::floor((g.age - clampedDt) / DECOY_BEEP_INTERVAL_SEC)) {
            soundEvents_.push_back(makeSound3D(SoundId::DistressBeep, g.pos, 0.80f, 1.6f, 3.0f, 30.0f));
        }
    }
    RandomEventState event = randomEvents_.state();
    if (event.type != RandomEventType::None) {
        event.remaining = std::max(0.0f, event.remaining - clampedDt);
        randomEvents_.setReplicated(event);
        if (event.type == RandomEventType::Alarm) {
            clientSirenTimer_ -= clampedDt;
            if (clientSirenTimer_ <= 0.0f) {
                clientSirenTimer_ = ALARM_PULSE_SEC;
                soundEvents_.push_back(makeSound3D(SoundId::ExitAlarm, event.pos, 0.90f, 1.30f, 4.0f, 40.0f));
            }
        }
    }
    for (const auto& m : monsters_.monsters()) {
        if (m.active && m.type == MonsterType::Watcher &&
            std::abs(m.animPhase - watcherScrapePhase_) > 2.6f) {
            watcherScrapePhase_ = m.animPhase;
            soundEvents_.push_back(makeSound3D(
                SoundId::StoneScrape, m.pos + glm::vec3(0.0f, 0.4f, 0.0f), 0.45f, 1.0f, 2.5f, 20.0f));
        }
    }

    // Local radio click audio feedback for instant feel
    if (localInput.walkieTalkieHeld && !prevWalkieActive_[li]) {
        soundEvents_.push_back(makeSound2D(SoundId::RadioClickOn, 0.75f, 1.0f));
    } else if (!localInput.walkieTalkieHeld && prevWalkieActive_[li]) {
        soundEvents_.push_back(makeSound2D(SoundId::RadioClickOff, 0.70f, 1.0f));
    }
    prevWalkieActive_[li] = localInput.walkieTalkieHeld;

    // Estimate local nearest monster distance & fear between snapshots
    float nearest = 999.0f;
    bool chasing = false;
    for (const auto& m : monsters_.monsters()) {
        if (!m.active || (m.type == MonsterType::Mimic && m.mimicDisguised)) {
            continue;
        }
        nearest = std::min(nearest, distXZ(players_[li].position(), m.pos));
        if (m.state == MonsterState::Chase || m.state == MonsterState::BreakDoor) {
            chasing = true;
        }
    }
    nearestMonsterDistance_ = nearest;
    anyMonsterChasing_ = chasing;

    const float proximityFear = 1.0f - smoothstep(2.2f, 15.0f, nearest);
    float targetFear = proximityFear + (chasing ? 0.30f : 0.0f);
    if (interactables_.exitGate().alarmActive) {
        targetFear = std::max(targetFear, 0.22f);
    }
    if (players_[li].isDowned()) {
        targetFear = std::max(targetFear, 0.85f);
    }
    targetFear = clamp(targetFear, 0.0f, 1.0f);
    const float fearRate = (targetFear > fearLevel_) ? 4.0f : 0.90f;
    fearLevel_ = lerp(fearLevel_, targetFear, clamp(fearRate * clampedDt, 0.0f, 1.0f));
    playerFearLevels_[li] = fearLevel_;
    players_[li].updateFlashlightFlicker(clampedDt, fearLevel_, elapsedTime_);

    refreshCoopLocalHudAndMimicTell(closedDoorMask);
    updateAmbientLoreAudio(clampedDt);
}

} // namespace horror

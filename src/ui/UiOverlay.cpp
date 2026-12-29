#include "ui/UiOverlay.hpp"

#include "core/Math.hpp"
#include "ui/InputNames.hpp"
#include "ui/UiStyle.hpp"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>

namespace horror {

using namespace uistyle;

namespace {

constexpr std::size_t kMaxVisibleLanLobbies = 4u;

std::string formatFloat1(float val) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(val));
    return std::string(buf);
}

std::string formatFloat2(float val) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(val));
    return std::string(buf);
}

std::string difficultyMenuLabel(Difficulty diff) {
    switch (diff) {
        case Difficulty::Small:  return "SMALL (3 CORES)";
        case Difficulty::Medium: return "MEDIUM (4 CORES)";
        case Difficulty::Large:  return "LARGE (5 CORES)";
    }
    return "MEDIUM (4 CORES)";
}

std::string coopDifficultyMenuLabel(Difficulty diff) {
    switch (diff) {
        case Difficulty::Small:  return "SMALL 35x35 (6 CORES)";
        case Difficulty::Medium: return "MEDIUM 45x45 (7 CORES)";
        case Difficulty::Large:  return "LARGE 55x55 (8 CORES)";
    }
    return "MEDIUM 45x45 (7 CORES)";
}

std::string coopDifficultyShortLabel(uint8_t rawDiff) {
    switch (rawDiff) {
        case 0:  return "SMALL 35x35";
        case 1:  return "MEDIUM 45x45";
        case 2:  return "LARGE 55x55";
        default: return "MEDIUM 45x45";
    }
}

glm::vec4 challengeModeColor(ChallengeMode mode) noexcept {
    switch (mode) {
        case ChallengeMode::Easy:      return kColGreen;
        case ChallengeMode::Normal:    return kColCyan;
        case ChallengeMode::Nightmare: return kColRed;
    }
    return kColCyan;
}

int vhsLevelIndex(float intensity) noexcept {
    if (intensity < 0.5f) {
        return 0;
    }
    if (intensity < 1.5f) {
        return 1;
    }
    return 2;
}

const char* vhsLevelLabel(float intensity) noexcept {
    switch (vhsLevelIndex(intensity)) {
        case 0: return "OFF";
        case 1: return "NORMAL";
        case 2: return "HIGH";
    }
    return "NORMAL";
}

const char* noiseTypeLabel(NoiseType type) noexcept {
    switch (type) {
        case NoiseType::CrouchStep:        return "CROUCH";
        case NoiseType::WalkStep:          return "STEP";
        case NoiseType::SprintStep:        return "SPRINT";
        case NoiseType::DoorOpen:          return "DOOR";
        case NoiseType::DoorSlam:          return "DOOR SLAM";
        case NoiseType::GlowstickDrop:     return "GLOWSTICK";
        case NoiseType::CorePickup:        return "CORE PULSE";
        case NoiseType::LockerUse:         return "LOCKER";
        case NoiseType::VoiceLoud:         return "VOICE (LOUD)";
        case NoiseType::WalkieTalkie:      return "WALKIE-TALKIE";
        case NoiseType::RadioPing:         return "RADIO PING";
        case NoiseType::SoloOverrideAlarm: return "OVERRIDE ALARM";
        case NoiseType::DecoyBeep:         return "DECOY";
        case NoiseType::FlashbangBang:     return "FLASHBANG";
        case NoiseType::AlarmSiren:        return "SIREN";
    }
    return "QUIET";
}

const char* monsterShortStateName(MonsterState state) noexcept {
    switch (state) {
        case MonsterState::Patrol:      return "PATROL";
        case MonsterState::Alert:       return "ALERT";
        case MonsterState::Chase:       return "CHASE";
        case MonsterState::BreakDoor:   return "BREAK";
        case MonsterState::Search:      return "SEARCH";
        case MonsterState::MimicLure:   return "MIMIC_LURE";
        case MonsterState::MimicReveal: return "MIMIC_REVEAL";
    }
    return "PATROL";
}

glm::vec4 monsterStateColor(MonsterState state, float clockSec) noexcept {
    switch (state) {
        case MonsterState::Patrol:    return glm::vec4(0.68f, 0.72f, 0.78f, 1.0f);
        case MonsterState::Alert:     return glm::vec4(0.98f, 0.90f, 0.24f, 1.0f);
        case MonsterState::Chase: {
            const float pulse = 0.72f + 0.28f * std::sin(clockSec * 12.0f);
            return glm::vec4(1.0f, 0.16f * pulse, 0.16f * pulse, 1.0f);
        }
        case MonsterState::BreakDoor: return glm::vec4(1.0f, 0.48f, 0.12f, 1.0f);
        case MonsterState::Search:    return glm::vec4(0.95f, 0.68f, 0.24f, 1.0f);
        case MonsterState::MimicLure: return glm::vec4(0.88f, 0.34f, 0.96f, 1.0f);
        case MonsterState::MimicReveal: {
            const float pulse = 0.65f + 0.35f * std::sin(clockSec * 18.0f);
            return glm::vec4(1.0f, 0.14f * pulse, 0.78f * pulse, 1.0f);
        }
    }
    return kColWhite;
}

const char* lifeStateShortLabel(PlayerLifeState life) noexcept {
    switch (life) {
        case PlayerLifeState::Alive:         return "ALIVE";
        case PlayerLifeState::Downed:        return "DOWNED";
        case PlayerLifeState::DeadSpectator: return "DEAD";
    }
    return "ALIVE";
}

std::string lifeStateOutcomeLabel(PlayerLifeState life, bool escaped) {
    switch (life) {
        case PlayerLifeState::Alive:         return escaped ? "ESCAPED" : "ACTIVE";
        case PlayerLifeState::Downed:        return "CRITICAL";
        case PlayerLifeState::DeadSpectator: return "FALLEN";
    }
    return "UNKNOWN";
}

uint64_t parseSeedString(const std::string& text) noexcept {
    uint64_t value = 0;
    for (char c : text) {
        if (c >= '0' && c <= '9') {
            value = value * 10ULL + static_cast<uint64_t>(c - '0');
        }
    }
    return value;
}

const char* lorePropHeaderLabel(LorePropType type) noexcept {
    switch (type) {
        case LorePropType::BrokenTerminal: return "// TERMINAL FRAGMENT";
        case LorePropType::CassetteTape:   return "// TAPE FRAGMENT";
        case LorePropType::IdBadge:        return "// ID BADGE";
        case LorePropType::LockerScratch:  return "// CARVED MESSAGE";
    }
    return "// FRAGMENT";
}

glm::vec4 lorePropAccentColor(LorePropType type) noexcept {
    switch (type) {
        case LorePropType::BrokenTerminal: return glm::vec4(0.32f, 0.86f, 0.90f, 1.0f);
        case LorePropType::CassetteTape:   return glm::vec4(0.92f, 0.72f, 0.30f, 1.0f);
        case LorePropType::IdBadge:        return glm::vec4(0.58f, 0.82f, 0.86f, 1.0f);
        case LorePropType::LockerScratch:  return glm::vec4(0.86f, 0.56f, 0.32f, 1.0f);
    }
    return kColAmber;
}

glm::vec4 lorePropTextColor(LorePropType type) noexcept {
    switch (type) {
        case LorePropType::BrokenTerminal: return glm::vec4(0.84f, 0.95f, 0.92f, 1.0f);
        case LorePropType::CassetteTape:   return glm::vec4(0.96f, 0.89f, 0.72f, 1.0f);
        case LorePropType::IdBadge:        return glm::vec4(0.90f, 0.93f, 0.90f, 1.0f);
        case LorePropType::LockerScratch:  return glm::vec4(0.92f, 0.84f, 0.74f, 1.0f);
    }
    return kColWhite;
}

bool isValidJoinAddrChar(char ch) noexcept {
    const unsigned char u = static_cast<unsigned char>(ch);
    return std::isalnum(u) != 0 || ch == '.' || ch == ':' || ch == '-' || ch == '_';
}

char scancodeToDigit(SDL_Scancode scancode) noexcept {
    if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9) {
        return static_cast<char>('1' + (scancode - SDL_SCANCODE_1));
    }
    if (scancode == SDL_SCANCODE_0) {
        return '0';
    }
    if (scancode >= SDL_SCANCODE_KP_1 && scancode <= SDL_SCANCODE_KP_9) {
        return static_cast<char>('1' + (scancode - SDL_SCANCODE_KP_1));
    }
    if (scancode == SDL_SCANCODE_KP_0) {
        return '0';
    }
    return '\0';
}

std::string utf8Prefix(const std::string& text, float fraction) {
    const float f = clamp(fraction, 0.0f, 1.0f);
    if (f <= 0.0f || text.empty()) {
        return {};
    }
    if (f >= 1.0f) {
        return text;
    }
    std::size_t totalChars = 0;
    for (unsigned char c : text) {
        if ((c & 0xC0u) != 0x80u) {
            ++totalChars;
        }
    }
    const std::size_t keepChars = std::max<std::size_t>(
        1u, static_cast<std::size_t>(std::ceil(static_cast<float>(totalChars) * f)));
    std::size_t seen = 0;
    std::size_t bytePos = 0;
    while (bytePos < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[bytePos]);
        if ((c & 0xC0u) != 0x80u) {
            if (seen >= keepChars) {
                break;
            }
            ++seen;
        }
        ++bytePos;
    }
    return text.substr(0, bytePos);
}

} // namespace

UiOverlay::~UiOverlay() {
    shutdown();
}

bool UiOverlay::init() {
    return batch_.init();
}

void UiOverlay::shutdown() noexcept {
    batch_.shutdown();
}

void UiOverlay::setTitleSelection(Difficulty difficulty,
                                  uint64_t seed,
                                  ChallengeMode challengeMode) {
    titleDifficulty_ = difficulty;
    titleChallengeMode_ = challengeMode;
    titleSeed_ = seed;
    seedInputText_ = std::to_string(seed);
    if (seedInputText_.size() > 12) {
        seedInputText_.resize(12);
        titleSeed_ = parseSeedString(seedInputText_);
    }
}

uint64_t UiOverlay::rollRandomSeed() {
    std::random_device rd;
    uint64_t entropy = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
    entropy ^= SDL_GetTicksNS();
    entropy ^= (rngCounter_++ * 0x9E3779B97F4A7C15ULL);
    Rng tempRng(entropy);
    // Crisp 6-digit VCR seed (100000..999999)
    const uint64_t nextSeed = static_cast<uint64_t>(tempRng.rangeInt(100000, 999999));
    setTitleSelection(titleDifficulty_, nextSeed, titleChallengeMode_);
    return nextSeed;
}

void UiOverlay::setServerJoinAddress(const std::string& joinAddress) {
    if (!joinAddress.empty()) {
        joinAddressInputText_ = joinAddress;
        if (joinAddressInputText_.size() > 48) {
            joinAddressInputText_.resize(48);
        }
    }
}

void UiOverlay::syncServerLobbyConfig(Difficulty difficulty,
                                      uint64_t seed,
                                      bool autoRandomSeed,
                                      ChallengeMode challengeMode) {
    coopDifficulty_ = difficulty;
    coopChallengeMode_ = challengeMode;
    coopAutoRandomSeed_ = autoRandomSeed;
    if (autoRandomSeed || seed == 0ULL) {
        coopSeed_ = 0ULL;
        coopSeedInputText_ = "0";
    } else {
        coopSeed_ = seed;
        coopSeedInputText_ = std::to_string(seed);
        if (coopSeedInputText_.size() > 12) {
            coopSeedInputText_.resize(12);
            coopSeed_ = parseSeedString(coopSeedInputText_);
        }
    }
}

uint64_t UiOverlay::rollRandomCoopSeed() {
    std::random_device rd;
    uint64_t entropy = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
    entropy ^= SDL_GetTicksNS();
    entropy ^= (rngCounter_++ * 0x9E3779B97F4A7C15ULL);
    Rng tempRng(entropy);
    const uint64_t nextSeed = static_cast<uint64_t>(tempRng.rangeInt(100000, 999999));
    coopSeed_ = nextSeed;
    coopAutoRandomSeed_ = false;
    coopSeedInputText_ = std::to_string(nextSeed);
    return nextSeed;
}

int UiOverlay::menuItemCount(const GameSession& session, const CoopUiState& coopUi) const noexcept {
    const GameState state = session.state();
    switch (state) {
        case GameState::Title:
            if (!coopUi.inCoopLobby) {
                return 8; // Karte, Modus, Seed, Start SP, Co-op Server, Statistik, Steuerung, Quit
            }
            if (isConnectedServerLobby(coopUi)) {
                return 6; // Karte, Modus, Seed, Bereit/Nicht Bereit, Run Starten, Trennen
            } else {
                const int lanCount = static_cast<int>(std::min(coopUi.lanLobbies.size(), kMaxVisibleLanLobbies));
                return 3 + lanCount; // Server IP:Port, Verbinden/Abbrechen, [LAN 0..k-1], Zurück
            }
        case GameState::Paused:
            return session.isCoop() ? 10 : 8;
        case GameState::Dead:
        case GameState::Escaped:
            if (session.isCoop()) {
                return 2; // Zurück zur Lobby, Trennen / Hauptmenü
            }
            return 3;
        case GameState::Playing:
        case GameState::Jumpscare:
            return 0;
    }
    return 0;
}

void UiOverlay::syncMenuContext(const GameSession& session, const CoopUiState& coopUi) {
    const GameState state = session.state();
    const bool isCoop = session.isCoop();
    const bool inLobby = (state == GameState::Title) && coopUi.inCoopLobby;
    const bool connectedLobby = inLobby && isConnectedServerLobby(coopUi);

    if (state != lastState_ ||
        isCoop != lastIsCoop_ ||
        inLobby != lastInCoopLobby_ ||
        connectedLobby != lastConnectedServerLobby_) {
        lastState_ = state;
        lastIsCoop_ = isCoop;
        lastInCoopLobby_ = inLobby;
        lastConnectedServerLobby_ = connectedLobby;
        closeSubScreen();

        if (state == GameState::Title) {
            if (!inLobby) {
                selectedIndex_ = 3; // RUN STARTEN (EINZELSPIELER)
            } else if (connectedLobby) {
                selectedIndex_ = 3; // BEREIT / NICHT BEREIT
            } else {
                selectedIndex_ = 1; // VERBINDEN
            }
        } else {
            selectedIndex_ = 0;
        }
    }

    const int count = menuItemCount(session, coopUi);
    if (count > 0 && selectedIndex_ >= count) {
        selectedIndex_ = count - 1;
    }
    if (selectedIndex_ < 0) {
        selectedIndex_ = 0;
    }
}

void UiOverlay::update(float dt, const GameSession& session) {
    const float clampedDt = clamp(dt, 0.0f, 0.1f);
    uiClock_ += clampedDt;

    const auto& noises = session.noiseBus().events();
    if (!noises.empty()) {
        float maxRadius = 0.0f;
        NoiseType loudestType = noises.front().type;
        for (const auto& evt : noises) {
            if (evt.radius >= maxRadius) {
                maxRadius = evt.radius;
                loudestType = evt.type;
            }
        }
        lastNoiseAge_ = 0.0f;
        lastNoiseRadius_ = maxRadius;
        lastNoiseType_ = loudestType;
        lastNoiseCount_ = static_cast<int>(noises.size());
    } else {
        lastNoiseAge_ = std::min(99.0f, lastNoiseAge_ + clampedDt);
    }
}

std::vector<UiOverlay::MenuWidget> UiOverlay::computeWidgets(const GameSession& session,
                                                             const CoopUiState& coopUi,
                                                             int viewportW,
                                                             int viewportH) const {
    std::vector<MenuWidget> widgets;
    const GameState state = session.state();
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);

    if (state == GameState::Title && !coopUi.inCoopLobby) {
        const float panelW = std::min(w - 48.0f * s, 620.0f * s);
        const float panelH = std::min(h - 92.0f * s, 466.0f * s);
        const float panelX = clamp(w * 0.08f, 24.0f * s, std::max(24.0f * s, (w - panelW) * 0.5f));
        const float panelY = clamp((h - panelH) * 0.44f, 24.0f * s, std::max(24.0f * s, h - panelH - 54.0f * s));

        const float padX = 28.0f * s;
        const float rowW = panelW - padX * 2.0f;
        const float rowX = panelX + padX;
        const float rowH = 38.0f * s;
        float curY = panelY + 106.0f * s;

        // 0: KARTE (Map size selector)
        {
            MenuWidget mw{};
            mw.index = 0;
            mw.bounds = {rowX, curY, rowW, rowH};
            mw.hasLeftRight = true;
            const float valX = rowX + rowW * 0.34f;
            const float arrowW = 34.0f * s;
            mw.leftControl = {valX, curY, arrowW, rowH};
            mw.rightControl = {rowX + rowW - arrowW, curY, arrowW, rowH};
            widgets.push_back(mw);
            curY += rowH + 26.0f * s; // Room for map info line
        }

        // 1: MODUS (Challenge mode selector)
        {
            MenuWidget mw{};
            mw.index = 1;
            mw.bounds = {rowX, curY, rowW, rowH};
            mw.hasLeftRight = true;
            const float valX = rowX + rowW * 0.34f;
            const float arrowW = 34.0f * s;
            mw.leftControl = {valX, curY, arrowW, rowH};
            mw.rightControl = {rowX + rowW - arrowW, curY, arrowW, rowH};
            widgets.push_back(mw);
            curY += rowH + 26.0f * s; // Room for 1-line mode summary
        }

        // 2: Seed selector + clickable [ZUFALLS-SEED] button on right
        {
            MenuWidget mw{};
            mw.index = 2;
            mw.bounds = {rowX, curY, rowW, rowH};
            mw.hasExtra = true;
            const float btnW = 190.0f * s;
            mw.extraControl = {rowX + rowW - btnW - 6.0f * s, curY + 5.0f * s, btnW, rowH - 10.0f * s};
            widgets.push_back(mw);
            curY += rowH + 16.0f * s;
        }

        // 3: RUN STARTEN (EINZELSPIELER)
        {
            MenuWidget mw{};
            mw.index = 3;
            mw.bounds = {rowX, curY, rowW, 46.0f * s};
            widgets.push_back(mw);
            curY += 46.0f * s + 14.0f * s;
        }

        // 4: CO-OP (SERVER)
        {
            MenuWidget mw{};
            mw.index = 4;
            mw.bounds = {rowX, curY, rowW, 44.0f * s};
            widgets.push_back(mw);
            curY += 44.0f * s + 14.0f * s;
        }

        // 5..7: STATISTIK, STEUERUNG, BEENDEN
        for (int i = 0; i < 3; ++i) {
            const float gap = 10.0f * s;
            const float btnW = (rowW - 2.0f * gap) / 3.0f;
            MenuWidget mw{};
            mw.index = 5 + i;
            mw.bounds = {rowX + static_cast<float>(i) * (btnW + gap), curY, btnW, rowH};
            widgets.push_back(mw);
        }
    } else if (state == GameState::Title && coopUi.inCoopLobby) {
        const float panelW = std::min(w - 44.0f * s, 740.0f * s);
        const float panelH = std::min(h - 92.0f * s, 560.0f * s);
        const float panelX = (w - panelW) * 0.5f;
        const float panelY = clamp((h - panelH) * 0.44f, 22.0f * s, std::max(22.0f * s, h - panelH - 52.0f * s));

        const float padX = 28.0f * s;
        const float rowW = panelW - padX * 2.0f;
        const float rowX = panelX + padX;

        if (isConnectedServerLobby(coopUi)) {
            // STATE B: Connected Dedicated Server Lobby (2-Slot)
            const float rowH = 36.0f * s;
            float curY = panelY + 176.0f * s;

            // 0: KARTE difficulty
            {
                MenuWidget mw{};
                mw.index = 0;
                mw.bounds = {rowX, curY, rowW, rowH};
                mw.hasLeftRight = true;
                const float valX = rowX + rowW * 0.34f;
                const float arrowW = 34.0f * s;
                mw.leftControl = {valX, curY, arrowW, rowH};
                mw.rightControl = {rowX + rowW - arrowW, curY, arrowW, rowH};
                widgets.push_back(mw);
                curY += rowH + 24.0f * s;
            }

            // 1: MODUS challenge mode
            {
                MenuWidget mw{};
                mw.index = 1;
                mw.bounds = {rowX, curY, rowW, rowH};
                mw.hasLeftRight = true;
                const float valX = rowX + rowW * 0.34f;
                const float arrowW = 34.0f * s;
                mw.leftControl = {valX, curY, arrowW, rowH};
                mw.rightControl = {rowX + rowW - arrowW, curY, arrowW, rowH};
                widgets.push_back(mw);
                curY += rowH + 24.0f * s;
            }

            // 2: SEED + [R] button
            {
                MenuWidget mw{};
                mw.index = 2;
                mw.bounds = {rowX, curY, rowW, rowH};
                mw.hasExtra = true;
                const float btnW = 192.0f * s;
                mw.extraControl = {rowX + rowW - btnW - 6.0f * s, curY + 5.0f * s, btnW, rowH - 10.0f * s};
                widgets.push_back(mw);
                curY += rowH + 14.0f * s;
            }

            // 3: BEREIT / NICHT BEREIT
            {
                MenuWidget mw{};
                mw.index = 3;
                mw.bounds = {rowX, curY, rowW, 42.0f * s};
                widgets.push_back(mw);
                curY += 52.0f * s;
            }

            // 4: RUN STARTEN
            {
                MenuWidget mw{};
                mw.index = 4;
                mw.bounds = {rowX, curY, rowW, 42.0f * s};
                widgets.push_back(mw);
                curY += 52.0f * s;
            }

            // 5: TRENNEN
            {
                MenuWidget mw{};
                mw.index = 5;
                mw.bounds = {rowX, curY, rowW, rowH};
                widgets.push_back(mw);
            }
        } else {
            // STATE A: Dedicated Server Browser & Connect
            float curY = panelY + 88.0f * s;

            // 0: SERVER IP:PORT input row
            {
                MenuWidget mw{};
                mw.index = 0;
                mw.bounds = {rowX, curY, rowW, 40.0f * s};
                widgets.push_back(mw);
                curY += 48.0f * s;
            }

            // 1: VERBINDEN / ABBRECHEN button
            {
                MenuWidget mw{};
                mw.index = 1;
                mw.bounds = {rowX, curY, rowW, 40.0f * s};
                widgets.push_back(mw);
                curY += 128.0f * s; // Status strip + LAN-SERVER header + box top padding
            }

            // 2 .. 2 + lanCount - 1: Clickable LAN-SERVER entries
            const int lanCount = static_cast<int>(std::min(coopUi.lanLobbies.size(), kMaxVisibleLanLobbies));
            const float entryH = 34.0f * s;
            const float entryGap = 5.0f * s;
            for (int i = 0; i < lanCount; ++i) {
                MenuWidget mw{};
                mw.index = 2 + i;
                mw.bounds = {rowX + 8.0f * s, curY, rowW - 16.0f * s, entryH};
                widgets.push_back(mw);
                curY += entryH + entryGap;
            }

            // Last widget: ZURÜCK ZUM HAUPTMENÜ
            {
                MenuWidget mw{};
                mw.index = 2 + lanCount;
                mw.bounds = {rowX, panelY + panelH - 70.0f * s, rowW, 38.0f * s};
                widgets.push_back(mw);
            }
        }
    } else if (state == GameState::Paused) {
        if (!session.isCoop()) {
            const float panelW = std::min(w - 48.0f * s, 600.0f * s);
            const float panelH = std::min(h - 60.0f * s, 552.0f * s);
            const float panelX = (w - panelW) * 0.5f;
            const float panelY = (h - panelH) * 0.5f;

            const float padX = 28.0f * s;
            const float rowW = panelW - padX * 2.0f;
            const float rowX = panelX + padX;
            const float rowH = 42.0f * s;
            const float gap = 10.0f * s;
            float curY = panelY + 86.0f * s;

            for (int i = 0; i < 8; ++i) {
                MenuWidget mw{};
                mw.index = i;
                mw.bounds = {rowX, curY, rowW, rowH};
                if (i >= 1 && i <= 4) {
                    mw.hasLeftRight = true;
                    const float valX = rowX + rowW * 0.58f;
                    const float arrowW = 36.0f * s;
                    mw.leftControl = {valX, curY, arrowW, rowH};
                    mw.rightControl = {rowX + rowW - arrowW, curY, arrowW, rowH};
                }
                widgets.push_back(mw);
                curY += rowH + gap;
                if (i == 0 || i == 4) {
                    curY += 6.0f * s;
                }
            }
        } else {
            // Live Co-op Pause menu (9 rows: Resume, Mouse, Master, Mic Mute, Mic Thresh, Voice Vol, VHS, Jitter, Disconnect)
            const float panelW = std::min(w - 48.0f * s, 640.0f * s);
            const float panelH = std::min(h - 44.0f * s, 548.0f * s);
            const float panelX = (w - panelW) * 0.5f;
            const float panelY = (h - panelH) * 0.5f;

            const float padX = 28.0f * s;
            const float rowW = panelW - padX * 2.0f;
            const float rowX = panelX + padX;
            const float rowH = 38.0f * s;
            const float gap = 7.0f * s;
            float curY = panelY + 84.0f * s;

            for (int i = 0; i < 10; ++i) {
                MenuWidget mw{};
                mw.index = i;
                mw.bounds = {rowX, curY, rowW, rowH};
                if (i >= 1 && i <= 7) {
                    mw.hasLeftRight = true;
                    const float valX = rowX + rowW * 0.58f;
                    const float arrowW = 34.0f * s;
                    mw.leftControl = {valX, curY, arrowW, rowH};
                    mw.rightControl = {rowX + rowW - arrowW, curY, arrowW, rowH};
                }
                widgets.push_back(mw);
                curY += rowH + gap;
                if (i == 0 || i == 7) {
                    curY += 6.0f * s;
                }
            }
        }
    } else if (state == GameState::Dead || state == GameState::Escaped) {
        const float panelW = std::min(w - 48.0f * s, 640.0f * s);
        const float panelH = std::min(h - 54.0f * s, session.isCoop() ? 548.0f * s : 510.0f * s);
        const float panelX = (w - panelW) * 0.5f;
        const float panelY = (h - panelH) * 0.5f;

        const float padX = 36.0f * s;
        const float rowW = panelW - padX * 2.0f;
        const float rowX = panelX + padX;
        const float rowH = 42.0f * s;
        const float gap = 10.0f * s;
        const int count = menuItemCount(session, coopUi);
        float curY = panelY + panelH - (static_cast<float>(count) * rowH +
                                        static_cast<float>(std::max(0, count - 1)) * gap +
                                        24.0f * s);

        for (int i = 0; i < count; ++i) {
            MenuWidget mw{};
            mw.index = i;
            mw.bounds = {rowX, curY, rowW, rowH};
            widgets.push_back(mw);
            curY += rowH + gap;
        }
    }

    return widgets;
}

bool UiOverlay::handleSeedDigitInput(SDL_Scancode scancode) {
    if (scancode == SDL_SCANCODE_BACKSPACE) {
        if (!seedInputText_.empty()) {
            seedInputText_.pop_back();
        }
        if (seedInputText_.empty()) {
            seedInputText_ = "0";
        }
        titleSeed_ = parseSeedString(seedInputText_);
        selectedIndex_ = 2;
        return true;
    }

    const char digit = scancodeToDigit(scancode);
    if (digit == '\0') {
        return false;
    }

    if (seedInputText_ == "0") {
        seedInputText_.clear();
    }
    if (seedInputText_.size() < 12) {
        seedInputText_.push_back(digit);
        titleSeed_ = parseSeedString(seedInputText_);
    }
    selectedIndex_ = 2;
    return true;
}

bool UiOverlay::handleCoopSeedDigitInput(SDL_Scancode scancode) {
    if (scancode == SDL_SCANCODE_BACKSPACE) {
        if (!coopSeedInputText_.empty()) {
            coopSeedInputText_.pop_back();
        }
        if (coopSeedInputText_.empty()) {
            coopSeedInputText_ = "0";
        }
        coopSeed_ = parseSeedString(coopSeedInputText_);
        coopAutoRandomSeed_ = (coopSeed_ == 0ULL);
        selectedIndex_ = 2;
        return true;
    }

    const char digit = scancodeToDigit(scancode);
    if (digit == '\0') {
        return false;
    }

    if (coopSeedInputText_ == "0") {
        coopSeedInputText_.clear();
    }
    if (coopSeedInputText_.size() < 12) {
        coopSeedInputText_.push_back(digit);
        coopSeed_ = parseSeedString(coopSeedInputText_);
        coopAutoRandomSeed_ = (coopSeed_ == 0ULL);
    }
    selectedIndex_ = 2;
    return true;
}

bool UiOverlay::handleJoinAddressChar(char ch) {
    if (!isValidJoinAddrChar(ch)) {
        return false;
    }
    if (joinAddressInputText_.size() < 48) {
        joinAddressInputText_.push_back(ch);
    }
    return true;
}

bool UiOverlay::handleJoinAddressKeyDown(const SDL_KeyboardEvent& keyEvent) {
    const SDL_Scancode sc = keyEvent.scancode;
    if (sc == SDL_SCANCODE_BACKSPACE) {
        if (!joinAddressInputText_.empty()) {
            joinAddressInputText_.pop_back();
        }
        return true;
    }

    const char digit = scancodeToDigit(sc);
    if (digit != '\0') {
        return handleJoinAddressChar(digit);
    }

    const bool shiftHeld = (keyEvent.mod & SDL_KMOD_SHIFT) != 0;
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) {
        const char letter = static_cast<char>('a' + (sc - SDL_SCANCODE_A));
        return handleJoinAddressChar(letter);
    }
    if (sc == SDL_SCANCODE_PERIOD || sc == SDL_SCANCODE_KP_PERIOD) {
        return handleJoinAddressChar(shiftHeld ? ':' : '.');
    }
    if (sc == SDL_SCANCODE_SEMICOLON) {
        return handleJoinAddressChar(':');
    }
    if (sc == SDL_SCANCODE_MINUS || sc == SDL_SCANCODE_KP_MINUS) {
        return handleJoinAddressChar(shiftHeld ? '_' : '-');
    }
    return false;
}

UiAction UiOverlay::adjustMenuItem(const GameSession& session,
                                   const CoopUiState& coopUi,
                                   int index,
                                   int delta,
                                   GameSettings& settings) {
    UiAction action{};
    if (delta == 0) {
        return action;
    }

    const GameState state = session.state();

    if (state == GameState::Title && !coopUi.inCoopLobby) {
        if (index == 0) {
            int d = static_cast<int>(titleDifficulty_) + delta;
            if (d < 0) d = 2;
            if (d > 2) d = 0;
            titleDifficulty_ = static_cast<Difficulty>(d);
            action.playClickSound = true;
            return action;
        }
        if (index == 1) {
            int m = static_cast<int>(titleChallengeMode_) + delta;
            if (m < 0) m = 2;
            if (m > 2) m = 0;
            titleChallengeMode_ = static_cast<ChallengeMode>(m);
            action.challengeMode = titleChallengeMode_;
            action.playClickSound = true;
            return action;
        }
        if (index == 2) {
            if (delta > 0) {
                titleSeed_ = (titleSeed_ < 999999999999ULL) ? (titleSeed_ + 1ULL) : 1ULL;
            } else {
                titleSeed_ = (titleSeed_ > 0ULL) ? (titleSeed_ - 1ULL) : 0ULL;
            }
            seedInputText_ = std::to_string(titleSeed_);
            action.playClickSound = true;
            return action;
        }
    } else if (state == GameState::Title && coopUi.inCoopLobby) {
        if (isConnectedServerLobby(coopUi) && canEditServerConfig(coopUi)) {
            if (index == 0) {
                int d = static_cast<int>(coopDifficulty_) + delta;
                if (d < 0) d = 2;
                if (d > 2) d = 0;
                coopDifficulty_ = static_cast<Difficulty>(d);
                action.type = UiActionType::LobbySetConfig;
                action.difficulty = coopDifficulty_;
                action.challengeMode = coopChallengeMode_;
                action.seed = coopSeed_;
                action.autoRandomSeed = coopAutoRandomSeed_;
                action.playClickSound = true;
                return action;
            }
            if (index == 1) {
                int m = static_cast<int>(coopChallengeMode_) + delta;
                if (m < 0) m = 2;
                if (m > 2) m = 0;
                coopChallengeMode_ = static_cast<ChallengeMode>(m);
                action.type = UiActionType::LobbySetConfig;
                action.difficulty = coopDifficulty_;
                action.challengeMode = coopChallengeMode_;
                action.seed = coopSeed_;
                action.autoRandomSeed = coopAutoRandomSeed_;
                action.playClickSound = true;
                return action;
            }
            if (index == 2) {
                if (delta > 0) {
                    coopSeed_ = (coopSeed_ < 999999999999ULL) ? (coopSeed_ + 1ULL) : 1ULL;
                } else {
                    coopSeed_ = (coopSeed_ > 0ULL) ? (coopSeed_ - 1ULL) : 0ULL;
                }
                coopAutoRandomSeed_ = (coopSeed_ == 0ULL);
                coopSeedInputText_ = std::to_string(coopSeed_);
                action.type = UiActionType::LobbySetConfig;
                action.difficulty = coopDifficulty_;
                action.challengeMode = coopChallengeMode_;
                action.seed = coopSeed_;
                action.autoRandomSeed = coopAutoRandomSeed_;
                action.playClickSound = true;
                return action;
            }
        }
    } else if (state == GameState::Paused) {
        if (!session.isCoop()) {
            switch (index) {
                case 1:
                    settings.mouseSensitivity += static_cast<float>(delta) * 0.0002f;
                    settings.mouseSensitivity = clamp(settings.mouseSensitivity, 0.0006f, 0.0060f);
                    settings.sanitize();
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;

                case 2:
                    settings.masterVolume =
                        std::round((settings.masterVolume + static_cast<float>(delta) * 0.05f) * 20.0f) / 20.0f;
                    settings.sanitize();
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;

                case 3: {
                    int lvl = vhsLevelIndex(settings.vhsIntensity) + delta;
                    if (lvl < 0) lvl = 2;
                    if (lvl > 2) lvl = 0;
                    settings.vhsIntensity = static_cast<float>(lvl);
                    settings.sanitize();
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;
                }

                case 4:
                    settings.ps1VertexSnap = !settings.ps1VertexSnap;
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;

                default:
                    break;
            }
        } else {
            // Live Co-op Pause settings
            switch (index) {
                case 1:
                    settings.mouseSensitivity += static_cast<float>(delta) * 0.0002f;
                    settings.mouseSensitivity = clamp(settings.mouseSensitivity, 0.0006f, 0.0060f);
                    settings.sanitize();
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;

                case 2:
                    settings.masterVolume =
                        std::round((settings.masterVolume + static_cast<float>(delta) * 0.05f) * 20.0f) / 20.0f;
                    settings.sanitize();
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;

                case 3: // Mikrofon AN / STUMM
                    settings.micMuted = !settings.micMuted;
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;

                case 4: // Mic-Schwelle
                    settings.micThreshold =
                        std::round((settings.micThreshold + static_cast<float>(delta) * 0.005f) * 200.0f) / 200.0f;
                    settings.micThreshold = clamp(settings.micThreshold, 0.005f, 0.25f);
                    settings.sanitize();
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;

                case 5: // Voice-Lautstärke (0%..300%)
                    settings.voiceVolume =
                        std::round((settings.voiceVolume + static_cast<float>(delta) * 0.10f) * 10.0f) / 10.0f;
                    settings.sanitize();
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;

                case 6: { // VHS-Intensität
                    int lvl = vhsLevelIndex(settings.vhsIntensity) + delta;
                    if (lvl < 0) lvl = 2;
                    if (lvl > 2) lvl = 0;
                    settings.vhsIntensity = static_cast<float>(lvl);
                    settings.sanitize();
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;
                }

                case 7: // PS1 Vertex-Jitter
                    settings.ps1VertexSnap = !settings.ps1VertexSnap;
                    action.type = UiActionType::SettingsChanged;
                    action.playClickSound = true;
                    return action;

                default:
                    break;
            }
        }
    }

    return action;
}

UiAction UiOverlay::activateMenuItem(const GameSession& session,
                                     const CoopUiState& coopUi,
                                     int index,
                                     GameSettings& settings) {
    UiAction action{};
    action.difficulty = titleDifficulty_;
    action.challengeMode = titleChallengeMode_;
    action.seed = titleSeed_;
    action.autoRandomSeed = coopAutoRandomSeed_;
    action.joinAddress = joinAddressInputText_;

    const GameState state = session.state();

    if (state == GameState::Title && !coopUi.inCoopLobby) {
        switch (index) {
            case 0:
                return adjustMenuItem(session, coopUi, 0, +1, settings);
            case 1:
                return adjustMenuItem(session, coopUi, 1, +1, settings);
            case 2:
                rollRandomSeed();
                action.seed = titleSeed_;
                action.playClickSound = true;
                return action;
            case 3:
                action.type = UiActionType::StartRun;
                action.difficulty = titleDifficulty_;
                action.challengeMode = titleChallengeMode_;
                action.seed = titleSeed_;
                action.playClickSound = true;
                return action;
            case 4:
                action.type = UiActionType::OpenCoopLobby;
                action.playClickSound = true;
                return action;
            case 5:
            case 6:
                openSubScreen(index == 5 ? UiSubScreen::Stats : UiSubScreen::Controls);
                action.playClickSound = true;
                return action;
            case 7:
                action.type = UiActionType::Quit;
                action.playClickSound = true;
                return action;
            default:
                break;
        }
    } else if (state == GameState::Title && coopUi.inCoopLobby) {
        if (isConnectedServerLobby(coopUi)) {
            // STATE B: Connected Dedicated Server Lobby
            const bool canEdit = canEditServerConfig(coopUi);
            const bool bothOccupied = coopUi.lobbyState.slots[0].occupied && coopUi.lobbyState.slots[1].occupied;
            switch (index) {
                case 0:
                    if (canEdit) {
                        return adjustMenuItem(session, coopUi, 0, +1, settings);
                    }
                    return action;
                case 1:
                    if (canEdit) {
                        return adjustMenuItem(session, coopUi, 1, +1, settings);
                    }
                    return action;
                case 2:
                    if (canEdit) {
                        rollRandomCoopSeed();
                        action.type = UiActionType::LobbySetConfig;
                        action.difficulty = coopDifficulty_;
                        action.challengeMode = coopChallengeMode_;
                        action.seed = coopSeed_;
                        action.autoRandomSeed = coopAutoRandomSeed_;
                        action.playClickSound = true;
                    }
                    return action;
                case 3:
                    action.type = UiActionType::LobbyToggleReady;
                    action.playClickSound = true;
                    return action;
                case 4:
                    if (bothOccupied) {
                        action.type = UiActionType::LobbyRequestStart;
                        action.playClickSound = true;
                    }
                    return action;
                case 5:
                    action.type = UiActionType::ClientDisconnect;
                    action.playClickSound = true;
                    return action;
                default:
                    break;
            }
        } else {
            // STATE A: Dedicated Server Browser & Connect
            const int lanCount = static_cast<int>(std::min(coopUi.lanLobbies.size(), kMaxVisibleLanLobbies));
            const bool isConnecting = (coopUi.connState == PeerConnectionState::Connecting);
            if (index == 0 || index == 1) {
                if (index == 1 && isConnecting) {
                    action.type = UiActionType::ClientDisconnect;
                    action.playClickSound = true;
                    return action;
                }
                if (!isConnecting && !joinAddressInputText_.empty()) {
                    action.type = UiActionType::ClientConnect;
                    action.joinAddress = joinAddressInputText_;
                    action.playClickSound = true;
                    return action;
                }
                return action;
            }
            if (index >= 2 && index < 2 + lanCount) {
                const LanLobbyEntry& entry = coopUi.lanLobbies[static_cast<std::size_t>(index - 2)];
                joinAddressInputText_ = entry.hostIp + ":" + std::to_string(entry.gamePort);
                action.type = UiActionType::ClientConnect;
                action.joinAddress = joinAddressInputText_;
                action.playClickSound = true;
                return action;
            }
            if (index == 2 + lanCount) {
                action.type = UiActionType::CloseCoopLobby;
                action.playClickSound = true;
                return action;
            }
        }
    } else if (state == GameState::Paused) {
        if (!session.isCoop()) {
            switch (index) {
                case 0:
                    action.type = UiActionType::Resume;
                    action.playClickSound = true;
                    return action;
                case 1:
                case 2:
                case 3:
                case 4:
                    return adjustMenuItem(session, coopUi, index, +1, settings);
                case 5:
                    openSubScreen(UiSubScreen::Controls);
                    action.playClickSound = true;
                    return action;
                case 6:
                    action.type = UiActionType::RestartSameSeed;
                    action.playClickSound = true;
                    return action;
                case 7:
                    action.type = UiActionType::ReturnToTitle;
                    action.playClickSound = true;
                    return action;
                default:
                    break;
            }
        } else {
            switch (index) {
                case 0:
                    action.type = UiActionType::Resume;
                    action.playClickSound = true;
                    return action;
                case 1:
                case 2:
                case 3:
                case 4:
                case 5:
                case 6:
                case 7:
                    return adjustMenuItem(session, coopUi, index, +1, settings);
                case 8:
                    openSubScreen(UiSubScreen::Controls);
                    action.playClickSound = true;
                    return action;
                case 9:
                    action.type = UiActionType::DisconnectToTitle;
                    action.playClickSound = true;
                    return action;
                default:
                    break;
            }
        }
    } else if (state == GameState::Dead || state == GameState::Escaped) {
        if (session.isCoop()) {
            switch (index) {
                case 0:
                    action.type = UiActionType::ReturnToCoopLobby;
                    action.playClickSound = true;
                    return action;
                case 1:
                    action.type = UiActionType::DisconnectToTitle;
                    action.playClickSound = true;
                    return action;
                default:
                    break;
            }
        } else if (state == GameState::Dead) {
            switch (index) {
                case 0:
                    action.type = UiActionType::RestartSameSeed;
                    action.playClickSound = true;
                    return action;
                case 1:
                    action.seed = rollRandomSeed();
                    action.type = UiActionType::RestartNewSeed;
                    action.playClickSound = true;
                    return action;
                case 2:
                    action.type = UiActionType::ReturnToTitle;
                    action.playClickSound = true;
                    return action;
                default:
                    break;
            }
        } else { // SP Escaped
            switch (index) {
                case 0:
                    action.seed = rollRandomSeed();
                    action.type = UiActionType::RestartNewSeed;
                    action.playClickSound = true;
                    return action;
                case 1:
                    action.type = UiActionType::RestartSameSeed;
                    action.playClickSound = true;
                    return action;
                case 2:
                    action.type = UiActionType::ReturnToTitle;
                    action.playClickSound = true;
                    return action;
                default:
                    break;
            }
        }
    }

    return action;
}

UiAction UiOverlay::handleEvent(const SDL_Event& event,
                                const GameSession& session,
                                GameSettings& settings,
                                int viewportW,
                                int viewportH,
                                float mouseScaleX,
                                float mouseScaleY,
                                const CoopUiState& coopUi) {
    UiAction action{};
    const GameState state = session.state();
    syncMenuContext(session, coopUi);

    if (subScreen_ != UiSubScreen::None) {
        return handleSubScreenEvent(event, settings, viewportW, viewportH, mouseScaleX, mouseScaleY);
    }

    const int itemCount = menuItemCount(session, coopUi);
    if (itemCount <= 0) {
        return action;
    }

    const bool inServerLobby =
        (state == GameState::Title) && coopUi.inCoopLobby && isConnectedServerLobby(coopUi);
    const bool editingJoinAddress =
        (state == GameState::Title) && coopUi.inCoopLobby && !inServerLobby && (selectedIndex_ == 0);

    if (event.type == SDL_EVENT_TEXT_INPUT) {
        if (editingJoinAddress && event.text.text != nullptr) {
            bool changed = false;
            for (const char* p = event.text.text; *p != '\0'; ++p) {
                if (handleJoinAddressChar(*p)) {
                    changed = true;
                }
            }
            if (changed) {
                action.joinAddress = joinAddressInputText_;
                action.playClickSound = true;
            }
        }
        return action;
    }

    if (event.type == SDL_EVENT_KEY_DOWN) {
        const SDL_Scancode sc = event.key.scancode;

        if (state == GameState::Title && !coopUi.inCoopLobby) {
            if (sc == SDL_SCANCODE_R && !event.key.repeat) {
                rollRandomSeed();
                action.seed = titleSeed_;
                action.playClickSound = true;
                return action;
            }
            if (handleSeedDigitInput(sc)) {
                action.seed = titleSeed_;
                action.playClickSound = true;
                return action;
            }
        } else if (state == GameState::Title && coopUi.inCoopLobby) {
            if (sc == SDL_SCANCODE_ESCAPE && !event.key.repeat) {
                action.type = inServerLobby ? UiActionType::ClientDisconnect : UiActionType::CloseCoopLobby;
                action.playClickSound = true;
                return action;
            }
            if (inServerLobby) {
                if (canEditServerConfig(coopUi)) {
                    if (sc == SDL_SCANCODE_R && !event.key.repeat) {
                        rollRandomCoopSeed();
                        action.type = UiActionType::LobbySetConfig;
                        action.difficulty = coopDifficulty_;
                        action.challengeMode = coopChallengeMode_;
                        action.seed = coopSeed_;
                        action.autoRandomSeed = coopAutoRandomSeed_;
                        action.playClickSound = true;
                        return action;
                    }
                    if (handleCoopSeedDigitInput(sc)) {
                        action.type = UiActionType::LobbySetConfig;
                        action.difficulty = coopDifficulty_;
                        action.challengeMode = coopChallengeMode_;
                        action.seed = coopSeed_;
                        action.autoRandomSeed = coopAutoRandomSeed_;
                        action.playClickSound = true;
                        return action;
                    }
                }
            } else if (editingJoinAddress) {
                // While SERVER IP:PORT text field is focused, allow Backspace & Return;
                // fall back to direct keydown text mapping only if SDL text input is inactive.
                if (sc == SDL_SCANCODE_BACKSPACE) {
                    if (!joinAddressInputText_.empty()) {
                        joinAddressInputText_.pop_back();
                        action.joinAddress = joinAddressInputText_;
                        action.playClickSound = true;
                    }
                    return action;
                }
                if ((sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) && !event.key.repeat) {
                    return activateMenuItem(session, coopUi, 0, settings);
                }
                if (sc == SDL_SCANCODE_UP) {
                    selectedIndex_ = (selectedIndex_ - 1 + itemCount) % itemCount;
                    action.playClickSound = true;
                    return action;
                }
                if (sc == SDL_SCANCODE_DOWN) {
                    selectedIndex_ = (selectedIndex_ + 1) % itemCount;
                    action.playClickSound = true;
                    return action;
                }
                if (!coopUi.textInputActive) {
                    if (handleJoinAddressKeyDown(event.key)) {
                        action.joinAddress = joinAddressInputText_;
                        action.playClickSound = true;
                    }
                }
                return action;
            }
        }

        if (sc == SDL_SCANCODE_UP || sc == SDL_SCANCODE_W) {
            selectedIndex_ = (selectedIndex_ - 1 + itemCount) % itemCount;
            action.playClickSound = true;
            return action;
        }
        if (sc == SDL_SCANCODE_DOWN || sc == SDL_SCANCODE_S) {
            selectedIndex_ = (selectedIndex_ + 1) % itemCount;
            action.playClickSound = true;
            return action;
        }
        if (sc == SDL_SCANCODE_LEFT || sc == SDL_SCANCODE_A) {
            return adjustMenuItem(session, coopUi, selectedIndex_, -1, settings);
        }
        if (sc == SDL_SCANCODE_RIGHT || sc == SDL_SCANCODE_D) {
            return adjustMenuItem(session, coopUi, selectedIndex_, +1, settings);
        }
        if ((sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER || sc == SDL_SCANCODE_SPACE) &&
            !event.key.repeat) {
            return activateMenuItem(session, coopUi, selectedIndex_, settings);
        }
        if (sc == SDL_SCANCODE_ESCAPE && !event.key.repeat) {
            if (state == GameState::Paused) {
                action.type = UiActionType::Resume;
                action.playClickSound = true;
                return action;
            }
            if (state == GameState::Dead || state == GameState::Escaped) {
                action.type = session.isCoop() ? UiActionType::DisconnectToTitle : UiActionType::ReturnToTitle;
                action.playClickSound = true;
                return action;
            }
        }
    } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
        const float mx = event.motion.x * mouseScaleX;
        const float my = event.motion.y * mouseScaleY;
        const auto widgets = computeWidgets(session, coopUi, viewportW, viewportH);
        for (const auto& w : widgets) {
            if (w.bounds.contains(mx, my)) {
                selectedIndex_ = w.index;
                break;
            }
        }
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
        const float mx = event.button.x * mouseScaleX;
        const float my = event.button.y * mouseScaleY;
        const auto widgets = computeWidgets(session, coopUi, viewportW, viewportH);
        for (const auto& w : widgets) {
            if (!w.bounds.contains(mx, my)) {
                continue;
            }
            selectedIndex_ = w.index;
            if (w.hasExtra && w.extraControl.contains(mx, my)) {
                if (coopUi.inCoopLobby && isConnectedServerLobby(coopUi)) {
                    if (canEditServerConfig(coopUi)) {
                        rollRandomCoopSeed();
                        action.type = UiActionType::LobbySetConfig;
                        action.difficulty = coopDifficulty_;
                        action.challengeMode = coopChallengeMode_;
                        action.seed = coopSeed_;
                        action.autoRandomSeed = coopAutoRandomSeed_;
                        action.playClickSound = true;
                    }
                } else {
                    rollRandomSeed();
                    action.seed = titleSeed_;
                    action.playClickSound = true;
                }
                return action;
            }
            if (w.hasLeftRight) {
                if (w.leftControl.contains(mx, my)) {
                    return adjustMenuItem(session, coopUi, w.index, -1, settings);
                }
                if (w.rightControl.contains(mx, my)) {
                    return adjustMenuItem(session, coopUi, w.index, +1, settings);
                }
            }
            return activateMenuItem(session, coopUi, w.index, settings);
        }
    }

    return action;
}

std::string UiOverlay::buildTitleLegend(const InputBindings& b) const {
    if (gamepadActive_) {
        const auto pad = [&](InputAction a) { return padDisplayName(b.padButton(a)); };
        return "L-STICK MOVE | R-STICK LOOK | " + pad(InputAction::Sprint) + " SPRINT | " +
               pad(InputAction::Crouch) + " CROUCH | " + pad(InputAction::Flashlight) + " LIGHT | " +
               pad(InputAction::Glowstick) + " GLOWSTICK | " + pad(InputAction::Interact) +
               " INTERACT | START PAUSE";
    }
    const auto key = [&](InputAction a) { return keyDisplayName(b.key(a)); };
    std::string move;
    for (const InputAction a : {InputAction::Forward, InputAction::Left, InputAction::Back, InputAction::Right}) {
        const std::string name = key(a);
        move += (name.size() > 1 && !move.empty() ? "/" : "") + name;
    }
    return move + " MOVE | " + key(InputAction::Sprint) + " SPRINT | " + key(InputAction::Crouch) +
           " CROUCH | " + key(InputAction::Flashlight) + " LIGHT | " + key(InputAction::Glowstick) +
           " GLOWSTICK | " + key(InputAction::Interact) + " INTERACT | ESC PAUSE | F3 DEBUG";
}

std::string UiOverlay::endScreenTimeText(float elapsedSec) const {
    std::string text = formatClock(elapsedSec);
    if (newRecord_) {
        text += " | NEW RECORD!";
    } else if (bestEscapeSec_ > 0.0f) {
        text += " | BEST " + formatClock(bestEscapeSec_);
    }
    return text;
}

void UiOverlay::drawPanel(float x, float y, float w, float h,
                          const glm::vec4& bg, const glm::vec4& border, float borderThickness) {
    batch_.drawRect(x, y, w, h, bg);
    batch_.drawRectOutline(x, y, w, h, borderThickness, border);
}

void UiOverlay::drawProgressBar(float x, float y, float w, float h,
                                float fraction,
                                const glm::vec4& fillColor,
                                const glm::vec4& bgColor,
                                const glm::vec4& borderColor) {
    const float f = clamp(fraction, 0.0f, 1.0f);
    batch_.drawRect(x, y, w, h, bgColor);
    const float pad = 2.0f;
    const float innerW = std::max(0.0f, w - pad * 2.0f);
    const float innerH = std::max(0.0f, h - pad * 2.0f);
    if (f > 0.001f && innerW > 0.0f) {
        batch_.drawRect(x + pad, y + pad, innerW * f, innerH, fillColor);
    }
    batch_.drawRectOutline(x, y, w, h, 1.5f, borderColor);
}

void UiOverlay::drawCamcorderCorners(int viewportW, int viewportH, float alpha) {
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);
    const float margin = 20.0f * s;
    const float arm = 28.0f * s;
    const float thick = std::max(2.0f, 2.0f * s);
    const glm::vec4 col(0.84f, 0.88f, 0.84f, alpha);

    // Top-left
    batch_.drawRect(margin, margin, arm, thick, col);
    batch_.drawRect(margin, margin, thick, arm, col);
    // Top-right
    batch_.drawRect(w - margin - arm, margin, arm, thick, col);
    batch_.drawRect(w - margin - thick, margin, thick, arm, col);
    // Bottom-left
    batch_.drawRect(margin, h - margin - thick, arm, thick, col);
    batch_.drawRect(margin, h - margin - arm, thick, arm, col);
    // Bottom-right
    batch_.drawRect(w - margin - arm, h - margin - thick, arm, thick, col);
    batch_.drawRect(w - margin - thick, h - margin - arm, thick, arm, col);
}

void UiOverlay::renderTitleScreen(const GameSession& session, int viewportW, int viewportH) {
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);

    // Bottom compact control legend bar
    const std::string& legend = titleLegend_;
    float legendScale = 1.25f * s;
    const float maxLegendW = w - 40.0f * s;
    const float rawLegendW = batch_.measureTextWidth(legend, legendScale);
    if (rawLegendW > maxLegendW && rawLegendW > 1.0f) {
        legendScale *= (maxLegendW / rawLegendW);
    }
    const float legendBarH = UiBatchRenderer::glyphHeight(legendScale) + 16.0f * s;
    const float legendBarY = h - legendBarH;

    // Subtle dark vignette bands so VCR text pops over live 3D corridor
    batch_.drawRect(0.0f, 0.0f, w, h, glm::vec4(0.01f, 0.02f, 0.025f, 0.30f));
    drawCamcorderCorners(viewportW, static_cast<int>(legendBarY), 0.42f);

    // Top-right VCR tape metadata
    const bool recBlink = std::fmod(uiClock_, 1.2f) < 0.65f;
    batch_.drawTextRight(w - 34.0f * s, 28.0f * s, 1.6f * s,
                         "CAM-04  VHS-SP  BKR-NULL", glm::vec4(0.76f, 0.80f, 0.76f, 0.78f));
    batch_.drawTextRight(w - 34.0f * s, 52.0f * s, 1.4f * s,
                         recBlink ? "● STANDBY // SIGNAL ACTIVE" : "  STANDBY // SIGNAL ACTIVE",
                         glm::vec4(0.86f, 0.28f, 0.24f, 0.80f));

    const float panelW = std::min(w - 48.0f * s, 620.0f * s);
    const float panelH = std::min(h - 92.0f * s, 466.0f * s);
    const float panelX = clamp(w * 0.08f, 24.0f * s, std::max(24.0f * s, (w - panelW) * 0.5f));
    const float panelY = clamp((h - panelH) * 0.44f, 24.0f * s, std::max(24.0f * s, h - panelH - 54.0f * s));

    drawPanel(panelX, panelY, panelW, panelH,
              glm::vec4(0.025f, 0.032f, 0.042f, 0.86f),
              glm::vec4(0.28f, 0.42f, 0.40f, 0.90f),
              2.0f * s);

    // Top accent bar on CRT panel
    batch_.drawRect(panelX, panelY, panelW, 5.0f * s, glm::vec4(0.84f, 0.20f, 0.18f, 0.92f));

    const float padX = 28.0f * s;
    const float titleScale = 3.8f * s;
    // Slight chromatic VHS double-shadow on title logo
    batch_.drawText(panelX + padX + 2.0f * s, panelY + 18.0f * s, titleScale,
                    "SECTOR NULL", glm::vec4(0.85f, 0.14f, 0.16f, 0.42f), false);
    batch_.drawText(panelX + padX - 1.5f * s, panelY + 18.0f * s, titleScale,
                    "SECTOR NULL", glm::vec4(0.16f, 0.82f, 0.88f, 0.36f), false);
    batch_.drawText(panelX + padX, panelY + 18.0f * s, titleScale,
                    "SECTOR NULL", kColWhite, true);

    batch_.drawText(panelX + padX, panelY + 68.0f * s, 1.50f * s,
                    "// UNDERGROUND AI RESEARCH FACILITY", kColCyan);

    batch_.drawRect(panelX + padX, panelY + 94.0f * s, panelW - padX * 2.0f, 2.0f * s,
                    glm::vec4(0.32f, 0.42f, 0.40f, 0.65f));

    const CoopUiState dummyUi{};
    const auto widgets = computeWidgets(session, dummyUi, viewportW, viewportH);
    const float labelScale = 1.55f * s;
    const float valScale = 1.55f * s;
    const float smallScale = 1.16f * s;

    for (const auto& mw : widgets) {
        const bool sel = (mw.index == selectedIndex_);
        const glm::vec4 bg = sel ? kRowSelectedBg : kRowBg;
        const glm::vec4 border = sel ? kRowSelectedBorder : glm::vec4(0.24f, 0.30f, 0.30f, 0.72f);

        if (mw.index == 3) {
            // Highlighted primary Singleplayer START RUN button
            const glm::vec4 startBg = sel
                ? glm::vec4(0.12f, 0.34f, 0.22f, 0.96f)
                : glm::vec4(0.08f, 0.20f, 0.14f, 0.88f);
            const glm::vec4 startBorder = sel ? kColGreen : glm::vec4(0.24f, 0.56f, 0.36f, 0.85f);
            drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                      startBg, startBorder, sel ? 2.5f * s : 1.5f * s);
            const float btnScale = 1.65f * s;
            const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(btnScale)) * 0.5f;
            const std::string text = sel ? "► START RUN (SINGLEPLAYER) ◄" : "START RUN (SINGLEPLAYER)";
            batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, textY, btnScale,
                                    text, sel ? kColGreen : kColWhite);
            continue;
        }

        if (mw.index == 4) {
            // CO-OP (SERVER) button
            const glm::vec4 coopBg = sel
                ? glm::vec4(0.10f, 0.26f, 0.34f, 0.96f)
                : glm::vec4(0.06f, 0.14f, 0.19f, 0.88f);
            const glm::vec4 coopBorder = sel ? kColCyan : glm::vec4(0.22f, 0.50f, 0.58f, 0.85f);
            drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                      coopBg, coopBorder, sel ? 2.4f * s : 1.5f * s);
            const float btnScale = 1.65f * s;
            const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(btnScale)) * 0.5f;
            const std::string text = sel ? "► CO-OP (SERVER) ◄" : "CO-OP (SERVER)";
            batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, textY, btnScale,
                                    text, sel ? kColCyan : glm::vec4(0.76f, 0.92f, 0.96f, 1.0f));
            continue;
        }

        if (mw.index == 5 || mw.index == 6) {
            drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                      bg, border, sel ? 2.0f * s : 1.5f * s);
            const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(labelScale)) * 0.5f;
            batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, textY, labelScale,
                                    mw.index == 5 ? "STATISTICS" : "CONTROLS",
                                    sel ? kColWhite : kColMuted);
            continue;
        }

        if (mw.index == 7) {
            // QUIT button
            const glm::vec4 quitBg = sel
                ? glm::vec4(0.30f, 0.10f, 0.10f, 0.92f)
                : kRowBg;
            const glm::vec4 quitBorder = sel ? kColRed : glm::vec4(0.28f, 0.24f, 0.24f, 0.72f);
            drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                      quitBg, quitBorder, sel ? 2.0f * s : 1.5f * s);
            const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(labelScale)) * 0.5f;
            batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, textY, labelScale,
                                    sel ? "► QUIT ◄" : "QUIT",
                                    sel ? glm::vec4(1.0f, 0.50f, 0.46f, 1.0f) : kColMuted);
            continue;
        }

        drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                  bg, border, sel ? 2.0f * s : 1.2f * s);
        const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(labelScale)) * 0.5f;

        if (mw.index == 0) {
            batch_.drawText(mw.bounds.x + 14.0f * s, textY, labelScale,
                            sel ? "► MAP" : "  MAP",
                            sel ? kColWhite : kColMuted);

            const float arrowMidY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(valScale)) * 0.5f;
            batch_.drawTextCentered(mw.leftControl.x + mw.leftControl.w * 0.5f, arrowMidY, valScale,
                                    "◄", sel ? kColCyan : kColMuted);
            batch_.drawTextCentered(mw.rightControl.x + mw.rightControl.w * 0.5f, arrowMidY, valScale,
                                    "►", sel ? kColCyan : kColMuted);
            const float valCenterX = 0.5f * (mw.leftControl.x + mw.leftControl.w + mw.rightControl.x);
            batch_.drawTextCentered(valCenterX, arrowMidY, valScale,
                                    difficultyMenuLabel(titleDifficulty_),
                                    sel ? kColAmber : kColWhite);

            const DifficultyConfig cfg = getDifficultyConfig(titleDifficulty_);
            const BalanceProfile prof = getBalanceProfile(titleChallengeMode_);
            const MonsterCountLimits mLim = getChallengeMonsterCounts(titleDifficulty_, false, titleChallengeMode_);
            const int totalBats = cfg.batterySpawns +
                                  static_cast<int>(std::lround(static_cast<float>(cfg.batterySpawns) * prof.bonusBatteryRatio));
            const std::string monsterStr = (mLim.initialCount == mLim.maxCount)
                ? std::to_string(mLim.initialCount)
                : (std::to_string(mLim.initialCount) + "–" + std::to_string(mLim.maxCount));
            const char* hunterWord = (mLim.maxCount == 1) ? " HUNTER | " : " HUNTERS | ";
            const std::string info =
                std::to_string(cfg.gridWidth) + "x" + std::to_string(cfg.gridHeight) +
                " GRID | " + monsterStr + hunterWord +
                std::to_string(cfg.startGlowsticks) + " GLOWSTICKS | " +
                std::to_string(totalBats) + " BATTERIES";
            float infoScale = smallScale;
            const float maxInfoW = mw.bounds.w - 20.0f * s;
            const float rawInfoW = batch_.measureTextWidth(info, infoScale);
            if (rawInfoW > maxInfoW && rawInfoW > 1.0f) {
                infoScale *= (maxInfoW / rawInfoW);
            }
            batch_.drawText(mw.bounds.x + 10.0f * s, mw.bounds.y + mw.bounds.h + 5.0f * s,
                            infoScale, info, kColDim);
        } else if (mw.index == 1) {
            batch_.drawText(mw.bounds.x + 14.0f * s, textY, labelScale,
                            sel ? "► MODE" : "  MODE",
                            sel ? kColWhite : kColMuted);

            const float arrowMidY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(valScale)) * 0.5f;
            batch_.drawTextCentered(mw.leftControl.x + mw.leftControl.w * 0.5f, arrowMidY, valScale,
                                    "◄", sel ? kColCyan : kColMuted);
            batch_.drawTextCentered(mw.rightControl.x + mw.rightControl.w * 0.5f, arrowMidY, valScale,
                                    "►", sel ? kColCyan : kColMuted);
            const float valCenterX = 0.5f * (mw.leftControl.x + mw.leftControl.w + mw.rightControl.x);
            batch_.drawTextCentered(valCenterX, arrowMidY, valScale,
                                    challengeModeName(titleChallengeMode_),
                                    challengeModeColor(titleChallengeMode_));

            const std::string summary = challengeModeSummary(titleChallengeMode_);
            float sumScale = smallScale;
            const float maxSumW = mw.bounds.w - 20.0f * s;
            const float rawSumW = batch_.measureTextWidth(summary, sumScale);
            if (rawSumW > maxSumW && rawSumW > 1.0f) {
                sumScale *= (maxSumW / rawSumW);
            }
            batch_.drawText(mw.bounds.x + 10.0f * s, mw.bounds.y + mw.bounds.h + 5.0f * s,
                            sumScale, summary, kColDim);
        } else if (mw.index == 2) {
            batch_.drawText(mw.bounds.x + 14.0f * s, textY, labelScale,
                            sel ? "► SEED" : "  SEED",
                            sel ? kColWhite : kColMuted);

            const bool cursorOn = sel && (std::fmod(uiClock_, 0.9f) < 0.5f);
            const std::string seedDisplay = seedInputText_ + (cursorOn ? "_" : "");
            const float seedBoxX = mw.bounds.x + 132.0f * s;
            const float seedBoxW = std::max(80.0f * s, mw.extraControl.x - seedBoxX - 10.0f * s);
            drawPanel(seedBoxX, mw.bounds.y + 5.0f * s, seedBoxW, mw.bounds.h - 10.0f * s,
                      glm::vec4(0.015f, 0.02f, 0.025f, 0.92f),
                      sel ? kColCyan : glm::vec4(0.28f, 0.34f, 0.36f, 0.80f),
                      1.2f * s);
            batch_.drawText(seedBoxX + 10.0f * s, textY, valScale, seedDisplay, kColWhite);

            drawPanel(mw.extraControl.x, mw.extraControl.y, mw.extraControl.w, mw.extraControl.h,
                      glm::vec4(0.11f, 0.16f, 0.20f, 0.92f),
                      sel ? kColAmber : glm::vec4(0.36f, 0.44f, 0.48f, 0.85f),
                      1.4f * s);
            const float btnTextScale = 1.30f * s;
            const float btnTextY = mw.extraControl.y +
                                   (mw.extraControl.h - UiBatchRenderer::glyphHeight(btnTextScale)) * 0.5f;
            batch_.drawTextCentered(mw.extraControl.x + mw.extraControl.w * 0.5f, btnTextY,
                                    btnTextScale, "RANDOM SEED [R]", kColAmber);
        }
    }

    // Bottom compact control legend bar
    batch_.drawRect(0.0f, legendBarY, w, legendBarH, glm::vec4(0.02f, 0.025f, 0.03f, 0.84f));
    batch_.drawRect(0.0f, legendBarY, w, 1.5f * s, glm::vec4(0.30f, 0.38f, 0.36f, 0.65f));
    batch_.drawTextCentered(w * 0.5f,
                            legendBarY + (legendBarH - UiBatchRenderer::glyphHeight(legendScale)) * 0.5f,
                            legendScale, legend, glm::vec4(0.78f, 0.84f, 0.80f, 0.94f));
}

void UiOverlay::renderCoopLobbyScreen(const GameSession& session,
                                      const CoopUiState& coopUi,
                                      int viewportW,
                                      int viewportH) {
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);

    const bool connectedLobby = isConnectedServerLobby(coopUi);
    const std::string legend = connectedLobby
        ? "ARROWS NAVIGATE | ENTER CONFIRM | [R] RANDOM SEED | ESC DISCONNECT | CO-OP: [V] RADIO | [Q] PING | [M] MIC"
        : "ARROWS NAVIGATE | ENTER CONNECT | 1-CLICK LAN SERVER | ESC BACK | CO-OP: [V] RADIO | [Q] PING | [M] MIC";
    float legendScale = 1.18f * s;
    const float maxLegendW = w - 40.0f * s;
    const float rawLegendW = batch_.measureTextWidth(legend, legendScale);
    if (rawLegendW > maxLegendW && rawLegendW > 1.0f) {
        legendScale *= (maxLegendW / rawLegendW);
    }
    const float legendBarH = UiBatchRenderer::glyphHeight(legendScale) + 14.0f * s;
    const float legendBarY = h - legendBarH;

    batch_.drawRect(0.0f, 0.0f, w, h, glm::vec4(0.01f, 0.018f, 0.025f, 0.48f));
    drawCamcorderCorners(viewportW, static_cast<int>(legendBarY), 0.44f);

    const float panelW = std::min(w - 44.0f * s, 740.0f * s);
    const float panelH = std::min(h - 92.0f * s, 560.0f * s);
    const float panelX = (w - panelW) * 0.5f;
    const float panelY = clamp((h - panelH) * 0.44f, 22.0f * s, std::max(22.0f * s, h - panelH - 52.0f * s));

    drawPanel(panelX, panelY, panelW, panelH,
              glm::vec4(0.022f, 0.032f, 0.044f, 0.92f),
              glm::vec4(0.24f, 0.56f, 0.62f, 0.92f),
              2.2f * s);
    batch_.drawRect(panelX, panelY, panelW, 5.0f * s, connectedLobby ? kColGreen : kColCyan);

    const float padX = 28.0f * s;
    const float rowW = panelW - padX * 2.0f;
    const float rowX = panelX + padX;

    const auto widgets = computeWidgets(session, coopUi, viewportW, viewportH);
    const float labelScale = 1.46f * s;
    const float smallScale = 1.16f * s;

    if (connectedLobby) {
        // === STATE B: Connected Dedicated Server Lobby (2-Slot) ===
        const std::string srvName = coopUi.lobbyState.serverName.empty()
            ? "SECTOR-NULL-SRV"
            : coopUi.lobbyState.serverName;
        const int rttInt = std::max(0, static_cast<int>(std::round(coopUi.rttMs)));
        const std::string pingStr = "PING: " + std::to_string(rttInt) + " ms";
        const std::string titleStr = "SERVER LOBBY // " + srvName;

        const float pingScale = 1.38f * s;
        const float pingW = batch_.measureTextWidth(pingStr, pingScale);
        float titleScale = 2.15f * s;
        const float maxTitleW = std::max(140.0f * s, rowW - pingW - 20.0f * s);
        const float rawTitleW = batch_.measureTextWidth(titleStr, titleScale);
        if (rawTitleW > maxTitleW && rawTitleW > 1.0f) {
            titleScale *= (maxTitleW / rawTitleW);
        }

        batch_.drawText(rowX, panelY + 18.0f * s, titleScale, titleStr, kColWhite);
        batch_.drawTextRight(rowX + rowW, panelY + 22.0f * s, pingScale, pingStr,
                             (rttInt > 140) ? kColAmber : kColGreen);

        const std::string slotLabel = "YOUR SLOT: PLAYER " + std::to_string(coopUi.assignedPlayerId + 1) +
                                      "  //  2-PLAYER CO-OP MEGA-MAZE";
        batch_.drawText(rowX, panelY + 52.0f * s, 1.24f * s, slotLabel, kColCyan);
        batch_.drawRect(rowX, panelY + 74.0f * s, rowW, 1.5f * s, glm::vec4(0.24f, 0.52f, 0.48f, 0.68f));

        // 2-Slot Player Status Card
        const float slotCardY = panelY + 80.0f * s;
        const float slotCardH = 86.0f * s;
        drawPanel(rowX, slotCardY, rowW, slotCardH,
                  glm::vec4(0.014f, 0.020f, 0.028f, 0.92f),
                  glm::vec4(0.24f, 0.42f, 0.46f, 0.80f),
                  1.4f * s);

        const float slotRowH = 33.0f * s;
        const float slotScale = 1.30f * s;
        for (int slot = 0; slot < 2; ++slot) {
            const NetLobbySlot& sl = coopUi.lobbyState.slots[slot];
            const bool isLocal = (coopUi.assignedPlayerId == slot);
            const float sy = slotCardY + 8.0f * s + static_cast<float>(slot) * (slotRowH + 4.0f * s);
            const float sx = rowX + 10.0f * s;
            const float sw = rowW - 20.0f * s;

            const glm::vec4 sBg = sl.occupied
                ? (sl.ready ? glm::vec4(0.06f, 0.18f, 0.12f, 0.85f) : glm::vec4(0.06f, 0.09f, 0.12f, 0.80f))
                : glm::vec4(0.03f, 0.04f, 0.05f, 0.65f);
            const glm::vec4 sBorder = sl.occupied
                ? (sl.ready ? kColGreen : (isLocal ? kColCyan : glm::vec4(0.32f, 0.42f, 0.44f, 0.78f)))
                : glm::vec4(0.20f, 0.24f, 0.26f, 0.60f);
            drawPanel(sx, sy, sw, slotRowH, sBg, sBorder, 1.2f * s);

            const float textY = sy + (slotRowH - UiBatchRenderer::glyphHeight(slotScale)) * 0.5f;
            const std::string prefix = "PLAYER " + std::to_string(slot + 1) + ": ";
            if (sl.occupied) {
                const std::string callsign = sl.callsign.empty()
                    ? ("OPERATIVE-" + std::to_string(slot + 1))
                    : sl.callsign;
                const std::string leftTxt =
                    std::string("● ") + prefix + callsign + (isLocal ? " (YOU)" : "");
                const glm::vec4 slotAccent = (slot == 0) ? kColHostGlow : kColClientGlow;
                batch_.drawText(sx + 10.0f * s, textY, slotScale, leftTxt,
                                isLocal ? kColWhite : glm::vec4(0.84f, 0.90f, 0.88f, 1.0f));
                batch_.drawText(sx + 10.0f * s, textY, slotScale, "●", slotAccent);

                const int slRtt = std::max(0, static_cast<int>(std::round(sl.rttMs)));
                const std::string rightTxt =
                    std::string(sl.ready ? "[READY]" : "[WAITING]") + " (" + std::to_string(slRtt) + "ms)";
                batch_.drawTextRight(sx + sw - 10.0f * s, textY, slotScale, rightTxt,
                                     sl.ready ? kColGreen : kColAmber);
            } else {
                const bool blink = std::fmod(uiClock_, 1.0f) < 0.55f;
                const std::string emptyTxt = (slot == 0)
                    ? (prefix + "OPEN")
                    : (std::string(blink ? "● " : "  ") + prefix + "WAITING FOR PARTNER...");
                batch_.drawText(sx + 10.0f * s, textY, slotScale, emptyTxt,
                                (slot == 1) ? kColAmber : kColDim);
            }
        }

        const bool canEdit = canEditServerConfig(coopUi);
        const bool bothOccupied = coopUi.lobbyState.slots[0].occupied && coopUi.lobbyState.slots[1].occupied;
        const bool localReady = (coopUi.assignedPlayerId == 0 || coopUi.assignedPlayerId == 1) &&
                                coopUi.lobbyState.slots[coopUi.assignedPlayerId].ready;

        for (const auto& mw : widgets) {
            const bool sel = (mw.index == selectedIndex_);
            const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(labelScale)) * 0.5f;

            if (mw.index == 0) {
                // MAP difficulty selector
                drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                          sel ? kRowSelectedBg : kRowBg,
                          sel ? kRowSelectedBorder : glm::vec4(0.24f, 0.30f, 0.30f, 0.72f),
                          sel ? 2.0f * s : 1.2f * s);
                batch_.drawText(mw.bounds.x + 12.0f * s, textY, labelScale,
                                sel ? "► MAP" : "  MAP", sel ? kColWhite : kColMuted);
                if (canEdit) {
                    batch_.drawTextCentered(mw.leftControl.x + mw.leftControl.w * 0.5f, textY, labelScale,
                                            "◄", sel ? kColCyan : kColMuted);
                    batch_.drawTextCentered(mw.rightControl.x + mw.rightControl.w * 0.5f, textY, labelScale,
                                            "►", sel ? kColCyan : kColMuted);
                }
                const float valCenterX = 0.5f * (mw.leftControl.x + mw.leftControl.w + mw.rightControl.x);
                batch_.drawTextCentered(valCenterX, textY, labelScale,
                                        coopDifficultyMenuLabel(coopDifficulty_),
                                        canEdit ? (sel ? kColAmber : kColWhite) : kColMuted);

                const DifficultyConfig cfg = getCoopDifficultyConfig(coopDifficulty_);
                const MonsterCountLimits mLim = getChallengeMonsterCounts(coopDifficulty_, true, coopChallengeMode_);
                const std::string monsterStr = (mLim.initialCount == mLim.maxCount)
                    ? std::to_string(mLim.initialCount)
                    : (std::to_string(mLim.initialCount) + "–" + std::to_string(mLim.maxCount));
                const std::string info =
                    std::to_string(cfg.gridWidth) + "x" + std::to_string(cfg.gridHeight) +
                    " MEGA-GRID | " + monsterStr + " HUNTERS (INCL. UNIT-09 MIMIC) | " +
                    std::to_string(cfg.supplyVaultCount) +
                    (cfg.supplyVaultCount == 1 ? " SUPPLY VAULT" : " SUPPLY VAULTS");
                float infoScale = smallScale;
                const float maxInfoW = mw.bounds.w - 16.0f * s;
                const float rawInfoW = batch_.measureTextWidth(info, infoScale);
                if (rawInfoW > maxInfoW && rawInfoW > 1.0f) {
                    infoScale *= (maxInfoW / rawInfoW);
                }
                batch_.drawText(mw.bounds.x + 8.0f * s, mw.bounds.y + mw.bounds.h + 5.0f * s,
                                infoScale, info, kColDim);
            } else if (mw.index == 1) {
                // MODE challenge mode selector
                drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                          sel ? kRowSelectedBg : kRowBg,
                          sel ? kRowSelectedBorder : glm::vec4(0.24f, 0.30f, 0.30f, 0.72f),
                          sel ? 2.0f * s : 1.2f * s);
                batch_.drawText(mw.bounds.x + 12.0f * s, textY, labelScale,
                                sel ? "► MODE" : "  MODE", sel ? kColWhite : kColMuted);
                if (canEdit) {
                    batch_.drawTextCentered(mw.leftControl.x + mw.leftControl.w * 0.5f, textY, labelScale,
                                            "◄", sel ? kColCyan : kColMuted);
                    batch_.drawTextCentered(mw.rightControl.x + mw.rightControl.w * 0.5f, textY, labelScale,
                                            "►", sel ? kColCyan : kColMuted);
                }
                const float valCenterX = 0.5f * (mw.leftControl.x + mw.leftControl.w + mw.rightControl.x);
                batch_.drawTextCentered(valCenterX, textY, labelScale,
                                        challengeModeName(coopChallengeMode_),
                                        challengeModeColor(coopChallengeMode_));

                const std::string summary = challengeModeSummary(coopChallengeMode_);
                float sumScale = smallScale;
                const float maxSumW = mw.bounds.w - 16.0f * s;
                const float rawSumW = batch_.measureTextWidth(summary, sumScale);
                if (rawSumW > maxSumW && rawSumW > 1.0f) {
                    sumScale *= (maxSumW / rawSumW);
                }
                batch_.drawText(mw.bounds.x + 8.0f * s, mw.bounds.y + mw.bounds.h + 5.0f * s,
                                sumScale, summary, kColDim);
            } else if (mw.index == 2) {
                // SEED row + [R] button
                drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                          sel ? kRowSelectedBg : kRowBg,
                          sel ? kRowSelectedBorder : glm::vec4(0.24f, 0.30f, 0.30f, 0.72f),
                          sel ? 2.0f * s : 1.2f * s);
                batch_.drawText(mw.bounds.x + 12.0f * s, textY, labelScale,
                                sel ? "► SEED" : "  SEED", sel ? kColWhite : kColMuted);

                const bool cursorOn = canEdit && sel && (std::fmod(uiClock_, 0.9f) < 0.5f);
                const bool isRandom = coopAutoRandomSeed_ || coopSeed_ == 0ULL || coopSeedInputText_ == "0";
                const std::string seedDisplay = isRandom
                    ? (std::string("0") + (cursorOn ? "_" : "") + " (RANDOM)")
                    : (coopSeedInputText_ + (cursorOn ? "_" : ""));
                const float boxX = mw.bounds.x + 132.0f * s;
                const float boxW = std::max(90.0f * s, mw.extraControl.x - boxX - 10.0f * s);
                drawPanel(boxX, mw.bounds.y + 5.0f * s, boxW, mw.bounds.h - 10.0f * s,
                          glm::vec4(0.015f, 0.02f, 0.025f, 0.92f),
                          (canEdit && sel) ? kColCyan : glm::vec4(0.28f, 0.34f, 0.36f, 0.80f), 1.2f * s);
                batch_.drawText(boxX + 10.0f * s, textY, labelScale, seedDisplay,
                                canEdit ? kColWhite : kColMuted);

                drawPanel(mw.extraControl.x, mw.extraControl.y, mw.extraControl.w, mw.extraControl.h,
                          canEdit ? glm::vec4(0.11f, 0.16f, 0.20f, 0.92f) : glm::vec4(0.05f, 0.06f, 0.07f, 0.70f),
                          canEdit ? (sel ? kColAmber : glm::vec4(0.36f, 0.44f, 0.48f, 0.85f))
                                  : glm::vec4(0.22f, 0.26f, 0.28f, 0.60f),
                          1.4f * s);
                const float btnScale = 1.24f * s;
                const float btnY = mw.extraControl.y +
                                   (mw.extraControl.h - UiBatchRenderer::glyphHeight(btnScale)) * 0.5f;
                batch_.drawTextCentered(mw.extraControl.x + mw.extraControl.w * 0.5f, btnY,
                                        btnScale, canEdit ? "RANDOM SEED [R]" : "PLAYER 1 ONLY",
                                        canEdit ? kColAmber : kColDim);
            } else if (mw.index == 3) {
                // READY / NOT READY button
                const glm::vec4 btnBg = localReady
                    ? (sel ? glm::vec4(0.12f, 0.36f, 0.22f, 0.96f) : glm::vec4(0.08f, 0.24f, 0.15f, 0.92f))
                    : (sel ? glm::vec4(0.10f, 0.26f, 0.34f, 0.96f) : glm::vec4(0.06f, 0.15f, 0.20f, 0.90f));
                const glm::vec4 btnBorder = localReady
                    ? kColGreen
                    : (sel ? kColCyan : glm::vec4(0.24f, 0.52f, 0.58f, 0.85f));
                drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                          btnBg, btnBorder, sel ? 2.4f * s : 1.5f * s);
                const float btnScale = 1.58f * s;
                const float ty = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(btnScale)) * 0.5f;
                const std::string txt = localReady
                    ? (sel ? "► NOT READY (STATUS: READY) ◄" : "NOT READY (STATUS: READY)")
                    : (sel ? "► READY ◄" : "READY");
                batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, ty, btnScale,
                                        txt, localReady ? kColGreen : (sel ? kColCyan : kColWhite));
            } else if (mw.index == 4) {
                // START RUN button (enabled when both slots occupied)
                const bool canDirectStart = bothOccupied && (coopUi.assignedPlayerId == 0);
                const glm::vec4 startBg = canDirectStart
                    ? (sel ? glm::vec4(0.12f, 0.38f, 0.24f, 0.96f) : glm::vec4(0.08f, 0.24f, 0.16f, 0.90f))
                    : (bothOccupied ? (sel ? glm::vec4(0.10f, 0.18f, 0.16f, 0.88f) : glm::vec4(0.06f, 0.10f, 0.10f, 0.80f))
                                    : glm::vec4(0.05f, 0.06f, 0.07f, 0.72f));
                const glm::vec4 startBorder = canDirectStart
                    ? (sel ? kColGreen : glm::vec4(0.24f, 0.62f, 0.38f, 0.88f))
                    : (bothOccupied ? glm::vec4(0.28f, 0.42f, 0.38f, 0.72f)
                                    : glm::vec4(0.22f, 0.26f, 0.26f, 0.60f));
                drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                          startBg, startBorder, (sel && bothOccupied) ? 2.4f * s : 1.4f * s);
                float btnScale = 1.58f * s;
                std::string txt;
                if (canDirectStart) {
                    txt = sel ? "► START RUN ◄" : "START RUN";
                } else if (bothOccupied) {
                    txt = "START RUN (BOTH READY = AUTO-START)";
                } else {
                    txt = "START RUN (WAITING FOR 2ND PLAYER...)";
                }
                const float maxBtnW = mw.bounds.w - 24.0f * s;
                const float rawBtnW = batch_.measureTextWidth(txt, btnScale);
                if (rawBtnW > maxBtnW && rawBtnW > 1.0f) {
                    btnScale *= (maxBtnW / rawBtnW);
                }
                const float ty = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(btnScale)) * 0.5f;
                batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, ty, btnScale,
                                        txt, canDirectStart ? (sel ? kColGreen : kColWhite)
                                                            : (bothOccupied ? kColMuted : kColDim));
            } else if (mw.index == 5) {
                // DISCONNECT button
                const glm::vec4 discBg = sel ? glm::vec4(0.30f, 0.10f, 0.10f, 0.94f) : kRowBg;
                const glm::vec4 discBorder = sel ? kColRed : glm::vec4(0.32f, 0.24f, 0.24f, 0.74f);
                drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                          discBg, discBorder, sel ? 2.0f * s : 1.2f * s);
                batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, textY, labelScale,
                                        sel ? "► DISCONNECT ◄" : "DISCONNECT",
                                        sel ? glm::vec4(1.0f, 0.52f, 0.48f, 1.0f) : kColMuted);
            }
        }

        // Bottom info line inside panel
        const std::string footer = !coopUi.statusText.empty()
            ? ("● " + coopUi.statusText)
            : "MATCH STARTS AUTOMATICALLY ONCE BOTH PLAYERS ARE READY";
        float footerScale = 1.12f * s;
        const float rawFootW = batch_.measureTextWidth(footer, footerScale);
        if (rawFootW > rowW && rawFootW > 1.0f) {
            footerScale *= (rowW / rawFootW);
        }
        batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + panelH - 28.0f * s,
                                footerScale, footer,
                                !coopUi.statusText.empty() ? kColAmber : kColDim);
    } else {
        // === STATE A: Dedicated Server Browser & Connect ===
        batch_.drawText(rowX, panelY + 18.0f * s, 2.25f * s, "CO-OP SERVER // CONNECT", kColWhite);
        batch_.drawTextRight(rowX + rowW, panelY + 24.0f * s, 1.32f * s,
                             "DEDICATED SERVER (UDP)", kColCyan);
        batch_.drawText(rowX, panelY + 52.0f * s, 1.20f * s,
                        "// 2 PLAYERS | MEGA-MAZE | 3D VOICE & RADIO | UNIT-09 MIMIC", kColMuted);
        batch_.drawRect(rowX, panelY + 74.0f * s, rowW, 1.5f * s, glm::vec4(0.26f, 0.46f, 0.50f, 0.65f));

        const bool isConnecting = (coopUi.connState == PeerConnectionState::Connecting);
        const bool isTimedOut = (coopUi.connState == PeerConnectionState::TimedOut);
        const int lanCount = static_cast<int>(std::min(coopUi.lanLobbies.size(), kMaxVisibleLanLobbies));

        // 0: SERVER IP:PORT Input
        if (!widgets.empty()) {
            const MenuWidget& mw = widgets[0];
            const bool sel = (selectedIndex_ == 0);
            const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(labelScale)) * 0.5f;
            drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                      sel ? kRowSelectedBg : kRowBg,
                      sel ? kColCyan : glm::vec4(0.24f, 0.30f, 0.30f, 0.72f),
                      sel ? 2.0f * s : 1.2f * s);
            batch_.drawText(mw.bounds.x + 12.0f * s, textY, labelScale,
                            sel ? "► SERVER IP:PORT" : "  SERVER IP:PORT", sel ? kColWhite : kColMuted);

            const bool cursorOn = sel && (std::fmod(uiClock_, 0.9f) < 0.5f);
            const float boxX = mw.bounds.x + 236.0f * s;
            const float boxW = std::max(140.0f * s, mw.bounds.w - 248.0f * s);
            drawPanel(boxX, mw.bounds.y + 5.0f * s, boxW, mw.bounds.h - 10.0f * s,
                      glm::vec4(0.015f, 0.02f, 0.025f, 0.94f),
                      sel ? kColCyan : glm::vec4(0.28f, 0.34f, 0.36f, 0.80f), 1.3f * s);
            batch_.drawText(boxX + 10.0f * s, textY, labelScale,
                            joinAddressInputText_ + (cursorOn ? "_" : ""), kColWhite);
        }

        // 1: CONNECT / CANCEL button + Status strip + LAN SERVERS box
        if (widgets.size() > 1) {
            const MenuWidget& mw = widgets[1];
            const bool sel = (selectedIndex_ == 1);
            const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(labelScale)) * 0.5f;

            const glm::vec4 btnBg = isConnecting
                ? (sel ? glm::vec4(0.32f, 0.12f, 0.12f, 0.95f) : glm::vec4(0.20f, 0.09f, 0.09f, 0.88f))
                : (sel ? glm::vec4(0.12f, 0.34f, 0.24f, 0.96f) : glm::vec4(0.08f, 0.20f, 0.15f, 0.88f));
            const glm::vec4 btnBorder = isConnecting
                ? (sel ? kColRed : glm::vec4(0.55f, 0.24f, 0.24f, 0.85f))
                : (sel ? kColGreen : glm::vec4(0.24f, 0.56f, 0.38f, 0.85f));
            drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                      btnBg, btnBorder, sel ? 2.2f * s : 1.4f * s);

            const std::string btnTxt = isConnecting
                ? (sel ? "► CANCEL ◄" : "CANCEL")
                : (sel ? "► CONNECT ◄" : "CONNECT");
            batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, textY, labelScale,
                                    btnTxt, isConnecting ? kColAmber : (sel ? kColGreen : kColWhite));

            // Status strip
            const float statusY = mw.bounds.y + mw.bounds.h + 10.0f * s;
            const float statusH = 46.0f * s;
            glm::vec4 stBorder = glm::vec4(0.30f, 0.38f, 0.40f, 0.78f);
            glm::vec4 stCol = kColMuted;
            std::string stLine1;
            std::string stLine2;

            if (isConnecting) {
                const bool blink = std::fmod(uiClock_, 0.8f) < 0.45f;
                stBorder = kColAmber;
                stCol = kColAmber;
                stLine1 = (blink ? "● " : "  ") + std::string("CONNECTING TO ") + joinAddressInputText_ + "...";
                stLine2 = "SENDING UDP HANDSHAKE TO DEDICATED SERVER...";
            } else if (isTimedOut) {
                stBorder = kColRed;
                stCol = kColRed;
                stLine1 = "● CONNECTION TIMED OUT – SERVER UNREACHABLE";
                stLine2 = "CHECK IP:PORT, SERVER STATUS OR UDP PORT 7777 / FIREWALL";
            } else if (coopUi.connState == PeerConnectionState::Connected && coopUi.lobbyState.inMatch) {
                stBorder = kColAmber;
                stCol = kColAmber;
                stLine1 = "● SERVER IS IN MATCH – WAITING FOR SYNC...";
                stLine2 = "PLEASE WAIT A MOMENT OR DISCONNECT";
            } else {
                if (!coopUi.statusText.empty()) {
                    stBorder = kColAmber;
                    stCol = kColAmber;
                    stLine1 = "● " + coopUi.statusText;
                } else {
                    stLine1 = "● READY – CLICK A LAN SERVER OR ENTER SERVER IP:PORT";
                }
                stLine2 = "EXAMPLES: 127.0.0.1:7777 (LOCAL) | 192.168.x.x:7777 (LAN) | VPS/VPN: IP:7777";
            }

            drawPanel(mw.bounds.x, statusY, mw.bounds.w, statusH,
                      glm::vec4(0.018f, 0.024f, 0.030f, 0.92f), stBorder, 1.4f * s);
            const float maxStW = mw.bounds.w - 24.0f * s;
            float st1Scale = 1.26f * s;
            const float w1 = batch_.measureTextWidth(stLine1, st1Scale);
            if (w1 > maxStW && w1 > 1.0f) st1Scale *= (maxStW / w1);
            batch_.drawText(mw.bounds.x + 12.0f * s, statusY + 7.0f * s, st1Scale, stLine1, stCol);

            float st2Scale = 1.05f * s;
            const float w2 = batch_.measureTextWidth(stLine2, st2Scale);
            if (w2 > maxStW && w2 > 1.0f) st2Scale *= (maxStW / w2);
            batch_.drawText(mw.bounds.x + 12.0f * s, statusY + 27.0f * s, st2Scale, stLine2, kColDim);

            // LAN SERVERS list header + frame
            const float listHeaderY = statusY + statusH + 10.0f * s;
            batch_.drawText(mw.bounds.x, listHeaderY, 1.22f * s,
                            "LAN SERVERS (AUTO-DISCOVERY // 1-CLICK CONNECT // UDP 7778):", kColCyan);
            const float listBoxY = listHeaderY + 18.0f * s;
            const float listBoxH = std::max(72.0f * s, (panelY + panelH - 78.0f * s) - listBoxY);
            drawPanel(mw.bounds.x, listBoxY, mw.bounds.w, listBoxH,
                      glm::vec4(0.014f, 0.020f, 0.026f, 0.90f),
                      glm::vec4(0.24f, 0.36f, 0.40f, 0.78f), 1.3f * s);

            if (lanCount == 0) {
                const float emptyY = listBoxY + (listBoxH - UiBatchRenderer::glyphHeight(smallScale)) * 0.5f;
                batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, emptyY, smallScale,
                                        "SCANNING FOR LAN SERVERS... (NO DEDICATED SERVER FOUND ON NETWORK)",
                                        kColDim);
            }
        }

        // Render LAN SERVERS entries & BACK button
        for (std::size_t wi = 2; wi < widgets.size(); ++wi) {
            const MenuWidget& mw = widgets[wi];
            const bool sel = (mw.index == selectedIndex_);

            if (mw.index < 2 + lanCount) {
                const LanLobbyEntry& entry = coopUi.lanLobbies[static_cast<std::size_t>(mw.index - 2)];
                const uint8_t maxP = (entry.maxPlayers == 0u) ? 2u : entry.maxPlayers;
                const bool busyMatch = entry.inMatch;
                const bool full = (entry.playerCount >= maxP);

                drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                          sel ? glm::vec4(0.12f, 0.28f, 0.30f, 0.96f) : glm::vec4(0.05f, 0.08f, 0.10f, 0.86f),
                          sel ? kColCyan
                              : (busyMatch ? glm::vec4(0.56f, 0.28f, 0.18f, 0.80f)
                                           : glm::vec4(0.24f, 0.38f, 0.42f, 0.76f)),
                          sel ? 1.8f * s : 1.0f * s);

                const std::string nameStr = entry.hostName.empty() ? "SECTOR-NULL-SRV" : entry.hostName;
                const std::string leftInfo =
                    (sel ? "► " : "● ") + nameStr + "  |  " + entry.hostIp + ":" +
                    std::to_string(entry.gamePort) + "  |  " +
                    std::to_string(entry.playerCount) + "/" + std::to_string(maxP) + "  |  " +
                    coopDifficultyShortLabel(entry.difficulty) + " | " +
                    challengeModeName(clampChallengeMode(entry.challengeMode));

                const std::string badge = busyMatch ? "[IN MATCH]" : (full ? "[FULL]" : "[LOBBY]");
                const glm::vec4 badgeCol = busyMatch ? kColRed : (full ? kColAmber : kColGreen);
                const float badgeScale = 1.18f * s;
                const float badgeW = batch_.measureTextWidth(badge, badgeScale);

                float lineScale = 1.22f * s;
                const float maxLW = std::max(120.0f * s, mw.bounds.w - badgeW - 30.0f * s);
                const float rawLW = batch_.measureTextWidth(leftInfo, lineScale);
                if (rawLW > maxLW && rawLW > 1.0f) {
                    lineScale *= (maxLW / rawLW);
                }
                const float ty = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(lineScale)) * 0.5f;
                const float bty = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(badgeScale)) * 0.5f;
                batch_.drawText(mw.bounds.x + 10.0f * s, ty, lineScale, leftInfo,
                                sel ? kColWhite : (busyMatch ? kColMuted : kColCyan));
                batch_.drawTextRight(mw.bounds.x + mw.bounds.w - 10.0f * s, bty, badgeScale, badge, badgeCol);
            } else {
                // BACK TO MAIN MENU
                const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(labelScale)) * 0.5f;
                drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                          sel ? kRowSelectedBg : kRowBg,
                          sel ? kColAmber : glm::vec4(0.26f, 0.30f, 0.30f, 0.72f),
                          sel ? 2.0f * s : 1.2f * s);
                batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, textY, labelScale,
                                        sel ? "► BACK TO MAIN MENU ◄" : "BACK TO MAIN MENU",
                                        sel ? kColWhite : kColMuted);
            }
        }

        // Subtle footer hint: how to launch the standalone dedicated server
        const std::string srvHint = "START SERVER: ./sector-null-server --port 7777";
        float hintScale = 1.12f * s;
        const float rawHintW = batch_.measureTextWidth(srvHint, hintScale);
        if (rawHintW > rowW && rawHintW > 1.0f) {
            hintScale *= (rowW / rawHintW);
        }
        batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + panelH - 24.0f * s,
                                hintScale, srvHint, kColDim);
    }

    // Bottom bar
    batch_.drawRect(0.0f, legendBarY, w, legendBarH, glm::vec4(0.02f, 0.025f, 0.03f, 0.86f));
    batch_.drawRect(0.0f, legendBarY, w, 1.5f * s, glm::vec4(0.26f, 0.44f, 0.48f, 0.70f));
    batch_.drawTextCentered(w * 0.5f,
                            legendBarY + (legendBarH - UiBatchRenderer::glyphHeight(legendScale)) * 0.5f,
                            legendScale, legend, glm::vec4(0.78f, 0.86f, 0.88f, 0.94f));
}

void UiOverlay::renderPlayingHud(const GameSession& session,
                                 const CoopUiState& coopUi,
                                 int viewportW,
                                 int viewportH) {
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);
    const Player& player = session.localPlayer();
    const bool isCoop = session.isCoop();

    // Downed crimson edge border vignette (before camcorder corners)
    const float maxDownedDur = std::max(1.0f, session.balanceProfile().downedDuration);
    if (isCoop && player.isDowned()) {
        const float urgency = 1.0f - clamp(player.downedTimer() / maxDownedDur, 0.0f, 1.0f);
        const float pulse = 0.55f + 0.45f * std::sin(uiClock_ * (4.0f + 4.0f * urgency));
        const float edgeAlpha = clamp(0.28f + 0.24f * pulse, 0.20f, 0.58f);
        const float edgeThick = 24.0f * s;
        const glm::vec4 crimson(0.68f, 0.03f, 0.03f, edgeAlpha);
        batch_.drawRect(0.0f, 0.0f, w, edgeThick, crimson);
        batch_.drawRect(0.0f, h - edgeThick, w, edgeThick, crimson);
        batch_.drawRect(0.0f, edgeThick, edgeThick, h - edgeThick * 2.0f, crimson);
        batch_.drawRect(w - edgeThick, edgeThick, edgeThick, h - edgeThick * 2.0f, crimson);
    }

    // Flashbang white-out
    if (const float glare = session.flashGlare(); glare > 0.0f) {
        batch_.drawRect(0.0f, 0.0f, w, h, glm::vec4(1.0f, 1.0f, 0.98f, glare * 0.96f));
    }

    drawCamcorderCorners(viewportW, viewportH, 0.46f);

    const float padX = 36.0f * s;
    const float padY = 30.0f * s;

    // --- TOP-LEFT: Blinking ● REC MM:SS + Sector (+ Co-op Partner & Voice Strip) ---
    {
        const bool recOn = std::fmod(uiClock_, 1.0f) < 0.55f;
        const float recScale = 2.0f * s;
        if (recOn) {
            batch_.drawText(padX, padY, recScale, "●", kColRed);
        }
        batch_.drawText(padX + UiBatchRenderer::glyphWidth(recScale) * 1.4f, padY, recScale,
                        "REC  " + formatClock(session.elapsedTime()), kColWhite);

        const SectorId sec = session.currentSector();
        const glm::vec3 accent = sectorAccentColor(sec);
        const glm::vec4 secCol(accent.r, accent.g, accent.b, 1.0f);
        const float secY = padY + UiBatchRenderer::lineHeight(recScale) + 4.0f * s;
        const float secScale = 1.65f * s;
        batch_.drawText(padX, secY, secScale,
                        std::string("■ ") + sectorName(sec) + "  // " + sectorLabel(sec), secCol);

        float curLeftY = secY + UiBatchRenderer::lineHeight(secScale) + 4.0f * s;

        if (player.inLocker()) {
            batch_.drawText(padX, curLeftY, 1.35f * s, "[HIDDEN IN LOCKER]", kColAmber);
            curLeftY += UiBatchRenderer::lineHeight(1.35f * s) + 3.0f * s;
        } else if (player.isCrouching()) {
            batch_.drawText(padX, curLeftY, 1.35f * s, "[CROUCHING]", glm::vec4(0.54f, 0.86f, 0.90f, 0.90f));
            curLeftY += UiBatchRenderer::lineHeight(1.35f * s) + 3.0f * s;
        }

        // Co-op Partner Status Pill & Voice/Radio Strip (NO minimap, NO partner distance!)
        if (isCoop) {
            const Player& partner = session.remotePlayer();
            const float pillScale = 1.28f * s;
            std::string partnerTxt;
            glm::vec4 pillBg(0.03f, 0.06f, 0.06f, 0.80f);
            glm::vec4 pillBorder = kColGreen;
            glm::vec4 pillTxtCol = kColGreen;

            if (partner.isAlive()) {
                partnerTxt = "● PARTNER: ACTIVE";
                pillBorder = glm::vec4(0.24f, 0.76f, 0.50f, 0.88f);
                pillTxtCol = kColGreen;
            } else if (partner.isDowned()) {
                const int secLeft = std::max(0, static_cast<int>(std::ceil(partner.downedTimer())));
                const bool pulse = std::fmod(uiClock_, 0.6f) < 0.34f;
                partnerTxt = "! PARTNER DOWN! " + std::to_string(secLeft) + "s";
                pillBg = pulse ? glm::vec4(0.32f, 0.04f, 0.04f, 0.92f)
                               : glm::vec4(0.16f, 0.03f, 0.03f, 0.86f);
                pillBorder = kColRed;
                pillTxtCol = pulse ? kColWhite : kColRed;
            } else {
                partnerTxt = "■ PARTNER DEAD";
                pillBg = glm::vec4(0.05f, 0.05f, 0.06f, 0.78f);
                pillBorder = kColDim;
                pillTxtCol = kColMuted;
            }

            const float pillW = batch_.measureTextWidth(partnerTxt, pillScale) + 18.0f * s;
            const float pillH = UiBatchRenderer::glyphHeight(pillScale) + 10.0f * s;
            drawPanel(padX, curLeftY, pillW, pillH, pillBg, pillBorder, 1.3f * s);
            batch_.drawText(padX + 9.0f * s, curLeftY + 5.0f * s, pillScale, partnerTxt, pillTxtCol);
            curLeftY += pillH + 6.0f * s;

            // Voice / Radio strip
            const float vScale = 1.18f * s;
            const float vH = UiBatchRenderer::glyphHeight(vScale) + 8.0f * s;
            std::string micTxt;
            glm::vec4 micCol = kColMuted;
            if (!coopUi.micAvailable) {
                micTxt = "MIC: N/A";
                micCol = kColDim;
            } else if (coopUi.micMuted) {
                micTxt = "MIC: MUTED [M]";
                micCol = kColRed;
            } else {
                micTxt = "MIC: ACTIVE [M]";
                micCol = coopUi.localTransmitting ? kColGreen : kColWhite;
            }

            float stripX = padX;
            const float micTextW = batch_.measureTextWidth(micTxt, vScale);
            const float meterW = coopUi.micAvailable ? (54.0f * s) : 0.0f;
            const float micBoxW = micTextW + 14.0f * s + (coopUi.micAvailable ? (meterW + 8.0f * s) : 0.0f);
            drawPanel(stripX, curLeftY, micBoxW, vH,
                      glm::vec4(0.02f, 0.03f, 0.04f, 0.76f),
                      coopUi.micMuted ? glm::vec4(0.65f, 0.22f, 0.20f, 0.80f)
                                      : glm::vec4(0.30f, 0.44f, 0.46f, 0.78f),
                      1.1f * s);
            batch_.drawText(stripX + 7.0f * s, curLeftY + 4.0f * s, vScale, micTxt, micCol);

            if (coopUi.micAvailable) {
                const float mx = stripX + micTextW + 13.0f * s;
                const float my = curLeftY + (vH - 8.0f * s) * 0.5f;
                const float normLevel = coopUi.micMuted ? 0.0f : clamp(coopUi.micLevel * 5.0f, 0.0f, 1.0f);
                const glm::vec4 barFill = (normLevel > 0.65f)
                    ? kColAmber
                    : (coopUi.localTransmitting ? kColGreen : kColCyan);
                drawProgressBar(mx, my, meterW, 8.0f * s, normLevel, barFill,
                                glm::vec4(0.05f, 0.07f, 0.08f, 0.88f),
                                glm::vec4(0.32f, 0.42f, 0.44f, 0.75f));
            }
            stripX += micBoxW + 6.0f * s;

            if (coopUi.localWalkieActive) {
                const std::string wTxt = "(( RADIO [V] ))";
                const float ww = batch_.measureTextWidth(wTxt, vScale) + 14.0f * s;
                drawPanel(stripX, curLeftY, ww, vH,
                          glm::vec4(0.28f, 0.18f, 0.03f, 0.90f), kColAmber, 1.3f * s);
                batch_.drawText(stripX + 7.0f * s, curLeftY + 4.0f * s, vScale, wTxt, kColAmber);
                stripX += ww + 6.0f * s;
            }

            if (coopUi.partnerWalkieActive || coopUi.partnerTalking) {
                const std::string pVoiceTxt = coopUi.partnerWalkieActive
                    ? "◄ PARTNER RADIO"
                    : "◄ PARTNER SPEAKING";
                const glm::vec4 pCol = coopUi.partnerWalkieActive ? kColAmber : kColCyan;
                const float pw = batch_.measureTextWidth(pVoiceTxt, vScale) + 14.0f * s;
                drawPanel(stripX, curLeftY, pw, vH,
                          glm::vec4(0.04f, 0.12f, 0.16f, 0.88f), pCol, 1.2f * s);
                batch_.drawText(stripX + 7.0f * s, curLeftY + 4.0f * s, vScale, pVoiceTxt, pCol);
            }
        }
    }

    // --- TOP-CENTER: Spectator Banner (when DeadSpectator) ---
    if (isCoop && player.isDeadSpectator()) {
        const float spScale = 1.48f * s;
        const std::string spMsg = "SPECTATOR CAMERA // WATCHING PARTNER (YOU ARE DEAD)";
        const float tw = batch_.measureTextWidth(spMsg, spScale);
        const float th = UiBatchRenderer::glyphHeight(spScale);
        const float bx = (w - (tw + 30.0f * s)) * 0.5f;
        const float by = 24.0f * s;
        drawPanel(bx, by, tw + 30.0f * s, th + 14.0f * s,
                  glm::vec4(0.05f, 0.06f, 0.08f, 0.86f), kColCyan, 1.5f * s);
        batch_.drawTextCentered(w * 0.5f, by + 7.0f * s, spScale, spMsg, kColWhite);
    }

    // --- TOP-RIGHT: Energy Cores or Pulsing Green EXIT UNLOCKED! ---
    {
        const float rightX = w - padX;
        if (session.isExitUnlocked()) {
            const float pulse = 0.65f + 0.35f * std::sin(uiClock_ * 6.5f);
            const glm::vec4 greenPulse(0.22f, 0.96f * pulse + 0.04f, 0.44f, 1.0f);
            const float mainScale = 2.0f * s;
            batch_.drawTextRight(rightX, padY, mainScale, "EXIT UNLOCKED!", greenPulse);
            batch_.drawTextRight(rightX, padY + UiBatchRenderer::lineHeight(mainScale) + 4.0f * s,
                                 1.45f * s, "► REACH THE AIRLOCK",
                                 glm::vec4(0.68f, 0.98f, 0.76f, 0.90f));
        } else {
            const float mainScale = 2.0f * s;
            const std::string coreText = "CORES " + std::to_string(session.coresCollected()) +
                                         " / " + std::to_string(session.coresRequired());
            batch_.drawTextRight(rightX, padY, mainScale, coreText, kColWhite);

            const int req = std::max(1, session.coresRequired());
            const int got = session.coresCollected();
            const float pipSize = 11.0f * s;
            const float pipGap = 6.0f * s;
            const float totalW = static_cast<float>(req) * pipSize + static_cast<float>(req - 1) * pipGap;
            const float pipY = padY + UiBatchRenderer::lineHeight(mainScale) + 6.0f * s;
            float px = rightX - totalW;
            for (int i = 0; i < req; ++i) {
                const bool filled = (i < got);
                batch_.drawRect(px, pipY, pipSize, pipSize,
                                filled ? kColCyan : glm::vec4(0.14f, 0.18f, 0.20f, 0.75f));
                batch_.drawRectOutline(px, pipY, pipSize, pipSize, 1.2f * s,
                                       filled ? kColWhite : glm::vec4(0.40f, 0.50f, 0.52f, 0.80f));
                px += pipSize + pipGap;
            }
        }
    }

    // --- UPPER-CENTER: Status Banner with fade ---
    const bool hasStatusBanner = (session.statusBannerTimer() > 0.0f && !session.statusBanner().empty());
    float nextBannerY = isCoop ? (168.0f * s) : (92.0f * s);
    if (hasStatusBanner) {
        const float fade = clamp(session.statusBannerTimer() / 0.85f, 0.0f, 1.0f);
        const std::string& msg = session.statusBanner();

        glm::vec4 accent = kColCyan;
        if (msg.find("UNLOCKED") != std::string::npos ||
            msg.find("ESCAPE SUCCESSFUL") != std::string::npos ||
            msg.find("REVIVED") != std::string::npos ||
            msg.find("OPENED") != std::string::npos ||
            msg.find("STABILIZED") != std::string::npos ||
            msg.find("RECONNECTED") != std::string::npos) {
            accent = kColGreen;
        } else if (msg.find("WARNING") != std::string::npos ||
                   msg.find("SPOTTED") != std::string::npos ||
                   msg.find("LOCKED") != std::string::npos ||
                   msg.find("INJURED") != std::string::npos ||
                   msg.find("CRITICAL") != std::string::npos ||
                   msg.find("DOWN") != std::string::npos ||
                   msg.find("BLED OUT") != std::string::npos ||
                   msg.find("CONNECTION LOST") != std::string::npos) {
            accent = kColRed;
        } else if (msg.find("BATTERY") != std::string::npos ||
                   msg.find("GLOWSTICK") != std::string::npos ||
                   msg.find("DECOY") != std::string::npos ||
                   msg.find("FLASHBANG") != std::string::npos) {
            accent = kColAmber;
        }

        float bScale = 1.65f * s;
        const float maxW = w - 120.0f * s;
        const float measured = batch_.measureTextWidth(msg, bScale);
        if (measured > maxW && measured > 1.0f) {
            bScale *= (maxW / measured);
        }
        const float textW = batch_.measureTextWidth(msg, bScale);
        const float textH = UiBatchRenderer::glyphHeight(bScale);
        const float boxW = textW + 36.0f * s;
        const float boxH = textH + 18.0f * s;
        const float boxX = (w - boxW) * 0.5f;
        const float boxY = nextBannerY;

        batch_.drawRect(boxX, boxY, boxW, boxH, glm::vec4(0.02f, 0.03f, 0.04f, 0.78f * fade));
        batch_.drawRect(boxX, boxY, 4.0f * s, boxH, glm::vec4(accent.r, accent.g, accent.b, 0.95f * fade));
        batch_.drawRect(boxX + boxW - 4.0f * s, boxY, 4.0f * s, boxH,
                        glm::vec4(accent.r, accent.g, accent.b, 0.95f * fade));
        batch_.drawRectOutline(boxX, boxY, boxW, boxH, 1.2f * s,
                               glm::vec4(accent.r, accent.g, accent.b, 0.55f * fade));
        batch_.drawTextCentered(w * 0.5f, boxY + (boxH - textH) * 0.5f, bScale, msg,
                                glm::vec4(0.95f, 0.96f, 0.94f, fade));
        nextBannerY = boxY + boxH + 10.0f * s;
    }

    // --- CO-OP RADIO-PING ALERT BANNER (~4.5s) ---
    // Subtle distortion flicker if fake (Mimic), NEVER explicitly labeling it "FAKE" so paranoia stays real!
    if (isCoop && session.lastRadioPingAge() < 4.5f) {
        const float age = session.lastRadioPingAge();
        float fade = clamp((4.5f - age) / 1.0f, 0.0f, 1.0f);
        const bool isFake = session.lastRadioPingWasFake();

        float glitchJitterX = 0.0f;
        if (isFake) {
            const float wave = std::sin(uiClock_ * 43.0f) * std::cos(uiClock_ * 19.0f);
            if (std::abs(wave) > 0.62f) {
                glitchJitterX = wave * 3.2f * s;
                fade *= 0.72f;
            }
        }

        const std::string pingMsg =
            std::string("(( RADIO PING: ") + sectorLabel(session.lastRadioPingSector()) + " ))";
        const float pScale = 1.55f * s;
        const float tw = batch_.measureTextWidth(pingMsg, pScale);
        const float th = UiBatchRenderer::glyphHeight(pScale);
        const float boxW = tw + 34.0f * s;
        const float boxH = th + 14.0f * s;
        const float boxX = (w - boxW) * 0.5f + glitchJitterX;
        const float boxY = hasStatusBanner ? nextBannerY : (92.0f * s);

        const glm::vec4 pingBorder = isFake
            ? glm::vec4(0.92f, 0.76f, 0.28f, 0.85f * fade)
            : glm::vec4(0.28f, 0.90f, 0.94f, 0.88f * fade);
        batch_.drawRect(boxX, boxY, boxW, boxH, glm::vec4(0.02f, 0.035f, 0.045f, 0.80f * fade));
        batch_.drawRectOutline(boxX, boxY, boxW, boxH, 1.4f * s, pingBorder);

        if (isFake && std::abs(glitchJitterX) > 0.5f) {
            batch_.drawTextCentered(w * 0.5f + glitchJitterX + 2.0f * s,
                                    boxY + (boxH - th) * 0.5f, pScale, pingMsg,
                                    glm::vec4(0.92f, 0.22f, 0.24f, 0.35f * fade), false);
        }
        batch_.drawTextCentered(w * 0.5f + glitchJitterX,
                                boxY + (boxH - th) * 0.5f, pScale, pingMsg,
                                glm::vec4(0.92f, 0.96f, 0.94f, fade));
    }

    // --- CENTER: Crosshair, Interact Prompt, and Co-op Progress Bars ---
    const float cx = w * 0.5f;
    const float cy = h * 0.5f;
    const bool hasPrompt = !session.interactPrompt().empty();

    if (isCoop && player.isDowned()) {
        // Downed central warning overlay
        const int secLeft = std::max(0, static_cast<int>(std::ceil(player.downedTimer())));
        const bool pulse = std::fmod(uiClock_, 0.7f) < 0.40f;
        const std::string line1 = "CRITICAL – BLEEDING OUT IN " + std::to_string(secLeft) + "s";
        const std::string line2 = "PRESS [V] RADIO / [Q] PING FOR HELP";

        const float s1 = 1.75f * s;
        const float s2 = 1.32f * s;
        const float downBarH = 10.0f * s;
        const float bw = std::max(batch_.measureTextWidth(line1, s1), batch_.measureTextWidth(line2, s2)) + 36.0f * s;
        const float bh = UiBatchRenderer::lineHeight(s1) + UiBatchRenderer::lineHeight(s2) + downBarH + 28.0f * s;
        const float bx = cx - bw * 0.5f;
        const float by = cy + 36.0f * s;

        drawPanel(bx, by, bw, bh,
                  glm::vec4(0.14f, 0.02f, 0.02f, 0.86f),
                  pulse ? kColRed : glm::vec4(0.65f, 0.14f, 0.14f, 0.85f),
                  2.0f * s);
        batch_.drawTextCentered(cx, by + 9.0f * s, s1, line1, pulse ? kColWhite : kColRed);
        batch_.drawTextCentered(cx, by + 12.0f * s + UiBatchRenderer::lineHeight(s1), s2, line2, kColAmber);
        const float downFrac = clamp(player.downedTimer() / maxDownedDur, 0.0f, 1.0f);
        const float downBarW = bw - 36.0f * s;
        const float downBarY = by + bh - downBarH - 9.0f * s;
        drawProgressBar(cx - downBarW * 0.5f, downBarY, downBarW, downBarH, downFrac,
                        kColRed, glm::vec4(0.05f, 0.01f, 0.01f, 0.88f),
                        glm::vec4(0.65f, 0.20f, 0.20f, 0.85f));

        if (session.revivePromptProgress() > 0.005f) {
            const float barW = 260.0f * s;
            const float barH = 16.0f * s;
            const float barY = by + bh + 28.0f * s;
            const int pct = static_cast<int>(std::round(session.revivePromptProgress() * 100.0f));
            batch_.drawTextCentered(cx, barY - UiBatchRenderer::lineHeight(1.30f * s),
                                    1.30f * s, "REVIVING... " + std::to_string(pct) + "%", kColGreen);
            drawProgressBar(cx - barW * 0.5f, barY, barW, barH, session.revivePromptProgress(),
                            kColGreen, glm::vec4(0.03f, 0.06f, 0.04f, 0.86f), kColWhite);
        }
    } else if (!player.inLocker() && !player.isDeadSpectator()) {
        const float dotSize = hasPrompt ? (4.0f * s) : (3.0f * s);
        const glm::vec4 dotCol = hasPrompt
            ? glm::vec4(0.96f, 0.98f, 0.92f, 0.90f)
            : glm::vec4(0.86f, 0.90f, 0.86f, 0.42f);
        batch_.drawRect(cx - dotSize * 0.5f, cy - dotSize * 0.5f, dotSize, dotSize, dotCol);

        float nextCenterY = cy + 28.0f * s;
        if (hasPrompt) {
            const float pScale = 1.65f * s;
            const std::string& prompt = session.interactPrompt();
            const float tw = batch_.measureTextWidth(prompt, pScale);
            const float th = UiBatchRenderer::glyphHeight(pScale);
            const float px = cx - (tw + 24.0f * s) * 0.5f;
            const float py = nextCenterY;
            batch_.drawRect(px, py, tw + 24.0f * s, th + 14.0f * s,
                            glm::vec4(0.02f, 0.03f, 0.04f, 0.72f));
            batch_.drawRectOutline(px, py, tw + 24.0f * s, th + 14.0f * s, 1.2f * s,
                                   glm::vec4(0.46f, 0.58f, 0.54f, 0.70f));
            batch_.drawTextCentered(cx, py + 7.0f * s, pScale, prompt, kColWhite);
            nextCenterY = py + th + 24.0f * s;
        }

        // Co-op Hold Progress Bars below crosshair / prompt
        if (isCoop) {
            if (session.revivePromptProgress() > 0.005f) {
                const float barW = 240.0f * s;
                const float barH = 14.0f * s;
                const int pct = static_cast<int>(std::round(session.revivePromptProgress() * 100.0f));
                batch_.drawTextCentered(cx, nextCenterY, 1.32f * s,
                                        "REVIVING... " + std::to_string(pct) + "%", kColGreen);
                drawProgressBar(cx - barW * 0.5f,
                                nextCenterY + UiBatchRenderer::lineHeight(1.32f * s) + 2.0f * s,
                                barW, barH, session.revivePromptProgress(),
                                kColGreen, glm::vec4(0.03f, 0.05f, 0.04f, 0.82f), kColWhite);
            } else if (session.consolePromptProgress() > 0.005f) {
                bool isSoloOverride = false;
                for (const auto& dc : session.interactables().dualConsoles()) {
                    if (!dc.unlocked && dc.soloOverrideActive) {
                        isSoloOverride = true;
                        break;
                    }
                }
                const float barW = 240.0f * s;
                const float barH = 14.0f * s;
                const int pct = static_cast<int>(std::round(session.consolePromptProgress() * 100.0f));
                const std::string lbl = isSoloOverride
                    ? ("EMERGENCY OVERRIDE... " + std::to_string(pct) + "%")
                    : "DUAL CONSOLE SYNCING...";
                const glm::vec4 col = isSoloOverride ? kColAmber : kColCyan;
                batch_.drawTextCentered(cx, nextCenterY, 1.32f * s, lbl, col);
                drawProgressBar(cx - barW * 0.5f,
                                nextCenterY + UiBatchRenderer::lineHeight(1.32f * s) + 2.0f * s,
                                barW, barH, session.consolePromptProgress(),
                                col, glm::vec4(0.03f, 0.04f, 0.05f, 0.82f), col);
            }
        }
    } else if (player.inLocker()) {
        const float hintScale = 1.60f * s;
        const std::string hint = "[E] EXIT LOCKER";
        const float tw = batch_.measureTextWidth(hint, hintScale);
        const float th = UiBatchRenderer::glyphHeight(hintScale);
        const float bx = cx - (tw + 24.0f * s) * 0.5f;
        const float by = h - 68.0f * s;
        batch_.drawRect(bx, by, tw + 24.0f * s, th + 12.0f * s,
                        glm::vec4(0.02f, 0.025f, 0.03f, 0.68f));
        batch_.drawTextCentered(cx, by + 6.0f * s, hintScale, hint,
                                glm::vec4(0.86f, 0.88f, 0.84f, 0.85f));
    }

    // --- BOTTOM-LEFT: Battery bar, Glowsticks count, Contextual Stamina bar ---
    if (!player.isDeadSpectator()) {
        const float labelScale = 1.45f * s;
        const float barW = 190.0f * s;
        const float barH = 14.0f * s;
        const float baseX = padX;
        float curY = h - 42.0f * s;

        // 1) Glowsticks line (color-coded for Host green vs Client amber in Co-op!)
        {
            const int gs = player.glowsticks();
            const glm::vec4 activePipCol = isCoop
                ? ((session.localPlayerIndex() == 0) ? kColHostGlow : kColClientGlow)
                : kColLime;
            const glm::vec4 pipCol = (gs > 0) ? activePipCol : kColDim;
            const std::string gsText = "■ GLOWSTICKS x" + std::to_string(gs);
            batch_.drawText(baseX, curY, labelScale, gsText,
                            (gs > 0) ? kColWhite : kColDim);
            batch_.drawText(baseX, curY, labelScale, "■", pipCol);
            const std::string gadgetText = "DECOY x" + std::to_string(player.decoys()) +
                                           " [X]  FLASH x" + std::to_string(player.flashbangs()) + " [T]";
            batch_.drawText(baseX + batch_.measureTextWidth(gsText, labelScale) + 22.0f * s, curY,
                            labelScale, gadgetText,
                            (player.decoys() + player.flashbangs() > 0) ? kColAmber : kColDim);
            curY -= (UiBatchRenderer::lineHeight(labelScale) + 26.0f * s);
        }

        // 2) Battery bar
        {
            const float bat = clamp(player.battery(), 0.0f, 100.0f);
            const bool empty = (bat <= 0.01f);
            const bool emergencyOn = empty && player.emergencyLightActive();
            const bool low = (!empty && bat < 20.0f);
            const bool flashRed = low && (std::fmod(uiClock_, 0.55f) < 0.28f);

            std::string batLabel = "BATTERY ";
            if (emergencyOn) {
                batLabel += "EMERGENCY";
            } else if (empty) {
                batLabel += "EMPTY";
            } else {
                batLabel += std::to_string(static_cast<int>(std::round(bat))) + "%";
                if (!player.flashlightOn()) {
                    batLabel += " [OFF]";
                }
            }

            glm::vec4 textCol = kColWhite;
            glm::vec4 fillCol = player.flashlightOn()
                ? glm::vec4(0.92f, 0.82f, 0.42f, 0.95f)
                : glm::vec4(0.55f, 0.58f, 0.52f, 0.78f);

            if (emergencyOn) {
                textCol = kColAmber;
                fillCol = kColAmber;
            } else if (empty) {
                textCol = kColRed;
                fillCol = kColRed;
            } else if (low) {
                textCol = flashRed ? kColRed : kColAmber;
                fillCol = flashRed ? kColRed : glm::vec4(0.90f, 0.36f, 0.16f, 0.95f);
            }

            batch_.drawText(baseX, curY, labelScale, batLabel, textCol);
            const float barY = curY + UiBatchRenderer::lineHeight(labelScale) + 2.0f * s;
            drawProgressBar(baseX, barY, barW, barH, bat / 100.0f, fillCol,
                            glm::vec4(0.05f, 0.06f, 0.07f, 0.78f),
                            emergencyOn ? kColAmber : ((empty || flashRed) ? kColRed : glm::vec4(0.45f, 0.50f, 0.48f, 0.82f)));
            curY -= (UiBatchRenderer::lineHeight(labelScale) + 26.0f * s);
        }

        // 3) Contextual Stamina bar
        if (player.stamina() < 99.0f || player.isExhausted()) {
            const float stam = clamp(player.stamina(), 0.0f, 100.0f);
            const bool exhausted = player.isExhausted();
            const bool flashRed = exhausted && (std::fmod(uiClock_, 0.45f) < 0.24f);

            const std::string stamLabel = exhausted ? "STAMINA [EXHAUSTED]" : "STAMINA";
            const glm::vec4 textCol = exhausted ? (flashRed ? kColRed : kColAmber) : kColCyan;
            const glm::vec4 fillCol = exhausted
                ? (flashRed ? kColRed : glm::vec4(0.86f, 0.28f, 0.20f, 0.95f))
                : glm::vec4(0.32f, 0.86f, 0.82f, 0.92f);

            batch_.drawText(baseX, curY, labelScale, stamLabel, textCol);
            const float barY = curY + UiBatchRenderer::lineHeight(labelScale) + 2.0f * s;
            drawProgressBar(baseX, barY, barW, barH * 0.85f, stam / 100.0f, fillCol,
                            glm::vec4(0.05f, 0.06f, 0.07f, 0.78f),
                            flashRed ? kColRed : glm::vec4(0.38f, 0.52f, 0.52f, 0.82f));
            curY -= (UiBatchRenderer::lineHeight(labelScale) + 22.0f * s);
        }

        // 4) Singleplayer health/condition indicator on Easy / Normal (completely omitted on Nightmare)
        if (!isCoop && player.maxHealth() > 1) {
            const int maxHp = player.maxHealth();
            const int hp = clamp(player.health(), 0, maxHp);
            std::string pips = "[";
            for (int i = 0; i < maxHp; ++i) {
                pips.push_back(i < hp ? '#' : '.');
            }
            pips.push_back(']');

            std::string hpLabel;
            glm::vec4 hpCol = kColGreen;
            if (hp >= maxHp) {
                hpLabel = "HEALTH: " + pips;
                hpCol = kColGreen;
            } else if (hp <= 1) {
                const bool pulseCrit = std::fmod(uiClock_, 0.65f) < 0.35f;
                hpLabel = "CRITICAL: " + pips;
                hpCol = pulseCrit ? kColRed : kColAmber;
            } else {
                hpLabel = "INJURED: " + pips;
                hpCol = kColAmber;
            }
            if (player.hitGraceTimer() > 0.05f) {
                hpLabel += " [ESCAPE]";
            }
            batch_.drawText(baseX, curY, labelScale, hpLabel, hpCol);
        }
    }

    // --- BOTTOM-RIGHT: Compact Co-op Voice/Radio Controls Hint ---
    if (isCoop) {
        const float hintScale = 1.20f * s;
        const std::string coopHint = "[V] RADIO | [Q] PING | [M] MIC";
        batch_.drawTextRight(w - padX, h - 38.0f * s, hintScale, coopHint,
                             glm::vec4(0.74f, 0.82f, 0.80f, 0.80f));
    }

    // --- LOCAL CO-OP JUMPSCARE SIGNAL-LOSS FLASH ---
    if (isCoop && session.isLocalCoopJumpscareActive()) {
        const bool blink = std::fmod(uiClock_, 0.14f) < 0.08f;
        if (blink) {
            batch_.drawTextCentered(cx, 66.0f * s, 2.0f * s, "● ERR // ATTACK!", kColRed);
        }
    }

    // --- LOWER-CENTER: Subtle Non-Blocking VHS Lore Micro-Clue Overlay (SP & Co-op) ---
    if (session.state() == GameState::Playing && session.hasLoreOverlay()) {
        renderLoreClueOverlay(session, viewportW, viewportH);
    }
}

void UiOverlay::renderRunIntroOverlay(const GameSession& session, int viewportW, int viewportH) {
    const float duration = std::max(0.1f, session.introDuration());
    const float elapsed = clamp(session.introElapsed(), 0.0f, duration);
    const float outFade = 1.0f - smoothstep(3.9f, duration, elapsed);
    if (outFade <= 0.005f) {
        return;
    }

    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);
    const bool isCoop = session.isCoop();

    // 1. Dark CRT curtain: eases smoothly 0.94 -> 0.58 by 2.4s, then dissolves 0.58 -> 0.0 over 3.9s - 5.2s
    float curtainBase = 0.58f;
    if (elapsed < 0.9f) {
        curtainBase = lerp(0.94f, 0.86f, smoothstep(0.0f, 0.9f, elapsed));
    } else if (elapsed < 2.4f) {
        curtainBase = lerp(0.86f, 0.58f, smoothstep(0.9f, 2.4f, elapsed));
    }
    const float curtainAlpha = clamp(curtainBase * outFade, 0.0f, 1.0f);
    batch_.drawRect(0.0f, 0.0f, w, h, glm::vec4(0.008f, 0.011f, 0.015f, curtainAlpha));

    // 2. Subtle animated horizontal VHS tracking bar & boot lock-in flicker
    const float trackBandH = 22.0f * s;
    const float trackY = std::fmod(elapsed * h * 0.34f + h * 0.18f, h + trackBandH * 2.0f) - trackBandH;
    batch_.drawRect(0.0f, trackY, w, trackBandH, glm::vec4(0.48f, 0.82f, 0.86f, 0.055f * outFade));
    batch_.drawRect(0.0f, trackY + trackBandH * 0.46f, w, 2.0f * s,
                    glm::vec4(0.76f, 0.96f, 0.96f, 0.13f * outFade));

    if (elapsed < 0.95f) {
        const float bootFrac = 1.0f - smoothstep(0.0f, 0.95f, elapsed);
        const float glitchY = std::fmod(elapsed * 913.7f, 1.0f) * h;
        batch_.drawRect(0.0f, glitchY, w, 3.0f * s, glm::vec4(0.88f, 0.94f, 0.92f, 0.16f * bootFrac));
    }

    // 3. Cinematic top & bottom letterbox bars that smoothly retract at the end
    const float barFade = 1.0f - smoothstep(3.8f, duration, elapsed);
    const float barMaxH = clamp(h * 0.092f, 42.0f * s, 76.0f * s);
    const float barH = barMaxH * barFade;
    const glm::vec4 accentBase = isCoop ? kColAmber : kColCyan;
    if (barH > 0.5f) {
        const glm::vec4 barCol(0.005f, 0.007f, 0.010f, 0.96f * barFade);
        const glm::vec4 edgeCol(accentBase.r, accentBase.g, accentBase.b, 0.28f * barFade);
        batch_.drawRect(0.0f, 0.0f, w, barH, barCol);
        batch_.drawRect(0.0f, barH - 1.5f * s, w, 1.5f * s, edgeCol);
        batch_.drawRect(0.0f, h - barH, w, barH, barCol);
        batch_.drawRect(0.0f, h - barH, w, 1.5f * s, edgeCol);
    }

    // Subtle inset camcorder corner brackets inside the open letterbox frame
    {
        const float marginX = 24.0f * s;
        const float marginY = barH + 16.0f * s;
        const float arm = 24.0f * s;
        const float thick = std::max(2.0f, 2.0f * s);
        const glm::vec4 cornerCol(0.82f, 0.88f, 0.86f, 0.36f * outFade);
        if (marginY * 2.0f + arm * 2.0f < h) {
            batch_.drawRect(marginX, marginY, arm, thick, cornerCol);
            batch_.drawRect(marginX, marginY, thick, arm, cornerCol);
            batch_.drawRect(w - marginX - arm, marginY, arm, thick, cornerCol);
            batch_.drawRect(w - marginX - thick, marginY, thick, arm, cornerCol);
            batch_.drawRect(marginX, h - marginY - thick, arm, thick, cornerCol);
            batch_.drawRect(marginX, h - marginY - arm, thick, arm, cornerCol);
            batch_.drawRect(w - marginX - arm, h - marginY - thick, arm, thick, cornerCol);
            batch_.drawRect(w - marginX - thick, h - marginY - arm, thick, arm, cornerCol);
        }
    }

    // 4. Centered VCR telemetry frame with blinking ● REC header and staggered 3-line reveal
    const float panelAlpha = smoothstep(0.08f, 0.42f, elapsed) * outFade;
    if (panelAlpha > 0.01f) {
        const RunIntroData& intro = session.introData();

        struct IntroLineSpec {
            const std::string* text;
            float startSec;
            float baseScale;
            glm::vec4 color;
        };
        std::vector<IntroLineSpec> lines;
        lines.reserve(3);
        if (!intro.line1.empty()) {
            lines.push_back({&intro.line1, 0.35f, 1.62f * s, kColWhite});
        }
        if (!intro.line2.empty()) {
            lines.push_back({&intro.line2, 1.35f, 1.54f * s, glm::vec4(0.84f, 0.93f, 0.92f, 1.0f)});
        }
        if (!intro.line3.empty()) {
            lines.push_back({&intro.line3, 2.45f, 1.54f * s, kColAmber});
        }

        const float panelW = std::min(w - 56.0f * s, 720.0f * s);
        const float padX = 28.0f * s;
        const float padY = 18.0f * s;
        const float headerScale = 1.34f * s;
        const float headerH = UiBatchRenderer::glyphHeight(headerScale);
        const float dividerGap = 12.0f * s;
        const float lineStep = 34.0f * s;
        const float panelH = padY + headerH + dividerGap + 12.0f * s +
                             static_cast<float>(std::max<std::size_t>(1u, lines.size())) * lineStep +
                             padY + 6.0f * s;
        const float panelX = (w - panelW) * 0.5f;
        const float panelY = clamp((h - panelH) * 0.48f,
                                   barH + 12.0f * s,
                                   std::max(barH + 12.0f * s, h - barH - panelH - 12.0f * s));

        drawPanel(panelX, panelY, panelW, panelH,
                  glm::vec4(0.012f, 0.018f, 0.026f, 0.84f * panelAlpha),
                  glm::vec4(accentBase.r, accentBase.g, accentBase.b, 0.68f * panelAlpha),
                  1.6f * s);
        batch_.drawRect(panelX, panelY, panelW, 3.0f * s,
                        glm::vec4(accentBase.r, accentBase.g, accentBase.b, 0.92f * panelAlpha));
        batch_.drawRect(panelX, panelY, 3.5f * s, panelH,
                        glm::vec4(accentBase.r, accentBase.g, accentBase.b, 0.86f * panelAlpha));

        // Header row: blinking ● REC + intro.header + subtle right tag
        const float headerY = panelY + padY;
        const float contentX = panelX + padX;
        const float contentW = std::max(140.0f * s, panelW - padX * 2.0f);

        const bool recOn = std::fmod(uiClock_, 0.95f) < 0.55f;
        const std::string recPrefix = "● REC  ";
        const float recPrefixW = batch_.measureTextWidth(recPrefix, headerScale);
        if (recOn) {
            batch_.drawText(contentX, headerY, headerScale, "●",
                            glm::vec4(kColRed.r, kColRed.g, kColRed.b, panelAlpha));
        }
        batch_.drawText(contentX + UiBatchRenderer::glyphWidth(headerScale) * 1.4f, headerY,
                        headerScale, "REC",
                        glm::vec4(kColWhite.r, kColWhite.g, kColWhite.b, 0.92f * panelAlpha));

        const std::string rightTag = isCoop ? "CO-OP LINK" : "VHS-SP";
        const float tagScale = 1.16f * s;
        const float tagW = batch_.measureTextWidth(rightTag, tagScale);
        const bool showRightTag = (contentW - recPrefixW - tagW > 220.0f * s);
        const float headerMaxW = std::max(
            80.0f * s, contentW - recPrefixW - (showRightTag ? (tagW + 18.0f * s) : 0.0f));

        const std::string headerTxt = intro.header.empty()
            ? std::string("CAM-04 // BKR-NULL")
            : intro.header;
        drawFittedText(contentX + recPrefixW, headerY, headerScale, headerMaxW, headerTxt,
                       glm::vec4(accentBase.r, accentBase.g, accentBase.b, 0.96f * panelAlpha));

        if (showRightTag) {
            const float tagY = headerY + (headerH - UiBatchRenderer::glyphHeight(tagScale)) * 0.5f;
            const glm::vec4 tagCol = isCoop ? kColCyan : kColAmber;
            batch_.drawTextRight(panelX + panelW - padX, tagY, tagScale, rightTag,
                                 glm::vec4(tagCol.r, tagCol.g, tagCol.b, 0.78f * panelAlpha));
        }

        const float divY = headerY + headerH + dividerGap * 0.75f;
        batch_.drawRect(contentX, divY, contentW, 1.2f * s,
                        glm::vec4(accentBase.r, accentBase.g, accentBase.b, 0.36f * panelAlpha));

        // Staggered story lines with UTF-8 safe typewriter + smooth fade-in
        float curY = divY + 14.0f * s;
        const float gutterW = 16.0f * s;
        const float maxLineW = std::max(120.0f * s, contentW - gutterW);

        for (const auto& spec : lines) {
            if (elapsed >= spec.startSec) {
                const float lineAge = elapsed - spec.startSec;
                const float lineAlpha = smoothstep(0.0f, 0.28f, lineAge) * panelAlpha;
                const float typeFrac = clamp(lineAge / 0.36f, 0.0f, 1.0f);

                // Measure full string once so scale never jumps mid-typewriter
                float lineScale = spec.baseScale;
                const float fullW = batch_.measureTextWidth(*spec.text, lineScale);
                if (fullW > maxLineW && fullW > 1.0f) {
                    lineScale *= (maxLineW / fullW);
                }

                std::string visible = utf8Prefix(*spec.text, typeFrac);
                if (typeFrac < 1.0f && std::fmod(uiClock_, 0.24f) < 0.14f) {
                    visible += "_";
                }

                const float glyphH = UiBatchRenderer::glyphHeight(lineScale);
                const float yOffset = (lineStep - glyphH) * 0.28f;
                batch_.drawText(contentX, curY + yOffset, lineScale * 0.85f, "►",
                                glm::vec4(accentBase.r, accentBase.g, accentBase.b, 0.75f * lineAlpha));
                batch_.drawText(contentX + gutterW, curY + yOffset, lineScale, visible,
                                glm::vec4(spec.color.r, spec.color.g, spec.color.b, lineAlpha));
            }
            curY += lineStep;
        }

        // Subtle tape-lock progress hairline along bottom inner edge of telemetry frame
        const float progFrac = clamp(elapsed / duration, 0.0f, 1.0f);
        batch_.drawRect(panelX + 2.0f * s, panelY + panelH - 3.5f * s,
                        (panelW - 4.0f * s) * progFrac, 2.0f * s,
                        glm::vec4(accentBase.r, accentBase.g, accentBase.b, 0.50f * panelAlpha));
    }

    // 5. Bottom-right skip prompt once unlocked (adapts via UiBatchRenderer text filter / gamepad state)
    if (session.canSkipIntro()) {
        const float skipAlpha =
            smoothstep(RUN_INTRO_SKIP_UNLOCK_SEC, RUN_INTRO_SKIP_UNLOCK_SEC + 0.35f, elapsed) * outFade;
        if (skipAlpha > 0.01f) {
            const std::string skipHint = gamepadActive_
                ? "[E] SKIP"
                : "[SPACE] / [E] SKIP";
            float hintScale = 1.24f * s;
            const float maxHintW = w * 0.48f;
            const float rawHintW = batch_.measureTextWidth(skipHint, hintScale);
            if (rawHintW > maxHintW && rawHintW > 1.0f) {
                hintScale *= (maxHintW / rawHintW);
            }
            const float hintH = UiBatchRenderer::glyphHeight(hintScale);
            const float hintY = h - std::max(barH * 0.5f, 26.0f * s) - hintH * 0.5f;
            batch_.drawTextRight(w - 28.0f * s, hintY, hintScale, skipHint,
                                 glm::vec4(0.84f, 0.90f, 0.88f, 0.86f * skipAlpha));
        }
    }
}

void UiOverlay::renderLoreClueOverlay(const GameSession& session, int viewportW, int viewportH) {
    const float duration = std::max(0.1f, session.loreOverlayDuration());
    const float remaining = clamp(session.loreOverlayTimer(), 0.0f, duration);
    const float elapsed = std::max(0.0f, duration - remaining);

    const float fadeIn = smoothstep(0.0f, 0.35f, elapsed);
    const float fadeOut = smoothstep(0.0f, 0.85f, remaining);
    const float alpha = clamp(fadeIn * fadeOut, 0.0f, 1.0f);
    if (alpha <= 0.01f) {
        return;
    }

    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);

    const LorePropType propType = session.loreOverlayPropType();
    const std::string header = lorePropHeaderLabel(propType);
    const std::string& line1 = session.loreOverlayLine1();
    const std::string& line2 = session.loreOverlayLine2();
    const bool hasLine2 = !line2.empty();

    const glm::vec4 accent = lorePropAccentColor(propType);
    const glm::vec4 textCol = lorePropTextColor(propType);

    // Keep comfortably inside lower-center (clear of bottom-left battery bar and bottom-right hints)
    const float maxBoxW = clamp(w - 460.0f * s, std::min(w - 48.0f * s, 320.0f * s), 600.0f * s);
    const float padX = 16.0f * s;
    const float padY = 9.0f * s;
    const float maxTextW = std::max(160.0f * s, maxBoxW - padX * 2.0f - 4.0f * s);

    const float headerScale = 1.04f * s;
    float line1Scale = 1.32f * s;
    float line2Scale = 1.22f * s;

    const float rawW1 = batch_.measureTextWidth(line1, line1Scale);
    if (rawW1 > maxTextW && rawW1 > 1.0f) {
        line1Scale *= (maxTextW / rawW1);
    }
    if (hasLine2) {
        const float rawW2 = batch_.measureTextWidth(line2, line2Scale);
        if (rawW2 > maxTextW && rawW2 > 1.0f) {
            line2Scale *= (maxTextW / rawW2);
        }
    }

    const float contentW = std::max(
        batch_.measureTextWidth(header, headerScale),
        std::max(batch_.measureTextWidth(line1, line1Scale),
                 hasLine2 ? batch_.measureTextWidth(line2, line2Scale) : 0.0f));
    const float boxW = std::min(maxBoxW, contentW + padX * 2.0f + 6.0f * s);

    const float headerH = UiBatchRenderer::glyphHeight(headerScale);
    const float line1H = UiBatchRenderer::glyphHeight(line1Scale);
    const float line2H = hasLine2 ? UiBatchRenderer::glyphHeight(line2Scale) : 0.0f;
    const float gap1 = 5.0f * s;
    const float gap2 = hasLine2 ? (5.0f * s) : 0.0f;
    const float boxH = padY * 2.0f + headerH + gap1 + line1H + gap2 + line2H;

    const float boxX = (w - boxW) * 0.5f;
    // Comfortably ABOVE bottom HUD / locker hint and BELOW crosshair + interact prompt / revive bar
    const float minTopY = h * 0.5f + 112.0f * s;
    const float preferredTopY = h - 78.0f * s - boxH;
    const float boxY = std::max(minTopY, preferredTopY);

    batch_.drawRect(boxX, boxY, boxW, boxH, glm::vec4(0.015f, 0.020f, 0.026f, 0.76f * alpha));
    batch_.drawRect(boxX, boxY, 3.0f * s, boxH, glm::vec4(accent.r, accent.g, accent.b, 0.85f * alpha));
    batch_.drawRectOutline(boxX, boxY, boxW, boxH, 1.1f * s,
                           glm::vec4(accent.r, accent.g, accent.b, 0.42f * alpha));

    const float tx = boxX + padX + 3.0f * s;
    float ty = boxY + padY;
    batch_.drawText(tx, ty, headerScale, header,
                    glm::vec4(accent.r, accent.g, accent.b, 0.78f * alpha));
    ty += headerH + gap1;
    batch_.drawText(tx, ty, line1Scale, line1,
                    glm::vec4(textCol.r, textCol.g, textCol.b, 0.96f * alpha));
    if (hasLine2) {
        ty += line1H + gap2;
        batch_.drawText(tx, ty, line2Scale, line2,
                        glm::vec4(textCol.r, textCol.g, textCol.b, 0.84f * alpha));
    }
}

void UiOverlay::renderJumpscareOverlay(const GameSession& session, int viewportW, int viewportH) {
    const float s = computeUiScale(viewportW, viewportH);
    const float p = session.jumpscareProgress();
    const bool blink = std::fmod(uiClock_, 0.14f) < 0.08f;
    if (blink) {
        batch_.drawText(34.0f * s, 28.0f * s, 2.0f * s, "● ERR // SIGNAL LOST", kColRed);
    }
    if (p > 0.72f) {
        const float fadeToBlack = clamp((p - 0.72f) / 0.28f, 0.0f, 1.0f);
        batch_.drawRect(0.0f, 0.0f, static_cast<float>(viewportW), static_cast<float>(viewportH),
                        glm::vec4(0.02f, 0.0f, 0.0f, fadeToBlack * 0.85f));
    }
}

void UiOverlay::renderPauseMenu(const GameSession& session,
                                const GameSettings& settings,
                                const CoopUiState& coopUi,
                                int viewportW,
                                int viewportH) {
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);
    const bool isCoop = session.isCoop();

    batch_.drawRect(0.0f, 0.0f, w, h, glm::vec4(0.01f, 0.015f, 0.02f, isCoop ? 0.56f : 0.64f));
    drawCamcorderCorners(viewportW, viewportH, 0.35f);

    const float panelW = std::min(w - 48.0f * s, isCoop ? 640.0f * s : 600.0f * s);
    const float panelH = std::min(h - (isCoop ? 44.0f : 60.0f) * s, isCoop ? 548.0f * s : 552.0f * s);
    const float panelX = (w - panelW) * 0.5f;
    const float panelY = (h - panelH) * 0.5f;

    drawPanel(panelX, panelY, panelW, panelH, kPanelBg, isCoop ? kColAmber : kPanelBorder, 2.0f * s);
    batch_.drawRect(panelX, panelY, panelW, 4.0f * s, isCoop ? kColRed : kColAmber);

    if (!isCoop) {
        batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + 20.0f * s, 2.4f * s,
                                "PAUSE // OPTIONS", kColWhite);
        batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + 56.0f * s, 1.22f * s,
                                "SEED: " + std::to_string(session.seed()) +
                                "  |  " + difficultyName(session.difficulty()) +
                                " // " + challengeModeName(session.challengeMode()) +
                                "  |  TIME: " + formatClock(session.elapsedTime()),
                                kColMuted);
    } else {
        batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + 18.0f * s, 2.05f * s,
                                "PAUSE // CO-OP STILL RUNNING!", kColAmber);
        batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + 52.0f * s, 1.12f * s,
                                "SEED: " + std::to_string(session.seed()) +
                                " | CO-OP " + difficultyName(session.difficulty()) +
                                " // " + challengeModeName(session.challengeMode()) +
                                " | PING: " + std::to_string(static_cast<int>(std::round(coopUi.rttMs))) +
                                "ms | TIME: " + formatClock(session.elapsedTime()),
                                kColMuted);
    }

    const auto widgets = computeWidgets(session, coopUi, viewportW, viewportH);
    const float labelScale = (isCoop ? 1.38f : 1.48f) * s;
    const float valScale = labelScale;

    static constexpr const char* kSpLabels[8] = {
        "RESUME",
        "MOUSE SENSITIVITY",
        "MASTER VOLUME",
        "VHS INTENSITY",
        "PS1 VERTEX JITTER",
        "CONTROLS",
        "RESTART (SAME SEED)",
        "MAIN MENU"
    };

    static constexpr const char* kCoopLabels[10] = {
        "RESUME",
        "MOUSE SENSITIVITY",
        "MASTER VOLUME",
        "MICROPHONE [M]",
        "MIC THRESHOLD",
        "VOICE VOLUME",
        "VHS INTENSITY",
        "PS1 VERTEX JITTER",
        "CONTROLS",
        "DISCONNECT"
    };

    for (const auto& mw : widgets) {
        const bool sel = (mw.index == selectedIndex_);
        const bool isDisconnectRow = isCoop && (mw.index == 9);
        const glm::vec4 bg = isDisconnectRow
            ? (sel ? glm::vec4(0.32f, 0.10f, 0.10f, 0.94f) : kRowBg)
            : (sel ? kRowSelectedBg : kRowBg);
        const glm::vec4 border = isDisconnectRow
            ? (sel ? kColRed : glm::vec4(0.36f, 0.22f, 0.22f, 0.78f))
            : (sel ? kRowSelectedBorder : glm::vec4(0.24f, 0.30f, 0.30f, 0.70f));
        drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h, bg, border, sel ? 2.0f * s : 1.2f * s);

        const float textY = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(labelScale)) * 0.5f;
        const char* labelText = isCoop ? kCoopLabels[mw.index] : kSpLabels[mw.index];

        if (!mw.hasLeftRight) {
            const glm::vec4 col = (mw.index == 0)
                ? (sel ? kColGreen : kColWhite)
                : (isDisconnectRow ? (sel ? glm::vec4(1.0f, 0.52f, 0.48f, 1.0f) : kColAmber)
                                   : (sel ? kColAmber : kColWhite));
            const std::string text = sel
                ? (std::string("► ") + labelText + " ◄")
                : std::string(labelText);
            batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, textY, labelScale, text, col);
            continue;
        }

        batch_.drawText(mw.bounds.x + 14.0f * s, textY, labelScale,
                        (sel ? "► " : "  ") + std::string(labelText),
                        sel ? kColWhite : kColMuted);

        batch_.drawTextCentered(mw.leftControl.x + mw.leftControl.w * 0.5f, textY, valScale,
                                "◄", sel ? kColCyan : kColMuted);
        batch_.drawTextCentered(mw.rightControl.x + mw.rightControl.w * 0.5f, textY, valScale,
                                "►", sel ? kColCyan : kColMuted);

        const float valCenterX = 0.5f * (mw.leftControl.x + mw.leftControl.w + mw.rightControl.x);
        std::string valStr;
        glm::vec4 valCol = sel ? kColAmber : kColWhite;

        if (!isCoop) {
            switch (mw.index) {
                case 1: {
                    const int pct = static_cast<int>(std::round((settings.mouseSensitivity / 0.0022f) * 100.0f));
                    valStr = std::to_string(pct) + "%";
                    break;
                }
                case 2: {
                    const int pct = static_cast<int>(std::round(settings.masterVolume * 100.0f));
                    valStr = std::to_string(pct) + "%";
                    break;
                }
                case 3:
                    valStr = vhsLevelLabel(settings.vhsIntensity);
                    break;
                case 4:
                    valStr = settings.ps1VertexSnap ? "ON" : "OFF";
                    valCol = settings.ps1VertexSnap ? kColGreen : kColMuted;
                    break;
                default:
                    break;
            }
        } else {
            switch (mw.index) {
                case 1: {
                    const int pct = static_cast<int>(std::round((settings.mouseSensitivity / 0.0022f) * 100.0f));
                    valStr = std::to_string(pct) + "%";
                    break;
                }
                case 2: {
                    const int pct = static_cast<int>(std::round(settings.masterVolume * 100.0f));
                    valStr = std::to_string(pct) + "%";
                    break;
                }
                case 3:
                    valStr = settings.micMuted ? "MUTED" : "ON";
                    valCol = settings.micMuted ? kColRed : kColGreen;
                    break;
                case 4: {
                    const int pct = static_cast<int>(std::round((settings.micThreshold / 0.25f) * 100.0f));
                    valStr = std::to_string(pct) + "%";
                    break;
                }
                case 5: {
                    const int pct = static_cast<int>(std::round(settings.voiceVolume * 100.0f));
                    valStr = std::to_string(pct) + "%";
                    break;
                }
                case 6:
                    valStr = vhsLevelLabel(settings.vhsIntensity);
                    break;
                case 7:
                    valStr = settings.ps1VertexSnap ? "ON" : "OFF";
                    valCol = settings.ps1VertexSnap ? kColGreen : kColMuted;
                    break;
                default:
                    break;
            }
        }

        batch_.drawTextCentered(valCenterX, textY, valScale, valStr, valCol);
    }
}

void UiOverlay::renderDeathScreen(const GameSession& session,
                                  const CoopUiState& coopUi,
                                  int viewportW,
                                  int viewportH) {
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);
    const bool isCoop = session.isCoop();

    batch_.drawRect(0.0f, 0.0f, w, h, glm::vec4(0.05f, 0.005f, 0.005f, 0.78f));
    drawCamcorderCorners(viewportW, viewportH, 0.45f);

    const float panelW = std::min(w - 48.0f * s, 640.0f * s);
    const float panelH = std::min(h - 54.0f * s, isCoop ? 548.0f * s : 510.0f * s);
    const float panelX = (w - panelW) * 0.5f;
    const float panelY = (h - panelH) * 0.5f;

    drawPanel(panelX, panelY, panelW, panelH,
              glm::vec4(0.04f, 0.015f, 0.018f, 0.92f),
              glm::vec4(0.84f, 0.20f, 0.18f, 0.90f),
              2.2f * s);
    batch_.drawRect(panelX, panelY, panelW, 5.0f * s, kColRed);

    const bool blink = std::fmod(uiClock_, 0.9f) < 0.55f;
    batch_.drawText(panelX + 24.0f * s, panelY + 18.0f * s, 1.35f * s,
                    blink ? "■ TAPE STOP // TRACKING ERR" : "  TAPE STOP // TRACKING ERR", kColRed);

    batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + 46.0f * s, 3.1f * s,
                            "NO SIGNAL", kColRed);
    batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + 90.0f * s, 1.50f * s,
                            isCoop ? "// CO-OP TEAM LOST" : "// RECORDING TERMINATED", kColWhite);

    // Stats card
    const float statX = panelX + 36.0f * s;
    const float statY = panelY + 124.0f * s;
    const float statW = panelW - 72.0f * s;
    const float statH = isCoop ? 228.0f * s : 186.0f * s;
    drawPanel(statX, statY, statW, statH,
              glm::vec4(0.02f, 0.02f, 0.025f, 0.85f),
              glm::vec4(0.45f, 0.18f, 0.18f, 0.78f),
              1.4f * s);

    const float stScale = (isCoop ? 1.35f : 1.45f) * s;
    float sy = statY + 12.0f * s;
    const float lineStep = (isCoop ? 28.0f : 31.0f) * s;

    const std::string cause = session.deathCause().empty()
        ? "UNKNOWN THREAT"
        : session.deathCause();
    float causeScale = stScale;
    const float maxCauseW = statW - 28.0f * s;
    const float measuredCause = batch_.measureTextWidth(cause, causeScale);
    if (measuredCause > maxCauseW && measuredCause > 1.0f) {
        causeScale *= (maxCauseW / measuredCause);
    }
    batch_.drawTextCentered(statX + statW * 0.5f, sy, causeScale, cause, kColAmber);
    sy += lineStep + 4.0f * s;

    auto drawStatRow = [&](const std::string& label, const std::string& val, const glm::vec4& vcol) {
        batch_.drawText(statX + 18.0f * s, sy, stScale, label, kColMuted);
        batch_.drawTextRight(statX + statW - 18.0f * s, sy, stScale, val, vcol);
        sy += lineStep;
    };

    if (isCoop) {
        const std::string p1Tag = (session.localPlayerIndex() == 0) ? "PLAYER 1 (YOU)" : "PLAYER 1";
        const std::string p2Tag = (session.localPlayerIndex() == 1) ? "PLAYER 2 (YOU)" : "PLAYER 2";
        drawStatRow(p1Tag, lifeStateOutcomeLabel(session.player(0).lifeState(), false), kColRed);
        drawStatRow(p2Tag, lifeStateOutcomeLabel(session.player(1).lifeState(), false), kColRed);
    }
    drawStatRow("TIME", endScreenTimeText(session.elapsedTime()), newRecord_ ? kColAmber : kColWhite);
    drawStatRow("ENERGY CORES",
                std::to_string(session.coresCollected()) + " / " + std::to_string(session.coresRequired()),
                kColCyan);
    drawStatRow("MAP / MODE",
                (isCoop ? std::string("CO-OP ") : std::string()) +
                difficultyName(session.difficulty()) + " // " +
                challengeModeName(session.challengeMode()),
                kColWhite);
    drawStatRow("SEED", std::to_string(session.seed()), kColAmber);

    const auto widgets = computeWidgets(session, coopUi, viewportW, viewportH);
    const float btnScale = 1.55f * s;
    static constexpr const char* kSpActions[3] = {
        "RETRY (SAME SEED)",
        "NEW SEED",
        "MAIN MENU"
    };
    static constexpr const char* kCoopActions[2] = {
        "RETURN TO LOBBY",
        "DISCONNECT / MAIN MENU"
    };

    for (const auto& mw : widgets) {
        const bool sel = (mw.index == selectedIndex_);
        drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                  sel ? glm::vec4(0.32f, 0.10f, 0.10f, 0.94f) : kRowBg,
                  sel ? kColRed : glm::vec4(0.36f, 0.22f, 0.22f, 0.78f),
                  sel ? 2.0f * s : 1.2f * s);
        const float ty = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(btnScale)) * 0.5f;
        const char* actLabel = isCoop ? kCoopActions[mw.index] : kSpActions[mw.index];
        const std::string txt = sel
            ? (std::string("► ") + actLabel + " ◄")
            : std::string(actLabel);
        batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, ty, btnScale, txt,
                                sel ? kColWhite : kColMuted);
    }
}

void UiOverlay::renderVictoryScreen(const GameSession& session,
                                    const CoopUiState& coopUi,
                                    int viewportW,
                                    int viewportH) {
    const float w = static_cast<float>(viewportW);
    const float h = static_cast<float>(viewportH);
    const float s = computeUiScale(viewportW, viewportH);
    const bool isCoop = session.isCoop();

    batch_.drawRect(0.0f, 0.0f, w, h, glm::vec4(0.008f, 0.03f, 0.02f, 0.76f));
    drawCamcorderCorners(viewportW, viewportH, 0.50f);

    const float panelW = std::min(w - 48.0f * s, 640.0f * s);
    const float panelH = std::min(h - 54.0f * s, isCoop ? 548.0f * s : 510.0f * s);
    const float panelX = (w - panelW) * 0.5f;
    const float panelY = (h - panelH) * 0.5f;

    drawPanel(panelX, panelY, panelW, panelH,
              glm::vec4(0.015f, 0.04f, 0.03f, 0.92f),
              glm::vec4(0.24f, 0.86f, 0.44f, 0.92f),
              2.2f * s);
    batch_.drawRect(panelX, panelY, panelW, 5.0f * s, kColGreen);

    batch_.drawText(panelX + 24.0f * s, panelY + 18.0f * s, 1.35f * s,
                    "■ RECORDING SAVED // AIRLOCK SEALED", kColGreen);

    batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + 46.0f * s, 2.70f * s,
                            isCoop ? "CO-OP ESCAPE SUCCESSFUL" : "ESCAPE SUCCESSFUL", kColGreen);
    batch_.drawTextCentered(panelX + panelW * 0.5f, panelY + 88.0f * s, 1.50f * s,
                            "// SECTOR EXITED", kColWhite);

    const float statX = panelX + 36.0f * s;
    const float statY = panelY + 120.0f * s;
    const float statW = panelW - 72.0f * s;
    const float statH = isCoop ? 228.0f * s : 196.0f * s;
    drawPanel(statX, statY, statW, statH,
              glm::vec4(0.015f, 0.025f, 0.025f, 0.86f),
              glm::vec4(0.20f, 0.50f, 0.34f, 0.80f),
              1.4f * s);

    const float stScale = (isCoop ? 1.35f : 1.42f) * s;
    float sy = statY + 12.0f * s;
    const float lineStep = (isCoop ? 28.0f : 29.0f) * s;

    auto drawStatRow = [&](const std::string& label, const std::string& val, const glm::vec4& vcol) {
        batch_.drawText(statX + 18.0f * s, sy, stScale, label, kColMuted);
        batch_.drawTextRight(statX + statW - 18.0f * s, sy, stScale, val, vcol);
        sy += lineStep;
    };

    if (isCoop) {
        const PlayerLifeState p0Life = session.player(0).lifeState();
        const PlayerLifeState p1Life = session.player(1).lifeState();
        const std::string p1Tag = (session.localPlayerIndex() == 0) ? "PLAYER 1 (YOU)" : "PLAYER 1";
        const std::string p2Tag = (session.localPlayerIndex() == 1) ? "PLAYER 2 (YOU)" : "PLAYER 2";
        drawStatRow(p1Tag, lifeStateOutcomeLabel(p0Life, true),
                    (p0Life == PlayerLifeState::Alive) ? kColGreen : kColRed);
        drawStatRow(p2Tag, lifeStateOutcomeLabel(p1Life, true),
                    (p1Life == PlayerLifeState::Alive) ? kColGreen : kColRed);
    }
    const int restBat = static_cast<int>(std::round(clamp(session.localPlayer().battery(), 0.0f, 100.0f)));
    drawStatRow("TIME", endScreenTimeText(session.elapsedTime()), newRecord_ ? kColAmber : kColWhite);
    drawStatRow("ENERGY CORES",
                std::to_string(session.coresCollected()) + " / " + std::to_string(session.coresRequired()),
                kColCyan);
    if (!isCoop) {
        drawStatRow("REMAINING BATTERY", std::to_string(restBat) + "%", kColAmber);
        drawStatRow("REMAINING GLOWSTICKS", "x" + std::to_string(session.localPlayer().glowsticks()), kColLime);
    } else {
        drawStatRow("YOUR BATTERY", std::to_string(restBat) + "%", kColAmber);
    }
    drawStatRow("MAP / MODE",
                (isCoop ? std::string("CO-OP ") : std::string()) +
                difficultyName(session.difficulty()) + " // " +
                challengeModeName(session.challengeMode()),
                kColWhite);
    drawStatRow("SEED", std::to_string(session.seed()), kColAmber);

    const auto widgets = computeWidgets(session, coopUi, viewportW, viewportH);
    const float btnScale = 1.55f * s;
    static constexpr const char* kSpActions[3] = {
        "NEW RUN",
        "SAME SEED",
        "MAIN MENU"
    };
    static constexpr const char* kCoopActions[2] = {
        "RETURN TO LOBBY",
        "DISCONNECT / MAIN MENU"
    };

    for (const auto& mw : widgets) {
        const bool sel = (mw.index == selectedIndex_);
        drawPanel(mw.bounds.x, mw.bounds.y, mw.bounds.w, mw.bounds.h,
                  sel ? glm::vec4(0.10f, 0.30f, 0.18f, 0.94f) : kRowBg,
                  sel ? kColGreen : glm::vec4(0.20f, 0.38f, 0.28f, 0.80f),
                  sel ? 2.0f * s : 1.2f * s);
        const float ty = mw.bounds.y + (mw.bounds.h - UiBatchRenderer::glyphHeight(btnScale)) * 0.5f;
        const char* actLabel = isCoop ? kCoopActions[mw.index] : kSpActions[mw.index];
        const std::string txt = sel
            ? (std::string("► ") + actLabel + " ◄")
            : std::string(actLabel);
        batch_.drawTextCentered(mw.bounds.x + mw.bounds.w * 0.5f, ty, btnScale, txt,
                                sel ? kColWhite : kColMuted);
    }
}

void UiOverlay::renderDebugOverlay(const GameSession& session,
                                   const CoopUiState& coopUi,
                                   int viewportW,
                                   int viewportH,
                                   float fps,
                                   int activeLightCount) {
    const float s = computeUiScale(viewportW, viewportH);
    const float scale = 1.12f * s;
    const float lineH = UiBatchRenderer::lineHeight(scale);

    const Player& player = session.localPlayer();
    const GridCoord tile = worldToTile(player.position());

    const char* stance = "STAND";
    if (player.isDeadSpectator()) {
        stance = "SPECTATOR";
    } else if (player.isDowned()) {
        stance = "DOWNED";
    } else if (player.inLocker()) {
        stance = player.seenEnteringLocker() ? "LOCKER(SPOTTED!)" : "LOCKER(SAFE)";
    } else if (player.isSprinting()) {
        stance = "SPRINT";
    } else if (player.isCrouching()) {
        stance = "CROUCH";
    }

    std::vector<std::pair<std::string, glm::vec4>> lines;
    lines.reserve(24);

    lines.emplace_back("[F3] DEV-DEBUG // SECTOR NULL", kColCyan);
    lines.emplace_back(
        "FPS: " + formatFloat1(fps) +
        " | SEED: " + std::to_string(session.seed()) +
        " | " + (session.isCoop() ? "CO-OP " : "") + difficultyName(session.difficulty()) +
        " | MODE: " + challengeModeName(session.challengeMode()),
        kColWhite);

    if (session.isCoop()) {
        const std::string slotName = "SLOT P" + std::to_string(session.localPlayerIndex() + 1) + " (CLIENT)";
        lines.emplace_back(
            slotName +
            " | RTT: " + formatFloat1(coopUi.rttMs) + "ms" +
            " | TX/RX: " + std::to_string(coopUi.netStats.packetsSent) + "/" +
            std::to_string(coopUi.netStats.packetsRecv) + " pkts",
            kColCyan);

        const Player& p0 = session.player(0);
        const Player& p1 = session.player(1);
        lines.emplace_back(
            "P1: (" + formatFloat1(p0.position().x) + "," + formatFloat1(p0.position().z) +
            ") [" + lifeStateShortLabel(p0.lifeState()) + "] | P2: (" +
            formatFloat1(p1.position().x) + "," + formatFloat1(p1.position().z) +
            ") [" + lifeStateShortLabel(p1.lifeState()) + "]",
            kColWhite);
        lines.emplace_back(
            "MIMIC CLIPS: " + std::to_string(coopUi.mimicStoredClips) + "/4" +
            " | GLITCH: " + formatFloat2(session.mimicGlitchFactor()),
            kColMagenta);
    }

    lines.emplace_back(
        "POS: (" + formatFloat1(player.position().x) + ", " + formatFloat1(player.position().z) +
        ") TILE: (" + std::to_string(tile.x) + "," + std::to_string(tile.z) + ") " +
        sectorName(session.currentSector()),
        kColWhite);
    std::string stanceLine =
        std::string("STANCE: ") + stance +
        " | FEAR: " + formatFloat2(session.fearLevel()) +
        " | ESCAL: " + formatFloat2(session.monsters().escalationMultiplier()) + "x";
    if (!session.isCoop() && player.maxHealth() > 1) {
        stanceLine += " | HP: " + std::to_string(player.health()) + "/" + std::to_string(player.maxHealth());
    }
    lines.emplace_back(stanceLine, kColAmber);

    if (lastNoiseAge_ < 1.6f) {
        lines.emplace_back(
            std::string("NOISE: ") + noiseTypeLabel(lastNoiseType_) +
            " R=" + formatFloat1(lastNoiseRadius_) + "m (n=" +
            std::to_string(lastNoiseCount_) + ")",
            glm::vec4(0.96f, 0.78f, 0.34f, 1.0f));
    } else {
        lines.emplace_back("NOISE: QUIET (0.0m)", kColDim);
    }

    std::string lightInfo =
        "LIGHT: " + std::string(player.flashlightOn() ? "ON" : "OFF") +
        " (" + formatFloat1(player.battery()) + "% F=" + formatFloat2(player.flashlightFlicker()) + ")" +
        " | GLOWS: " + std::to_string(session.interactables().glowsticks().size());
    if (activeLightCount >= 0) {
        lightInfo += " | LIGHTS: " + std::to_string(activeLightCount) + "/16";
    }
    lines.emplace_back(lightInfo, kColMuted);

    lines.emplace_back("--- MONSTERS (" + std::to_string(session.monsters().activeCount()) +
                       "/" + std::to_string(session.monsters().monsters().size()) + ") ---",
                       kColCyan);

    for (const auto& m : session.monsters().monsters()) {
        const float dist = distXZ(player.position(), m.pos);
        if (!m.active) {
            lines.emplace_back(
                std::string(monsterDisplayName(m.type)) + " [W" +
                std::to_string(m.activationWave) + " INACTIVE]",
                kColDim);
        } else {
            const std::string line =
                std::string(monsterDisplayName(m.type)) + " [" +
                monsterShortStateName(m.state) + "] " +
                formatFloat1(dist) + "m" +
                (m.type == MonsterType::Mimic && m.mimicDisguised ? " (DISG)" : "") +
                (m.targetLockerId >= 0 ? " ->LOCKER!" : "");
            lines.emplace_back(line, monsterStateColor(m.state, uiClock_));
        }
    }

    float maxLineW = 0.0f;
    for (const auto& [txt, _] : lines) {
        maxLineW = std::max(maxLineW, batch_.measureTextWidth(txt, scale));
    }

    const float pad = 10.0f * s;
    const float panelX = 24.0f * s;
    const float panelY = session.isCoop() ? (174.0f * s) : (120.0f * s);
    const float panelW = maxLineW + pad * 2.0f;
    const float panelH = static_cast<float>(lines.size()) * lineH + pad * 2.0f;

    drawPanel(panelX, panelY, panelW, panelH,
              glm::vec4(0.015f, 0.02f, 0.028f, 0.80f),
              glm::vec4(0.24f, 0.62f, 0.68f, 0.78f),
              1.4f * s);

    float y = panelY + pad;
    for (const auto& [txt, col] : lines) {
        batch_.drawText(panelX + pad, y, scale, txt, col);
        y += lineH;
    }

    renderDebugMinimap(session, viewportW, viewportH);
}

void UiOverlay::renderDebugMinimap(const GameSession& session, int viewportW, int viewportH) {
    const BunkerMap& map = session.map();
    if (map.width <= 0 || map.height <= 0) {
        return;
    }

    const float s = computeUiScale(viewportW, viewportH);
    const float maxMapPx = clamp(std::min(static_cast<float>(viewportW), static_cast<float>(viewportH)) * 0.36f,
                                 150.0f, 280.0f * s);
    const int maxDim = std::max(map.width, map.height);
    const float cellPx = std::max(2.5f, std::floor(maxMapPx / static_cast<float>(maxDim)));

    const float mapW = cellPx * static_cast<float>(map.width);
    const float mapH = cellPx * static_cast<float>(map.height);
    const float legendScale = 1.0f * s;
    const float headerH = UiBatchRenderer::glyphHeight(legendScale) + 6.0f * s;
    const float footerH = UiBatchRenderer::glyphHeight(legendScale) + 6.0f * s;
    const float pad = 8.0f * s;

    const float boxW = std::max(mapW + pad * 2.0f, 232.0f * s);
    const float boxH = mapH + headerH + footerH + pad * 2.0f;
    const float boxX = static_cast<float>(viewportW) - boxW - 24.0f * s;
    const float boxY = static_cast<float>(viewportH) - boxH - (session.isCoop() ? 48.0f * s : 24.0f * s);

    drawPanel(boxX, boxY, boxW, boxH,
              glm::vec4(0.012f, 0.016f, 0.022f, 0.86f),
              glm::vec4(0.28f, 0.66f, 0.72f, 0.85f),
              1.5f * s);

    batch_.drawText(boxX + pad, boxY + pad * 0.7f, legendScale, "DEBUG MAP [F3]", kColCyan);

    const float originX = boxX + (boxW - mapW) * 0.5f;
    const float originY = boxY + pad + headerH;

    // 1. Grid cells (walls, floors tinted by sector, vaults, exit cell)
    for (int gz = 0; gz < map.height; ++gz) {
        for (int gx = 0; gx < map.width; ++gx) {
            const CellType ct = map.cellAt(gx, gz);
            const float cx = originX + static_cast<float>(gx) * cellPx;
            const float cy = originY + static_cast<float>(gz) * cellPx;

            if (ct == CellType::Wall) {
                batch_.drawRect(cx, cy, cellPx, cellPx, glm::vec4(0.14f, 0.16f, 0.19f, 0.92f));
            } else if (ct == CellType::ExitAirlock) {
                const glm::vec4 exitCol = session.isExitUnlocked()
                    ? glm::vec4(0.16f, 0.90f, 0.36f, 1.0f)
                    : glm::vec4(0.84f, 0.16f, 0.16f, 1.0f);
                batch_.drawRect(cx, cy, cellPx, cellPx, exitCol);
            } else {
                const RoomInfo* rm = map.findRoomAt(gx, gz);
                if (rm != nullptr && rm->isVault) {
                    batch_.drawRect(cx, cy, cellPx, cellPx, glm::vec4(0.28f, 0.22f, 0.06f, 0.95f));
                } else {
                    const glm::vec3 secTint = sectorAccentColor(map.getSector(gx, gz));
                    const float boost = (ct == CellType::RoomFloor) ? 0.16f : 0.10f;
                    batch_.drawRect(cx, cy, cellPx, cellPx,
                                    glm::vec4(0.04f + secTint.r * boost,
                                              0.04f + secTint.g * boost,
                                              0.05f + secTint.b * boost,
                                              0.95f));
                }
            }
        }
    }

    // 2. Doors (regular + Supply Vault doors)
    for (const auto& door : session.interactables().doors()) {
        const float cx = originX + static_cast<float>(door.gridPos.x) * cellPx;
        const float cy = originY + static_cast<float>(door.gridPos.z) * cellPx;
        const bool closed = door.isClosedForMask();
        glm::vec4 dcol;
        if (door.isVaultDoor) {
            dcol = door.vaultUnlocked ? kColGreen : glm::vec4(1.0f, 0.80f, 0.14f, 1.0f);
        } else {
            dcol = (door.state == DoorState::BeingForced)
                ? kColRed
                : (closed ? kColAmber : glm::vec4(0.32f, 0.66f, 0.44f, 0.85f));
        }
        const float thick = std::max(2.0f, cellPx * (door.isVaultDoor ? 0.55f : 0.36f));
        if (door.orientation == DoorOrientation::NorthSouth) {
            batch_.drawRect(cx, cy + (cellPx - thick) * 0.5f, cellPx, thick, dcol);
        } else {
            batch_.drawRect(cx + (cellPx - thick) * 0.5f, cy, thick, cellPx, dcol);
        }
    }

    // 2b. Co-op Dual Consoles
    for (const auto& dc : session.interactables().dualConsoles()) {
        const glm::vec4 cCol = dc.unlocked
            ? kColGreen
            : ((dc.consoleAActive || dc.consoleBActive || dc.soloOverrideActive) ? kColAmber : kColCyan);
        const float sz = std::max(3.0f, cellPx * 0.55f);
        const float ax = originX + (dc.posA.x / TILE_SIZE) * cellPx;
        const float ay = originY + (dc.posA.z / TILE_SIZE) * cellPx;
        const float bx = originX + (dc.posB.x / TILE_SIZE) * cellPx;
        const float by = originY + (dc.posB.z / TILE_SIZE) * cellPx;
        batch_.drawRect(ax - sz * 0.5f, ay - sz * 0.5f, sz, sz, cCol);
        batch_.drawRect(bx - sz * 0.5f, by - sz * 0.5f, sz, sz, cCol);
    }

    // 3. Lockers
    for (const auto& locker : session.interactables().lockers()) {
        const float px = originX + (locker.worldPos.x / TILE_SIZE) * cellPx;
        const float py = originY + (locker.worldPos.z / TILE_SIZE) * cellPx;
        const float sz = std::max(2.0f, cellPx * 0.35f);
        batch_.drawRect(px - sz * 0.5f, py - sz * 0.5f, sz, sz,
                        locker.occupied ? kColWhite : glm::vec4(0.45f, 0.56f, 0.72f, 0.85f));
    }

    // 4. Pickups
    for (const auto& item : session.interactables().pickups()) {
        if (item.collected) {
            continue;
        }
        const float px = originX + (item.worldPos.x / TILE_SIZE) * cellPx;
        const float py = originY + (item.worldPos.z / TILE_SIZE) * cellPx;
        if (item.type == ItemType::EnergyCore) {
            const float sz = std::max(4.0f, cellPx * 0.72f);
            batch_.drawRect(px - sz * 0.5f, py - sz * 0.5f, sz, sz, kColCyan);
        } else if (item.type == ItemType::Battery) {
            const float sz = std::max(2.5f, cellPx * 0.45f);
            batch_.drawRect(px - sz * 0.5f, py - sz * 0.5f, sz, sz, glm::vec4(0.95f, 0.88f, 0.25f, 0.90f));
        } else {
            const float sz = std::max(2.5f, cellPx * 0.42f);
            batch_.drawRect(px - sz * 0.5f, py - sz * 0.5f, sz, sz, glm::vec4(0.55f, 0.94f, 0.55f, 0.80f));
        }
    }

    // 5. Dropped glowsticks (actual glowstick color)
    for (const auto& gs : session.interactables().glowsticks()) {
        const float px = originX + (gs.pos.x / TILE_SIZE) * cellPx;
        const float py = originY + (gs.pos.z / TILE_SIZE) * cellPx;
        const float sz = std::max(3.0f, cellPx * 0.52f);
        batch_.drawRect(px - sz * 0.5f, py - sz * 0.5f, sz, sz,
                        glm::vec4(gs.color.r, gs.color.g, gs.color.b, 1.0f));
    }

    // 6. Active monsters (Mimic = magenta dot, Sentinel/Listener by FSM state)
    for (const auto& m : session.monsters().monsters()) {
        if (!m.active) {
            continue;
        }
        const float px = originX + (m.pos.x / TILE_SIZE) * cellPx;
        const float py = originY + (m.pos.z / TILE_SIZE) * cellPx;
        const glm::vec4 col = (m.type == MonsterType::Mimic)
            ? kColMagenta
            : monsterStateColor(m.state, uiClock_);
        const float sz = (m.type == MonsterType::Sentinel || m.type == MonsterType::Mimic)
            ? std::max(5.0f, cellPx * 0.85f)
            : std::max(4.0f, cellPx * 0.70f);
        batch_.drawRect(px - sz * 0.5f, py - sz * 0.5f, sz, sz, col);
        batch_.drawRectOutline(px - sz * 0.5f, py - sz * 0.5f, sz, sz, 1.0f,
                               glm::vec4(0.0f, 0.0f, 0.0f, 0.85f));
    }

    // 7. Local player marker + facing ray
    {
        const Player& player = session.localPlayer();
        const float px = originX + (player.position().x / TILE_SIZE) * cellPx;
        const float py = originY + (player.position().z / TILE_SIZE) * cellPx;
        const glm::vec3 fwd = player.forwardDirXZ();

        for (int step = 1; step <= 4; ++step) {
            const float dist = static_cast<float>(step) * cellPx * 0.42f;
            const float dx = px + fwd.x * dist;
            const float dy = py + fwd.z * dist;
            const float dsz = std::max(2.0f, cellPx * 0.28f);
            batch_.drawRect(dx - dsz * 0.5f, dy - dsz * 0.5f, dsz, dsz,
                            glm::vec4(1.0f, 1.0f, 0.65f, 0.90f));
        }

        const float psz = std::max(4.5f, cellPx * 0.75f);
        batch_.drawRect(px - psz * 0.5f, py - psz * 0.5f, psz, psz, kColWhite);
    }

    // 7b. Remote Co-op partner marker + facing dots
    if (session.isCoop()) {
        const Player& partner = session.remotePlayer();
        const float px = originX + (partner.position().x / TILE_SIZE) * cellPx;
        const float py = originY + (partner.position().z / TILE_SIZE) * cellPx;
        const glm::vec3 fwd = partner.forwardDirXZ();

        const glm::vec4 pCol = partner.isAlive()
            ? kColCyan
            : (partner.isDowned() ? kColRed : kColDim);
        if (partner.isAlive()) {
            for (int step = 1; step <= 3; ++step) {
                const float dist = static_cast<float>(step) * cellPx * 0.42f;
                const float dx = px + fwd.x * dist;
                const float dy = py + fwd.z * dist;
                const float dsz = std::max(2.0f, cellPx * 0.25f);
                batch_.drawRect(dx - dsz * 0.5f, dy - dsz * 0.5f, dsz, dsz,
                                glm::vec4(0.35f, 0.95f, 1.0f, 0.85f));
            }
        }
        const float psz = std::max(4.5f, cellPx * 0.75f);
        batch_.drawRect(px - psz * 0.5f, py - psz * 0.5f, psz, psz, pCol);
    }

    // Compact legend footer
    const float legY = originY + mapH + 5.0f * s;
    batch_.drawText(boxX + pad, legY, legendScale, "■CORE", kColCyan);
    batch_.drawText(boxX + pad + 52.0f * s, legY, legendScale, "■EXIT",
                    session.isExitUnlocked() ? kColGreen : kColRed);
    if (session.isCoop()) {
        batch_.drawText(boxX + pad + 104.0f * s, legY, legendScale, "■MIM", kColMagenta);
        batch_.drawText(boxX + pad + 150.0f * s, legY, legendScale, "■AI", kColRed);
        batch_.drawText(boxX + pad + 188.0f * s, legY, legendScale, "■PRT", kColCyan);
    } else {
        batch_.drawText(boxX + pad + 108.0f * s, legY, legendScale, "■GLOW", kColLime);
        batch_.drawText(boxX + pad + 162.0f * s, legY, legendScale, "■AI", kColRed);
    }
}

void UiOverlay::render(const GameSession& session,
                       const GameSettings& settings,
                       int viewportW,
                       int viewportH,
                       float fps,
                       int activeLightCount,
                       const CoopUiState& coopUi) {
    if (!batch_.isInitialized() || viewportW <= 0 || viewportH <= 0) {
        return;
    }

    syncMenuContext(session, coopUi);
    titleLegend_ = buildTitleLegend(settings.bindings);
    batch_.setTextFilter([this, &settings](const std::string& text) {
        return substitutePromptTokens(text, [&](InputAction a) {
            return gamepadActive_ ? padDisplayName(settings.bindings.padButton(a))
                                  : keyDisplayName(settings.bindings.key(a));
        });
    });
    batch_.begin(viewportW, viewportH);

    const bool subScreenOpen = subScreen_ != UiSubScreen::None;
    if (subScreenOpen) {
        if (subScreen_ == UiSubScreen::Controls) {
            renderControlsScreen(settings, viewportW, viewportH);
        } else {
            renderStatsScreen(viewportW, viewportH);
        }
    } else {
        switch (session.state()) {
            case GameState::Title:
                if (coopUi.inCoopLobby) {
                    renderCoopLobbyScreen(session, coopUi, viewportW, viewportH);
                } else {
                    renderTitleScreen(session, viewportW, viewportH);
                }
                break;

            case GameState::Playing:
                if (session.isIntroActive()) {
                    renderRunIntroOverlay(session, viewportW, viewportH);
                } else {
                    renderPlayingHud(session, coopUi, viewportW, viewportH);
                }
                if (settings.showDebugOverlay) {
                    renderDebugOverlay(session, coopUi, viewportW, viewportH, fps, activeLightCount);
                }
                break;

            case GameState::Paused:
                renderPlayingHud(session, coopUi, viewportW, viewportH);
                if (settings.showDebugOverlay) {
                    renderDebugOverlay(session, coopUi, viewportW, viewportH, fps, activeLightCount);
                }
                renderPauseMenu(session, settings, coopUi, viewportW, viewportH);
                break;

            case GameState::Jumpscare:
                renderJumpscareOverlay(session, viewportW, viewportH);
                break;

            case GameState::Dead:
                renderDeathScreen(session, coopUi, viewportW, viewportH);
                break;

            case GameState::Escaped:
                renderVictoryScreen(session, coopUi, viewportW, viewportH);
                break;
        }
    }

    if (cursorVisible_ && session.state() != GameState::Playing && session.state() != GameState::Jumpscare) {
        const float s = computeUiScale(viewportW, viewportH);
        batch_.drawRect(cursorX_ - 11.0f * s, cursorY_ - 2.0f * s, 22.0f * s, 4.0f * s, kColAmber);
        batch_.drawRect(cursorX_ - 2.0f * s, cursorY_ - 11.0f * s, 4.0f * s, 22.0f * s, kColAmber);
    }

    batch_.end();
    batch_.setTextFilter({});
}

} // namespace horror

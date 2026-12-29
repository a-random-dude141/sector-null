#include "app/Application.hpp"

#include "core/Logger.hpp"
#include "core/Math.hpp"
#include "server/DedicatedServer.hpp"
#include "world/Pathfinder.hpp"

#include "render/GlLoader.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <unordered_set>
#include <vector>

namespace horror {

namespace {

bool checkNoGlErrors(const char* contextLabel) {
    bool ok = true;
    GLenum err = GL_NO_ERROR;
    while ((err = glGetError()) != GL_NO_ERROR) {
        LOG_ERROR("GL", "OpenGL Error 0x" << std::hex << err << std::dec << " during " << contextLabel);
        ok = false;
    }
    return ok;
}

float lerpAngle(float current, float target, float t) noexcept {
    const float diff = normalizeAngle(target - current);
    return normalizeAngle(current + diff * clamp(t, 0.0f, 1.0f));
}

Difficulty clampDifficulty(uint8_t raw) noexcept {
    if (raw == 0u) return Difficulty::Small;
    if (raw == 2u) return Difficulty::Large;
    return Difficulty::Medium;
}

PlayerLifeState clampLifeState(uint8_t raw) noexcept {
    if (raw == 1u) return PlayerLifeState::Downed;
    if (raw == 2u) return PlayerLifeState::DeadSpectator;
    return PlayerLifeState::Alive;
}

DoorState clampDoorState(uint8_t raw) noexcept {
    switch (raw) {
        case 0u: return DoorState::Closed;
        case 1u: return DoorState::Open;
        case 2u: return DoorState::Opening;
        case 3u: return DoorState::Closing;
        case 4u: return DoorState::BeingForced;
        default: return DoorState::Closed;
    }
}

MonsterState clampMonsterState(uint8_t raw) noexcept {
    switch (raw) {
        case 0u: return MonsterState::Patrol;
        case 1u: return MonsterState::Alert;
        case 2u: return MonsterState::Chase;
        case 3u: return MonsterState::BreakDoor;
        case 4u: return MonsterState::Search;
        case 5u: return MonsterState::MimicLure;
        case 6u: return MonsterState::MimicReveal;
        default: return MonsterState::Patrol;
    }
}

MonsterType clampMonsterType(uint8_t raw) noexcept {
    if (raw == 1u) return MonsterType::Listener;
    if (raw == 2u) return MonsterType::Mimic;
    if (raw == 3u) return MonsterType::Watcher;
    return MonsterType::Sentinel;
}

GameState clampGameState(uint8_t raw) noexcept {
    switch (raw) {
        case 0u: return GameState::Title;
        case 1u: return GameState::Playing;
        case 2u: return GameState::Paused;
        case 3u: return GameState::Jumpscare;
        case 4u: return GameState::Dead;
        case 5u: return GameState::Escaped;
        default: return GameState::Playing;
    }
}

} // namespace

Application::~Application() {
    shutdown();
}

bool Application::init(const ApplicationConfig& config) {
    Logger::setBreadcrumb("Application::init");
    shutdown();

    LOG_INFO("APP", "Initialisiere SDL3 Video...");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        LOG_ERROR("APP", "SDL_Init(SDL_INIT_VIDEO) fehlgeschlagen: " << SDL_GetError());
        return false;
    }
    const char* videoDrv = SDL_GetCurrentVideoDriver();
    LOG_INFO("SDL", "Video-Treiber aktiv: " << (videoDrv != nullptr ? videoDrv : "(unbekannt)"));

    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        LOG_WARN("INPUT", "Gamepad-Unterstützung nicht verfügbar: " << SDL_GetError());
    }
    loadPersistentData(config);

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    windowW_ = std::max(320, config.windowWidth);
    windowH_ = std::max(240, config.windowHeight);

    const SDL_WindowFlags winFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
    window_ = SDL_CreateWindow("SECTOR NULL // KI-FORSCHUNGSANLAGE", windowW_, windowH_, winFlags);
    if (window_ == nullptr) {
        LOG_ERROR("APP", "SDL_CreateWindow fehlgeschlagen: " << SDL_GetError());
        shutdown();
        return false;
    }

    glContext_ = SDL_GL_CreateContext(window_);
    if (glContext_ == nullptr) {
        LOG_ERROR("APP", "SDL_GL_CreateContext fehlgeschlagen: " << SDL_GetError());
        shutdown();
        return false;
    }

    if (!SDL_GL_MakeCurrent(window_, glContext_)) {
        LOG_ERROR("APP", "SDL_GL_MakeCurrent fehlgeschlagen: " << SDL_GetError());
        shutdown();
        return false;
    }

    std::string glLoadErr;
    if (!gl::loadOpenGlFunctions(&glLoadErr)) {
        LOG_ERROR("GL", glLoadErr);
        shutdown();
        return false;
    }

    const auto* glVendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
    const auto* glRenderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const auto* glVersion = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    LOG_INFO("GL", "GPU: " << (glVendor ? glVendor : "?") << " | "
             << (glRenderer ? glRenderer : "?") << " | OpenGL " << (glVersion ? glVersion : "?"));

    // VSync is preferred for normal play; non-fatal if unavailable (e.g. offscreen/software drivers).
    if (!SDL_GL_SetSwapInterval(1)) {
        LOG_DEBUG("GL", "VSync nicht verfügbar (" << SDL_GetError() << "), nutze SwapInterval=0.");
        SDL_GL_SetSwapInterval(0);
    }

    refreshWindowSizes();
    cursorX_ = 0.5f * static_cast<float>(pixelW_);
    cursorY_ = 0.5f * static_cast<float>(pixelH_);
    LOG_INFO("APP", "Fenster=" << windowW_ << "x" << windowH_ << ", Pixel=" << pixelW_ << "x" << pixelH_);

    Logger::setBreadcrumb("Application::init -> Renderer::init");
    std::string renderErr;
    if (!renderer_.init(pixelW_, pixelH_, &renderErr)) {
        LOG_ERROR("RENDER", "Renderer::init fehlgeschlagen: " << renderErr);
        shutdown();
        return false;
    }
    LOG_INFO("RENDER", "Renderer bereit (Low-Res FBO " << renderer_.lowResWidth()
             << "x" << renderer_.lowResHeight() << ").");

    Logger::setBreadcrumb("Application::init -> UiOverlay::init");
    if (!ui_.init()) {
        LOG_ERROR("UI", "UiOverlay::init fehlgeschlagen.");
        shutdown();
        return false;
    }

    Logger::setBreadcrumb("Application::init -> AudioEngine::init");
    if (!audio_.init("assets/audio")) {
        LOG_WARN("AUDIO", "AudioEngine im Silent-Fallback-Modus gestartet (kein OpenAL-Ausgabegerät).");
    } else {
        LOG_INFO("AUDIO", "AudioEngine aktiv (EFX-Bunkerhall=" << (audio_.isReverbAvailable() ? "AN" : "AUS") << ").");
    }
    audio_.setMasterVolume(settings_.masterVolume);
    initAudioLoops();

    Logger::setBreadcrumb("Application::init -> VoiceChat::init");
    voiceChat_.init(audio_.reverbAuxSlot());
    voiceChat_.setVoiceVolume(settings_.voiceVolume);
    voiceChat_.setMicMuted(settings_.micMuted);
    LOG_INFO("VOICE", "VoiceChat bereit (Mic=" << (voiceChat_.isMicAvailable() ? "OK" : "N/V")
             << ", Playback=" << (voiceChat_.isPlaybackAvailable() ? "OK" : "N/V")
             << ", VoiceVol=" << static_cast<int>(std::round(settings_.voiceVolume * 100.0f)) << "%).");

    coopDifficulty_ = config.initialDifficulty;
    coopChallengeMode_ = config.initialChallengeMode;
    coopSeed_ = config.hasCustomSeed ? config.initialSeed : 0ULL;
    coopAutoRandomSeed_ = !config.hasCustomSeed;
    coopJoinAddress_ = (config.autoJoin && !config.joinAddress.empty()) ? config.joinAddress
                                                                       : settings_.lastJoinAddress;
    settings_.lastJoinAddress = coopJoinAddress_;

    ui_.setTitleSelection(config.initialDifficulty, config.initialSeed, config.initialChallengeMode);
    ui_.setServerJoinAddress(coopJoinAddress_);
    ui_.syncServerLobbyConfig(coopDifficulty_, coopSeed_, coopAutoRandomSeed_, coopChallengeMode_);
    enterTitleShowcase(config.initialSeed, config.initialChallengeMode);

    if (config.autoJoin) {
        openCoopLobby();
        startClientConnecting(coopJoinAddress_);
    }

    initialized_ = true;
    running_ = true;
    LOG_INFO("APP", "Initialisierung komplett – bereit.");
    return true;
}

void Application::shutdown() {
    savePersistentDataIfChanged();
    persist_ = false;
    pad_.close();
    cursorX_ = 0.0f;
    cursorY_ = 0.0f;
    gamepadActive_ = false;
    stopCoopNetworking(true);
    voiceChat_.shutdown();
    destroyAudioLoops();
    audio_.shutdown();
    ui_.shutdown();
    renderer_.shutdown();

    if (window_ != nullptr && textInputActive_) {
        SDL_StopTextInput(window_);
        textInputActive_ = false;
    }

    if (window_ != nullptr && relativeMouseActive_) {
        SDL_SetWindowRelativeMouseMode(window_, false);
        relativeMouseActive_ = false;
    }

    if (glContext_ != nullptr) {
        SDL_GL_DestroyContext(glContext_);
        glContext_ = nullptr;
    }

    if (window_ != nullptr) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }

    if (initialized_ || SDL_WasInit(SDL_INIT_VIDEO) != 0) {
        SDL_Quit();
    }

    initialized_ = false;
    running_ = false;
}

void Application::initAudioLoops() {
    ambientLoop_ = audio_.createLoop(SoundId::AmbientDrone, false, false);
    heartbeatLoop_ = audio_.createLoop(SoundId::Heartbeat, false, false);
    breathingLoop_ = audio_.createLoop(SoundId::HeavyBreathing, false, false);
    exitAlarmLoop_ = audio_.createLoop(SoundId::ExitAlarm, true, true, 5.0f, 42.0f);
    sentinelGrowlLoop_ = audio_.createLoop(SoundId::SentinelGrowl, true, true, 2.8f, 22.0f);
}

void Application::destroyAudioLoops() {
    audio_.destroyAllLoops();
    ambientLoop_ = -1;
    heartbeatLoop_ = -1;
    breathingLoop_ = -1;
    exitAlarmLoop_ = -1;
    sentinelGrowlLoop_ = -1;
}

void Application::updateAudioBridge(float dt) {
    audio_.setMasterVolume(settings_.masterVolume);
    voiceChat_.setVoiceVolume(settings_.voiceVolume);
    voiceChat_.setMicMuted(settings_.micMuted);

    const bool spectatingPartner =
        session_.isCoop() &&
        session_.localPlayer().isDeadSpectator() &&
        !session_.remotePlayer().isDeadSpectator();
    const Player& listenerPlayer = spectatingPartner ? session_.remotePlayer() : session_.localPlayer();
    audio_.updateListener(listenerPlayer.eyePosition(), listenerPlayer.forwardDir(), listenerPlayer.upDir());

    if (session_.isCoop()) {
        glm::vec3 mimicPos = listenerPlayer.position();
        bool mimicActive = false;
        for (const auto& m : session_.monsters().monsters()) {
            if (m.active && m.type == MonsterType::Mimic) {
                mimicPos = glm::vec3(m.pos.x, m.eyeHeight(), m.pos.z);
                mimicActive = true;
                break;
            }
        }
        voiceChat_.updateSpatial(dt, session_.remotePlayer().eyePosition(), mimicPos, mimicActive);
    } else if (peer_.isConnected()) {
        voiceChat_.updateSpatial(dt, glm::vec3(0.0f), glm::vec3(0.0f), false);
    }

    // Drain all gameplay/AI one-shot sound events
    const std::vector<SoundEvent> events = session_.consumeSoundEvents();
    for (const auto& evt : events) {
        if (evt.is3D) {
            audio_.play3D(evt.id, evt.pos, evt.gain, evt.pitch, evt.refDist, evt.maxDist, true);
        } else {
            audio_.play2D(evt.id, evt.gain, evt.pitch);
        }
    }

    const GameState state = session_.state();
    const bool liveWorld = (state == GameState::Playing) || (session_.isCoop() && state == GameState::Paused);
    const float fear = clamp(session_.fearLevel(), 0.0f, 1.0f);
    const glm::vec3 zeroPos(0.0f);

    // 1. Ambient bunker drone (2D)
    float ambientGain = 0.22f;
    switch (state) {
        case GameState::Title:     ambientGain = 0.22f; break;
        case GameState::Playing:   ambientGain = 0.30f + 0.14f * fear; break;
        case GameState::Paused:    ambientGain = session_.isCoop() ? (0.24f + 0.10f * fear) : 0.12f; break;
        case GameState::Jumpscare: ambientGain = 0.20f; break;
        case GameState::Dead:      ambientGain = 0.14f; break;
        case GameState::Escaped:   ambientGain = 0.16f; break;
    }
    audio_.updateLoop(ambientLoop_, true, zeroPos, ambientGain, 1.0f);

    // 2. Heartbeat loop (2D gain & pitch scaling with fearLevel)
    const bool playHeartbeat = (liveWorld && fear > 0.12f) || (state == GameState::Jumpscare);
    if (playHeartbeat) {
        const float intensity = (state == GameState::Jumpscare)
            ? 1.0f
            : clamp((fear - 0.12f) / 0.88f, 0.0f, 1.0f);
        const float hbGain = 0.18f + 0.72f * intensity;
        const float hbPitch = 0.85f + 0.65f * intensity;
        audio_.updateLoop(heartbeatLoop_, true, zeroPos, hbGain, hbPitch);
    } else {
        audio_.updateLoop(heartbeatLoop_, false, zeroPos, 0.0f, 1.0f);
    }

    // 3. Heavy breathing loop (2D when exhausted/low stamina during Playing)
    const bool playBreathing = (liveWorld && session_.localPlayer().heavyBreathing());
    audio_.updateLoop(breathingLoop_,
                      playBreathing,
                      zeroPos,
                      playBreathing ? 0.58f : 0.0f,
                      1.0f + 0.08f * fear);

    // 4. Exit alarm loop (3D at exit airlock when unlocked or alarm active)
    const bool playExitAlarm = liveWorld && (session_.isExitUnlocked() || session_.interactables().exitGate().alarmActive);
    const glm::vec3 exitSoundPos = session_.interactables().exitGate().worldPos + glm::vec3(0.0f, 2.2f, 0.0f);
    audio_.updateLoop(exitAlarmLoop_,
                      playExitAlarm,
                      exitSoundPos,
                      playExitAlarm ? 0.72f : 0.0f,
                      1.0f);

    // 5. Nearest active Sentinel low mechanical growl (3D loop)
    bool hasSentinel = false;
    float bestDist = 22.0f;
    glm::vec3 bestSentinelPos(0.0f);
    float bestAlert = 0.0f;

    if (liveWorld) {
        for (const auto& m : session_.monsters().monsters()) {
            if (!m.active || m.type != MonsterType::Sentinel) {
                continue;
            }
            const float d = distXZ(listenerPlayer.position(), m.pos);
            if (d < bestDist) {
                bestDist = d;
                bestSentinelPos = glm::vec3(m.pos.x, 1.55f, m.pos.z);
                bestAlert = clamp(m.alertIntensity, 0.0f, 1.0f);
                hasSentinel = true;
            }
        }
    }

    if (hasSentinel) {
        const float growlGain = 0.36f + 0.32f * bestAlert;
        const float growlPitch = 0.90f + 0.18f * bestAlert;
        audio_.updateLoop(sentinelGrowlLoop_, true, bestSentinelPos, growlGain, growlPitch);
    } else {
        audio_.updateLoop(sentinelGrowlLoop_, false, zeroPos, 0.0f, 1.0f);
    }
}

void Application::startNewRun(uint64_t seed, Difficulty difficulty, ChallengeMode challengeMode) {
    Logger::setBreadcrumb("Application::startNewRun");
    observeRunOutcome();
    LOG_INFO("GAME", "Starte Einzelspieler-Run: karte=" << difficultyName(difficulty)
             << ", modus=" << challengeModeName(challengeMode) << ", seed=" << seed);
    stopCoopNetworking(true);
    inCoopLobby_ = false;
    audio_.stopAllOneShots();
    session_.startNewRun(seed, difficulty, challengeMode);
    audio_.play2D(SoundId::LoreTapeStatic, 0.34f, 0.96f);
    beginRecordedRun();
    ui_.setTitleSelection(difficulty, seed, challengeMode);
    renderer_.rebuildLevelGeometry(session_.map());
    LOG_INFO("GAME", "Bunker gebaut: " << session_.map().width << "x" << session_.map().height
             << ", Kerne=" << session_.coresRequired()
             << ", Modus=" << challengeModeName(challengeMode)
             << ", LoreClues=" << session_.map().loreClues.size());
    clearPendingInputs();
    syncRelativeMouseMode();
    syncTextInputMode();
}

void Application::startCoopClientRun(uint64_t seed, Difficulty difficulty, ChallengeMode challengeMode) {
    Logger::setBreadcrumb("Application::startCoopClientRun");
    observeRunOutcome();
    const bool resumed = awaitingResync_; // cleared by resetCoopRuntimeSync() below
    coopSeed_ = seed;
    coopDifficulty_ = difficulty;
    coopChallengeMode_ = challengeMode;
    inCoopLobby_ = false;
    lobbyState_.inMatch = true;
    coopStatusText_.clear();
    lanDiscovery_.stop();
    audio_.stopAllOneShots();
    voiceChat_.clearMimicClips();
    resetCoopRuntimeSync();
    peer_.setResumeEnabled(true);

    const int assignedSlot = (peer_.assignedPlayerId() == 0) ? 0 : 1;
    LOG_INFO("COOP", "Starte Co-op Match: slot=" << assignedSlot
             << ", karte=" << difficultyName(difficulty)
             << ", modus=" << challengeModeName(challengeMode)
             << ", seed=" << seed);
    session_.startCoopRun(seed, difficulty, GameMode::CoopClient, assignedSlot, challengeMode);
    if (resumed) {
        session_.skipIntro();
    } else {
        audio_.play2D(SoundId::LoreTapeStatic, 0.34f, 0.96f);
        beginRecordedRun(); // a resumed match is still the same run: never record it twice
    }
    renderer_.rebuildLevelGeometry(session_.map());
    LOG_INFO("COOP", "Co-op Mega-Bunker gebaut: " << session_.map().width << "x" << session_.map().height
             << ", Kerne=" << session_.coresRequired()
             << ", Modus=" << challengeModeName(challengeMode)
             << ", DualConsoles=" << session_.map().dualConsoles.size()
             << ", LoreClues=" << session_.map().loreClues.size());

    clearPendingInputs();
    syncRelativeMouseMode();
    syncTextInputMode();
}

void Application::enterTitleShowcase(uint64_t seed, ChallengeMode challengeMode) {
    observeRunOutcome();
    audio_.stopAllOneShots();
    session_.startTitleShowcase(seed, challengeMode);
    observeRunOutcome(); // Title disarms: leaving mid-run counts as nothing
    renderer_.rebuildLevelGeometry(session_.map());
    clearPendingInputs();
    syncRelativeMouseMode();
    syncTextInputMode();
}

void Application::openCoopLobby(const std::string& statusMsg) {
    inCoopLobby_ = true;
    if (!statusMsg.empty()) {
        coopStatusText_ = statusMsg;
    }
    ui_.setServerJoinAddress(coopJoinAddress_);

    if (!peer_.isConnected() && !lanDiscovery_.isListening()) {
        lanDiscovery_.startListening();
    }

    syncRelativeMouseMode();
    syncTextInputMode();
}

void Application::closeCoopLobby() {
    stopCoopNetworking(true);
    inCoopLobby_ = false;
    coopStatusText_.clear();
    syncTextInputMode();
}

void Application::startClientConnecting(const std::string& address) {
    coopJoinAddress_ = address;
    settings_.lastJoinAddress = address;
    ui_.setServerJoinAddress(coopJoinAddress_);
    coopStatusText_.clear();
    hasLobbyState_ = false;
    hasSyncedLobbyConfig_ = false;
    lobbyState_ = NetLobbyState{};

    const std::string callsign = settings_.playerCallsign.empty() ? "OPERATIVE" : settings_.playerCallsign;
    LOG_INFO("NET", "Verbinde mit Dedicated Server '" << address << "' als '" << callsign << "'...");
    if (!peer_.startClient(address, DEFAULT_COOP_PORT, callsign)) {
        LOG_WARN("NET", "Ungültige Server-Adresse: '" << address << "'");
        coopStatusText_ = "UNGÜLTIGE ADRESSE: " + address;
        prevPeerConnState_ = PeerConnectionState::Disconnected;
        return;
    }
    prevPeerConnState_ = peer_.connectionState();
}

void Application::stopClientConnecting() {
    peer_.disconnect(true);
    prevPeerConnState_ = PeerConnectionState::Disconnected;
    hasLobbyState_ = false;
    hasSyncedLobbyConfig_ = false;
    lobbyState_ = NetLobbyState{};
    coopStatusText_.clear();
    if (inCoopLobby_ && !lanDiscovery_.isListening()) {
        lanDiscovery_.startListening();
    }
    syncTextInputMode();
}

void Application::disconnectCoopToTitle(const std::string& statusMsg, bool openLobby) {
    stopCoopNetworking(true);
    voiceChat_.clearMimicClips();
    resetCoopRuntimeSync();
    enterTitleShowcase(ui_.titleSeed(), ui_.titleChallengeMode());
    if (openLobby) {
        openCoopLobby(statusMsg);
    } else {
        inCoopLobby_ = false;
        coopStatusText_ = statusMsg;
    }
    syncRelativeMouseMode();
    syncTextInputMode();
}

void Application::stopCoopNetworking(bool sendNotice) {
    lanDiscovery_.stop();
    peer_.disconnect(sendNotice);
    prevPeerConnState_ = PeerConnectionState::Disconnected;
    hasLobbyState_ = false;
    hasSyncedLobbyConfig_ = false;
    lobbyState_ = NetLobbyState{};
}

bool Application::isConnectedServerLobby() const noexcept {
    return peer_.isConnected() && !lobbyState_.inMatch;
}

void Application::seedInitialLobbyState() {
    lobbyState_ = NetLobbyState{};
    lobbyState_.difficulty = peer_.lobbyDifficulty();
    lobbyState_.challengeMode = peer_.lobbyChallengeMode();
    lobbyState_.seed = peer_.lobbySeed();
    lobbyState_.inMatch = false;
    lobbyState_.autoRandomSeed = (peer_.lobbySeed() == 0ULL);
    lobbyState_.serverName = peer_.remoteCallsign().empty() ? "SECTOR-NULL-SRV" : peer_.remoteCallsign();

    const int mySlot = (peer_.assignedPlayerId() == 0) ? 0 : 1;
    lobbyState_.slots[mySlot].occupied = true;
    lobbyState_.slots[mySlot].ready = false;
    lobbyState_.slots[mySlot].rttMs = peer_.stats().rttMs;
    lobbyState_.slots[mySlot].callsign = settings_.playerCallsign.empty() ? "OPERATIVE" : settings_.playerCallsign;

    hasLobbyState_ = true;
    hasSyncedLobbyConfig_ = false;
    coopDifficulty_ = clampDifficulty(lobbyState_.difficulty);
    coopChallengeMode_ = clampChallengeMode(lobbyState_.challengeMode);
    coopAutoRandomSeed_ = lobbyState_.autoRandomSeed;
    coopSeed_ = coopAutoRandomSeed_ ? 0ULL : lobbyState_.seed;
    ui_.syncServerLobbyConfig(coopDifficulty_, coopSeed_, coopAutoRandomSeed_, coopChallengeMode_);
}

void Application::applyIncomingLobbyState(const NetLobbyState& incoming) {
    lobbyState_ = incoming;
    hasLobbyState_ = true;

    const bool configChanged =
        !hasSyncedLobbyConfig_ ||
        (incoming.difficulty != lastSyncedLobbyDiff_) ||
        (incoming.challengeMode != lastSyncedLobbyMode_) ||
        (incoming.autoRandomSeed != lastSyncedLobbyAutoRandom_) ||
        (!incoming.autoRandomSeed && incoming.seed != lastSyncedLobbySeed_);

    if (configChanged) {
        lastSyncedLobbyDiff_ = incoming.difficulty;
        lastSyncedLobbyMode_ = incoming.challengeMode;
        lastSyncedLobbyAutoRandom_ = incoming.autoRandomSeed;
        lastSyncedLobbySeed_ = incoming.autoRandomSeed ? 0ULL : incoming.seed;
        hasSyncedLobbyConfig_ = true;

        coopDifficulty_ = clampDifficulty(incoming.difficulty);
        coopChallengeMode_ = clampChallengeMode(incoming.challengeMode);
        coopAutoRandomSeed_ = incoming.autoRandomSeed;
        coopSeed_ = incoming.autoRandomSeed ? 0ULL : incoming.seed;
        ui_.syncServerLobbyConfig(coopDifficulty_, coopSeed_, coopAutoRandomSeed_, coopChallengeMode_);
    }
}

void Application::clearPendingInputs() noexcept {
    pendingMouseDx_ = 0.0f;
    pendingMouseDy_ = 0.0f;
    pendingInteract_ = false;
    pendingFlashlight_ = false;
    pendingGlowstick_ = false;
    pendingRadioPing_ = false;
    pendingDecoy_ = false;
    pendingFlashbang_ = false;
}

void Application::resetCoopRuntimeSync() noexcept {
    netClientInputSeq_ = 0;
    netVoiceSeq_ = 0;
    appliedSnapshotsCount_ = 0;
    receivedRadioPing_ = false;
    clientInputSendAccum_ = 0.0f;
    netPendingClientInputFlags_ = 0;
    awaitingResync_ = false;
    restoreViewFromSnapshot_ = false;
    hasRemoteInterp_ = false;
    interpRemotePos_ = glm::vec3(0.0f);
    interpRemoteYaw_ = 0.0f;
    interpRemotePitch_ = 0.0f;
    prevRemoteWalkieActive_ = false;
    clientFlashlightPredictGrace_ = 0.0f;
    interpMonsters_.clear();
}

void Application::syncRelativeMouseMode() {
    if (window_ == nullptr) {
        return;
    }
    const bool wantRelative = (session_.state() == GameState::Playing);
    if (wantRelative != relativeMouseActive_) {
        SDL_SetWindowRelativeMouseMode(window_, wantRelative);
        relativeMouseActive_ = wantRelative;
        pendingMouseDx_ = 0.0f;
        pendingMouseDy_ = 0.0f;
        if (wantRelative) {
            pad_.suppressHeld(); // e.g. the button that clicked "FORTSETZEN"
            cursorX_ = 0.5f * static_cast<float>(pixelW_);
            cursorY_ = 0.5f * static_cast<float>(pixelH_);
        }
    }
}

void Application::syncTextInputMode() {
    if (window_ == nullptr) {
        return;
    }
    const bool wantText = (session_.state() == GameState::Title) && inCoopLobby_ && !isConnectedServerLobby();
    if (wantText != textInputActive_) {
        if (wantText) {
            textInputActive_ = SDL_StartTextInput(window_);
        } else {
            SDL_StopTextInput(window_);
            textInputActive_ = false;
        }
    }
}

void Application::refreshWindowSizes() {
    if (window_ == nullptr) {
        return;
    }
    int lw = windowW_;
    int lh = windowH_;
    int pw = pixelW_;
    int ph = pixelH_;
    SDL_GetWindowSize(window_, &lw, &lh);
    SDL_GetWindowSizeInPixels(window_, &pw, &ph);
    windowW_ = std::max(1, lw);
    windowH_ = std::max(1, lh);
    pixelW_ = std::max(1, pw);
    pixelH_ = std::max(1, ph);
}

CoopUiState Application::buildCoopUiState() const {
    CoopUiState ui{};
    ui.inCoopLobby = inCoopLobby_;
    ui.connState = peer_.connectionState();
    ui.assignedPlayerId = session_.isCoop()
        ? session_.localPlayerIndex()
        : ((peer_.assignedPlayerId() == 0) ? 0 : 1);
    ui.rttMs = peer_.stats().rttMs;
    ui.statusText = coopStatusText_;
    ui.lanLobbies = lanDiscovery_.lobbies();
    ui.hasLobbyState = hasLobbyState_;
    ui.lobbyState = lobbyState_;
    ui.joinAddress = coopJoinAddress_;
    ui.micAvailable = voiceChat_.isMicAvailable();
    ui.micMuted = settings_.micMuted;
    ui.micLevel = voiceChat_.currentMicLevel();
    ui.localTransmitting = voiceChat_.isTransmitting();
    ui.localWalkieActive = session_.localPlayer().walkieTalkieActive();
    ui.partnerTalking = voiceChat_.isPartnerTalking() || session_.remotePlayer().talking();
    ui.partnerWalkieActive = voiceChat_.isPartnerOnWalkieTalkie() || session_.remotePlayer().walkieTalkieActive();
    ui.mimicStoredClips = voiceChat_.storedMimicClipCount();
    ui.textInputActive = textInputActive_;
    ui.netStats = peer_.stats();
    return ui;
}

void Application::handleUiAction(const UiAction& action) {
    if (action.playClickSound) {
        audio_.play2D(SoundId::UiClick, 0.70f, 1.0f);
    }

    switch (action.type) {
        case UiActionType::None:
            if (!action.joinAddress.empty()) {
                if (action.joinAddress != coopJoinAddress_) {
                    savedJoinAddress_ = action.joinAddress; // edited by the user
                }
                coopJoinAddress_ = action.joinAddress;
                settings_.lastJoinAddress = action.joinAddress;
            }
            break;

        case UiActionType::StartRun:
            startNewRun(action.seed, action.difficulty, action.challengeMode);
            break;

        case UiActionType::Resume:
            session_.setState(GameState::Playing);
            clearPendingInputs();
            syncRelativeMouseMode();
            break;

        case UiActionType::RestartSameSeed:
            startNewRun(session_.seed(), session_.difficulty(), session_.challengeMode());
            break;

        case UiActionType::RestartNewSeed:
            startNewRun(action.seed, session_.difficulty(), session_.challengeMode());
            break;

        case UiActionType::ReturnToTitle:
            inCoopLobby_ = false;
            enterTitleShowcase(ui_.titleSeed(), ui_.titleChallengeMode());
            break;

        case UiActionType::Quit:
            running_ = false;
            break;

        case UiActionType::SettingsChanged:
            settings_.sanitize();
            audio_.setMasterVolume(settings_.masterVolume);
            voiceChat_.setVoiceVolume(settings_.voiceVolume);
            voiceChat_.setMicMuted(settings_.micMuted);
            break;

        case UiActionType::OpenCoopLobby:
            openCoopLobby();
            break;

        case UiActionType::CloseCoopLobby:
            closeCoopLobby();
            break;

        case UiActionType::ClientConnect:
            savedJoinAddress_ = action.joinAddress;
            startClientConnecting(action.joinAddress);
            break;

        case UiActionType::ClientDisconnect:
            stopClientConnecting();
            break;

        case UiActionType::LobbyToggleReady:
            if (peer_.isConnected()) {
                NetLobbyAction act{};
                act.type = NetLobbyActionType::ToggleReady;
                peer_.sendLobbyAction(act);
            }
            break;

        case UiActionType::LobbySetConfig:
            coopDifficulty_ = action.difficulty;
            coopChallengeMode_ = action.challengeMode;
            coopAutoRandomSeed_ = action.autoRandomSeed || (action.seed == 0ULL);
            coopSeed_ = coopAutoRandomSeed_ ? 0ULL : action.seed;
            lastSyncedLobbyDiff_ = static_cast<uint8_t>(coopDifficulty_);
            lastSyncedLobbyMode_ = static_cast<uint8_t>(coopChallengeMode_);
            lastSyncedLobbyAutoRandom_ = coopAutoRandomSeed_;
            lastSyncedLobbySeed_ = coopSeed_;
            hasSyncedLobbyConfig_ = true;
            if (peer_.isConnected()) {
                NetLobbyAction act{};
                act.type = NetLobbyActionType::SetConfig;
                act.difficulty = static_cast<uint8_t>(coopDifficulty_);
                act.challengeMode = static_cast<uint8_t>(coopChallengeMode_);
                act.seed = coopSeed_;
                act.autoRandomSeed = coopAutoRandomSeed_;
                peer_.sendLobbyAction(act);
            }
            break;

        case UiActionType::LobbyRequestStart:
            if (peer_.isConnected()) {
                NetLobbyAction act{};
                act.type = NetLobbyActionType::RequestStart;
                peer_.sendLobbyAction(act);
            }
            break;

        case UiActionType::ReturnToCoopLobby:
            if (peer_.isConnected()) {
                NetLobbyAction act{};
                act.type = NetLobbyActionType::RequestReturnToLobby;
                peer_.sendLobbyAction(act);
            } else {
                disconnectCoopToTitle("", true);
            }
            break;

        case UiActionType::DisconnectToTitle:
            disconnectCoopToTitle("", false);
            break;
    }
}

void Application::pollEvents() {
    SDL_Event event;
    const float mouseScaleX = static_cast<float>(pixelW_) / static_cast<float>(std::max(1, windowW_));
    const float mouseScaleY = static_cast<float>(pixelH_) / static_cast<float>(std::max(1, windowH_));

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) {
            running_ = false;
            break;
        }

        if (event.type == SDL_EVENT_WINDOW_RESIZED ||
            event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
            refreshWindowSizes();
            continue;
        }

        if (GamepadInput::isGamepadEvent(event)) {
            handleGamepadEvent(event);
            continue;
        }

        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            pad_.releaseAll();
        }

        // Keyboard or real mouse use takes over from the gamepad
        if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
            (event.type == SDL_EVENT_MOUSE_MOTION &&
             std::abs(event.motion.xrel) + std::abs(event.motion.yrel) > 1.0f)) {
            gamepadActive_ = false;
        }

        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST && session_.state() == GameState::Playing) {
            session_.setState(GameState::Paused);
            clearPendingInputs();
            syncRelativeMouseMode();
            continue;
        }

        // F3 toggles dev/debug overlay during Playing or Paused
        if (event.type == SDL_EVENT_KEY_DOWN &&
            !event.key.repeat &&
            event.key.scancode == SDL_SCANCODE_F3 &&
            !ui_.isCapturingBinding() &&
            (session_.state() == GameState::Playing || session_.state() == GameState::Paused)) {
            settings_.showDebugOverlay = !settings_.showDebugOverlay;
            audio_.play2D(SoundId::UiClick, 0.55f, settings_.showDebugOverlay ? 1.15f : 0.85f);
            continue;
        }

        const GameState state = session_.state();

        if (state == GameState::Playing) {
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                if (event.key.scancode == SDL_SCANCODE_ESCAPE) {
                    pauseFromInput();
                } else if (session_.isIntroActive()) {
                    const SDL_Scancode sc = event.key.scancode;
                    const InputAction bound = settings_.bindings.actionForKey(static_cast<int>(sc));
                    const bool isSkipKey = (sc == SDL_SCANCODE_SPACE) ||
                                           (sc == SDL_SCANCODE_RETURN) ||
                                           (sc == SDL_SCANCODE_KP_ENTER) ||
                                           (bound == InputAction::Interact);
                    if (isSkipKey) {
                        if (session_.canSkipIntro()) {
                            session_.skipIntro();
                            audio_.play2D(SoundId::UiClick, 0.55f, 1.05f);
                        }
                    } else if (session_.introElapsed() >= 2.0f) {
                        triggerAction(bound);
                    }
                } else {
                    triggerAction(settings_.bindings.actionForKey(static_cast<int>(event.key.scancode)));
                }
            } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
                pendingMouseDx_ += event.motion.xrel;
                pendingMouseDy_ += event.motion.yrel;
            }
        } else if (state == GameState::Title ||
                   state == GameState::Paused ||
                   state == GameState::Dead ||
                   state == GameState::Escaped) {
            const CoopUiState coopUi = buildCoopUiState();
            const UiAction action = ui_.handleEvent(
                event, session_, settings_, pixelW_, pixelH_, mouseScaleX, mouseScaleY, coopUi);
            handleUiAction(action);
        }
    }
}

PlayerInput Application::sampleStepInput(bool consumeTransient) {
    PlayerInput input{};
    if (session_.state() != GameState::Playing) {
        return input;
    }

    const bool introWakeupHold = session_.isIntroActive() && (session_.introElapsed() < 2.0f);
    if (!introWakeupHold) {
        const auto axis = [&](InputAction positive, InputAction negative) {
            return (isActionHeld(positive) ? 1.0f : 0.0f) - (isActionHeld(negative) ? 1.0f : 0.0f);
        };
        const Stick stick = pad_.leftStick();
        const Stick move = clampToUnit(axis(InputAction::Right, InputAction::Left) + stick.x,
                                       axis(InputAction::Forward, InputAction::Back) - stick.y);
        input.right = move.x;
        input.forward = move.y;
        input.sprint = isActionHeld(InputAction::Sprint);
        input.crouch = isActionHeld(InputAction::Crouch);
        if (session_.isCoop()) {
            input.interactHeld = isActionHeld(InputAction::Interact);
            input.walkieTalkieHeld = isActionHeld(InputAction::Walkie);
        }
    } else if (session_.isCoop()) {
        input.walkieTalkieHeld = isActionHeld(InputAction::Walkie);
    }

    if (consumeTransient) {
        const float lookScale = introWakeupHold
            ? lerp(0.38f, 1.0f, smoothstep(0.0f, 2.0f, session_.introElapsed()))
            : 1.0f;
        input.mouseDeltaX = pendingMouseDx_ * lookScale;
        input.mouseDeltaY = pendingMouseDy_ * lookScale;
        input.interactPressed = pendingInteract_;
        input.flashlightPressed = pendingFlashlight_;
        input.glowstickPressed = pendingGlowstick_;
        input.radioPingPressed = pendingRadioPing_;
        input.decoyPressed = pendingDecoy_;
        input.flashbangPressed = pendingFlashbang_;
        clearPendingInputs();
    }

    return input;
}

void Application::processVoiceTick(float dt, bool walkieHeld) {
    if (!peer_.isConnected()) {
        return;
    }

    const std::vector<EncodedVoiceFrame> frames =
        voiceChat_.captureAndEncode(dt, settings_.micThreshold, walkieHeld, false);
    for (const auto& frame : frames) {
        NetVoicePacket vp{};
        vp.seq = ++netVoiceSeq_;
        vp.senderId = static_cast<uint8_t>(
            session_.isCoop() ? session_.localPlayerIndex() : ((peer_.assignedPlayerId() == 0) ? 0 : 1));
        vp.flags = (frame.isWalkieTalkie ? VFLAG_WALKIE_TALKIE : 0u) |
                   (frame.clipCandidate ? VFLAG_CLIP_CANDIDATE : 0u);
        vp.rmsLevel = frame.rmsLevel;
        vp.opusData = frame.opusData;
        peer_.sendVoicePacket(vp);
    }

    const std::vector<NetVoicePacket> incoming = peer_.consumeVoicePackets();
    for (const auto& vp : incoming) {
        const bool isWalkie = (vp.flags & VFLAG_WALKIE_TALKIE) != 0u;
        voiceChat_.receivePartnerVoice(vp.opusData.data(), vp.opusData.size(), isWalkie, vp.rmsLevel);
    }
}

void Application::handlePeerDisconnectIfNeeded() {
    const PeerConnectionState curState = peer_.connectionState();
    const bool wasConnected = (prevPeerConnState_ == PeerConnectionState::Connected);
    const bool nowGone = (curState == PeerConnectionState::Disconnected || curState == PeerConnectionState::TimedOut);

    if (session_.isCoop() && nowGone) {
        const std::string msg = (curState == PeerConnectionState::TimedOut)
            ? (awaitingResync_ ? "WIEDERVERBINDUNG FEHLGESCHLAGEN (TIMEOUT)"
                               : "VERBINDUNG ZUM SERVER GETRENNT (TIMEOUT)")
            : "VERBINDUNG ZUM SERVER GETRENNT";
        disconnectCoopToTitle(msg, true);
        return;
    }

    if (inCoopLobby_ && wasConnected && nowGone) {
        const std::string msg = (curState == PeerConnectionState::TimedOut)
            ? "VERBINDUNG ZUM SERVER GETRENNT (TIMEOUT)"
            : "VERBINDUNG ZUM SERVER GETRENNT";
        LOG_WARN("NET", "Lobby-Verbindung verloren: " << msg);
        stopCoopNetworking(false);
        openCoopLobby(msg);
        return;
    }

    prevPeerConnState_ = curState;
}

void Application::tickCoopLobby(float dt) {
    if (!peer_.isConnected()) {
        if (!lanDiscovery_.isListening()) {
            lanDiscovery_.startListening();
        }
        lanDiscovery_.update(dt);
    }

    peer_.update(dt);

    const PeerConnectionState curState = peer_.connectionState();
    if (curState == PeerConnectionState::Connected && prevPeerConnState_ != PeerConnectionState::Connected) {
        lanDiscovery_.stop();
        coopStatusText_.clear();
        seedInitialLobbyState();
        LOG_INFO("NET", "Mit Server verbunden: '" << lobbyState_.serverName
                 << "' (Slot=" << peer_.assignedPlayerId() << ", RTT=" << peer_.stats().rttMs << "ms)");
    }

    NetLobbyState incomingLobby{};
    if (peer_.takeLatestLobbyState(incomingLobby)) {
        applyIncomingLobbyState(incomingLobby);
    }

    const std::vector<NetReliableEvent> relEvents = peer_.consumeReliableEvents();
    for (const auto& ev : relEvents) {
        if (ev.type == NetReliableEventType::LobbyConfigSync) {
            coopDifficulty_ = clampDifficulty(ev.subType);
            coopChallengeMode_ = clampChallengeMode(ev.modeParam);
            coopSeed_ = ev.param64;
            coopAutoRandomSeed_ = (ev.param64 == 0ULL);
            ui_.syncServerLobbyConfig(coopDifficulty_, coopSeed_, coopAutoRandomSeed_, coopChallengeMode_);
        } else if (ev.type == NetReliableEventType::StartRun) {
            startCoopClientRun(ev.param64, clampDifficulty(ev.subType), clampChallengeMode(ev.modeParam));
            return;
        } else if (ev.type == NetReliableEventType::ReturnToLobby) {
            lobbyState_.inMatch = false;
        } else if (ev.type == NetReliableEventType::Disconnect) {
            coopStatusText_ = "VERBINDUNG ZUM SERVER GETRENNT";
        }
    }

    processVoiceTick(dt, false);
    handlePeerDisconnectIfNeeded();
}

void Application::holdCoopClientForReconnect(float dt) {
    // Drain the microphone silently so no stale audio is sent after the resume.
    (void)voiceChat_.captureAndEncode(dt, settings_.micThreshold, false, true);
    for (Player* pl : {&session_.localPlayer(), &session_.remotePlayer()}) {
        pl->setTalking(false);
        pl->setWalkieTalkieActive(false);
    }
    prevRemoteWalkieActive_ = false;
    netPendingClientInputFlags_ = 0u;

    const int secs = static_cast<int>(std::ceil(peer_.reconnectSecondsRemaining()));
    session_.showStatusBanner(
        peer_.isConnected() ? std::string("VERBUNDEN – SYNCHRONISIERE...")
                            : "VERBINDUNG VERLOREN – VERBINDE NEU (" + std::to_string(secs) + " s)",
        1.0f);
}

void Application::tickCoopClient(float dt, const PlayerInput& localInput) {
    peer_.update(dt);
    if (peer_.connectionState() == PeerConnectionState::Reconnecting) {
        awaitingResync_ = true;
    }

    const std::vector<NetReliableEvent> relEvents = peer_.consumeReliableEvents();
    for (const auto& ev : relEvents) {
        handleClientReliableEvent(ev);
        if (!session_.isCoop()) {
            return;
        }
    }

    NetLobbyState incomingLobby{};
    if (peer_.takeLatestLobbyState(incomingLobby)) {
        applyIncomingLobbyState(incomingLobby);
        if (awaitingResync_ && !incomingLobby.inMatch) {
            // The match ended while we were away: the server took us in as a normal lobby join.
            NetReliableEvent ev{};
            ev.type = NetReliableEventType::ReturnToLobby;
            handleClientReliableEvent(ev);
            coopStatusText_ = "WIEDER VERBUNDEN – MATCH BEENDET";
        }
    }

    handlePeerDisconnectIfNeeded();
    if (!session_.isCoop()) {
        return;
    }
    if (awaitingResync_) {
        holdCoopClientForReconnect(dt); // No movement, prediction or input until StartRun.
        return;
    }

    if (clientFlashlightPredictGrace_ > 0.0f) {
        clientFlashlightPredictGrace_ = std::max(0.0f, clientFlashlightPredictGrace_ - dt);
    }

    const GameState curState = session_.state();
    const bool localPaused = (curState == GameState::Paused);
    const bool matchActive =
        (curState == GameState::Playing) || localPaused || (curState == GameState::Jumpscare);
    const bool walkieHeld = (curState == GameState::Playing) && localInput.walkieTalkieHeld;
    processVoiceTick(dt, walkieHeld);

    if (!matchActive) {
        // On Dead / Escaped screens, still drain final snapshots so end-screen stats stay synced
        NetWorldSnapshot snap{};
        if (peer_.takeLatestSnapshot(snap)) {
            ++appliedSnapshotsCount_;
            applyWorldSnapshotOnClient(snap, session_, false, false);
        }
        return;
    }

    PlayerInput clientLocalInput = (curState == GameState::Playing) ? localInput : PlayerInput{};
    clientLocalInput.voiceLevel = voiceChat_.localSpeechLoudness();

    if (clientLocalInput.flashlightPressed) {
        clientFlashlightPredictGrace_ = 0.16f;
    }

    // Latch edge-triggered flags so 30Hz ClientInput packets NEVER drop a button press
    if (clientLocalInput.interactPressed)   netPendingClientInputFlags_ |= INPUT_INTERACT_PRESSED;
    if (clientLocalInput.flashlightPressed) netPendingClientInputFlags_ |= INPUT_FLASHLIGHT_PRESSED;
    if (clientLocalInput.glowstickPressed)  netPendingClientInputFlags_ |= INPUT_GLOWSTICK_PRESSED;
    if (clientLocalInput.radioPingPressed)  netPendingClientInputFlags_ |= INPUT_RADIO_PING_PRESSED;
    if (clientLocalInput.decoyPressed)      netPendingClientInputFlags_ |= INPUT_DECOY_PRESSED;
    if (clientLocalInput.flashbangPressed)  netPendingClientInputFlags_ |= INPUT_FLASHBANG_PRESSED;

    // Live Co-op Pause: prediction + animations keep ticking with empty movement input
    if (localPaused) {
        session_.setState(GameState::Playing);
    }

    session_.updateCoopClient(dt, clientLocalInput, settings_);

    session_.localPlayer().setTalking(voiceChat_.isTransmitting());
    session_.localPlayer().setWalkieTalkieActive(walkieHeld);

    if (localPaused && session_.state() == GameState::Playing) {
        session_.setState(GameState::Paused);
    }

    // Apply latest authoritative Dedicated Server WorldSnapshot
    NetWorldSnapshot snap{};
    if (peer_.takeLatestSnapshot(snap)) {
        ++appliedSnapshotsCount_;
        applyWorldSnapshotOnClient(snap, session_, localPaused, !restoreViewFromSnapshot_);
    }

    // Smoothly interpolate remote partner & monsters between 25 Hz snapshots
    interpolateClientEntities(dt);

    // Send ClientInput at 30 Hz (or immediately when edge-triggered input occurred!)
    if (curState != GameState::Jumpscare) {
        clientInputSendAccum_ += dt;
        if (clientInputSendAccum_ >= CLIENT_INPUT_INTERVAL_SEC || netPendingClientInputFlags_ != 0u) {
            if (clientInputSendAccum_ >= CLIENT_INPUT_INTERVAL_SEC) {
                clientInputSendAccum_ -= CLIENT_INPUT_INTERVAL_SEC;
            }
            const Player& localPl = session_.localPlayer();
            NetClientInput msg{};
            msg.seq = ++netClientInputSeq_;
            msg.forward = clientLocalInput.forward;
            msg.right = clientLocalInput.right;
            msg.yaw = localPl.yaw();
            msg.pitch = localPl.pitch();
            msg.predX = localPl.position().x;
            msg.predY = localPl.position().y;
            msg.predZ = localPl.position().z;
            msg.voiceLevel = clientLocalInput.voiceLevel;
            msg.flags = netPendingClientInputFlags_;
            if (clientLocalInput.sprint)           msg.flags |= INPUT_SPRINT;
            if (clientLocalInput.crouch)           msg.flags |= INPUT_CROUCH;
            if (clientLocalInput.interactHeld)     msg.flags |= INPUT_INTERACT_HELD;
            if (clientLocalInput.walkieTalkieHeld) msg.flags |= INPUT_WALKIE_HELD;

            peer_.sendClientInput(msg);
            netPendingClientInputFlags_ = 0u;
        }
    }
}

void Application::applyWorldSnapshotOnClient(const NetWorldSnapshot& snap,
                                             GameSession& targetSession,
                                             bool preserveLocalPause,
                                             bool playLocalAudio) {
    if (snap.seed != targetSession.seed() && snap.seed != 0ULL) {
        return;
    }

    targetSession.setCoresCollected(static_cast<int>(snap.coresCollected));
    targetSession.interactables().exitGate().unlocked = (snap.exitUnlocked != 0u);
    targetSession.interactables().exitGate().openAmount = clamp(snap.exitOpenAmount, 0.0f, 1.0f);
    targetSession.interactables().exitGate().alarmActive =
        (snap.exitUnlocked != 0u) || (snap.coresCollected >= snap.coresRequired);

    if (std::abs(targetSession.elapsedTime() - snap.elapsedTime) > 0.35f) {
        targetSession.setElapsedTime(snap.elapsedTime);
    }

    const GameState snapState = clampGameState(snap.gameState);
    if (snapState == GameState::Dead || snapState == GameState::Escaped || snapState == GameState::Jumpscare) {
        targetSession.setState(snapState);
    } else if (snapState == GameState::Playing && !preserveLocalPause &&
               targetSession.state() != GameState::Dead &&
               targetSession.state() != GameState::Escaped) {
        targetSession.setState(GameState::Playing);
    }

    // Clear locker occupancy before syncing both players
    for (auto& locker : targetSession.interactables().lockers()) {
        locker.occupied = false;
    }

    const int localIdx = targetSession.localPlayerIndex();
    const int remoteIdx = targetSession.remotePlayerIndex();

    // 1. Remote partner player (symmetric: works whether local is Slot 0 or Slot 1!)
    {
        const NetPlayerState& ns = snap.players[remoteIdx];
        Player& remotePl = targetSession.player(remoteIdx);
        const glm::vec3 targetPos(ns.posX, ns.posY, ns.posZ);
        const bool snapDirect = !hasRemoteInterp_ || (distXZ(remotePl.position(), targetPos) > 4.0f);

        interpRemotePos_ = targetPos;
        interpRemoteYaw_ = ns.yaw;
        interpRemotePitch_ = ns.pitch;
        hasRemoteInterp_ = true;

        const bool remoteWalkie = (ns.flags & PFLAG_WALKIE_ACTIVE) != 0u;
        if (playLocalAudio && remoteWalkie != prevRemoteWalkieActive_) {
            audio_.play2D(remoteWalkie ? SoundId::RadioClickOn : SoundId::RadioClickOff, 0.60f, 0.94f);
        }
        prevRemoteWalkieActive_ = remoteWalkie;

        remotePl.setNetworkState(
            snapDirect ? targetPos : remotePl.position(),
            snapDirect ? ns.yaw : remotePl.yaw(),
            snapDirect ? ns.pitch : remotePl.pitch(),
            ns.eyeHeight,
            clampLifeState(ns.lifeState),
            ns.downedTimer,
            ns.reviveProgress,
            ns.battery,
            ns.stamina,
            ns.flashlightFlicker,
            static_cast<int>(ns.glowsticks),
            (ns.flags & PFLAG_FLASHLIGHT) != 0u,
            (ns.flags & PFLAG_CROUCHING) != 0u,
            (ns.flags & PFLAG_SPRINTING) != 0u,
            (ns.flags & PFLAG_IN_LOCKER) != 0u,
            static_cast<int>(ns.activeLockerId),
            (ns.flags & PFLAG_HEAVY_BREATHING) != 0u,
            remoteWalkie,
            (ns.flags & PFLAG_TALKING) != 0u,
            (ns.flags & PFLAG_EXHAUSTED) != 0u,
            false);
        remotePl.setThrowables(ns.decoys, ns.flashbangs);
        targetSession.setPlayerFearLevel(remoteIdx, ns.fearLevel);

        if (remotePl.inLocker()) {
            if (LockerRuntime* lk = targetSession.interactables().getLocker(remotePl.activeLockerId())) {
                lk->occupied = true;
            }
        }
    }

    // 2. Local Client player (Slot 0 or Slot 1) with smooth drift reconciliation (> 0.35m)
    {
        const NetPlayerState& ns = snap.players[localIdx];
        Player& localPl = targetSession.player(localIdx);
        const glm::vec3 serverPos(ns.posX, ns.posY, ns.posZ);
        const PlayerLifeState serverLife = clampLifeState(ns.lifeState);
        const bool serverInLocker = (ns.flags & PFLAG_IN_LOCKER) != 0u;

        const float drift = distXZ(localPl.position(), serverPos);
        const bool forceOrReconcile =
            (drift > 0.35f) || (localPl.lifeState() != serverLife) || (localPl.inLocker() != serverInLocker);
        const glm::vec3 reconcileTarget = forceOrReconcile ? serverPos : localPl.position();

        bool flashVal = (ns.flags & PFLAG_FLASHLIGHT) != 0u;
        if (clientFlashlightPredictGrace_ > 0.0f &&
            (ns.battery > 0.0f || targetSession.balanceProfile().emergencyLightIntensity > 0.0f) &&
            !serverInLocker &&
            serverLife != PlayerLifeState::DeadSpectator) {
            flashVal = localPl.flashlightOn();
        }

        localPl.setNetworkState(
            reconcileTarget,
            localPl.yaw(),
            localPl.pitch(),
            localPl.eyeHeight(),
            serverLife,
            ns.downedTimer,
            ns.reviveProgress,
            ns.battery,
            ns.stamina,
            ns.flashlightFlicker,
            static_cast<int>(ns.glowsticks),
            flashVal,
            localPl.isCrouching(),
            localPl.isSprinting(),
            serverInLocker,
            static_cast<int>(ns.activeLockerId),
            (ns.flags & PFLAG_HEAVY_BREATHING) != 0u,
            localPl.walkieTalkieActive(),
            localPl.talking(),
            (ns.flags & PFLAG_EXHAUSTED) != 0u,
            true,
            1.25f);
        localPl.setThrowables(ns.decoys, ns.flashbangs);
        targetSession.setPlayerFearLevel(localIdx, ns.fearLevel);
        if (restoreViewFromSnapshot_) {
            localPl.setPosition(serverPos);
            localPl.setYawPitch(ns.yaw, ns.pitch);
            restoreViewFromSnapshot_ = false;
        }

        if (localPl.inLocker()) {
            if (LockerRuntime* lk = targetSession.interactables().getLocker(localPl.activeLockerId())) {
                lk->occupied = true;
            }
        }
    }

    // 3. Doors & Supply Vaults
    const glm::vec3 localPos = targetSession.localPlayer().position();
    for (const auto& nd : snap.doors) {
        DoorRuntime* d = targetSession.interactables().getDoor(static_cast<int>(nd.id));
        if (d == nullptr) {
            continue;
        }
        const DoorState prevState = d->state;
        const DoorState nextState =
            clampDoorState(static_cast<uint8_t>(nd.state & ~DOOR_STATE_JAMMED_BIT));
        d->jamTimer = (nd.state & DOOR_STATE_JAMMED_BIT) != 0u ? 1.0f : 0.0f; // refreshed every snapshot
        d->state = nextState;
        d->openAmount = clamp(nd.openAmount, 0.0f, 1.0f);
        d->forceProgress = clamp(nd.forceProgress, 0.0f, 1.0f);
        if (d->isVaultDoor && (nextState != DoorState::Closed || d->openAmount > 0.05f)) {
            d->vaultUnlocked = true;
        }
        if (playLocalAudio && !d->isVaultDoor && prevState != nextState && distXZ(localPos, d->worldPos) < 24.0f) {
            if (nextState == DoorState::Opening) {
                audio_.play3D(SoundId::DoorOpen, d->worldPos, 0.80f, 1.0f, 3.0f, 24.0f, true);
            } else if (nextState == DoorState::Closing) {
                audio_.play3D(SoundId::DoorSlam, d->worldPos, 0.80f, 1.0f, 3.0f, 24.0f, true);
            } else if (nextState == DoorState::BeingForced) {
                audio_.play3D(SoundId::DoorBash, d->worldPos, 0.88f, 1.0f, 3.5f, 28.0f, true);
            }
        }
    }

    // 4. Dual Consoles
    for (const auto& nc : snap.dualConsoles) {
        DualConsoleRuntime* c = targetSession.interactables().getDualConsole(static_cast<int>(nc.id));
        if (c == nullptr) {
            continue;
        }
        const bool wasActive = c->consoleAActive || c->consoleBActive;
        c->unlocked = (nc.flags & CFLAG_UNLOCKED) != 0u;
        c->consoleAActive = (nc.flags & CFLAG_A_ACTIVE) != 0u;
        c->consoleBActive = (nc.flags & CFLAG_B_ACTIVE) != 0u;
        c->soloOverrideActive = (nc.flags & CFLAG_SOLO_ACTIVE) != 0u;
        c->syncTimer = nc.syncTimer;
        c->soloProgress = clamp(nc.soloProgress, 0.0f, 1.0f);

        if (playLocalAudio && !wasActive && (c->consoleAActive || c->consoleBActive) && !c->unlocked) {
            const glm::vec3 cPos = c->consoleAActive ? c->posA : c->posB;
            audio_.play3D(SoundId::DualConsoleLock, cPos, 0.85f, 1.0f, 3.5f, 26.0f, true);
        }
    }

    // 5. Pickups bitmask
    auto& pickups = targetSession.interactables().pickups();
    for (std::size_t i = 0; i < pickups.size(); ++i) {
        const std::size_t byteIdx = i >> 3u;
        if (byteIdx >= snap.pickupCollectedBits.size()) {
            break;
        }
        const bool nowCollected = (snap.pickupCollectedBits[byteIdx] & static_cast<uint8_t>(1u << (i & 7u))) != 0u;
        if (nowCollected && !pickups[i].collected && playLocalAudio) {
            if (pickups[i].type == ItemType::Battery && distXZ(localPos, pickups[i].worldPos) < 3.2f) {
                audio_.play2D(SoundId::ItemPickup, 0.85f, 1.05f);
                const int chargePct = static_cast<int>(std::round(targetSession.balanceProfile().batteryPickupPercent));
                targetSession.showStatusBanner("BATTERIE AUFGENOMMEN (+" + std::to_string(chargePct) + "%)", 2.5f);
            } else if (pickups[i].type == ItemType::GlowstickPack && distXZ(localPos, pickups[i].worldPos) < 3.2f) {
                audio_.play2D(SoundId::ItemPickup, 0.85f, 1.15f);
                targetSession.showStatusBanner("KNICKLICHT-PACK AUFGENOMMEN (+3)", 2.5f);
            } else if (pickups[i].type == ItemType::NoiseDecoy && distXZ(localPos, pickups[i].worldPos) < 3.2f) {
                audio_.play2D(SoundId::ItemPickup, 0.85f, 0.95f);
                targetSession.showStatusBanner("GERÄUSCHKÖDER AUFGENOMMEN", 2.5f);
            } else if (pickups[i].type == ItemType::Flashbang && distXZ(localPos, pickups[i].worldPos) < 3.2f) {
                audio_.play2D(SoundId::ItemPickup, 0.85f, 0.90f);
                targetSession.showStatusBanner("BLENDGRANATE AUFGENOMMEN", 2.5f);
            }
        }
        pickups[i].collected = nowCollected;
    }

    // 6. Glowsticks sync
    {
        auto& glows = targetSession.interactables().glowsticks();
        std::unordered_set<uint16_t> prevIds;
        prevIds.reserve(glows.size());
        for (const auto& g : glows) {
            prevIds.insert(g.id);
        }

        std::vector<GlowstickRuntime> synced;
        synced.reserve(snap.glowsticks.size());
        for (const auto& ng : snap.glowsticks) {
            GlowstickRuntime g{};
            g.id = ng.id;
            g.pos = glm::vec3(ng.posX, ng.posY, ng.posZ);
            g.vel = glm::vec3(0.0f);
            g.color = glm::vec3(ng.r, ng.g, ng.b);
            g.age = ng.age;
            g.settled = (ng.flags & GFLAG_SETTLED) != 0u;
            g.isFakeMimic = (ng.flags & GFLAG_FAKE_MIMIC) != 0u;
            if ((ng.flags & GFLAG_DECOY) != 0u) {
                g.kind = ProjectileKind::Decoy;
            } else if ((ng.flags & GFLAG_FLASHBANG) != 0u) {
                g.kind = ProjectileKind::Flashbang;
            }
            synced.push_back(g);

            if (playLocalAudio && g.kind == ProjectileKind::Glowstick && prevIds.find(ng.id) == prevIds.end()) {
                const float d = distXZ(localPos, g.pos);
                if (d < 3.0f && !g.isFakeMimic) {
                    audio_.play2D(SoundId::GlowstickSnap, 0.80f, 1.0f);
                } else if (d < 22.0f) {
                    audio_.play3D(SoundId::GlowstickSnap, g.pos, 0.65f, 0.98f, 2.5f, 20.0f, true);
                }
            }
        }
        // A flashbang that vanished after its fuse has detonated on the server.
        for (const auto& old : glows) {
            if (!playLocalAudio || old.kind != ProjectileKind::Flashbang || old.age < 0.8f ||
                std::any_of(synced.begin(), synced.end(),
                            [&old](const GlowstickRuntime& g) { return g.id == old.id; })) {
                continue;
            }
            audio_.play3D(SoundId::FlashbangBang, old.pos, 1.0f, 1.0f, 6.0f, 45.0f, true);
            targetSession.applyFlashbangGlare(old.pos);
        }
        glows.swap(synced);
    }

    // 6b. Random event
    RandomEventState event;
    event.type = static_cast<RandomEventType>(snap.eventType <= 3u ? snap.eventType : 0u);
    event.sector = static_cast<SectorId>(snap.eventSector & 3u);
    event.remaining = snap.eventRemaining;
    event.pos = glm::vec3(snap.eventX, 2.2f, snap.eventZ);
    targetSession.syncRandomEvent(event);

    // 7. Monsters sync (targets stored for smooth 60 Hz interpolation)
    if (interpMonsters_.size() < targetSession.monsters().monsters().size()) {
        interpMonsters_.resize(targetSession.monsters().monsters().size());
    }
    for (const auto& nm : snap.monsters) {
        auto& list = targetSession.monsters().monsters();
        for (std::size_t idx = 0; idx < list.size(); ++idx) {
            Monster& m = list[idx];
            if (m.id != static_cast<int>(nm.id)) {
                continue;
            }
            const bool wasActive = m.active;
            const MonsterState prevMState = m.state;
            m.type = clampMonsterType(nm.type);
            m.state = clampMonsterState(nm.state);
            m.active = (nm.flags & MFLAG_ACTIVE) != 0u;
            m.mimicDisguised = (nm.flags & MFLAG_MIMIC_DISGUISED) != 0u;
            m.mimicFlashlightOn = (nm.flags & MFLAG_MIMIC_FLASHLIGHT) != 0u;
            m.alertIntensity = nm.alertIntensity;
            m.headTwitch = nm.headTwitch;
            m.mimicRevealProgress = nm.mimicRevealProgress;

            const glm::vec3 targetPos(nm.posX, nm.posY, nm.posZ);
            if (!wasActive || !interpMonsters_[idx].valid || distXZ(m.pos, targetPos) > 5.0f) {
                m.pos = targetPos;
                m.yaw = nm.yaw;
                m.animPhase = nm.animPhase;
            }
            interpMonsters_[idx].id = m.id;
            interpMonsters_[idx].pos = targetPos;
            interpMonsters_[idx].yaw = nm.yaw;
            interpMonsters_[idx].animPhase = nm.animPhase;
            interpMonsters_[idx].valid = m.active;

            if (playLocalAudio && m.active && prevMState != MonsterState::MimicReveal &&
                m.state == MonsterState::MimicReveal) {
                audio_.play3D(SoundId::ListenerShriek, glm::vec3(m.pos.x, 1.65f, m.pos.z), 0.95f, 0.88f, 4.0f, 34.0f, true);
                audio_.play3D(SoundId::SentinelAlert, glm::vec3(m.pos.x, 1.65f, m.pos.z), 0.85f, 0.78f, 4.0f, 34.0f, true);
            }
            break;
        }
    }
}

void Application::interpolateClientEntities(float dt) {
    if (hasRemoteInterp_) {
        Player& remotePl = session_.remotePlayer();
        const float posAlpha = clamp(dt * 16.0f, 0.0f, 1.0f);
        const glm::vec3 nextPos = lerp(remotePl.position(), interpRemotePos_, posAlpha);
        remotePl.setPosition(nextPos);
        remotePl.setYawPitch(lerpAngle(remotePl.yaw(), interpRemoteYaw_, posAlpha),
                             lerp(remotePl.pitch(), interpRemotePitch_, posAlpha));
    }

    auto& monsters = session_.monsters().monsters();
    const float mAlpha = clamp(dt * 14.0f, 0.0f, 1.0f);
    for (std::size_t idx = 0; idx < monsters.size() && idx < interpMonsters_.size(); ++idx) {
        if (!monsters[idx].active || !interpMonsters_[idx].valid) {
            continue;
        }
        monsters[idx].pos = lerp(monsters[idx].pos, interpMonsters_[idx].pos, mAlpha);
        monsters[idx].yaw = lerpAngle(monsters[idx].yaw, interpMonsters_[idx].yaw, mAlpha);
        monsters[idx].animPhase = lerp(monsters[idx].animPhase, interpMonsters_[idx].animPhase, mAlpha);
    }
}

void Application::handleClientReliableEvent(const NetReliableEvent& ev) {
    const int localIdx = session_.localPlayerIndex();
    const uint8_t localId = static_cast<uint8_t>(localIdx);

    switch (ev.type) {
        case NetReliableEventType::LobbyConfigSync:
            coopDifficulty_ = clampDifficulty(ev.subType);
            coopChallengeMode_ = clampChallengeMode(ev.modeParam);
            coopSeed_ = ev.param64;
            coopAutoRandomSeed_ = (ev.param64 == 0ULL);
            ui_.syncServerLobbyConfig(coopDifficulty_, coopSeed_, coopAutoRandomSeed_, coopChallengeMode_);
            break;

        case NetReliableEventType::StartRun: {
            const bool resumed = awaitingResync_;
            const bool wasPaused = (session_.state() == GameState::Paused);
            startCoopClientRun(ev.param64, clampDifficulty(ev.subType), clampChallengeMode(ev.modeParam));
            if (resumed) {
                restoreViewFromSnapshot_ = true;
                session_.skipIntro();
                session_.showStatusBanner("WIEDER VERBUNDEN", 3.5f);
                if (wasPaused) {
                    session_.setState(GameState::Paused);
                    syncRelativeMouseMode();
                }
            }
            break;
        }

        case NetReliableEventType::RadioPing: {
            const SectorId sec = static_cast<SectorId>(std::min<uint64_t>(ev.param64, 3ULL));
            session_.notifyRadioPing(sec, false);
            receivedRadioPing_ = true;
            audio_.play3D(SoundId::RadioPing, glm::vec3(ev.x, ev.y + 1.5f, ev.z), 0.90f, 1.0f, 4.0f, 36.0f, true);
            audio_.play2D(SoundId::RadioPing, (ev.actorId == localId) ? 0.50f : 0.62f,
                          (ev.actorId == localId) ? 1.04f : 0.96f);
            break;
        }

        case NetReliableEventType::MimicFakePing: {
            const SectorId sec = static_cast<SectorId>(std::min<uint64_t>(ev.param64, 3ULL));
            session_.notifyRadioPing(sec, true);
            const float headY = (ev.y > 0.5f) ? ev.y : (ev.y + 1.55f);
            audio_.play3D(SoundId::MimicFakePing, glm::vec3(ev.x, headY, ev.z), 0.85f, 1.0f, 4.0f, 34.0f, true);
            audio_.play2D(SoundId::MimicFakePing, 0.58f, 0.96f);
            break;
        }

        case NetReliableEventType::MimicVoiceReplay: {
            const float headY = (ev.y > 0.5f) ? ev.y : (ev.y + 1.55f);
            const glm::vec3 pos(ev.x, headY, ev.z);
            if (!voiceChat_.triggerMimicVoiceReplay(pos, static_cast<uint32_t>(ev.param64))) {
                audio_.play3D(SoundId::MimicStaticVoice, pos, 0.88f, 1.0f, 3.0f, 26.0f, true);
            }
            break;
        }

        case NetReliableEventType::PlayerDowned: {
            const int downedSecs = static_cast<int>(std::round(session_.balanceProfile().downedDuration));
            if (ev.actorId == localId) {
                session_.showStatusBanner(
                    "SCHWER VERLETZT! WARTE AUF PARTNER-WIEDERBELEBUNG (" +
                        std::to_string(downedSecs) + "s)!",
                    5.0f);
            } else {
                if (session_.balanceProfile().showDownedSectorHint) {
                    const SectorId downedSec = static_cast<SectorId>(std::min<uint64_t>(ev.param64, 3ULL));
                    session_.showStatusBanner(
                        "PARTNER AM BODEN IN " + std::string(sectorLabel(downedSec)) +
                            "! RETTE IHN (" + std::to_string(downedSecs) + "s)!",
                        6.0f);
                } else {
                    session_.showStatusBanner(
                        "PARTNER AM BODEN! RETTE IHN INNERHALB VON " +
                            std::to_string(downedSecs) + "s!",
                        5.0f);
                }
                audio_.play3D(SoundId::DistressBeep, glm::vec3(ev.x, ev.y + 0.5f, ev.z), 0.90f, 1.0f, 3.5f, 28.0f, true);
            }
            break;
        }

        case NetReliableEventType::PlayerRevived:
            audio_.play2D(SoundId::ReviveComplete, 0.92f, 1.0f);
            session_.showStatusBanner((ev.targetId == localIdx) ? "DU WURDEST WIEDERBELEBT!" : "PARTNER WIEDERBELEBT!", 3.5f);
            break;

        case NetReliableEventType::PlayerDied:
            session_.showStatusBanner(
                (ev.actorId == localId)
                    ? "VERBLUTET – SPECTATOR-KAMERA AKTIV"
                    : "PARTNER VERBLUTET – SOLO-NOTFALL-OVERRIDE AKTIV!",
                4.5f);
            break;

        case NetReliableEventType::CoreCollected: {
            audio_.play2D(SoundId::CorePickup, 0.95f, 1.0f);
            const int count = static_cast<int>(ev.param64);
            session_.setCoresCollected(count);
            if (count >= session_.coresRequired()) {
                session_.interactables().exitGate().alarmActive = true;
                audio_.play2D(SoundId::ExitAlarm, 0.72f, 1.0f);
                session_.showStatusBanner(
                    "ALLE ENERGIEKERNE GESAMMELT – AKTIVIERT BEIDE AUSGANGS-KONSOLEN!", 6.0f);
            } else {
                session_.showStatusBanner(
                    "ENERGIEKERN GESAMMELT (" + std::to_string(count) + "/" +
                        std::to_string(session_.coresRequired()) + ")",
                    3.5f);
            }
            break;
        }

        case NetReliableEventType::VaultOpened:
            audio_.play2D(SoundId::DualConsoleLock, 0.85f, 1.05f);
            audio_.play3D(SoundId::VaultOpen, glm::vec3(ev.x, ev.y + 1.5f, ev.z), 0.95f, 1.0f, 4.0f, 34.0f, true);
            session_.showStatusBanner("CO-OP VORRATSKAMMER GEÖFFNET!", 4.5f);
            break;

        case NetReliableEventType::ExitUnlocked:
            session_.interactables().exitGate().unlocked = true;
            session_.interactables().exitGate().alarmActive = true;
            audio_.play2D(SoundId::DualConsoleLock, 0.95f, 1.10f);
            audio_.play2D(SoundId::ExitAlarm, 0.80f, 1.0f);
            session_.showStatusBanner("AUSGANGS-LUFTSCHLEUSE ENTSPERRT – ALLE ZUM AUSGANG!", 6.0f);
            break;

        case NetReliableEventType::JumpscareTrigger:
            if (ev.actorId == localId) {
                session_.triggerLocalCoopJumpscare(
                    static_cast<int>(ev.targetId),
                    clampMonsterType(static_cast<uint8_t>(ev.param64)),
                    ev.text);
            }
            break;

        case NetReliableEventType::GameEnded:
            LOG_INFO("COOP", "Match beendet: escaped=" << (ev.param64 == 1ULL ? "JA" : "NEIN")
                     << (ev.text.empty() ? "" : (" | Grund: " + ev.text)));
            if (ev.param64 == 1ULL) {
                session_.setState(GameState::Escaped);
                audio_.play2D(SoundId::CorePickup, 0.90f, 1.25f);
                session_.showStatusBanner("LUFTSCHLEUSE PASSIERT – CO-OP FLUCHT GELUNGEN!", 5.0f);
            } else {
                if (!ev.text.empty()) {
                    session_.setDeathCause(ev.text);
                }
                session_.setState(GameState::Dead);
            }
            syncRelativeMouseMode();
            break;

        case NetReliableEventType::ReturnToLobby:
            LOG_INFO("COOP", "Server wechselt zurück in die Lobby.");
            peer_.setResumeEnabled(false);
            awaitingResync_ = false;
            enterTitleShowcase(ui_.titleSeed(), ui_.titleChallengeMode());
            inCoopLobby_ = true;
            lobbyState_.inMatch = false;
            lobbyState_.slots[0].ready = false;
            lobbyState_.slots[1].ready = false;
            coopStatusText_ = "ZURÜCK IN DER SERVER-LOBBY";
            syncRelativeMouseMode();
            syncTextInputMode();
            break;

        case NetReliableEventType::Disconnect:
            LOG_WARN("NET", "Server hat Disconnect-Signal gesendet.");
            disconnectCoopToTitle("VERBINDUNG ZUM SERVER GETRENNT", true);
            break;
    }
}

void Application::renderCurrentFrame(float renderDt) {
    renderer_.renderFrame(session_, settings_, pixelW_, pixelH_, renderDt);
    const CoopUiState coopUi = buildCoopUiState();
    ui_.render(session_,
               settings_,
               pixelW_,
               pixelH_,
               smoothedFps_,
               renderer_.lastActivePointLightCount(),
               coopUi);
}

bool Application::captureFramebufferBmp(const std::string& filePath) const {
    if (pixelW_ <= 0 || pixelH_ <= 0) {
        return false;
    }

    glFinish();
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);

    const std::size_t rowBytes = static_cast<std::size_t>(pixelW_) * 4u;
    std::vector<uint8_t> raw(rowBytes * static_cast<std::size_t>(pixelH_));
    glReadPixels(0, 0, pixelW_, pixelH_, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());

    if (!checkNoGlErrors("captureFramebufferBmp")) {
        return false;
    }

    std::vector<uint8_t> flipped(raw.size());
    for (int y = 0; y < pixelH_; ++y) {
        const std::size_t srcRow = static_cast<std::size_t>(pixelH_ - 1 - y) * rowBytes;
        const std::size_t dstRow = static_cast<std::size_t>(y) * rowBytes;
        std::memcpy(flipped.data() + dstRow, raw.data() + srcRow, rowBytes);
    }

    SDL_Surface* surface = SDL_CreateSurfaceFrom(
        pixelW_,
        pixelH_,
        SDL_PIXELFORMAT_RGBA32,
        flipped.data(),
        static_cast<int>(rowBytes));
    if (surface == nullptr) {
        std::cerr << "[App] SDL_CreateSurfaceFrom failed: " << SDL_GetError() << '\n';
        return false;
    }

    const bool saved = SDL_SaveBMP(surface, filePath.c_str());
    SDL_DestroySurface(surface);

    if (!saved) {
        std::cerr << "[App] SDL_SaveBMP(" << filePath << ") failed: " << SDL_GetError() << '\n';
        return false;
    }
    return true;
}

int Application::run() {
    if (!initialized_) {
        return 1;
    }

    Uint64 lastTicksNs = SDL_GetTicksNS();
    float accumulator = 0.0f;

    while (running_) {
        const Uint64 nowTicksNs = SDL_GetTicksNS();
        const float rawDt = static_cast<float>(nowTicksNs - lastTicksNs) * 1e-9f;
        lastTicksNs = nowTicksNs;

        if (rawDt > 1e-5f) {
            const float instantFps = clamp(1.0f / rawDt, 1.0f, 999.0f);
            smoothedFps_ = lerp(smoothedFps_, instantFps, 0.10f);
        }

        const float frameDt = clamp(rawDt, 0.0f, MAX_FRAME_DT);

        Logger::setBreadcrumb("Application::run -> pollEvents");
        pollEvents();
        if (!running_) {
            break;
        }

        updateGamepad(frameDt);
        saveDebounce_ += frameDt;
        if (saveDebounce_ >= 1.0f) {
            saveDebounce_ = 0.0f;
            savePersistentDataIfChanged();
        }

        accumulator += frameDt;
        bool consumedTransient = false;
        int steps = 0;
        constexpr int kMaxStepsPerFrame = 4;

        while (accumulator >= FIXED_DT && steps < kMaxStepsPerFrame) {
            const PlayerInput stepInput = sampleStepInput(!consumedTransient);
            consumedTransient = true;

            if (session_.state() == GameState::Title) {
                Logger::setBreadcrumb("Application::run -> titleUpdate");
                session_.update(FIXED_DT, stepInput, settings_);
                if (inCoopLobby_) {
                    Logger::setBreadcrumb("Application::run -> tickCoopLobby");
                    tickCoopLobby(FIXED_DT);
                }
            } else if (session_.isCoop()) {
                Logger::setBreadcrumb("Application::run -> tickCoopClient");
                tickCoopClient(FIXED_DT, stepInput);
            } else {
                Logger::setBreadcrumb("Application::run -> spUpdate");
                session_.update(FIXED_DT, stepInput, settings_);
            }

            observeRunOutcome();

            Logger::setBreadcrumb("Application::run -> uiUpdate");
            ui_.update(FIXED_DT, session_);
            syncRelativeMouseMode();
            syncTextInputMode();
            Logger::setBreadcrumb("Application::run -> updateAudioBridge");
            updateAudioBridge(FIXED_DT);

            accumulator -= FIXED_DT;
            ++steps;
        }

        if (steps == 0) {
            Logger::setBreadcrumb("Application::run -> updateAudioBridge(idle)");
            updateAudioBridge(frameDt);
        }

        Logger::setBreadcrumb("Application::run -> renderCurrentFrame");
        renderCurrentFrame(frameDt);
        Logger::setBreadcrumb("Application::run -> SDL_GL_SwapWindow");
        SDL_GL_SwapWindow(window_);
    }

    return 0;
}

int Application::runSmokeTest(const ApplicationConfig& config) {
    if (!initialized_) {
        return 1;
    }

    while (glGetError() != GL_NO_ERROR) {}

    bool captureEnabled = !config.captureDir.empty();
    if (captureEnabled) {
        std::error_code ec;
        std::filesystem::create_directories(config.captureDir, ec);
        if (ec) {
            std::cerr << "[SmokeTest] Failed to create capture dir '" << config.captureDir
                      << "': " << ec.message() << '\n';
            return 1;
        }
    }

    // 1. Title screen showcase frame
    const uint64_t smokeSeed = config.hasCustomSeed ? config.initialSeed : 42ULL;
    const Difficulty smokeDiff = config.hasCustomDifficulty ? config.initialDifficulty : Difficulty::Medium;
    const ChallengeMode smokeMode = config.hasCustomChallengeMode ? config.initialChallengeMode : DEFAULT_CHALLENGE_MODE;

    inCoopLobby_ = false;
    ui_.setTitleSelection(smokeDiff, smokeSeed, smokeMode);
    enterTitleShowcase(smokeSeed, smokeMode);

    const PlayerInput idleInput{};
    session_.update(FIXED_DT, idleInput, settings_);
    ui_.update(FIXED_DT, session_);
    updateAudioBridge(FIXED_DT);

    renderCurrentFrame(FIXED_DT);
    if (!checkNoGlErrors("smoke-test title frame")) {
        return 1;
    }

    if (captureEnabled) {
        const std::string titlePath =
            (std::filesystem::path(config.captureDir) / "title.bmp").string();
        if (!captureFramebufferBmp(titlePath)) {
            return 1;
        }
    }
    SDL_GL_SwapWindow(window_);

    // 2. Real gameplay run (default Medium / Normal, seed 42): capture VHS intro, then skip & run 15 gameplay frames
    startNewRun(smokeSeed, smokeDiff, smokeMode);
    if (session_.state() != GameState::Playing) {
        std::cerr << "[SmokeTest] Expected GameState::Playing after startNewRun.\n";
        return 1;
    }
    if (!session_.isIntroActive()) {
        std::cerr << "[SmokeTest] Expected run intro to be active immediately after startNewRun.\n";
        return 1;
    }

    // Step ~2.9s so all 3 cryptic intro lines + letterbox + skip prompt are visible in intro.bmp
    for (int f = 0; f < 174; ++f) {
        session_.update(FIXED_DT, idleInput, settings_);
        ui_.update(FIXED_DT, session_);
    }
    updateAudioBridge(FIXED_DT);
    renderCurrentFrame(FIXED_DT);
    if (!checkNoGlErrors("smoke-test intro frame")) {
        return 1;
    }
    if (captureEnabled) {
        const std::string introPath =
            (std::filesystem::path(config.captureDir) / "intro.bmp").string();
        if (!captureFramebufferBmp(introPath)) {
            return 1;
        }
    }
    SDL_GL_SwapWindow(window_);

    session_.skipIntro();
    if (session_.isIntroActive()) {
        std::cerr << "[SmokeTest] Expected skipIntro() to clear active run intro.\n";
        return 1;
    }

    const int initialGlowsticks = session_.player().glowsticks();

    for (int frame = 0; frame < 15; ++frame) {
        SDL_PumpEvents();

        PlayerInput simInput{};
        simInput.forward = 1.0f;
        simInput.mouseDeltaX = (frame >= 5 && frame < 10) ? 4.0f : 0.0f;
        if (frame == 4) {
            simInput.glowstickPressed = true;
        }
        if (frame == 8) {
            simInput.flashlightPressed = true;
        }
        if (frame == 11) {
            simInput.flashlightPressed = true;
        }

        session_.update(FIXED_DT, simInput, settings_);
        ui_.update(FIXED_DT, session_);
        updateAudioBridge(FIXED_DT);

        renderCurrentFrame(FIXED_DT);
        if (!checkNoGlErrors("smoke-test gameplay frame")) {
            return 1;
        }

        if (frame == 14 && captureEnabled) {
            const std::string gameplayPath =
                (std::filesystem::path(config.captureDir) / "gameplay.bmp").string();
            if (!captureFramebufferBmp(gameplayPath)) {
                return 1;
            }
        }

        SDL_GL_SwapWindow(window_);
    }

    if (session_.player().glowsticks() != initialGlowsticks - 1) {
        std::cerr << "[SmokeTest] Expected glowstick count to decrement after throwing glowstick.\n";
        return 1;
    }

    // 3. Victory, pause, statistics and controls screens (in memory only, no user files)
    const auto captureScreen = [&](const char* name) {
        renderCurrentFrame(FIXED_DT);
        bool ok = checkNoGlErrors(name);
        if (ok && captureEnabled) {
            ok = captureFramebufferBmp((std::filesystem::path(config.captureDir) / name).string());
        }
        SDL_GL_SwapWindow(window_);
        return ok;
    };
    session_.setState(GameState::Escaped);
    observeRunOutcome();
    if (!captureScreen("victory.bmp")) {
        return 1;
    }
    session_.setState(GameState::Paused);
    if (!captureScreen("pause.bmp")) {
        return 1;
    }
    ui_.openSubScreen(UiSubScreen::Controls);
    if (!captureScreen("controls.bmp")) {
        return 1;
    }
    enterTitleShowcase(smokeSeed, smokeMode);
    if (!captureScreen("title_after_run.bmp")) {
        return 1;
    }
    ui_.openSubScreen(UiSubScreen::Stats);
    if (!captureScreen("stats.bmp")) {
        return 1;
    }

    std::cout << "[SmokeTest] PASSED: SDL3 + OpenGL 3.3 Core + Renderer ("
              << renderer_.lowResWidth() << "x" << renderer_.lowResHeight()
              << ", lights=" << renderer_.lastActivePointLightCount()
              << ") + UiOverlay + AudioEngine (available="
              << (audio_.isAvailable() ? "yes" : "fallback")
              << ", reverb=" << (audio_.isReverbAvailable() ? "yes" : "no")
              << "), glGetError == GL_NO_ERROR.\n";

    return 0;
}

int Application::runCoopSmokeTest(const ApplicationConfig& config) {
    if (!initialized_) {
        return 1;
    }

    while (glGetError() != GL_NO_ERROR) {}

    const bool captureEnabled = !config.captureDir.empty();
    if (captureEnabled) {
        std::error_code ec;
        std::filesystem::create_directories(config.captureDir, ec);
        if (ec) {
            std::cerr << "[CoopSmokeTest] Failed to create capture dir '" << config.captureDir
                      << "': " << ec.message() << '\n';
            return 1;
        }
    }

    const uint64_t smokeSeed = config.hasCustomSeed ? config.initialSeed : 424242ULL;
    const Difficulty smokeDiff = Difficulty::Small;
    const ChallengeMode smokeMode = config.hasCustomChallengeMode ? config.initialChallengeMode : DEFAULT_CHALLENGE_MODE;

    stopCoopNetworking(false);
    resetCoopRuntimeSync();

    // 1. Spin up a real in-process DedicatedServer on 127.0.0.1:0 (ephemeral UDP port, LAN beacon off)
    ServerConfig srvCfg{};
    srvCfg.port = 0;
    srvCfg.defaultDifficulty = smokeDiff;
    srvCfg.defaultChallengeMode = smokeMode;
    srvCfg.fixedSeed = smokeSeed;
    srvCfg.serverName = "SECTOR-NULL-SRV";
    srvCfg.advertiseLan = false;
    srvCfg.smokeTest = true;

    DedicatedServer server;
    if (!server.init(srvCfg)) {
        std::cerr << "[CoopSmokeTest] Failed to start in-process DedicatedServer.\n";
        return 1;
    }
    const uint16_t srvPort = server.boundPort();
    const std::string loopbackAddr = "127.0.0.1:" + std::to_string(srvPort);

    CoopPeer partnerPeer;
    auto cleanup = [&]() {
        partnerPeer.disconnect(false);
        stopCoopNetworking(false);
        server.shutdown();
    };

    // 2. Connect Application's own peer_ (Slot 0) first, then second real CoopPeer (Slot 1)
    settings_.playerCallsign = "AGENT-01";
    enterTitleShowcase(smokeSeed, smokeMode);
    openCoopLobby();
    startClientConnecting(loopbackAddr);

    for (int i = 0; i < 80 && !peer_.isConnected(); ++i) {
        server.step(FIXED_DT);
        tickCoopLobby(FIXED_DT);
        SDL_Delay(2);
    }
    if (!peer_.isConnected()) {
        std::cerr << "[CoopSmokeTest] Application client (Slot 0) handshake timed out.\n";
        cleanup();
        return 1;
    }

    if (!partnerPeer.startClient(loopbackAddr, srvPort, "AGENT-02")) {
        std::cerr << "[CoopSmokeTest] Failed to start partner CoopPeer for " << loopbackAddr << ".\n";
        cleanup();
        return 1;
    }
    for (int i = 0; i < 80 && !(partnerPeer.isConnected() && server.connectedPlayers() == 2); ++i) {
        server.step(FIXED_DT);
        tickCoopLobby(FIXED_DT);
        partnerPeer.update(FIXED_DT);
        SDL_Delay(2);
    }
    if (!partnerPeer.isConnected() || server.connectedPlayers() != 2) {
        std::cerr << "[CoopSmokeTest] Partner client (Slot 1) handshake timed out.\n";
        cleanup();
        return 1;
    }
    if (peer_.assignedPlayerId() != 0 || partnerPeer.assignedPlayerId() != 1) {
        std::cerr << "[CoopSmokeTest] Expected symmetric slots (0, 1), got ("
                  << peer_.assignedPlayerId() << ", " << partnerPeer.assignedPlayerId() << ").\n";
        cleanup();
        return 1;
    }

    // Have Slot 1 toggle Ready first so coop_lobby.bmp showcases live [BEREIT] / [WARTET] 2-slot Server Lobby
    {
        NetLobbyAction readyPartner{};
        readyPartner.type = NetLobbyActionType::ToggleReady;
        partnerPeer.sendLobbyAction(readyPartner);
    }

    bool lobbySynced = false;
    for (int i = 0; i < 60 && !lobbySynced; ++i) {
        server.step(FIXED_DT);
        tickCoopLobby(FIXED_DT);
        partnerPeer.update(FIXED_DT);
        if (hasLobbyState_ &&
            lobbyState_.slots[0].occupied &&
            lobbyState_.slots[1].occupied &&
            lobbyState_.slots[1].ready &&
            !lobbyState_.inMatch) {
            lobbySynced = true;
        }
        SDL_Delay(2);
    }
    if (!lobbySynced) {
        std::cerr << "[CoopSmokeTest] Server LobbyState never synchronized both connected slots.\n";
        cleanup();
        return 1;
    }

    // 3. Render 2-Slot Dedicated Server Lobby frame (coop_lobby.bmp)
    session_.update(FIXED_DT, PlayerInput{}, settings_);
    ui_.update(FIXED_DT, session_);
    updateAudioBridge(FIXED_DT);
    renderCurrentFrame(FIXED_DT);
    if (!checkNoGlErrors("coop-smoke-test server lobby frame")) {
        cleanup();
        return 1;
    }
    if (captureEnabled) {
        const std::string lobbyPath =
            (std::filesystem::path(config.captureDir) / "coop_lobby.bmp").string();
        if (!captureFramebufferBmp(lobbyPath)) {
            cleanup();
            return 1;
        }
    }
    SDL_GL_SwapWindow(window_);

    // 4. Local Slot 0 readies up -> Both players Ready -> Server launches 35x35 Co-op Mega-Maze
    {
        NetLobbyAction readyLocal{};
        readyLocal.type = NetLobbyActionType::ToggleReady;
        peer_.sendLobbyAction(readyLocal);
    }

    GameSession partnerSession;
    bool partnerGotStartRun = false;
    for (int i = 0; i < 80 && !(session_.isCoop() && session_.state() == GameState::Playing && partnerGotStartRun); ++i) {
        server.step(FIXED_DT);
        if (session_.state() == GameState::Title) {
            tickCoopLobby(FIXED_DT);
        } else {
            tickCoopClient(FIXED_DT, PlayerInput{});
        }
        partnerPeer.update(FIXED_DT);
        for (const auto& ev : partnerPeer.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun) {
                partnerSession.startCoopRun(ev.param64,
                                            clampDifficulty(ev.subType),
                                            GameMode::CoopClient,
                                            partnerPeer.assignedPlayerId(),
                                            clampChallengeMode(ev.modeParam));
                partnerGotStartRun = true;
            }
        }
        SDL_Delay(2);
    }

    if (!session_.isCoop() || session_.state() != GameState::Playing || !partnerGotStartRun ||
        session_.localPlayerIndex() != 0 || partnerSession.localPlayerIndex() != 1) {
        std::cerr << "[CoopSmokeTest] Both clients did not enter symmetric Co-op match after ready-up.\n";
        cleanup();
        return 1;
    }
    if (!session_.isIntroActive() || !partnerSession.isIntroActive()) {
        std::cerr << "[CoopSmokeTest] Expected run intro to be active on both Co-op clients at match start.\n";
        cleanup();
        return 1;
    }

    // Verify 35x35 Mega-Maze, spawn separation >= 45% map diagonal, Mimic UNIT-09, and Lore clues present
    const BunkerMap& map = session_.map();
    if (!map.isCoop || map.width != 35 || map.height != 35) {
        std::cerr << "[CoopSmokeTest] Expected 35x35 Co-op Mega-Maze, got "
                  << map.width << "x" << map.height << ".\n";
        cleanup();
        return 1;
    }
    const float mapDiag = std::hypot(map.worldWidth(), map.worldDepth());
    const float spawnSep = distXZ(session_.player(0).position(), session_.player(1).position());
    if (spawnSep < 0.45f * mapDiag) {
        std::cerr << "[CoopSmokeTest] Spawn separation too small: " << spawnSep
                  << "m < 45% diag (" << (0.45f * mapDiag) << "m).\n";
        cleanup();
        return 1;
    }
    bool mimicFound = false;
    for (const auto& m : session_.monsters().monsters()) {
        if (m.active && m.type == MonsterType::Mimic) {
            mimicFound = true;
            break;
        }
    }
    if (!mimicFound) {
        std::cerr << "[CoopSmokeTest] Expected active Mimic UNIT-09 in Co-op run.\n";
        cleanup();
        return 1;
    }
    if (map.loreClues.empty()) {
        std::cerr << "[CoopSmokeTest] Expected deterministic environmental lore clues on Co-op map.\n";
        cleanup();
        return 1;
    }

    // 5. Run 25 live UDP-synced ticks through DedicatedServer (snapshots, radio ping, voice relay)
    int partnerSnapshotsRecv = 0;
    bool partnerReceivedRadioPing = false;
    uint32_t partnerInputSeq = 0;

    for (int tick = 0; tick < 25; ++tick) {
        SDL_PumpEvents();

        // Partner (Slot 1) prediction + NetClientInput
        PlayerInput pIn{};
        pIn.forward = (tick < 10) ? 0.5f : 0.0f;
        pIn.radioPingPressed = (tick == 8);
        pIn.walkieTalkieHeld = (tick >= 12 && tick <= 15);
        partnerSession.updateCoopClient(FIXED_DT, pIn, settings_);

        NetClientInput netIn{};
        netIn.seq = ++partnerInputSeq;
        netIn.forward = pIn.forward;
        netIn.right = pIn.right;
        netIn.yaw = partnerSession.localPlayer().yaw();
        netIn.pitch = partnerSession.localPlayer().pitch();
        netIn.predX = partnerSession.localPlayer().position().x;
        netIn.predY = partnerSession.localPlayer().position().y;
        netIn.predZ = partnerSession.localPlayer().position().z;
        netIn.flags = (pIn.radioPingPressed ? INPUT_RADIO_PING_PRESSED : 0u) |
                      (pIn.walkieTalkieHeld ? INPUT_WALKIE_HELD : 0u);
        partnerPeer.sendClientInput(netIn);

        // Local (Slot 0) client tick
        PlayerInput localIn{};
        localIn.forward = (tick < 10) ? 0.4f : 0.0f;
        if (tick == 4) {
            localIn.glowstickPressed = true;
        }
        tickCoopClient(FIXED_DT, localIn);

        SDL_Delay(2);

        // DedicatedServer authoritative step
        server.step(FIXED_DT);
        SDL_Delay(2);

        // Partner receives snapshot & reliable events
        partnerPeer.update(FIXED_DT);
        NetWorldSnapshot pSnap{};
        if (partnerPeer.takeLatestSnapshot(pSnap)) {
            ++partnerSnapshotsRecv;
            applyWorldSnapshotOnClient(pSnap, partnerSession, false, false);
        }
        for (const auto& ev : partnerPeer.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::RadioPing) {
                partnerReceivedRadioPing = true;
            }
        }

        ui_.update(FIXED_DT, session_);
        updateAudioBridge(FIXED_DT);
        renderCurrentFrame(FIXED_DT);
        if (!checkNoGlErrors("coop-smoke-test gameplay frame")) {
            cleanup();
            return 1;
        }
        SDL_GL_SwapWindow(window_);
    }

    // Drain any in-flight snapshots / reliable events briefly
    for (int i = 0; i < 12 && !(appliedSnapshotsCount_ > 0 && partnerSnapshotsRecv > 0 &&
                                receivedRadioPing_ && partnerReceivedRadioPing); ++i) {
        server.step(FIXED_DT);
        tickCoopClient(FIXED_DT, PlayerInput{});
        partnerPeer.update(FIXED_DT);
        NetWorldSnapshot pSnap{};
        if (partnerPeer.takeLatestSnapshot(pSnap)) {
            ++partnerSnapshotsRecv;
            applyWorldSnapshotOnClient(pSnap, partnerSession, false, false);
        }
        for (const auto& ev : partnerPeer.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::RadioPing) {
                partnerReceivedRadioPing = true;
            }
        }
        SDL_Delay(2);
    }

    if (appliedSnapshotsCount_ == 0 || partnerSnapshotsRecv == 0 ||
        !receivedRadioPing_ || !partnerReceivedRadioPing) {
        std::cerr << "[CoopSmokeTest] DedicatedServer UDP sync verification failed (appSnaps="
                  << appliedSnapshotsCount_ << ", partnerSnaps=" << partnerSnapshotsRecv
                  << ", appRadioPing=" << (receivedRadioPing_ ? "yes" : "no")
                  << ", partnerRadioPing=" << (partnerReceivedRadioPing ? "yes" : "no") << ").\n";
        cleanup();
        return 1;
    }

    // 6. Verify Opus voice packet relay (Slot 0 -> DedicatedServer -> Slot 1, zero self-echo)
    (void)peer_.consumeVoicePackets();
    (void)partnerPeer.consumeVoicePackets();

    const std::vector<uint8_t> voicePayload = {0x48u, 0xAAu, 0xBBu, 0xCCu, 0xDDu};
    NetVoicePacket txVoice{};
    txVoice.seq = 99u;
    txVoice.senderId = 0u;
    txVoice.flags = VFLAG_WALKIE_TALKIE;
    txVoice.rmsLevel = 0.42f;
    txVoice.opusData = voicePayload;
    peer_.sendVoicePacket(txVoice);

    bool voiceRelayed = false;
    bool selfEcho = false;
    for (int i = 0; i < 30 && !voiceRelayed; ++i) {
        server.step(FIXED_DT);
        peer_.update(FIXED_DT);
        partnerPeer.update(FIXED_DT);
        if (!peer_.consumeVoicePackets().empty()) {
            selfEcho = true;
        }
        for (const auto& vp : partnerPeer.consumeVoicePackets()) {
            if (vp.seq == 99u && vp.senderId == 0u && vp.flags == VFLAG_WALKIE_TALKIE &&
                vp.opusData == voicePayload) {
                voiceRelayed = true;
            }
        }
        SDL_Delay(2);
    }
    if (!voiceRelayed || selfEcho) {
        std::cerr << "[CoopSmokeTest] Voice relay check failed (relayed=" << voiceRelayed
                  << ", selfEcho=" << selfEcho << ").\n";
        cleanup();
        return 1;
    }

    // 7. Trigger one optional Lore micro-clue inspection locally via updateCoopClient
    for (const auto& clue : map.loreClues) {
        const glm::vec3 standPos = tileToWorld(clue.cell.x, clue.cell.z, 0.0f);
        const glm::vec3 eyePos = standPos + glm::vec3(0.0f, PLAYER_EYE_HEIGHT_STAND, 0.0f);
        glm::vec3 toClue = clue.pos - eyePos;
        if (glm::length(toClue) < 0.05f) {
            toClue = glm::vec3(0.0f, -0.25f, -1.0f);
        } else {
            toClue = glm::normalize(toClue);
        }
        session_.localPlayer().setPosition(standPos);
        session_.localPlayer().setLookDirection(toClue);
        session_.remotePlayer().setPosition(map.coopSpawnPos2);

        PlayerInput inspectIn{};
        inspectIn.interactPressed = true;
        session_.updateCoopClient(FIXED_DT, inspectIn, settings_);
        if (session_.hasLoreOverlay()) {
            break;
        }
    }
    if (!session_.hasLoreOverlay()) {
        std::cerr << "[CoopSmokeTest] Expected local Lore micro-clue inspection to activate VHS lore overlay.\n";
        cleanup();
        return 1;
    }

    // Advance slightly so VHS lore fade-in reaches full readability in coop_gameplay.bmp
    session_.skipIntro();
    for (int i = 0; i < 24; ++i) {
        session_.updateCoopClient(FIXED_DT, PlayerInput{}, settings_);
        ui_.update(FIXED_DT, session_);
    }

    // 8. Stage & render crisp Co-op gameplay frame (3D Partner + 2nd flashlight + glowsticks + Co-op HUD + VHS Lore overlay)
    {
        static constexpr glm::vec3 kDirs[4] = {
            glm::vec3(0.0f, 0.0f, -1.0f),
            glm::vec3(1.0f, 0.0f, 0.0f),
            glm::vec3(0.0f, 0.0f, 1.0f),
            glm::vec3(-1.0f, 0.0f, 0.0f)
        };
        const std::vector<bool> closedMask = session_.interactables().buildClosedDoorMask();
        glm::vec3 bestPos = session_.player(0).position();
        glm::vec3 bestDir(0.0f, 0.0f, -1.0f);
        float bestDist = -1.0f;

        for (int gz = 1; gz < map.height - 1; ++gz) {
            for (int gx = 1; gx < map.width - 1; ++gx) {
                if (map.cellAt(gx, gz) != CellType::Floor) {
                    continue;
                }
                const glm::vec3 p = tileToWorld(gx, gz, 0.0f);
                for (const auto& dir : kDirs) {
                    const float d = Pathfinder::raycastWallDistance(map, closedMask, p, dir, 24.0f);
                    if (d > bestDist) {
                        bestDist = d;
                        bestPos = p;
                        bestDir = dir;
                    }
                }
            }
        }

        const float partnerDist = std::min(3.6f, std::max(2.0f, bestDist - 1.5f));
        const glm::vec3 partnerPos = bestPos + bestDir * partnerDist;

        session_.player(0).setPosition(bestPos);
        session_.player(0).setLookDirection(bestDir);
        session_.player(0).setFlashlightOn(true);

        session_.player(1).setPosition(partnerPos);
        const glm::vec3 partnerLook = glm::normalize(-bestDir + glm::vec3(bestDir.z * 0.22f, -0.06f, -bestDir.x * 0.22f));
        session_.player(1).setLookDirection(partnerLook);
        session_.player(1).setFlashlightOn(true);

        std::vector<SoundEvent> dummySfx;
        NoiseBus dummyNoise;
        session_.interactables().dropGlowstick(
            bestPos + bestDir * 1.5f + glm::vec3(0.0f, 0.4f, 0.0f),
            glm::vec3(0.0f), COOP_HOST_GLOWSTICK_COLOR, 0u, false, dummyNoise, dummySfx, false, false);
        session_.interactables().dropGlowstick(
            partnerPos - bestDir * 0.9f + glm::vec3(0.0f, 0.4f, 0.0f),
            glm::vec3(0.0f), COOP_CLIENT_GLOWSTICK_COLOR, 1u, false, dummyNoise, dummySfx, false, false);
        session_.notifyRadioPing(SectorId::SectorB, false);

        // Refresh interact prompt at the staged corridor vantage so stale lore prompts clear
        session_.updateCoopClient(FIXED_DT, PlayerInput{}, settings_);
        ui_.update(FIXED_DT, session_);
        renderCurrentFrame(FIXED_DT);
        if (!checkNoGlErrors("coop-smoke-test lore+partner capture frame")) {
            cleanup();
            return 1;
        }
        if (captureEnabled) {
            const std::string gameplayPath =
                (std::filesystem::path(config.captureDir) / "coop_gameplay.bmp").string();
            if (!captureFramebufferBmp(gameplayPath)) {
                cleanup();
                return 1;
            }
        }
        SDL_GL_SwapWindow(window_);
    }

    // 9. Throw a decoy through the real client -> server -> snapshot path
    const auto syncTick = [&](const PlayerInput& input) {
        tickCoopClient(FIXED_DT, input);
        partnerPeer.update(FIXED_DT);
        SDL_Delay(1);
        server.step(FIXED_DT);
        SDL_Delay(1);
    };
    const auto decoyVisible = [&]() {
        const auto& items = session_.interactables().glowsticks();
        return std::any_of(items.begin(), items.end(), [](const GlowstickRuntime& g) {
            return g.kind == ProjectileKind::Decoy;
        });
    };
    const int decoysBefore = server.session().player(0).decoys();
    PlayerInput throwIn{};
    throwIn.decoyPressed = true;
    syncTick(throwIn);
    for (int i = 0; i < 40 && !decoyVisible(); ++i) {
        syncTick(PlayerInput{});
    }
    if (!decoyVisible() || server.session().player(0).decoys() != decoysBefore - 1 ||
        session_.localPlayer().decoys() != decoysBefore - 1) {
        std::cerr << "[CoopSmokeTest] Decoy throw was not replicated.\n";
        cleanup();
        return 1;
    }

    // 10. Lose the link mid-match, resume the same slot; then again on the end screen (one record only)
    const auto loseLinkAndResume = [&]() {
        for (int i = 0; i < 80 && !awaitingResync_; ++i) {
            tickCoopClient(0.1f, PlayerInput{}); // server is silent: 6 s client timeout
        }
        if (!awaitingResync_ || !session_.isCoop()) {
            return false;
        }
        for (int i = 0; i < 120 && (awaitingResync_ || appliedSnapshotsCount_ == 0); ++i) {
            syncTick(PlayerInput{});
        }
        return !awaitingResync_ && appliedSnapshotsCount_ > 0 && session_.isCoop() &&
               session_.localPlayerIndex() == 0 && session_.seed() == server.session().seed();
    };
    server.session().setCoresCollected(2);
    if (!loseLinkAndResume() || session_.coresCollected() != 2 || session_.isIntroActive() ||
        distXZ(session_.localPlayer().position(), server.session().player(0).position()) > 1.0f) {
        std::cerr << "[CoopSmokeTest] Reconnect into the running match failed.\n";
        cleanup();
        return 1;
    }

    const auto recordedRuns = [&]() { return records_.totals().runs; };
    const auto runsBefore = recordedRuns();
    server.session().setState(GameState::Dead);
    for (int i = 0; i < 60 && session_.state() != GameState::Dead; ++i) {
        syncTick(PlayerInput{});
    }
    observeRunOutcome();
    const bool resumedAtEnd = loseLinkAndResume();
    observeRunOutcome();
    if (!resumedAtEnd || session_.state() != GameState::Dead || recordedRuns() != runsBefore + 1) {
        std::cerr << "[CoopSmokeTest] End-screen reconnect failed (resumed=" << resumedAtEnd
                  << ", newRecords=" << (recordedRuns() - runsBefore) << ").\n";
        cleanup();
        return 1;
    }

    partnerPeer.disconnect(true);
    stopCoopNetworking(true);
    for (int i = 0; i < 30 && server.connectedPlayers() > 0; ++i) {
        server.step(FIXED_DT);
        SDL_Delay(2);
    }
    server.shutdown();

    std::cout << "[CoopSmokeTest] PASSED: DedicatedServer 127.0.0.1:" << srvPort
              << " 2-slot Lobby + 35x35 Mega-Maze (spawnSep=" << spawnSep
              << "m, dualConsoles=" << map.dualConsoles.size()
              << ", loreClues=" << map.loreClues.size()
              << ", Mimic=UNIT-09) + 25 synced ticks (snaps=" << appliedSnapshotsCount_
              << "/" << partnerSnapshotsRecv
              << ", radioPing=OK, voiceRelay=OK, loreHud=OK, decoy=OK, reconnect=OK), glGetError == GL_NO_ERROR.\n";
    return 0;
}

} // namespace horror

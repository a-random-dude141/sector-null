#include "server/DedicatedServer.hpp"

#include "core/Logger.hpp"
#include "core/Math.hpp"
#include "world/Pathfinder.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <iostream>
#include <random>
#include <thread>
#include <vector>

namespace horror {

namespace {

std::atomic<bool> g_stopRequested{false};

void signalStopHandler(int /*signum*/) noexcept {
    g_stopRequested.store(true, std::memory_order_relaxed);
}

Difficulty clampDifficulty(uint8_t raw) noexcept {
    if (raw == 0u) return Difficulty::Small;
    if (raw == 2u) return Difficulty::Large;
    return Difficulty::Medium;
}

} // namespace

DedicatedServer::~DedicatedServer() {
    shutdown();
}

void DedicatedServer::requestStop() noexcept {
    g_stopRequested.store(true, std::memory_order_relaxed);
}

void DedicatedServer::clearStopRequest() noexcept {
    g_stopRequested.store(false, std::memory_order_relaxed);
}

bool DedicatedServer::stopRequested() noexcept {
    return g_stopRequested.load(std::memory_order_relaxed);
}

bool DedicatedServer::init(const ServerConfig& config) {
    shutdown();

    config_ = config;
    if (config_.serverName.empty()) {
        config_.serverName = "SECTOR-NULL-SRV";
    }
    settings_ = GameSettings{};
    settings_.sanitize();

    difficulty_ = config_.defaultDifficulty;
    challengeMode_ = config_.defaultChallengeMode;
    autoRandomSeed_ = (config_.fixedSeed == 0ULL);
    lobbySeed_ = autoRandomSeed_ ? rollRandomSeed() : config_.fixedSeed;
    state_ = ServerState::Lobby;
    lobbyBroadcastAccum_ = 0.0f;
    snapshotSendAccum_ = 0.0f;
    netSnapshotTick_ = 0;
    lastBroadcastGameState_ = GameState::Title;

    for (auto& st : slotInputs_) {
        st.reset();
    }

    if (!netHost_.start(config_.port,
                        static_cast<uint8_t>(difficulty_),
                        lobbySeed_,
                        config_.serverName,
                        static_cast<uint8_t>(challengeMode_))) {
        LOG_ERROR("SERVER", "UDP-Port " << config_.port << " konnte nicht gebunden werden.");
        return false;
    }

    if (config_.advertiseLan) {
        if (!lanDiscovery_.startBroadcasting(netHost_.localPort(),
                                             static_cast<uint8_t>(difficulty_),
                                             lobbySeed_,
                                             config_.serverName,
                                             config_.lanDiscoveryPort,
                                             0u,
                                             static_cast<uint8_t>(DedicatedNetHost::MAX_SLOTS),
                                             false,
                                             static_cast<uint8_t>(challengeMode_))) {
            LOG_WARN("SERVER", "LAN-Broadcast nicht verfügbar; Direkt-IP-Verbindung bleibt aktiv.");
        }
    }

    initialized_ = true;

    LOG_INFO("SERVER", "SECTOR NULL Dedicated Server online | Name=" << config_.serverName
             << " | Listen=" << netHost_.localLanIp() << ":" << netHost_.localPort() << " (UDP)"
             << " | Karte=" << difficultyName(difficulty_)
             << " | Modus=" << challengeModeName(challengeMode_)
             << " | Seed=" << (autoRandomSeed_ ? ("AUTO (" + std::to_string(lobbySeed_) + ")")
                                               : std::to_string(lobbySeed_))
             << " | LAN=" << (lanDiscovery_.isBroadcasting()
                                  ? ("ON (UDP " + std::to_string(config_.lanDiscoveryPort) + ")")
                                  : "OFF"));

    return true;
}

void DedicatedServer::shutdown() {
    if (!initialized_) {
        return;
    }
    Logger::setBreadcrumb("DedicatedServer::shutdown");
    lanDiscovery_.stop();
    netHost_.stop(/*sendDisconnectNotice=*/true);
    state_ = ServerState::Lobby;
    initialized_ = false;
    LOG_INFO("SERVER", "Sauber heruntergefahren.");
}

void DedicatedServer::step(float dt) {
    if (!initialized_ || !netHost_.isRunning()) {
        return;
    }
    const float safeDt = clamp(dt, 0.0f, 0.1f);
    if (state_ == ServerState::Lobby) {
        stepLobby(safeDt);
    } else {
        stepInMatch(safeDt);
    }
}

int DedicatedServer::run() {
    if (!initialized_ || !netHost_.isRunning()) {
        return 1;
    }

    clearStopRequest();
    const auto prevSigInt = std::signal(SIGINT, signalStopHandler);
    const auto prevSigTerm = std::signal(SIGTERM, signalStopHandler);

    using Clock = std::chrono::steady_clock;
    constexpr auto kTickDuration = std::chrono::microseconds(16667); // ~60 Hz
    auto nextTick = Clock::now();

    while (isRunning() && !stopRequested()) {
        step(FIXED_DT);

        nextTick += kTickDuration;
        const auto now = Clock::now();
        if (nextTick > now) {
            std::this_thread::sleep_until(nextTick);
        } else if (now - nextTick > std::chrono::milliseconds(100)) {
            nextTick = now;
        }
    }

    std::signal(SIGINT, prevSigInt);
    std::signal(SIGTERM, prevSigTerm);
    shutdown();
    return 0;
}

NetLobbyState DedicatedServer::buildLobbyState() const {
    NetLobbyState state{};
    state.difficulty = static_cast<uint8_t>(difficulty_);
    state.challengeMode = static_cast<uint8_t>(challengeMode_);
    state.seed = lobbySeed_;
    state.inMatch = (state_ == ServerState::InMatch);
    state.autoRandomSeed = autoRandomSeed_;
    state.serverName = config_.serverName;

    for (int s = 0; s < DedicatedNetHost::MAX_SLOTS; ++s) {
        const DedicatedClientSlotInfo info = netHost_.slotInfo(s);
        NetLobbySlot& dst = state.slots[s];
        dst.occupied = info.connected;
        dst.ready = info.ready;
        dst.rttMs = info.rttMs;
        dst.callsign = info.callsign;
    }
    return state;
}

void DedicatedServer::stepLobby(float dt) {
    netHost_.update(dt);
    if (config_.advertiseLan) {
        lanDiscovery_.update(dt);
    }

    // Drain voice metrics while in Lobby (voice packets are already relayed directly between connected slots).
    (void)netHost_.consumeVoiceMetrics();
    (void)netHost_.consumeReliableEvents();

    bool lobbyDirty = false;

    for (int slot : netHost_.consumeConnects()) {
        const DedicatedClientSlotInfo info = netHost_.slotInfo(slot);
        LOG_INFO("SERVER", "Slot " << slot << " verbunden: " << info.callsign
                 << " (" << info.endpoint.toString() << ") ["
                 << netHost_.connectedCount() << "/2]");
        lobbyDirty = true;
    }

    for (int slot : netHost_.consumeDisconnects()) {
        slotInputs_[static_cast<size_t>(slot)].reset();
        LOG_INFO("SERVER", "Slot " << slot << " getrennt [" << netHost_.connectedCount() << "/2]");
        lobbyDirty = true;
    }

    bool startRequested = false;
    for (const auto& [slot, action] : netHost_.consumeLobbyActions()) {
        switch (action.type) {
            case NetLobbyActionType::ToggleReady: {
                const bool nextReady = !netHost_.isSlotReady(slot);
                netHost_.setSlotReady(slot, nextReady);
                LOG_INFO("SERVER", "Slot " << slot << " ready=" << (nextReady ? "YES" : "NO"));
                lobbyDirty = true;
                break;
            }

            case NetLobbyActionType::SetConfig: {
                // Allow Slot 0 (lobby leader), or Slot 1 when Slot 0 is empty.
                if (slot == 0 || !netHost_.isSlotConnected(0)) {
                    difficulty_ = clampDifficulty(action.difficulty);
                    challengeMode_ = clampChallengeMode(action.challengeMode);
                    autoRandomSeed_ = action.autoRandomSeed;
                    if (!autoRandomSeed_ && action.seed != 0ULL) {
                        lobbySeed_ = action.seed;
                    } else if (action.seed != 0ULL) {
                        lobbySeed_ = action.seed;
                    }
                    netHost_.setLobbyMetadata(static_cast<uint8_t>(difficulty_),
                                              lobbySeed_,
                                              false,
                                              "",
                                              static_cast<uint8_t>(challengeMode_));
                    LOG_INFO("SERVER", "Lobby-Config von Slot " << slot
                             << ": karte=" << difficultyName(difficulty_)
                             << ", modus=" << challengeModeName(challengeMode_)
                             << ", seed=" << lobbySeed_
                             << ", autoRandom=" << (autoRandomSeed_ ? "yes" : "no"));
                    lobbyDirty = true;
                }
                break;
            }

            case NetLobbyActionType::RequestStart:
                if (slot == 0 && netHost_.connectedCount() == DedicatedNetHost::MAX_SLOTS) {
                    startRequested = true;
                }
                break;

            case NetLobbyActionType::RequestReturnToLobby:
                lobbyDirty = true;
                break;
        }
    }

    const bool bothReady = netHost_.isSlotReady(0) && netHost_.isSlotReady(1);
    if (startRequested || bothReady) {
        startMatch();
        return;
    }

    netHost_.setLobbyMetadata(static_cast<uint8_t>(difficulty_),
                              lobbySeed_,
                              false,
                              "",
                              static_cast<uint8_t>(challengeMode_));
    if (lobbyDirty) {
        updateLanBeacon();
    }

    lobbyBroadcastAccum_ += dt;
    if (lobbyDirty || lobbyBroadcastAccum_ >= LOBBY_BROADCAST_INTERVAL_SEC) {
        lobbyBroadcastAccum_ = 0.0f;
        netHost_.sendLobbyStateToAll(buildLobbyState());
    }
}

void DedicatedServer::startMatch() {
    uint64_t runSeed = lobbySeed_;
    if (autoRandomSeed_) {
        runSeed = rollRandomSeed();
        lobbySeed_ = runSeed;
    } else if (runSeed == 0ULL) {
        runSeed = 1337ULL;
        lobbySeed_ = runSeed;
    }

    for (auto& st : slotInputs_) {
        st.reset();
    }
    netHost_.resetInputTracking();
    snapshotSendAccum_ = 0.0f;

    session_.startCoopRun(runSeed, difficulty_, GameMode::CoopHost, -1, challengeMode_);
    (void)session_.consumeSoundEvents();
    (void)session_.consumeCoopEvents();
    lastBroadcastGameState_ = session_.state();

    state_ = ServerState::InMatch;
    netHost_.clearAllReady();
    netHost_.setLobbyMetadata(static_cast<uint8_t>(difficulty_),
                              runSeed,
                              true,
                              "",
                              static_cast<uint8_t>(challengeMode_));
    updateLanBeacon();

    NetReliableEvent startEv{};
    startEv.type = NetReliableEventType::StartRun;
    startEv.actorId = 0u;
    startEv.subType = static_cast<uint8_t>(difficulty_);
    startEv.modeParam = static_cast<uint8_t>(challengeMode_);
    startEv.param64 = runSeed;
    netHost_.sendReliableEventToAll(startEv);

    const NetWorldSnapshot initSnap = packWorldSnapshot(session_, ++netSnapshotTick_);
    netHost_.sendWorldSnapshotToAll(initSnap);

    LOG_INFO("SERVER", "Match gestartet: karte=" << difficultyName(difficulty_)
             << " (" << session_.map().width << "x" << session_.map().height << ")"
             << ", modus=" << challengeModeName(challengeMode_)
             << ", seed=" << runSeed
             << ", cores=" << session_.coresRequired());
}

void DedicatedServer::returnToLobby(bool notifyClients) {
    Logger::setBreadcrumb("DedicatedServer::returnToLobby");
    state_ = ServerState::Lobby;
    netHost_.clearAllReady();
    netHost_.resetInputTracking();
    for (auto& st : slotInputs_) {
        st.reset();
    }

    if (autoRandomSeed_) {
        lobbySeed_ = rollRandomSeed();
    }

    netHost_.setLobbyMetadata(static_cast<uint8_t>(difficulty_),
                              lobbySeed_,
                              false,
                              "",
                              static_cast<uint8_t>(challengeMode_));
    updateLanBeacon();

    if (notifyClients && netHost_.connectedCount() > 0) {
        NetReliableEvent ev{};
        ev.type = NetReliableEventType::ReturnToLobby;
        ev.actorId = 255u;
        netHost_.sendReliableEventToAll(ev);
        netHost_.sendLobbyStateToAll(buildLobbyState());
    }

    lobbyBroadcastAccum_ = 0.0f;
    LOG_INFO("SERVER", "Zurück in Lobby (connected=" << netHost_.connectedCount()
             << "/2, nextSeed=" << lobbySeed_ << ").");
}

void DedicatedServer::stepInMatch(float dt) {
    Logger::setBreadcrumb("DedicatedServer::stepInMatch");
    netHost_.update(dt);
    if (config_.advertiseLan) {
        lanDiscovery_.update(dt);
    }

    // 1. Handle disconnects during match.
    const std::vector<int> disconnects = netHost_.consumeDisconnects();
    for (int slot : disconnects) {
        slotInputs_[static_cast<size_t>(slot)].reset();
        LOG_WARN("SERVER", "Slot " << slot << " im Match getrennt [" << netHost_.connectedCount() << "/2]");
    }

    // A resumed player only needs the running match again; session and partner stay untouched.
    const std::vector<int> reconnects = netHost_.consumeReconnects();
    for (int slot : reconnects) {
        slotInputs_[static_cast<size_t>(slot)].reset();
        LOG_INFO("SERVER", "Slot " << slot << " wieder verbunden [" << netHost_.connectedCount() << "/2]");

        NetReliableEvent startEv{};
        startEv.type = NetReliableEventType::StartRun;
        startEv.actorId = 0u;
        startEv.subType = static_cast<uint8_t>(session_.difficulty());
        startEv.modeParam = static_cast<uint8_t>(session_.challengeMode());
        startEv.param64 = session_.seed();
        netHost_.sendReliableEventTo(slot, startEv);
        netHost_.sendWorldSnapshotTo(slot, packWorldSnapshot(session_, ++netSnapshotTick_));
    }
    if (!disconnects.empty() || !reconnects.empty()) {
        updateLanBeacon();
    }
    if (netHost_.connectedCount() == 0 && !netHost_.hasReservations()) {
        returnToLobby(/*notifyClients=*/false);
        return;
    }

    // 2. Check ReturnToLobby requests (from LobbyAction or ReliableEvent).
    bool wantReturnToLobby = false;
    const bool matchFinished =
        (session_.state() == GameState::Dead || session_.state() == GameState::Escaped);

    for (const auto& [slot, action] : netHost_.consumeLobbyActions()) {
        if (action.type == NetLobbyActionType::RequestReturnToLobby) {
            if (matchFinished || slot == 0 || netHost_.connectedCount() < DedicatedNetHost::MAX_SLOTS) {
                wantReturnToLobby = true;
            }
        }
    }

    for (const auto& [slot, ev] : netHost_.consumeReliableEvents()) {
        if (ev.type == NetReliableEventType::ReturnToLobby) {
            if (matchFinished || slot == 0 || netHost_.connectedCount() < DedicatedNetHost::MAX_SLOTS) {
                wantReturnToLobby = true;
            }
        }
    }

    if (wantReturnToLobby) {
        returnToLobby(/*notifyClients=*/true);
        return;
    }

    // Nobody connected: freeze the simulation while a seat is reserved.
    if (netHost_.connectedCount() == 0) {
        return;
    }

    // 3. Inject relayed voice metrics so Listener AI reacts to loud voice chat & walkie-talkies.
    for (auto& st : slotInputs_) {
        if (st.voiceHoldTimer > 0.0f) {
            st.voiceHoldTimer = std::max(0.0f, st.voiceHoldTimer - dt);
            if (st.voiceHoldTimer <= 0.0f) {
                st.recentVoiceRms = 0.0f;
                st.recentVoiceWalkie = false;
            }
        }
    }
    for (const DedicatedVoiceMetric& vm : netHost_.consumeVoiceMetrics()) {
        if (vm.slot >= 0 && vm.slot < DedicatedNetHost::MAX_SLOTS) {
            SlotInputState& st = slotInputs_[static_cast<size_t>(vm.slot)];
            st.recentVoiceRms = std::max(st.recentVoiceRms, clamp(vm.rmsLevel, 0.0f, 1.0f));
            if (vm.isWalkieTalkie) {
                st.recentVoiceWalkie = true;
            }
            st.voiceHoldTimer = 0.16f;
        }
    }

    // 4. Consume latest NetClientInput symmetrically for BOTH slots (0 and 1).
    std::array<PlayerInput, DedicatedNetHost::MAX_SLOTS> stepInputs{};
    for (int s = 0; s < DedicatedNetHost::MAX_SLOTS; ++s) {
        SlotInputState& st = slotInputs_[static_cast<size_t>(s)];
        NetClientInput incoming{};
        if (netHost_.takeLatestClientInput(s, incoming)) {
            st.latestNetInput = incoming;
            st.hasReceivedInput = true;
            st.timeSinceInput = 0.0f;
            st.pendingEdgeFlags |= static_cast<uint16_t>(
                incoming.flags &
                (INPUT_INTERACT_PRESSED | INPUT_FLASHLIGHT_PRESSED |
                 INPUT_GLOWSTICK_PRESSED | INPUT_RADIO_PING_PRESSED |
                 INPUT_DECOY_PRESSED | INPUT_FLASHBANG_PRESSED));
        } else {
            st.timeSinceInput += dt;
        }

        PlayerInput& in = stepInputs[static_cast<size_t>(s)];
        if (netHost_.isSlotConnected(s) && st.hasReceivedInput) {
            const bool stale = (st.timeSinceInput > 0.45f);
            in.forward = stale ? 0.0f : clamp(st.latestNetInput.forward, -1.0f, 1.0f);
            in.right = stale ? 0.0f : clamp(st.latestNetInput.right, -1.0f, 1.0f);
            in.sprint = !stale && ((st.latestNetInput.flags & INPUT_SPRINT) != 0u);
            in.crouch = !stale && ((st.latestNetInput.flags & INPUT_CROUCH) != 0u);
            in.interactHeld = !stale && ((st.latestNetInput.flags & INPUT_INTERACT_HELD) != 0u);
            in.walkieTalkieHeld = (!stale && ((st.latestNetInput.flags & INPUT_WALKIE_HELD) != 0u)) ||
                                  st.recentVoiceWalkie;
            in.voiceLevel = std::max(
                stale ? 0.0f : clamp(st.latestNetInput.voiceLevel, 0.0f, 1.0f),
                clamp(st.recentVoiceRms, 0.0f, 1.0f));

            in.interactPressed = (st.pendingEdgeFlags & INPUT_INTERACT_PRESSED) != 0u;
            in.flashlightPressed = (st.pendingEdgeFlags & INPUT_FLASHLIGHT_PRESSED) != 0u;
            in.glowstickPressed = (st.pendingEdgeFlags & INPUT_GLOWSTICK_PRESSED) != 0u;
            in.radioPingPressed = (st.pendingEdgeFlags & INPUT_RADIO_PING_PRESSED) != 0u;
            in.decoyPressed = (st.pendingEdgeFlags & INPUT_DECOY_PRESSED) != 0u;
            in.flashbangPressed = (st.pendingEdgeFlags & INPUT_FLASHBANG_PRESSED) != 0u;
            st.pendingEdgeFlags = 0u;

            Player& pl = session_.player(s);
            if (pl.isAlive() || pl.isDowned()) {
                pl.setYawPitch(st.latestNetInput.yaw, st.latestNetInput.pitch);
            }
        } else if (netHost_.isSlotConnected(s)) {
            in.voiceLevel = clamp(st.recentVoiceRms, 0.0f, 1.0f);
            in.walkieTalkieHeld = st.recentVoiceWalkie;
        }
    }

    // 5. Advance authoritative 60Hz Co-op simulation.
    session_.updateCoopHost(dt, stepInputs[0], stepInputs[1], settings_);

    // 6. Collision-validated mild drift reconciliation for BOTH clients to avoid micro-rubberbanding.
    if (session_.state() == GameState::Playing) {
        const std::vector<bool> closedMask = session_.interactables().buildClosedDoorMask();
        for (int s = 0; s < DedicatedNetHost::MAX_SLOTS; ++s) {
            const SlotInputState& st = slotInputs_[static_cast<size_t>(s)];
            Player& pl = session_.player(s);
            if (!netHost_.isSlotConnected(s) || !st.hasReceivedInput || st.timeSinceInput >= 0.25f ||
                !pl.isAlive() || pl.inLocker()) {
                continue;
            }
            const float predMag = std::abs(st.latestNetInput.predX) + std::abs(st.latestNetInput.predZ);
            if (predMag <= 1e-3f) {
                continue;
            }
            const glm::vec3 predPos(st.latestNetInput.predX, 0.0f, st.latestNetInput.predZ);
            const float drift = distXZ(pl.position(), predPos);
            if (drift > 0.06f && drift < 1.85f &&
                Pathfinder::hasLineOfSight(session_.map(), closedMask, pl.position(), predPos)) {
                const glm::vec3 blended = lerp(pl.position(), predPos, 0.25f);
                const glm::vec3 safePos = Player::resolveCircleCollision(
                    blended, PLAYER_RADIUS, session_.map(), session_.interactables(), closedMask);
                pl.setPosition(safePos);
            }
        }
    }

    // Sync speaking / walkie indicators onto authoritative player states for snapshot replication.
    for (int s = 0; s < DedicatedNetHost::MAX_SLOTS; ++s) {
        Player& pl = session_.player(s);
        pl.setTalking(stepInputs[static_cast<size_t>(s)].voiceLevel > 0.05f);
        pl.setWalkieTalkieActive(stepInputs[static_cast<size_t>(s)].walkieTalkieHeld);
    }

    // Discard server-side sound events (headless).
    (void)session_.consumeSoundEvents();

    // 7. Broadcast every authoritative CoopEventNotice as a reliable event to BOTH clients.
    const std::vector<CoopEventNotice> coopEvents = session_.consumeCoopEvents();
    for (const auto& notice : coopEvents) {
        NetReliableEvent ev{};
        ev.type = static_cast<NetReliableEventType>(notice.type);
        ev.actorId = notice.actorId;
        ev.targetId = notice.targetId;
        ev.x = notice.pos.x;
        ev.y = notice.pos.y;
        ev.z = notice.pos.z;
        ev.param64 = notice.param;
        ev.text = notice.text;
        netHost_.sendReliableEventToAll(std::move(ev));
    }

    // 8. Pack & broadcast authoritative NetWorldSnapshot at 25 Hz (or immediately on events / state change).
    const bool stateChanged = (session_.state() != lastBroadcastGameState_);
    lastBroadcastGameState_ = session_.state();

    snapshotSendAccum_ += dt;
    const bool forceSend = !coopEvents.empty() || stateChanged;
    if (snapshotSendAccum_ >= WORLD_SNAPSHOT_INTERVAL_SEC || forceSend) {
        if (snapshotSendAccum_ >= WORLD_SNAPSHOT_INTERVAL_SEC) {
            snapshotSendAccum_ -= WORLD_SNAPSHOT_INTERVAL_SEC;
        }
        const NetWorldSnapshot snap = packWorldSnapshot(session_, ++netSnapshotTick_);
        netHost_.sendWorldSnapshotToAll(snap);
    }
}

void DedicatedServer::updateLanBeacon() {
    if (!config_.advertiseLan || !lanDiscovery_.isBroadcasting()) {
        return;
    }
    lanDiscovery_.updateBeacon(static_cast<uint8_t>(difficulty_),
                               lobbySeed_,
                               static_cast<uint8_t>(netHost_.connectedCount()),
                               static_cast<uint8_t>(DedicatedNetHost::MAX_SLOTS),
                               state_ == ServerState::InMatch,
                               static_cast<uint8_t>(challengeMode_));
}

uint64_t DedicatedServer::rollRandomSeed() {
    std::random_device rd;
    const uint64_t hi = static_cast<uint64_t>(rd());
    const uint64_t now = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    uint64_t mixed = (hi << 32) ^ (now * 0x9E3779B97F4A7C15ULL) ^ (seedCounter_++ * 0xBF58476D1CE4E5B9ULL);
    mixed %= 99999999ULL;
    return (mixed == 0ULL) ? 1337ULL : mixed;
}

NetWorldSnapshot DedicatedServer::packWorldSnapshot(const GameSession& session, uint32_t tick) {
    NetWorldSnapshot snap{};
    snap.tick = tick;
    snap.seed = session.seed();
    snap.difficulty = static_cast<uint8_t>(session.difficulty());
    snap.challengeMode = static_cast<uint8_t>(session.challengeMode());
    snap.gameState = static_cast<uint8_t>(session.state());
    snap.coresCollected = static_cast<uint8_t>(clamp(session.coresCollected(), 0, 255));
    snap.coresRequired = static_cast<uint8_t>(clamp(session.coresRequired(), 0, 255));
    snap.exitUnlocked = session.isExitUnlocked() ? 1u : 0u;
    snap.exitOpenAmount = session.interactables().exitGate().openAmount;
    snap.elapsedTime = session.elapsedTime();

    for (int i = 0; i < 2; ++i) {
        const Player& pl = session.player(i);
        NetPlayerState& ps = snap.players[i];
        ps.playerId = static_cast<uint8_t>(i);
        ps.lifeState = static_cast<uint8_t>(pl.lifeState());
        ps.flags = 0u;
        if (pl.flashlightOn())        ps.flags |= PFLAG_FLASHLIGHT;
        if (pl.isCrouching())         ps.flags |= PFLAG_CROUCHING;
        if (pl.isSprinting())         ps.flags |= PFLAG_SPRINTING;
        if (pl.inLocker())            ps.flags |= PFLAG_IN_LOCKER;
        if (pl.heavyBreathing())      ps.flags |= PFLAG_HEAVY_BREATHING;
        if (pl.walkieTalkieActive())  ps.flags |= PFLAG_WALKIE_ACTIVE;
        if (pl.talking())             ps.flags |= PFLAG_TALKING;
        if (pl.isExhausted())         ps.flags |= PFLAG_EXHAUSTED;

        ps.posX = pl.position().x;
        ps.posY = pl.position().y;
        ps.posZ = pl.position().z;
        ps.yaw = pl.yaw();
        ps.pitch = pl.pitch();
        ps.eyeHeight = pl.eyeHeight();
        ps.battery = pl.battery();
        ps.stamina = pl.stamina();
        ps.flashlightFlicker = pl.flashlightFlicker();
        ps.downedTimer = pl.downedTimer();
        ps.reviveProgress = pl.reviveProgress();
        ps.fearLevel = session.playerFearLevel(i);
        ps.glowsticks = static_cast<int16_t>(clamp(pl.glowsticks(), 0, 32000));
        ps.activeLockerId = static_cast<int16_t>(pl.activeLockerId());
        ps.decoys = static_cast<uint8_t>(pl.decoys());
        ps.flashbangs = static_cast<uint8_t>(pl.flashbangs());
    }

    const auto& doors = session.interactables().doors();
    snap.doors.reserve(doors.size());
    for (const auto& d : doors) {
        NetDoorState nd{};
        nd.id = static_cast<int16_t>(d.id);
        nd.state = static_cast<uint8_t>(d.state);
        if (d.jamTimer > 0.0f) {
            nd.state |= DOOR_STATE_JAMMED_BIT;
        }
        nd.openAmount = d.openAmount;
        nd.forceProgress = d.forceProgress;
        snap.doors.push_back(nd);
    }

    const auto& consoles = session.interactables().dualConsoles();
    snap.dualConsoles.reserve(consoles.size());
    for (const auto& c : consoles) {
        NetDualConsoleState nc{};
        nc.id = static_cast<int16_t>(c.id);
        nc.flags = 0u;
        if (c.isExit)             nc.flags |= CFLAG_IS_EXIT;
        if (c.unlocked)           nc.flags |= CFLAG_UNLOCKED;
        if (c.consoleAActive)     nc.flags |= CFLAG_A_ACTIVE;
        if (c.consoleBActive)     nc.flags |= CFLAG_B_ACTIVE;
        if (c.soloOverrideActive) nc.flags |= CFLAG_SOLO_ACTIVE;
        nc.syncTimer = c.syncTimer;
        nc.soloProgress = c.soloProgress;
        snap.dualConsoles.push_back(nc);
    }

    const auto& pickups = session.interactables().pickups();
    snap.pickupCollectedBits.assign((pickups.size() + 7u) / 8u, 0u);
    for (std::size_t i = 0; i < pickups.size(); ++i) {
        if (pickups[i].collected) {
            snap.pickupCollectedBits[i >> 3u] |= static_cast<uint8_t>(1u << (i & 7u));
        }
    }

    const auto& glows = session.interactables().glowsticks();
    constexpr std::size_t kMaxPackedGlows = 40u;
    const std::size_t startIdx = (glows.size() > kMaxPackedGlows) ? (glows.size() - kMaxPackedGlows) : 0u;
    snap.glowsticks.reserve(glows.size() - startIdx);
    for (std::size_t i = startIdx; i < glows.size(); ++i) {
        const auto& g = glows[i];
        NetGlowstickState ng{};
        ng.id = g.id;
        ng.flags = (g.settled ? GFLAG_SETTLED : 0u) | (g.isFakeMimic ? GFLAG_FAKE_MIMIC : 0u);
        if (g.kind == ProjectileKind::Decoy)     ng.flags |= GFLAG_DECOY;
        if (g.kind == ProjectileKind::Flashbang) ng.flags |= GFLAG_FLASHBANG;
        ng.posX = g.pos.x;
        ng.posY = g.pos.y;
        ng.posZ = g.pos.z;
        ng.r = g.color.r;
        ng.g = g.color.g;
        ng.b = g.color.b;
        ng.age = g.age;
        snap.glowsticks.push_back(ng);
    }

    const auto& monsters = session.monsters().monsters();
    snap.monsters.reserve(monsters.size());
    for (const auto& m : monsters) {
        NetMonsterState nm{};
        nm.id = static_cast<int16_t>(m.id);
        nm.type = static_cast<uint8_t>(m.type);
        nm.state = static_cast<uint8_t>(m.state);
        nm.flags = (m.active ? MFLAG_ACTIVE : 0u) |
                   (m.mimicDisguised ? MFLAG_MIMIC_DISGUISED : 0u) |
                   (m.mimicFlashlightOn ? MFLAG_MIMIC_FLASHLIGHT : 0u);
        nm.posX = m.pos.x;
        nm.posY = m.pos.y;
        nm.posZ = m.pos.z;
        nm.yaw = m.yaw;
        nm.animPhase = m.animPhase;
        nm.alertIntensity = m.alertIntensity;
        nm.headTwitch = m.headTwitch;
        nm.mimicRevealProgress = m.mimicRevealProgress;
        snap.monsters.push_back(nm);
    }

    const RandomEventState& event = session.randomEvents().state();
    snap.eventType = static_cast<uint8_t>(event.type);
    snap.eventSector = static_cast<uint8_t>(event.sector);
    snap.eventRemaining = event.remaining;
    snap.eventX = event.pos.x;
    snap.eventZ = event.pos.z;

    return snap;
}

} // namespace horror

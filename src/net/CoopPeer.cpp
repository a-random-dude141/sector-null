#include "net/CoopPeer.hpp"

#include <algorithm>
#include <array>
#include <chrono>

namespace horror {

namespace {

constexpr size_t MAX_BUFFERED_VOICE_PACKETS = 64;
constexpr size_t MAX_SEEN_RELIABLE_WINDOW = 256;
constexpr size_t MAX_PACKETS_PER_UPDATE = 256;

bool isSeqNewer(uint32_t incoming, uint32_t current) noexcept {
    return static_cast<int32_t>(incoming - current) > 0;
}

uint64_t generateNonce() {
    // The nonce doubles as the resume token, so all 64 bits come from the entropy source.
    std::random_device rd;
    const uint64_t hi = static_cast<uint64_t>(rd());
    const uint64_t lo = static_cast<uint64_t>(rd());
    const uint64_t nonce = (hi << 32) | (lo & 0xFFFFFFFFULL);
    return (nonce != 0ULL) ? nonce : 1ULL;
}

} // namespace

CoopPeer::CoopPeer()
    : dropRng_(0xC00B1337u) {}

CoopPeer::~CoopPeer() {
    disconnect(false);
}

void CoopPeer::resetSessionData() {
    peerEndpoint_ = NetEndpoint{};
    remoteCallsign_.clear();
    clientNonce_ = 0;
    acceptedClientNonce_ = 0;
    assignedPlayerId_ = 1;
    resumeEnabled_ = false;
    resumeAttempt_ = 0;
    reconnectRemaining_ = 0.0f;

    resetLinkState();
    stats_ = NetStats{};
}

void CoopPeer::resetLinkState() {
    helloRetryTimer_ = 0.0f;
    pingTimer_ = 0.0f;
    timeSinceLastRecv_ = 0.0f;

    nextReliableSeq_ = 1;
    nextPingSeq_ = 1;
    pendingReliables_.clear();

    highestRecvReliableSeq_ = 0;
    recvReliableMask_ = 0;
    seenReliableSeqs_.clear();

    hasLatestClientInput_ = false;
    hasEverReceivedInput_ = false;
    latestClientInputSeq_ = 0;
    latestClientInput_ = NetClientInput{};

    hasLatestSnapshot_ = false;
    hasEverReceivedSnapshot_ = false;
    latestSnapshotTick_ = 0;
    latestSnapshot_ = NetWorldSnapshot{};

    hasLatestLobbyState_ = false;
    latestLobbyState_ = NetLobbyState{};

    receivedReliableEvents_.clear();
    receivedVoicePackets_.clear();
}

void CoopPeer::beginReconnect() {
    resetLinkState();
    state_ = PeerConnectionState::Reconnecting;
    ++resumeAttempt_;
    reconnectRemaining_ = RECONNECT_GRACE_SEC;
    // Fresh socket (new local port): datagrams of the old link can no longer reach us.
    socket_.close();
    socket_.open(0, /*enableBroadcast=*/false, /*reuseAddr=*/true);
}

bool CoopPeer::startHost(uint16_t port,
                         uint8_t difficulty,
                         uint64_t seed,
                         const std::string& callsign,
                         uint8_t challengeMode) {
    disconnect(false);
    resetSessionData();

    if (!socket_.open(port, /*enableBroadcast=*/false, /*reuseAddr=*/true)) {
        return false;
    }

    role_ = PeerRole::Host;
    state_ = PeerConnectionState::HostingWaiting;
    lobbyDifficulty_ = difficulty;
    lobbyChallengeMode_ = challengeMode;
    lobbySeed_ = seed;
    localCallsign_ = callsign.empty() ? "HOST" : callsign;
    localLanIp_ = detectLocalLanIpv4();
    return true;
}

bool CoopPeer::startClient(const std::string& hostAddr,
                           uint16_t defaultPort,
                           const std::string& callsign) {
    disconnect(false);
    resetSessionData();

    const std::optional<NetEndpoint> ep = parseEndpoint(hostAddr, defaultPort);
    if (!ep.has_value() || !ep->isValid()) {
        return false;
    }

    if (!socket_.open(0, /*enableBroadcast=*/false, /*reuseAddr=*/true)) {
        return false;
    }

    role_ = PeerRole::Client;
    state_ = PeerConnectionState::Connecting;
    peerEndpoint_ = *ep;
    clientNonce_ = generateNonce();
    localCallsign_ = callsign.empty() ? "PARTNER" : callsign;
    localLanIp_ = detectLocalLanIpv4();
    helloRetryTimer_ = HELLO_RETRY_INTERVAL_SEC;

    sendHelloNow();
    return true;
}

void CoopPeer::disconnect(bool sendNotice) {
    if (sendNotice &&
        (state_ == PeerConnectionState::Connected || state_ == PeerConnectionState::Reconnecting) &&
        peerEndpoint_.isValid() &&
        socket_.isOpen()) {
        NetReliableEvent ev{};
        ev.seq = nextReliableSeq_++;
        ev.type = NetReliableEventType::Disconnect;
        ev.actorId = (role_ == PeerRole::Host) ? 0u : static_cast<uint8_t>(assignedPlayerId_);
        const std::vector<uint8_t> bytes = serializeReliableEvent(ev);
        if (!bytes.empty()) {
            // Send twice as best-effort courtesy before closing the socket.
            sendPacketRaw(peerEndpoint_, bytes, /*allowDrop=*/false);
            sendPacketRaw(peerEndpoint_, bytes, /*allowDrop=*/false);
        }
    }

    socket_.close();
    role_ = PeerRole::None;
    state_ = PeerConnectionState::Disconnected;
    peerEndpoint_ = NetEndpoint{};
    pendingReliables_.clear();
    resumeEnabled_ = false;
}

void CoopPeer::updateHostLobbyConfig(uint8_t difficulty, uint64_t seed, uint8_t challengeMode) {
    lobbyDifficulty_ = difficulty;
    if (challengeMode != 255u) {
        lobbyChallengeMode_ = challengeMode;
    }
    lobbySeed_ = seed;

    if (role_ == PeerRole::Host && state_ == PeerConnectionState::Connected) {
        NetReliableEvent ev{};
        ev.type = NetReliableEventType::LobbyConfigSync;
        ev.actorId = 0;
        ev.subType = difficulty;
        ev.modeParam = lobbyChallengeMode_;
        ev.param64 = seed;
        sendReliableEvent(std::move(ev));
    }
}

void CoopPeer::update(float dt) {
    const float safeDt = std::max(0.0f, dt);

    if (state_ == PeerConnectionState::Reconnecting) {
        reconnectRemaining_ -= safeDt;
        if (reconnectRemaining_ <= 0.0f) {
            state_ = PeerConnectionState::TimedOut;
            return;
        }
        if (!socket_.isOpen() &&
            !socket_.open(0, /*enableBroadcast=*/false, /*reuseAddr=*/true)) {
            return;
        }
    }

    if (!socket_.isOpen() ||
        state_ == PeerConnectionState::Disconnected ||
        state_ == PeerConnectionState::TimedOut) {
        return;
    }

    // 1. Drain all queued incoming UDP datagrams.
    std::array<uint8_t, MAX_UDP_BUFFER_SIZE> recvBuf{};
    NetEndpoint sender{};
    bool receivedPeerTraffic = false;
    for (size_t i = 0; i < MAX_PACKETS_PER_UPDATE; ++i) {
        const int n = socket_.recvFrom(recvBuf.data(), recvBuf.size(), sender);
        if (n <= 0) {
            break;
        }
        ++stats_.packetsRecv;
        stats_.bytesRecv += static_cast<uint64_t>(n);
        if (handleIncomingPacket(recvBuf.data(), static_cast<size_t>(n), sender)) {
            receivedPeerTraffic = true;
        }
        if (state_ == PeerConnectionState::Disconnected) {
            return;
        }
    }

    // 2. Client handshake retry + timeout.
    if (state_ == PeerConnectionState::Connecting) {
        if (!receivedPeerTraffic) {
            timeSinceLastRecv_ += safeDt;
        }
        if (timeSinceLastRecv_ >= CONNECTION_TIMEOUT_SEC) {
            state_ = PeerConnectionState::TimedOut;
            pendingReliables_.clear();
            return;
        }
        helloRetryTimer_ -= safeDt;
        if (helloRetryTimer_ <= 0.0f) {
            sendHelloNow();
            helloRetryTimer_ = HELLO_RETRY_INTERVAL_SEC;
        }
        return;
    }

    if (state_ == PeerConnectionState::Reconnecting) {
        helloRetryTimer_ -= safeDt;
        if (helloRetryTimer_ <= 0.0f) {
            sendHelloNow();
            helloRetryTimer_ = HELLO_RETRY_INTERVAL_SEC;
        }
        return;
    }

    // 3. Active connection maintenance: timeout, reliable resends, heartbeat ping.
    if (state_ == PeerConnectionState::Connected) {
        if (!receivedPeerTraffic) {
            timeSinceLastRecv_ += safeDt;
        }
        if (timeSinceLastRecv_ >= CONNECTION_TIMEOUT_SEC) {
            if (resumeEnabled_ && role_ == PeerRole::Client) {
                beginReconnect();
                return;
            }
            state_ = PeerConnectionState::TimedOut;
            pendingReliables_.clear();
            return;
        }

        for (PendingReliable& entry : pendingReliables_) {
            entry.resendTimer -= safeDt;
            if (entry.resendTimer <= 0.0f) {
                sendPacketRaw(peerEndpoint_, entry.packetBytes, /*allowDrop=*/true);
                entry.resendTimer = RELIABLE_RESEND_INTERVAL_SEC;
                ++entry.attempts;
                ++stats_.reliableResends;
            }
        }

        pingTimer_ -= safeDt;
        if (pingTimer_ <= 0.0f) {
            sendPingNow();
            pingTimer_ = PING_INTERVAL_SEC;
        }
    }
}

bool CoopPeer::sendClientInput(const NetClientInput& input) {
    if (state_ != PeerConnectionState::Connected || !peerEndpoint_.isValid()) {
        return false;
    }
    const std::vector<uint8_t> packet = serializeClientInput(input);
    if (packet.empty()) {
        return false;
    }
    return sendPacketRaw(peerEndpoint_, packet, /*allowDrop=*/true);
}

bool CoopPeer::sendWorldSnapshot(const NetWorldSnapshot& snapshot) {
    if (state_ != PeerConnectionState::Connected || !peerEndpoint_.isValid()) {
        return false;
    }
    const std::vector<uint8_t> packet = serializeWorldSnapshot(snapshot);
    if (packet.empty()) {
        return false;
    }
    return sendPacketRaw(peerEndpoint_, packet, /*allowDrop=*/true);
}

bool CoopPeer::sendReliableEvent(NetReliableEvent ev) {
    if (state_ != PeerConnectionState::Connected || !peerEndpoint_.isValid()) {
        return false;
    }

    ev.seq = nextReliableSeq_++;
    std::vector<uint8_t> packet = serializeReliableEvent(ev);
    if (packet.empty()) {
        return false;
    }

    sendPacketRaw(peerEndpoint_, packet, /*allowDrop=*/true);

    PendingReliable pending{};
    pending.seq = ev.seq;
    pending.packetBytes = std::move(packet);
    pending.resendTimer = RELIABLE_RESEND_INTERVAL_SEC;
    pending.attempts = 1;
    pendingReliables_.push_back(std::move(pending));
    return true;
}

bool CoopPeer::sendVoicePacket(const NetVoicePacket& voice) {
    if (state_ != PeerConnectionState::Connected || !peerEndpoint_.isValid()) {
        return false;
    }
    const std::vector<uint8_t> packet = serializeVoicePacket(voice);
    if (packet.empty()) {
        return false;
    }
    return sendPacketRaw(peerEndpoint_, packet, /*allowDrop=*/true);
}

bool CoopPeer::sendLobbyAction(const NetLobbyAction& action) {
    if (state_ != PeerConnectionState::Connected || !peerEndpoint_.isValid()) {
        return false;
    }
    const std::vector<uint8_t> packet = serializeLobbyAction(action);
    if (packet.empty()) {
        return false;
    }
    return sendPacketRaw(peerEndpoint_, packet, /*allowDrop=*/true);
}

bool CoopPeer::takeLatestClientInput(NetClientInput& out) {
    if (!hasLatestClientInput_) {
        return false;
    }
    out = latestClientInput_;
    hasLatestClientInput_ = false;
    return true;
}

bool CoopPeer::takeLatestSnapshot(NetWorldSnapshot& out) {
    if (!hasLatestSnapshot_) {
        return false;
    }
    out = latestSnapshot_;
    hasLatestSnapshot_ = false;
    return true;
}

bool CoopPeer::takeLatestLobbyState(NetLobbyState& out) {
    if (!hasLatestLobbyState_) {
        return false;
    }
    out = latestLobbyState_;
    hasLatestLobbyState_ = false;
    return true;
}

std::vector<NetReliableEvent> CoopPeer::consumeReliableEvents() {
    std::vector<NetReliableEvent> out;
    out.swap(receivedReliableEvents_);
    return out;
}

std::vector<NetVoicePacket> CoopPeer::consumeVoicePackets() {
    std::vector<NetVoicePacket> out;
    out.swap(receivedVoicePackets_);
    return out;
}

void CoopPeer::setSimulatedDropRate(float rate) noexcept {
    simulatedDropRate_ = std::clamp(rate, 0.0f, 1.0f);
}

bool CoopPeer::sendPacketRaw(const NetEndpoint& dest, const std::vector<uint8_t>& packet, bool allowDrop) {
    if (!socket_.isOpen() || !dest.isValid() || packet.empty()) {
        return false;
    }
    if (allowDrop && simulatedDropRate_ > 0.0f) {
        if (simulatedDropRate_ >= 1.0f) {
            return false;
        }
        std::uniform_real_distribution<float> dist(0.0f, 1.0f);
        if (dist(dropRng_) < simulatedDropRate_) {
            return false;
        }
    }

    const int sent = socket_.sendTo(dest, packet.data(), packet.size());
    if (sent <= 0) {
        return false;
    }
    ++stats_.packetsSent;
    stats_.bytesSent += static_cast<uint64_t>(sent);
    return true;
}

void CoopPeer::sendHelloNow() {
    NetHello hello{};
    hello.clientNonce = clientNonce_;
    hello.callsign = localCallsign_;
    hello.resumeAttempt = resumeAttempt_;
    const std::vector<uint8_t> packet = serializeHello(hello);
    sendPacketRaw(peerEndpoint_, packet, /*allowDrop=*/true);
}

void CoopPeer::sendWelcomeNow(const NetEndpoint& dest) {
    NetWelcome welcome{};
    welcome.assignedPlayerId = 1;
    welcome.difficulty = lobbyDifficulty_;
    welcome.challengeMode = lobbyChallengeMode_;
    welcome.seed = lobbySeed_;
    welcome.hostCallsign = localCallsign_;
    const std::vector<uint8_t> packet = serializeWelcome(welcome);
    sendPacketRaw(dest, packet, /*allowDrop=*/true);
}

void CoopPeer::sendPingNow() {
    NetPing ping{};
    ping.seq = nextPingSeq_++;
    ping.timestampUs = monotonicNowUs();
    const std::vector<uint8_t> packet = serializePing(ping);
    sendPacketRaw(peerEndpoint_, packet, /*allowDrop=*/true);
}

void CoopPeer::sendReliableAckNow(uint32_t ackSeq, uint32_t ackMask) {
    if (!peerEndpoint_.isValid()) {
        return;
    }
    NetReliableAck ack{};
    ack.ackSeq = ackSeq;
    ack.ackBitmask = ackMask;
    const std::vector<uint8_t> packet = serializeReliableAck(ack);
    sendPacketRaw(peerEndpoint_, packet, /*allowDrop=*/true);
}

bool CoopPeer::handleIncomingPacket(const uint8_t* data, size_t len, const NetEndpoint& sender) {
    ByteReader reader(data, len);
    PacketType type{};
    if (!readPacketHeader(reader, type)) {
        return false;
    }

    // Handshake: Host accepts Hello.
    if (type == PacketType::Hello) {
        if (role_ != PeerRole::Host) {
            return false;
        }
        NetHello hello{};
        if (!deserializeHelloPayload(reader, hello)) {
            return false;
        }
        if (state_ == PeerConnectionState::HostingWaiting) {
            peerEndpoint_ = sender;
            acceptedClientNonce_ = hello.clientNonce;
            remoteCallsign_ = hello.callsign.empty() ? "PARTNER" : hello.callsign;
            state_ = PeerConnectionState::Connected;
            timeSinceLastRecv_ = 0.0f;
            pingTimer_ = PING_INTERVAL_SEC;
            sendWelcomeNow(sender);
            return true;
        }
        if (state_ == PeerConnectionState::Connected &&
            sender == peerEndpoint_ &&
            hello.clientNonce == acceptedClientNonce_) {
            // Client missed our initial Welcome; resend cleanly.
            timeSinceLastRecv_ = 0.0f;
            sendWelcomeNow(sender);
            return true;
        }
        return false;
    }

    // Handshake: Client accepts Welcome from target Host.
    if (type == PacketType::Welcome) {
        if (role_ != PeerRole::Client || sender != peerEndpoint_) {
            return false;
        }
        NetWelcome welcome{};
        if (!deserializeWelcomePayload(reader, welcome)) {
            return false;
        }
        if (state_ == PeerConnectionState::Connecting || state_ == PeerConnectionState::Reconnecting) {
            assignedPlayerId_ = (welcome.assignedPlayerId == 0u) ? 0 : 1;
            lobbyDifficulty_ = welcome.difficulty;
            lobbyChallengeMode_ = welcome.challengeMode;
            lobbySeed_ = welcome.seed;
            remoteCallsign_ = welcome.hostCallsign.empty() ? "HOST" : welcome.hostCallsign;
            state_ = PeerConnectionState::Connected;
            timeSinceLastRecv_ = 0.0f;
            pingTimer_ = PING_INTERVAL_SEC;
            sendPingNow();
            return true;
        }
        if (state_ == PeerConnectionState::Connected) {
            assignedPlayerId_ = (welcome.assignedPlayerId == 0u) ? 0 : 1;
            lobbyDifficulty_ = welcome.difficulty;
            lobbyChallengeMode_ = welcome.challengeMode;
            timeSinceLastRecv_ = 0.0f;
            return true;
        }
        return false;
    }

    // All remaining packets require an active connection and matching peer endpoint.
    if (state_ != PeerConnectionState::Connected || sender != peerEndpoint_) {
        return false;
    }

    switch (type) {
        case PacketType::ClientInput: {
            if (role_ != PeerRole::Host) return false;
            NetClientInput input{};
            if (!deserializeClientInputPayload(reader, input)) return false;
            timeSinceLastRecv_ = 0.0f;
            if (!hasEverReceivedInput_ ||
                (input.seq == 0 && latestClientInputSeq_ == 0) ||
                isSeqNewer(input.seq, latestClientInputSeq_)) {
                latestClientInput_ = input;
                latestClientInputSeq_ = input.seq;
                hasLatestClientInput_ = true;
                hasEverReceivedInput_ = true;
            }
            return true;
        }

        case PacketType::WorldSnapshot: {
            if (role_ != PeerRole::Client) return false;
            NetWorldSnapshot snap{};
            if (!deserializeWorldSnapshotPayload(reader, snap)) return false;
            timeSinceLastRecv_ = 0.0f;
            if (!hasEverReceivedSnapshot_ ||
                (snap.tick == 0 && latestSnapshotTick_ == 0) ||
                isSeqNewer(snap.tick, latestSnapshotTick_)) {
                latestSnapshot_ = std::move(snap);
                latestSnapshotTick_ = latestSnapshot_.tick;
                hasLatestSnapshot_ = true;
                hasEverReceivedSnapshot_ = true;
            }
            return true;
        }

        case PacketType::ReliableEvent: {
            NetReliableEvent ev{};
            if (!deserializeReliableEventPayload(reader, ev)) return false;
            timeSinceLastRecv_ = 0.0f;
            handleReliableEvent(ev);
            return true;
        }

        case PacketType::ReliableAck: {
            NetReliableAck ack{};
            if (!deserializeReliableAckPayload(reader, ack)) return false;
            timeSinceLastRecv_ = 0.0f;
            handleReliableAck(ack);
            return true;
        }

        case PacketType::Voice: {
            NetVoicePacket voice{};
            if (!deserializeVoicePacketPayload(reader, voice)) return false;
            timeSinceLastRecv_ = 0.0f;
            if (receivedVoicePackets_.size() >= MAX_BUFFERED_VOICE_PACKETS) {
                receivedVoicePackets_.erase(receivedVoicePackets_.begin());
            }
            receivedVoicePackets_.push_back(std::move(voice));
            return true;
        }

        case PacketType::Ping: {
            NetPing ping{};
            if (!deserializePingPayload(reader, ping)) return false;
            timeSinceLastRecv_ = 0.0f;
            NetPong pong{};
            pong.seq = ping.seq;
            pong.echoedTimestampUs = ping.timestampUs;
            const std::vector<uint8_t> packet = serializePong(pong);
            sendPacketRaw(peerEndpoint_, packet, /*allowDrop=*/true);
            return true;
        }

        case PacketType::Pong: {
            NetPong pong{};
            if (!deserializePongPayload(reader, pong)) return false;
            timeSinceLastRecv_ = 0.0f;
            const uint64_t nowUs = monotonicNowUs();
            if (nowUs >= pong.echoedTimestampUs) {
                const float sampleMs = static_cast<float>(nowUs - pong.echoedTimestampUs) * 0.001f;
                if (stats_.rttMs <= 0.0f) {
                    stats_.rttMs = sampleMs;
                } else {
                    stats_.rttMs = stats_.rttMs * 0.75f + sampleMs * 0.25f;
                }
            }
            return true;
        }

        case PacketType::LobbyState: {
            if (role_ != PeerRole::Client) return false;
            NetLobbyState lobby{};
            if (!deserializeLobbyStatePayload(reader, lobby)) return false;
            timeSinceLastRecv_ = 0.0f;
            lobbyDifficulty_ = lobby.difficulty;
            lobbyChallengeMode_ = lobby.challengeMode;
            lobbySeed_ = lobby.seed;
            latestLobbyState_ = std::move(lobby);
            hasLatestLobbyState_ = true;
            return true;
        }

        case PacketType::Hello:
        case PacketType::Welcome:
        case PacketType::LanBeacon:
        case PacketType::LobbyAction:
            return false;
    }
    return false;
}

void CoopPeer::handleReliableEvent(const NetReliableEvent& ev) {
    if (ev.seq == 0) {
        return;
    }

    const bool tooOld = (highestRecvReliableSeq_ > MAX_SEEN_RELIABLE_WINDOW) &&
                        (ev.seq < highestRecvReliableSeq_ - MAX_SEEN_RELIABLE_WINDOW);
    const bool alreadySeen = tooOld || (seenReliableSeqs_.find(ev.seq) != seenReliableSeqs_.end());

    if (!alreadySeen) {
        seenReliableSeqs_.insert(ev.seq);

        if (highestRecvReliableSeq_ == 0) {
            highestRecvReliableSeq_ = ev.seq;
            recvReliableMask_ = 0;
        } else if (ev.seq > highestRecvReliableSeq_) {
            const uint32_t diff = ev.seq - highestRecvReliableSeq_;
            if (diff >= 32u) {
                recvReliableMask_ = (diff == 32u) ? (1u << 31) : 0u;
            } else {
                recvReliableMask_ = (recvReliableMask_ << diff) | (1u << (diff - 1u));
            }
            highestRecvReliableSeq_ = ev.seq;
        } else if (ev.seq < highestRecvReliableSeq_) {
            const uint32_t diff = highestRecvReliableSeq_ - ev.seq;
            if (diff >= 1u && diff <= 32u) {
                recvReliableMask_ |= (1u << (diff - 1u));
            }
        }

        // Prune old entries from seen set to bound memory over long sessions.
        if (seenReliableSeqs_.size() > MAX_SEEN_RELIABLE_WINDOW * 2u &&
            highestRecvReliableSeq_ > MAX_SEEN_RELIABLE_WINDOW) {
            const uint32_t minKeep = highestRecvReliableSeq_ - static_cast<uint32_t>(MAX_SEEN_RELIABLE_WINDOW);
            for (auto it = seenReliableSeqs_.begin(); it != seenReliableSeqs_.end();) {
                if (*it < minKeep) {
                    it = seenReliableSeqs_.erase(it);
                } else {
                    ++it;
                }
            }
        }

        if (ev.type == NetReliableEventType::LobbyConfigSync && role_ == PeerRole::Client) {
            lobbyDifficulty_ = ev.subType;
            lobbyChallengeMode_ = ev.modeParam;
            lobbySeed_ = ev.param64;
        } else if (ev.type == NetReliableEventType::ReturnToLobby) {
            hasLatestSnapshot_ = false;
            hasEverReceivedSnapshot_ = false;
            latestSnapshotTick_ = 0;
            hasLatestClientInput_ = false;
            hasEverReceivedInput_ = false;
            latestClientInputSeq_ = 0;
        } else if (ev.type == NetReliableEventType::StartRun) {
            if (role_ == PeerRole::Client) {
                lobbyDifficulty_ = ev.subType;
                lobbyChallengeMode_ = ev.modeParam;
                lobbySeed_ = ev.param64;
            }
            if (!hasLatestSnapshot_ || latestSnapshot_.seed != ev.param64) {
                hasLatestSnapshot_ = false;
                hasEverReceivedSnapshot_ = false;
                latestSnapshotTick_ = 0;
            }
            hasLatestClientInput_ = false;
            hasEverReceivedInput_ = false;
            latestClientInputSeq_ = 0;
        }

        receivedReliableEvents_.push_back(ev);
    }

    // Always ACK (including duplicates whose original ACK may have been lost).
    sendReliableAckNow(highestRecvReliableSeq_, recvReliableMask_);
    if (highestRecvReliableSeq_ > ev.seq && (highestRecvReliableSeq_ - ev.seq) > 32u) {
        sendReliableAckNow(ev.seq, 0u);
    }

    if (ev.type == NetReliableEventType::Disconnect) {
        state_ = PeerConnectionState::Disconnected;
        pendingReliables_.clear();
        peerEndpoint_ = NetEndpoint{};
    }
}

void CoopPeer::handleReliableAck(const NetReliableAck& ack) {
    if (ack.ackSeq == 0 || pendingReliables_.empty()) {
        return;
    }

    pendingReliables_.erase(
        std::remove_if(pendingReliables_.begin(), pendingReliables_.end(), [&](const PendingReliable& p) {
            if (p.seq == ack.ackSeq) {
                return true;
            }
            if (p.seq < ack.ackSeq) {
                const uint32_t diff = ack.ackSeq - p.seq;
                if (diff >= 1u && diff <= 32u) {
                    return (ack.ackBitmask & (1u << (diff - 1u))) != 0u;
                }
            }
            return false;
        }),
        pendingReliables_.end());
}

uint64_t CoopPeer::monotonicNowUs() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

} // namespace horror

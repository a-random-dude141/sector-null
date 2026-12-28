#include "net/DedicatedNetHost.hpp"

#include <algorithm>
#include <array>
#include <chrono>

namespace horror {

namespace {

constexpr size_t MAX_BUFFERED_VOICE_METRICS = 128;
constexpr size_t MAX_SEEN_RELIABLE_WINDOW = 256;
constexpr size_t MAX_PACKETS_PER_UPDATE = 512;

bool isSeqNewer(uint32_t incoming, uint32_t current) noexcept {
    return static_cast<int32_t>(incoming - current) > 0;
}

} // namespace

DedicatedNetHost::DedicatedNetHost()
    : dropRng_(0xD3D1C47Eu) {}

DedicatedNetHost::~DedicatedNetHost() {
    stop(false);
}

bool DedicatedNetHost::start(uint16_t port,
                             uint8_t difficulty,
                             uint64_t seed,
                             const std::string& serverName,
                             uint8_t challengeMode) {
    stop(false);

    if (!socket_.open(port, /*enableBroadcast=*/false, /*reuseAddr=*/true)) {
        return false;
    }

    for (auto& slot : slots_) {
        slot.reset();
    }
    receivedLobbyActions_.clear();
    receivedReliableEvents_.clear();
    receivedVoiceMetrics_.clear();
    recentConnects_.clear();
    recentDisconnects_.clear();
    recentReconnects_.clear();
    reservations_ = {};
    stats_ = NetStats{};

    difficulty_ = difficulty;
    challengeMode_ = challengeMode;
    seed_ = seed;
    inMatch_ = false;
    serverName_ = serverName.empty() ? "SECTOR-NULL-SRV" : serverName;
    localLanIp_ = detectLocalLanIpv4();
    return true;
}

void DedicatedNetHost::stop(bool sendDisconnectNotice) {
    if (sendDisconnectNotice && socket_.isOpen()) {
        for (int s = 0; s < MAX_SLOTS; ++s) {
            SlotState& slot = slots_[static_cast<size_t>(s)];
            if (!slot.connected || !slot.endpoint.isValid()) {
                continue;
            }
            NetReliableEvent ev{};
            ev.seq = slot.nextReliableSeq++;
            ev.type = NetReliableEventType::Disconnect;
            ev.actorId = 255u;
            const std::vector<uint8_t> bytes = serializeReliableEvent(ev);
            if (!bytes.empty()) {
                // Best-effort courtesy notice before closing the UDP socket.
                sendPacketRaw(slot.endpoint, bytes, /*allowDrop=*/false);
                sendPacketRaw(slot.endpoint, bytes, /*allowDrop=*/false);
            }
        }
    }

    socket_.close();
    for (auto& slot : slots_) {
        slot.reset();
    }
    reservations_ = {};
    recentReconnects_.clear();
    inMatch_ = false;
}

void DedicatedNetHost::setLobbyMetadata(uint8_t difficulty,
                                        uint64_t seed,
                                        bool inMatch,
                                        const std::string& serverName,
                                        uint8_t challengeMode) {
    difficulty_ = difficulty;
    if (challengeMode != 255u) {
        challengeMode_ = challengeMode;
    }
    seed_ = seed;
    if (!inMatch || !inMatch_) {
        reservations_ = {};
        recentReconnects_.clear();
    }
    inMatch_ = inMatch;
    if (!serverName.empty()) {
        serverName_ = serverName;
    }
}

void DedicatedNetHost::setSlotReady(int slot, bool ready) noexcept {
    if (!isValidSlot(slot)) {
        return;
    }
    SlotState& st = slots_[static_cast<size_t>(slot)];
    if (st.connected) {
        st.ready = ready;
    }
}

void DedicatedNetHost::clearAllReady() noexcept {
    for (auto& slot : slots_) {
        slot.ready = false;
    }
}

void DedicatedNetHost::resetInputTracking() noexcept {
    for (auto& slot : slots_) {
        slot.hasLatestInput = false;
        slot.hasEverReceivedInput = false;
        slot.latestInputSeq = 0;
        slot.latestInput = NetClientInput{};
    }
}

void DedicatedNetHost::update(float dt) {
    const float safeDt = std::max(0.0f, dt);
    if (!socket_.isOpen()) {
        return;
    }

    std::array<bool, MAX_SLOTS> receivedTraffic{false, false};
    std::array<uint8_t, MAX_UDP_BUFFER_SIZE> recvBuf{};
    NetEndpoint sender{};

    for (size_t i = 0; i < MAX_PACKETS_PER_UPDATE; ++i) {
        const int n = socket_.recvFrom(recvBuf.data(), recvBuf.size(), sender);
        if (n <= 0) {
            break;
        }
        ++stats_.packetsRecv;
        stats_.bytesRecv += static_cast<uint64_t>(n);

        const int activeSlot = handleIncomingPacket(recvBuf.data(), static_cast<size_t>(n), sender);
        if (isValidSlot(activeSlot)) {
            receivedTraffic[static_cast<size_t>(activeSlot)] = true;
        }
    }

    for (Reservation& res : reservations_) {
        res.remainingSec = std::max(0.0f, res.remainingSec - safeDt);
    }

    // Per-slot timeout, reliable retransmission, and RTT ping heartbeat.
    for (int s = 0; s < MAX_SLOTS; ++s) {
        SlotState& slot = slots_[static_cast<size_t>(s)];
        if (!slot.connected) {
            continue;
        }

        if (!receivedTraffic[static_cast<size_t>(s)]) {
            slot.timeoutTimer += safeDt;
        }
        if (slot.timeoutTimer >= CONNECTION_TIMEOUT_SEC) {
            if (inMatch_ && slot.clientNonce != 0u) {
                reservations_[static_cast<size_t>(s)] = Reservation{
                    slot.clientNonce, slot.handledResumeAttempt, slot.callsign, RECONNECT_GRACE_SEC};
            }
            disconnectSlotInternal(s, /*recordDisconnect=*/true);
            continue;
        }

        for (PendingReliable& entry : slot.pendingReliables) {
            entry.resendTimer -= safeDt;
            if (entry.resendTimer <= 0.0f) {
                sendPacketRaw(slot.endpoint, entry.packetBytes, /*allowDrop=*/true);
                entry.resendTimer = RELIABLE_RESEND_INTERVAL_SEC;
                ++entry.attempts;
                ++stats_.reliableResends;
            }
        }

        slot.pingTimer -= safeDt;
        if (slot.pingTimer <= 0.0f) {
            sendPingNow(s);
            slot.pingTimer = PING_INTERVAL_SEC;
        }
    }
}

bool DedicatedNetHost::sendLobbyStateTo(int slot, const NetLobbyState& state) {
    if (!isValidSlot(slot)) {
        return false;
    }
    const SlotState& st = slots_[static_cast<size_t>(slot)];
    if (!st.connected || !st.endpoint.isValid()) {
        return false;
    }
    const std::vector<uint8_t> packet = serializeLobbyState(state);
    if (packet.empty()) {
        return false;
    }
    return sendPacketRaw(st.endpoint, packet, /*allowDrop=*/true);
}

void DedicatedNetHost::sendLobbyStateToAll(const NetLobbyState& state) {
    const std::vector<uint8_t> packet = serializeLobbyState(state);
    if (packet.empty()) {
        return;
    }
    for (const auto& slot : slots_) {
        if (slot.connected && slot.endpoint.isValid()) {
            sendPacketRaw(slot.endpoint, packet, /*allowDrop=*/true);
        }
    }
}

bool DedicatedNetHost::sendWorldSnapshotTo(int slot, const NetWorldSnapshot& snapshot) {
    if (!isValidSlot(slot)) {
        return false;
    }
    const SlotState& st = slots_[static_cast<size_t>(slot)];
    if (!st.connected || !st.endpoint.isValid()) {
        return false;
    }
    const std::vector<uint8_t> packet = serializeWorldSnapshot(snapshot);
    if (packet.empty()) {
        return false;
    }
    return sendPacketRaw(st.endpoint, packet, /*allowDrop=*/true);
}

void DedicatedNetHost::sendWorldSnapshotToAll(const NetWorldSnapshot& snapshot) {
    const std::vector<uint8_t> packet = serializeWorldSnapshot(snapshot);
    if (packet.empty()) {
        return;
    }
    for (const auto& slot : slots_) {
        if (slot.connected && slot.endpoint.isValid()) {
            sendPacketRaw(slot.endpoint, packet, /*allowDrop=*/true);
        }
    }
}

bool DedicatedNetHost::sendReliableEventTo(int slot, NetReliableEvent ev) {
    if (!isValidSlot(slot)) {
        return false;
    }
    SlotState& st = slots_[static_cast<size_t>(slot)];
    if (!st.connected || !st.endpoint.isValid()) {
        return false;
    }

    ev.seq = st.nextReliableSeq++;
    std::vector<uint8_t> packet = serializeReliableEvent(ev);
    if (packet.empty()) {
        return false;
    }

    sendPacketRaw(st.endpoint, packet, /*allowDrop=*/true);

    PendingReliable pending{};
    pending.seq = ev.seq;
    pending.packetBytes = std::move(packet);
    pending.resendTimer = RELIABLE_RESEND_INTERVAL_SEC;
    pending.attempts = 1;
    st.pendingReliables.push_back(std::move(pending));
    return true;
}

void DedicatedNetHost::sendReliableEventToAll(NetReliableEvent ev) {
    for (int s = 0; s < MAX_SLOTS; ++s) {
        if (slots_[static_cast<size_t>(s)].connected) {
            sendReliableEventTo(s, ev);
        }
    }
}

bool DedicatedNetHost::hasLatestClientInput(int slot) const noexcept {
    if (!isValidSlot(slot)) {
        return false;
    }
    return slots_[static_cast<size_t>(slot)].hasLatestInput;
}

bool DedicatedNetHost::takeLatestClientInput(int slot, NetClientInput& out) {
    if (!isValidSlot(slot)) {
        return false;
    }
    SlotState& st = slots_[static_cast<size_t>(slot)];
    if (!st.hasLatestInput) {
        return false;
    }
    out = st.latestInput;
    st.hasLatestInput = false;
    return true;
}

std::vector<std::pair<int, NetLobbyAction>> DedicatedNetHost::consumeLobbyActions() {
    std::vector<std::pair<int, NetLobbyAction>> out;
    out.swap(receivedLobbyActions_);
    return out;
}

std::vector<std::pair<int, NetReliableEvent>> DedicatedNetHost::consumeReliableEvents() {
    std::vector<std::pair<int, NetReliableEvent>> out;
    out.swap(receivedReliableEvents_);
    return out;
}

std::vector<DedicatedVoiceMetric> DedicatedNetHost::consumeVoiceMetrics() {
    std::vector<DedicatedVoiceMetric> out;
    out.swap(receivedVoiceMetrics_);
    return out;
}

std::vector<int> DedicatedNetHost::consumeConnects() {
    std::vector<int> out;
    out.swap(recentConnects_);
    return out;
}

std::vector<int> DedicatedNetHost::consumeDisconnects() {
    std::vector<int> out;
    out.swap(recentDisconnects_);
    return out;
}

std::vector<int> DedicatedNetHost::consumeReconnects() {
    std::vector<int> out;
    out.swap(recentReconnects_);
    return out;
}

bool DedicatedNetHost::hasReservations() const noexcept {
    return std::any_of(reservations_.begin(), reservations_.end(),
                       [](const Reservation& r) { return r.remainingSec > 0.0f; });
}

bool DedicatedNetHost::isSlotConnected(int slot) const noexcept {
    if (!isValidSlot(slot)) {
        return false;
    }
    return slots_[static_cast<size_t>(slot)].connected;
}

bool DedicatedNetHost::isSlotReady(int slot) const noexcept {
    if (!isValidSlot(slot)) {
        return false;
    }
    const SlotState& st = slots_[static_cast<size_t>(slot)];
    return st.connected && st.ready;
}

int DedicatedNetHost::connectedCount() const noexcept {
    int count = 0;
    for (const auto& slot : slots_) {
        if (slot.connected) {
            ++count;
        }
    }
    return count;
}

DedicatedClientSlotInfo DedicatedNetHost::slotInfo(int slot) const {
    DedicatedClientSlotInfo info{};
    if (!isValidSlot(slot)) {
        return info;
    }
    const SlotState& st = slots_[static_cast<size_t>(slot)];
    info.connected = st.connected;
    info.ready = st.connected && st.ready;
    info.rttMs = st.rttMs;
    info.callsign = st.callsign;
    info.endpoint = st.endpoint;
    return info;
}

void DedicatedNetHost::setSimulatedDropRate(float rate) noexcept {
    simulatedDropRate_ = std::clamp(rate, 0.0f, 1.0f);
}

int DedicatedNetHost::findSlotByEndpoint(const NetEndpoint& ep) const noexcept {
    for (int s = 0; s < MAX_SLOTS; ++s) {
        const SlotState& st = slots_[static_cast<size_t>(s)];
        if (st.connected && st.endpoint == ep) {
            return s;
        }
    }
    return -1;
}

int DedicatedNetHost::findFirstFreeSlot() const noexcept {
    for (int s = 0; s < MAX_SLOTS; ++s) {
        if (!slots_[static_cast<size_t>(s)].connected) {
            return s;
        }
    }
    return -1;
}

void DedicatedNetHost::occupySlot(int slotIdx,
                                  const NetEndpoint& ep,
                                  const NetHello& hello,
                                  uint64_t nowUs) {
    const std::string callsign = hello.callsign.empty()
        ? ("AGENT-" + std::to_string(slotIdx + 1))
        : hello.callsign;
    SlotState& st = slots_[static_cast<size_t>(slotIdx)];
    st.reset();
    st.connected = true;
    st.endpoint = ep;
    st.clientNonce = hello.clientNonce;
    st.handledResumeAttempt = hello.resumeAttempt;
    st.callsign = callsign;
    st.lastPacketTimeUs = nowUs;
    st.pingTimer = 0.25f;
    reservations_[static_cast<size_t>(slotIdx)] = Reservation{};
    sendWelcomeNow(slotIdx);
}

std::optional<int> DedicatedNetHost::handleResumeHello(const NetHello& hello,
                                                       const NetEndpoint& sender,
                                                       uint64_t nowUs) {
    const int owner = findSlotByEndpoint(sender);
    for (int s = 0; s < MAX_SLOTS; ++s) {
        SlotState& st = slots_[static_cast<size_t>(s)];
        const Reservation& res = reservations_[static_cast<size_t>(s)];
        const bool live = st.connected && st.clientNonce == hello.clientNonce;
        const bool reserved = !st.connected && res.remainingSec > 0.0f && res.clientNonce == hello.clientNonce;
        if (!live && !reserved) {
            continue;
        }
        // Stale attempts (delayed datagrams) and endpoints owned by the other player are ignored.
        const uint32_t handled = live ? st.handledResumeAttempt : res.handledResumeAttempt;
        if (hello.resumeAttempt < handled || (isValidSlot(owner) && owner != s)) {
            return -1;
        }
        if (live && hello.resumeAttempt == handled) {
            // Duplicate of an attempt already handled: resend Welcome, never reset twice.
            st.endpoint = sender;
            st.timeoutTimer = 0.0f;
            st.lastPacketTimeUs = nowUs;
            sendWelcomeNow(s);
            return s;
        }
        occupySlot(s, sender, hello, nowUs);
        (inMatch_ ? recentReconnects_ : recentConnects_).push_back(s);
        return s;
    }
    return std::nullopt;
}

bool DedicatedNetHost::sendPacketRaw(const NetEndpoint& dest,
                                     const std::vector<uint8_t>& packet,
                                     bool allowDrop) {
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

void DedicatedNetHost::sendWelcomeNow(int slot) {
    if (!isValidSlot(slot)) {
        return;
    }
    const SlotState& st = slots_[static_cast<size_t>(slot)];
    if (!st.connected || !st.endpoint.isValid()) {
        return;
    }
    NetWelcome welcome{};
    welcome.assignedPlayerId = static_cast<uint8_t>(slot);
    welcome.difficulty = difficulty_;
    welcome.challengeMode = challengeMode_;
    welcome.seed = seed_;
    welcome.hostCallsign = serverName_;
    const std::vector<uint8_t> packet = serializeWelcome(welcome);
    sendPacketRaw(st.endpoint, packet, /*allowDrop=*/true);
}

void DedicatedNetHost::sendPingNow(int slot) {
    if (!isValidSlot(slot)) {
        return;
    }
    SlotState& st = slots_[static_cast<size_t>(slot)];
    if (!st.connected || !st.endpoint.isValid()) {
        return;
    }
    NetPing ping{};
    ping.seq = st.nextPingSeq++;
    ping.timestampUs = monotonicNowUs();
    const std::vector<uint8_t> packet = serializePing(ping);
    sendPacketRaw(st.endpoint, packet, /*allowDrop=*/true);
}

void DedicatedNetHost::sendReliableAckNow(int slot, uint32_t ackSeq, uint32_t ackMask) {
    if (!isValidSlot(slot)) {
        return;
    }
    const SlotState& st = slots_[static_cast<size_t>(slot)];
    if (!st.connected || !st.endpoint.isValid()) {
        return;
    }
    NetReliableAck ack{};
    ack.ackSeq = ackSeq;
    ack.ackBitmask = ackMask;
    const std::vector<uint8_t> packet = serializeReliableAck(ack);
    sendPacketRaw(st.endpoint, packet, /*allowDrop=*/true);
}

int DedicatedNetHost::handleIncomingPacket(const uint8_t* data, size_t len, const NetEndpoint& sender) {
    ByteReader reader(data, len);
    PacketType type{};
    if (!readPacketHeader(reader, type)) {
        return -1;
    }

    const uint64_t nowUs = monotonicNowUs();

    // 1. Handshake: Hello from existing or new client.
    if (type == PacketType::Hello) {
        NetHello hello{};
        if (!deserializeHelloPayload(reader, hello)) {
            return -1;
        }

        if (hello.resumeAttempt > 0u && hello.clientNonce != 0u) {
            const std::optional<int> resumed = handleResumeHello(hello, sender, nowUs);
            if (resumed.has_value()) {
                return *resumed;
            }
        }

        const int existingSlot = findSlotByEndpoint(sender);
        if (isValidSlot(existingSlot)) {
            SlotState& st = slots_[static_cast<size_t>(existingSlot)];
            if (st.clientNonce == hello.clientNonce) {
                // Client missed our previous Welcome; resend cleanly.
                st.timeoutTimer = 0.0f;
                st.lastPacketTimeUs = nowUs;
                sendWelcomeNow(existingSlot);
                return existingSlot;
            }
            if (!inMatch_) {
                // Same endpoint reconnected cleanly while in Lobby.
                occupySlot(existingSlot, sender, hello, nowUs);
                recentConnects_.push_back(existingSlot);
                return existingSlot;
            }
            return -1;
        }

        // Reject unknown endpoints once a match is already underway or both slots are occupied.
        if (inMatch_) {
            return -1;
        }
        const int freeSlot = findFirstFreeSlot();
        if (!isValidSlot(freeSlot)) {
            return -1;
        }

        occupySlot(freeSlot, sender, hello, nowUs);
        recentConnects_.push_back(freeSlot);
        return freeSlot;
    }

    // 2. All remaining packets must come from a connected client slot.
    const int slotIdx = findSlotByEndpoint(sender);
    if (!isValidSlot(slotIdx)) {
        return -1;
    }

    SlotState& slot = slots_[static_cast<size_t>(slotIdx)];

    switch (type) {
        case PacketType::ClientInput: {
            NetClientInput input{};
            if (!deserializeClientInputPayload(reader, input)) {
                return -1;
            }
            slot.timeoutTimer = 0.0f;
            slot.lastPacketTimeUs = nowUs;
            if (!slot.hasEverReceivedInput ||
                (input.seq == 0 && slot.latestInputSeq == 0) ||
                isSeqNewer(input.seq, slot.latestInputSeq)) {
                slot.latestInput = input;
                slot.latestInputSeq = input.seq;
                slot.hasLatestInput = true;
                slot.hasEverReceivedInput = true;
            }
            return slotIdx;
        }

        case PacketType::LobbyAction: {
            NetLobbyAction action{};
            if (!deserializeLobbyActionPayload(reader, action)) {
                return -1;
            }
            slot.timeoutTimer = 0.0f;
            slot.lastPacketTimeUs = nowUs;
            receivedLobbyActions_.emplace_back(slotIdx, action);
            return slotIdx;
        }

        case PacketType::ReliableEvent: {
            NetReliableEvent ev{};
            if (!deserializeReliableEventPayload(reader, ev)) {
                return -1;
            }
            slot.timeoutTimer = 0.0f;
            slot.lastPacketTimeUs = nowUs;
            handleReliableEvent(slotIdx, ev);
            return slotIdx;
        }

        case PacketType::ReliableAck: {
            NetReliableAck ack{};
            if (!deserializeReliableAckPayload(reader, ack)) {
                return -1;
            }
            slot.timeoutTimer = 0.0f;
            slot.lastPacketTimeUs = nowUs;
            handleReliableAck(slotIdx, ack);
            return slotIdx;
        }

        case PacketType::Voice: {
            NetVoicePacket voice{};
            if (!deserializeVoicePacketPayload(reader, voice)) {
                return -1;
            }
            slot.timeoutTimer = 0.0f;
            slot.lastPacketTimeUs = nowUs;

            // Authoritatively tag sender slot for both server-side AI noise inspection and partner relay.
            voice.senderId = static_cast<uint8_t>(slotIdx);

            if (receivedVoiceMetrics_.size() >= MAX_BUFFERED_VOICE_METRICS) {
                receivedVoiceMetrics_.erase(receivedVoiceMetrics_.begin());
            }
            receivedVoiceMetrics_.push_back(DedicatedVoiceMetric{
                slotIdx,
                voice.rmsLevel,
                (voice.flags & VFLAG_WALKIE_TALKIE) != 0u
            });

            // Immediately relay Opus voice packet over UDP to the other connected slot.
            const int otherIdx = 1 - slotIdx;
            const SlotState& other = slots_[static_cast<size_t>(otherIdx)];
            if (other.connected && other.endpoint.isValid()) {
                const std::vector<uint8_t> relayBytes = serializeVoicePacket(voice);
                if (!relayBytes.empty()) {
                    sendPacketRaw(other.endpoint, relayBytes, /*allowDrop=*/true);
                }
            }
            return slotIdx;
        }

        case PacketType::Ping: {
            NetPing ping{};
            if (!deserializePingPayload(reader, ping)) {
                return -1;
            }
            slot.timeoutTimer = 0.0f;
            slot.lastPacketTimeUs = nowUs;
            NetPong pong{};
            pong.seq = ping.seq;
            pong.echoedTimestampUs = ping.timestampUs;
            const std::vector<uint8_t> packet = serializePong(pong);
            sendPacketRaw(slot.endpoint, packet, /*allowDrop=*/true);
            return slotIdx;
        }

        case PacketType::Pong: {
            NetPong pong{};
            if (!deserializePongPayload(reader, pong)) {
                return -1;
            }
            slot.timeoutTimer = 0.0f;
            slot.lastPacketTimeUs = nowUs;
            if (nowUs >= pong.echoedTimestampUs) {
                const float sampleMs = static_cast<float>(nowUs - pong.echoedTimestampUs) * 0.001f;
                if (slot.rttMs <= 0.0f) {
                    slot.rttMs = sampleMs;
                } else {
                    slot.rttMs = slot.rttMs * 0.75f + sampleMs * 0.25f;
                }
            }
            return slotIdx;
        }

        case PacketType::Hello:
        case PacketType::Welcome:
        case PacketType::WorldSnapshot:
        case PacketType::LanBeacon:
        case PacketType::LobbyState:
            return -1;
    }

    return -1;
}

void DedicatedNetHost::handleReliableEvent(int slotIdx, const NetReliableEvent& ev) {
    if (!isValidSlot(slotIdx) || ev.seq == 0u) {
        return;
    }

    SlotState& slot = slots_[static_cast<size_t>(slotIdx)];

    const bool tooOld = (slot.highestRecvReliableSeq > MAX_SEEN_RELIABLE_WINDOW) &&
                        (ev.seq < slot.highestRecvReliableSeq - MAX_SEEN_RELIABLE_WINDOW);
    const bool alreadySeen = tooOld || (slot.seenReliableSeqs.find(ev.seq) != slot.seenReliableSeqs.end());

    if (!alreadySeen) {
        slot.seenReliableSeqs.insert(ev.seq);

        if (slot.highestRecvReliableSeq == 0u) {
            slot.highestRecvReliableSeq = ev.seq;
            slot.recvReliableMask = 0u;
        } else if (ev.seq > slot.highestRecvReliableSeq) {
            const uint32_t diff = ev.seq - slot.highestRecvReliableSeq;
            if (diff >= 32u) {
                slot.recvReliableMask = (diff == 32u) ? (1u << 31) : 0u;
            } else {
                slot.recvReliableMask = (slot.recvReliableMask << diff) | (1u << (diff - 1u));
            }
            slot.highestRecvReliableSeq = ev.seq;
        } else if (ev.seq < slot.highestRecvReliableSeq) {
            const uint32_t diff = slot.highestRecvReliableSeq - ev.seq;
            if (diff >= 1u && diff <= 32u) {
                slot.recvReliableMask |= (1u << (diff - 1u));
            }
        }

        if (slot.seenReliableSeqs.size() > MAX_SEEN_RELIABLE_WINDOW * 2u &&
            slot.highestRecvReliableSeq > MAX_SEEN_RELIABLE_WINDOW) {
            const uint32_t minKeep =
                slot.highestRecvReliableSeq - static_cast<uint32_t>(MAX_SEEN_RELIABLE_WINDOW);
            for (auto it = slot.seenReliableSeqs.begin(); it != slot.seenReliableSeqs.end();) {
                if (*it < minKeep) {
                    it = slot.seenReliableSeqs.erase(it);
                } else {
                    ++it;
                }
            }
        }

        receivedReliableEvents_.emplace_back(slotIdx, ev);
    }

    sendReliableAckNow(slotIdx, slot.highestRecvReliableSeq, slot.recvReliableMask);
    if (slot.highestRecvReliableSeq > ev.seq && (slot.highestRecvReliableSeq - ev.seq) > 32u) {
        sendReliableAckNow(slotIdx, ev.seq, 0u);
    }

    if (ev.type == NetReliableEventType::Disconnect) {
        disconnectSlotInternal(slotIdx, /*recordDisconnect=*/true);
    }
}

void DedicatedNetHost::handleReliableAck(int slotIdx, const NetReliableAck& ack) {
    if (!isValidSlot(slotIdx) || ack.ackSeq == 0u) {
        return;
    }

    SlotState& slot = slots_[static_cast<size_t>(slotIdx)];
    if (slot.pendingReliables.empty()) {
        return;
    }

    slot.pendingReliables.erase(
        std::remove_if(slot.pendingReliables.begin(), slot.pendingReliables.end(), [&](const PendingReliable& p) {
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
        slot.pendingReliables.end());
}

void DedicatedNetHost::disconnectSlotInternal(int slotIdx, bool recordDisconnect) {
    if (!isValidSlot(slotIdx)) {
        return;
    }
    SlotState& slot = slots_[static_cast<size_t>(slotIdx)];
    if (!slot.connected) {
        return;
    }
    slot.reset();
    if (recordDisconnect) {
        recentDisconnects_.push_back(slotIdx);
    }
}

uint64_t DedicatedNetHost::monotonicNowUs() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

} // namespace horror

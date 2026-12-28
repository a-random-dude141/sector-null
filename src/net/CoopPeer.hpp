#pragma once

#include "net/NetProtocol.hpp"
#include "net/UdpSocket.hpp"

#include <cstdint>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>

namespace horror {

enum class PeerRole : uint8_t {
    None = 0,
    Host,
    Client
};

enum class PeerConnectionState : uint8_t {
    Disconnected = 0,
    HostingWaiting,
    Connecting,
    Connected,
    TimedOut,
    Reconnecting // Client lost an in-match link and is trying to resume it.
};

struct NetStats {
    float rttMs = 0.0f;
    uint64_t packetsSent = 0;
    uint64_t packetsRecv = 0;
    uint64_t bytesSent = 0;
    uint64_t bytesRecv = 0;
    uint32_t reliableResends = 0;
};

class CoopPeer {
public:
    static constexpr float HELLO_RETRY_INTERVAL_SEC = 0.25f;
    static constexpr float RELIABLE_RESEND_INTERVAL_SEC = 0.12f;
    static constexpr float PING_INTERVAL_SEC = 1.0f;
    static constexpr float CONNECTION_TIMEOUT_SEC = 6.0f;

    CoopPeer();
    ~CoopPeer();

    CoopPeer(const CoopPeer&) = delete;
    CoopPeer& operator=(const CoopPeer&) = delete;

    bool startHost(uint16_t port = DEFAULT_COOP_PORT,
                   uint8_t difficulty = 1,
                   uint64_t seed = 1337,
                   const std::string& callsign = "HOST",
                   uint8_t challengeMode = 1);

    bool startClient(const std::string& hostAddr,
                     uint16_t defaultPort = DEFAULT_COOP_PORT,
                     const std::string& callsign = "PARTNER");

    void disconnect(bool sendNotice = true);

    // Client only: while enabled (in a match), a timeout starts a reconnect instead of TimedOut.
    void setResumeEnabled(bool enabled) noexcept { resumeEnabled_ = enabled; }
    float reconnectSecondsRemaining() const noexcept {
        return state_ == PeerConnectionState::Reconnecting ? reconnectRemaining_ : 0.0f;
    }

    void updateHostLobbyConfig(uint8_t difficulty, uint64_t seed, uint8_t challengeMode = 255u);

    void update(float dt);

    // Outgoing sends (return true if queued/dispatched).
    bool sendClientInput(const NetClientInput& input);
    bool sendWorldSnapshot(const NetWorldSnapshot& snapshot);
    bool sendReliableEvent(NetReliableEvent ev);
    bool sendVoicePacket(const NetVoicePacket& voice);
    bool sendLobbyAction(const NetLobbyAction& action);

    // Incoming polls/consumers.
    bool hasLatestClientInput() const noexcept { return hasLatestClientInput_; }
    bool takeLatestClientInput(NetClientInput& out);

    bool hasLatestSnapshot() const noexcept { return hasLatestSnapshot_; }
    bool takeLatestSnapshot(NetWorldSnapshot& out);

    bool hasLatestLobbyState() const noexcept { return hasLatestLobbyState_; }
    bool takeLatestLobbyState(NetLobbyState& out);

    std::vector<NetReliableEvent> consumeReliableEvents();
    std::vector<NetVoicePacket> consumeVoicePackets();

    // State & telemetry getters.
    PeerRole role() const noexcept { return role_; }
    PeerConnectionState connectionState() const noexcept { return state_; }
    bool isConnected() const noexcept { return state_ == PeerConnectionState::Connected; }
    int assignedPlayerId() const noexcept { return assignedPlayerId_; }
    uint16_t localPort() const noexcept { return socket_.localPort(); }
    const std::string& localLanIp() const noexcept { return localLanIp_; }
    NetEndpoint peerEndpoint() const noexcept { return peerEndpoint_; }
    const std::string& remoteCallsign() const noexcept { return remoteCallsign_; }
    uint64_t lobbySeed() const noexcept { return lobbySeed_; }
    uint8_t lobbyDifficulty() const noexcept { return lobbyDifficulty_; }
    uint8_t lobbyChallengeMode() const noexcept { return lobbyChallengeMode_; }
    const NetStats& stats() const noexcept { return stats_; }

    // Optional packet drop simulation (0.0 .. 1.0) for deterministic P2P resilience tests.
    void setSimulatedDropRate(float rate) noexcept;
    float simulatedDropRate() const noexcept { return simulatedDropRate_; }

private:
    struct PendingReliable {
        uint32_t seq = 0;
        std::vector<uint8_t> packetBytes;
        float resendTimer = RELIABLE_RESEND_INTERVAL_SEC;
        uint32_t attempts = 1;
    };

    void resetSessionData();
    void resetLinkState();
    void beginReconnect();
    bool sendPacketRaw(const NetEndpoint& dest, const std::vector<uint8_t>& packet, bool allowDrop = true);
    void sendHelloNow();
    void sendWelcomeNow(const NetEndpoint& dest);
    void sendPingNow();
    void sendReliableAckNow(uint32_t ackSeq, uint32_t ackMask);
    bool handleIncomingPacket(const uint8_t* data, size_t len, const NetEndpoint& sender);
    void handleReliableEvent(const NetReliableEvent& ev);
    void handleReliableAck(const NetReliableAck& ack);
    static uint64_t monotonicNowUs();

    UdpSocket socket_;
    PeerRole role_ = PeerRole::None;
    PeerConnectionState state_ = PeerConnectionState::Disconnected;

    std::string localLanIp_ = "127.0.0.1";
    std::string localCallsign_ = "OPERATIVE";
    std::string remoteCallsign_;

    NetEndpoint peerEndpoint_{};
    uint64_t clientNonce_ = 0;
    uint64_t acceptedClientNonce_ = 0;

    bool resumeEnabled_ = false;
    uint32_t resumeAttempt_ = 0;
    float reconnectRemaining_ = 0.0f;

    uint8_t lobbyDifficulty_ = 1;
    uint8_t lobbyChallengeMode_ = 1;
    uint64_t lobbySeed_ = 1337;
    int assignedPlayerId_ = 1;

    // Timers.
    float helloRetryTimer_ = 0.0f;
    float pingTimer_ = 0.0f;
    float timeSinceLastRecv_ = 0.0f;

    // Sequencing & reliable delivery.
    uint32_t nextReliableSeq_ = 1;
    uint32_t nextPingSeq_ = 1;
    std::vector<PendingReliable> pendingReliables_;

    uint32_t highestRecvReliableSeq_ = 0;
    uint32_t recvReliableMask_ = 0;
    std::unordered_set<uint32_t> seenReliableSeqs_;

    // Latest unreliable streams & queues.
    bool hasLatestClientInput_ = false;
    bool hasEverReceivedInput_ = false;
    uint32_t latestClientInputSeq_ = 0;
    NetClientInput latestClientInput_{};

    bool hasLatestSnapshot_ = false;
    bool hasEverReceivedSnapshot_ = false;
    uint32_t latestSnapshotTick_ = 0;
    NetWorldSnapshot latestSnapshot_{};

    bool hasLatestLobbyState_ = false;
    NetLobbyState latestLobbyState_{};

    std::vector<NetReliableEvent> receivedReliableEvents_;
    std::vector<NetVoicePacket> receivedVoicePackets_;

    NetStats stats_{};

    float simulatedDropRate_ = 0.0f;
    std::mt19937 dropRng_;
};

} // namespace horror

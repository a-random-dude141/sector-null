#pragma once

#include "net/CoopPeer.hpp"
#include "net/NetProtocol.hpp"
#include "net/UdpSocket.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace horror {

struct DedicatedVoiceMetric {
    int slot = 0;
    float rmsLevel = 0.0f;
    bool isWalkieTalkie = false;
};

struct DedicatedClientSlotInfo {
    bool connected = false;
    bool ready = false;
    float rttMs = 0.0f;
    std::string callsign;
    NetEndpoint endpoint{};
};

class DedicatedNetHost {
public:
    static constexpr int MAX_SLOTS = 2;
    static constexpr float RELIABLE_RESEND_INTERVAL_SEC = 0.12f;
    static constexpr float PING_INTERVAL_SEC = 1.0f;
    static constexpr float CONNECTION_TIMEOUT_SEC = 6.0f;

    DedicatedNetHost();
    ~DedicatedNetHost();

    DedicatedNetHost(const DedicatedNetHost&) = delete;
    DedicatedNetHost& operator=(const DedicatedNetHost&) = delete;

    bool start(uint16_t port = DEFAULT_COOP_PORT,
               uint8_t difficulty = 1,
               uint64_t seed = 1337,
               const std::string& serverName = "SECTOR-NULL-SRV",
               uint8_t challengeMode = 1);

    void stop(bool sendDisconnectNotice = true);

    void update(float dt);

    // Updates lobby metadata echoed in NetWelcome and controls mid-match admission.
    // challengeMode == 255 keeps the currently configured challengeMode unchanged.
    void setLobbyMetadata(uint8_t difficulty,
                          uint64_t seed,
                          bool inMatch,
                          const std::string& serverName = "",
                          uint8_t challengeMode = 255u);

    void setSlotReady(int slot, bool ready) noexcept;
    void clearAllReady() noexcept;
    void resetInputTracking() noexcept;

    // Outgoing sends.
    bool sendLobbyStateTo(int slot, const NetLobbyState& state);
    void sendLobbyStateToAll(const NetLobbyState& state);

    bool sendWorldSnapshotTo(int slot, const NetWorldSnapshot& snapshot);
    void sendWorldSnapshotToAll(const NetWorldSnapshot& snapshot);

    bool sendReliableEventTo(int slot, NetReliableEvent ev);
    void sendReliableEventToAll(NetReliableEvent ev);

    // Incoming polls & consumers.
    bool hasLatestClientInput(int slot) const noexcept;
    bool takeLatestClientInput(int slot, NetClientInput& out);

    std::vector<std::pair<int, NetLobbyAction>> consumeLobbyActions();
    std::vector<std::pair<int, NetReliableEvent>> consumeReliableEvents();
    std::vector<DedicatedVoiceMetric> consumeVoiceMetrics();
    std::vector<int> consumeConnects();
    std::vector<int> consumeDisconnects();
    // Slots that resumed during a match (same player id, link state freshly reset).
    std::vector<int> consumeReconnects();
    // True while a timed-out in-match player may still come back.
    bool hasReservations() const noexcept;

    // State & telemetry getters.
    bool isRunning() const noexcept { return socket_.isOpen(); }
    uint16_t localPort() const noexcept { return socket_.localPort(); }
    const std::string& localLanIp() const noexcept { return localLanIp_; }
    const std::string& serverName() const noexcept { return serverName_; }
    uint8_t challengeMode() const noexcept { return challengeMode_; }
    bool inMatch() const noexcept { return inMatch_; }

    bool isSlotConnected(int slot) const noexcept;
    bool isSlotReady(int slot) const noexcept;
    int connectedCount() const noexcept;
    DedicatedClientSlotInfo slotInfo(int slot) const;
    const NetStats& stats() const noexcept { return stats_; }

    // Optional packet drop simulation (0.0 .. 1.0) for loopback reliability tests.
    void setSimulatedDropRate(float rate) noexcept;
    float simulatedDropRate() const noexcept { return simulatedDropRate_; }

private:
    struct PendingReliable {
        uint32_t seq = 0;
        std::vector<uint8_t> packetBytes;
        float resendTimer = RELIABLE_RESEND_INTERVAL_SEC;
        uint32_t attempts = 1;
    };

    struct SlotState {
        bool connected = false;
        bool ready = false;
        NetEndpoint endpoint{};
        uint64_t clientNonce = 0;
        uint32_t handledResumeAttempt = 0;
        std::string callsign;
        float rttMs = 0.0f;
        float timeoutTimer = 0.0f;
        float pingTimer = 0.0f;
        uint64_t lastPacketTimeUs = 0;

        uint32_t nextReliableSeq = 1;
        uint32_t nextPingSeq = 1;
        std::vector<PendingReliable> pendingReliables;

        uint32_t highestRecvReliableSeq = 0;
        uint32_t recvReliableMask = 0;
        std::unordered_set<uint32_t> seenReliableSeqs;

        bool hasLatestInput = false;
        bool hasEverReceivedInput = false;
        uint32_t latestInputSeq = 0;
        NetClientInput latestInput{};

        void reset() {
            connected = false;
            ready = false;
            endpoint = NetEndpoint{};
            clientNonce = 0;
            handledResumeAttempt = 0;
            callsign.clear();
            rttMs = 0.0f;
            timeoutTimer = 0.0f;
            pingTimer = 0.0f;
            lastPacketTimeUs = 0;
            nextReliableSeq = 1;
            nextPingSeq = 1;
            pendingReliables.clear();
            highestRecvReliableSeq = 0;
            recvReliableMask = 0;
            seenReliableSeqs.clear();
            hasLatestInput = false;
            hasEverReceivedInput = false;
            latestInputSeq = 0;
            latestInput = NetClientInput{};
        }
    };

    // Seat held for a timed-out player; active while remainingSec > 0.
    struct Reservation {
        uint64_t clientNonce = 0;
        uint32_t handledResumeAttempt = 0;
        std::string callsign;
        float remainingSec = 0.0f;
    };

    static bool isValidSlot(int slot) noexcept {
        return slot >= 0 && slot < MAX_SLOTS;
    }

    int findSlotByEndpoint(const NetEndpoint& ep) const noexcept;
    int findFirstFreeSlot() const noexcept;
    void occupySlot(int slot, const NetEndpoint& ep, const NetHello& hello, uint64_t nowUs);
    // Returns nullopt if the nonce is neither connected nor reserved.
    std::optional<int> handleResumeHello(const NetHello& hello, const NetEndpoint& sender, uint64_t nowUs);
    bool sendPacketRaw(const NetEndpoint& dest, const std::vector<uint8_t>& packet, bool allowDrop = true);
    void sendWelcomeNow(int slot);
    void sendPingNow(int slot);
    void sendReliableAckNow(int slot, uint32_t ackSeq, uint32_t ackMask);
    int handleIncomingPacket(const uint8_t* data, size_t len, const NetEndpoint& sender);
    void handleReliableEvent(int slot, const NetReliableEvent& ev);
    void handleReliableAck(int slot, const NetReliableAck& ack);
    void disconnectSlotInternal(int slot, bool recordDisconnect);
    static uint64_t monotonicNowUs();

    UdpSocket socket_;
    std::string localLanIp_ = "127.0.0.1";
    std::string serverName_ = "SECTOR-NULL-SRV";
    uint8_t difficulty_ = 1;
    uint8_t challengeMode_ = 1;
    uint64_t seed_ = 1337;
    bool inMatch_ = false;

    std::array<SlotState, MAX_SLOTS> slots_{};
    std::array<Reservation, MAX_SLOTS> reservations_{};

    std::vector<std::pair<int, NetLobbyAction>> receivedLobbyActions_;
    std::vector<std::pair<int, NetReliableEvent>> receivedReliableEvents_;
    std::vector<DedicatedVoiceMetric> receivedVoiceMetrics_;
    std::vector<int> recentConnects_;
    std::vector<int> recentDisconnects_;
    std::vector<int> recentReconnects_;

    NetStats stats_{};

    float simulatedDropRate_ = 0.0f;
    std::mt19937 dropRng_;
};

} // namespace horror

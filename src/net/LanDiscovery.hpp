#pragma once

#include "net/NetProtocol.hpp"
#include "net/UdpSocket.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace horror {

struct LanLobbyEntry {
    std::string hostIp;
    uint16_t gamePort = DEFAULT_COOP_PORT;
    uint8_t difficulty = 1;
    uint8_t challengeMode = 1;
    uint64_t seed = 0;
    std::string hostName;
    float ageSec = 0.0f;
    uint8_t playerCount = 0;
    uint8_t maxPlayers = 2;
    bool inMatch = false;
};

class LanDiscovery {
public:
    static constexpr float BROADCAST_INTERVAL_SEC = 1.0f;
    static constexpr float ENTRY_EXPIRY_SEC = 4.0f;

    LanDiscovery() = default;
    ~LanDiscovery();

    LanDiscovery(const LanDiscovery&) = delete;
    LanDiscovery& operator=(const LanDiscovery&) = delete;

    bool startBroadcasting(uint16_t gamePort,
                           uint8_t difficulty,
                           uint64_t seed,
                           const std::string& hostName,
                           uint16_t discoveryPort = DEFAULT_LAN_DISCOVERY_PORT,
                           uint8_t playerCount = 0,
                           uint8_t maxPlayers = 2,
                           bool inMatch = false,
                           uint8_t challengeMode = 1);

    void updateBeaconConfig(uint8_t difficulty, uint64_t seed, uint8_t challengeMode = 255u);
    void updateBeaconStatus(uint8_t playerCount, uint8_t maxPlayers, bool inMatch);
    void updateBeacon(uint8_t difficulty,
                      uint64_t seed,
                      uint8_t playerCount,
                      uint8_t maxPlayers,
                      bool inMatch,
                      uint8_t challengeMode = 255u);

    bool startListening(uint16_t discoveryPort = DEFAULT_LAN_DISCOVERY_PORT);

    void stop();

    void update(float dt);

    const std::vector<LanLobbyEntry>& lobbies() const noexcept { return lobbies_; }
    bool isBroadcasting() const noexcept { return mode_ == Mode::Broadcasting; }
    bool isListening() const noexcept { return mode_ == Mode::Listening; }
    uint16_t boundPort() const noexcept { return socket_.localPort(); }

private:
    enum class Mode : uint8_t {
        Idle = 0,
        Broadcasting,
        Listening
    };

    void sendBeaconNow();
    void ingestBeacon(const NetLanBeacon& beacon, const NetEndpoint& sender);

    Mode mode_ = Mode::Idle;
    UdpSocket socket_;
    uint16_t discoveryPort_ = DEFAULT_LAN_DISCOVERY_PORT;
    NetLanBeacon beacon_{};
    float broadcastTimer_ = 0.0f;
    std::vector<LanLobbyEntry> lobbies_;
};

} // namespace horror

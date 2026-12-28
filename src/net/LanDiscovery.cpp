#include "net/LanDiscovery.hpp"

#include <algorithm>
#include <array>

namespace horror {

LanDiscovery::~LanDiscovery() {
    stop();
}

bool LanDiscovery::startBroadcasting(uint16_t gamePort,
                                     uint8_t difficulty,
                                     uint64_t seed,
                                     const std::string& hostName,
                                     uint16_t discoveryPort,
                                     uint8_t playerCount,
                                     uint8_t maxPlayers,
                                     bool inMatch,
                                     uint8_t challengeMode) {
    stop();

    if (gamePort == 0 || discoveryPort == 0) {
        return false;
    }

    // Bind an ephemeral local port so broadcaster never collides with a listener on the same host.
    if (!socket_.open(0, /*enableBroadcast=*/true, /*reuseAddr=*/true)) {
        return false;
    }

    beacon_.gamePort = gamePort;
    beacon_.difficulty = difficulty;
    beacon_.challengeMode = challengeMode;
    beacon_.seed = seed;
    beacon_.hostName = hostName.empty() ? "HOST" : hostName;
    beacon_.playerCount = playerCount;
    beacon_.maxPlayers = (maxPlayers == 0u) ? 2u : maxPlayers;
    beacon_.inMatch = inMatch;
    discoveryPort_ = discoveryPort;
    broadcastTimer_ = BROADCAST_INTERVAL_SEC;
    mode_ = Mode::Broadcasting;

    // Emit an initial beacon immediately for crisp discovery latency.
    sendBeaconNow();
    return true;
}

void LanDiscovery::updateBeaconConfig(uint8_t difficulty, uint64_t seed, uint8_t challengeMode) {
    updateBeacon(difficulty, seed, beacon_.playerCount, beacon_.maxPlayers, beacon_.inMatch, challengeMode);
}

void LanDiscovery::updateBeaconStatus(uint8_t playerCount, uint8_t maxPlayers, bool inMatch) {
    updateBeacon(beacon_.difficulty, beacon_.seed, playerCount, maxPlayers, inMatch, beacon_.challengeMode);
}

void LanDiscovery::updateBeacon(uint8_t difficulty,
                                uint64_t seed,
                                uint8_t playerCount,
                                uint8_t maxPlayers,
                                bool inMatch,
                                uint8_t challengeMode) {
    const uint8_t safeMax = (maxPlayers == 0u) ? 2u : maxPlayers;
    const uint8_t nextMode = (challengeMode == 255u) ? beacon_.challengeMode : challengeMode;
    const bool changed = (beacon_.difficulty != difficulty ||
                          beacon_.challengeMode != nextMode ||
                          beacon_.seed != seed ||
                          beacon_.playerCount != playerCount ||
                          beacon_.maxPlayers != safeMax ||
                          beacon_.inMatch != inMatch);
    beacon_.difficulty = difficulty;
    beacon_.challengeMode = nextMode;
    beacon_.seed = seed;
    beacon_.playerCount = playerCount;
    beacon_.maxPlayers = safeMax;
    beacon_.inMatch = inMatch;
    if (changed && mode_ == Mode::Broadcasting) {
        sendBeaconNow();
        broadcastTimer_ = BROADCAST_INTERVAL_SEC;
    }
}

bool LanDiscovery::startListening(uint16_t discoveryPort) {
    stop();

    if (!socket_.open(discoveryPort, /*enableBroadcast=*/true, /*reuseAddr=*/true)) {
        return false;
    }

    discoveryPort_ = socket_.localPort();
    lobbies_.clear();
    mode_ = Mode::Listening;
    return true;
}

void LanDiscovery::stop() {
    socket_.close();
    mode_ = Mode::Idle;
    broadcastTimer_ = 0.0f;
    lobbies_.clear();
}

void LanDiscovery::update(float dt) {
    const float safeDt = std::max(0.0f, dt);

    if (mode_ == Mode::Broadcasting) {
        broadcastTimer_ -= safeDt;
        if (broadcastTimer_ <= 0.0f) {
            sendBeaconNow();
            broadcastTimer_ = BROADCAST_INTERVAL_SEC;
        }
        return;
    }

    if (mode_ == Mode::Listening) {
        for (LanLobbyEntry& entry : lobbies_) {
            entry.ageSec += safeDt;
        }

        std::array<uint8_t, MAX_PACKET_SIZE> buf{};
        NetEndpoint sender{};
        for (int i = 0; i < 64; ++i) {
            const int n = socket_.recvFrom(buf.data(), buf.size(), sender);
            if (n <= 0) {
                break;
            }
            NetLanBeacon beacon{};
            if (deserializeLanBeacon(buf.data(), static_cast<size_t>(n), beacon)) {
                ingestBeacon(beacon, sender);
            }
        }

        lobbies_.erase(
            std::remove_if(lobbies_.begin(), lobbies_.end(), [](const LanLobbyEntry& e) {
                return e.ageSec > ENTRY_EXPIRY_SEC;
            }),
            lobbies_.end());
    }
}

void LanDiscovery::sendBeaconNow() {
    if (!socket_.isOpen() || discoveryPort_ == 0) {
        return;
    }
    const std::vector<uint8_t> packet = serializeLanBeacon(beacon_);
    if (packet.empty()) {
        return;
    }

    // 1. Standard global LAN broadcast.
    socket_.sendTo(NetEndpoint::broadcast(discoveryPort_), packet.data(), packet.size());

    // 2. Per-interface subnet broadcasts (helps on multi-homed or restricted-route LANs).
    const std::vector<uint32_t> subnetBroadcasts = detectLocalBroadcastIpv4s();
    for (uint32_t ip : subnetBroadcasts) {
        socket_.sendTo(NetEndpoint{ip, discoveryPort_}, packet.data(), packet.size());
    }

    // 3. Loopback beacon so local 2-window play & offline loopback tests discover lobbies reliably.
    socket_.sendTo(NetEndpoint::loopback(discoveryPort_), packet.data(), packet.size());
}

void LanDiscovery::ingestBeacon(const NetLanBeacon& beacon, const NetEndpoint& sender) {
    if (beacon.gamePort == 0) {
        return;
    }
    const std::string senderIp = sender.ipString();

    for (LanLobbyEntry& entry : lobbies_) {
        if (entry.hostIp == senderIp && entry.gamePort == beacon.gamePort) {
            entry.difficulty = beacon.difficulty;
            entry.challengeMode = beacon.challengeMode;
            entry.seed = beacon.seed;
            entry.hostName = beacon.hostName;
            entry.playerCount = beacon.playerCount;
            entry.maxPlayers = (beacon.maxPlayers == 0u) ? 2u : beacon.maxPlayers;
            entry.inMatch = beacon.inMatch;
            entry.ageSec = 0.0f;
            return;
        }
        // Collapse loopback + LAN duplicate from the same local host into a single entry (preferring LAN IP).
        if (entry.gamePort == beacon.gamePort &&
            entry.hostName == beacon.hostName &&
            (entry.hostIp == "127.0.0.1" || senderIp == "127.0.0.1")) {
            if (entry.hostIp == "127.0.0.1" && senderIp != "127.0.0.1") {
                entry.hostIp = senderIp;
            }
            entry.difficulty = beacon.difficulty;
            entry.challengeMode = beacon.challengeMode;
            entry.seed = beacon.seed;
            entry.playerCount = beacon.playerCount;
            entry.maxPlayers = (beacon.maxPlayers == 0u) ? 2u : beacon.maxPlayers;
            entry.inMatch = beacon.inMatch;
            entry.ageSec = 0.0f;
            return;
        }
    }

    LanLobbyEntry entry{};
    entry.hostIp = senderIp;
    entry.gamePort = beacon.gamePort;
    entry.difficulty = beacon.difficulty;
    entry.challengeMode = beacon.challengeMode;
    entry.seed = beacon.seed;
    entry.hostName = beacon.hostName;
    entry.playerCount = beacon.playerCount;
    entry.maxPlayers = (beacon.maxPlayers == 0u) ? 2u : beacon.maxPlayers;
    entry.inMatch = beacon.inMatch;
    entry.ageSec = 0.0f;
    lobbies_.push_back(std::move(entry));
}

} // namespace horror

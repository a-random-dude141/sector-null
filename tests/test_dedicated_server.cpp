#include <gtest/gtest.h>

#include "net/CoopPeer.hpp"
#include "net/DedicatedNetHost.hpp"
#include "net/LanDiscovery.hpp"
#include "net/NetProtocol.hpp"
#include "server/DedicatedServer.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace horror {
namespace {

void pumpHostAndTwoClients(DedicatedNetHost& host,
                           CoopPeer& c0,
                           CoopPeer& c1,
                           int steps,
                           float dt = 0.016f,
                           int sleepMs = 1) {
    for (int i = 0; i < steps; ++i) {
        host.update(dt);
        c0.update(dt);
        c1.update(dt);
        if (sleepMs > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
        }
    }
}

void pumpServerAndTwoClients(DedicatedServer& server,
                             CoopPeer& c0,
                             CoopPeer& c1,
                             int steps,
                             float dt = DedicatedServer::FIXED_DT,
                             int sleepMs = 1) {
    for (int i = 0; i < steps; ++i) {
        server.step(dt);
        c0.update(dt);
        c1.update(dt);
        if (sleepMs > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
        }
    }
}

bool connectTwoClientsToHost(DedicatedNetHost& host,
                             CoopPeer& c0,
                             CoopPeer& c1,
                             const std::string& name0 = "ALPHA-01",
                             const std::string& name1 = "BRAVO-02") {
    const uint16_t port = host.localPort();
    if (port == 0u) {
        return false;
    }
    if (!c0.startClient("127.0.0.1", port, name0)) {
        return false;
    }
    for (int i = 0; i < 60 && !c0.isConnected(); ++i) {
        host.update(0.02f);
        c0.update(0.02f);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!c0.isConnected()) {
        return false;
    }

    if (!c1.startClient("127.0.0.1", port, name1)) {
        return false;
    }
    for (int i = 0; i < 60 && !c1.isConnected(); ++i) {
        host.update(0.02f);
        c0.update(0.02f);
        c1.update(0.02f);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return c0.isConnected() && c1.isConnected() && host.connectedCount() == 2;
}

bool connectTwoClientsToServer(DedicatedServer& server,
                               CoopPeer& c0,
                               CoopPeer& c1,
                               const std::string& name0 = "ALPHA-01",
                               const std::string& name1 = "BRAVO-02") {
    const uint16_t port = server.boundPort();
    if (port == 0u) {
        return false;
    }
    if (!c0.startClient("127.0.0.1", port, name0)) {
        return false;
    }
    for (int i = 0; i < 60 && !c0.isConnected(); ++i) {
        server.step(DedicatedServer::FIXED_DT);
        c0.update(DedicatedServer::FIXED_DT);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!c0.isConnected()) {
        return false;
    }

    if (!c1.startClient("127.0.0.1", port, name1)) {
        return false;
    }
    for (int i = 0; i < 60 && !c1.isConnected(); ++i) {
        server.step(DedicatedServer::FIXED_DT);
        c0.update(DedicatedServer::FIXED_DT);
        c1.update(DedicatedServer::FIXED_DT);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return c0.isConnected() && c1.isConnected() && server.connectedPlayers() == 2;
}

// =============================================================================
// 1. Dedicated Server Protocol Serialization & Malformed Buffer Rejection
// =============================================================================

TEST(DedicatedProtocolTest, LobbyStateLobbyActionAndExtendedLanBeaconRoundTrip) {
    // NetLobbyState round-trip (both flags combos & populated slots)
    {
        NetLobbyState in{};
        in.difficulty = 2u;
        in.challengeMode = 0u;
        in.seed = 0x1122334455667788ULL;
        in.inMatch = true;
        in.autoRandomSeed = false;
        in.serverName = "BUNKER-SRV-01";
        in.slots[0] = NetLobbySlot{true, true, 12.5f, "VANGUARD-1"};
        in.slots[1] = NetLobbySlot{true, false, 24.75f, "RECON-2"};

        const auto bytes = serializeLobbyState(in);
        ASSERT_FALSE(bytes.empty());
        EXPECT_LE(bytes.size(), MAX_PACKET_SIZE);

        NetLobbyState out{};
        ASSERT_TRUE(deserializeLobbyState(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.difficulty, in.difficulty);
        EXPECT_EQ(out.challengeMode, in.challengeMode);
        EXPECT_EQ(out.seed, in.seed);
        EXPECT_EQ(out.inMatch, in.inMatch);
        EXPECT_EQ(out.autoRandomSeed, in.autoRandomSeed);
        EXPECT_EQ(out.serverName, in.serverName);
        for (int i = 0; i < 2; ++i) {
            EXPECT_EQ(out.slots[i].occupied, in.slots[i].occupied);
            EXPECT_EQ(out.slots[i].ready, in.slots[i].ready);
            EXPECT_FLOAT_EQ(out.slots[i].rttMs, in.slots[i].rttMs);
            EXPECT_EQ(out.slots[i].callsign, in.slots[i].callsign);
        }

        // Toggle boolean flags opposite way
        in.inMatch = false;
        in.autoRandomSeed = true;
        in.slots[1] = NetLobbySlot{false, false, 0.0f, ""};
        const auto bytes2 = serializeLobbyState(in);
        ASSERT_TRUE(deserializeLobbyState(bytes2.data(), bytes2.size(), out));
        EXPECT_FALSE(out.inMatch);
        EXPECT_TRUE(out.autoRandomSeed);
        EXPECT_FALSE(out.slots[1].occupied);
        EXPECT_TRUE(out.slots[1].callsign.empty());
    }

    // NetLobbyAction round-trip for every action type
    {
        const std::vector<NetLobbyActionType> allTypes = {
            NetLobbyActionType::ToggleReady,
            NetLobbyActionType::SetConfig,
            NetLobbyActionType::RequestStart,
            NetLobbyActionType::RequestReturnToLobby
        };
        for (size_t i = 0; i < allTypes.size(); ++i) {
            NetLobbyAction in{};
            in.type = allTypes[i];
            in.difficulty = static_cast<uint8_t>(i % 3u);
            in.challengeMode = static_cast<uint8_t>((i + 2u) % 3u);
            in.seed = 100000ULL + static_cast<uint64_t>(i) * 7777ULL;
            in.autoRandomSeed = (i % 2u == 0u);

            const auto bytes = serializeLobbyAction(in);
            ASSERT_FALSE(bytes.empty());

            NetLobbyAction out{};
            ASSERT_TRUE(deserializeLobbyAction(bytes.data(), bytes.size(), out));
            EXPECT_EQ(out.type, in.type);
            EXPECT_EQ(out.difficulty, in.difficulty);
            EXPECT_EQ(out.challengeMode, in.challengeMode);
            EXPECT_EQ(out.seed, in.seed);
            EXPECT_EQ(out.autoRandomSeed, in.autoRandomSeed);
        }
    }

    // Extended NetLanBeacon round-trip (playerCount, maxPlayers, inMatch, challengeMode)
    {
        NetLanBeacon in{};
        in.gamePort = 17777u;
        in.difficulty = 2u;
        in.challengeMode = 0u;
        in.seed = 0xCAFE12345678ULL;
        in.hostName = "SECTOR-NULL-DEDICATED";
        in.playerCount = 2u;
        in.maxPlayers = 2u;
        in.inMatch = true;

        const auto bytes = serializeLanBeacon(in);
        ASSERT_FALSE(bytes.empty());

        NetLanBeacon out{};
        ASSERT_TRUE(deserializeLanBeacon(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.gamePort, in.gamePort);
        EXPECT_EQ(out.difficulty, in.difficulty);
        EXPECT_EQ(out.challengeMode, in.challengeMode);
        EXPECT_EQ(out.seed, in.seed);
        EXPECT_EQ(out.hostName, in.hostName);
        EXPECT_EQ(out.playerCount, 2u);
        EXPECT_EQ(out.maxPlayers, 2u);
        EXPECT_TRUE(out.inMatch);
    }
}

TEST(DedicatedProtocolTest, RejectsMalformedTruncatedAndInvalidDedicatedPackets) {
    // Null / empty buffers
    {
        NetLobbyState ls{};
        NetLobbyAction la{};
        NetLanBeacon lb{};
        EXPECT_FALSE(deserializeLobbyState(nullptr, 0, ls));
        EXPECT_FALSE(deserializeLobbyState(nullptr, 32, ls));
        EXPECT_FALSE(deserializeLobbyAction(nullptr, 0, la));
        EXPECT_FALSE(deserializeLobbyAction(nullptr, 16, la));
        EXPECT_FALSE(deserializeLanBeacon(nullptr, 0, lb));
    }

    // Every truncation prefix rejected for LobbyState, LobbyAction, and extended LanBeacon
    const auto checkAllTruncations = [](const std::vector<uint8_t>& pkt, auto fn) {
        ASSERT_GT(pkt.size(), 6u);
        for (size_t cut = 0; cut < pkt.size(); ++cut) {
            EXPECT_FALSE(fn(pkt.data(), cut))
                << "Accepted truncated dedicated packet at length " << cut << " / " << pkt.size();
        }
    };

    {
        NetLobbyState ls{};
        ls.serverName = "SRV";
        ls.slots[0] = NetLobbySlot{true, true, 5.0f, "P1"};
        ls.slots[1] = NetLobbySlot{true, false, 8.0f, "P2"};
        const auto bytes = serializeLobbyState(ls);
        checkAllTruncations(bytes, [](const uint8_t* d, size_t n) {
            NetLobbyState o{};
            return deserializeLobbyState(d, n, o);
        });

        // Wrong header magic, version, and mismatched PacketType
        auto badMagic = bytes;
        badMagic[1] ^= 0xAAu;
        NetLobbyState o{};
        EXPECT_FALSE(deserializeLobbyState(badMagic.data(), badMagic.size(), o));

        auto badVer = bytes;
        badVer[4] = static_cast<uint8_t>(NET_PROTOCOL_VERSION + 1u);
        EXPECT_FALSE(deserializeLobbyState(badVer.data(), badVer.size(), o));

        NetLobbyAction wrongType{};
        EXPECT_FALSE(deserializeLobbyAction(bytes.data(), bytes.size(), wrongType));
    }

    {
        NetLobbyAction la{};
        la.type = NetLobbyActionType::SetConfig;
        la.difficulty = 1u;
        la.seed = 42u;
        const auto bytes = serializeLobbyAction(la);
        checkAllTruncations(bytes, [](const uint8_t* d, size_t n) {
            NetLobbyAction o{};
            return deserializeLobbyAction(d, n, o);
        });

        // Invalid enum values (0, 5, 255) rejected
        for (uint8_t badEnum : {uint8_t{0u}, uint8_t{5u}, uint8_t{255u}}) {
            auto crafted = bytes;
            ASSERT_GT(crafted.size(), 6u);
            crafted[6] = badEnum; // first payload byte after 6-byte header
            NetLobbyAction o{};
            EXPECT_FALSE(deserializeLobbyAction(crafted.data(), crafted.size(), o))
                << "Accepted invalid NetLobbyActionType=" << static_cast<int>(badEnum);
        }
    }

    {
        NetLanBeacon lb{};
        lb.gamePort = 7777u;
        lb.difficulty = 1u;
        lb.seed = 999u;
        lb.hostName = "LAN-SRV";
        lb.playerCount = 1u;
        lb.maxPlayers = 2u;
        lb.inMatch = false;
        const auto bytes = serializeLanBeacon(lb);
        checkAllTruncations(bytes, [](const uint8_t* d, size_t n) {
            NetLanBeacon o{};
            return deserializeLanBeacon(d, n, o);
        });
    }

    // NaN / Inf rttMs in LobbyState sanitizes to finite 0.0f
    {
        NetLobbyState ls{};
        ls.slots[0].occupied = true;
        ls.slots[0].rttMs = std::numeric_limits<float>::quiet_NaN();
        ls.slots[1].occupied = true;
        ls.slots[1].rttMs = std::numeric_limits<float>::infinity();
        const auto bytes = serializeLobbyState(ls);
        NetLobbyState out{};
        ASSERT_TRUE(deserializeLobbyState(bytes.data(), bytes.size(), out));
        EXPECT_TRUE(std::isfinite(out.slots[0].rttMs));
        EXPECT_TRUE(std::isfinite(out.slots[1].rttMs));
        EXPECT_FLOAT_EQ(out.slots[0].rttMs, 0.0f);
        EXPECT_FLOAT_EQ(out.slots[1].rttMs, 0.0f);
    }
}

TEST(DedicatedProtocolTest, LanDiscoveryPropagatesExtendedPlayerCountAndInMatchStatus) {
    LanDiscovery listener;
    ASSERT_TRUE(listener.startListening(0));
    const uint16_t discPort = listener.boundPort();
    ASSERT_GT(discPort, 0u);

    LanDiscovery broadcaster;
    ASSERT_TRUE(broadcaster.startBroadcasting(17777u, 1u, 12345ULL, "DEDICATED-LAN", discPort, 1u, 2u, false));

    bool found = false;
    for (int i = 0; i < 40; ++i) {
        broadcaster.update(0.05f);
        listener.update(0.05f);
        if (!listener.lobbies().empty()) {
            found = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_TRUE(found);
    ASSERT_EQ(listener.lobbies().size(), 1u);
    EXPECT_EQ(listener.lobbies()[0].playerCount, 1u);
    EXPECT_EQ(listener.lobbies()[0].maxPlayers, 2u);
    EXPECT_FALSE(listener.lobbies()[0].inMatch);

    broadcaster.updateBeaconStatus(2u, 2u, true);
    bool updated = false;
    for (int i = 0; i < 40; ++i) {
        listener.update(0.05f);
        if (!listener.lobbies().empty() &&
            listener.lobbies()[0].playerCount == 2u &&
            listener.lobbies()[0].inMatch) {
            updated = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_TRUE(updated);
    EXPECT_EQ(listener.lobbies()[0].playerCount, 2u);
    EXPECT_EQ(listener.lobbies()[0].maxPlayers, 2u);
    EXPECT_TRUE(listener.lobbies()[0].inMatch);
}

// =============================================================================
// 2. DedicatedNetHost 2-Slot UDP Loopback, Admission, Reliability & Voice Relay
// =============================================================================

TEST(DedicatedNetHostLoopbackTest, AssignsSlots0And1RejectsThirdClientAndMidMatchJoins) {
    DedicatedNetHost host;
    ASSERT_TRUE(host.start(0, 1u, 0xABCDEFULL, "SECTOR-DEDICATED"));
    ASSERT_TRUE(host.isRunning());
    const uint16_t port = host.localPort();
    ASSERT_GT(port, 0u);

    CoopPeer c0;
    CoopPeer c1;
    ASSERT_TRUE(connectTwoClientsToHost(host, c0, c1, "OPERATIVE-1", "OPERATIVE-2"));

    EXPECT_EQ(c0.assignedPlayerId(), 0);
    EXPECT_EQ(c1.assignedPlayerId(), 1);
    EXPECT_EQ(c0.remoteCallsign(), "SECTOR-DEDICATED");
    EXPECT_EQ(c1.remoteCallsign(), "SECTOR-DEDICATED");
    EXPECT_EQ(c0.lobbySeed(), 0xABCDEFULL);
    EXPECT_EQ(c1.lobbySeed(), 0xABCDEFULL);

    EXPECT_TRUE(host.isSlotConnected(0));
    EXPECT_TRUE(host.isSlotConnected(1));
    EXPECT_EQ(host.connectedCount(), 2);
    EXPECT_EQ(host.slotInfo(0).callsign, "OPERATIVE-1");
    EXPECT_EQ(host.slotInfo(1).callsign, "OPERATIVE-2");

    const std::vector<int> connects = host.consumeConnects();
    ASSERT_EQ(connects.size(), 2u);
    EXPECT_EQ(connects[0], 0);
    EXPECT_EQ(connects[1], 1);

    // 3rd client MUST be rejected when both slots are occupied!
    CoopPeer c2;
    ASSERT_TRUE(c2.startClient("127.0.0.1", port, "INTRUDER-3"));
    for (int i = 0; i < 35; ++i) {
        host.update(0.02f);
        c0.update(0.02f);
        c1.update(0.02f);
        c2.update(0.02f);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_FALSE(c2.isConnected());
    EXPECT_EQ(c2.connectionState(), PeerConnectionState::Connecting);
    EXPECT_EQ(host.connectedCount(), 2);
    EXPECT_TRUE(host.consumeConnects().empty());
    c2.disconnect(false);

    // Mid-match rejection: even if Slot 1 leaves during inMatch, new client cannot join!
    host.setLobbyMetadata(1u, 0xABCDEFULL, /*inMatch=*/true);
    c1.disconnect(/*sendNotice=*/true);
    for (int i = 0; i < 25 && host.isSlotConnected(1); ++i) {
        host.update(0.016f);
        c0.update(0.016f);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_FALSE(host.isSlotConnected(1));
    EXPECT_EQ(host.connectedCount(), 1);

    CoopPeer lateJoiner;
    ASSERT_TRUE(lateJoiner.startClient("127.0.0.1", port, "LATE-JOIN"));
    for (int i = 0; i < 30; ++i) {
        host.update(0.02f);
        c0.update(0.02f);
        lateJoiner.update(0.02f);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_FALSE(lateJoiner.isConnected());
    EXPECT_EQ(host.connectedCount(), 1);
}

TEST(DedicatedNetHostLoopbackTest, ReliableEventsRecoverUnder40PercentPacketDropWithZeroDuplicates) {
    DedicatedNetHost host;
    ASSERT_TRUE(host.start(0, 1u, 7777ULL, "LOSS-TEST-SRV"));

    CoopPeer c0;
    CoopPeer c1;
    ASSERT_TRUE(connectTwoClientsToHost(host, c0, c1));
    (void)host.consumeConnects();

    // Inject heavy 40% packet loss on host and both clients.
    host.setSimulatedDropRate(0.40f);
    c0.setSimulatedDropRate(0.40f);
    c1.setSimulatedDropRate(0.40f);
    EXPECT_FLOAT_EQ(host.simulatedDropRate(), 0.40f);

    constexpr int kServerBroadcasts = 16;
    constexpr int kPerClientEvents = 10;

    for (int i = 0; i < kServerBroadcasts; ++i) {
        NetReliableEvent ev{};
        ev.type = (i % 2 == 0) ? NetReliableEventType::CoreCollected : NetReliableEventType::MimicFakePing;
        ev.actorId = static_cast<uint8_t>(i % 2);
        ev.targetId = static_cast<int16_t>(300 + i);
        ev.param64 = static_cast<uint64_t>(5000 + i);
        ev.text = "SRV_" + std::to_string(i);
        host.sendReliableEventToAll(std::move(ev));
    }

    for (int i = 0; i < kPerClientEvents; ++i) {
        NetReliableEvent e0{};
        e0.type = NetReliableEventType::RadioPing;
        e0.actorId = 0u;
        e0.param64 = static_cast<uint64_t>(6000 + i);
        e0.text = "C0_" + std::to_string(i);
        ASSERT_TRUE(c0.sendReliableEvent(std::move(e0)));

        NetReliableEvent e1{};
        e1.type = NetReliableEventType::RadioPing;
        e1.actorId = 1u;
        e1.param64 = static_cast<uint64_t>(7000 + i);
        e1.text = "C1_" + std::to_string(i);
        ASSERT_TRUE(c1.sendReliableEvent(std::move(e1)));
    }

    std::set<uint32_t> c0Seqs, c1Seqs, hostFrom0Seqs, hostFrom1Seqs;
    std::set<uint64_t> c0Params, c1Params, hostFrom0Params, hostFrom1Params;

    for (int step = 0; step < 340; ++step) {
        host.update(0.03f);
        c0.update(0.03f);
        c1.update(0.03f);

        for (const auto& ev : c0.consumeReliableEvents()) {
            EXPECT_TRUE(c0Seqs.insert(ev.seq).second) << "Duplicate reliable event on c0, seq=" << ev.seq;
            c0Params.insert(ev.param64);
        }
        for (const auto& ev : c1.consumeReliableEvents()) {
            EXPECT_TRUE(c1Seqs.insert(ev.seq).second) << "Duplicate reliable event on c1, seq=" << ev.seq;
            c1Params.insert(ev.param64);
        }
        for (const auto& [slot, ev] : host.consumeReliableEvents()) {
            if (slot == 0) {
                EXPECT_TRUE(hostFrom0Seqs.insert(ev.seq).second)
                    << "Duplicate reliable event from slot 0 on host, seq=" << ev.seq;
                hostFrom0Params.insert(ev.param64);
            } else if (slot == 1) {
                EXPECT_TRUE(hostFrom1Seqs.insert(ev.seq).second)
                    << "Duplicate reliable event from slot 1 on host, seq=" << ev.seq;
                hostFrom1Params.insert(ev.param64);
            } else {
                ADD_FAILURE() << "Unexpected slot id " << slot;
            }
        }

        if (c0Params.size() >= static_cast<size_t>(kServerBroadcasts) &&
            c1Params.size() >= static_cast<size_t>(kServerBroadcasts) &&
            hostFrom0Params.size() >= static_cast<size_t>(kPerClientEvents) &&
            hostFrom1Params.size() >= static_cast<size_t>(kPerClientEvents) &&
            step >= 140) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    EXPECT_TRUE(host.isSlotConnected(0));
    EXPECT_TRUE(host.isSlotConnected(1));
    EXPECT_TRUE(c0.isConnected());
    EXPECT_TRUE(c1.isConnected());

    EXPECT_EQ(c0Params.size(), static_cast<size_t>(kServerBroadcasts));
    EXPECT_EQ(c1Params.size(), static_cast<size_t>(kServerBroadcasts));
    EXPECT_EQ(hostFrom0Params.size(), static_cast<size_t>(kPerClientEvents));
    EXPECT_EQ(hostFrom1Params.size(), static_cast<size_t>(kPerClientEvents));

    for (int i = 0; i < kServerBroadcasts; ++i) {
        EXPECT_EQ(c0Params.count(static_cast<uint64_t>(5000 + i)), 1u);
        EXPECT_EQ(c1Params.count(static_cast<uint64_t>(5000 + i)), 1u);
    }
    for (int i = 0; i < kPerClientEvents; ++i) {
        EXPECT_EQ(hostFrom0Params.count(static_cast<uint64_t>(6000 + i)), 1u);
        EXPECT_EQ(hostFrom1Params.count(static_cast<uint64_t>(7000 + i)), 1u);
    }

    EXPECT_GT(host.stats().reliableResends, 0u);
}

TEST(DedicatedNetHostLoopbackTest, RelaysVoiceBidirectionallyWithAuthoritativeSenderIdRewrite) {
    DedicatedNetHost host;
    ASSERT_TRUE(host.start(0, 1u, 1337ULL, "VOICE-RELAY-SRV"));

    CoopPeer c0;
    CoopPeer c1;
    ASSERT_TRUE(connectTwoClientsToHost(host, c0, c1));

    // Client 0 -> Server -> Client 1 (intentionally spoof senderId=99; server MUST rewrite to 0!)
    NetVoicePacket v0{};
    v0.seq = 101u;
    v0.senderId = 99u;
    v0.flags = VFLAG_WALKIE_TALKIE | VFLAG_CLIP_CANDIDATE;
    v0.rmsLevel = 0.62f;
    v0.opusData = {0x10u, 0x20u, 0x30u, 0x40u, 0x50u};
    ASSERT_TRUE(c0.sendVoicePacket(v0));

    pumpHostAndTwoClients(host, c0, c1, 8, 0.016f, 1);

    // Must NOT echo back to sender c0!
    EXPECT_TRUE(c0.consumeVoicePackets().empty());

    const auto c1Voices = c1.consumeVoicePackets();
    ASSERT_EQ(c1Voices.size(), 1u);
    EXPECT_EQ(c1Voices[0].seq, 101u);
    EXPECT_EQ(c1Voices[0].senderId, 0u);
    EXPECT_EQ(c1Voices[0].flags, v0.flags);
    EXPECT_FLOAT_EQ(c1Voices[0].rmsLevel, 0.62f);
    EXPECT_EQ(c1Voices[0].opusData, v0.opusData);

    const auto metrics0 = host.consumeVoiceMetrics();
    ASSERT_EQ(metrics0.size(), 1u);
    EXPECT_EQ(metrics0[0].slot, 0);
    EXPECT_FLOAT_EQ(metrics0[0].rmsLevel, 0.62f);
    EXPECT_TRUE(metrics0[0].isWalkieTalkie);

    // Client 1 -> Server -> Client 0 (spoof senderId=77; server MUST rewrite to 1!)
    NetVoicePacket v1{};
    v1.seq = 202u;
    v1.senderId = 77u;
    v1.flags = VFLAG_CLIP_CANDIDATE;
    v1.rmsLevel = 0.54f;
    v1.opusData = {0xAAu, 0xBBu, 0xCCu, 0xDDu};
    ASSERT_TRUE(c1.sendVoicePacket(v1));

    pumpHostAndTwoClients(host, c0, c1, 8, 0.016f, 1);

    EXPECT_TRUE(c1.consumeVoicePackets().empty());

    const auto c0Voices = c0.consumeVoicePackets();
    ASSERT_EQ(c0Voices.size(), 1u);
    EXPECT_EQ(c0Voices[0].seq, 202u);
    EXPECT_EQ(c0Voices[0].senderId, 1u);
    EXPECT_EQ(c0Voices[0].flags, v1.flags);
    EXPECT_FLOAT_EQ(c0Voices[0].rmsLevel, 0.54f);
    EXPECT_EQ(c0Voices[0].opusData, v1.opusData);

    const auto metrics1 = host.consumeVoiceMetrics();
    ASSERT_EQ(metrics1.size(), 1u);
    EXPECT_EQ(metrics1[0].slot, 1);
    EXPECT_FLOAT_EQ(metrics1[0].rmsLevel, 0.54f);
    EXPECT_FALSE(metrics1[0].isWalkieTalkie);
}

// =============================================================================
// 3. Full DedicatedServer End-to-End Integration (Lobby -> Match -> Voice/Noise -> Lobby Reset -> Run 2)
// =============================================================================

TEST(DedicatedServerLoopbackTest, LobbyConfigReadyStartBidirectionalInputSnapshotsVoiceNoiseAndSecondRun) {
    DedicatedServer server;
    ServerConfig cfg{};
    cfg.port = 0;
    cfg.defaultDifficulty = Difficulty::Medium;
    cfg.fixedSeed = 0;
    cfg.serverName = "SECTOR-E2E-SRV";
    cfg.advertiseLan = false;
    ASSERT_TRUE(server.init(cfg));
    ASSERT_TRUE(server.isRunning());
    EXPECT_EQ(server.serverState(), DedicatedServer::ServerState::Lobby);

    CoopPeer c0;
    CoopPeer c1;
    ASSERT_TRUE(connectTwoClientsToServer(server, c0, c1, "UNIT-ALPHA", "UNIT-BRAVO"));
    EXPECT_EQ(c0.assignedPlayerId(), 0);
    EXPECT_EQ(c1.assignedPlayerId(), 1);

    // 1. Verify LobbyState broadcast reaches BOTH clients.
    pumpServerAndTwoClients(server, c0, c1, 20);
    NetLobbyState ls0{}, ls1{};
    ASSERT_TRUE(c0.takeLatestLobbyState(ls0));
    ASSERT_TRUE(c1.takeLatestLobbyState(ls1));
    EXPECT_EQ(ls0.serverName, "SECTOR-E2E-SRV");
    EXPECT_FALSE(ls0.inMatch);
    EXPECT_TRUE(ls0.slots[0].occupied);
    EXPECT_TRUE(ls0.slots[1].occupied);
    EXPECT_EQ(ls0.slots[0].callsign, "UNIT-ALPHA");
    EXPECT_EQ(ls0.slots[1].callsign, "UNIT-BRAVO");
    EXPECT_EQ(ls1.slots[0].callsign, "UNIT-ALPHA");
    EXPECT_EQ(ls1.slots[1].callsign, "UNIT-BRAVO");

    // 2. SetConfig by Slot 0 updates difficulty & deterministic seed on BOTH clients.
    //    Also verify Slot 1 SetConfig is ignored while Slot 0 is connected.
    constexpr uint64_t kRun1Seed = 424242ULL;
    NetLobbyAction setCfg0{};
    setCfg0.type = NetLobbyActionType::SetConfig;
    setCfg0.difficulty = static_cast<uint8_t>(Difficulty::Small);
    setCfg0.seed = kRun1Seed;
    setCfg0.autoRandomSeed = false;
    ASSERT_TRUE(c0.sendLobbyAction(setCfg0));

    pumpServerAndTwoClients(server, c0, c1, 12);

    NetLobbyAction unauthorizedCfg1{};
    unauthorizedCfg1.type = NetLobbyActionType::SetConfig;
    unauthorizedCfg1.difficulty = static_cast<uint8_t>(Difficulty::Large);
    unauthorizedCfg1.seed = 999999ULL;
    unauthorizedCfg1.autoRandomSeed = false;
    ASSERT_TRUE(c1.sendLobbyAction(unauthorizedCfg1));

    pumpServerAndTwoClients(server, c0, c1, 12);

    EXPECT_EQ(server.currentDifficulty(), Difficulty::Small);
    EXPECT_EQ(server.currentSeed(), kRun1Seed);
    EXPECT_FALSE(server.autoRandomSeed());
    ASSERT_TRUE(c0.takeLatestLobbyState(ls0));
    ASSERT_TRUE(c1.takeLatestLobbyState(ls1));
    EXPECT_EQ(ls0.difficulty, static_cast<uint8_t>(Difficulty::Small));
    EXPECT_EQ(ls0.seed, kRun1Seed);
    EXPECT_EQ(ls1.difficulty, static_cast<uint8_t>(Difficulty::Small));
    EXPECT_EQ(ls1.seed, kRun1Seed);

    // 3. ToggleReady by Slot 0 alone keeps server in Lobby; ToggleReady by Slot 1 auto-launches StartRun!
    NetLobbyAction readyAction{};
    readyAction.type = NetLobbyActionType::ToggleReady;
    ASSERT_TRUE(c0.sendLobbyAction(readyAction));
    pumpServerAndTwoClients(server, c0, c1, 10);
    EXPECT_EQ(server.serverState(), DedicatedServer::ServerState::Lobby);
    ASSERT_TRUE(c1.takeLatestLobbyState(ls1));
    EXPECT_TRUE(ls1.slots[0].ready);
    EXPECT_FALSE(ls1.slots[1].ready);

    ASSERT_TRUE(c1.sendLobbyAction(readyAction));
    bool c0GotStart = false;
    bool c1GotStart = false;
    for (int i = 0; i < 40; ++i) {
        server.step(DedicatedServer::FIXED_DT);
        c0.update(DedicatedServer::FIXED_DT);
        c1.update(DedicatedServer::FIXED_DT);
        for (const auto& ev : c0.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun) {
                EXPECT_EQ(ev.subType, static_cast<uint8_t>(Difficulty::Small));
                EXPECT_EQ(ev.param64, kRun1Seed);
                c0GotStart = true;
            }
        }
        for (const auto& ev : c1.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun) {
                EXPECT_EQ(ev.subType, static_cast<uint8_t>(Difficulty::Small));
                EXPECT_EQ(ev.param64, kRun1Seed);
                c1GotStart = true;
            }
        }
        if (c0GotStart && c1GotStart) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_EQ(server.serverState(), DedicatedServer::ServerState::InMatch);
    ASSERT_TRUE(c0GotStart);
    ASSERT_TRUE(c1GotStart);
    EXPECT_EQ(server.session().map().width, 35);
    EXPECT_EQ(server.session().map().height, 35);
    EXPECT_EQ(server.session().seed(), kRun1Seed);

    // 4. Bidirectional ClientInput from BOTH Slot 0 & Slot 1 + WorldSnapshot delivery to BOTH clients.
    int c0Snapshots = 0;
    int c1Snapshots = 0;
    NetWorldSnapshot lastSnap0{};
    NetWorldSnapshot lastSnap1{};
    bool c0SawPingFrom1 = false;
    bool c1SawPingFrom0 = false;

    for (uint32_t step = 1; step <= 35; ++step) {
        NetClientInput in0{};
        in0.seq = step;
        in0.forward = 0.0f;
        in0.yaw = 1.25f;
        in0.pitch = -0.10f;
        in0.flags = (step == 3u) ? INPUT_RADIO_PING_PRESSED : 0u;
        ASSERT_TRUE(c0.sendClientInput(in0));

        NetClientInput in1{};
        in1.seq = step;
        in1.forward = 0.0f;
        in1.yaw = -0.85f;
        in1.pitch = 0.15f;
        in1.flags = (step == 5u) ? INPUT_RADIO_PING_PRESSED : 0u;
        ASSERT_TRUE(c1.sendClientInput(in1));

        server.step(DedicatedServer::FIXED_DT);
        c0.update(DedicatedServer::FIXED_DT);
        c1.update(DedicatedServer::FIXED_DT);

        if (c0.takeLatestSnapshot(lastSnap0)) {
            ++c0Snapshots;
        }
        if (c1.takeLatestSnapshot(lastSnap1)) {
            ++c1Snapshots;
        }
        for (const auto& ev : c0.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::RadioPing && ev.actorId == 1u) {
                c0SawPingFrom1 = true;
            }
        }
        for (const auto& ev : c1.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::RadioPing && ev.actorId == 0u) {
                c1SawPingFrom0 = true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    EXPECT_GE(c0Snapshots, 8);
    EXPECT_GE(c1Snapshots, 8);
    EXPECT_EQ(lastSnap0.seed, kRun1Seed);
    EXPECT_EQ(lastSnap1.seed, kRun1Seed);
    EXPECT_GT(lastSnap0.elapsedTime, 0.2f);
    EXPECT_GT(lastSnap1.elapsedTime, 0.2f);
    EXPECT_NEAR(lastSnap0.players[0].yaw, 1.25f, 0.02f);
    EXPECT_NEAR(lastSnap0.players[1].yaw, -0.85f, 0.02f);
    EXPECT_NEAR(lastSnap1.players[0].yaw, 1.25f, 0.02f);
    EXPECT_NEAR(lastSnap1.players[1].yaw, -0.85f, 0.02f);
    EXPECT_TRUE(c0SawPingFrom1);
    EXPECT_TRUE(c1SawPingFrom0);

    // 5. Voice packet relay through DedicatedServer + Voice loudness injecting NoiseBus on server!
    // Reset voice cooldowns so test isn't affected by earlier ticks.
    server.session().player(0).setVoiceNoiseCooldown(0.0f);
    server.session().player(1).setVoiceNoiseCooldown(0.0f);

    NetVoicePacket loud0{};
    loud0.seq = 1u;
    loud0.senderId = 0u;
    loud0.flags = VFLAG_WALKIE_TALKIE;
    loud0.rmsLevel = 0.72f;
    loud0.opusData = {0x48u, 0x01u, 0x02u, 0x03u};
    ASSERT_TRUE(c0.sendVoicePacket(loud0));

    bool sawVoiceNoise0 = false;
    bool sawWalkieNoise0 = false;
    bool c1GotRelay0 = false;
    for (int i = 0; i < 12; ++i) {
        server.step(DedicatedServer::FIXED_DT);
        for (const auto& ne : server.session().noiseBus().events()) {
            if (ne.type == NoiseType::VoiceLoud) sawVoiceNoise0 = true;
            if (ne.type == NoiseType::WalkieTalkie) sawWalkieNoise0 = true;
        }
        c0.update(DedicatedServer::FIXED_DT);
        c1.update(DedicatedServer::FIXED_DT);
        for (const auto& vp : c1.consumeVoicePackets()) {
            if (vp.seq == 1u && vp.senderId == 0u) {
                c1GotRelay0 = true;
            }
        }
        if (sawVoiceNoise0 && sawWalkieNoise0 && c1GotRelay0) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_TRUE(c1GotRelay0);
    EXPECT_TRUE(sawVoiceNoise0) << "Expected loud voice packet from Slot 0 to inject NoiseType::VoiceLoud on server";
    EXPECT_TRUE(sawWalkieNoise0) << "Expected walkie voice packet from Slot 0 to inject NoiseType::WalkieTalkie on server";

    // Symmetric voice relay + NoiseBus from Slot 1 -> Slot 0
    NetVoicePacket loud1{};
    loud1.seq = 2u;
    loud1.senderId = 1u;
    loud1.flags = 0u;
    loud1.rmsLevel = 0.78f;
    loud1.opusData = {0x48u, 0x04u, 0x05u, 0x06u};
    ASSERT_TRUE(c1.sendVoicePacket(loud1));

    bool sawVoiceNoise1 = false;
    bool c0GotRelay1 = false;
    for (int i = 0; i < 12; ++i) {
        server.step(DedicatedServer::FIXED_DT);
        for (const auto& ne : server.session().noiseBus().events()) {
            if (ne.type == NoiseType::VoiceLoud) {
                sawVoiceNoise1 = true;
            }
        }
        c0.update(DedicatedServer::FIXED_DT);
        c1.update(DedicatedServer::FIXED_DT);
        for (const auto& vp : c0.consumeVoicePackets()) {
            if (vp.seq == 2u && vp.senderId == 1u) {
                c0GotRelay1 = true;
            }
        }
        if (sawVoiceNoise1 && c0GotRelay1) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_TRUE(c0GotRelay1);
    EXPECT_TRUE(sawVoiceNoise1) << "Expected loud voice packet from Slot 1 to inject NoiseType::VoiceLoud on server";

    // 6. RequestReturnToLobby resets server cleanly to Lobby for a SECOND run!
    NetLobbyAction retAction{};
    retAction.type = NetLobbyActionType::RequestReturnToLobby;
    ASSERT_TRUE(c0.sendLobbyAction(retAction));

    bool c0GotReturn = false;
    bool c1GotReturn = false;
    for (int i = 0; i < 30; ++i) {
        server.step(DedicatedServer::FIXED_DT);
        c0.update(DedicatedServer::FIXED_DT);
        c1.update(DedicatedServer::FIXED_DT);
        for (const auto& ev : c0.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::ReturnToLobby) c0GotReturn = true;
        }
        for (const auto& ev : c1.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::ReturnToLobby) c1GotReturn = true;
        }
        if (c0GotReturn && c1GotReturn && server.serverState() == DedicatedServer::ServerState::Lobby) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_EQ(server.serverState(), DedicatedServer::ServerState::Lobby);
    EXPECT_TRUE(c0GotReturn);
    EXPECT_TRUE(c1GotReturn);
    EXPECT_EQ(server.connectedPlayers(), 2);

    // Start SECOND run with a new seed without disconnecting clients!
    constexpr uint64_t kRun2Seed = 535353ULL;
    NetLobbyAction setCfgRun2{};
    setCfgRun2.type = NetLobbyActionType::SetConfig;
    setCfgRun2.difficulty = static_cast<uint8_t>(Difficulty::Small);
    setCfgRun2.seed = kRun2Seed;
    setCfgRun2.autoRandomSeed = false;
    ASSERT_TRUE(c0.sendLobbyAction(setCfgRun2));
    pumpServerAndTwoClients(server, c0, c1, 8);

    ASSERT_TRUE(c0.sendLobbyAction(readyAction));
    ASSERT_TRUE(c1.sendLobbyAction(readyAction));

    bool c0Run2Start = false;
    bool c1Run2Start = false;
    bool c0Run2Snap = false;
    bool c1Run2Snap = false;
    NetWorldSnapshot run2Snap0{};
    NetWorldSnapshot run2Snap1{};

    // Run 1 ran for 35 ticks (~15 snapshots & 35 client inputs).
    // In Run 2, within just 15 ticks (far fewer than Run 1's snapshot tick & input seq!),
    // BOTH clients MUST immediately receive Run 2 snapshots AND have Run 2 inputs (seq=1..15)
    // applied by the server instead of silently dropped as stale!
    for (uint32_t step = 1; step <= 15; ++step) {
        server.step(DedicatedServer::FIXED_DT);
        c0.update(DedicatedServer::FIXED_DT);
        c1.update(DedicatedServer::FIXED_DT);

        for (const auto& ev : c0.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun && ev.param64 == kRun2Seed) {
                c0Run2Start = true;
            }
        }
        for (const auto& ev : c1.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun && ev.param64 == kRun2Seed) {
                c1Run2Start = true;
            }
        }

        if (server.serverState() == DedicatedServer::ServerState::InMatch) {
            // Simulate clients starting a fresh input seq at 1 for Run 2
            NetClientInput in0{};
            in0.seq = step;
            in0.yaw = 0.55f;
            c0.sendClientInput(in0);

            NetClientInput in1{};
            in1.seq = step;
            in1.yaw = -1.15f;
            c1.sendClientInput(in1);
        }

        NetWorldSnapshot snap{};
        if (c0.takeLatestSnapshot(snap) && snap.seed == kRun2Seed) {
            c0Run2Snap = true;
            run2Snap0 = snap;
        }
        if (c1.takeLatestSnapshot(snap) && snap.seed == kRun2Seed) {
            c1Run2Snap = true;
            run2Snap1 = snap;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    EXPECT_EQ(server.serverState(), DedicatedServer::ServerState::InMatch);
    EXPECT_TRUE(c0Run2Start);
    EXPECT_TRUE(c1Run2Start);
    EXPECT_TRUE(c0Run2Snap) << "Slot 0 client must receive Run 2 WorldSnapshots immediately without stalling on Run 1 tick";
    EXPECT_TRUE(c1Run2Snap) << "Slot 1 client must receive Run 2 WorldSnapshots immediately without stalling on Run 1 tick";
    EXPECT_NEAR(server.session().player(0).yaw(), 0.55f, 0.02f)
        << "Server must accept Run 2 Slot 0 ClientInput even when client resets input seq to 1";
    EXPECT_NEAR(server.session().player(1).yaw(), -1.15f, 0.02f)
        << "Server must accept Run 2 Slot 1 ClientInput even when client resets input seq to 1";
    if (c0Run2Snap && c1Run2Snap) {
        EXPECT_NEAR(run2Snap0.players[0].yaw, 0.55f, 0.02f);
        EXPECT_NEAR(run2Snap1.players[1].yaw, -1.15f, 0.02f);
    }
}

TEST(DedicatedServerLoopbackTest, AllClientsDisconnectMidMatchResetsServerCleanlyToLobby) {
    DedicatedServer server;
    ServerConfig cfg{};
    cfg.port = 0;
    cfg.defaultDifficulty = Difficulty::Small;
    cfg.fixedSeed = 88888ULL;
    cfg.serverName = "RESET-ON-DC-SRV";
    cfg.advertiseLan = false;
    ASSERT_TRUE(server.init(cfg));

    CoopPeer c0;
    CoopPeer c1;
    ASSERT_TRUE(connectTwoClientsToServer(server, c0, c1));

    // Launch via Slot 0 RequestStart when both slots occupied.
    NetLobbyAction reqStart{};
    reqStart.type = NetLobbyActionType::RequestStart;
    ASSERT_TRUE(c0.sendLobbyAction(reqStart));
    pumpServerAndTwoClients(server, c0, c1, 20);
    ASSERT_EQ(server.serverState(), DedicatedServer::ServerState::InMatch);

    // Slot 1 disconnects first -> server stays InMatch for remaining survivor.
    c1.disconnect(/*sendNotice=*/true);
    pumpServerAndTwoClients(server, c0, c1, 15);
    EXPECT_EQ(server.connectedPlayers(), 1);
    EXPECT_EQ(server.serverState(), DedicatedServer::ServerState::InMatch);

    // Slot 0 disconnects too -> 0 players left -> server automatically resets cleanly to Lobby!
    c0.disconnect(/*sendNotice=*/true);
    for (int i = 0; i < 20 && server.serverState() != DedicatedServer::ServerState::Lobby; ++i) {
        server.step(DedicatedServer::FIXED_DT);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ(server.connectedPlayers(), 0);
    EXPECT_EQ(server.serverState(), DedicatedServer::ServerState::Lobby);

    // Fresh pair of clients can now connect and launch a clean run!
    CoopPeer n0;
    CoopPeer n1;
    ASSERT_TRUE(connectTwoClientsToServer(server, n0, n1, "NEW-1", "NEW-2"));
    EXPECT_EQ(n0.assignedPlayerId(), 0);
    EXPECT_EQ(n1.assignedPlayerId(), 1);
    ASSERT_TRUE(n0.sendLobbyAction(reqStart));
    pumpServerAndTwoClients(server, n0, n1, 20);
    EXPECT_EQ(server.serverState(), DedicatedServer::ServerState::InMatch);
}

} // namespace
} // namespace horror

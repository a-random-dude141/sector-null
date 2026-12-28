#include <gtest/gtest.h>

#include "audio/SoundSynth.hpp"
#include "audio/VoiceCodec.hpp"
#include "net/CoopPeer.hpp"
#include "net/LanDiscovery.hpp"
#include "net/NetProtocol.hpp"
#include "net/UdpSocket.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace horror {
namespace {

constexpr double kPi = std::numbers::pi_v<double>;

void pumpPeers(CoopPeer& a, CoopPeer& b, int steps, float dt = 0.016f, int sleepMs = 1) {
    for (int i = 0; i < steps; ++i) {
        a.update(dt);
        b.update(dt);
        if (sleepMs > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
        }
    }
}

bool connectLoopbackPeers(CoopPeer& host,
                          CoopPeer& client,
                          uint8_t difficulty = 2,
                          uint64_t seed = 0xCAFEBABE12345678ULL,
                          const std::string& hostName = "ALPHA-HOST",
                          const std::string& clientName = "BRAVO-CLIENT") {
    if (!host.startHost(0, difficulty, seed, hostName)) {
        return false;
    }
    const uint16_t port = host.localPort();
    if (port == 0) {
        return false;
    }
    if (!client.startClient("127.0.0.1", port, clientName)) {
        return false;
    }
    for (int i = 0; i < 60; ++i) {
        host.update(0.02f);
        client.update(0.02f);
        if (host.isConnected() && client.isConnected()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return host.isConnected() && client.isConnected();
}

NetWorldSnapshot makeStress55x55Snapshot() {
    NetWorldSnapshot snap{};
    snap.tick = 4242u;
    snap.seed = 0x9876543210FEDCBAULL;
    snap.difficulty = 2u; // Large 55x55
    snap.challengeMode = 0u; // Easy
    snap.gameState = 2u;
    snap.coresCollected = 5u;
    snap.coresRequired = 8u;
    snap.exitUnlocked = 1u;
    snap.exitOpenAmount = 0.75f;
    snap.elapsedTime = 412.625f;

    snap.players[0].playerId = 0u;
    snap.players[0].lifeState = 0u;
    snap.players[0].flags = PFLAG_FLASHLIGHT | PFLAG_SPRINTING | PFLAG_TALKING;
    snap.players[0].posX = 42.5f;
    snap.players[0].posY = 0.0f;
    snap.players[0].posZ = 98.25f;
    snap.players[0].yaw = 1.75f;
    snap.players[0].pitch = -0.15f;
    snap.players[0].eyeHeight = 1.65f;
    snap.players[0].battery = 63.5f;
    snap.players[0].stamina = 48.25f;
    snap.players[0].flashlightFlicker = 0.85f;
    snap.players[0].downedTimer = 0.0f;
    snap.players[0].reviveProgress = 0.0f;
    snap.players[0].fearLevel = 0.42f;
    snap.players[0].glowsticks = 9;
    snap.players[0].activeLockerId = -1;

    snap.players[1].playerId = 1u;
    snap.players[1].lifeState = 1u; // Downed
    snap.players[1].flags = PFLAG_CROUCHING | PFLAG_HEAVY_BREATHING | PFLAG_WALKIE_ACTIVE;
    snap.players[1].posX = 118.75f;
    snap.players[1].posY = 0.0f;
    snap.players[1].posZ = 14.5f;
    snap.players[1].yaw = -2.25f;
    snap.players[1].pitch = 0.35f;
    snap.players[1].eyeHeight = 0.45f;
    snap.players[1].battery = 17.75f;
    snap.players[1].stamina = 12.0f;
    snap.players[1].flashlightFlicker = 0.35f;
    snap.players[1].downedTimer = 37.5f;
    snap.players[1].reviveProgress = 0.625f;
    snap.players[1].fearLevel = 0.91f;
    snap.players[1].glowsticks = 4;
    snap.players[1].activeLockerId = 11;

    snap.doors.reserve(85);
    for (int i = 0; i < 85; ++i) {
        NetDoorState d{};
        d.id = static_cast<int16_t>(i);
        d.state = static_cast<uint8_t>(i % 4);
        d.openAmount = static_cast<float>(i % 10) / 9.0f;
        d.forceProgress = static_cast<float>((i * 3) % 10) / 9.0f;
        snap.doors.push_back(d);
    }

    snap.dualConsoles.reserve(3);
    for (int i = 0; i < 3; ++i) {
        NetDualConsoleState c{};
        c.id = static_cast<int16_t>(i);
        c.flags = (i == 0) ? (CFLAG_IS_EXIT | CFLAG_A_ACTIVE) : (CFLAG_UNLOCKED | CFLAG_B_ACTIVE);
        c.syncTimer = (i == 0) ? 1.875f : 0.0f;
        c.soloProgress = (i == 1) ? 0.5f : 0.0f;
        snap.dualConsoles.push_back(c);
    }

    snap.pickupCollectedBits = {0xAAu, 0x55u, 0xF0u, 0x0Fu, 0x3Cu, 0xC3u};

    snap.glowsticks.reserve(35);
    for (int i = 0; i < 35; ++i) {
        NetGlowstickState g{};
        g.id = static_cast<uint16_t>(100 + i);
        g.flags = GFLAG_SETTLED | ((i % 7 == 0) ? GFLAG_FAKE_MIMIC : 0u);
        g.posX = -25.0f + static_cast<float>(i) * 4.25f;
        g.posY = 0.08f;
        g.posZ = 10.5f + static_cast<float>(i) * 3.12f;
        g.r = (i % 2 == 0) ? 0.20f : 1.00f;
        g.g = (i % 2 == 0) ? 1.00f : 0.62f;
        g.b = (i % 2 == 0) ? 0.55f : 0.18f;
        g.age = static_cast<float>(i) * 7.5f;
        snap.glowsticks.push_back(g);
    }

    snap.monsters.reserve(7);
    for (int i = 0; i < 7; ++i) {
        NetMonsterState m{};
        m.id = static_cast<int16_t>(i);
        m.type = static_cast<uint8_t>(i % 3); // Sentinel, Listener, Mimic
        m.state = static_cast<uint8_t>(i % 6);
        m.flags = MFLAG_ACTIVE |
                  ((m.type == 2u) ? (MFLAG_MIMIC_DISGUISED | MFLAG_MIMIC_FLASHLIGHT) : 0u);
        m.posX = 12.0f + static_cast<float>(i) * 19.5f;
        m.posY = 0.0f;
        m.posZ = 88.0f - static_cast<float>(i) * 9.25f;
        m.yaw = -3.0f + static_cast<float>(i) * 0.85f;
        m.animPhase = static_cast<float>(i) * 1.125f;
        m.alertIntensity = static_cast<float>(i) / 6.0f;
        m.headTwitch = (i % 2 == 0) ? 0.145f : -0.225f;
        m.mimicRevealProgress = (m.type == 2u) ? 0.65f : 0.0f;
        snap.monsters.push_back(m);
    }

    return snap;
}

void expectSnapshotsEquivalent(const NetWorldSnapshot& expected, const NetWorldSnapshot& actual) {
    EXPECT_EQ(actual.tick, expected.tick);
    EXPECT_EQ(actual.seed, expected.seed);
    EXPECT_EQ(actual.difficulty, expected.difficulty);
    EXPECT_EQ(actual.challengeMode, expected.challengeMode);
    EXPECT_EQ(actual.gameState, expected.gameState);
    EXPECT_EQ(actual.coresCollected, expected.coresCollected);
    EXPECT_EQ(actual.coresRequired, expected.coresRequired);
    EXPECT_EQ(actual.exitUnlocked, expected.exitUnlocked);
    EXPECT_NEAR(actual.exitOpenAmount, expected.exitOpenAmount, 1.0f / 254.0f);
    EXPECT_FLOAT_EQ(actual.elapsedTime, expected.elapsedTime);

    for (int p = 0; p < 2; ++p) {
        EXPECT_EQ(actual.players[p].playerId, expected.players[p].playerId);
        EXPECT_EQ(actual.players[p].lifeState, expected.players[p].lifeState);
        EXPECT_EQ(actual.players[p].flags, expected.players[p].flags);
        EXPECT_FLOAT_EQ(actual.players[p].posX, expected.players[p].posX);
        EXPECT_FLOAT_EQ(actual.players[p].posY, expected.players[p].posY);
        EXPECT_FLOAT_EQ(actual.players[p].posZ, expected.players[p].posZ);
        EXPECT_FLOAT_EQ(actual.players[p].yaw, expected.players[p].yaw);
        EXPECT_FLOAT_EQ(actual.players[p].pitch, expected.players[p].pitch);
        EXPECT_FLOAT_EQ(actual.players[p].eyeHeight, expected.players[p].eyeHeight);
        EXPECT_FLOAT_EQ(actual.players[p].battery, expected.players[p].battery);
        EXPECT_FLOAT_EQ(actual.players[p].stamina, expected.players[p].stamina);
        EXPECT_FLOAT_EQ(actual.players[p].flashlightFlicker, expected.players[p].flashlightFlicker);
        EXPECT_FLOAT_EQ(actual.players[p].downedTimer, expected.players[p].downedTimer);
        EXPECT_FLOAT_EQ(actual.players[p].reviveProgress, expected.players[p].reviveProgress);
        EXPECT_FLOAT_EQ(actual.players[p].fearLevel, expected.players[p].fearLevel);
        EXPECT_EQ(actual.players[p].glowsticks, expected.players[p].glowsticks);
        EXPECT_EQ(actual.players[p].activeLockerId, expected.players[p].activeLockerId);
    }

    ASSERT_EQ(actual.doors.size(), expected.doors.size());
    for (size_t i = 0; i < expected.doors.size(); ++i) {
        EXPECT_EQ(actual.doors[i].id, expected.doors[i].id);
        EXPECT_EQ(actual.doors[i].state, expected.doors[i].state);
        EXPECT_NEAR(actual.doors[i].openAmount, expected.doors[i].openAmount, 1.0f / 254.0f);
        EXPECT_NEAR(actual.doors[i].forceProgress, expected.doors[i].forceProgress, 1.0f / 254.0f);
    }

    ASSERT_EQ(actual.dualConsoles.size(), expected.dualConsoles.size());
    for (size_t i = 0; i < expected.dualConsoles.size(); ++i) {
        EXPECT_EQ(actual.dualConsoles[i].id, expected.dualConsoles[i].id);
        EXPECT_EQ(actual.dualConsoles[i].flags, expected.dualConsoles[i].flags);
        EXPECT_NEAR(actual.dualConsoles[i].syncTimer, expected.dualConsoles[i].syncTimer, 0.002f);
        EXPECT_NEAR(actual.dualConsoles[i].soloProgress, expected.dualConsoles[i].soloProgress, 1.0f / 254.0f);
    }

    EXPECT_EQ(actual.pickupCollectedBits, expected.pickupCollectedBits);

    ASSERT_EQ(actual.glowsticks.size(), expected.glowsticks.size());
    for (size_t i = 0; i < expected.glowsticks.size(); ++i) {
        EXPECT_EQ(actual.glowsticks[i].id, expected.glowsticks[i].id);
        EXPECT_EQ(actual.glowsticks[i].flags, expected.glowsticks[i].flags);
        EXPECT_NEAR(actual.glowsticks[i].posX, expected.glowsticks[i].posX, 0.011f);
        EXPECT_NEAR(actual.glowsticks[i].posY, expected.glowsticks[i].posY, 0.011f);
        EXPECT_NEAR(actual.glowsticks[i].posZ, expected.glowsticks[i].posZ, 0.011f);
        EXPECT_NEAR(actual.glowsticks[i].r, expected.glowsticks[i].r, 1.0f / 254.0f);
        EXPECT_NEAR(actual.glowsticks[i].g, expected.glowsticks[i].g, 1.0f / 254.0f);
        EXPECT_NEAR(actual.glowsticks[i].b, expected.glowsticks[i].b, 1.0f / 254.0f);
        EXPECT_NEAR(actual.glowsticks[i].age, expected.glowsticks[i].age, 0.055f);
    }

    ASSERT_EQ(actual.monsters.size(), expected.monsters.size());
    for (size_t i = 0; i < expected.monsters.size(); ++i) {
        EXPECT_EQ(actual.monsters[i].id, expected.monsters[i].id);
        EXPECT_EQ(actual.monsters[i].type, expected.monsters[i].type);
        EXPECT_EQ(actual.monsters[i].state, expected.monsters[i].state);
        EXPECT_EQ(actual.monsters[i].flags, expected.monsters[i].flags);
        EXPECT_FLOAT_EQ(actual.monsters[i].posX, expected.monsters[i].posX);
        EXPECT_FLOAT_EQ(actual.monsters[i].posY, expected.monsters[i].posY);
        EXPECT_FLOAT_EQ(actual.monsters[i].posZ, expected.monsters[i].posZ);
        EXPECT_FLOAT_EQ(actual.monsters[i].yaw, expected.monsters[i].yaw);
        EXPECT_FLOAT_EQ(actual.monsters[i].animPhase, expected.monsters[i].animPhase);
        EXPECT_NEAR(actual.monsters[i].alertIntensity, expected.monsters[i].alertIntensity, 1.0f / 254.0f);
        EXPECT_NEAR(actual.monsters[i].headTwitch, expected.monsters[i].headTwitch, 0.002f);
        EXPECT_NEAR(actual.monsters[i].mimicRevealProgress, expected.monsters[i].mimicRevealProgress, 1.0f / 254.0f);
    }
}

// =============================================================================
// 1. NetProtocol Serialization / Deserialization & Malformed Buffer Rejection
// =============================================================================

TEST(NetProtocolTest, RoundTripAllPacketTypes) {
    EXPECT_EQ(NET_PROTOCOL_VERSION, 3u);

    // Hello
    {
        NetHello in{};
        in.clientNonce = 0x1122334455667788ULL;
        in.callsign = "RECON-02";
        const auto bytes = serializeHello(in);
        ASSERT_FALSE(bytes.empty());
        NetHello out{};
        ASSERT_TRUE(deserializeHello(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.clientNonce, in.clientNonce);
        EXPECT_EQ(out.callsign, in.callsign);
    }

    // Welcome
    {
        NetWelcome in{};
        in.assignedPlayerId = 1u;
        in.difficulty = 2u;
        in.challengeMode = 0u;
        in.seed = 0xDEADBEEFCAFE0001ULL;
        in.hostCallsign = "WARDEN-01";
        const auto bytes = serializeWelcome(in);
        ASSERT_FALSE(bytes.empty());
        NetWelcome out{};
        ASSERT_TRUE(deserializeWelcome(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.assignedPlayerId, in.assignedPlayerId);
        EXPECT_EQ(out.difficulty, in.difficulty);
        EXPECT_EQ(out.challengeMode, in.challengeMode);
        EXPECT_EQ(out.seed, in.seed);
        EXPECT_EQ(out.hostCallsign, in.hostCallsign);
    }

    // ClientInput
    {
        NetClientInput in{};
        in.seq = 777u;
        in.forward = 1.0f;
        in.right = -0.5f;
        in.yaw = 2.345f;
        in.pitch = -0.456f;
        in.predX = 12.25f;
        in.predY = 0.0f;
        in.predZ = -34.75f;
        in.voiceLevel = 0.68f;
        in.flags = INPUT_SPRINT | INPUT_INTERACT_HELD | INPUT_WALKIE_HELD | INPUT_RADIO_PING_PRESSED;
        const auto bytes = serializeClientInput(in);
        ASSERT_FALSE(bytes.empty());
        NetClientInput out{};
        ASSERT_TRUE(deserializeClientInput(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.seq, in.seq);
        EXPECT_FLOAT_EQ(out.forward, in.forward);
        EXPECT_FLOAT_EQ(out.right, in.right);
        EXPECT_FLOAT_EQ(out.yaw, in.yaw);
        EXPECT_FLOAT_EQ(out.pitch, in.pitch);
        EXPECT_FLOAT_EQ(out.predX, in.predX);
        EXPECT_FLOAT_EQ(out.predY, in.predY);
        EXPECT_FLOAT_EQ(out.predZ, in.predZ);
        EXPECT_FLOAT_EQ(out.voiceLevel, in.voiceLevel);
        EXPECT_EQ(out.flags, in.flags);
    }

    // WorldSnapshot (55x55 worst-case stress: 85 doors, 35 glowsticks, 7 monsters)
    {
        const NetWorldSnapshot in = makeStress55x55Snapshot();
        const auto bytes = serializeWorldSnapshot(in);
        ASSERT_FALSE(bytes.empty());
        EXPECT_LE(bytes.size(), MAX_PACKET_SIZE)
            << "Worst-case 55x55 WorldSnapshot exceeded single-packet MTU budget";

        NetWorldSnapshot out{};
        ASSERT_TRUE(deserializeWorldSnapshot(bytes.data(), bytes.size(), out));
        expectSnapshotsEquivalent(in, out);
    }

    // ReliableEvent
    {
        NetReliableEvent in{};
        in.seq = 99u;
        in.type = NetReliableEventType::MimicVoiceReplay;
        in.actorId = 1u;
        in.subType = 3u;
        in.modeParam = 2u;
        in.targetId = -12;
        in.x = 55.25f;
        in.y = 1.5f;
        in.z = 83.75f;
        in.param64 = 0x0102030405060708ULL;
        in.text = "SECTOR-B-CORRIDOR";
        const auto bytes = serializeReliableEvent(in);
        ASSERT_FALSE(bytes.empty());
        NetReliableEvent out{};
        ASSERT_TRUE(deserializeReliableEvent(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.seq, in.seq);
        EXPECT_EQ(out.type, in.type);
        EXPECT_EQ(out.actorId, in.actorId);
        EXPECT_EQ(out.subType, in.subType);
        EXPECT_EQ(out.modeParam, in.modeParam);
        EXPECT_EQ(out.targetId, in.targetId);
        EXPECT_FLOAT_EQ(out.x, in.x);
        EXPECT_FLOAT_EQ(out.y, in.y);
        EXPECT_FLOAT_EQ(out.z, in.z);
        EXPECT_EQ(out.param64, in.param64);
        EXPECT_EQ(out.text, in.text);
    }

    // ReliableAck
    {
        NetReliableAck in{};
        in.ackSeq = 512u;
        in.ackBitmask = 0xA5A5F00Du;
        const auto bytes = serializeReliableAck(in);
        ASSERT_FALSE(bytes.empty());
        NetReliableAck out{};
        ASSERT_TRUE(deserializeReliableAck(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.ackSeq, in.ackSeq);
        EXPECT_EQ(out.ackBitmask, in.ackBitmask);
    }

    // Voice
    {
        NetVoicePacket in{};
        in.seq = 12345u;
        in.senderId = 1u;
        in.flags = VFLAG_WALKIE_TALKIE | VFLAG_CLIP_CANDIDATE;
        in.rmsLevel = 0.4125f;
        in.opusData = {0x48u, 0x11u, 0x22u, 0x33u, 0x44u, 0xFFu, 0x00u, 0x7Eu};
        const auto bytes = serializeVoicePacket(in);
        ASSERT_FALSE(bytes.empty());
        NetVoicePacket out{};
        ASSERT_TRUE(deserializeVoicePacket(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.seq, in.seq);
        EXPECT_EQ(out.senderId, in.senderId);
        EXPECT_EQ(out.flags, in.flags);
        EXPECT_FLOAT_EQ(out.rmsLevel, in.rmsLevel);
        EXPECT_EQ(out.opusData, in.opusData);
    }

    // Ping & Pong
    {
        NetPing pingIn{42u, 9876543210123ULL};
        const auto pingBytes = serializePing(pingIn);
        ASSERT_FALSE(pingBytes.empty());
        NetPing pingOut{};
        ASSERT_TRUE(deserializePing(pingBytes.data(), pingBytes.size(), pingOut));
        EXPECT_EQ(pingOut.seq, pingIn.seq);
        EXPECT_EQ(pingOut.timestampUs, pingIn.timestampUs);

        NetPong pongIn{42u, 9876543210123ULL};
        const auto pongBytes = serializePong(pongIn);
        ASSERT_FALSE(pongBytes.empty());
        NetPong pongOut{};
        ASSERT_TRUE(deserializePong(pongBytes.data(), pongBytes.size(), pongOut));
        EXPECT_EQ(pongOut.seq, pongIn.seq);
        EXPECT_EQ(pongOut.echoedTimestampUs, pongIn.echoedTimestampUs);
    }

    // LanBeacon
    {
        NetLanBeacon in{};
        in.gamePort = 7799u;
        in.difficulty = 2u;
        in.challengeMode = 2u;
        in.seed = 4242424242ULL;
        in.hostName = "BUNKER-HOST-01";
        const auto bytes = serializeLanBeacon(in);
        ASSERT_FALSE(bytes.empty());
        NetLanBeacon out{};
        ASSERT_TRUE(deserializeLanBeacon(bytes.data(), bytes.size(), out));
        EXPECT_EQ(out.gamePort, in.gamePort);
        EXPECT_EQ(out.difficulty, in.difficulty);
        EXPECT_EQ(out.challengeMode, in.challengeMode);
        EXPECT_EQ(out.seed, in.seed);
        EXPECT_EQ(out.hostName, in.hostName);
    }
}

TEST(NetProtocolTest, RejectsMalformedTruncatedAndWrongHeaderBuffers) {
    // Null / empty buffers
    {
        NetHello h{};
        NetWorldSnapshot s{};
        NetReliableEvent e{};
        NetVoicePacket v{};
        EXPECT_FALSE(deserializeHello(nullptr, 0, h));
        EXPECT_FALSE(deserializeHello(nullptr, 16, h));
        EXPECT_FALSE(deserializeWorldSnapshot(nullptr, 0, s));
        EXPECT_FALSE(deserializeReliableEvent(nullptr, 0, e));
        EXPECT_FALSE(deserializeVoicePacket(nullptr, 0, v));
    }

    // Wrong magic, wrong version, wrong packet type
    {
        const auto validHello = serializeHello(NetHello{99u, "OPERATIVE"});
        ASSERT_GE(validHello.size(), 10u);

        auto badMagic = validHello;
        badMagic[0] ^= 0xFFu;
        NetHello out{};
        EXPECT_FALSE(deserializeHello(badMagic.data(), badMagic.size(), out));

        auto badVersion = validHello;
        badVersion[4] = static_cast<uint8_t>(NET_PROTOCOL_VERSION + 1u);
        EXPECT_FALSE(deserializeHello(badVersion.data(), badVersion.size(), out));

        auto badType = validHello;
        badType[5] = 0xFEu;
        EXPECT_FALSE(deserializeHello(badType.data(), badType.size(), out));

        // Mismatched valid packet type (Hello parsed as Welcome / ClientInput / Ping)
        NetWelcome w{};
        NetClientInput ci{};
        NetPing p{};
        EXPECT_FALSE(deserializeWelcome(validHello.data(), validHello.size(), w));
        EXPECT_FALSE(deserializeClientInput(validHello.data(), validHello.size(), ci));
        EXPECT_FALSE(deserializePing(validHello.data(), validHello.size(), p));
    }

    // Truncated at every possible prefix length for every packet type
    {
        const auto checkAllTruncations = [](const std::vector<uint8_t>& pkt, auto deserializeFn) {
            ASSERT_GT(pkt.size(), 6u);
            for (size_t cut = 0; cut < pkt.size(); ++cut) {
                EXPECT_FALSE(deserializeFn(pkt.data(), cut))
                    << "Accepted truncated packet at length " << cut << " / " << pkt.size();
            }
        };

        checkAllTruncations(serializeHello(NetHello{7u, "A"}), [](const uint8_t* d, size_t n) {
            NetHello o{};
            return deserializeHello(d, n, o);
        });
        checkAllTruncations(serializeWelcome(NetWelcome{1u, 1u, 1u, 55u, "HOST"}), [](const uint8_t* d, size_t n) {
            NetWelcome o{};
            return deserializeWelcome(d, n, o);
        });
        checkAllTruncations(serializeClientInput(NetClientInput{}), [](const uint8_t* d, size_t n) {
            NetClientInput o{};
            return deserializeClientInput(d, n, o);
        });
        checkAllTruncations(serializeWorldSnapshot(makeStress55x55Snapshot()), [](const uint8_t* d, size_t n) {
            NetWorldSnapshot o{};
            return deserializeWorldSnapshot(d, n, o);
        });
        checkAllTruncations(serializeReliableEvent(NetReliableEvent{1u, NetReliableEventType::RadioPing, 0, 0, 1, -1, 1, 2, 3, 4, "PING"}),
                            [](const uint8_t* d, size_t n) {
            NetReliableEvent o{};
            return deserializeReliableEvent(d, n, o);
        });
        checkAllTruncations(serializeReliableAck(NetReliableAck{5u, 3u}), [](const uint8_t* d, size_t n) {
            NetReliableAck o{};
            return deserializeReliableAck(d, n, o);
        });
        checkAllTruncations(serializeVoicePacket(NetVoicePacket{1u, 0u, 0u, 0.2f, {1u, 2u, 3u, 4u}}),
                            [](const uint8_t* d, size_t n) {
            NetVoicePacket o{};
            return deserializeVoicePacket(d, n, o);
        });
        checkAllTruncations(serializePing(NetPing{1u, 100u}), [](const uint8_t* d, size_t n) {
            NetPing o{};
            return deserializePing(d, n, o);
        });
        checkAllTruncations(serializePong(NetPong{1u, 100u}), [](const uint8_t* d, size_t n) {
            NetPong o{};
            return deserializePong(d, n, o);
        });
        checkAllTruncations(serializeLanBeacon(NetLanBeacon{7777u, 1u, 1u, 123u, "HOST"}), [](const uint8_t* d, size_t n) {
            NetLanBeacon o{};
            return deserializeLanBeacon(d, n, o);
        });
    }

    // Crafted invalid ReliableEventType and excessive opus payload length
    {
        auto badEv = serializeReliableEvent(NetReliableEvent{1u, NetReliableEventType::StartRun, 0, 0, 1, -1, 0, 0, 0, 0, ""});
        // Header is 6 bytes, seq is 4 bytes -> offset 10 is rawType.
        ASSERT_GT(badEv.size(), 10u);
        badEv[10] = 250u;
        NetReliableEvent outEv{};
        EXPECT_FALSE(deserializeReliableEvent(badEv.data(), badEv.size(), outEv));

        ByteWriter w(64);
        writePacketHeader(w, PacketType::Voice);
        w.writeU32(1u);
        w.writeU8(0u);
        w.writeU8(0u);
        w.writeFloat(0.5f);
        w.writeU16(9999u); // exceeds MAX_OPUS_BYTES_IN_VOICE
        const auto badVoice = w.takeBytes();
        NetVoicePacket outVoice{};
        EXPECT_FALSE(deserializeVoicePacket(badVoice.data(), badVoice.size(), outVoice));
    }

    // NaN / Inf floats sanitize to finite 0.0f
    {
        NetClientInput nanInput{};
        nanInput.seq = 1u;
        nanInput.forward = std::numeric_limits<float>::quiet_NaN();
        nanInput.right = std::numeric_limits<float>::infinity();
        nanInput.yaw = -std::numeric_limits<float>::infinity();
        const auto bytes = serializeClientInput(nanInput);
        NetClientInput out{};
        ASSERT_TRUE(deserializeClientInput(bytes.data(), bytes.size(), out));
        EXPECT_TRUE(std::isfinite(out.forward));
        EXPECT_TRUE(std::isfinite(out.right));
        EXPECT_TRUE(std::isfinite(out.yaw));
        EXPECT_FLOAT_EQ(out.forward, 0.0f);
        EXPECT_FLOAT_EQ(out.right, 0.0f);
        EXPECT_FLOAT_EQ(out.yaw, 0.0f);
    }
}

TEST(NetProtocolTest, ParseEndpointHandlesValidAndInvalidStrings) {
    const auto ep1 = parseEndpoint("127.0.0.1", 7777);
    ASSERT_TRUE(ep1.has_value());
    EXPECT_EQ(ep1->ipString(), "127.0.0.1");
    EXPECT_EQ(ep1->port, 7777u);
    EXPECT_EQ(ep1->toString(), "127.0.0.1:7777");

    const auto ep2 = parseEndpoint(" 127.0.0.1:9123 ", 7777);
    ASSERT_TRUE(ep2.has_value());
    EXPECT_EQ(ep2->ipString(), "127.0.0.1");
    EXPECT_EQ(ep2->port, 9123u);

    const auto ep3 = parseEndpoint("localhost:8444", 7777);
    ASSERT_TRUE(ep3.has_value());
    EXPECT_EQ(*ep3, NetEndpoint::loopback(8444u));

    EXPECT_FALSE(parseEndpoint("", 7777).has_value());
    EXPECT_FALSE(parseEndpoint(":7777", 7777).has_value());
    EXPECT_FALSE(parseEndpoint("127.0.0.1:", 7777).has_value());
    EXPECT_FALSE(parseEndpoint("127.0.0.1:0", 7777).has_value());
    EXPECT_FALSE(parseEndpoint("127.0.0.1:70000", 7777).has_value());
    EXPECT_FALSE(parseEndpoint("127.0.0.1:abc", 7777).has_value());
    EXPECT_FALSE(parseEndpoint("::1", 7777).has_value());
}

// =============================================================================
// 2. Real POSIX UDP Loopback P2P Tests (127.0.0.1, ephemeral port 0)
// =============================================================================

TEST(CoopPeerLoopbackTest, HandshakeBidirectionalInputAndWorldSnapshot) {
    CoopPeer host;
    CoopPeer client;

    constexpr uint8_t kDiff = 2u;
    constexpr uint64_t kSeed = 0x1337C00B55AA1122ULL;
    ASSERT_TRUE(connectLoopbackPeers(host, client, kDiff, kSeed, "HOST-UNIT", "CLIENT-UNIT"));

    EXPECT_EQ(host.role(), PeerRole::Host);
    EXPECT_EQ(client.role(), PeerRole::Client);
    EXPECT_TRUE(host.isConnected());
    EXPECT_TRUE(client.isConnected());
    EXPECT_EQ(host.remoteCallsign(), "CLIENT-UNIT");
    EXPECT_EQ(client.remoteCallsign(), "HOST-UNIT");
    EXPECT_EQ(client.lobbyDifficulty(), kDiff);
    EXPECT_EQ(client.lobbySeed(), kSeed);
    EXPECT_GT(host.stats().packetsSent, 0u);
    EXPECT_GT(host.stats().packetsRecv, 0u);
    EXPECT_GT(client.stats().packetsSent, 0u);
    EXPECT_GT(client.stats().packetsRecv, 0u);

    // Client -> Host NetClientInput (verify newest seq wins and stale seq is dropped)
    NetClientInput inNew{};
    inNew.seq = 10u;
    inNew.forward = 1.0f;
    inNew.right = -0.25f;
    inNew.yaw = 1.2f;
    inNew.pitch = -0.3f;
    inNew.predX = 14.5f;
    inNew.predY = 0.0f;
    inNew.predZ = 22.75f;
    inNew.voiceLevel = 0.52f;
    inNew.flags = INPUT_SPRINT | INPUT_FLASHLIGHT_PRESSED;
    ASSERT_TRUE(client.sendClientInput(inNew));

    pumpPeers(host, client, 10, 0.016f, 1);

    NetClientInput recvIn{};
    ASSERT_TRUE(host.hasLatestClientInput());
    ASSERT_TRUE(host.takeLatestClientInput(recvIn));
    EXPECT_FALSE(host.hasLatestClientInput());
    EXPECT_EQ(recvIn.seq, inNew.seq);
    EXPECT_FLOAT_EQ(recvIn.forward, inNew.forward);
    EXPECT_FLOAT_EQ(recvIn.right, inNew.right);
    EXPECT_FLOAT_EQ(recvIn.predX, inNew.predX);
    EXPECT_FLOAT_EQ(recvIn.predZ, inNew.predZ);
    EXPECT_FLOAT_EQ(recvIn.voiceLevel, inNew.voiceLevel);
    EXPECT_EQ(recvIn.flags, inNew.flags);

    // Out-of-order older input seq should be ignored
    NetClientInput inStale = inNew;
    inStale.seq = 5u;
    inStale.forward = -1.0f;
    ASSERT_TRUE(client.sendClientInput(inStale));
    pumpPeers(host, client, 6, 0.016f, 1);
    EXPECT_FALSE(host.hasLatestClientInput());

    // Host -> Client full 55x55 stress NetWorldSnapshot
    const NetWorldSnapshot snapIn = makeStress55x55Snapshot();
    ASSERT_TRUE(host.sendWorldSnapshot(snapIn));

    pumpPeers(host, client, 10, 0.016f, 1);

    NetWorldSnapshot snapOut{};
    ASSERT_TRUE(client.hasLatestSnapshot());
    ASSERT_TRUE(client.takeLatestSnapshot(snapOut));
    EXPECT_FALSE(client.hasLatestSnapshot());
    expectSnapshotsEquivalent(snapIn, snapOut);

    // Older snapshot tick should be ignored
    NetWorldSnapshot staleSnap = snapIn;
    staleSnap.tick = 100u;
    ASSERT_TRUE(host.sendWorldSnapshot(staleSnap));
    pumpPeers(host, client, 6, 0.016f, 1);
    EXPECT_FALSE(client.hasLatestSnapshot());

    // Heartbeat Ping/Pong populates RTT on loopback
    pumpPeers(host, client, 80, 0.02f, 1);
    EXPECT_GE(client.stats().rttMs, 0.0f);
    EXPECT_LT(client.stats().rttMs, 500.0f);
}

TEST(CoopPeerLoopbackTest, ReliableEventsRecover100PercentUnder45PercentPacketLossWithoutDuplicates) {
    CoopPeer host;
    CoopPeer client;
    ASSERT_TRUE(connectLoopbackPeers(host, client, 1u, 7777ULL));

    // Inject heavy bidirectional 45% simulated UDP packet loss.
    host.setSimulatedDropRate(0.45f);
    client.setSimulatedDropRate(0.45f);
    EXPECT_FLOAT_EQ(host.simulatedDropRate(), 0.45f);
    EXPECT_FLOAT_EQ(client.simulatedDropRate(), 0.45f);

    constexpr int kHostToClientCount = 24;
    constexpr int kClientToHostCount = 16;

    // Also include LobbyConfigSync from host to verify automatic client lobby sync.
    host.updateHostLobbyConfig(2u, 0xABCDEF0123456789ULL, 0u);

    for (int i = 0; i < kHostToClientCount; ++i) {
        NetReliableEvent ev{};
        ev.type = (i % 2 == 0) ? NetReliableEventType::CoreCollected : NetReliableEventType::MimicFakePing;
        ev.actorId = 0u;
        ev.subType = static_cast<uint8_t>(i);
        ev.targetId = static_cast<int16_t>(100 + i);
        ev.x = static_cast<float>(i) * 2.5f;
        ev.y = 0.0f;
        ev.z = static_cast<float>(i) * -1.25f;
        ev.param64 = static_cast<uint64_t>(1000 + i);
        ev.text = "H2C_" + std::to_string(i);
        ASSERT_TRUE(host.sendReliableEvent(std::move(ev)));
    }

    for (int i = 0; i < kClientToHostCount; ++i) {
        NetReliableEvent ev{};
        ev.type = NetReliableEventType::RadioPing;
        ev.actorId = 1u;
        ev.subType = static_cast<uint8_t>(i);
        ev.targetId = static_cast<int16_t>(200 + i);
        ev.x = static_cast<float>(i) * 3.0f;
        ev.param64 = static_cast<uint64_t>(2000 + i);
        ev.text = "C2H_" + std::to_string(i);
        ASSERT_TRUE(client.sendReliableEvent(std::move(ev)));
    }

    std::vector<NetReliableEvent> clientReceived;
    std::vector<NetReliableEvent> hostReceived;
    std::set<uint32_t> clientSeenSeqs;
    std::set<uint32_t> hostSeenSeqs;

    // Total host->client events = 1 LobbyConfigSync + kHostToClientCount.
    const size_t expectedClientTotal = static_cast<size_t>(kHostToClientCount + 1);
    const size_t expectedHostTotal = static_cast<size_t>(kClientToHostCount);

    for (int step = 0; step < 300; ++step) {
        host.update(0.03f);
        client.update(0.03f);

        for (NetReliableEvent& ev : client.consumeReliableEvents()) {
            EXPECT_TRUE(clientSeenSeqs.insert(ev.seq).second)
                << "Duplicate reliable event received on client, seq=" << ev.seq;
            clientReceived.push_back(std::move(ev));
        }
        for (NetReliableEvent& ev : host.consumeReliableEvents()) {
            EXPECT_TRUE(hostSeenSeqs.insert(ev.seq).second)
                << "Duplicate reliable event received on host, seq=" << ev.seq;
            hostReceived.push_back(std::move(ev));
        }

        if (clientReceived.size() >= expectedClientTotal &&
            hostReceived.size() >= expectedHostTotal &&
            step >= 40) {
            // Keep pumping briefly to verify late ACKs settle without duplicates.
            if (step >= 120) {
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    EXPECT_TRUE(host.isConnected());
    EXPECT_TRUE(client.isConnected());
    EXPECT_EQ(clientReceived.size(), expectedClientTotal);
    EXPECT_EQ(hostReceived.size(), expectedHostTotal);
    EXPECT_EQ(clientSeenSeqs.size(), expectedClientTotal);
    EXPECT_EQ(hostSeenSeqs.size(), expectedHostTotal);

    // Verify packet loss actually forced resends on both peers.
    EXPECT_GT(host.stats().reliableResends, 0u);
    EXPECT_GT(client.stats().reliableResends, 0u);

    // Verify every single event payload arrived intact.
    std::set<uint64_t> h2cParams;
    for (const auto& ev : clientReceived) {
        if (ev.type != NetReliableEventType::LobbyConfigSync) {
            h2cParams.insert(ev.param64);
        }
    }
    EXPECT_EQ(h2cParams.size(), static_cast<size_t>(kHostToClientCount));
    for (int i = 0; i < kHostToClientCount; ++i) {
        EXPECT_TRUE(h2cParams.count(static_cast<uint64_t>(1000 + i)) == 1u);
    }

    std::set<uint64_t> c2hParams;
    for (const auto& ev : hostReceived) {
        c2hParams.insert(ev.param64);
    }
    EXPECT_EQ(c2hParams.size(), static_cast<size_t>(kClientToHostCount));
    for (int i = 0; i < kClientToHostCount; ++i) {
        EXPECT_TRUE(c2hParams.count(static_cast<uint64_t>(2000 + i)) == 1u);
    }

    // LobbyConfigSync updated client's difficulty, challengeMode, and seed.
    EXPECT_EQ(client.lobbyDifficulty(), 2u);
    EXPECT_EQ(client.lobbyChallengeMode(), 0u);
    EXPECT_EQ(client.lobbySeed(), 0xABCDEF0123456789ULL);
}

TEST(LanDiscoveryLoopbackTest, DiscoversBeaconUpdatesConfigAndExpiresAfter4Seconds) {
    LanDiscovery listener;
    ASSERT_TRUE(listener.startListening(0));
    ASSERT_TRUE(listener.isListening());
    const uint16_t discoveryPort = listener.boundPort();
    ASSERT_GT(discoveryPort, 0u);

    LanDiscovery broadcaster;
    constexpr uint16_t kGamePort = 18421u;
    constexpr uint64_t kSeed1 = 1020304050ULL;
    constexpr uint64_t kSeed2 = 9080706050ULL;
    ASSERT_TRUE(broadcaster.startBroadcasting(kGamePort, 1u, kSeed1, "SECTOR-HOST", discoveryPort));
    ASSERT_TRUE(broadcaster.isBroadcasting());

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
    const LanLobbyEntry& entry = listener.lobbies().front();
    EXPECT_FALSE(entry.hostIp.empty());
    EXPECT_EQ(entry.gamePort, kGamePort);
    EXPECT_EQ(entry.difficulty, 1u);
    EXPECT_EQ(entry.seed, kSeed1);
    EXPECT_EQ(entry.hostName, "SECTOR-HOST");

    // Updating beacon config triggers an immediate updated beacon.
    broadcaster.updateBeaconConfig(2u, kSeed2, 2u);
    bool updated = false;
    for (int i = 0; i < 40; ++i) {
        listener.update(0.05f);
        if (!listener.lobbies().empty() &&
            listener.lobbies().front().difficulty == 2u &&
            listener.lobbies().front().challengeMode == 2u &&
            listener.lobbies().front().seed == kSeed2) {
            updated = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_TRUE(updated);
    ASSERT_EQ(listener.lobbies().size(), 1u);

    // Stop broadcasting and advance time past ENTRY_EXPIRY_SEC (4.0s).
    broadcaster.stop();
    EXPECT_FALSE(broadcaster.isBroadcasting());

    // Drain any in-flight packet first, then age beyond 4.0s.
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    listener.update(0.1f);
    ASSERT_EQ(listener.lobbies().size(), 1u);

    // Still present at ~3.0s
    for (int i = 0; i < 6; ++i) {
        listener.update(0.5f);
    }
    EXPECT_EQ(listener.lobbies().size(), 1u);

    // Expired once > 4.0s total silence
    for (int i = 0; i < 4; ++i) {
        listener.update(0.5f);
    }
    EXPECT_TRUE(listener.lobbies().empty());
}

TEST(CoopPeerLoopbackTest, GracefulDisconnectAndSilenceTimeout) {
    // 1. Client graceful disconnect notifies host cleanly.
    {
        CoopPeer host;
        CoopPeer client;
        ASSERT_TRUE(connectLoopbackPeers(host, client));

        client.disconnect(/*sendNotice=*/true);
        EXPECT_EQ(client.connectionState(), PeerConnectionState::Disconnected);
        EXPECT_FALSE(client.isConnected());

        for (int i = 0; i < 30 && host.isConnected(); ++i) {
            host.update(0.016f);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        EXPECT_EQ(host.connectionState(), PeerConnectionState::Disconnected);
        EXPECT_FALSE(host.isConnected());

        const auto events = host.consumeReliableEvents();
        bool sawDisconnect = false;
        for (const auto& ev : events) {
            if (ev.type == NetReliableEventType::Disconnect) {
                sawDisconnect = true;
                EXPECT_EQ(ev.actorId, 1u);
            }
        }
        EXPECT_TRUE(sawDisconnect);
    }

    // 2. Host graceful disconnect notifies client cleanly.
    {
        CoopPeer host;
        CoopPeer client;
        ASSERT_TRUE(connectLoopbackPeers(host, client));

        host.disconnect(/*sendNotice=*/true);
        for (int i = 0; i < 30 && client.isConnected(); ++i) {
            client.update(0.016f);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        EXPECT_EQ(client.connectionState(), PeerConnectionState::Disconnected);
        const auto events = client.consumeReliableEvents();
        bool sawDisconnect = false;
        for (const auto& ev : events) {
            if (ev.type == NetReliableEventType::Disconnect) {
                sawDisconnect = true;
                EXPECT_EQ(ev.actorId, 0u);
            }
        }
        EXPECT_TRUE(sawDisconnect);
    }

    // 3. Silent drop triggers CONNECTION_TIMEOUT_SEC (6.0s) -> TimedOut.
    {
        CoopPeer host;
        CoopPeer client;
        ASSERT_TRUE(connectLoopbackPeers(host, client));

        client.disconnect(/*sendNotice=*/false);

        // Drain any remaining queued packets first.
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        host.update(0.05f);
        EXPECT_TRUE(host.isConnected());

        // Advance just under timeout: still connected.
        for (int i = 0; i < 10; ++i) {
            host.update(0.5f); // +5.0s
        }
        EXPECT_EQ(host.connectionState(), PeerConnectionState::Connected);

        // Cross 6.0s threshold: transitions to TimedOut.
        for (int i = 0; i < 4; ++i) {
            host.update(0.5f);
        }
        EXPECT_EQ(host.connectionState(), PeerConnectionState::TimedOut);
        EXPECT_FALSE(host.isConnected());
    }

    // 4. Unreachable/silent host during Connecting handshake times out cleanly.
    {
        UdpSocket blackhole;
        ASSERT_TRUE(blackhole.open(0));
        ASSERT_GT(blackhole.localPort(), 0u);

        CoopPeer client;
        ASSERT_TRUE(client.startClient("127.0.0.1", blackhole.localPort(), "LOST"));
        EXPECT_EQ(client.connectionState(), PeerConnectionState::Connecting);

        for (int i = 0; i < 14; ++i) {
            client.update(0.5f);
        }
        EXPECT_EQ(client.connectionState(), PeerConnectionState::TimedOut);
        EXPECT_FALSE(client.isConnected());
    }
}

// =============================================================================
// 3. Pure-CPU VoiceCodec (libopus) over Real UDP Loopback, DSP & Co-op SoundSynth
// =============================================================================

TEST(VoiceCodecLoopbackTest, OpusEncodeUdpLoopbackDecodeSineWaveAndPlc) {
    VoiceCodec txCodec;
    VoiceCodec rxCodec;
    ASSERT_TRUE(txCodec.init());
    ASSERT_TRUE(rxCodec.init());
    EXPECT_TRUE(txCodec.isInitialized());
    EXPECT_TRUE(rxCodec.isInitialized());

    CoopPeer host;
    CoopPeer client;
    ASSERT_TRUE(connectLoopbackPeers(host, client));

    constexpr int kFrameCount = 12;
    constexpr double kFreqHz = 440.0;
    constexpr double kAmp = 16000.0;

    std::vector<int16_t> originalPcm;
    originalPcm.reserve(static_cast<size_t>(kFrameCount) * VOICE_FRAME_SAMPLES);
    std::vector<int16_t> decodedPcm;
    decodedPcm.reserve(static_cast<size_t>(kFrameCount) * VOICE_FRAME_SAMPLES);

    uint32_t sentFrames = 0;
    for (int f = 0; f < kFrameCount; ++f) {
        std::array<int16_t, VOICE_FRAME_SAMPLES> frame{};
        for (size_t i = 0; i < VOICE_FRAME_SAMPLES; ++i) {
            const size_t sampleIdx = static_cast<size_t>(f) * VOICE_FRAME_SAMPLES + i;
            const double t = static_cast<double>(sampleIdx) / static_cast<double>(VOICE_SAMPLE_RATE);
            const int16_t s = static_cast<int16_t>(std::lround(kAmp * std::sin(2.0 * kPi * kFreqHz * t)));
            frame[i] = s;
            originalPcm.push_back(s);
        }

        std::vector<uint8_t> opusBytes;
        ASSERT_TRUE(txCodec.encode(frame.data(), opusBytes));
        EXPECT_GT(opusBytes.size(), 4u);
        EXPECT_LE(opusBytes.size(), VOICE_MAX_PACKET_BYTES);

        NetVoicePacket pkt{};
        pkt.seq = ++sentFrames;
        pkt.senderId = 1u;
        pkt.flags = VFLAG_CLIP_CANDIDATE;
        pkt.rmsLevel = computeRmsNormalized(frame.data(), frame.size());
        pkt.opusData = std::move(opusBytes);

        ASSERT_TRUE(client.sendVoicePacket(pkt));
        pumpPeers(host, client, 4, 0.01f, 1);

        const auto received = host.consumeVoicePackets();
        ASSERT_EQ(received.size(), 1u);
        EXPECT_EQ(received[0].seq, sentFrames);
        EXPECT_EQ(received[0].senderId, 1u);
        EXPECT_EQ(received[0].flags, VFLAG_CLIP_CANDIDATE);
        EXPECT_GT(received[0].rmsLevel, 0.25f);

        std::array<int16_t, VOICE_FRAME_SAMPLES> outFrame{};
        ASSERT_TRUE(rxCodec.decode(received[0].opusData.data(), received[0].opusData.size(), outFrame));
        decodedPcm.insert(decodedPcm.end(), outFrame.begin(), outFrame.end());
    }

    ASSERT_EQ(decodedPcm.size(), originalPcm.size());

    // Measure steady-state RMS energy and peak cross-correlation across Opus algorithmic lookahead lag.
    const size_t evalStart = 5u * VOICE_FRAME_SAMPLES;
    const size_t evalLen = 5u * VOICE_FRAME_SAMPLES;
    ASSERT_LE(evalStart + evalLen, decodedPcm.size());

    const float decodedRms = computeRmsNormalized(decodedPcm.data() + evalStart, evalLen);
    EXPECT_GT(decodedRms, 0.20f) << "Decoded Opus sine wave is unexpectedly quiet";
    EXPECT_LT(decodedRms, 0.70f);

    double bestCorr = -1.0;
    for (size_t lag = 0; lag <= 320; ++lag) {
        double dot = 0.0;
        double normOrig = 0.0;
        double normDec = 0.0;
        for (size_t i = 0; i < evalLen; ++i) {
            const double x = static_cast<double>(originalPcm[evalStart + i - lag]);
            const double y = static_cast<double>(decodedPcm[evalStart + i]);
            dot += x * y;
            normOrig += x * x;
            normDec += y * y;
        }
        const double denom = std::sqrt(normOrig * normDec);
        if (denom > 1.0) {
            bestCorr = std::max(bestCorr, dot / denom);
        }
    }
    EXPECT_GT(bestCorr, 0.80) << "Decoded Opus sine waveform correlation too low";

    // Packet Loss Concealment (PLC) produces smooth non-silent continuation audio.
    std::array<int16_t, VOICE_FRAME_SAMPLES> plcFrame{};
    ASSERT_TRUE(rxCodec.decodePacketLoss(plcFrame));
    const float plcRms = computeRmsNormalized(plcFrame.data(), plcFrame.size());
    EXPECT_TRUE(std::isfinite(plcRms));
    EXPECT_GT(plcRms, 0.05f) << "Opus PLC produced silent frame after active tone";

    // Error handling: invalid decode arguments & move semantics.
    std::array<int16_t, VOICE_FRAME_SAMPLES> badOut{};
    badOut.fill(1234);
    EXPECT_FALSE(rxCodec.decode(nullptr, 10, badOut));
    EXPECT_EQ(badOut[0], 0);
    EXPECT_FALSE(rxCodec.decode(reinterpret_cast<const uint8_t*>("x"), 0, badOut));
    EXPECT_FALSE(rxCodec.decode(reinterpret_cast<const uint8_t*>("x"), VOICE_MAX_PACKET_BYTES + 1, badOut));

    VoiceCodec movedCodec = std::move(rxCodec);
    EXPECT_FALSE(rxCodec.isInitialized());
    EXPECT_TRUE(movedCodec.isInitialized());
    EXPECT_FALSE(rxCodec.decodePacketLoss(badOut));
}

TEST(VoiceCodecDspTest, WalkieTalkieAndMimicCorruptedClipAreDeterministicBoundedAndNonZero) {
    // Build a 1.5-second 24 kHz synthetic speech-like harmonic signal.
    constexpr size_t kSamples = static_cast<size_t>(VOICE_SAMPLE_RATE) * 3u / 2u; // 36000 samples
    std::vector<int16_t> cleanVoice(kSamples);
    for (size_t i = 0; i < kSamples; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(VOICE_SAMPLE_RATE);
        const double env = 0.5 + 0.5 * std::sin(2.0 * kPi * 3.5 * t);
        const double sig = 0.55 * std::sin(2.0 * kPi * 620.0 * t) +
                           0.30 * std::sin(2.0 * kPi * 1240.0 * t) +
                           0.15 * std::sin(2.0 * kPi * 1860.0 * t);
        cleanVoice[i] = static_cast<int16_t>(std::lround(14000.0 * env * sig));
    }

    // 1. applyWalkieTalkieDsp: deterministic, bounded, non-zero, transforms signal.
    std::vector<int16_t> walkie1 = cleanVoice;
    std::vector<int16_t> walkie2 = cleanVoice;
    uint32_t rng1 = 0x12345678u;
    uint32_t rng2 = 0x12345678u;
    applyWalkieTalkieDsp(walkie1.data(), walkie1.size(), rng1);
    applyWalkieTalkieDsp(walkie2.data(), walkie2.size(), rng2);

    EXPECT_EQ(walkie1, walkie2);
    EXPECT_EQ(rng1, rng2);
    EXPECT_NE(walkie1, cleanVoice);

    int walkiePeak = 0;
    for (int16_t s : walkie1) {
        walkiePeak = std::max(walkiePeak, std::abs(static_cast<int>(s)));
    }
    const float walkieRms = computeRmsNormalized(walkie1.data(), walkie1.size());
    EXPECT_TRUE(std::isfinite(walkieRms));
    EXPECT_GT(walkieRms, 0.05f);
    EXPECT_LE(walkiePeak, 32767);

    // Streaming variant across 480-sample chunks matches one-shot bit-for-bit.
    std::vector<int16_t> walkieStream = cleanVoice;
    uint32_t rngStream = 0x12345678u;
    WalkieTalkieFilterState filterState{};
    for (size_t offset = 0; offset < walkieStream.size(); offset += VOICE_FRAME_SAMPLES) {
        const size_t chunk = std::min(VOICE_FRAME_SAMPLES, walkieStream.size() - offset);
        applyWalkieTalkieDspStreaming(walkieStream.data() + offset, chunk, rngStream, filterState);
    }
    EXPECT_EQ(walkieStream, walkie1);
    EXPECT_EQ(rngStream, rng1);

    // 2. buildMimicCorruptedClip: deterministic, bounded, non-zero, adds VHS static tail.
    EXPECT_TRUE(buildMimicCorruptedClip({}, 42u).empty());

    const std::vector<int16_t> mimic1 = buildMimicCorruptedClip(cleanVoice, 0x9001u);
    const std::vector<int16_t> mimic2 = buildMimicCorruptedClip(cleanVoice, 0x9001u);
    const std::vector<int16_t> mimicDiffSeed = buildMimicCorruptedClip(cleanVoice, 0x9002u);

    EXPECT_EQ(mimic1, mimic2);
    EXPECT_NE(mimic1, mimicDiffSeed);
    EXPECT_GT(mimic1.size(), cleanVoice.size()) << "Expected Mimic clip to include VHS static tail";

    int mimicPeak = 0;
    for (int16_t s : mimic1) {
        mimicPeak = std::max(mimicPeak, std::abs(static_cast<int>(s)));
    }
    const float mimicRms = computeRmsNormalized(mimic1.data(), mimic1.size());
    EXPECT_TRUE(std::isfinite(mimicRms));
    EXPECT_GT(mimicRms, 0.05f);
    EXPECT_LE(mimicPeak, 32767);

    // Verify trailing VHS static tail has audible non-zero energy.
    const size_t tailCheckLen = 4000u;
    ASSERT_GT(mimic1.size(), tailCheckLen);
    const float tailRms = computeRmsNormalized(mimic1.data() + (mimic1.size() - tailCheckLen), tailCheckLen);
    EXPECT_TRUE(std::isfinite(tailRms));
    EXPECT_GT(tailRms, 0.005f);
}

TEST(VoiceCodecDspTest, VoiceAgcLiftsQuietMicWithoutAmplifyingSilenceOrClippingLoudSpeech) {
    // 1. Quiet microphone signal (~0.025 RMS, -32 dBFS) should converge smoothly toward ~0.22 RMS.
    VoiceAgcState quietState{};
    float finalQuietRms = 0.0f;
    for (int frame = 0; frame < 20; ++frame) {
        std::array<int16_t, VOICE_FRAME_SAMPLES> pcm{};
        for (size_t i = 0; i < VOICE_FRAME_SAMPLES; ++i) {
            const double t = static_cast<double>(frame * VOICE_FRAME_SAMPLES + i) /
                             static_cast<double>(VOICE_SAMPLE_RATE);
            pcm[i] = static_cast<int16_t>(std::lround(1150.0 * std::sin(2.0 * kPi * 520.0 * t)));
        }
        finalQuietRms = applyVoiceAgcAndGain(pcm.data(), pcm.size(), quietState, 1.0f, 0.22f, 10.0f, 0.006f);
    }
    EXPECT_GT(finalQuietRms, 0.16f) << "Quiet mic should be automatically boosted to clear speech loudness";
    EXPECT_LT(finalQuietRms, 0.30f);

    // 2. Very loud speech with 300% user gain must stay soft-limited within int16 bounds.
    VoiceAgcState loudState{};
    std::array<int16_t, VOICE_FRAME_SAMPLES> loudPcm{};
    for (size_t i = 0; i < VOICE_FRAME_SAMPLES; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(VOICE_SAMPLE_RATE);
        loudPcm[i] = static_cast<int16_t>(std::lround(26000.0 * std::sin(2.0 * kPi * 440.0 * t)));
    }
    const float loudOutRms = applyVoiceAgcAndGain(loudPcm.data(), loudPcm.size(), loudState, 3.0f, 0.22f, 10.0f, 0.006f);
    EXPECT_TRUE(std::isfinite(loudOutRms));
    for (int16_t s : loudPcm) {
        EXPECT_LE(std::abs(static_cast<int>(s)), 32767);
    }

    // 3. Faint background noise below speech gate must NOT ramp AGC up toward max gain.
    VoiceAgcState hissState{};
    hissState.currentGain = 2.0f;
    for (int frame = 0; frame < 15; ++frame) {
        std::array<int16_t, VOICE_FRAME_SAMPLES> hiss{};
        for (size_t i = 0; i < VOICE_FRAME_SAMPLES; ++i) {
            hiss[i] = static_cast<int16_t>((i % 2 == 0) ? 40 : -40); // ~0.0012 RMS
        }
        applyVoiceAgcAndGain(hiss.data(), hiss.size(), hissState, 1.0f, 0.22f, 10.0f, 0.006f);
    }
    EXPECT_LT(hissState.currentGain, 2.0f);
}

TEST(CoopSoundSynthTest, All35SoundIdsIncludingCoopAndLoreSoundsSynthesizeCleanly) {
    ASSERT_EQ(SOUND_COUNT, 35u);

    const std::array<SoundId, 9> coopIds = {
        SoundId::RadioClickOn,
        SoundId::RadioClickOff,
        SoundId::RadioPing,
        SoundId::MimicFakePing,
        SoundId::MimicStaticVoice,
        SoundId::DistressBeep,
        SoundId::ReviveComplete,
        SoundId::DualConsoleLock,
        SoundId::VaultOpen
    };

    std::set<std::string> allNames;
    for (size_t i = 0; i < SOUND_COUNT; ++i) {
        const auto id = static_cast<SoundId>(i);
        const char* fn = soundIdToFilename(id);
        ASSERT_NE(fn, nullptr);
        const std::string name(fn);
        EXPECT_FALSE(name.empty());
        EXPECT_TRUE(allNames.insert(name).second) << "Duplicate SoundId filename: " << name;

        const PcmBuffer pcm1 = synthesizeSound(id);
        EXPECT_EQ(pcm1.sampleRate, 44100);
        EXPECT_EQ(pcm1.channels, 1);
        EXPECT_GT(pcm1.samples.size(), 1000u);

        int peak = 0;
        for (int16_t s : pcm1.samples) {
            peak = std::max(peak, std::abs(static_cast<int>(s)));
        }
        const float rms = computeRmsNormalized(pcm1.samples.data(), pcm1.samples.size());
        EXPECT_GT(peak, 2000);
        EXPECT_LE(peak, 32767);
        EXPECT_TRUE(std::isfinite(rms));
        EXPECT_GT(rms, 0.003f);
    }

    // Specifically assert determinism and distinct waveforms across the 9 new Co-op sounds.
    std::vector<std::vector<int16_t>> coopWaves;
    for (SoundId id : coopIds) {
        const PcmBuffer a = synthesizeSound(id);
        const PcmBuffer b = synthesizeSound(id);
        EXPECT_EQ(a.samples, b.samples);
        for (const auto& prev : coopWaves) {
            EXPECT_NE(a.samples, prev);
        }
        coopWaves.push_back(a.samples);
    }
}

} // namespace
} // namespace horror

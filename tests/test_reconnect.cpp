#include <gtest/gtest.h>

#include "net/CoopPeer.hpp"
#include "net/DedicatedNetHost.hpp"
#include "net/NetProtocol.hpp"
#include "server/DedicatedServer.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <thread>
#include <vector>

namespace horror {
namespace {

constexpr float DT = 0.1f;

void nap() {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

// Running match with two resume-enabled clients. Simulated time only; dt = 0.1 s per step.
struct Match {
    DedicatedServer server;
    CoopPeer c0;
    CoopPeer c1;
    std::vector<NetReliableEvent> events1;
    std::optional<NetWorldSnapshot> snap1;

    bool start() {
        ServerConfig cfg{};
        cfg.port = 0;
        cfg.fixedSeed = 424242;
        cfg.advertiseLan = false;
        if (!server.init(cfg) || !c0.startClient("127.0.0.1", server.boundPort(), "A")) return false;
        if (!until([&] { return c0.isConnected(); })) return false;
        if (!c1.startClient("127.0.0.1", server.boundPort(), "B")) return false;
        if (!until([&] { return c1.isConnected(); })) return false;
        NetLobbyAction go{};
        go.type = NetLobbyActionType::RequestStart;
        c0.sendLobbyAction(go);
        if (!until([&] { return server.serverState() == DedicatedServer::ServerState::InMatch; })) return false;
        c0.setResumeEnabled(true);
        c1.setResumeEnabled(true);
        run(5);
        events1.clear();
        return c0.assignedPlayerId() == 0 && c1.assignedPlayerId() == 1;
    }

    void run(int steps) {
        for (int i = 0; i < steps; ++i) {
            server.step(DT);
            c0.update(DT);
            c1.update(DT);
            c0.consumeReliableEvents();
            for (auto& ev : c1.consumeReliableEvents()) events1.push_back(ev);
            NetWorldSnapshot s{};
            if (c1.takeLatestSnapshot(s)) snap1 = s;
            nap();
        }
    }

    template <typename Pred>
    bool until(Pred pred, int maxSteps = 200) {
        // pred may consume what it finds, so it is never evaluated again after succeeding.
        for (int i = 0; i < maxSteps; ++i) {
            if (pred()) return true;
            run(1);
        }
        return pred();
    }

    // Uplink dies: the server reserves the seat first, then the client notices and retries.
    bool cut(CoopPeer& c) {
        c.setSimulatedDropRate(1.0f);
        return until([&] { return c.connectionState() == PeerConnectionState::Reconnecting; });
    }

    bool restore(CoopPeer& c) {
        c.setSimulatedDropRate(0.0f);
        return until([&] { return c.isConnected(); });
    }

    int startRunsFor1() const {
        int n = 0;
        for (const auto& ev : events1) n += (ev.type == NetReliableEventType::StartRun) ? 1 : 0;
        return n;
    }
};

TEST(ReconnectTest, TimeoutThenResumeKeepsSlotAndState) {
    Match m;
    ASSERT_TRUE(m.start());
    m.server.session().setCoresCollected(2);
    const glm::vec3 pos = m.server.session().player(1).position();

    ASSERT_TRUE(m.cut(m.c1));
    EXPECT_FALSE(m.c1.isConnected());
    EXPECT_GT(m.c1.reconnectSecondsRemaining(), 50.0f);
    EXPECT_EQ(m.server.connectedPlayers(), 1);
    EXPECT_TRUE(m.server.netHost().hasReservations());

    m.snap1.reset();
    ASSERT_TRUE(m.restore(m.c1));
    ASSERT_TRUE(m.until([&] { return m.startRunsFor1() > 0 && m.snap1.has_value(); }));
    EXPECT_EQ(m.startRunsFor1(), 1);
    EXPECT_EQ(m.c1.assignedPlayerId(), 1);
    EXPECT_EQ(m.server.connectedPlayers(), 2);
    EXPECT_FALSE(m.server.netHost().hasReservations());
    EXPECT_EQ(m.snap1->seed, 424242u);
    EXPECT_EQ(m.snap1->coresCollected, 2u);
    EXPECT_NEAR(m.snap1->players[1].posX, pos.x, 0.1f);
    EXPECT_NEAR(m.snap1->players[1].posZ, pos.z, 0.1f);

    // Reliable events flow in both directions on the fresh link.
    NetReliableEvent ping{};
    ping.type = NetReliableEventType::RadioPing;
    m.events1.clear();
    ASSERT_TRUE(m.server.netHost().sendReliableEventTo(1, ping));
    ASSERT_TRUE(m.until([&] { return !m.events1.empty(); }));
    ASSERT_TRUE(m.c1.sendReliableEvent(ping));
    bool received = false;
    for (int i = 0; i < 100 && !received; ++i) {
        m.server.netHost().update(DT);
        m.c1.update(DT);
        for (const auto& [slot, ev] : m.server.netHost().consumeReliableEvents()) {
            received = received || (slot == 1 && ev.type == NetReliableEventType::RadioPing);
        }
        nap();
    }
    EXPECT_TRUE(received);
}

TEST(ReconnectTest, ResumeFromNewPortWhileSlotStillConnected) {
    Match m;
    ASSERT_TRUE(m.start());
    const uint16_t oldPort = m.c1.localPort();
    m.c1.update(0.0f);
    m.c1.update(CoopPeer::CONNECTION_TIMEOUT_SEC + 1.0f); // Client notices first.
    ASSERT_EQ(m.c1.connectionState(), PeerConnectionState::Reconnecting);
    EXPECT_EQ(m.server.connectedPlayers(), 2);
    EXPECT_NE(m.c1.localPort(), oldPort);

    ASSERT_TRUE(m.until([&] { return m.c1.isConnected() && m.startRunsFor1() == 1; }));
    EXPECT_EQ(m.c1.assignedPlayerId(), 1);
    EXPECT_EQ(m.server.connectedPlayers(), 2);
}

TEST(ReconnectTest, WorksWithPacketDrop) {
    Match m;
    ASSERT_TRUE(m.start());
    ASSERT_TRUE(m.cut(m.c1));
    m.server.netHost().setSimulatedDropRate(0.35f);
    m.c0.setSimulatedDropRate(0.2f);
    m.c1.setSimulatedDropRate(0.35f);
    ASSERT_TRUE(m.until([&] { return m.c1.isConnected() && m.startRunsFor1() > 0; }, 400));
    m.run(20);
    EXPECT_EQ(m.startRunsFor1(), 1);
    EXPECT_EQ(m.server.connectedPlayers(), 2);
}

TEST(ReconnectTest, BothDroppedPausesThenOneReturns) {
    Match m;
    ASSERT_TRUE(m.start());
    m.c0.setSimulatedDropRate(1.0f);
    m.c1.setSimulatedDropRate(1.0f);
    ASSERT_TRUE(m.until([&] { return m.server.connectedPlayers() == 0; }));
    EXPECT_EQ(m.server.serverState(), DedicatedServer::ServerState::InMatch);
    const float elapsed = m.server.session().elapsedTime();
    m.run(20);
    EXPECT_FLOAT_EQ(m.server.session().elapsedTime(), elapsed);

    ASSERT_TRUE(m.until([&] { return m.c1.connectionState() == PeerConnectionState::Reconnecting; }));
    ASSERT_TRUE(m.restore(m.c1));
    m.run(5);
    EXPECT_EQ(m.server.connectedPlayers(), 1);
    EXPECT_EQ(m.server.serverState(), DedicatedServer::ServerState::InMatch);
    EXPECT_GT(m.server.session().elapsedTime(), elapsed);
}

TEST(ReconnectTest, IntentionalLeaveIsNotReserved) {
    Match m;
    ASSERT_TRUE(m.start());
    m.c1.disconnect(true);
    ASSERT_TRUE(m.until([&] { return m.server.connectedPlayers() == 1; }));
    EXPECT_FALSE(m.server.netHost().hasReservations());
    m.c0.disconnect(true);
    ASSERT_TRUE(m.until([&] { return m.server.serverState() == DedicatedServer::ServerState::Lobby; }));
}

TEST(ReconnectTest, GraceExpiryReturnsToLobbyAndClientGivesUp) {
    Match m;
    ASSERT_TRUE(m.start());
    m.c0.disconnect(true);
    ASSERT_TRUE(m.cut(m.c1));
    m.run(450);
    EXPECT_EQ(m.server.serverState(), DedicatedServer::ServerState::InMatch);
    ASSERT_TRUE(m.until([&] { return m.server.serverState() == DedicatedServer::ServerState::Lobby; }, 100));
    EXPECT_FALSE(m.server.netHost().hasReservations());
    ASSERT_TRUE(m.until([&] { return m.c1.connectionState() == PeerConnectionState::TimedOut; }, 100));
}

TEST(ReconnectTest, ResumeAfterMatchEndedJoinsLobby) {
    Match m;
    ASSERT_TRUE(m.start());
    ASSERT_TRUE(m.cut(m.c1));
    NetReliableEvent back{};
    back.type = NetReliableEventType::ReturnToLobby;
    ASSERT_TRUE(m.c0.sendReliableEvent(back));
    ASSERT_TRUE(m.until([&] { return m.server.serverState() == DedicatedServer::ServerState::Lobby; }));

    ASSERT_TRUE(m.restore(m.c1));
    NetLobbyState lobby{};
    ASSERT_TRUE(m.until([&] { return m.c1.takeLatestLobbyState(lobby); }));
    EXPECT_FALSE(lobby.inMatch);
    EXPECT_EQ(m.server.connectedPlayers(), 2);
    EXPECT_EQ(m.startRunsFor1(), 0);
}

// Raw datagrams for the cases a well-behaved CoopPeer never produces on demand.
struct RawHost {
    DedicatedNetHost host;
    NetEndpoint dest{};

    bool start() {
        if (!host.start(0)) return false;
        dest = *parseEndpoint("127.0.0.1", host.localPort());
        return true;
    }

    void send(UdpSocket& s, const std::vector<uint8_t>& bytes) {
        s.sendTo(dest, bytes.data(), bytes.size());
        for (int i = 0; i < 5; ++i) {
            nap();
            host.update(0.01f);
        }
    }
};

TEST(ReconnectTest, DuplicateStaleAndUnknownHellos) {
    RawHost r;
    ASSERT_TRUE(r.start());
    UdpSocket oldSock, newSock, stranger;
    ASSERT_TRUE(oldSock.open(0));
    ASSERT_TRUE(newSock.open(0));
    ASSERT_TRUE(stranger.open(0));

    r.send(oldSock, serializeHello(NetHello{42u, "A"}));
    ASSERT_EQ(r.host.connectedCount(), 1);
    r.host.setLobbyMetadata(1, 7, true);

    r.send(stranger, serializeHello(NetHello{43u, "X", 1u}));
    r.send(stranger, serializeHello(NetHello{0u, "X", 1u}));
    r.send(stranger, serializeHello(NetHello{42u, "X", 0u}));
    EXPECT_EQ(r.host.connectedCount(), 1);
    EXPECT_TRUE(r.host.consumeReconnects().empty());

    r.send(newSock, serializeHello(NetHello{42u, "A", 1u}));
    EXPECT_EQ(r.host.consumeReconnects(), std::vector<int>{0});

    NetReliableEvent ev{};
    ev.seq = 1;
    ev.type = NetReliableEventType::RadioPing;
    r.send(newSock, serializeReliableEvent(ev));
    EXPECT_EQ(r.host.consumeReliableEvents().size(), 1u);

    // Duplicate Hello: no second reset, so the sequence window still knows seq 1.
    r.send(newSock, serializeHello(NetHello{42u, "A", 1u}));
    r.send(newSock, serializeReliableEvent(ev));
    EXPECT_TRUE(r.host.consumeReconnects().empty());
    EXPECT_TRUE(r.host.consumeReliableEvents().empty());

    // Late datagrams of the old endpoint are ignored.
    r.send(oldSock, serializeHello(NetHello{42u, "A", 0u}));
    NetClientInput input{};
    input.seq = 99;
    r.send(oldSock, serializeClientInput(input));
    EXPECT_FALSE(r.host.hasLatestClientInput(0));
    EXPECT_EQ(r.host.slotInfo(0).endpoint.port, newSock.localPort());
}

} // namespace
} // namespace horror

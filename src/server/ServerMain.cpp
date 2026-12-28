#include "core/Logger.hpp"
#include "net/CoopPeer.hpp"
#include "server/DedicatedServer.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

void printUsage(const char* argv0) {
    std::cout << "SECTOR NULL // Headless Dedicated Co-op Server\n"
              << "Usage: " << argv0 << " [options]\n\n"
              << "Options:\n"
              << "  --port <N>                    UDP game port (default: 7777, 0=ephemeral)\n"
              << "  --difficulty <small|medium|large>  Default maze size (default: medium)\n"
              << "  --mode <easy|normal|nightmare>     Default challenge mode (default: normal)\n"
              << "  --seed <N>                    Fixed maze seed (0 = random seed per run)\n"
              << "  --name <str>                  Server display name (default: SECTOR-NULL-SRV)\n"
              << "  --no-lan                      Disable UDP LAN discovery beacons\n"
              << "  --smoke-test                  Run loopback 2-client integration smoke test and exit\n"
              << "  -v, --verbose                 Enable verbose DEBUG logging to terminal & log file\n"
              << "  --log-file <path>             Custom log file path (default: sector_null_server.log)\n"
              << "  -h, --help                    Show this help message\n";
}

bool parseDifficultyArg(const std::string& raw, horror::Difficulty& out) {
    std::string lower = raw;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (lower == "small" || lower == "klein" || lower == "0") {
        out = horror::Difficulty::Small;
        return true;
    }
    if (lower == "medium" || lower == "mittel" || lower == "1") {
        out = horror::Difficulty::Medium;
        return true;
    }
    if (lower == "large" || lower == "gross" || lower == "2") {
        out = horror::Difficulty::Large;
        return true;
    }
    return false;
}

bool parseChallengeModeArg(const std::string& raw, horror::ChallengeMode& out) {
    std::string lower = raw;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (lower == "easy" || lower == "leicht" || lower == "0") {
        out = horror::ChallengeMode::Easy;
        return true;
    }
    if (lower == "normal" || lower == "1") {
        out = horror::ChallengeMode::Normal;
        return true;
    }
    if (lower == "nightmare" || lower == "alptraum" || lower == "2") {
        out = horror::ChallengeMode::Nightmare;
        return true;
    }
    return false;
}

bool parseUint64Arg(const std::string& raw, uint64_t& out) {
    if (raw.empty()) {
        return false;
    }
    uint64_t val = 0;
    for (char c : raw) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return false;
        }
        const uint64_t digit = static_cast<uint64_t>(c - '0');
        if (val > (UINT64_MAX - digit) / 10ULL) {
            return false;
        }
        val = val * 10ULL + digit;
    }
    out = val;
    return true;
}

int runDedicatedServerSmokeTest() {
    using namespace horror;

    ServerConfig cfg{};
    cfg.port = 0; // Ephemeral port for zero conflicts
    cfg.defaultDifficulty = Difficulty::Small; // 35x35 Co-op Mega-Maze
    cfg.defaultChallengeMode = DEFAULT_CHALLENGE_MODE;
    cfg.fixedSeed = 0; // Verify automatic random seed generation
    cfg.serverName = "SMOKE-TEST-SRV";
    cfg.advertiseLan = false;
    cfg.smokeTest = true;

    DedicatedServer server;
    if (!server.init(cfg)) {
        std::cerr << "[ServerSmokeTest] FAILED: DedicatedServer::init() failed.\n";
        return 1;
    }

    const uint16_t port = server.boundPort();
    if (port == 0) {
        std::cerr << "[ServerSmokeTest] FAILED: Expected non-zero bound ephemeral UDP port.\n";
        server.shutdown();
        return 1;
    }

    const std::string addr = "127.0.0.1:" + std::to_string(port);
    CoopPeer client0;
    CoopPeer client1;
    if (!client0.startClient(addr, port, "AGENT-ALPHA") ||
        !client1.startClient(addr, port, "AGENT-BRAVO")) {
        std::cerr << "[ServerSmokeTest] FAILED: Unable to start loopback CoopPeer clients.\n";
        server.shutdown();
        return 1;
    }

    auto pumpAll = [&](int steps) {
        for (int i = 0; i < steps; ++i) {
            server.step(DedicatedServer::FIXED_DT);
            client0.update(DedicatedServer::FIXED_DT);
            client1.update(DedicatedServer::FIXED_DT);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };

    // 1. Handshake both clients and verify symmetric slot assignment (0 & 1).
    for (int i = 0; i < 100; ++i) {
        pumpAll(1);
        if (client0.isConnected() && client1.isConnected() && server.connectedPlayers() == 2) {
            break;
        }
    }
    if (!client0.isConnected() || !client1.isConnected() || server.connectedPlayers() != 2) {
        std::cerr << "[ServerSmokeTest] FAILED: 2-client UDP handshake timed out.\n";
        client0.disconnect(false);
        client1.disconnect(false);
        server.shutdown();
        return 1;
    }
    if (client0.assignedPlayerId() == client1.assignedPlayerId() ||
        (client0.assignedPlayerId() != 0 && client0.assignedPlayerId() != 1) ||
        (client1.assignedPlayerId() != 0 && client1.assignedPlayerId() != 1)) {
        std::cerr << "[ServerSmokeTest] FAILED: Invalid assigned player IDs ("
                  << client0.assignedPlayerId() << ", " << client1.assignedPlayerId() << ").\n";
        client0.disconnect(false);
        client1.disconnect(false);
        server.shutdown();
        return 1;
    }

    // 2. Verify LobbyState exchange showing both slots occupied and challengeMode synced.
    bool lobby0Ok = false;
    bool lobby1Ok = false;
    const uint8_t expectedMode = static_cast<uint8_t>(DEFAULT_CHALLENGE_MODE);
    for (int i = 0; i < 60 && !(lobby0Ok && lobby1Ok); ++i) {
        pumpAll(1);
        NetLobbyState ls{};
        if (client0.takeLatestLobbyState(ls) && ls.slots[0].occupied && ls.slots[1].occupied &&
            !ls.inMatch && ls.challengeMode == expectedMode) {
            lobby0Ok = true;
        }
        if (client1.takeLatestLobbyState(ls) && ls.slots[0].occupied && ls.slots[1].occupied &&
            !ls.inMatch && ls.challengeMode == expectedMode) {
            lobby1Ok = true;
        }
    }
    if (!lobby0Ok || !lobby1Ok) {
        std::cerr << "[ServerSmokeTest] FAILED: LobbyState did not synchronize to both clients.\n";
        client0.disconnect(false);
        client1.disconnect(false);
        server.shutdown();
        return 1;
    }

    // 3. Both clients toggle Ready -> launches 35x35 Co-op Mega-Maze.
    NetLobbyAction readyAct{};
    readyAct.type = NetLobbyActionType::ToggleReady;
    client0.sendLobbyAction(readyAct);
    client1.sendLobbyAction(readyAct);

    bool started0 = false;
    bool started1 = false;
    uint64_t seed0 = 0;
    uint64_t seed1 = 0;
    uint8_t mode0 = 255u;
    uint8_t mode1 = 255u;
    for (int i = 0; i < 80 && !(started0 && started1); ++i) {
        pumpAll(1);
        for (const auto& ev : client0.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun) {
                started0 = true;
                seed0 = ev.param64;
                mode0 = ev.modeParam;
            }
        }
        for (const auto& ev : client1.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::StartRun) {
                started1 = true;
                seed1 = ev.param64;
                mode1 = ev.modeParam;
            }
        }
    }

    if (!started0 || !started1 || seed0 == 0ULL || seed0 != seed1 ||
        mode0 != expectedMode || mode1 != expectedMode ||
        server.serverState() != DedicatedServer::ServerState::InMatch) {
        std::cerr << "[ServerSmokeTest] FAILED: Match did not start cleanly on both clients.\n";
        client0.disconnect(false);
        client1.disconnect(false);
        server.shutdown();
        return 1;
    }

    const BunkerMap& map = server.session().map();
    if (!map.isCoop || map.width != 35 || map.height != 35) {
        std::cerr << "[ServerSmokeTest] FAILED: Expected 35x35 Co-op Mega-Maze, got "
                  << map.width << "x" << map.height << ".\n";
        client0.disconnect(false);
        client1.disconnect(false);
        server.shutdown();
        return 1;
    }

    // 4. Run 30 synced UDP ticks with inputs, RadioPing reliable broadcast, and WorldSnapshots.
    int snaps0 = 0;
    int snaps1 = 0;
    bool ping0 = false;
    bool ping1 = false;
    for (uint32_t tick = 1; tick <= 30; ++tick) {
        NetClientInput in0{};
        in0.seq = tick;
        in0.forward = (tick <= 15) ? 0.5f : 0.0f;
        in0.flags = (tick == 5) ? INPUT_RADIO_PING_PRESSED : 0u;
        client0.sendClientInput(in0);

        NetClientInput in1{};
        in1.seq = tick;
        in1.forward = (tick <= 15) ? 0.4f : 0.0f;
        in1.flags = (tick == 10) ? INPUT_GLOWSTICK_PRESSED : 0u;
        client1.sendClientInput(in1);

        pumpAll(1);

        NetWorldSnapshot snap{};
        if (client0.takeLatestSnapshot(snap)) {
            ++snaps0;
        }
        if (client1.takeLatestSnapshot(snap)) {
            ++snaps1;
        }
        for (const auto& ev : client0.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::RadioPing) {
                ping0 = true;
            }
        }
        for (const auto& ev : client1.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::RadioPing) {
                ping1 = true;
            }
        }
    }

    // Brief settle window for any in-flight reliable events.
    for (int i = 0; i < 15 && !(ping0 && ping1); ++i) {
        pumpAll(1);
        for (const auto& ev : client0.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::RadioPing) {
                ping0 = true;
            }
        }
        for (const auto& ev : client1.consumeReliableEvents()) {
            if (ev.type == NetReliableEventType::RadioPing) {
                ping1 = true;
            }
        }
    }

    if (snaps0 == 0 || snaps1 == 0 || !ping0 || !ping1) {
        std::cerr << "[ServerSmokeTest] FAILED: Synced gameplay tick check failed (snaps0="
                  << snaps0 << ", snaps1=" << snaps1
                  << ", ping0=" << ping0 << ", ping1=" << ping1 << ").\n";
        client0.disconnect(false);
        client1.disconnect(false);
        server.shutdown();
        return 1;
    }

    // 5. Voice relay check: Client0 -> DedicatedServer -> Client1 (and verify no self-echo!).
    (void)client0.consumeVoicePackets();
    (void)client1.consumeVoicePackets();

    const std::vector<uint8_t> payload = {0x48u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu};
    NetVoicePacket txVoice{};
    txVoice.seq = 77u;
    txVoice.senderId = 99u; // Server must authoritatively rewrite to client0's slot ID.
    txVoice.flags = VFLAG_WALKIE_TALKIE;
    txVoice.rmsLevel = 0.45f;
    txVoice.opusData = payload;
    client0.sendVoicePacket(txVoice);

    bool voiceRelayed = false;
    bool selfEcho = false;
    for (int i = 0; i < 40 && !voiceRelayed; ++i) {
        pumpAll(1);
        if (!client0.consumeVoicePackets().empty()) {
            selfEcho = true;
        }
        for (const auto& vp : client1.consumeVoicePackets()) {
            if (vp.seq == 77u &&
                vp.senderId == static_cast<uint8_t>(client0.assignedPlayerId()) &&
                vp.flags == VFLAG_WALKIE_TALKIE &&
                vp.opusData == payload) {
                voiceRelayed = true;
            }
        }
    }
    if (!voiceRelayed || selfEcho) {
        std::cerr << "[ServerSmokeTest] FAILED: Voice relay check failed (relayed="
                  << voiceRelayed << ", selfEcho=" << selfEcho << ").\n";
        client0.disconnect(false);
        client1.disconnect(false);
        server.shutdown();
        return 1;
    }

    // 6. Clean client disconnect -> Server automatically returns to Lobby.
    client0.disconnect(true);
    client1.disconnect(true);
    for (int i = 0; i < 40 && server.connectedPlayers() > 0; ++i) {
        server.step(DedicatedServer::FIXED_DT);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (server.connectedPlayers() != 0 ||
        server.serverState() != DedicatedServer::ServerState::Lobby) {
        std::cerr << "[ServerSmokeTest] FAILED: Server did not reset cleanly to Lobby after disconnects.\n";
        server.shutdown();
        return 1;
    }

    const uint32_t totalSnapTicks = server.snapshotTick();
    server.shutdown();

    std::cout << "[ServerSmokeTest] PASSED: port=" << port
              << ", map=35x35, seed=" << seed0
              << ", ticks=30, snapshots=(c0:" << snaps0 << ", c1:" << snaps1
              << ", srv:" << totalSnapTicks << "), radioPing=OK, voiceRelay=OK, lobbyReset=OK.\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    horror::ServerConfig config{};
    bool verboseLog = false;
    std::string logFilePath;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        }
        if (arg == "-v" || arg == "--verbose") {
            verboseLog = true;
            continue;
        }
        if (arg == "--log-file" && i + 1 < argc) {
            logFilePath = argv[++i];
            continue;
        }
        if (arg == "--no-lan") {
            config.advertiseLan = false;
            continue;
        }
        if (arg == "--smoke-test") {
            config.smokeTest = true;
            continue;
        }
        if (arg == "--port" && i + 1 < argc) {
            uint64_t parsed = 0;
            if (!parseUint64Arg(argv[++i], parsed) || parsed > 65535ULL) {
                std::cerr << "[Server] Invalid --port value.\n";
                return 1;
            }
            config.port = static_cast<uint16_t>(parsed);
            continue;
        }
        if (arg == "--difficulty" && i + 1 < argc) {
            if (!parseDifficultyArg(argv[++i], config.defaultDifficulty)) {
                std::cerr << "[Server] Invalid --difficulty (expected small|medium|large).\n";
                return 1;
            }
            continue;
        }
        if (arg == "--mode" && i + 1 < argc) {
            if (!parseChallengeModeArg(argv[++i], config.defaultChallengeMode)) {
                std::cerr << "[Server] Invalid --mode (expected easy|normal|nightmare).\n";
                return 1;
            }
            continue;
        }
        if (arg == "--seed" && i + 1 < argc) {
            if (!parseUint64Arg(argv[++i], config.fixedSeed)) {
                std::cerr << "[Server] Invalid --seed value (expected unsigned integer).\n";
                return 1;
            }
            continue;
        }
        if (arg == "--name" && i + 1 < argc) {
            config.serverName = argv[++i];
            continue;
        }

        std::cerr << "[Server] Unknown or incomplete argument: " << arg << '\n';
        printUsage(argv[0]);
        return 1;
    }

    horror::Logger::init("server", verboseLog, logFilePath);
    horror::Logger::installCrashHandlers();
    horror::Logger::setBreadcrumb("server::startup");

    int exitCode = 0;
    try {
        if (config.smokeTest) {
            exitCode = runDedicatedServerSmokeTest();
        } else {
            horror::DedicatedServer server;
            if (!server.init(config)) {
                LOG_ERROR("SERVER", "DedicatedServer::init fehlgeschlagen.");
                horror::Logger::shutdown();
                return 1;
            }
            exitCode = server.run();
        }
    } catch (const std::exception& ex) {
        LOG_FATAL("SERVER", "Unbehandelte Exception: " << ex.what());
        horror::Logger::shutdown();
        return 1;
    } catch (...) {
        LOG_FATAL("SERVER", "Unbehandelte unbekannte Exception.");
        horror::Logger::shutdown();
        return 1;
    }

    LOG_INFO("SERVER", "Server beendet (exitCode=" << exitCode << ").");
    horror::Logger::shutdown();
    return exitCode;
}

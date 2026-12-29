#include "app/Application.hpp"
#include "core/Logger.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

namespace {

bool parseDifficultyArg(const std::string& raw, horror::Difficulty& outDiff) {
    std::string lower = raw;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });

    if (lower == "small" || lower == "klein") {
        outDiff = horror::Difficulty::Small;
        return true;
    }
    if (lower == "medium" || lower == "mittel") {
        outDiff = horror::Difficulty::Medium;
        return true;
    }
    if (lower == "large" || lower == "gross") {
        outDiff = horror::Difficulty::Large;
        return true;
    }
    return false;
}

bool parseChallengeModeArg(const std::string& raw, horror::ChallengeMode& outMode) {
    std::string lower = raw;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });

    if (lower == "easy" || lower == "leicht" || lower == "0") {
        outMode = horror::ChallengeMode::Easy;
        return true;
    }
    if (lower == "normal" || lower == "1") {
        outMode = horror::ChallengeMode::Normal;
        return true;
    }
    if (lower == "nightmare" || lower == "alptraum" || lower == "2") {
        outMode = horror::ChallengeMode::Nightmare;
        return true;
    }
    return false;
}

bool parseU64Arg(const std::string& raw, uint64_t& outVal) {
    if (raw.empty()) {
        return false;
    }
    for (char ch : raw) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    char* endPtr = nullptr;
    const unsigned long long val = std::strtoull(raw.c_str(), &endPtr, 10);
    if (endPtr == nullptr || *endPtr != '\0') {
        return false;
    }
    outVal = static_cast<uint64_t>(val);
    return true;
}

void printUsage(const char* progName) {
    std::cout
        << "SECTOR NULL // Survival-Horror (C++20 / OpenGL 3.3 Core / SDL3 / Dedicated-Server Co-op)\n"
        << "Usage: " << progName << " [options]\n"
        << "Options:\n"
        << "  --seed <uint64>                    Preset maze seed\n"
        << "  --difficulty <small|medium|large>  Preset map size\n"
        << "  --mode <easy|normal|nightmare>     Challenge mode (default: normal)\n"
        << "  --join <ip[:port]>                 Connect directly to a dedicated co-op server\n"
        << "  --smoke-test                       Run singleplayer render/simulation smoke test\n"
        << "  --coop-smoke-test                  Run dedicated-server co-op UDP loopback & render smoke test\n"
        << "  --capture-dir <path>               Save BMP screenshots during smoke test\n"
        << "  --verbose, -v                      Enable verbose debug logging to terminal & log file\n"
        << "  --log-file <path>                  Custom log file path (default: sector_null_client.log)\n"
        << "  --help, -h                         Show this help message\n\n"
        << "Note: The dedicated co-op server runs as a separate executable:\n"
        << "  ./sector-null-server --port 7777   (or ./build/ki_horror_server --port 7777)\n";
}

} // namespace

int main(int argc, char* argv[]) {
    horror::ApplicationConfig config{};
    bool verboseLog = false;
    std::string logFilePath;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];

        if (arg == "--help" || arg == "-h") {
            printUsage(argv[0]);
            return 0;
        }
        if (arg == "--verbose" || arg == "-v") {
            verboseLog = true;
            continue;
        }
        if (arg == "--log-file") {
            if (i + 1 >= argc) {
                std::cerr << "[CLI] Missing path for --log-file.\n";
                return 1;
            }
            logFilePath = argv[++i];
            continue;
        }
        if (arg == "--smoke-test") {
            config.smokeTest = true;
            continue;
        }
        if (arg == "--coop-smoke-test") {
            config.coopSmokeTest = true;
            continue;
        }
        if (arg == "--join") {
            if (i + 1 >= argc || argv[i + 1][0] == '-') {
                std::cerr << "[CLI] Missing address for --join (e.g. 127.0.0.1:7777).\n";
                return 1;
            }
            config.autoJoin = true;
            config.joinAddress = argv[i + 1];
            ++i;
            continue;
        }
        if (arg == "--seed") {
            if (i + 1 >= argc || !parseU64Arg(argv[i + 1], config.initialSeed)) {
                std::cerr << "[CLI] Invalid value for --seed.\n";
                return 1;
            }
            config.hasCustomSeed = true;
            ++i;
            continue;
        }
        if (arg == "--difficulty") {
            if (i + 1 >= argc || !parseDifficultyArg(argv[i + 1], config.initialDifficulty)) {
                std::cerr << "[CLI] Invalid value for --difficulty (expected: small|medium|large).\n";
                return 1;
            }
            config.hasCustomDifficulty = true;
            ++i;
            continue;
        }
        if (arg == "--mode") {
            if (i + 1 >= argc || !parseChallengeModeArg(argv[i + 1], config.initialChallengeMode)) {
                std::cerr << "[CLI] Invalid value for --mode (expected: easy|normal|nightmare).\n";
                return 1;
            }
            config.hasCustomChallengeMode = true;
            ++i;
            continue;
        }
        if (arg == "--capture-dir") {
            if (i + 1 >= argc) {
                std::cerr << "[CLI] Missing path for --capture-dir.\n";
                return 1;
            }
            config.captureDir = argv[i + 1];
            ++i;
            continue;
        }

        std::cerr << "[CLI] Unknown option: " << arg << '\n';
        printUsage(argv[0]);
        return 1;
    }

    horror::Logger::init("client", verboseLog, logFilePath);
    horror::Logger::installCrashHandlers();
    horror::Logger::setBreadcrumb("main::startup");

    int exitCode = 0;
    try {
        horror::Application app;
        if (!app.init(config)) {
            LOG_ERROR("APP", "Application::init failed - exiting with code 1.");
            horror::Logger::shutdown();
            return 1;
        }

        if (config.coopSmokeTest) {
            exitCode = app.runCoopSmokeTest(config);
        } else if (config.smokeTest) {
            exitCode = app.runSmokeTest(config);
        } else {
            exitCode = app.run();
        }
        app.shutdown();
    } catch (const std::exception& ex) {
        LOG_FATAL("MAIN", "Unhandled exception: " << ex.what());
        horror::Logger::shutdown();
        return 1;
    } catch (...) {
        LOG_FATAL("MAIN", "Unhandled unknown exception.");
        horror::Logger::shutdown();
        return 1;
    }

    LOG_INFO("MAIN", "Exited cleanly (exitCode=" << exitCode << ").");
    horror::Logger::shutdown();
    return exitCode;
}

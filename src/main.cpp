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
        << "Verwendung: " << progName << " [Optionen]\n"
        << "Optionen:\n"
        << "  --seed <uint64>                    Voreingestellter Labyrinth-Seed\n"
        << "  --difficulty <small|medium|large>  Voreingestellte Kartengröße\n"
        << "  --mode <easy|normal|nightmare>     Schwierigkeitsmodus (Standard: normal)\n"
        << "  --join <ip[:port]>                 Verbindet direkt mit einem Dedicated Co-op-Server\n"
        << "  --smoke-test                       Startet Singleplayer Render-/Simulations-Smoke-Test\n"
        << "  --coop-smoke-test                  Startet Dedicated-Server Co-op UDP-Loopback & Render-Smoke-Test\n"
        << "  --capture-dir <pfad>               Speichert BMP-Screenshots im Smoke-Test\n"
        << "  --verbose, -v                      Ausführliche Debug-Meldungen im Terminal & Log\n"
        << "  --log-file <pfad>                  Eigener Pfad für die Log-Datei (Standard: sector_null_client.log)\n"
        << "  --help, -h                         Diese Hilfe anzeigen\n\n"
        << "Hinweis: Der Dedicated Co-op-Server läuft als eigenes Programm:\n"
        << "  ./sector-null-server --port 7777   (bzw. ./build/ki_horror_server --port 7777)\n";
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
                std::cerr << "[CLI] Fehlender Pfad für --log-file.\n";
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
                std::cerr << "[CLI] Fehlende Adresse für --join (z. B. 127.0.0.1:7777).\n";
                return 1;
            }
            config.autoJoin = true;
            config.joinAddress = argv[i + 1];
            ++i;
            continue;
        }
        if (arg == "--seed") {
            if (i + 1 >= argc || !parseU64Arg(argv[i + 1], config.initialSeed)) {
                std::cerr << "[CLI] Ungültiger Wert für --seed.\n";
                return 1;
            }
            config.hasCustomSeed = true;
            ++i;
            continue;
        }
        if (arg == "--difficulty") {
            if (i + 1 >= argc || !parseDifficultyArg(argv[i + 1], config.initialDifficulty)) {
                std::cerr << "[CLI] Ungültiger Wert für --difficulty (erwartet: small|medium|large).\n";
                return 1;
            }
            config.hasCustomDifficulty = true;
            ++i;
            continue;
        }
        if (arg == "--mode") {
            if (i + 1 >= argc || !parseChallengeModeArg(argv[i + 1], config.initialChallengeMode)) {
                std::cerr << "[CLI] Ungültiger Wert für --mode (erwartet: easy|normal|nightmare).\n";
                return 1;
            }
            config.hasCustomChallengeMode = true;
            ++i;
            continue;
        }
        if (arg == "--capture-dir") {
            if (i + 1 >= argc) {
                std::cerr << "[CLI] Fehlender Pfad für --capture-dir.\n";
                return 1;
            }
            config.captureDir = argv[i + 1];
            ++i;
            continue;
        }

        std::cerr << "[CLI] Unbekannte Option: " << arg << '\n';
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
            LOG_ERROR("APP", "Application::init fehlgeschlagen – beende mit Code 1.");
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
        LOG_FATAL("MAIN", "Unbehandelte Exception: " << ex.what());
        horror::Logger::shutdown();
        return 1;
    } catch (...) {
        LOG_FATAL("MAIN", "Unbehandelte unbekannte Exception.");
        horror::Logger::shutdown();
        return 1;
    }

    LOG_INFO("MAIN", "Sauber beendet (exitCode=" << exitCode << ").");
    horror::Logger::shutdown();
    return exitCode;
}

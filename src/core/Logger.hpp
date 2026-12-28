#pragma once

#include <cstdint>
#include <sstream>
#include <string>

namespace horror {

enum class LogLevel : uint8_t {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3,
    Fatal = 4
};

class Logger {
public:
    // Initializes timestamped terminal (stderr) + rolling log file output.
    // If customLogPath is empty, writes to ./sector_null_<appTag>.log (falling back to /tmp).
    // Automatically enables verbose DEBUG logging if verbose==true or env SECTOR_NULL_DEBUG=1.
    static void init(const std::string& appTag,
                     bool verbose = false,
                     const std::string& customLogPath = "");

    static void shutdown() noexcept;

    // Installs POSIX signal crash handlers (SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL),
    // ignores SIGPIPE, and installs std::set_terminate for uncaught C++ exceptions.
    static void installCrashHandlers() noexcept;

    static void setVerbose(bool verbose) noexcept;
    static bool isVerbose() noexcept;
    static const std::string& logFilePath() noexcept;

    // Async-signal-safe breadcrumb tracking the last active subsystem/phase before a crash.
    static void setBreadcrumb(const char* phase) noexcept;
    static const char* currentBreadcrumb() noexcept;

    static void log(LogLevel level, const char* category, const std::string& message);
};

struct ScopedBreadcrumb {
    const char* prev = nullptr;
    explicit ScopedBreadcrumb(const char* phase) noexcept
        : prev(Logger::currentBreadcrumb()) {
        Logger::setBreadcrumb(phase);
    }
    ~ScopedBreadcrumb() {
        Logger::setBreadcrumb(prev != nullptr ? prev : "unknown");
    }
    ScopedBreadcrumb(const ScopedBreadcrumb&) = delete;
    ScopedBreadcrumb& operator=(const ScopedBreadcrumb&) = delete;
};

} // namespace horror

#define HORROR_LOG_STREAM(LVL, CAT, EXPR)                                    \
    do {                                                                     \
        if ((LVL) != ::horror::LogLevel::Debug || ::horror::Logger::isVerbose()) { \
            std::ostringstream horrorLogOss_;                                \
            horrorLogOss_ << EXPR;                                           \
            ::horror::Logger::log((LVL), (CAT), horrorLogOss_.str());        \
        }                                                                    \
    } while (false)

#define LOG_DEBUG(CAT, EXPR) HORROR_LOG_STREAM(::horror::LogLevel::Debug, CAT, EXPR)
#define LOG_INFO(CAT, EXPR)  HORROR_LOG_STREAM(::horror::LogLevel::Info,  CAT, EXPR)
#define LOG_WARN(CAT, EXPR)  HORROR_LOG_STREAM(::horror::LogLevel::Warn,  CAT, EXPR)
#define LOG_ERROR(CAT, EXPR) HORROR_LOG_STREAM(::horror::LogLevel::Error, CAT, EXPR)
#define LOG_FATAL(CAT, EXPR) HORROR_LOG_STREAM(::horror::LogLevel::Fatal, CAT, EXPR)

#include "core/Logger.hpp"

#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace horror {
namespace {

std::mutex g_logMutex;
std::atomic<bool> g_verbose{false};
std::atomic<int> g_logFd{-1};
std::string g_logPath;
char g_logPathCstr[512] = "stderr";
char g_breadcrumbBuf[192] = "startup";
std::atomic<const char*> g_breadcrumbPtr{g_breadcrumbBuf};
std::atomic<bool> g_crashHandlerActive{false};
std::chrono::steady_clock::time_point g_startTime = std::chrono::steady_clock::now();

void writeAllFd(int fd, const char* data, std::size_t len) noexcept {
    if (fd < 0 || data == nullptr || len == 0) {
        return;
    }
    std::size_t off = 0;
    while (off < len) {
        const ssize_t n = ::write(fd, data + off, len - off);
        if (n <= 0) {
            break;
        }
        off += static_cast<std::size_t>(n);
    }
}

void writeCstrBoth(const char* s) noexcept {
    if (s == nullptr) {
        return;
    }
    const std::size_t len = std::strlen(s);
    writeAllFd(STDERR_FILENO, s, len);
    const int fd = g_logFd.load(std::memory_order_relaxed);
    if (fd >= 0) {
        writeAllFd(fd, s, len);
    }
}

void writeHexBoth(uintptr_t val) noexcept {
    char buf[2 + sizeof(uintptr_t) * 2 + 1];
    buf[0] = '0';
    buf[1] = 'x';
    constexpr char kHex[] = "0123456789abcdef";
    const int digits = static_cast<int>(sizeof(uintptr_t) * 2);
    for (int i = digits - 1; i >= 0; --i) {
        buf[2 + i] = kHex[val & 0xFu];
        val >>= 4u;
    }
    buf[2 + digits] = '\0';
    writeCstrBoth(buf);
}

void writeIntBoth(int val) noexcept {
    char buf[32];
    int idx = 0;
    unsigned int u = 0;
    if (val < 0) {
        buf[idx++] = '-';
        u = static_cast<unsigned int>(-(val + 1)) + 1u;
    } else {
        u = static_cast<unsigned int>(val);
    }
    char rev[16];
    int rlen = 0;
    do {
        rev[rlen++] = static_cast<char>('0' + (u % 10u));
        u /= 10u;
    } while (u > 0u && rlen < 16);
    for (int i = rlen - 1; i >= 0; --i) {
        buf[idx++] = rev[i];
    }
    buf[idx] = '\0';
    writeCstrBoth(buf);
}

const char* signalName(int sig) noexcept {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV (Segmentation Fault / Speicherzugriffsfehler)";
        case SIGABRT: return "SIGABRT (Abort / Programmabbruch)";
        case SIGBUS:  return "SIGBUS (Bus Error)";
        case SIGFPE:  return "SIGFPE (Floating-Point / Division-by-Zero Exception)";
        case SIGILL:  return "SIGILL (Illegal Instruction)";
        default:      return "UNKNOWN_SIGNAL";
    }
}

void dumpBacktraceBoth() noexcept {
    void* frames[64];
    const int count = ::backtrace(frames, 64);
    writeCstrBoth("Stacktrace (");
    writeIntBoth(count);
    writeCstrBoth(" frames):\n");
    if (count > 0) {
        ::backtrace_symbols_fd(frames, count, STDERR_FILENO);
        const int fd = g_logFd.load(std::memory_order_relaxed);
        if (fd >= 0) {
            ::backtrace_symbols_fd(frames, count, fd);
        }
    }
}

void crashSignalHandler(int sig, siginfo_t* info, void* /*ucontext*/) noexcept {
    if (g_crashHandlerActive.exchange(true, std::memory_order_acq_rel)) {
        _exit(128 + sig);
    }

    writeCstrBoth("\n================================================================\n");
    writeCstrBoth("[FATAL][CRASH] UNERWARTETER ABSTURZ ERKANNT!\n");
    writeCstrBoth("Signal:     ");
    writeCstrBoth(signalName(sig));
    writeCstrBoth(" [");
    writeIntBoth(sig);
    writeCstrBoth("]\n");

    if (info != nullptr) {
        writeCstrBoth("Fault-Addr: ");
        writeHexBoth(reinterpret_cast<uintptr_t>(info->si_addr));
        writeCstrBoth(" (si_code=");
        writeIntBoth(info->si_code);
        writeCstrBoth(")\n");
    }

    writeCstrBoth("Letzte Phase: ");
    const char* bc = g_breadcrumbPtr.load(std::memory_order_acquire);
    writeCstrBoth(bc != nullptr ? bc : "unknown");
    writeCstrBoth("\n");

    dumpBacktraceBoth();

    writeCstrBoth("Crash-Log gespeichert in: ");
    writeCstrBoth(g_logPathCstr);
    writeCstrBoth("\nBitte diese Ausgabe oder die Log-Datei zum Debuggen teilen!\n");
    writeCstrBoth("================================================================\n");

    const int fd = g_logFd.load(std::memory_order_relaxed);
    if (fd >= 0) {
        (void)::fsync(fd);
    }

    ::signal(sig, SIG_DFL);
    sigset_t unblockSet;
    sigemptyset(&unblockSet);
    sigaddset(&unblockSet, sig);
    ::sigprocmask(SIG_UNBLOCK, &unblockSet, nullptr);
    ::raise(sig);
    _exit(128 + sig);
}

void terminateHandler() noexcept {
    if (g_crashHandlerActive.exchange(true, std::memory_order_acq_rel)) {
        _exit(134);
    }

    writeCstrBoth("\n================================================================\n");
    writeCstrBoth("[FATAL][EXCEPTION] UNBEHANDELTE C++ EXCEPTION (std::terminate)!\n");

    try {
        const std::exception_ptr ex = std::current_exception();
        if (ex) {
            std::rethrow_exception(ex);
        }
    } catch (const std::exception& e) {
        writeCstrBoth("what(): ");
        writeCstrBoth(e.what() != nullptr ? e.what() : "(null)");
        writeCstrBoth("\n");
    } catch (...) {
        writeCstrBoth("what(): (unbekannter Exception-Typ)\n");
    }

    writeCstrBoth("Letzte Phase: ");
    const char* bc = g_breadcrumbPtr.load(std::memory_order_acquire);
    writeCstrBoth(bc != nullptr ? bc : "unknown");
    writeCstrBoth("\n");

    dumpBacktraceBoth();

    writeCstrBoth("Crash-Log gespeichert in: ");
    writeCstrBoth(g_logPathCstr);
    writeCstrBoth("\n================================================================\n");

    const int fd = g_logFd.load(std::memory_order_relaxed);
    if (fd >= 0) {
        (void)::fsync(fd);
    }
    _exit(134);
}

const char* levelLabel(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
        case LogLevel::Fatal: return "FATAL";
    }
    return "INFO ";
}

std::string formatElapsedPrefix() {
    const auto now = std::chrono::steady_clock::now();
    const auto msTotal = std::chrono::duration_cast<std::chrono::milliseconds>(now - g_startTime).count();
    const long long clamped = (msTotal < 0) ? 0 : msTotal;
    const long long ms = clamped % 1000;
    const long long totalSec = clamped / 1000;
    const long long sec = totalSec % 60;
    const long long min = (totalSec / 60) % 60;
    const long long hrs = totalSec / 3600;

    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld.%03lld", hrs, min, sec, ms);
    return std::string(buf);
}

} // namespace

void Logger::init(const std::string& appTag, bool verbose, const std::string& customLogPath) {
    std::lock_guard<std::mutex> lock(g_logMutex);

    g_startTime = std::chrono::steady_clock::now();
    g_crashHandlerActive.store(false, std::memory_order_release);

    const char* envDebug = std::getenv("SECTOR_NULL_DEBUG");
    const bool envVerbose = (envDebug != nullptr && envDebug[0] != '\0' && envDebug[0] != '0');
    g_verbose.store(verbose || envVerbose, std::memory_order_release);

    const int oldFd = g_logFd.exchange(-1, std::memory_order_acq_rel);
    if (oldFd >= 0) {
        ::close(oldFd);
    }

    const std::string safeTag = appTag.empty() ? "app" : appTag;
    std::string chosenPath = customLogPath;
    int newFd = -1;

    if (!chosenPath.empty()) {
        newFd = ::open(chosenPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    } else {
        chosenPath = "sector_null_" + safeTag + ".log";
        newFd = ::open(chosenPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (newFd < 0) {
            chosenPath = "/tmp/sector_null_" + safeTag + ".log";
            newFd = ::open(chosenPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        }
    }

    if (newFd >= 0) {
        g_logFd.store(newFd, std::memory_order_release);
        g_logPath = chosenPath;
        std::snprintf(g_logPathCstr, sizeof(g_logPathCstr), "%s", chosenPath.c_str());
    } else {
        g_logPath.clear();
        std::snprintf(g_logPathCstr, sizeof(g_logPathCstr), "(konnte nicht geoeffnet werden - nur stderr)");
    }

    std::time_t wall = std::time(nullptr);
    std::tm tmBuf{};
    localtime_r(&wall, &tmBuf);
    char wallStr[64];
    std::strftime(wallStr, sizeof(wallStr), "%Y-%m-%d %H:%M:%S", &tmBuf);

    std::ostringstream hdr;
    hdr << "================================================================\n"
        << "SECTOR NULL (" << safeTag << ") gestartet: " << wallStr
        << " | PID=" << ::getpid()
        << " | Verbose=" << (g_verbose.load(std::memory_order_relaxed) ? "AN" : "AUS") << "\n"
        << "Log-Datei: " << g_logPathCstr << "\n";
    const char* disp = std::getenv("DISPLAY");
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    const char* xdg = std::getenv("XDG_SESSION_TYPE");
    const char* sdlDrv = std::getenv("SDL_VIDEODRIVER");
    hdr << "Env: XDG_SESSION_TYPE=" << (xdg ? xdg : "(unset)")
        << " WAYLAND_DISPLAY=" << (wayland ? wayland : "(unset)")
        << " DISPLAY=" << (disp ? disp : "(unset)")
        << " SDL_VIDEODRIVER=" << (sdlDrv ? sdlDrv : "(auto)") << "\n"
        << "================================================================\n";

    const std::string hdrStr = hdr.str();
    writeAllFd(STDERR_FILENO, hdrStr.data(), hdrStr.size());
    if (newFd >= 0) {
        writeAllFd(newFd, hdrStr.data(), hdrStr.size());
    }
}

void Logger::shutdown() noexcept {
    std::lock_guard<std::mutex> lock(g_logMutex);
    const int fd = g_logFd.exchange(-1, std::memory_order_acq_rel);
    if (fd >= 0) {
        (void)::fsync(fd);
        ::close(fd);
    }
}

void Logger::installCrashHandlers() noexcept {
    // Ignore SIGPIPE so broken audio/socket/stdout pipes never silently terminate the game.
    ::signal(SIGPIPE, SIG_IGN);

    struct sigaction sa{};
    sa.sa_sigaction = crashSignalHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND;

    ::sigaction(SIGSEGV, &sa, nullptr);
    ::sigaction(SIGABRT, &sa, nullptr);
    ::sigaction(SIGBUS,  &sa, nullptr);
    ::sigaction(SIGFPE,  &sa, nullptr);
    ::sigaction(SIGILL,  &sa, nullptr);

    std::set_terminate(terminateHandler);
}

void Logger::setVerbose(bool verbose) noexcept {
    g_verbose.store(verbose, std::memory_order_release);
}

bool Logger::isVerbose() noexcept {
    return g_verbose.load(std::memory_order_relaxed);
}

const std::string& Logger::logFilePath() noexcept {
    return g_logPath;
}

void Logger::setBreadcrumb(const char* phase) noexcept {
    if (phase == nullptr) {
        return;
    }
    // Copy into fixed buffer (safe for dynamic strings) and publish pointer atomically.
    std::size_t i = 0;
    for (; i + 1 < sizeof(g_breadcrumbBuf) && phase[i] != '\0'; ++i) {
        g_breadcrumbBuf[i] = phase[i];
    }
    g_breadcrumbBuf[i] = '\0';
    g_breadcrumbPtr.store(g_breadcrumbBuf, std::memory_order_release);
}

const char* Logger::currentBreadcrumb() noexcept {
    return g_breadcrumbPtr.load(std::memory_order_acquire);
}

void Logger::log(LogLevel level, const char* category, const std::string& message) {
    if (level == LogLevel::Debug && !g_verbose.load(std::memory_order_relaxed)) {
        return;
    }

    const std::string line = "[" + formatElapsedPrefix() + "][" + levelLabel(level) + "][" +
                             (category != nullptr ? category : "GEN") + "] " + message + "\n";

    std::lock_guard<std::mutex> lock(g_logMutex);
    writeAllFd(STDERR_FILENO, line.data(), line.size());
    const int fd = g_logFd.load(std::memory_order_relaxed);
    if (fd >= 0) {
        writeAllFd(fd, line.data(), line.size());
    }
}

} // namespace horror

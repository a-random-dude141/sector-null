#include <gtest/gtest.h>

#include "core/Logger.hpp"

#include <csignal>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace horror {
namespace {

std::string readFileText(const std::string& path) {
    std::ifstream ifs(path);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

TEST(LoggerTest, WritesTimestampedEntriesAndRespectsVerboseFilter) {
    const std::string logPath =
        "/tmp/ki_horror_logger_unit_" + std::to_string(::getpid()) + ".log";
    std::error_code ec;
    std::filesystem::remove(logPath, ec);

    Logger::init("test", false, logPath);
    ASSERT_EQ(Logger::logFilePath(), logPath);
    EXPECT_FALSE(Logger::isVerbose());

    LOG_DEBUG("NET", "hidden_debug_line");
    LOG_INFO("APP", "visible_info_line");
    LOG_WARN("AUDIO", "visible_warn_line");

    Logger::setVerbose(true);
    EXPECT_TRUE(Logger::isVerbose());
    LOG_DEBUG("NET", "shown_debug_line");

    Logger::setBreadcrumb("unit_test_phase");
    EXPECT_STREQ(Logger::currentBreadcrumb(), "unit_test_phase");
    Logger::shutdown();

    const std::string content = readFileText(logPath);
    EXPECT_EQ(content.find("hidden_debug_line"), std::string::npos);
    EXPECT_NE(content.find("visible_info_line"), std::string::npos);
    EXPECT_NE(content.find("visible_warn_line"), std::string::npos);
    EXPECT_NE(content.find("shown_debug_line"), std::string::npos);

    std::filesystem::remove(logPath, ec);
}

TEST(LoggerTest, CrashSignalHandlerLogsSignalBreadcrumbAndBacktrace) {
    const std::string crashLogPath =
        "/tmp/ki_horror_crash_test_" + std::to_string(::getpid()) + ".log";
    std::error_code ec;
    std::filesystem::remove(crashLogPath, ec);

    const pid_t pid = ::fork();
    ASSERT_GE(pid, 0);

    if (pid == 0) {
        // Redirect child stderr to /dev/null so test output stays clean.
        FILE* devNull = std::freopen("/dev/null", "w", stderr);
        (void)devNull;
        Logger::init("crash_child", false, crashLogPath);
        Logger::installCrashHandlers();
        Logger::setBreadcrumb("synthetic_crash_phase_42");
        ::raise(SIGSEGV);
        _exit(0);
    }

    int status = 0;
    ASSERT_EQ(::waitpid(pid, &status, 0), pid);
    EXPECT_TRUE(WIFSIGNALED(status));
    EXPECT_EQ(WTERMSIG(status), SIGSEGV);

    const std::string crashText = readFileText(crashLogPath);
    EXPECT_NE(crashText.find("SIGSEGV"), std::string::npos);
    EXPECT_NE(crashText.find("synthetic_crash_phase_42"), std::string::npos);
    EXPECT_NE(crashText.find("Stacktrace"), std::string::npos);

    std::filesystem::remove(crashLogPath, ec);
}

} // namespace
} // namespace horror

#include "param/rate_limiter.h"
#include "param/stage_logger.h"
#include "xerror_limiter.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

int g_failures = 0;

void checkTrue(const char *name, bool cond) {
    if (!cond) {
        std::cerr << "[FAIL] " << name << std::endl;
        ++g_failures;
    }
}

void checkEqSize(const char *name, std::size_t actual, std::size_t expected) {
    if (actual != expected) {
        std::cerr << "[FAIL] " << name << ": expected " << expected
                  << ", got " << actual << std::endl;
        ++g_failures;
    }
}

bool fileExists(const std::string &path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

std::vector<std::string> listDirFiles(const std::string &dir) {
    std::vector<std::string> names;
    DIR *dp = opendir(dir.c_str());
    if (!dp) {
        return names;
    }
    struct dirent *ent = nullptr;
    while ((ent = readdir(dp)) != nullptr) {
        if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        names.push_back(std::string(ent->d_name));
    }
    closedir(dp);
    return names;
}

std::string baseName(const std::string &path) {
    const std::size_t pos = path.find_last_of('/');
    if (pos == std::string::npos) {
        return path;
    }
    return path.substr(pos + 1);
}

// Strict check for "<YYYYMMDD_HHMMSS>-<component>.log"
bool hasSessionFilenameFormat(const std::string &path, const std::string &component) {
    const std::string name = baseName(path);
    const std::string suffix = "-" + component + ".log";
    if (name.size() != 15 + suffix.size()) {
        return false;
    }
    if (name.compare(15, suffix.size(), suffix) != 0) {
        return false;
    }
    if (name[8] != '_') {
        return false;
    }
    for (std::size_t i = 0; i < 15; ++i) {
        if (i == 8) {
            continue;
        }
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) {
            return false;
        }
    }
    return true;
}

std::vector<std::string> readAllLines(const std::string &path) {
    std::vector<std::string> lines;
    std::ifstream in(path.c_str());
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line[line.size() - 1] == '\r') {
            line.pop_back();
        }
        lines.push_back(line);
    }
    return lines;
}

// Strict format check for "[YYYY-MM-DD HH:MM:SS.mmm] "
bool hasTimestampPrefix(const std::string &line) {
    // 01234567890123456789012345
    // [YYYY-MM-DD HH:MM:SS.mmm]
    if (line.size() < 26) {
        return false;
    }
    if (line[0] != '[' || line[5] != '-' || line[8] != '-' ||
        line[11] != ' ' || line[14] != ':' || line[17] != ':' ||
        line[20] != '.' || line[24] != ']' || line[25] != ' ') {
        return false;
    }
    const int digits[] = {1, 2, 3, 4, 6, 7, 9, 10, 12, 13, 15, 16, 18, 19, 21, 22, 23};
    for (std::size_t i = 0; i < sizeof(digits) / sizeof(digits[0]); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(line[digits[i]]))) {
            return false;
        }
    }
    return true;
}

bool containsSubstring(const std::vector<std::string> &lines, const std::string &needle) {
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::size_t countSubstring(const std::vector<std::string> &lines, const std::string &needle) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].find(needle) != std::string::npos) {
            ++count;
        }
    }
    return count;
}

void removeDirContentsAndDir(const std::string &dir) {
    const std::vector<std::string> files = listDirFiles(dir);
    for (std::size_t i = 0; i < files.size(); ++i) {
        const std::string full = dir + "/" + files[i];
        struct stat st;
        if (stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            removeDirContentsAndDir(full);
        } else {
            std::remove(full.c_str());
        }
    }
    rmdir(dir.c_str());
}

std::string makeTempDir() {
    char tmpl[] = "/tmp/parafashion_stage_logger_test_XXXXXX";
    char *created = mkdtemp(tmpl);
    if (!created) {
        return "";
    }
    return std::string(created);
}

// Captures fd 2 (stderr) into a temporary file while fn() runs.
template <typename Fn>
std::vector<std::string> captureStderrLines(Fn &&fn) {
    std::string cap_dir = makeTempDir();
    if (cap_dir.empty()) {
        return std::vector<std::string>();
    }
    const std::string cap_path = cap_dir + "/stderr.txt";

    std::fflush(stderr);
    int saved_fd = dup(STDERR_FILENO);
    std::FILE *fp = std::fopen(cap_path.c_str(), "w");
    if (saved_fd < 0 || !fp) {
        if (saved_fd >= 0) {
            close(saved_fd);
        }
        if (fp) {
            std::fclose(fp);
        }
        removeDirContentsAndDir(cap_dir);
        return std::vector<std::string>();
    }

    dup2(fileno(fp), STDERR_FILENO);
    fn();
    std::fflush(stderr);
    dup2(saved_fd, STDERR_FILENO);
    close(saved_fd);
    std::fclose(fp);

    std::vector<std::string> lines = readAllLines(cap_path);
    removeDirContentsAndDir(cap_dir);
    return lines;
}

void testRateLimiter() {
    using clock = std::chrono::steady_clock;
    const clock::time_point t0 = clock::now();

    // 0. Formatting & timestamp/path helpers
    {
        checkTrue("formatRateLimitedMessage suppressed=0",
                  parafashion_log::formatRateLimitedMessage("boom", 0, 1, false) == "boom");
        checkTrue("formatRateLimitedMessage without total",
                  parafashion_log::formatRateLimitedMessage("boom", 4, 5, false) ==
                      "boom (repeated 4 times)");
        checkTrue("formatRateLimitedMessage with total",
                  parafashion_log::formatRateLimitedMessage("boom", 4, 5, true) ==
                      "boom (repeated 4 times, total 5)");

        const std::string session_ts = parafashion_log::formatSessionTimestamp();
        checkEqSize("formatSessionTimestamp length", session_ts.size(), 15);
        checkTrue("formatSessionTimestamp underscore", session_ts[8] == '_');

        const std::string line_ts = "[" + parafashion_log::formatLineTimestamp() + "] ";
        checkTrue("formatLineTimestamp matches pattern", hasTimestampPrefix(line_ts));

        const std::string built_path =
            parafashion_log::buildTimestampedLogFilePath("/tmp/logs/", "X11");
        checkTrue("buildTimestampedLogFilePath dir prefix",
                  built_path.find("/tmp/logs/") == 0);
        checkTrue("buildTimestampedLogFilePath filename format",
                  hasSessionFilenameFormat(built_path, "X11"));
    }

    // 1. First emit + time trigger + count trigger (OR semantics)
    {
        parafashion_log::RateLimitConfig cfg;
        cfg.interval_seconds = 5.0;
        cfg.every_n = 3;
        cfg.emit_first = true;
        parafashion_log::RateLimiter rl(cfg);

        auto d1 = rl.recordAt("k1", "m1", t0);
        checkTrue("rl first emit should_emit", d1.should_emit);
        checkEqSize("rl first emit suppressed", d1.suppressed_count, 0);
        checkEqSize("rl first emit total", d1.total_count, 1);

        auto d2 = rl.recordAt("k1", "m2", t0 + std::chrono::seconds(1));
        checkTrue("rl second suppressed", !d2.should_emit);
        checkEqSize("rl second suppressed count", d2.suppressed_count, 1);

        auto d3 = rl.recordAt("k1", "m3", t0 + std::chrono::seconds(2));
        checkTrue("rl third suppressed", !d3.should_emit);
        checkEqSize("rl third suppressed count", d3.suppressed_count, 2);

        // Count trigger hit (every_n == 3)
        auto d4 = rl.recordAt("k1", "m4", t0 + std::chrono::seconds(2));
        checkTrue("rl fourth triggers on count", d4.should_emit);
        checkEqSize("rl fourth suppressed count", d4.suppressed_count, 3);
        checkEqSize("rl fourth total count", d4.total_count, 4);

        // Time trigger hit (5s since last emit at t0+2s -> t0+7s)
        auto d5 = rl.recordAt("k1", "m5", t0 + std::chrono::seconds(7));
        checkTrue("rl fifth triggers on time", d5.should_emit);
        checkEqSize("rl fifth suppressed count", d5.suppressed_count, 1);
        checkEqSize("rl fifth total count", d5.total_count, 5);
    }

    // 2. Disable time (interval_seconds <= 0)
    {
        parafashion_log::RateLimitConfig cfg;
        cfg.interval_seconds = 0.0;
        cfg.every_n = 2;
        cfg.emit_first = true;
        parafashion_log::RateLimiter rl(cfg);

        checkTrue("rl time-disabled first", rl.recordAt("a", "1", t0).should_emit);
        checkTrue("rl time-disabled +100s still suppressed",
                  !rl.recordAt("a", "2", t0 + std::chrono::seconds(100)).should_emit);
        auto d = rl.recordAt("a", "3", t0 + std::chrono::seconds(200));
        checkTrue("rl time-disabled count triggers", d.should_emit);
        checkEqSize("rl time-disabled count suppressed", d.suppressed_count, 2);
    }

    // 3. Disable count (every_n == 0)
    {
        parafashion_log::RateLimitConfig cfg;
        cfg.interval_seconds = 5.0;
        cfg.every_n = 0;
        cfg.emit_first = true;
        parafashion_log::RateLimiter rl(cfg);

        checkTrue("rl count-disabled first", rl.recordAt("a", "1", t0).should_emit);
        for (int i = 0; i < 50; ++i) {
            checkTrue("rl count-disabled suppressed",
                      !rl.recordAt("a", "x", t0 + std::chrono::seconds(1)).should_emit);
        }
        auto d = rl.recordAt("a", "y", t0 + std::chrono::seconds(5));
        checkTrue("rl count-disabled time triggers", d.should_emit);
        checkEqSize("rl count-disabled suppressed count", d.suppressed_count, 51);
        checkEqSize("rl count-disabled total count", d.total_count, 52);
    }

    // 4. Multi-key independence (alternating keys must not reset each other) + flush()
    {
        parafashion_log::RateLimitConfig cfg;
        cfg.interval_seconds = 10.0;
        cfg.every_n = 10;
        cfg.emit_first = true;
        parafashion_log::RateLimiter rl(cfg);

        checkTrue("alt k1 first", rl.recordAt("k1", "k1-1", t0).should_emit);
        checkTrue("alt k2 first", rl.recordAt("k2", "k2-1", t0).should_emit);
        checkTrue("alt k1 second suppressed", !rl.recordAt("k1", "k1-2", t0).should_emit);
        checkTrue("alt k2 second suppressed", !rl.recordAt("k2", "k2-2", t0).should_emit);
        checkTrue("alt k1 third suppressed", !rl.recordAt("k1", "k1-3", t0).should_emit);

        std::vector<parafashion_log::RateLimitSummary> flushed = rl.flush();
        checkEqSize("flush count", flushed.size(), 2);
        if (flushed.size() == 2) {
            checkTrue("flush k1 key", flushed[0].key == "k1");
            checkTrue("flush k1 last_message", flushed[0].last_message == "k1-3");
            checkEqSize("flush k1 suppressed", flushed[0].suppressed_count, 2);
            checkEqSize("flush k1 total", flushed[0].total_count, 3);

            checkTrue("flush k2 key", flushed[1].key == "k2");
            checkTrue("flush k2 last_message", flushed[1].last_message == "k2-2");
            checkEqSize("flush k2 suppressed", flushed[1].suppressed_count, 1);
            checkEqSize("flush k2 total", flushed[1].total_count, 2);
        }
        checkEqSize("second flush empty", rl.flush().size(), 0);
    }

    // 5. Thread safety under concurrent record() calls
    {
        parafashion_log::RateLimitConfig cfg;
        cfg.interval_seconds = 0.0;
        cfg.every_n = 10;
        cfg.emit_first = true;
        parafashion_log::RateLimiter rl(cfg);

        const int num_threads = 4;
        const int per_thread = 250;
        std::vector<std::thread> threads;
        for (int t = 0; t < num_threads; ++t) {
            threads.push_back(std::thread([&rl, per_thread]() {
                for (int i = 0; i < per_thread; ++i) {
                    rl.record("shared", "msg");
                }
            }));
        }
        for (std::size_t i = 0; i < threads.size(); ++i) {
            threads[i].join();
        }
        auto d = rl.record("shared", "final");
        checkEqSize("concurrent total count",
                    d.total_count,
                    static_cast<std::size_t>(num_threads * per_thread + 1));
    }
}

void testLogLevels() {
    parafashion_log::LogLevel parsed = parafashion_log::LogLevel::Off;
    checkTrue("parse trace", parafashion_log::parseLogLevel("trace", parsed) &&
                                 parsed == parafashion_log::LogLevel::Trace);
    checkTrue("parse DEBUG", parafashion_log::parseLogLevel("DEBUG", parsed) &&
                                 parsed == parafashion_log::LogLevel::Debug);
    checkTrue("parse info", parafashion_log::parseLogLevel("info", parsed) &&
                                parsed == parafashion_log::LogLevel::Info);
    checkTrue("parse warning", parafashion_log::parseLogLevel("warning", parsed) &&
                                   parsed == parafashion_log::LogLevel::Warn);
    checkTrue("parse WARN", parafashion_log::parseLogLevel("WARN", parsed) &&
                                parsed == parafashion_log::LogLevel::Warn);
    checkTrue("parse err", parafashion_log::parseLogLevel("err", parsed) &&
                               parsed == parafashion_log::LogLevel::Error);
    checkTrue("parse error", parafashion_log::parseLogLevel("error", parsed) &&
                                 parsed == parafashion_log::LogLevel::Error);
    checkTrue("parse off", parafashion_log::parseLogLevel("off", parsed) &&
                               parsed == parafashion_log::LogLevel::Off);
    checkTrue("parse invalid", !parafashion_log::parseLogLevel("verbose", parsed));

    std::string temp_dir = makeTempDir();
    checkTrue("mkdtemp levels succeeded", !temp_dir.empty());
    if (temp_dir.empty()) {
        return;
    }

    parafashion_log::StageLogger &logger = parafashion_log::StageLogger::instance();
    logger.resetForTests();
    checkTrue("default console level is Debug",
              logger.consoleLevel() == parafashion_log::LogLevel::Debug);
    checkTrue("default file level is Trace",
              logger.fileLevel() == parafashion_log::LogLevel::Trace);

    logger.setLogDir(temp_dir);

    // Verify console sink default (Debug) filters out Trace, keeps Debug+, and has timestamp prefix.
    const std::vector<std::string> console_lines = captureStderrLines([&]() {
        parafashion_log::ScopedStage s(parafashion_log::Stage::Runtime);
        parafashion_log::logTrace("console filtered trace line");
        parafashion_log::logDebug("console visible debug line");
        parafashion_log::logInfo("console visible info line");
    });
    checkTrue("console default suppresses trace",
              !containsSubstring(console_lines, "console filtered trace line"));
    checkTrue("console default keeps debug",
              containsSubstring(console_lines, "console visible debug line"));
    checkTrue("console default keeps info",
              containsSubstring(console_lines, "console visible info line"));
    checkTrue("console emitted non-empty lines", console_lines.size() >= 2);
    for (std::size_t i = 0; i < console_lines.size(); ++i) {
        checkTrue("console sink line has timestamp prefix",
                  hasTimestampPrefix(console_lines[i]));
    }

    // Verify file_level filtering (Info suppresses Trace & Debug, keeps Info+).
    logger.setConsoleLevel(parafashion_log::LogLevel::Off);
    logger.setFileLevel(parafashion_log::LogLevel::Info);

    {
        parafashion_log::ScopedStage s(parafashion_log::Stage::Field);
        parafashion_log::logTrace("hidden trace line");
        parafashion_log::logDebug("hidden debug line");
        parafashion_log::logInfo("visible info line");
        parafashion_log::logWarn("visible warn line");
        parafashion_log::logError("visible error line");
    }

    const std::string field_path = logger.logFilePath(parafashion_log::Stage::Field);
    checkTrue("field log filename matches session pattern",
              hasSessionFilenameFormat(field_path, "field"));
    const std::vector<std::string> lines = readAllLines(field_path);
    checkTrue("file_level=Info suppresses trace",
              !containsSubstring(lines, "hidden trace line"));
    checkTrue("file_level=Info suppresses debug",
              !containsSubstring(lines, "hidden debug line"));
    checkTrue("file_level=Info keeps info",
              containsSubstring(lines, "visible info line"));
    checkTrue("file_level=Info keeps warn",
              containsSubstring(lines, "visible warn line"));
    checkTrue("file_level=Info keeps error",
              containsSubstring(lines, "visible error line"));

    logger.resetForTests();
    removeDirContentsAndDir(temp_dir);

    // Verify every registered RateLimitKey (algorithm + OpenGL) resolves to non-empty metadata.
    const parafashion_log::RateLimitKey all_keys[] = {
        parafashion_log::RateLimitKey::ClothSanitizingNan,
        parafashion_log::RateLimitKey::BaryDecompFailed,
        parafashion_log::RateLimitKey::BarySolveNumericalIssue,
        parafashion_log::RateLimitKey::BarySolveNoConvergence,
        parafashion_log::RateLimitKey::BarySolveInvalidInput,
        parafashion_log::RateLimitKey::BarySolveFailed,
        parafashion_log::RateLimitKey::GlInvalidEnum,
        parafashion_log::RateLimitKey::GlInvalidValue,
        parafashion_log::RateLimitKey::GlInvalidOperation,
        parafashion_log::RateLimitKey::GlInvalidFramebufferOperation,
        parafashion_log::RateLimitKey::GlOutOfMemory,
        parafashion_log::RateLimitKey::GlStackUnderflow,
        parafashion_log::RateLimitKey::GlStackOverflow,
        parafashion_log::RateLimitKey::GlUnknownError,
    };
    for (std::size_t i = 0; i < sizeof(all_keys) / sizeof(all_keys[0]); ++i) {
        const parafashion_log::RateLimitEntry &entry =
            parafashion_log::rateLimitEntry(all_keys[i]);
        checkTrue("rateLimitEntry key_name non-empty",
                  entry.key_name != nullptr && entry.key_name[0] != '\0');
        checkTrue("rateLimitEntry message non-empty",
                  entry.message != nullptr && entry.message[0] != '\0');
    }
}

void testStageLogger() {
    std::string temp_dir = makeTempDir();
    checkTrue("mkdtemp succeeded", !temp_dir.empty());
    if (temp_dir.empty()) {
        return;
    }

    parafashion_log::StageLogger &logger = parafashion_log::StageLogger::instance();
    logger.resetForTests();
    logger.setLogDir(temp_dir + "/");
    logger.setConsoleLevel(parafashion_log::LogLevel::Warn);
    logger.setFileLevel(parafashion_log::LogLevel::Trace);

    // Unused stages should not create files; tracing & parametrization should.
    // Capture console output to verify first-emit + stage-exit flush summaries and timestamps.
    const std::vector<std::string> tracing_console_lines = captureStderrLines([&]() {
        parafashion_log::ScopedStage s(parafashion_log::Stage::Tracing);
        parafashion_log::logTrace("Param time : 1234 [us]");
        parafashion_log::logTrace("brace test {0} {name} {}");
        for (int i = 0; i < 5; ++i) {
            parafashion_log::logTrace("ERROR sample " + std::to_string(i));
        }
        for (int i = 0; i < 5; ++i) {
            parafashion_log::logRateLimited(parafashion_log::RateLimitKey::BaryDecompFailed);
        }
        for (int i = 0; i < 3; ++i) {
            parafashion_log::logRateLimited(parafashion_log::RateLimitKey::GlInvalidOperation);
        }
    });
    checkEqSize("console emitted 4 rate-limited lines (2 first + 2 flush)",
                tracing_console_lines.size(),
                4);
    for (std::size_t i = 0; i < tracing_console_lines.size(); ++i) {
        checkTrue("rate-limited console line has timestamp prefix",
                  hasTimestampPrefix(tracing_console_lines[i]));
    }
    checkTrue("console has BaryDecompFailed flush summary",
              containsSubstring(tracing_console_lines,
                                "ERROR: decomposition failed (repeated 4 times, total 5)"));
    checkTrue("console has GlInvalidOperation flush summary",
              containsSubstring(tracing_console_lines,
                                "OpenGL Error: Invalid Operation (repeated 2 times, total 3)"));

    logger.setConsoleLevel(parafashion_log::LogLevel::Off);

    // Re-entrant ScopedStage should NOT emit duplicate start/end banners.
    {
        parafashion_log::ScopedStage outer(parafashion_log::Stage::Parametrization);
        parafashion_log::logTrace("outer line 1\nouter line 2\nouter line 3\n");
        {
            parafashion_log::ScopedStage inner(parafashion_log::Stage::Parametrization);
            parafashion_log::logTrace("inner line");
        }
    }

    const std::string tracing_path = logger.logFilePath(parafashion_log::Stage::Tracing);
    const std::string param_path = logger.logFilePath(parafashion_log::Stage::Parametrization);

    checkTrue("tracing path matches session filename format",
              hasSessionFilenameFormat(tracing_path, "tracing"));
    checkTrue("param path matches session filename format",
              hasSessionFilenameFormat(param_path, "parametrization"));
    checkTrue("tracing log created lazily", fileExists(tracing_path));
    checkTrue("parametrization log created lazily", fileExists(param_path));

    // Only tracing and parametrization files should exist in temp_dir.
    const std::vector<std::string> created_files = listDirFiles(temp_dir);
    checkEqSize("only 2 stage log files created", created_files.size(), 2);

    const std::vector<std::string> tracing_lines = readAllLines(tracing_path);
    checkTrue("tracing log non-empty", !tracing_lines.empty());
    for (std::size_t i = 0; i < tracing_lines.size(); ++i) {
        checkTrue("tracing log line has timestamp", hasTimestampPrefix(tracing_lines[i]));
    }
    checkTrue("tracing log contains stage start",
              containsSubstring(tracing_lines, "=== Stage start: tracing ==="));
    checkTrue("tracing log contains stage end",
              containsSubstring(tracing_lines, "=== Stage end: tracing ("));
    checkTrue("tracing log contains braces verbatim",
              containsSubstring(tracing_lines, "brace test {0} {name} {}"));
    for (int i = 0; i < 5; ++i) {
        checkTrue("tracing log contains trace sample",
                  containsSubstring(tracing_lines, "ERROR sample " + std::to_string(i)));
    }
    checkEqSize("tracing log contains all 5 BaryDecompFailed messages",
                countSubstring(tracing_lines, "ERROR: decomposition failed"),
                5);
    checkEqSize("tracing log contains all 3 GlInvalidOperation messages",
                countSubstring(tracing_lines, "OpenGL Error: Invalid Operation"),
                3);

    const std::vector<std::string> param_lines = readAllLines(param_path);
    checkEqSize("re-entrant param Stage start count",
                countSubstring(param_lines, "=== Stage start: parametrization ==="), 1);
    checkEqSize("re-entrant param Stage end count",
                countSubstring(param_lines, "=== Stage end: parametrization ("), 1);
    checkTrue("multi-line line 1 present", containsSubstring(param_lines, "outer line 1"));
    checkTrue("multi-line line 2 present", containsSubstring(param_lines, "outer line 2"));
    checkTrue("multi-line line 3 present", containsSubstring(param_lines, "outer line 3"));
    checkTrue("inner line present", containsSubstring(param_lines, "inner line"));
    for (std::size_t i = 0; i < param_lines.size(); ++i) {
        checkTrue("parametrization log line has timestamp", hasTimestampPrefix(param_lines[i]));
    }

    // New session check across >= 1s boundary creates a new timestamped file.
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    logger.resetForTests();
    logger.setLogDir(temp_dir);
    logger.setConsoleLevel(parafashion_log::LogLevel::Off);
    {
        parafashion_log::ScopedStage s(parafashion_log::Stage::Parametrization);
        parafashion_log::logTrace("second session line");
    }
    const std::string param_path_2 = logger.logFilePath(parafashion_log::Stage::Parametrization);
    checkTrue("second session creates distinct timestamped file",
              param_path_2 != param_path);
    checkTrue("second session filename matches format",
              hasSessionFilenameFormat(param_path_2, "parametrization"));
    checkTrue("second session file exists", fileExists(param_path_2));
    checkTrue("first session file still intact", fileExists(param_path));
    checkTrue("second session contains new line",
              containsSubstring(readAllLines(param_path_2), "second session line"));

    // Graceful failure on unwritable directory.
    logger.resetForTests();
    logger.setConsoleLevel(parafashion_log::LogLevel::Off);
    logger.setLogDir("/dev/null/impossible_parafashion_logs_dir");
    {
        parafashion_log::ScopedStage s(parafashion_log::Stage::Export);
        parafashion_log::logTrace("should not throw trace");
        parafashion_log::logError("should not throw error");
        parafashion_log::logRateLimited(parafashion_log::RateLimitKey::BarySolveFailed);
    }

    logger.resetForTests();
    removeDirContentsAndDir(temp_dir);
}

void testX11DedicatedLog() {
#if defined(__linux__) || (defined(__unix__) && !defined(__APPLE__))
    std::string temp_dir = makeTempDir();
    checkTrue("mkdtemp x11 succeeded", !temp_dir.empty());
    if (temp_dir.empty()) {
        return;
    }

    parafashion_log::StageLogger &logger = parafashion_log::StageLogger::instance();
    logger.resetForTests();
    ResetXErrorLimiterForTests();

    const std::string nested_dir = temp_dir + "/nested/x11_logs";
    logger.setLogDir(nested_dir);

    // Emit 5 identical X11 errors: all 5 must be written directly (no rate limit)
    // and nothing should be printed to stderr during normal operation.
    const std::vector<std::string> normal_stderr = captureStderrLines([&]() {
        for (int i = 0; i < 5; ++i) {
            HandleXErrorForTests(8, 152);
        }
    });
    checkEqSize("x11 normal write does not emit to stderr", normal_stderr.size(), 0);

    const std::string x11_path = XErrorLogFilePath();
    checkTrue("x11 file path non-empty", !x11_path.empty());
    checkTrue("x11 file matches <YYYYMMDD_HHMMSS>-X11.log",
              hasSessionFilenameFormat(x11_path, "X11"));
    checkTrue("x11 file exists in nested dir", fileExists(x11_path));

    const std::vector<std::string> x11_lines = readAllLines(x11_path);
    checkEqSize("x11 records all 5 errors without rate limiting", x11_lines.size(), 5);
    for (std::size_t i = 0; i < x11_lines.size(); ++i) {
        checkTrue("x11 line has timestamp prefix", hasTimestampPrefix(x11_lines[i]));
        checkTrue("x11 line has error details",
                  x11_lines[i].find("Ignoring Xlib error: error code 8 request code 152") !=
                      std::string::npos);
    }

    // Unwritable directory must fall back to stderr with timestamp prefix.
    ResetXErrorLimiterForTests();
    logger.setLogDir("/dev/null/impossible_x11_dir");
    const std::vector<std::string> fallback_stderr = captureStderrLines([&]() {
        HandleXErrorForTests(11, 42);
    });
    checkTrue("x11 fallback leaves file path empty", XErrorLogFilePath().empty());
    checkEqSize("x11 fallback emits 1 line to stderr", fallback_stderr.size(), 1);
    if (!fallback_stderr.empty()) {
        checkTrue("x11 fallback line has timestamp prefix",
                  hasTimestampPrefix(fallback_stderr[0]));
        checkTrue("x11 fallback line has error details",
                  fallback_stderr[0].find("Ignoring Xlib error: error code 11 request code 42") !=
                      std::string::npos);
    }

    ResetXErrorLimiterForTests();
    logger.resetForTests();
    removeDirContentsAndDir(temp_dir);
#endif
}

} // namespace

int main() {
    testRateLimiter();
    testLogLevels();
    testStageLogger();
    testX11DedicatedLog();

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed." << std::endl;
        return 1;
    }

    std::cout << "All stage_logger tests passed." << std::endl;
    return 0;
}

#include "param/rate_limiter.h"
#include "param/stage_logger.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

void removeIfExists(const std::string &path) {
    if (fileExists(path)) {
        std::remove(path.c_str());
    }
}

std::string makeTempDir() {
    char tmpl[] = "/tmp/parafashion_stage_logger_test_XXXXXX";
    char *created = mkdtemp(tmpl);
    if (!created) {
        return "";
    }
    return std::string(created);
}

void testRateLimiter() {
    using clock = std::chrono::steady_clock;
    const clock::time_point t0 = clock::now();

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
    checkTrue("default console level is Warn",
              logger.consoleLevel() == parafashion_log::LogLevel::Warn);
    checkTrue("default file level is Trace",
              logger.fileLevel() == parafashion_log::LogLevel::Trace);

    logger.setLogDir(temp_dir);
    logger.setConsoleLevel(parafashion_log::LogLevel::Off);
    logger.setFileLevel(parafashion_log::LogLevel::Info);

    {
        parafashion_log::ScopedStage s(parafashion_log::Stage::Field);
        parafashion_log::logTrace("hidden trace line");
        parafashion_log::logDebug("hidden debug line");
        parafashion_log::logInfo("visible info line");
        parafashion_log::logWarn("visible warn line");
        parafashion_log::logError("visible error line");
        parafashion_log::logFileOnly("file only line");
    }

    const std::string field_path = temp_dir + "/field.log";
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
    checkTrue("file_level=Info keeps fileOnly",
              containsSubstring(lines, "file only line"));

    logger.resetForTests();
    removeIfExists(field_path);
    rmdir(temp_dir.c_str());

    // Verify every registered RateLimitKey resolves to non-empty metadata.
    const parafashion_log::RateLimitKey all_keys[] = {
        parafashion_log::RateLimitKey::ClothSanitizingNan,
        parafashion_log::RateLimitKey::BaryDecompFailed,
        parafashion_log::RateLimitKey::BarySolveNumericalIssue,
        parafashion_log::RateLimitKey::BarySolveNoConvergence,
        parafashion_log::RateLimitKey::BarySolveInvalidInput,
        parafashion_log::RateLimitKey::BarySolveFailed,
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
    {
        parafashion_log::ScopedStage s(parafashion_log::Stage::Tracing);
        parafashion_log::logFileOnly("Param time : 1234 [us]");
        parafashion_log::logFileOnly("brace test {0} {name} {}");
        for (int i = 0; i < 5; ++i) {
            parafashion_log::logTrace("ERROR sample " + std::to_string(i));
        }
        for (int i = 0; i < 5; ++i) {
            parafashion_log::logRateLimited(parafashion_log::RateLimitKey::BaryDecompFailed);
        }
    }

    // Re-entrant ScopedStage should NOT emit duplicate start/end banners.
    {
        parafashion_log::ScopedStage outer(parafashion_log::Stage::Parametrization);
        parafashion_log::logFileOnly("outer line 1\nouter line 2\nouter line 3\n");
        {
            parafashion_log::ScopedStage inner(parafashion_log::Stage::Parametrization);
            parafashion_log::logFileOnly("inner line");
        }
    }

    const std::string tracing_path = temp_dir + "/tracing.log";
    const std::string param_path = temp_dir + "/parametrization.log";
    const std::string export_path = temp_dir + "/export.log";
    const std::string symm_path = temp_dir + "/symmetrize.log";
    const std::string field_path = temp_dir + "/field.log";

    checkTrue("tracing.log created lazily", fileExists(tracing_path));
    checkTrue("parametrization.log created lazily", fileExists(param_path));
    checkTrue("export.log NOT created when unused", !fileExists(export_path));
    checkTrue("symmetrize.log NOT created when unused", !fileExists(symm_path));
    checkTrue("field.log NOT created when unused", !fileExists(field_path));

    const std::vector<std::string> tracing_lines = readAllLines(tracing_path);
    checkTrue("tracing.log non-empty", !tracing_lines.empty());
    for (std::size_t i = 0; i < tracing_lines.size(); ++i) {
        checkTrue("tracing.log line has timestamp", hasTimestampPrefix(tracing_lines[i]));
    }
    checkTrue("tracing.log contains stage start",
              containsSubstring(tracing_lines, "=== Stage start: tracing ==="));
    checkTrue("tracing.log contains stage end",
              containsSubstring(tracing_lines, "=== Stage end: tracing ("));
    checkTrue("tracing.log contains braces verbatim",
              containsSubstring(tracing_lines, "brace test {0} {name} {}"));
    // All 5 raw rate-limited occurrences must appear in the file.
    for (int i = 0; i < 5; ++i) {
        checkTrue("tracing.log contains raw rate-limited error",
                  containsSubstring(tracing_lines, "ERROR sample " + std::to_string(i)));
    }
    checkEqSize("tracing.log contains all 5 fixed rate-limited messages",
                countSubstring(tracing_lines, "ERROR: decomposition failed"),
                5);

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
        checkTrue("parametrization.log line has timestamp", hasTimestampPrefix(param_lines[i]));
    }

    // Append mode check: resetForTests() + re-open same dir must append, not truncate.
    const std::size_t prev_param_count = param_lines.size();
    logger.resetForTests();
    logger.setLogDir(temp_dir);
    {
        parafashion_log::ScopedStage s(parafashion_log::Stage::Parametrization);
        parafashion_log::logFileOnly("appended line");
    }
    const std::vector<std::string> param_lines_after = readAllLines(param_path);
    checkTrue("append mode grows file", param_lines_after.size() > prev_param_count);
    checkTrue("append mode retains earlier lines",
              containsSubstring(param_lines_after, "outer line 1"));
    checkTrue("append mode includes new line",
              containsSubstring(param_lines_after, "appended line"));

    // Graceful failure on unwritable directory.
    logger.resetForTests();
    logger.setLogDir("/dev/null/impossible_parafashion_logs_dir");
    {
        parafashion_log::ScopedStage s(parafashion_log::Stage::Export);
        parafashion_log::logFileOnly("should not crash");
        parafashion_log::logTrace("should not throw trace");
        parafashion_log::logError("should not throw error");
        parafashion_log::logRateLimited(parafashion_log::RateLimitKey::BarySolveFailed);
    }

    logger.resetForTests();

    removeIfExists(tracing_path);
    removeIfExists(param_path);
    removeIfExists(export_path);
    removeIfExists(symm_path);
    removeIfExists(field_path);
    rmdir(temp_dir.c_str());
}

} // namespace

int main() {
    testRateLimiter();
    testLogLevels();
    testStageLogger();

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed." << std::endl;
        return 1;
    }

    std::cout << "All stage_logger tests passed." << std::endl;
    return 0;
}

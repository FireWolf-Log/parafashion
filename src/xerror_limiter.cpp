#include "xerror_limiter.h"

#if defined(__linux__) || (defined(__unix__) && !defined(__APPLE__))
#include <X11/Xlib.h>
#include <cerrno>
#include <cstdio>
#include <dlfcn.h>
#include <mutex>
#include <param/rate_limiter.h>
#include <param/stage_logger.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>

namespace {

bool isDirectory(const std::string &path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool ensureDirectoryExists(const std::string &dir) {
    if (dir.empty() || dir == "." || dir == "/") {
        return true;
    }
    if (isDirectory(dir)) {
        return true;
    }
    std::string current;
    std::size_t pos = 0;
    if (dir[0] == '/') {
        current = "/";
        pos = 1;
    }
    while (pos < dir.size()) {
        std::size_t next = dir.find('/', pos);
        const std::string part =
            (next == std::string::npos) ? dir.substr(pos) : dir.substr(pos, next - pos);
        if (!part.empty()) {
            if (!current.empty() && current[current.size() - 1] != '/') {
                current += "/";
            }
            current += part;
            if (!isDirectory(current)) {
                if (mkdir(current.c_str(), 0755) != 0 && errno != EEXIST) {
                    return false;
                }
                if (!isDirectory(current)) {
                    return false;
                }
            }
        }
        if (next == std::string::npos) {
            break;
        }
        pos = next + 1;
    }
    return isDirectory(dir);
}

class X11SessionLogFile {
public:
    ~X11SessionLogFile() {
        reset();
    }

    void writeError(const std::string &log_dir, int error_code, int request_code) {
        const std::string norm_dir = parafashion_log::normalizeLogDirPath(log_dir);

        std::lock_guard<std::mutex> lock(mutex_);
        const std::chrono::system_clock::time_point now = std::chrono::system_clock::now();
        if (opened_dir_ != norm_dir) {
            closeLocked();
            opened_dir_ = norm_dir;
            open_attempted_ = false;
        }

        if (!file_ && !open_attempted_) {
            open_attempted_ = true;
            if (ensureDirectoryExists(norm_dir)) {
                const std::string path =
                    parafashion_log::buildTimestampedLogFilePath(norm_dir, "X11", now);
                std::FILE *fp = std::fopen(path.c_str(), "a");
                if (fp) {
                    file_ = fp;
                    file_path_ = path;
                }
            }
        }

        const std::string ts = parafashion_log::formatLineTimestamp(now);
        // Write lightweight timestamped line to <log_dir>/<yyyymmdd_HHMMSS>-X11.log.
        // Fall back to stderr only if directory creation or file opening failed.
        std::FILE *out = file_ ? file_ : stderr;
        std::fprintf(out, "[%s] Ignoring Xlib error: error code %d request code %d\n",
                     ts.c_str(), error_code, request_code);
        std::fflush(out);
    }

    std::string filePath() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return file_path_;
    }

    void reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        closeLocked();
        opened_dir_.clear();
        open_attempted_ = false;
    }

private:
    void closeLocked() {
        if (file_) {
            std::fclose(file_);
            file_ = nullptr;
        }
        file_path_.clear();
    }

    mutable std::mutex mutex_;
    std::string opened_dir_;
    std::string file_path_;
    std::FILE *file_ = nullptr;
    bool open_attempted_ = false;
};

X11SessionLogFile &x11LogFile() {
    static X11SessionLogFile instance;
    return instance;
}

void logX11Error(int error_code, int request_code) {
    // Query logDir() before locking X11SessionLogFile's mutex to avoid nested locks.
    const std::string log_dir = parafashion_log::StageLogger::instance().logDir();
    x11LogFile().writeError(log_dir, error_code, request_code);
}

} // namespace

static bool s_enable_xerror_interception = false;
static bool s_is_ignoring_errors = false;
static XErrorHandler s_real_prev_handler = nullptr;

static int DedicatedFileXErrorHandler(Display *display, XErrorEvent *err)
{
    (void)display;
    if (!err) {
        return 0;
    }
    logX11Error(static_cast<int>(err->error_code), static_cast<int>(err->request_code));
    return 0;
}

extern "C" XErrorHandler XSetErrorHandler(XErrorHandler handler)
{
    typedef XErrorHandler (*XSetErrorHandlerFunc)(XErrorHandler);
    static XSetErrorHandlerFunc real_XSetErrorHandler = nullptr;
    if (!real_XSetErrorHandler) {
        real_XSetErrorHandler = (XSetErrorHandlerFunc)dlsym(RTLD_NEXT, "XSetErrorHandler");
    }

    if (!real_XSetErrorHandler) {
        return nullptr;
    }

    if (!s_enable_xerror_interception) {
        return real_XSetErrorHandler(handler);
    }

    if (!s_is_ignoring_errors) {
        // AntTweakBar's IgnoreXErrors() is setting InactiveErrorHandler.
        // We install DedicatedFileXErrorHandler so X11 errors go to their own session log file.
        s_is_ignoring_errors = true;
        s_real_prev_handler = real_XSetErrorHandler(DedicatedFileXErrorHandler);
        return s_real_prev_handler;
    } else {
        // AntTweakBar's RestoreXErrors() is restoring s_PrevErrorHandler.
        s_is_ignoring_errors = false;
        XErrorHandler old = real_XSetErrorHandler(handler);
        s_real_prev_handler = nullptr;
        return old;
    }
}

void EnableXErrorLimiter()
{
    s_enable_xerror_interception = true;
}

void HandleXErrorForTests(int error_code, int request_code)
{
    logX11Error(error_code, request_code);
}

void ResetXErrorLimiterForTests()
{
    x11LogFile().reset();
}

std::string XErrorLogFilePath()
{
    return x11LogFile().filePath();
}
#else
void EnableXErrorLimiter()
{
}

void HandleXErrorForTests(int error_code, int request_code)
{
    (void)error_code;
    (void)request_code;
}

void ResetXErrorLimiterForTests()
{
}

std::string XErrorLogFilePath()
{
    return "";
}
#endif

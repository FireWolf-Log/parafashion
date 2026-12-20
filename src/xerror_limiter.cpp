#include "xerror_limiter.h"

#if defined(__linux__) || (defined(__unix__) && !defined(__APPLE__))
#include <X11/Xlib.h>
#include <dlfcn.h>
#include <cstdio>
#include <string>
#include <param/rate_limiter.h>
#include <param/stage_logger.h>

static bool s_enable_xerror_interception = false;
static bool s_is_ignoring_errors = false;
static XErrorHandler s_real_prev_handler = nullptr;

static int RateLimitedXErrorHandler(Display *display, XErrorEvent *err)
{
    (void)display;
    static parafashion_log::RateLimiter limiter;

    parafashion_log::RateLimitConfig cfg;
    cfg.interval_seconds =
        parafashion_log::StageLogger::instance().rateLimitConfig().interval_seconds;
    cfg.every_n = 0;
    cfg.emit_first = true;
    limiter.setConfig(cfg);

    const std::string key =
        "xlib:" + std::to_string(err->error_code) + ":" + std::to_string(err->request_code);
    const parafashion_log::RateLimitDecision decision = limiter.record(key);

    if (decision.should_emit) {
        if (decision.suppressed_count > 0) {
            fprintf(stderr, "Ignoring Xlib error: error code %d request code %d (repeated %zu times)\n",
                    err->error_code, err->request_code, decision.suppressed_count);
        } else {
            fprintf(stderr, "Ignoring Xlib error: error code %d request code %d\n",
                    err->error_code, err->request_code);
        }
    }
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
        // We install RateLimitedXErrorHandler instead so it doesn't flood stderr.
        s_is_ignoring_errors = true;
        s_real_prev_handler = real_XSetErrorHandler(RateLimitedXErrorHandler);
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
#else
void EnableXErrorLimiter()
{
}
#endif

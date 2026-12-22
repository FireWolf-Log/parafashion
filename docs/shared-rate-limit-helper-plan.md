# Shared Rate-Limit Helper with Selectable Output Backend Plan

## Goal Description

Reuse the rate-limit decision and message-formatting logic across all three places (`stage_logger.cpp`, `myglwidget.cpp`, and `xerror_limiter.cpp`), while allowing the caller to choose between:

- **`spdlog` output** (default, via `StageLogger`), and
- **lightweight `stderr` print** (strictly for special callback contexts like X11's `XErrorHandler`).

Crucially, `StageLogger::logRateLimited(RateLimitKey)` stays **strictly enum-only** — we do **not** re-introduce a free-form string overload on `StageLogger`.

> **Note:** Per `AGENTS.md`, all edits are strictly inside `lib/garment-flattening`, `src/`, and `tests/`. No third-party libraries are touched.

---

## Design Notes

- Keeping the helper in `lib/garment-flattening/include/param/rate_limiter.h` avoids circular dependencies (`stage_logger.h` already includes `rate_limiter.h`) and keeps `rate_limiter.h` free of `<spdlog/...>` headers so `xerror_limiter.cpp` can stay lightweight.
- Because `recordAndEmit` is templated on `EmitFn`, `xerror_limiter.cpp` does not pull in `spdlog` or allocate a `std::function`, while `myglwidget.cpp` and `stage_logger.cpp` reuse the exact same decision and formatting code.

---

## Proposed Changes

### Component 1: Shared Formatting & Emit Helper

#### [MODIFY] `lib/garment-flattening/include/param/rate_limiter.h`

Add two small, dependency-free helpers in `namespace parafashion_log`:

1. **`formatRateLimitedMessage`** — single source of truth for the `(repeated N times...)` suffix:

   ```cpp
   inline std::string formatRateLimitedMessage(const std::string &message,
                                               std::size_t suppressed_count,
                                               std::size_t total_count = 0,
                                               bool include_total = false) {
       if (suppressed_count == 0) {
           return message;
       }
       if (include_total) {
           return message + " (repeated " + std::to_string(suppressed_count) +
                  " times, total " + std::to_string(total_count) + ")";
       }
       return message + " (repeated " + std::to_string(suppressed_count) + " times)";
   }
   ```

2. **`RateLimiter::recordAndEmit`** (templated, zero overhead, no `std::function` allocation):

   ```cpp
   template <typename EmitFn>
   RateLimitDecision recordAndEmit(const std::string &key,
                                   const std::string &message,
                                   EmitFn &&emit_fn,
                                   bool include_total = false) {
       const RateLimitDecision decision = record(key, message);
       if (decision.should_emit) {
           emit_fn(formatRateLimitedMessage(
               message, decision.suppressed_count, decision.total_count, include_total));
       }
       return decision;
   }
   ```

3. **Backend selection at call sites**:
   - Callers with `spdlog` pass `[](const std::string &msg) { parafashion_log::logWarn(msg); }` (as in `myglwidget.cpp`).
   - Special X11 callback passes `[](const std::string &msg) { std::fprintf(stderr, "%s\n", msg.c_str()); }` (as in `xerror_limiter.cpp`).

---

### Component 2: Reuse Helper in All 3 Call Sites

#### [MODIFY] `lib/garment-flattening/src/param/stage_logger.cpp`

- Replace the local `Impl::formatRateLimitedSummary(...)` with `formatRateLimitedMessage(..., /*include_total=*/true)` from `rate_limiter.h`.
- No behavior change for `StageLogger::logRateLimited(RateLimitKey)`.

#### [MODIFY] `src/myglwidget.cpp`

- Look up `errStr` first, then call `glErrorLimiter.recordAndEmit(...)` with the `spdlog` emitter (`parafashion_log::logWarn`), removing the duplicated `if (decision.should_emit)` / `(repeated ...)` formatting block.

```cpp
glErrorLimiter.recordAndEmit(
    key,
    errStr,
    [](const std::string &formatted) {
        parafashion_log::logWarn(formatted);
    });
```

#### [MODIFY] `src/xerror_limiter.cpp`

- Build `msg = "Ignoring Xlib error: error code " + ... + " request code " + ...`, then call `limiter.recordAndEmit(...)` with the lightweight `fprintf(stderr, ...)` emitter (explicitly commented as X11 error callback exception).

```cpp
limiter.recordAndEmit(
    key,
    msg,
    [](const std::string &formatted) {
        // Lightweight print kept intentionally inside Xlib error handler.
        fprintf(stderr, "%s\n", formatted.c_str());
    });
```

---

### Component 3: Unit Tests

#### [MODIFY] `tests/test_stage_logger.cpp`

- Add assertions in `testRateLimiter()` for:
  - `formatRateLimitedMessage` (with `suppressed_count == 0`, with `include_total = false`, and with `include_total = true`).
  - `RateLimiter::recordAndEmit` invokes the emitter callback only when `should_emit` is true and passes the expected formatted string.

---

## Verification Plan

### Automated Tests

1. Build and run `test_stage_logger` in Docker:
   ```bash
   cmake --build /app/build --target test_stage_logger && ctest --test-dir /app/build -R test_stage_logger --output-on-failure
   ```
2. Build `woven_param` and `parafashion` in Docker:
   ```bash
   cmake --build /app/build --target woven_param parafashion
   ```

### Manual Verification

- Confirm `StageLogger::logRateLimited` still only accepts `RateLimitKey` enum values.
- Confirm `xerror_limiter.cpp` emits via `fprintf(stderr, ...)` and `myglwidget.cpp` emits via `parafashion_log::logWarn(...)` (`spdlog` dual sinks).

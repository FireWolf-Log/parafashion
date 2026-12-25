# Unified spdlog, Rate-Limit & Session-Timestamped Logging Plan

> **Status:** **Phase 1: Done** | **Phase 2: Done** | **Phase 3 (`xfield_tracer`): Pending (deferred — no need to implement now)**

## Goal Description

Consolidate logging across `parafashion` and `lib/garment-flattening` into a single, predictable architecture.

### Core Logging Policy

1. **Unified `spdlog` backend**: All general application and algorithm logs (`Error`, `Warn`, `Info`, `Debug`) go through `StageLogger` (`spdlog` dual sinks: console + per-stage file).
2. **Default Sink Levels**:
   - **Console default**: `LogLevel::Debug` (normal progress and debug diagnostics visible; high-frequency `Trace` filtered out).
   - **File default**: `LogLevel::Trace` (all levels preserved in per-stage log files).
   - Configurable via CLI (`--log-console-level`, `--log-file-level`) and env vars (`PARAFASHION_LOG_CONSOLE_LEVEL`, `PARAFASHION_LOG_FILE_LEVEL`).
3. **High-Frequency Non-Duplicate Logs → `LogLevel::Trace` (`parafashion_log::logTrace`)**:
   - Replace public `logFileOnly(...)` with `logTrace(...)`, relying on `spdlog` sink level filters to separate console vs. file output.
4. **High-Frequency Repeated-String Logs → Enum-Only `StageLogger::logRateLimited(RateLimitKey)`**:
   - Configurable by **time interval** (`interval_seconds` / `--log-interval`) **or occurrence count** (`every_n` / `--log-every`).
   - **Algorithm + OpenGL errors**: 100% of rate-limited logs (6 algorithm keys + 8 OpenGL `glGetError()` keys) go through the single enum-only `StageLogger::logRateLimited(RateLimitKey)` API via `spdlog`.
   - No secondary free-form rate-limit API, `EmitFn` callback wrapper, or external `static RateLimiter` instances are needed.
5. **X11 `XErrorHandler` Isolated to Dedicated Lightweight Log File (No Rate Limiting)**:
   - Handled self-contained inside `src/xerror_limiter.cpp` with zero `spdlog` dependency and **no rate limiting** (since it writes to its own dedicated file rather than flooding console).
   - Reuses only the dependency-free timestamp/path helpers (`formatLineTimestamp`, `buildTimestampedLogFilePath`) from `param/rate_limiter.h` and `StageLogger::instance().logDir()`.
   - Writes lightweight timestamped `fprintf` + `fflush` lines directly to `<log_dir>/<yyyymmdd_HHMMSS>-X11.log` (falling back to `stderr` only if directory creation or file opening fails).
6. **Uniform Timestamp Prefix Across All Sinks**:
   - Every log line begins with `[YYYY-MM-DD HH:MM:SS.mmm]` regardless of sink:
     - **Console sink (`spdlog`)**: `[%Y-%m-%d %H:%M:%S.%e] [%n] [%^%l%$] %v`
     - **Stage file sink (`spdlog`)**: `[%Y-%m-%d %H:%M:%S.%e] [%l] %v`
     - **X11 dedicated file / `stderr` fallback**: `[YYYY-MM-DD HH:MM:SS.mmm] Ignoring Xlib error: ...`
7. **Per-Session Timestamped Log Filenames**:
   - Every log file created during an execution session (both `StageLogger` stage files and `X11`) uses the unified format:
     ```text
     <yyyymmdd_HHMMSS>-<component/stage>.log
     ```
   - Examples: `20261223_085800-X11.log`, `20261223_085800-runtime.log`, `20261223_085800-tracing.log`, `20261223_085800-parametrization.log`, `20261223_085800-export.log`.
   - The `<yyyymmdd_HHMMSS>` prefix is captured when the file is lazily created for the current session; repeated writes to the same component/stage within the same session reuse that file.
8. **Phased Delivery & Mandatory Independent Review Gate**:
   - Split into **Phase 1** and **Phase 2** (1 or more focused commits per phase); `xfield_tracer` (Phase 3) is deferred to a separate follow-up.
   - **After every phase**, a separate review agent performs an independent **code review** and **build/test verification** before moving on.

> **Note:** Per `AGENTS.md`, all edits under `lib/` are strictly limited to `lib/garment-flattening` (and `lib/xfield_tracer` in a future follow-up). No third-party libraries are touched.

---

## Architecture Overview

```mermaid
flowchart TD
    A["Call Sites"] --> B{"Log Category"}
    B -->|"General (Error / Warn / Info / Debug)"| C["parafashion_log::log*(msg)"]
    B -->|"High-freq, non-duplicate"| D["parafashion_log::logTrace(msg)"]
    B -->|"High-freq, repeated fixed string<br/>(Algorithm + OpenGL errors)"| E["StageLogger::logRateLimited(RateLimitKey)<br/>(interval_seconds OR every_n)"]
    B -->|"X11 XErrorHandler callback<br/>(Isolated in xerror_limiter.cpp, no rate limit)"| X["Lightweight fprintf + fflush<br/>(zero spdlog calls)"]
    C --> F["spdlog Dual Sinks<br/>Console: Debug (default)<br/>File: Trace (default)"]
    D --> F
    E --> F
    F --> G["&lt;log_dir&gt;/&lt;yyyymmdd_HHMMSS&gt;-&lt;stage&gt;.log<br/>+ stderr console"]
    X --> H["&lt;log_dir&gt;/&lt;yyyymmdd_HHMMSS&gt;-X11.log<br/>(fallback: stderr)"]
```

---

## Phased Execution Roadmap

| Phase | Status | Scope | Planned Commits | Mandatory Gate |
|---|---|---|---|---|
| **Phase 1** | **Done** | Core architecture, session filename format, uniform sink timestamps, `Debug`/`Trace` defaults, GL → `RateLimitKey`, X11 dedicated `<yyyymmdd_HHMMSS>-X11.log` writer (no rate limit), `logFileOnly` → `logTrace`, CLI level flags, unit tests | 1. `garment-flattening`: shared formatter & timestamp/path helpers, session filenames, uniform timestamps, `Debug` console default, `Gl*` `RateLimitKey`, `logFileOnly` → `logTrace`<br/>2. `parafashion`: update `myglwidget.cpp`, `xerror_limiter.cpp`, `apps/parafashion.cpp`, `logFileOnly` → `logTrace`, tests, submodule pointer | Independent Agent **Code Review + Build & Unit Tests** |
| **Phase 2** | **Done** | Unified `spdlog` migration of remaining raw `std::cout` / `std::cerr` / `printf` across `garment-flattening` and `parafashion` | 1. `garment-flattening`: migrate `src/param/*.cpp`, `include/param/export_pattern.h` (and utility/app files)<br/>2. `parafashion`: migrate `apps/`, `src/myglwidget.cpp` (preserving data-file `fprintf(F, ...)`), `include/*.h`, submodule pointer | Independent Agent **Code Review + Build & Unit Tests** |
| **Phase 3 (Deferred)** | **Pending** | `xfield_tracer` (`tracing/*.h`, ~249 `std::cout` calls) — not needed to implement now | Handled in a separate follow-up task | — |

---

## Proposed Changes

### Phase 1: Core Logging Architecture, Dedicated X11 File & Session Filenames

#### [MODIFY] `lib/garment-flattening/include/param/rate_limiter.h`
- Keep header completely free of `<spdlog/...>` dependencies.
- Add small dependency-free helpers in `namespace parafashion_log`:
  1. **`formatRateLimitedMessage`** — single source of truth for `(repeated N times...)`:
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
  2. **`formatSessionTimestamp()`** — formats local wall-clock time as `YYYYMMDD_HHMMSS` (thread-safe via `localtime_r` / `localtime_s`).
  3. **`formatLineTimestamp()`** — formats local wall-clock time as `YYYY-MM-DD HH:MM:SS.mmm` (matches `spdlog` sink timestamp format for X11's lightweight writer).
  4. **`buildTimestampedLogFilePath(log_dir, component_name)`** — normalizes `log_dir` and returns `<dir>/<YYYYMMDD_HHMMSS>-<component_name>.log` (e.g., `./logs/20261223_085800-X11.log`, `./logs/20261223_085800-tracing.log`).

#### [MODIFY] `lib/garment-flattening/include/param/stage_logger.h`
- Keep `<spdlog/...>` out of the header (Pimpl).
- Expand `enum class RateLimitKey` with the 8 OpenGL error keys:
  ```cpp
  enum class RateLimitKey {
      ClothSanitizingNan,
      BaryDecompFailed,
      BarySolveNumericalIssue,
      BarySolveNoConvergence,
      BarySolveInvalidInput,
      BarySolveFailed,
      GlInvalidEnum,
      GlInvalidValue,
      GlInvalidOperation,
      GlInvalidFramebufferOperation,
      GlOutOfMemory,
      GlStackUnderflow,
      GlStackOverflow,
      GlUnknownError
  };
  ```
- Keep `StageLogger::logRateLimited(RateLimitKey)` strictly enum-only.
- Remove public `StageLogger::logFileOnly` and `parafashion_log::logFileOnly` after migrating all call sites to `logTrace`.

#### [MODIFY] `lib/garment-flattening/src/param/stage_logger.cpp`
- **Default log levels**:
  - Change default `console_level_` from `LogLevel::Warn` to **`LogLevel::Debug`** (in both `Impl()` and `resetForTests()`).
  - Keep default `file_level_` as **`LogLevel::Trace`**.
- **Uniform timestamp prefix across sinks**:
  - Update `initConsoleSinkLocked()` pattern from `"[%n] [%^%l%$] %v"` to `"[%Y-%m-%d %H:%M:%S.%e] [%n] [%^%l%$] %v"` so console output matches the `[YYYY-MM-DD HH:MM:SS.mmm]` prefix used by file sinks and X11.
- **Session-timestamped filenames (`<yyyymmdd_HHMMSS>-<stage>.log`)**:
  - Store `std::string file_path;` inside `Impl::StageEntry`.
  - In `getOrCreateEntryLocked(Stage stage)`: generate `entry.file_path = buildTimestampedLogFilePath(log_dir_, stageName(stage))` when the stage log file is lazily created for the current session, and open `basic_file_sink_mt(entry.file_path, /*truncate=*/false)`.
  - In `StageLogger::logFilePath(Stage stage)` and `currentLogFilePath()`: return cached `entry.file_path` if that stage already opened a file in the current session; otherwise return `buildTimestampedLogFilePath(log_dir_, stageName(stage))`.
- **Rate-limit formatter & `Gl*` entries**:
  - Register the 8 `Gl*` keys in `rateLimitEntry(RateLimitKey)` with `LogLevel::Warn`.
  - Replace `Impl::formatRateLimitedSummary(...)` with `formatRateLimitedMessage(..., /*include_total=*/true)` in both `StageLogger::logRateLimited` and `Impl::flushLimiterLocked`.
- **Stage banners**: Keep internal `=== Stage start/end ===` banners on `file_only_logger` (at `LogLevel::Info`), while removing the public `logFileOnly` API.

#### [MODIFY] `src/myglwidget.cpp`
- In `MyGLWidget::paintGL()`, remove `static parafashion_log::RateLimiter glErrorLimiter`, manual `RateLimitConfig` setup (`cfg.every_n = 0`), and manual formatting.
- Map `GLenum` to `parafashion_log::RateLimitKey::Gl*` and call `parafashion_log::logRateLimited(key)`.

#### [MODIFY] `include/xerror_limiter.h` & `src/xerror_limiter.cpp`
- Remove `RateLimiter` usage completely (no rate limiting needed since X11 writes to its own dedicated file).
- Keep zero `<spdlog/...>` dependency.
- Add a lightweight RAII session file manager (`X11SessionLogFile`, guarded by its own `std::mutex`, independent of `StageLogger`'s mutex):
  - Queries `log_dir = StageLogger::instance().logDir()`.
  - On first X11 error in the session (or if `log_dir` changed during tests), recursively ensures `log_dir` exists via POSIX `mkdir`, builds `<log_dir>/<yyyymmdd_HHMMSS>-X11.log` via `buildTimestampedLogFilePath(log_dir, "X11")`, and opens it with `std::fopen(path.c_str(), "a")`.
  - Keeps the `FILE*` open for the session and closes it cleanly in its destructor.
  - Falls back to `stderr` **only** if directory creation or `fopen` fails (normal operation writes only to `<yyyymmdd_HHMMSS>-X11.log`).
- On every X11 error callback, write directly:
  ```cpp
  const std::string ts = parafashion_log::formatLineTimestamp();
  std::fprintf(out, "[%s] Ignoring Xlib error: error code %d request code %d\n",
               ts.c_str(), error_code, request_code);
  std::fflush(out);
  ```
- Expose small test helpers (`HandleXErrorForTests(int error_code, int request_code)`, `ResetXErrorLimiterForTests()`, `XErrorLogFilePath()`) so unit tests can directly verify `<temp_dir>/<yyyymmdd_HHMMSS>-X11.log` creation, every-event logging, and `stderr` fallback without needing an X server.

#### [MODIFY] `apps/parafashion.cpp`
- Add CLI flags:
  - `--log-console-level <level>` / `--log-console-level=<level>`
  - `--log-file-level <level>` / `--log-file-level=<level>`
- Validate with `parafashion_log::parseLogLevel(...)` and apply via `StageLogger::instance().setConsoleLevel(...)` / `setFileLevel(...)`.
- Update `Usage` message.

#### [MODIFY] Phase 1: Migrate `logFileOnly` → `logTrace`
- `include/parafashion.h` (lines 387, 427, 439, 451)
- `include/parametrizer.h` (line 375)
- `include/svg_exporter.h` (lines 66, 70, 71, 79)
- `lib/garment-flattening/src/param/multi_patch_param.cpp` (line 129)
- `lib/garment-flattening/src/param/metrics.cpp` (lines 130–214: per-seam details → `logTrace`; deduplicate final summary lines into `logInfo`)

#### [MODIFY] `tests/test_stage_logger.cpp` & `CMakeLists.txt`
- Include `src/xerror_limiter.cpp` (with `${CMAKE_DL_LIBS}`) in `test_stage_logger` (or a dedicated CTest target) to test X11 file logging directly.
- Verify:
  - Default `consoleLevel() == LogLevel::Debug` and `fileLevel() == LogLevel::Trace`.
  - `formatRateLimitedMessage` (0 suppressed, `include_total = false`, `include_total = true`).
  - `formatSessionTimestamp`, `formatLineTimestamp`, and `buildTimestampedLogFilePath` format (`YYYYMMDD_HHMMSS-<component>.log`).
  - All 14 `RateLimitKey` entries (6 algorithm + 8 `Gl*`).
  - `logTrace` filtered out when `file_level = Info` and kept when `file_level = Trace`.
  - Console sink output (`stderr` capture) starts with `[YYYY-MM-DD HH:MM:SS.mmm] ` matching file sinks and X11.
  - Session filename creation: actual file on disk matches `<temp_dir>/<YYYYMMDD_HHMMSS>-<stage>.log` and `logger.logFilePath(stage)` matches it; a new session across a 1-second boundary creates a new timestamped file.
  - X11 handler creates `<temp_dir>/<YYYYMMDD_HHMMSS>-X11.log` with timestamped lines, records every X11 error without rate limiting, reuses the same session file across multiple calls, and falls back safely to `stderr` on unwritable directories.

---

### Phase 2: Migrate Remaining Raw Prints (`std::cout` / `std::cerr` / `printf`) to `spdlog`

#### Level Mapping Guidelines
| Original Print Category | Target `parafashion_log` Level |
|---|---|
| Unrecoverable / operation errors (`Error Loading Mesh`, `ERROR: non matching sizes`, `AntTweakBar initialization failed`) | `logError(...)` |
| Warnings (`WARNING ONLY ONE FRAME DEFINED`, `Warning: failed to set physical mm dimensions`) | `logWarn(...)` |
| Major lifecycle & timing summaries (`Loading Deformed Mesh`, `TRACING`, `Time Parametrize`, `SVG Canvas Width`, `Saving:...`) | `logInfo(...)` |
| Moderate diagnostic / verbose state dumps (`#ifdef LOCALGLOBAL_VERBOSE`, `Done MultiP`, `Added N features`, `There are N seams`) | `logDebug(...)` |
| High-frequency per-element / per-iteration variable logs | `logTrace(...)` |
| High-frequency repeated fixed errors | `logRateLimited(RateLimitKey::...)` |
| **Exceptions kept untouched** | Data file writers (`fprintf(F, ...)` in `src/myglwidget.cpp:582-617`), CLI arg parse / `Usage:` errors before logger init in `apps/parafashion.cpp`, and X11 lightweight `fprintf` in `src/xerror_limiter.cpp` |

#### Files to Migrate in Phase 2
- **`lib/garment-flattening`**:
  - `src/param/bary_optimizer.cpp` (~36 prints)
  - `src/param/multi_patch_param.cpp` (~10 prints)
  - `src/param/dart.cpp` (~7 prints)
  - `src/param/param_utils.cpp` (~6 prints)
  - `src/param/cloth_param.cpp` (~3 prints)
  - `src/param/metrics.cpp` (remaining `std::cout` at line 222)
  - `include/param/export_pattern.h` (1 print)
  - Standalone utility/app files (`src/surface_net.cpp`, `include/cut_utils.h`, `include/mccartney.h`, `app/*.cpp`) as appropriate without breaking standalone builds.
- **`parafashion`**:
  - `apps/parafashion.cpp`, `apps/param.cpp`
  - `src/myglwidget.cpp` (~20 `std::cout`, preserving `fprintf(F, ...)` file export)
  - `include/parafashion.h` (~11 prints)
  - `include/parametrizer.h` (~5 prints)
  - `include/field_computation.h` (~2 prints)
  - `include/svg_exporter.h` (~2 prints)
  - `include/animation_manager.h` (~7 prints)

---

## Verification & Independent Review Plan

### Mandatory Per-Phase Workflow
For **each** phase (Phase 1 and Phase 2):
1. Implement the phase changes and create clean, scoped git commits (in `garment-flattening` first, then updating `parafashion` and its submodule pointer).
2. Run local build & automated tests.
3. **Invoke an independent review agent** to:
   - Conduct a thorough code review of the phase's git diff (`AGENTS.md` compliance, thread safety / mutex ordering, X11 callback safety, filename format, level classification, and absence of unintended regressions).
   - Independently build and run the test suite and report pass/fail and any review findings.
4. Fix any review findings and re-verify before proceeding to the next phase.

### Automated Build & Test Commands
1. Build and run `test_stage_logger` in Docker (or local CMake build):
   ```bash
   cmake --build /app/build --target test_stage_logger && ctest --test-dir /app/build -R test_stage_logger --output-on-failure
   ```
2. Build `woven_param` and `parafashion`:
   ```bash
   cmake --build /app/build --target woven_param parafashion
   ```
3. Audit checks per phase:
   - Verify `rate_limiter.h`, `stage_logger.h`, and `xerror_limiter.cpp` contain zero `<spdlog/...>` includes.
   - Verify `StageLogger::logRateLimited` stays strictly enum-only (`RateLimitKey`).
   - Verify `xerror_limiter.cpp` writes directly to `<log_dir>/<yyyymmdd_HHMMSS>-X11.log` without `RateLimiter` and falls back to `stderr` if open fails.
   - After Phase 2, grep `parafashion` (`src/`, `include/`, `apps/`) and `lib/garment-flattening` (`src/param/`, `include/param/`) to confirm no stray `std::cout`/`std::cerr`/`printf`/`fprintf` remain outside documented exceptions.

### Manual Verification
- Run twice across >= 1s and confirm each session generates new `<yyyymmdd_HHMMSS>-<stage>.log` and `<yyyymmdd_HHMMSS>-X11.log` files under `--log-dir`.
- Confirm every log line starts with `[YYYY-MM-DD HH:MM:SS.mmm] ` across console, stage log files, and X11 log file / `stderr` fallback.
- Confirm default console shows `Debug`/`Info`/`Warn`/`Error` while `Trace` appears only in log files, and `--log-console-level trace` surfaces `Trace` on console.
- Confirm `--log-interval` and `--log-every` throttle all algorithm and OpenGL repeated errors consistently via `StageLogger::logRateLimited(RateLimitKey)`.

---

## Execution Log

### Status Summary

| Phase | Status | Commits | Independent Review & Verification |
|---|---|---|---|
| **Phase 1** | Completed | `garment-flattening`: `b58d9e2`<br/>`parafashion`: `94e40ee`, `a5d480f` (review fixes) | **PASS_WITH_MINOR** → all 4 minor findings fixed in `a5d480f` and re-verified (**PASS**). C++14, C++11, and ASan+UBSan (`-Wall -Wextra -Werror`) all passed. |
| **Phase 2** | Completed | `garment-flattening`: `6dce7e1`<br/>`parafashion`: `a2c3d8f` | **PASS** (zero blockers). C++14, C++11, ASan+UBSan `test_stage_logger`, and `test_unit_scale` all passed with `-Wall -Wextra -Werror`. |
| **Phase 3 (`xfield_tracer`)** | Deferred (Not Migrated) | — | Intentionally left untouched for now; `std::cout` logs are mostly gated behind `DebugMsg` (default `false` in normal runs), so console output is not flooded. |

### Detailed Record

#### Phase 1 — Core Logging Architecture, Dedicated X11 File & Session Filenames
- **`lib/garment-flattening` (`b58d9e2`)**:
  - Added dependency-free `normalizeLogDirPath`, `formatSessionTimestamp`, `formatLineTimestamp`, `buildTimestampedLogFilePath`, and `formatRateLimitedMessage` in `include/param/rate_limiter.h` (zero `<spdlog/...>` headers).
  - Expanded `RateLimitKey` with 8 OpenGL keys (`GlInvalidEnum`..`GlUnknownError`), kept `StageLogger::logRateLimited(RateLimitKey)` strictly enum-only, and removed public `logFileOnly`.
  - Updated `StageLogger` (`src/param/stage_logger.cpp`): console default changed to `LogLevel::Debug`, file default kept at `LogLevel::Trace`, console sink pattern updated to `[%Y-%m-%d %H:%M:%S.%e] [%n] [%^%l%$] %v`, stage files created lazily as `<log_dir>/<YYYYMMDD_HHMMSS>-<stage>.log`, and rate-limit summary formatting unified on `formatRateLimitedMessage`.
  - Migrated `logFileOnly` calls in `src/param/multi_patch_param.cpp` and `src/param/metrics.cpp` to `logTrace` (and deduplicated final seam summaries in `metrics.cpp` into `logInfo`).
- **`parafashion` (`94e40ee`, `a5d480f`)**:
  - Replaced local `glErrorLimiter` in `src/myglwidget.cpp` with enum-only `parafashion_log::logRateLimited(RateLimitKey::Gl*)`.
  - Rewrote `src/xerror_limiter.cpp` (zero `spdlog`, zero `RateLimiter`) to write lightweight timestamped lines directly into `<log_dir>/<YYYYMMDD_HHMMSS>-X11.log` with recursive directory creation, single timestamp capture under lock, and fallback to `stderr` only if opening fails.
  - Added `--log-console-level` / `--log-file-level` CLI flags (with explicit missing-value error guards) in `apps/parafashion.cpp`.
  - Migrated `logFileOnly` calls in `include/parafashion.h`, `include/parametrizer.h`, and `include/svg_exporter.h` to `logTrace`.
  - Synced `CMakeLists.txt` and `Parafashion.pro` with `src/xerror_limiter.cpp`, `include/xerror_limiter.h`, and `-ldl`.
  - Expanded `tests/test_stage_logger.cpp` to cover `formatRateLimitedMessage`, timestamp/filename helpers, `Debug`/`Trace` defaults, uniform console/file/X11 timestamps, all 14 `RateLimitKey` entries, console rate-limit flush summaries, multi-session distinct timestamped files, and X11 dedicated file + `stderr` fallback.

#### Phase 2 — Unified `spdlog` Migration of Remaining Raw Prints
- **`lib/garment-flattening` (`6dce7e1`)**:
  - Migrated all active `std::cout`/`printf` calls in `src/param/bary_optimizer.cpp`, `src/param/cloth_param.cpp`, `src/param/dart.cpp`, `src/param/metrics.cpp`, `src/param/multi_patch_param.cpp`, `src/param/param_utils.cpp`, and `include/param/export_pattern.h` to `parafashion_log::logError` / `logWarn` / `logInfo` / `logDebug` / `logTrace`.
- **`parafashion` (`a2c3d8f`)**:
  - Migrated all active `std::cout`/`std::cerr`/`printf` calls in `apps/parafashion.cpp`, `apps/param.cpp`, `src/myglwidget.cpp`, `include/animation_manager.h`, `include/field_computation.h`, `include/parafashion.h`, `include/parametrizer.h`, and `include/svg_exporter.h` to `parafashion_log`.
  - Preserved documented exceptions only: data-file writers (`fprintf(F, ...)` in `src/myglwidget.cpp`), pre-init CLI argument errors / `Usage:` (`apps/parafashion.cpp`), and X11 lightweight file writer (`src/xerror_limiter.cpp`).

#### Phase 3 (Deferred / Not Migrated) — `lib/xfield_tracer`
- **Status**: `lib/xfield_tracer` has **not** been migrated to `spdlog` and is intentionally left untouched at this stage to avoid unnecessary large changes to the tracing library.
- **Default Behavior (`DebugMsg` disabled by default)**:
  - Although `lib/xfield_tracer/tracing/*.h` contains ~249 `std::cout` statements, nearly all of them are guarded behind `if (DebugMsg)` flags that default to `false` (e.g., `VertexFieldGraph::InitGraph(bool _DebugMsg=false)` and helpers in `graph_query.h` / `patch_manager.h`).
  - Even where `PreProcessMesh(MeshType &mesh, bool DebugMsg=true)` defaults its parameter to `true`, `parafashion` explicitly invokes `PreProcessMesh(half_def_mesh, false)` (`include/parafashion.h:761,772`) and `VGraph.InitGraph(false)` / `DebugMSG = false`.
- **Observed Runtime Output**:
  - In a full interactive pipeline run on `data/wet/wet.obj` (`Symmetrize Deformed` → `Compute Field` → `Trace Paths` → `Parametrize Deformed` → `Color Patch`), `lib/xfield_tracer` did **not** flood the console: only **1 unguarded line** (`Retrieved 55 paths`, from `lib/xfield_tracer/tracing/patch_tracer.h:290`) was printed to `stdout`.
  - Note: Any output from `lib/xfield_tracer` (including verbose logs if `DebugMsg` is manually turned on) goes directly to `stdout` without `StageLogger` timestamps or per-stage log file capture.
- **When to Revisit**: Only schedule Phase 3 if `DebugMsg` needs to be enabled frequently during debugging or if strict zero-`stdout` `spdlog` uniformity across all submodules is later required.

#### Verification Notes
- Full CMake + Ninja zero-flag builds (Qt5, OpenGL, GLUT, BLAS/LAPACK, libigl, vcglib, AntTweakBar, spdlog/fmt):
  - **Native Ubuntu 24.04 (GCC 13)** clean build with nested `lib/garment-flattening/lib/json` deinitialized (`[538/538]`): `test_stage_logger`, `test_unit_scale`, `woven_param`, `parafashion`, and `param` built cleanly; `ctest -R "test_stage_logger|test_unit_scale" --output-on-failure` **passed (2/2)**.
  - **Docker (`Dockerfile`, Ubuntu 22.04, GCC 11.4.0, pinned `libspdlog-dev=1:1.9.2+ds-0.2`, `libfmt-dev=8.1.1+ds1-2`)**: `docker build` succeeded with zero changes to `Dockerfile`/`docker-compose.yml`; in-container zero-flag CMake build, `ctest` (**2/2**), and CLI smoke tests all passed.
  - CLI smoke tests on built `parafashion` binary verified updated `Usage:`, missing-value guard (`--log-console-level`), and invalid-level rejection (`--log-file-level=bogus`).
- **Live GUI interactive verification** (`Xvfb` + `xdotool` on `data/wet/wet.obj`):
  - Main Qt5/OpenGL window launched cleanly and responded to clicking `Symmetrize Deformed` → `Compute Field` → `Trace Paths` → `Parametrize Deformed` → `Color Patch` with zero crashes.
  - Verified lazy per-session log files (`<YYYYMMDD_HHMMSS>-runtime.log`, `<YYYYMMDD_HHMMSS>-tracing.log`, `<YYYYMMDD_HHMMSS>-parametrization.log`), uniform `[YYYY-MM-DD HH:MM:SS.mmm]` timestamps across `stderr` console (14 lines) and stage files (`Trace` preserved only in files), and `stdout` containing only the single unmigrated `xfield_tracer` line (`Retrieved 55 paths`).
- Additional standalone compiler & sanitizer checks against `spdlog v1.9.2`:
  - `test_stage_logger` (C++14, C++11, and ASan+UBSan with `-Wall -Wextra -Werror -pthread`): **All stage_logger tests passed.**
  - `test_unit_scale` (C++11 / C++14 with `-Wall -Wextra -Werror`): **All unit_scale tests passed.**
  - Header hygiene & raw-print audit: zero `<spdlog/...>` includes in `rate_limiter.h`, `stage_logger.h`, `xerror_limiter.h`, `xerror_limiter.cpp`; zero `logFileOnly` references in code; zero stray raw console prints in migrated scopes.

#### Build Reproducibility & Eliminated Workarounds
To guarantee reproducible builds across Ubuntu 22.04 (Docker / GCC 11) and Ubuntu 24.04+ (GCC 13+) with zero manual CLI flags and zero edits to third-party libraries under `lib/`:
1. **GCC 13+ `<cstdint>` compatibility in CMake** (`CMakeLists.txt` & `lib/garment-flattening/CMakeLists.txt`):
   - Automatically appends `-include cstdint` to `CMAKE_CXX_FLAGS` on GNU/Clang compilers (C++ sources only, leaving C sources such as `lib/glew-cmake/src/glew.c` untouched) so unmodified `lib/libigl/include/igl/file_utils.{h,cpp}` compiles cleanly without manual `-DCMAKE_CXX_FLAGS`.
2. **`lib/json` subdirectory ordering** (`CMakeLists.txt`):
   - Moved `if (NOT TARGET nlohmann_json) add_subdirectory(lib/json) endif()` **before** `add_subdirectory(lib/garment-flattening)` so `garment-flattening` reuses the top-level `nlohmann_json` target instead of requiring a duplicate nested `lib/garment-flattening/lib/json` submodule checkout.
3. **Ubuntu 22.04 / 24.04 prerequisites documented** (`README.md`):
   - Replaced obsolete `qt5-default` with the full `apt-get` dependency list (Qt5 Widgets/OpenGL/Svg, OpenGL/GLUT, BLAS/LAPACK, X11 headers, `libspdlog-dev`, `libfmt-dev`) and standard `cmake` / `ctest` commands.
4. **Submodule push ordering**:
   - Always push `FireWolf-Log/garment-flattening` before pushing `FireWolf-Log/parafashion` so the `lib/garment-flattening` gitlink commit is resolvable on fresh clones.

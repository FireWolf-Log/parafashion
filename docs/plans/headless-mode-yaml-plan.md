# Headless Mode (YAML Config) Plan

**Status:** Pending (not doing currently)

## Purpose

Add a headless CLI mode that accepts configuration and parameters from a YAML file so AI agents (and automated scripts/CI) can run and test the Parafashion pipeline without requiring UI access (Qt/OpenGL/AntTweakBar).

## Why Deferred

Currently out of scope; documented here as a future enhancement for headless testing by AI agents when no display or GUI is available.

## Proposed Approach

1. **Decouple pipeline execution from UI**
   - Extract the core execution flow (mesh loading, parameter setup, flattening/tracing pipeline, and output export) out of `MyGLWidget` (`src/myglwidget.cpp`) into a headless-callable runner without Qt/OpenGL/AntTweakBar dependencies.
   - Keep `MyGLWidget` calling the same runner so GUI and headless modes share one code path.

2. **Add YAML config loading**
   - Add a lightweight YAML parser dependency (or confirm whether converting/mapping to the existing JSON config structure is preferred to avoid adding a dependency).
   - Define a YAML schema covering:
     - Input mesh path(s) and texture/mask paths (if applicable).
     - Pipeline parameters currently exposed in the left panel (see [`docs/left-panel-parameters.md`](../left-panel-parameters.md)).
     - **`stages`**: an array of strings specifying which garment-flattening stage(s) to execute in order, mimicking the UI button clicks (e.g., running individual stages or a full sequence).
     - Output directory and artifact options (SVG/OBJ/logs).
   - Example snippet:
     ```yaml
     input: path/to/mesh.obj
     output_dir: path/to/out
     stages:
       - <stage_name_1>
       - <stage_name_2>
     params:
       # left-panel parameters
     ```
   - Validate required keys and fail with clear non-zero exit codes on invalid config or missing files.
   - Add an example config under `configs/` (e.g., `configs/headless_example.yaml`).

3. **Add headless CLI option / target**
   - Either add a `--headless --config <path.yaml>` flag in [`apps/parafashion.cpp`](../../apps/parafashion.cpp) (bypassing Qt window initialization) or add a dedicated CLI target in [`CMakeLists.txt`](../../CMakeLists.txt).
   - Prefer a dedicated headless executable if linking without Qt5 Widgets/OpenGL/GLUT simplifies running in environments without a display server.

4. **Logging and verification**
   - Reuse existing `stage_logger` / `spdlog` output so agents can inspect progress and failure points from stdout/log files.
   - Add a smoke test (via CTest in `CMakeLists.txt`) running the headless mode against a small test mesh and YAML config, asserting exit code 0 and expected output files.

## Acceptance Criteria (when implemented)

- Runs end-to-end on a sample mesh using only `--config <file.yaml>` with no X11/display server required.
- Returns exit code `0` on success and non-zero with a clear error message on invalid config or pipeline failure.
- Produces deterministic output files and logs that an AI agent can inspect.
- GUI behavior remains unchanged.

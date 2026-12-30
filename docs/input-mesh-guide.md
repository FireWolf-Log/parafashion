# Input Mesh Requirements & Recommendations for Parafashion

This document describes what **Parafashion** (*"Computational Pattern Making from 3D Garment Models"*, Pietroni et al., SIGGRAPH 2022) expects from an input 3D garment mesh.

It is divided into two parts:
1. **Part 1 — Original Upstream Codebase** (`nicopietroni/parafashion` @ `99b5538`, with upstream `garment-flattening` @ `2fd182e` and `xfield_tracer` @ `1d3097b`).
2. **Part 2 — Changes Introduced by Your Modifications** across `main` (`58ae7c8`), the current branch `feat/unit-handling` (`c52657f`), the `textured-patterns` branch (`5961846`), the forked `lib/garment-flattening` / `lib/xfield_tracer` submodules, and `.agents/skills/mesh-prep`.

Throughout this guide, **Requirements** refer to behavior enforced or assumed directly by the source code and paper, while **Recommendations** refer to practical geometry-processing heuristics that yield stable cross-fields, clean seam tracing, and accurate 2D sewing patterns.

---

## Part 1: Original Upstream Codebase (`nicopietroni/parafashion`)

### 1.1 File Formats & CLI Input
- **Supported formats:** `.obj`, `.ply`, and `.off` (via `TraceMesh::LoadMesh` in `lib/xfield_tracer/tracing/mesh_type.h`; `.obj` and `.ply` are documented in `README.md`).
- **Command-line inputs:** `./parafashion <deformed_mesh> [reference_mesh] [frames_txt]`.
- **OBJ loader strictness (upstream):** `LoadMesh` rejected any `.obj` whose VCG importer return code was not `0` or `5` (`if ((err != 0) && (err != 5)) return false;`), which could fail on non-critical `.mtl` or texture warnings.

### 1.2 Surface Type & Manifold Topology (Required)
- **Single-layer garment shell (not a body scan or thickened solid):** The input must represent the garment surface itself (an open thin shell), not a combined body+garment scan or a solidified thick mesh.
- **Manifold triangle mesh with valid openings:**
  - The paper explicitly assumes *"a manifold input garment mesh with well shaped triangles"* (Sec. 3.2) and separates non-manifold inputs into manifold parts (Sec. 6).
  - Open garment boundaries (collars, sleeves/cuffs, hems, waistlines, ankle openings) are valid and expected — **do not** blindly cap/close them.
  - Must contain **100% triangles** (no quads or n-gons), **0 non-manifold edges** (`> 2` incident faces), **0 bow-tie / non-manifold vertices**, **0 loose vertices or wire edges**, **0 exact duplicate faces**, and **consistent outward face winding**.
- **No accidental holes or unwelded seams:**
  - `ClothParam` checks `igl::boundary_loop(F, bnds)` and expects each traced patch to be a single topological disk (`bnds.size() == 1`).
  - VCG's `RemoveDuplicateVertex` only welds exact coincident vertices — even micron-scale gaps (e.g. an unwelded scan cap or floating island `5–20 µm` apart) remain disconnected components with extra boundary loops and self-overlapping faces.

### 1.3 Coordinate System & Orientation (Required — Hard-Coded)
- **`+Y` Up (Vertical Grain Axis):** `lib/garment-flattening/src/param/cloth_param.cpp` hard-codes `(0, 1, 0)` as the 3D vertical grain direction in `rotationVote(V_3d_, V_2d_, F_, (0, 1, 0), (0, 1, 0))` on initialization and every flattening iteration.
- **`+Z` Front:** `src/myglwidget.cpp` places the OpenGL camera at `(0, 0, 3.5)` looking at `(0, 0, 0)` with up vector `(0, 1, 0)` and turntable rotation around `+Y`.
- **Blender export impact:** Blender uses `Z`-up and `-Y`-forward. Exporting without axis conversion lays the garment flat and aligns fabric grain front-to-back instead of vertically along the garment. Use `up_axis='Y'`, `forward_axis='NEGATIVE_Z'` (mapping `(x, y, z) -> (x, z, -y)`), with transforms applied (`scale = (1, 1, 1)`, no negative scale).

### 1.4 Bilateral Symmetry Across `X = 0` (Required in Upstream)
- **Hard-coded symmetry plane:** `include/symmetrizer.h` defines `SymmetryPlane()` as origin `(0, 0, 0)` with normal `(1, 0, 0)` (the `X = 0` YZ plane).
- **Mandatory half-mesh slicing & mirroring:** Upstream `BatchProcess()` always calls `MakeMeshSymmetric()` → `SymmetrizeMesh()`, which slices the mesh on `X = 0` (`RefineMesh` with tolerance `1e-4`), **deletes the `-X` side, keeps `+X`**, and mirrors `+X` across `X = 0` (`alpha = 1e-5`).
- **Centering interaction:** On load, `MyGLWidget` calls `MoveCenterOnZero()`, translating the bounding-box center `(min + max) / 2` to `(0, 0, 0)`. If the input is asymmetric in `X`, `MoveCenterOnZero()` shifts the true anatomical midline away from `X = 0`, causing `SymmetrizeMesh` to slice off-center.
- **Recommendation:** Align the garment's true midline to `X = 0` with symmetric left/right X extents. Having a clean edge loop already lying on `X = 0` avoids `RefineMesh` slicing across triangles and introducing sliver faces along the centerline.

### 1.5 Physical Scale & Units (Required in Upstream for Accurate SVG)
- **Hard-coded meters-to-millimeters conversion:** Upstream `DoGenerateSVG()` in `src/myglwidget.cpp` hardcoded `float scale = 1000;` with fixed millimeter SVG parameters in `include/svg_exporter.h` (`penwidth = 2`, `boundSize = 15`, `fontsize = 7`), assuming **1 mesh unit = 1 meter** (matching `data/wet_cedric/wet_input.ply`, height `~1.35 m`).
- Models in centimeters or millimeters produced 10× or 1000× oversized SVGs, and upstream `SvgExporter` computed canvas bounds from outlines only (clipping outer seam allowances and labels).

### 1.6 Triangle Quality & Numerical Stability (Recommended / High Impact)
Upstream code is sensitive to degenerate and skinny triangles in several places:
- **`move3Dto2D()` (`param_utils.cpp`):** Calls `std::acos((r0*r0 + r1*r1 - r2*r2) / (2*r0*r1))` without clamping to `[-1, 1]`, so nearly degenerate angles (`~0°` or `~180°`) can produce `NaN`.
- **`barycentricCoords()` (`param_utils.cpp`):** Upstream computed `d00`, `d01`, `d11`, `denom` in 32-bit `float` with no zero-denominator guard, risking `NaN` on tiny/sliver faces.
- **`computeRotation()` (`param_utils.cpp`):** Upstream used a 3D Rodrigues cross-product formula that failed when `from == -to` (`1 + c == 0`).
- **Curvature-guided cross-field (`smooth_field_directional.h`):** Uses 3-ring `igl::principal_curvature`. Extreme edge-length ratios (e.g., `> 100×`) and sliver triangles (`< 10°`) create noisy principal directions and unstable seam paths.
- **Recommendations (referencing `data/wet_cedric/wet_input.ply`):**
  - Eliminate zero-area / degenerate faces and minimize triangles with interior angles `< 10°` (ideally `>= 15°–20°`, median `~45°–50°`).
  - Keep edge lengths reasonably uniform (e.g., `max / min <= 10×` if remeshing).

### 1.7 Mesh Resolution / Face Count (Performance Recommendation)
- **No hard import limit:** The paper mentions ~3,000 triangles for real-time interactive editing as a performance observation, not a loader cap.
- **Practical sweet spot:** `TracePatch` repeatedly calls `ClothParam` inside its inner quality loop (`MeshArapQuality`).
  - Fast interactive iteration: **~3,000 – 6,000 triangles** (cf. `data/wet/wet.obj`: 2,274 tris).
  - Detailed full garments (e.g., bodysuits/wetsuits): **~8,000 – 15,000 triangles** (cf. `data/wet_cedric/wet_input.ply`: 12,586 tris).
  - Above **~20,000 – 25,000 triangles**, patch tracing and flattening become noticeably slower.

### 1.8 Multi-Pose & Animation Inputs (Required When Used)
- When passing a reference mesh (`argv[2]`) or animation frames (`argv[3]`):
  - `SymmetrizeDeformation::RigidAlign` and `SymmetrizationStep` assert `Template.vert.size() == Deformed.vert.size()`.
  - All target poses must share **identical vertex count, vertex ordering, and face connectivity** (full correspondence). Do not apply topology-changing edits to only one pose.

### 1.9 Textures (Upstream Limitations)
- Upstream only looked for `<meshDir>/txt.png` (and threw `std::out_of_range` if the mesh path had no `/`).
- Textures were uploaded without vertical flipping (`QImage` top-down vs. OpenGL/OBJ bottom-left UV origin) and assumed `GL_BGRA_EXT`, causing vertical inversion and channel corruption on 24-bit RGB/indexed PNGs.
- Source textures were **not** transferred onto flattened 2D patterns or embedded in SVG exports.

---

## Part 2: Changes from Your Modifications

Your fork introduces targeted changes across `main`, the current branch `feat/unit-handling`, the `textured-patterns` branch, editable submodules, and the repo's `mesh-prep` skill. Below is the exact delta relative to Part 1.

### 2.1 Quick Delta Summary

| Area | Upstream (`99b5538`) | After Your Modifications | Where Implemented |
|---|---|---|---|
| **Symmetry (`X = 0`)** | Mandatory (`+X` kept & mirrored) | **Optional** via **`Symmetric Model`** checkbox (still default `[x]`) | `main` (`a2002a3`, `e5381e9`) |
| **Input Units & SVG Scale** | Hardcoded meters (`1000×`), clipped canvas, 72 DPI pt-to-mm mismatch | Explicit **`Model Unit`** combobox (**`mm` / `cm` / `m`**, default `m`), auto-margins, **unified 1:1 mm** physical SVG | `feat/unit-handling` (`a55f611`, `f427f93`, `c52657f`) *(replaces `main`'s `e8182bf` bbox heuristic)* |
| **Texture Loading (3D View)** | `<dir>/txt.png` only; vertically flipped; `GL_BGRA_EXT` bug | `<dir>/txt.png` **or** OBJ `.mtl` (`map_Kd`), bottom-left UV flip fixed, RGBA8888 upload | `main` (`74bca07`) |
| **Textured 2D Patterns & SVG** | Not supported | Supported (single texture per model); normal-aware single-chart live preview + per-pixel 3D re-projected SVG/PNG export; skips degenerate source faces cleanly (see [`texture-transfer.md`](texture-transfer.md)) | `textured-patterns` + Issue #2 fix + `lib/xfield_tracer` (`feat/txt-load`, `307883f`) |
| **Sliver / `NaN` Stability** | `float` barycentrics, unstable 3D rotation, no zero-area filter | `double` barycentrics (`denom < 1e-12` guard), 2D `atan2` rotation, `rotationVote` skips `area <= 1e-5` / `NaN`, true-distance LSCM pin | `FireWolf-Log/garment-flattening` (`main` @ `e28ef9d`, esp. `8d44f44`, `90106b6`) *(note submodule pin below)* |
| **OBJ Loader Warnings** | Rejects any `err` not in `{0, 5}` | Tolerates non-critical warnings via `ErrorCritical(err)` | `lib/xfield_tracer` (`feat/txt-load`, `307883f`) |
| **Mesh Prep Policy** | Paper suggests uniform remeshing | **Conservative local repair first** (edge flips, preserve resolution & UVs); remesh only when explicitly opted in | `main` (`.agents/skills/mesh-prep`) |
| **Up Axis (`+Y`) & Front (`+Z`)** | Hard-coded (`+Y` grain, `+Z` front) | **Unchanged** — still required | `cloth_param.cpp`, `myglwidget.cpp` |
| **Single-Shell Manifold / 1-Boundary Patches** | Required | **Unchanged** — still required | `cloth_param.cpp`, `parametrizer.h` |

---

### 2.2 Detailed Changes by Area

#### A. Bilateral Symmetry Is Now Optional (`main` & `feat/unit-handling`)
- **Files:** `include/parafashion.h` (`symmetric_model`), `src/myglwidget.cpp` (`Symmetric Model` checkbox).
- **What changed:**
  - Unchecking **`Symmetric Model`** bypasses `SymmetrizeDeformedMesh`, skips `X = 0` slicing/mirroring, and processes the full mesh directly (also disables `Remove Along Symmetry`).
- **Updated requirement / recommendation:**
  - **Asymmetric mode (`[-]`):** Pre-symmetrizing across `X = 0` is **no longer required**. Suitable for gloves, asymmetric garments, or preserving asymmetric body fit. Because the full mesh is traced instead of half, keeping face count moderate and triangle quality clean is even more important.
  - **Symmetric mode (`[x]`, default):** All Part 1 symmetry rules (`X = 0` midline alignment, avoiding off-center `MoveCenterOnZero()`, clean `X = 0` edge loop) still apply unchanged.

#### B. Input Units Are Explicitly Declared — True 1:1 mm SVG (`feat/unit-handling`)
- **Files:** `include/unit_scale.h`, `include/svg_exporter.h`, `src/myglwidget.cpp`, `README.md`.
- **What changed:**
  - On `main` (`e8182bf`), `DoGenerateSVG()` previously used a `bbox.Diag()` heuristic (`> 100` mm, `> 10` cm, else m) and added automatic canvas margins covering outlines and labels.
  - On the current branch **`feat/unit-handling`** (`a55f611`..`c52657f`), that heuristic is replaced by an explicit **`Model Unit`** combobox (`mm`, `cm`, `m`; default `m`), startup logging of `DimX, DimY, DimZ, diag`, and `fixSvgPhysicalDimensionsMm()` so `<svg width="<W>mm" height="<H>mm">` matches `viewBox` 1:1 in millimeters.
- **Updated requirement / recommendation:**
  - Input meshes no longer have to be converted to meters — **`mm`, `cm`, and `m` are all first-class** as long as you select the matching `Model Unit` before clicking `Generate SVG` / `Save Data`.
  - Check the startup console `Deformed mesh bbox size: (...)` to confirm your mesh's actual unit (selecting the wrong unit makes the fixed-mm `15 mm` seam allowance, `2 mm` pen width, and `7 mm` labels look disproportionately large or tiny).
  - **Caution on very tiny units:** If using the updated `garment-flattening` fork (`90106b6`), `rotationVote` skips faces with absolute double-area `<= 1e-5` (`10e-6`), so avoid artificially tiny unit scales (`diag < 0.1`) where real triangles fall below `1e-5`.

#### C. Texture Loading & Textured Pattern Export (`main` + `textured-patterns`)
- **Files:** `include/texture_gl_utils.h` (on `main`), `include/pattern_texture.h` & `src/pattern_texture.cpp` (on `textured-patterns`), `include/svg_exporter.h`, `lib/xfield_tracer/tracing/mesh_type.h` (`feat/txt-load`).
- **What changed:**
  - `resolveMeshTexturePath()` resolves `<dir>/txt.png` first, then falls back to `.obj` `mtllib` / `<stem>.mtl` → `map_Kd`.
  - OpenGL upload converts arbitrary `QImage` formats to `RGBA8888`, sets `GL_UNPACK_ALIGNMENT = 1`, and mirrors vertically so OBJ bottom-left UVs align properly.
  - `loadSourceUVs()`, `projectSourceUVs()`, and `bakePattern()` transfer source texture coordinates across symmetrization/tracing using a dual-path design:
    - **Live 3D / 2D viewport preview (`projectSourceUVs`)**: normal-aware projection with single-chart clamping for triangles straddling original UV seams or intra-chart self-seams (zero extra triangles, zero atlas-gutter tearing, zero backface snapping).
    - **SVG / PNG export (`bakePattern` with `textureSource`)**: per-pixel 3D surface re-projection directly onto `textureSource` with normal-aware lookup, yielding pixel-exact texture continuity across all UV seams.
    - **Degenerate source-face resilience**: zero-area or non-finite-UV source faces are skipped during `SourceSurfaceIndex` construction instead of aborting texture transfer for the entire mesh.
  - See [`docs/texture-transfer.md`](texture-transfer.md) for the full design rationale and preview-vs-export comparison.
- **Requirements when preparing textured meshes:**
  1. **One diffuse texture image per model:** Multi-material / multi-texture garments must be baked into a single image (`txt.png` or first `map_Kd` in `.mtl`).
  2. **Preserve UVs and `.mtl` on export:** Export from Blender with `export_uv=True` and `export_materials=True`.
  3. **Consistent outward normals:** Normal-aware projection prefers front-facing source triangles (`sourceFace.N · targetFace.N > 0`) to prevent backface snapping in thin/folded regions (such as underarms or cuffs). Always ensure consistent outward-facing normals before export.
  4. **Finite source UVs (and clean geometry):** Any `NaN`/`Inf` UV disables initial loading (`loadSourceUVs` returns `false`). While `projectSourceUVs` and `bakePattern` now skip isolated degenerate source faces gracefully, keeping zero degenerate triangles is still required for the flattening solver itself.
  5. **UV-seam straddling is handled automatically:** Exported `_patch.svg` / `_patch.png` patterns are pixel-exact across multi-chart and intra-chart seams without requiring the garment's UV layout to match Parafashion's traced seams. In the live OpenGL preview only, straddling triangles may show minor local seam-edge clamping for speed.

#### D. Numerical Stability Hardening (`FireWolf-Log/garment-flattening`)
- **Submodule note:** `.gitmodules` points to `FireWolf-Log/garment-flattening`, whose `main` branch (`e28ef9d`) includes commits `90106b6` and `8d44f44`. Note that `feat/unit-handling` currently has the `lib/garment-flattening` submodule checked out at upstream `2fd182e`, whereas `textured-patterns` uses `e28ef9d` (update the submodule checkout if you want these stability fixes active on `feat/unit-handling`).
- **What changed (when at `e28ef9d`):**
  - `barycentricCoords` upgraded to `double` with `std::abs(denom) < 1e-12` guard.
  - `computeRotation` rewritten with safe 2D `atan2` (no `1 + c == 0` singularity).
  - `rotationVote` skips `NaN` and `doublearea <= 1e-5` faces.
  - `paramLSCM` pins boundary endpoints at true 3D Euclidean distance instead of `1.0`.
- **What is still NOT eliminated:**
  - `move3Dto2D()` still uses unclamped `std::acos(...)` on triangle edge ratios.
  - 3-ring `igl::principal_curvature` still degrades on extreme sliver triangles and extreme edge-length disparities.
  - Therefore, cleaning skinny/degenerate triangles remains strongly recommended even with the stability patch.

#### E. Conservative Mesh-Prep Workflow Policy (`.agents/skills/mesh-prep`)
- **Files:** `.agents/skills/mesh-prep/SKILL.md`, `.agents/skills/mesh-prep/references/quality_contract.md`, `.agents/skills/mesh-prep/scripts/parafashion_mesh_prep.py`.
- **What changed in recommended preprocessing workflow:**
  - Instead of jumping straight to global uniform remeshing or decimation, follow a **two-tier approach**:
    1. **Tier 1 (Default — Conservative, Resolution-Preserving):** Duplicate the source mesh; remove exact duplicate faces and loose wire/verts; triangulate; perform **targeted** welding only on verified accidental seam gaps (never blind global `Merge by Distance` across layered garments); apply guarded internal edge flips (not crossing boundaries, hard edges, material borders, or UV seams); optionally apply bounded local vertex relaxation (`<= 0.05%` bbox diagonal) only when explicitly permitted.
    2. **Tier 2 (Opt-In — Isotropic Remeshing):** Only if Tier 1 leaves severe sliver clusters or extreme edge-length ratios (e.g., raw scan/decimated meshes) that destabilize cross-field computation or seam tracing, explicitly opt into boundary-preserving isotropic triangle remeshing (and re-transfer/bake UVs if textured).

---

### 2.3 What Remains Unchanged (Always Verify Before Running Parafashion)
1. **`+Y` up, `+Z` front** on exported `.obj`/`.ply` (`up_axis='Y'`, `forward_axis='NEGATIVE_Z'` from Blender).
2. **Single-layer manifold triangle surface** with only legitimate garment openings (no body geometry, no thickness, no non-manifold edges/verts, no unwelded micro-gaps/floating patches).
3. **Zero degenerate/zero-area faces** (critical for both flattening math and textured UV projection).
4. **Identical vertex/face topology across frames** when using multi-pose mode.

---

### Quick Blender Export Checklist

- [ ] Duplicate object before editing; apply transforms (`Scale = (1, 1, 1)`, no negative scale).
- [ ] Verify single-layer manifold triangle mesh: `0` non-manifold edges/verts, `0` wire/loose elements, `0` duplicate/zero-area faces, consistent outward normals, and only real garment openings.
- [ ] Run Tier 1 conservative cleanup (`mesh-prep` audit + guarded flips + targeted seam weld if accidental cracks exist); escalate to isotropic remeshing only if triangle aspect ratios remain too poor for clean curvature fields.
- [ ] If using **`Symmetric Model = [x]`**: verify anatomical midline and X bounding-box center both sit at `X = 0`.
- [ ] Export with **`up_axis='Y'`**, **`forward_axis='NEGATIVE_Z'`**, **`export_triangulated_mesh=True`**.
  - Textured mesh (`textured-patterns`): set `export_uv=True`, `export_materials=True`, single diffuse image (`txt.png` or first `map_Kd`).
  - Untextured mesh: `export_uv=False`, `export_materials=False`.
- [ ] In Parafashion (`feat/unit-handling`): verify startup bbox dimensions in console and set **`Model Unit`** (`mm` / `cm` / `m`) to match your mesh before exporting SVG.

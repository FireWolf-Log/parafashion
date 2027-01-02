# Issue #2 Implementation Plan: Cross-Island UV Seam Tearing & Backface Snapping

> **Status:** Done — Option C implemented and verified (CTest 4/4 passed; `--full-batch` symmetric & asymmetric 0/0/0)
> **Issue:** [#2 — `bug(texture): Cross-island UV seam tearing and backface snapping in projectSourceUVs`](https://github.com/FireWolf-Log/parafashion/issues/2)
> **Base Branch:** `feat/textured-patterns` (`ee220dd`)
> **Working Branch:** `fix/issue-2-cross-island-uv-projection`
> **Documentation:** [`docs/texture-transfer.md`](../texture-transfer.md)

> **Policy Note ([`AGENTS.md`](../../AGENTS.md)):** All third-party libraries under `lib/` remain untouched. This fix edits only `parafashion` application code, documentation, and tests — **zero edits under `lib/`**.

---

## 1. Problem Summary & Quantitative Baseline

### Root Causes

1. **Cross-seam per-corner UV interpolation**:
   [`parafashion_tex::projectSourceUVs()`](../../src/pattern_texture.cpp#L147-L189) projects each corner of a target triangle independently using `vcg::tri::GetClosestFaceBase()` with a `0.001` inward nudge toward the triangle centroid:
   ```cpp
   const Point center = (targetFace.cP(0) + targetFace.cP(1) + targetFace.cP(2)) / Scalar(3);
   for (int j = 0; j < 3; ++j)
   {
       const Point corner = targetFace.cP(j);
       const Point query = corner + (center - corner) * Scalar(0.001);
       ...
   }
   ```
   This works only when a target triangle lies strictly inside a single source UV chart. However, both processing modes produce triangles straddling original UV-atlas seams (or intra-chart self-seams such as cylindrical sleeve/leg cuts and darts):
   - **Symmetric mode**: [`Symmetrizer::SymmetrizeDeformedMesh()`](../../include/symmetrizer.h#L393-L427) slices and mirrors the mesh across `X = 0`, creating triangles that cross original UV seams on the mirrored side and centerline.
   - **Asymmetric mode**: [`Parafashion::TracePatch()`](../../include/parafashion.h#L570-L717) performs singularity splitting and path smoothing (`SmoothBeforeRemove`), shifting vertices originally lying on source UV seams across seam edges.

   When corners of the same triangle land on different UV islands (or opposite sides of an intra-chart self-seam), linear UV interpolation sweeps across atlas gutters and unrelated charts, causing severe magenta tearing streaks in both the 2D UV preview ([`drawTexturedPattern`](../../src/pattern_texture.cpp#L191-L225)) and exported `_patch.svg` / `_patch.png` ([`bakePattern`](../../src/pattern_texture.cpp#L60-L114)).

2. **Backface snapping**:
   `vcg::tri::GetClosestFaceBase()` minimizes unsigned Euclidean distance without checking face normal orientation (`sourceFace.N · targetFace.N > 0`), allowing corners in thin or highly curved regions (e.g., underarms, folds) to snap onto opposite-facing source triangles.

### Geometry & Atlas Scale Constraints

Measurements on [`data/texture_diagnostic_test/wet_3d_painted.obj`](../../data/texture_diagnostic_test/wet_3d_painted.obj) (see dataset [README](../../data/texture_diagnostic_test/README.md)):

| Metric | Value |
| :--- | :--- |
| Topology | `V = 1178`, `VT = 1387`, `F = 2274` |
| UV Charts | `10` topological-disk charts (`0` flipped) |
| Seam Edges | `196` inter-chart seam edges, `0` intra-chart cut/dart seam edges |
| Atlas Resolution / Margin | `2048 × 2048` RGB atlas with `16 px` margin dilation |
| 3D Edge Lengths | `min = 0.0107`, `median = 0.1244`, `max = 0.3382` |
| UV Edge Lengths | `min = 0.00145`, `median = 0.02062` (**`42.2 px`**), `max = 0.05828` (**`119.4 px`**) |

Because triangle UV edges (`median 42.2 px`, `max 119.4 px`) are significantly larger than the `16 px` atlas dilation margin:
- **Linearly extrapolating** a straddling triangle in a single chart overflows past the `16 px` margin back into the neon-magenta gutter.
- **Clamping** off-chart corners to a single chart boundary eliminates all gutter tearing, but locally compresses the straddling half-triangle onto the seam edge (acceptable for fast live preview, undesirable for final exported patterns).

### Quantitative Baseline (Issue #2)

Input `wet_3d_painted.obj` has `max_UV_edge = 0.05828` and `0` edges `> 0.12`. After `BatchProcess` (`UVMode = PMCloth`, `scale = 1000`) and `SvgExporter::ExportUVPolyline`:

| Mode | Target Faces | Faces with projected UV edge `> 0.12` | Wrong-normal corners (`sf.N · tf.N < 0`) | Visible magenta gutter pixels in exported PNG |
| :--- | :---: | :---: | :---: | :---: |
| Symmetric (`symmetric_model = true`) | `2622` | **`412`** (`15.7%`) | `18 / 7866` | **`170,044`** / `15,848,000` (`4000×3962`) |
| Asymmetric (`symmetric_model = false`) | `2474` | **`371`** (`15.0%`) | `25 / 7422` | **`137,316`** / `15,244,000` (`4000×3811`) |

---

## 2. Design Decision: Why Option C

### Solver Topology Constraint

We must **not** split or modify `deformed_mesh` directly to align with source UV seams, because downstream components rely on its original topology and indexing:
- [`Symmetrizer`](../../include/symmetrizer.h#L492-L562) asserts exact half/full vertex and face counts and mirror offsets.
- Seam stitching maps (`VertToVert`) reference patch sub-mesh vertex indices.
- Exported `_patch.txt` and `_UV.txt` correspond 1:1 with `deformed_mesh.face`.

### Option Comparison

All three options share two foundational fixes: **normal-aware closest-face selection** and **UV-continuous face-graph / self-seam detection**.

| Dimension | Option A: Per-Pixel Bake + Virtual Seam-Split Preview | Option B: Unified Virtual Seam-Split (Preview & Bake) | **Option C (Selected): Per-Pixel Bake + Single-Chart Clamped Preview** |
| :--- | :--- | :--- | :--- |
| **Real-Time OpenGL Preview** | Virtual split sub-triangles on display buffer (extra triangles along seams) | Same virtual split sub-triangles | **Exact `deformed_mesh` triangle count (`0` extra triangles)**; straddling faces clamped to centroid chart (`0` gutter tears, `0` backface bleed) |
| **SVG / PNG Export Accuracy** | **Pixel-exact** (0 tears, 0 edge stretch, 0 margin dependence) | High (~`0.2–1 px` piecewise linear; needs adaptive subdivision for curved seams) | **Pixel-exact** (0 tears, 0 edge stretch, 0 margin dependence) |
| **Implementation Complexity** | Medium–High (two geometry pipelines: virtual splitter + per-pixel baker) | Medium (seam bisection & curved/dart corner-case handling) | **Low–Medium** (single `SourceSurfaceIndex`, minimal preview path, exact export path) |
| **Performance** | Very fast export; small preview mesh overhead | Fast preview & export | **Fastest real-time preview**; fast export via single-face fast path + local AABB pruning |
| **Known Trade-off** | Dual preview/export paths | Minor piecewise-linear seam approximation | Live viewport may show slight local seam-edge clamping on straddling faces; exported `_patch.svg` / `_patch.png` are pixel-exact |

**Rationale for Option C**: Real-time viewport preview prioritizes interactive responsiveness (`0` extra triangles, no tearing or backface bleed), while exported `_patch.svg` / `_patch.png` artifacts prioritize fabrication-grade correctness (pixel-exact 3D surface re-projection directly onto `textureSource`). This dual-path behavior and its subtle preview-vs-export difference will be explicitly documented in [`docs/texture-transfer.md`](../texture-transfer.md) and related docs.

---

## 3. Architecture Overview

```mermaid
flowchart TD
    S["textureSource (Aligned 3D Mesh + Original UVs)"] --> IDX["SourceSurfaceIndex<br/>(Valid Faces, Unit Normals, UV-Continuous Graph,<br/>Chart IDs, Self-Seam Flags, GridStaticPtr)"]
    T["deformed_mesh (3D Processed + 2D Flattened WT)"] --> PREV["Real-Time Preview Path<br/>projectSourceUVs(source, target)"]
    T --> EXP["SVG / PNG Export Path<br/>embedPatternTexture(..., &textureSource)"]
    IDX --> PREV
    IDX --> EXP

    PREV --> P1{"3 corners locally<br/>UV-continuous?"}
    P1 -- "Yes" --> P2["Keep exact normal-aware corner UVs"]
    P1 -- "No (straddles seam)" --> P3["Seed at centroid -> Local UV-continuous BFS<br/>Clamp off-chart corners to seed chart border"]
    P2 --> GL["3D Viewport & 2D drawTexturedPattern<br/>(Zero extra triangles, 0 gutter tearing)"]
    P3 --> GL

    EXP --> E1{"textureSource != nullptr?"}
    E1 -- "No (compat fallback)" --> E2["Linear interpolation over sourceUVs"]
    E1 -- "Yes" --> E3{"All 3 corners + centroid<br/>on same flat source face?"}
    E3 -- "Yes (exact fast path)" --> E4["Linear UV over that single source face"]
    E3 -- "No (seam / remeshed / curved)" --> E5["Per-pixel 3D P = wa*P0 + wb*P1 + wc*P2<br/>Local AABB-pruned front-facing query<br/>(+ exact grid fallback if bestDist > margin)"]
    E2 --> PNG["Pixel-Exact _patch.svg & _patch.png"]
    E4 --> PNG
    E5 --> PNG
```

---

## 4. Detailed Code Changes

### 4.1 [`include/pattern_texture.h`](../../include/pattern_texture.h)

- Add `#include <QSize>`.
- Change [`projectSourceUVs`](../../include/pattern_texture.h#L18) to accept `const TraceMesh &source` (source-compatible with all non-const callers).
- Expose `bakePattern` in `namespace parafashion_tex` for direct headless unit testing.
- Add trailing defaulted `const TraceMesh *textureSource = nullptr` to both `bakePattern` and [`embedPatternTexture`](../../include/pattern_texture.h#L20-L22) (preserving 100% backward compatibility with existing callers and open PR #7):

```cpp
#include <QSize>

bool loadSourceUVs(const std::string &path, TraceMesh &mesh, SourceUVs &uvs);
SourceUVs projectSourceUVs(const TraceMesh &source, const TraceMesh &target);
void drawTexturedPattern(TraceMesh &mesh, const SourceUVs &uvs, unsigned texture);
QImage bakePattern(const TraceMesh &mesh, const SourceUVs &uvs, const QImage &texture,
                   double scale, QPointF shift, QSize canvas,
                   const TraceMesh *textureSource = nullptr);
bool embedPatternTexture(const char *svgPath, const TraceMesh &mesh,
                         const SourceUVs &uvs, const QImage &texture,
                         double scale, QPointF shift, QSize canvas,
                         const TraceMesh *textureSource = nullptr);
```

---

### 4.2 [`src/pattern_texture.cpp`](../../src/pattern_texture.cpp)

Implement all spatial/UV-topology machinery inside the anonymous namespace so public headers remain minimal and free of heavy VCG headers.

#### A. Geometric Helpers
- `computeFaceNormal(const TraceMesh::FaceType &f, Point &unitNormal)`:
  Computes `(P1 - P0) ^ (P2 - P0)`; returns `true` iff all components are finite and `sqNorm > 1e-30`.
- `evaluateClampedBarycentricUV(const SourceFaceEntry &entry, const Point &closestPt, vcg::Point2d &uvOut)`:
  Calls `vcg::InterpolationParameters(*entry.face, entry.normal, closestPt, bary)`, clamps each `bary[k] = std::max(Scalar(0), bary[k])`, normalizes by `sum` (guarding `sum > 0`), computes `wt0*b0 + wt1*b1 + wt2*b2`, and checks `finiteUV(uvOut)`.
- `projectPointOnEntryUV(const SourceFaceEntry &entry, const Point &query, Scalar maxDist, vcg::Point2d &uvOut)`:
  Runs `vcg::face::PointDistanceBase(*entry.face, query, dist, closest)` followed by `evaluateClampedBarycentricUV(...)`.

#### B. `SourceFaceEntry`, `EntryMarker`, and `SourceSurfaceIndex`
- **`SourceFaceEntry`**:
  Lightweight wrapper exposing `ScalarType`, `IsD() const { return false; }`, and `GetBBox(vcg::Box3<Scalar> &b) const` so `vcg::GridStaticPtr<SourceFaceEntry, Scalar>` indexes `const TraceMesh &source` directly without mutating `source` or touching VCG per-face marks. Stores:
  - `const TraceMesh::FaceType *face`
  - `size_t entryIndex`, `size_t faceIndex`
  - `Point normal` (precomputed unit geometric normal)
  - `vcg::Box3<Scalar> bbox`
  - `int chartId`
  - `double maxUvEdge`, `double maxUvPer3D`
- **`EntryMarker`**:
  Generation-counter marker backed by `std::vector<uint32_t>` providing `O(1)` `UnMarkAll()`.
- **`SourceSurfaceIndex` construction**:
  1. Skip source faces where `IsD()`, any corner UV is non-finite, or `!computeFaceNormal(...)` (prevents a single degenerate triangle from aborting texture transfer).
  2. Compute `sourceBBox_` and `avgEdgeLen_` over valid entries (for flat/2D test meshes, ensure safe bbox inflation in `GridStaticPtr`).
  3. Build undirected 3D-edge map keyed by vertex indices `static_cast<size_t>(f.cV(k) - &source.vert[0])` (no prerequisite on pre-computed `FFAdj`).
  4. For each pair of entries sharing an edge:
     - If both shared vertex endpoints have wedge UVs agreeing within `kUvSeamEps = 1e-5` in both `U` and `V`, add bidirectional link in `uvAdj_`.
     - Otherwise, record the pair in `seamOpposite_` (marks a UV seam edge).
  5. Run BFS over `uvAdj_` to assign `chartId` (`0 .. numCharts - 1`), and set `chartHasSelfSeam_[cid] = true` whenever any `seamOpposite_` pair connects two entries with the same `chartId` (detects cylindrical sleeve/leg seams and dart cuts inside a single UV island).
  6. Build `vcg::GridStaticPtr<SourceFaceEntry, Scalar> grid_` over `entries_`.

#### C. `findClosestNormalAware(...)`
Given `(query, targetNormal, hasTargetNormal, localScale, maxDistance, outDist, outClosest)`:
1. **Pass 1 (unconstrained valid entries)**: Query `grid_.GetClosest(unconstrainedFunctor, marker_, query, maxDistance, dAny, pAny)`. If `!eAny`, return `nullptr`.
2. **Fast path**: If `!hasTargetNormal || eAny->normal.dot(targetNormal) > Scalar(0)`, return `eAny` immediately (covers `> 99.5%` of queries with a single lookup).
3. **Pass 2 (bounded front-facing local search)**:
   ```cpp
   const Scalar normalMaxDist = std::min(
       maxDistance,
       std::max({dAny * Scalar(4.0),
                 localScale * Scalar(2.0),
                 sourceBBox_.Diag() * Scalar(0.05)}));
   ```
   Query `grid_.GetClosest(frontFacingFunctor, marker_, query, normalMaxDist, dFront, pFront)` where `frontFacingFunctor` rejects entries with `entry.normal.dot(targetNormal) <= Scalar(0)`.
4. Return `eFront` if found; otherwise fall back to `eAny` (prevents snapping across the entire garment on sharp `> 90°` creases).

#### D. `collectLocalUvPatch(...)` & `areEntriesLocallyUvConsistent(...)`
- **`collectLocalUvPatch(seed, triBox, centroidDist, outPatch)`**:
  - Bounded BFS starting at `seed` over `uvAdj_` (never crosses any UV seam edge).
  - Unconditionally includes `seed` and its 1-ring in `uvAdj_`, plus entries colliding with `patchBox = (triBox ∪ seed->bbox).inflated(max(0.75 * triBox.Diag(), 2.0 * centroidDist + 2.0 * avgEdgeLen_))`, capped at `1024` entries.
  - When `chartHasSelfSeam_[seed->chartId]` is `true`, blocks expanding into entries listed in `seamOpposite_[seed]` and applies a local UV-jump guard against dart-tip wraparound:
    `uvDist <= max(4.0 * seedUvScale * (dist3D + triDiag), 2.5 * seedMaxUvEdge)`.
- **`areEntriesLocallyUvConsistent(e0, e1, e2, triBox)`**:
  - Fast `true` if `e0 == e1 && e1 == e2`.
  - Fast `false` if `chartId`s differ.
  - If `!chartHasSelfSeam_[e0->chartId]`, return `true`.
  - Otherwise return `true` iff both `e1` and `e2` are reachable from `e0` inside `collectLocalUvPatch(e0, triBox, ...)`.

#### E. Real-Time Preview Path: `projectSourceUVs(const TraceMesh &source, const TraceMesh &target)`
1. Build `SourceSurfaceIndex srcIndex(source)`; return `{}` if invalid or `target.fn == 0`.
2. Compute `targetBBox` from non-deleted target faces and `maxDistance = srcIndex.bbox().Diag() + targetBBox.Diag() + (srcIndex.bbox().Center() - targetBBox.Center()).Norm()`.
3. For each non-deleted target face `i`:
   - Compute geometric `targetNormal` (`hasTargetNormal`), centroid `C`, `triBox`, and `triMaxEdge`.
   - For each corner `j ∈ {0, 1, 2}`, query `e[j] = srcIndex.findClosestNormalAware(corner + (C - corner) * 0.001, ...)` and evaluate clamped corner UV on `*e[j]`.
   - If `areEntriesLocallyUvConsistent(e[0], e[1], e[2], triBox)`, keep those 3 UVs directly.
   - Otherwise (cross-island or intra-chart self-seam straddling triangle):
     - Query `seed = srcIndex.findClosestNormalAware(C, ...)` at centroid `C`.
     - Collect `localPatch` via `collectLocalUvPatch(seed, triBox, centroidDist, localPatch)`.
     - For each corner `j`:
       - If `!srcIndex.chartHasSelfSeam(seed->chartId) && e[j]->chartId == seed->chartId`, retain its already-projected exact UV.
       - Otherwise select the closest entry in `localPatch` to `P[j]` (preferring `entry.normal.dot(targetNormal) > 0`, falling back to any entry in `localPatch`) and evaluate `projectPointOnEntryUV`.
   - Validate `finiteUV` for all 3 corners.

#### F. Export Baking Path: `bakePattern(...)` & `embedPatternTexture(...)`
1. When `textureSource == nullptr || textureSource->fn == 0`, keep the existing linear `uvs[i]` raster loop (100% backward compatible).
2. When `textureSource != nullptr`:
   - Build `SourceSurfaceIndex srcIndex(*textureSource)` once (if invalid, fall back to linear `uvs[i]`).
   - For each target face `i` with finite flattened 2D coordinates, non-degenerate 2D area (`|area| >= 1e-10`), and non-empty raster bbox:
     - Compute `targetNormal` (`hasTargetNormal`), centroid `C`, `triBox`, `triMaxEdge`.
     - Probe `(P0, P1, P2, C)` with `findClosestNormalAware` → `e0, e1, e2, ec` and `dMax`.
     - **Exact single-face fast path**: if `e0 && e0 == e1 && e1 == e2 && e2 == ec && dMax <= srcIndex.avgEdgeLen() * 1e-4`, evaluate `fuv[0..2]` on `*e0` and run the linear UV scan loop (mathematically identical to per-pixel projection).
     - **General per-pixel 3D surface re-projection** (handles all seam-straddling, mirrored, smoothed, and curved faces):
       - Compute `margin = std::max(dMax * 2.0, triBox.Diag() * 0.25) + srcIndex.avgEdgeLen() * 0.5`.
       - Collect candidate entries intersecting `triBox.inflated(margin)` via `GridGetInBox`, plus `{e0, e1, e2, ec}`.
       - Partition `frontCandidates` (`!hasTargetNormal || entry.normal.dot(targetNormal) > 0`).
       - Track `lastHit` across scanline pixels for spatial coherence.
       - For each covered pixel `(x, y)` where `wa, wb, wc >= -1e-9`:
         1. Clamp `wa, wb, wc` to `>= 0` and renormalize (avoiding extrapolation outside the triangle on `-1e-9` border slack).
         2. Reconstruct `p3d = P0 * wa + P1 * wb + P2 * wc`.
         3. Test `lastHit` first, then iterate `frontCandidates` with exact AABB lower-bound rejection (`distSq(p3d, cand->bbox) > bestDist * bestDist`).
         4. **Exactness guard**: if `!bestEntry || bestDist > margin`, call `srcIndex.findClosestNormalAware(p3d, ...)` for that single pixel (guarantees identical result to a full-mesh spatial query).
         5. Evaluate `evaluateClampedBarycentricUV(*bestEntry, bestClosest, uv)` and write `sampleTexture(source, uv.X(), uv.Y())`.
3. `embedPatternTexture(...)` keeps its existing guard (`texture.isNull() || uvs.empty() || uvs.size() != mesh.face.size() || canvas.isEmpty()`) and forwards `textureSource` to `bakePattern(...)`.

---

### 4.3 [`include/svg_exporter.h`](../../include/svg_exporter.h)

- Add a trailing defaulted parameter `const TriMeshType *textureSource = nullptr` to [`SvgExporter::ExportUVPolyline()`](../../include/svg_exporter.h#L233-L242).
- Forward `textureSource` into [`parafashion_tex::embedPatternTexture()`](../../include/svg_exporter.h#L354-L359).
- All existing call sites (including PR #7's `test_svg_texture_export.cpp`) continue to compile unchanged.

---

### 4.4 [`src/myglwidget.cpp`](../../src/myglwidget.cpp)

- In [`DoGenerateSVG()`](../../src/myglwidget.cpp#L561-L565), pass `HasTxt ? &textureSource : nullptr` to `SvgExporter<TraceMesh>::ExportUVPolyline(...)` while preserving default `penwidth = 2`, `boundSize = 15`, and `fontsize = 7`.
- `RefreshSourceUVs()` (lines 130–138), `drawTexturedPattern()`, and `paintGL()` 3D rendering (lines 1258–1273) require no changes and automatically inherit the fixed `projectSourceUVs()`.

---

## 5. Documentation Plan

As explicitly requested, the dual-path behavior and rationale must be thoroughly documented:

| Action | File | Content |
| :--- | :--- | :--- |
| `[NEW]` | [`docs/texture-transfer.md`](../texture-transfer.md) | Comprehensive guide (Traditional Chinese with exact C++ symbol/file references, matching [`docs/algorithm-principles.md`](../algorithm-principles.md) and [`docs/left-panel-parameters.md`](../left-panel-parameters.md)): (1) root causes of cross-island seam tearing and backface snapping, (2) why solver topology `deformed_mesh` is not modified and why Option C was selected, (3) architecture diagram and side-by-side comparison of Real-Time Preview vs. Export Baking, (4) explicit user-facing note explaining why a straddling triangle may exhibit slight local seam-edge clamping in live viewport while exported `_patch.svg` / `_patch.png` are pixel-exact, (5) mesh prerequisites & known boundaries (single diffuse texture, outward normals, finite UVs, scope separation from Issues #3, #4, #6). |
| `[MODIFY]` | [`README.md`](../../README.md) | Update `### Textured patterns` (lines 111–130) to describe normal-aware single-chart live preview vs. per-pixel 3D surface re-projected SVG/PNG export and link to `docs/texture-transfer.md`. |
| `[MODIFY]` | [`docs/left-panel-parameters.md`](../left-panel-parameters.md) | Update **`#4 Textured`** and **`#48 Generate SVG`** entries with preview-vs-export behavior and link to `docs/texture-transfer.md`. |
| `[MODIFY]` | [`docs/input-mesh-guide.md`](../input-mesh-guide.md) | Update Section **2.2 C (`Texture Loading & Textured Pattern Export`)** to reflect degenerate source-face resilience, consistent outward normal requirement for normal-aware projection, and cross-seam handling (linking to `docs/texture-transfer.md`). |

---

## 6. Verification Plan & Quantitative Acceptance Criteria

### 6.1 New Unit & Diagnostic Test: `tests/test_texture_projection.cpp` + [`CMakeLists.txt`](../../CMakeLists.txt)

Register `test_texture_projection` in `CMakeLists.txt` with `QT_QPA_PLATFORM=offscreen` and `WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}` covering:

1. **`test_two_island_seam_straddling`**:
   - Synthetic 2-island atlas (Blue left island, Green right island, neon-magenta gutter).
   - Target triangulation straddling `x = 0.5`.
   - Assert `projectSourceUVs` yields `0` cross-island faces (`maxUvEdge < 0.25`) and `0` magenta pixels when rasterized linearly (`textureSource = nullptr`).
   - Assert `bakePattern(..., &source)` yields `0` magenta pixels, `100%` Blue on `x < 0.48`, and `100%` Green on `x > 0.52` (zero seam-edge stretching).
2. **`test_intra_chart_self_seam`**:
   - Synthetic single-chart mesh containing an intra-chart UV seam (cylindrical strip / dart separated in UV space by a magenta stripe).
   - Assert `projectSourceUVs` stays locally continuous on the centroid side (`0` cross-seam jumps / `0` magenta pixels) and `bakePattern(..., &source)` reproduces both sides accurately.
3. **`test_backface_snapping_prevention`**:
   - Thin two-layer source mesh: front layer (`+Z` normal, Red UV) at `z = +0.002`, back layer (`-Z` normal, Cyan UV) at `z = 0.0`; target triangle (`+Z` normal) at `z = +0.0005` (closer to back layer).
   - Assert both `projectSourceUVs` and `bakePattern(..., &source)` select the front layer (Red) with `0` wrong-normal corners.
   - Verify graceful fallback when no front-facing source face exists within `normalMaxDist`.
4. **`test_degenerate_source_face_resilience`**:
   - Insert a zero-area source triangle alongside valid triangles; assert both `projectSourceUVs` and `bakePattern(..., &source)` skip it cleanly and produce valid finite UVs.
5. **`test_wet_3d_painted_diagnostic`** (fast `SymmetrizeDeformedMesh` check in default CTest; `--full-batch` runs full `Parafashion::BatchProcess` in both `symmetric_model = true` and `symmetric_model = false` + `SvgExporter::ExportUVPolyline` on [`data/texture_diagnostic_test/wet_3d_painted.obj`](../../data/texture_diagnostic_test/wet_3d_painted.obj)):

| Metric | Baseline (Before) | Acceptance Target (After) |
| :--- | :---: | :---: |
| Projected UV edges `> 0.12` (Symmetric) | `412 / 2622` | **`0`** |
| Projected UV edges `> 0.12` (Asymmetric) | `371 / 2474` | **`0`** |
| Wrong-normal corners `sf.N · tf.N < 0` (Symmetric) | `18 / 7866` | **`0`** |
| Wrong-normal corners `sf.N · tf.N < 0` (Asymmetric) | `25 / 7422` | **`0`** |
| Visible magenta gutter pixels in export (Symmetric) | `170,044` | **`0`** |
| Visible magenta gutter pixels in export (Asymmetric) | `137,316` | **`0`** |

Also log `bakePattern` wall-clock time (`ms`) and visually inspect the exported `_patch.png` (flipped upright) to confirm crisp circular decals (`L-HIP`, `R-HIP`, `FRONT`, `BACK`) with zero seam tears.

### 6.2 Build & CTest Commands

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target parafashion test_texture_loading test_unit_scale test_stage_logger test_texture_projection
ctest --test-dir build -R "test_texture_loading|test_unit_scale|test_stage_logger|test_texture_projection" --output-on-failure -V
QT_QPA_PLATFORM=offscreen ./build/test_texture_projection --full-batch
```

### 6.3 Manual GUI Verification Checklist

1. Launch `./build/parafashion data/texture_diagnostic_test/wet_3d_painted.obj`.
2. Enable **Textured** and click **Batch Process** (test both **Symmetric Model** on and off).
3. Verify the 3D and 2D UV live previews show **no** neon-magenta gutter streaks and **no** backface bleed.
4. Click **Generate SVG** (`Model Unit = m`) and inspect `_patch.svg` / `_patch.png`: verify crisp seamless textures across flank, hip, waist, and sleeve seams (`L-HIP` / `R-HIP` decals intact, `0` magenta pixels).

---

## 7. Scope Boundaries & Known Pitfalls

### Scope Boundaries
- **Strictly Issue #2 only.** Does **not** address:
  - Issue #3 (SVG/PNG vertical inversion and mirroring)
  - Issue #4 (step-by-step `MakeMeshSymmetric(SaveStep=true)` skipping `texture_projection_source` update)
  - Issue #5 (asymmetric `PMCloth` flipped/overlapping 2D triangles)
  - Issue #6 (`Textured` checkbox gating in open PR #7 `fix/issue-6-svg-texture-toggle`)
- Fully compatible with PR #7 because `textureSource` is added as a trailing defaulted `nullptr` parameter.
- Zero changes under `lib/` per [`AGENTS.md`](../../AGENTS.md).

### Key VCG / Geometry Pitfalls to Avoid
- **`GridStaticPtr` constness & face marks**: Standard `vcg::tri::GetClosestFaceBase()` requires a non-const mesh and mutates VCG per-face `Mark` bits. Wrap faces in `SourceFaceEntry` with an external generation-counter `EntryMarker`.
- **`GridClosest` full-mesh scan when filtering normals**: An unbounded front-facing pass scans the entire grid on sharp creases where no front-facing face is nearby. Always bound Pass 2 with `normalMaxDist` and fall back to `eAny`.
- **Flat (`z = 0`) source mesh bbox**: Ensure `GridStaticPtr` receives a valid inflated bounding box so thin/planar synthetic test meshes never collapse a voxel axis to zero.
- **Degenerate source / target faces**: Skip source triangles with `crossSqNorm <= 1e-30` or non-finite UVs, and skip target triangles with 2D raster `|area| < 1e-10` or non-finite flattened coordinates.
- **Scanline `-1e-9` barycentric slack**: Always clamp `wa, wb, wc >= 0` and renormalize before reconstructing `p3d = P0*wa + P1*wb + P2*wc` so boundary pixels never extrapolate off the target triangle.

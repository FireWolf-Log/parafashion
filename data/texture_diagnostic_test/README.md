# Truly 3D-Painted Texture Diagnostic Dataset

This dataset eliminates planar-projection distortion from the test input itself by:
1. Unwrapping [wet.obj](../wet/wet.obj) (`V=1178`, `F=2274`) into 10 low-distortion topological-disk UV charts (`flipped_UV_tris = 0`) packed into a `2048×2048` atlas with `48 px` spacing and `16 px` UV-island margin dilation.
2. Painting surface markings **directly in continuous 3D surface coordinates** via the deterministic non-learning-based baker [`generate_diagnostic_atlas.py`](generate_diagnostic_atlas.py) built on `trimesh`, `scipy`, `matplotlib`, `numpy`, `Pillow`, and `pyvista` (`4×4` per-texel supersampling via `matplotlib.tri.Triangulation`, welded smooth vertex normals & closest-point snapping via `trimesh`, osculating-circle geodesic arc-length decal mapping with `3.5×R` surface geodesic reach via `scipy.sparse.csgraph.dijkstra` and zero face-centroid culling, smooth Front-warm / Back-cool blend across flanks, iso-height `0.20 m` ruler bands, vertical `0.20 m` `X`-plane grid lines, bounding-box-centered dashed `X=0` centerline matching `MoveCenterOnZero()`, and 12 complete circular Tissot decals with `UP ^` arrows that wrap seamlessly across source UV seams with zero notches).
3. Applying `scipy.ndimage.distance_transform_edt` for exact `16 px` Euclidean UV-island margin dilation + neon-magenta/black checkerboard far-gutter markers, and rendering the 4-angle 3D reference sheet via `pyvista` (VTK offscreen) **before** feeding the mesh into Parafashion.

## Files

- `generate_diagnostic_atlas.py`: Reproducible, non-learning-based exact per-pixel 3D surface baker + PyVista 4-angle orthographic preview renderer. Uses the locked `uv` environment in [`env/diagnostic-texture/`](../../env/diagnostic-texture/) (see [`env/README.md`](../../env/README.md) for when this environment is needed):
  ```bash
  uv run --frozen --project env/diagnostic-texture python data/texture_diagnostic_test/generate_diagnostic_atlas.py
  ```
- `wet_3d_painted.obj` / `wet_3d_painted.mtl`: Geometry from `data/wet/wet.obj` with multi-chart UV coordinates (`10` charts, `max_UV_edge = 0.05828`, `0` edges > `0.12`).
- `wet_3d_painted_atlas.png`: `2048×2048` RGB texture atlas with exact `16 px` Euclidean margin dilation and neon-magenta/black checkerboard far-gutter markers.
- `wet_3d_ref_rot20.obj`: Copy of `wet_3d_painted.obj` rotated `20°` around the `+Y` axis (preserving vertex ordering and connectivity) for reproducing step-by-step vs batch symmetrization texture alignment (Issue #4).
- `3d_before_flattening.png`: PyVista/VTK 4-angle orthographic render (`Front`, `Right Flank`, `Back`, `3/4`) confirming crisp round circles (zero notches) and seamless `R-HIP` / `L-HIP` decals across source UV seams before flattening.
- `3d_vs_flattened_zoom.jpg`: Historical side-by-side comparison of the 3D surface before flattening, raw SVG/PNG export (vertically inverted), vertically flipped Y-up view, and UV-seam tearing zoom (Issues #2 and #3).

## How to test in Parafashion

1. Launch `./parafashion data/texture_diagnostic_test/wet_3d_painted.obj` (or pass `data/texture_diagnostic_test/wet_3d_ref_rot20.obj` as the optional 2nd `ref_mesh` argument to test rotated reference poses).
2. Enable **Textured** to verify the 3D garment matches `3d_before_flattening.png`.
3. Click **Batch Process** (test both **Symmetric Model** enabled and disabled), or step through **Symmetrize Deformed** manually.
4. Click **Generate SVG** with **Model Unit = m** and inspect `_patch.svg` / `_patch.png`.

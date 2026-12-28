# Truly 3D-Painted Texture Diagnostic Dataset

This dataset eliminates planar-projection distortion from the test input itself by:
1. Unwrapping [wet.obj](../wet/wet.obj) (`V=1178`, `F=2274`) into 10 low-distortion topological-disk UV charts (`flipped_UV_tris = 0`) packed into a `2048×2048` atlas with `48 px` spacing and `16 px` UV-island margin dilation.
2. Painting surface markings **directly in 3D surface coordinates** (smooth Front-warm / Back-cool blend across flanks, iso-height `0.20 m` ruler bands, vertical `0.20 m` `X`-plane grid lines, dashed `X=0` centerline, and 12 hinged isometric Tissot circle decals with `UP ^` arrows that wrap seamlessly across source UV seams).
3. Verifying the textured 3D garment across 4 angles **before** feeding it into Parafashion.

## Files

- `wet_3d_painted.obj` / `wet_3d_painted.mtl`: Geometry from `data/wet/wet.obj` with multi-chart UV coordinates (`10` charts, `max_UV_edge = 0.05828`, `0` edges > `0.12`).
- `wet_3d_painted_atlas.png`: `2048×2048` RGB texture atlas with `16 px` margin dilation and neon-magenta/black checkerboard far-gutter markers.
- `wet_3d_ref_rot20.obj`: Copy of `wet_3d_painted.obj` rotated `20°` around the `+Y` axis (preserving vertex ordering and connectivity) for reproducing step-by-step vs batch symmetrization texture alignment (Issue #4).
- `3d_before_flattening.png`: 4-angle orthographic render (`Front`, `Right Flank`, `Back`, `3/4`) confirming crisp round circles and seamless `R-HIP` / `L-HIP` decals across source UV seams before flattening.
- `3d_vs_flattened_zoom.jpg`: Side-by-side comparison of the 3D surface before flattening, raw SVG/PNG export (vertically inverted), vertically flipped Y-up view, and UV-seam tearing zoom (Issues #2 and #3).

## How to test in Parafashion

1. Launch `./parafashion data/texture_diagnostic_test/wet_3d_painted.obj` (or pass `data/texture_diagnostic_test/wet_3d_ref_rot20.obj` as the optional 2nd `ref_mesh` argument to test rotated reference poses).
2. Enable **Textured** to verify the 3D garment matches `3d_before_flattening.png`.
3. Click **Batch Process** (test both **Symmetric Model** enabled and disabled), or step through **Symmetrize Deformed** manually.
4. Click **Generate SVG** with **Model Unit = m** and inspect `_patch.svg` / `_patch.png`.

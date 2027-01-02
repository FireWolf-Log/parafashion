# Project Environments (`env/`)

This directory holds isolated, lockfile-pinned auxiliary environments used by offline helper tools and diagnostic asset generators in Parafashion.

> **Important:** None of the Python environments under `env/` are required to **build, run, or run CTest on** the C++ `parafashion` application itself. Building and running Parafashion only requires the C++/Qt5/OpenGL toolchain (or the Docker image defined in the repository root [`Dockerfile`](../Dockerfile) / [`docker-compose.yml`](../docker-compose.yml)).

---

## Available Environments

### 1. `env/diagnostic-texture/` — 3D-Painted Diagnostic Texture Generator (`uv`)

- **Files**:
  - [`env/diagnostic-texture/pyproject.toml`](diagnostic-texture/pyproject.toml)
  - [`env/diagnostic-texture/uv.lock`](diagnostic-texture/uv.lock)
- **Tooling**: [`uv`](https://docs.astral.sh/uv/) (Python 3.12 pinned via `requires-python = ">=3.12,<3.13"` and locked in `uv.lock`).
- **Core Libraries** (selected for maturity, community adoption, and zero hand-rolled geometry/rendering primitives):
  - `numpy` — vectorized 4×4 supersampled surface evaluation
  - `scipy` — 3D surface geodesic reach (`sparse.csgraph.dijkstra`), bilinear decal sampling (`ndimage.map_coordinates`), and exact 2D Euclidean distance transform for 16 px UV-island dilation (`ndimage.distance_transform_edt`)
  - `trimesh` + `rtree` — OBJ loading, welded smooth vertex normals, 3D face adjacency across UV seams, and closest-point-on-surface queries
  - `matplotlib` — C++-backed planar UV triangle lookup (`tri.Triangulation.get_trifinder`)
  - `pillow` — anti-aliased Tissot circle decal sprites and PNG I/O
  - `pyvista` (VTK) — offscreen 4-angle textured orthographic 3D verification rendering

#### When do you need this environment?
- **Needed when**:
  - Regenerating or modifying the 3D-painted diagnostic texture dataset under [`data/texture_diagnostic_test/`](../data/texture_diagnostic_test/) (`wet_3d_painted_atlas.png` and `3d_before_flattening.png`) via [`generate_diagnostic_atlas.py`](../data/texture_diagnostic_test/generate_diagnostic_atlas.py).
  - Adding new diagnostic decals, changing UV-island dilation/gutter trap settings, or re-rendering the 4-angle 3D reference sheet after updating the input mesh.
- **NOT needed when**:
  - Compiling `parafashion` or its C++ test targets (`CMake` / `Ninja` / Docker).
  - Running the GUI or running `ctest` / `test_texture_projection` (which directly read the pre-generated PNG files committed under `data/texture_diagnostic_test/`).

#### Reproduction Commands
Run from the repository root:

```bash
# 1. Create/sync the exact locked virtual environment (stored in env/diagnostic-texture/.venv, gitignored)
uv sync --frozen --project env/diagnostic-texture

# 2. Regenerate wet_3d_painted_atlas.png and 3d_before_flattening.png
uv run --frozen --project env/diagnostic-texture python data/texture_diagnostic_test/generate_diagnostic_atlas.py
```

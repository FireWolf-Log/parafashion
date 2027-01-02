# Computational Pattern Making from 3D Garment Models

[Nico Pietroni](www.nicopietroni.com), 
[Corentin Dumery](https://corentindumery.github.io),
[Raphael Falque](https://profiles.uts.edu.au/Raphael.Guenot-Falque),
[Mark Liu](http://www.drmarkliu.com),
[Teresa Vidal-Calleja](https://profiles.uts.edu.au/Teresa.VidalCalleja),
[Olga Sorkine-Hornung](https://igl.ethz.ch/people/sorkine/),
<br/>
*SIGGRAPH 2022*<br/>

![alt text](teaser.jpg)

## Abstract
We propose a method for computing a sewing pattern of a given 3D garment model. Our algorithm segments an input 3D garment shape into patches and computes their 2D parameterization, resulting in pattern pieces that can be cut out of fabric and sewn together to manufacture the garment. Unlike the general state-of-the-art approaches for surface cutting and flattening, our method explicitly targets garment fabrication. It accounts for the unique properties and constraints of tailoring, such as seam symmetry, the usage of darts, fabric grain alignment, and a flattening distortion measure that models woven fabric deformation, respecting its anisotropic behavior. We bootstrap a recent patch layout approach developed for quadrilateral remeshing and adapt it to the purpose of computational pattern making, ensuring that the deformation of each pattern piece stays within prescribed bounds of cloth stress. While our algorithm can automatically produce the sewing patterns, it is fast enough to admit user input to creatively iterate on the pattern design. Our method can take several target poses of the 3D garment into account and integrate them into the sewing pattern design. We demonstrate results on both skintight and loose garments, showcasing the versatile application possibilities of our approach.

Data: [http://www.quadmesh.cloud/parafashion/Figures_Pattern_Making.zip](http://www.quadmesh.cloud/parafashion/Figures_Pattern_Making.zip)<br />
#Website: [www.google.com](TBD)<br />
DOI: [TBD](https://doi.org/???) ACM Transactions on Graphics (SIGGRAPH), 2022

**BibTex**
```
@article{,
author = {Pietroni, Nico and Dumery, Corentin and Falque, Raphael and Liu, Mark and Vidal-Calleja, Teresa and Sorkine-Hurnung, Olga},
title = {Computational Pattern Making from 3D Garment Models
},
year = {2022},
issue_date = {August 2022},
publisher = {Association for Computing Machinery},
address = {New York, NY, USA},
volume = {41},
number = {4},
issn = {?},
url = {https://doi.org/??},
doi = {??},
abstract = {We propose a method for computing a sewing pattern of a given 3D garment model. Our algorithm segments an input 3D garment shape into patches and computes their 2D parameterization, resulting in pattern pieces that can be cut out of fabric and sewn together to manufacture the garment. Unlike the general state-of-the-art approaches for surface cutting and flattening, our method explicitly targets garment fabrication. It accounts for the unique properties and constraints of tailoring, such as seam symmetry, the usage of darts, fabric grain alignment, and a flattening distortion measure that models woven fabric deformation, respecting its anisotropic behavior. We bootstrap a recent patch layout approach developed for quadrilateral remeshing and adapt it to the purpose of computational pattern making, ensuring that the deformation of each pattern piece stays within prescribed bounds of cloth stress. While our algorithm can automatically produce the sewing patterns, it is fast enough to admit user input to creatively iterate on the pattern design. Our method can take several target poses of the 3D garment into account and integrate them into the sewing pattern design. We demonstrate results on both skintight and loose garments, showcasing the versatile application possibilities of our approach.},
journal = {ACM Trans. Graph.},
articleno = {157},
numpages = {14},
keywords = {geometry processing, modelling, fashion design}
}
```

### Download
```bash
git clone --recursive https://github.com/nicopietroni/parafashion
git submodule update --init --recursive
```

## BUILD

On Ubuntu 22.04 / 24.04 (matching [Dockerfile](Dockerfile)), install the required build packages:

```bash
sudo apt-get update && sudo apt-get install -y --no-install-recommends \
  build-essential cmake ninja-build pkg-config git \
  qtbase5-dev libqt5opengl5-dev libqt5svg5-dev \
  freeglut3-dev libgl1-mesa-dev libglu1-mesa-dev \
  libblas-dev liblapack-dev \
  libx11-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxxf86vm-dev \
  libspdlog-dev libfmt-dev
```

Configure, build, and run unit tests (GCC 13+ `<cstdint>` compatibility with unmodified `lib/libigl` is handled automatically in `CMakeLists.txt`):

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target parafashion test_stage_logger test_unit_scale
ctest --test-dir build -R "test_stage_logger|test_unit_scale" --output-on-failure
```

Then, simply run parafashion with an obj or ply mesh as command-line argument: 
```bash
./build/parafashion <Mesh>
```

## Getting Started / User Guide

## Running the container

On macOS:

if using `colima` start it first:
```
colima start
```

```
xhost +localhost && docker compose run --rm parafashion
```

Stop `colima` if required:
```
colima stop
```s

### Symmetric vs. Asymmetric Models

By default, Parafashion is tailored for clothing patterns that exhibit bilateral reflectional symmetry across the $X = 0$ plane (slicing the mesh in half, relaxing distortion, and mirroring).

- **`Symmetric Model` Checkbox:** Located in the left control panel above `Symmetrize Deformed`.
  - **Checked `[x]` (Default):** Enforces bilateral symmetry across $X = 0$. Best for symmetric garments (t-shirts, pants, skirts).
  - **Unchecked `[-]`:** Treats the model as asymmetric. Essential for naturally asymmetric models (such as hands, gloves, asymmetric dresses, or accessories) so that geometry is **not** sliced or mirrored across the center plane.

#### Quick Workflow for Asymmetric Models:
1. Load your mesh: `./parafashion <path_to_mesh.obj>`
2. In the menu, uncheck **`Symmetric Model`** (click the box until it shows `[-]`).
3. Click **`Batch Process`** (or step through `Compute Field` $\to$ `Trace Paths` $\to$ `Parametrize Deformed`) to unwrap and flatten the full mesh.


### Textured patterns

Open a model with texture UVs and a source image. Parafashion uses the existing
`txt.png` convention or the diffuse image (`map_Kd`) in the OBJ's MTL file.
The texture workflow currently uses one image per model.

1. Turn on **Textured** to see the original image on the 3D garment.
2. Run **Batch Process**. With **Draw UV Mesh** enabled, the 2D pieces show
   the same surface colors as the 3D garment.
3. Use **Generate SVG** (or **Save Data**) to save the pattern as an SVG
   with embedded texture and as a PNG. The SVG keeps the cut lines
   and seam labels as vectors.

The flattened coordinates determine the shape and placement of the pieces, while
the source texture coordinates determine their colors. After a symmetry cut or
path tracing/smoothing, triangles may straddle original UV-atlas seams. To keep
both interactive preview responsive and exported patterns fabrication-accurate,
Parafashion uses a dual-path transfer pipeline:

- **Real-time 3D & 2D viewport preview** (`projectSourceUVs`): uses normal-aware
  surface projection without adding extra triangles. Triangles that straddle an
  original UV seam (or an intra-chart self-seam) are clamped to the single UV
  chart at the triangle's centroid, eliminating atlas-gutter tearing and backface
  bleed while keeping live rendering fast. Slight local clamping may appear right
  along straddling seam edges in the live preview.
- **SVG / PNG export** (`bakePattern` / `embedPatternTexture`): re-projects every
  output pixel directly onto the aligned 3D source surface (`textureSource`) with
  normal-aware lookup, producing pixel-exact textures across UV seams with zero
  gutter tearing or seam-edge stretching.

A mesh with no source UVs, such as the bundled `data/wet/wet.obj`, still works
with the usual patch colors. For full architecture details, trade-offs, and mesh
requirements, see [`docs/texture-transfer.md`](docs/texture-transfer.md).

#### Auxiliary Python Environments (`env/`)

Building, running, and testing (`ctest`) Parafashion itself only require the C++/Qt5/OpenGL toolchain (or Docker). Reproducible `uv`-locked Python environments for offline helper and diagnostic asset-generation scripts live under [`env/`](env/README.md) — for example, [`env/diagnostic-texture/`](env/diagnostic-texture/) is only needed when regenerating the 3D-painted diagnostic texture dataset in [`data/texture_diagnostic_test/`](data/texture_diagnostic_test/README.md). See [`env/README.md`](env/README.md) for the complete list and exact usage instructions.

### Input 3D Model Units & SVG Scale

Parafashion does not guess the physical unit of your input 3D mesh. Instead, use the **`Model Unit`** combobox in the left control panel (directly above **`Generate SVG`**) to declare the unit of the imported model when exporting patterns in millimeters:

| `Model Unit` | Scale to SVG (`mm`) | When to use |
| :--- | :---: | :--- |
| **`m`** *(default)* | `1000×` | Mesh coordinates are in meters |
| **`cm`** | `10×` | Mesh coordinates are in centimeters |
| **`mm`** | `1×` | Mesh coordinates are already in millimeters |

- **Export-only scope:** `Model Unit` affects **`Generate SVG`** and **`Save Data`** (`_patch.svg` and `_patch.png`). Changing it takes effect immediately on the next export without reloading or re-parametrizing. The exported `_patch.obj` and `_UV.txt` files stay in the input mesh's native units.
- **Unified 1:1 millimeter SVG output:** Exported `_patch.svg` files use millimeters consistently across both physical `<svg width="<W>mm" height="<H>mm">` and `viewBox` / `<path>` coordinates (`1 SVG user unit = 1 mm`). This overrides `QSvgGenerator`'s default 72 DPI pt-to-mm conversion so patterns print and cut at true physical size.
- **Console feedback:** On startup, the terminal prints the loaded deformed mesh bounding-box dimensions (`DimX`, `DimY`, `DimZ`, `diag`) to help verify the model's unit. On each SVG export, it prints the active `Model Unit` and scale factor along with the computed canvas dimensions.
- **Impact of selecting the wrong unit:** Because SVG annotation sizes are fixed in millimeters (`penwidth = 2`, `boundSize = 15`, `fontsize = 7`, `margin >= 30`), choosing a unit that is too small makes strokes, seam allowances, and labels appear huge relative to the pattern pieces (or vice versa). In addition, `_patch.png` is rasterized inside a `4000 × 4000` px maximum bounding box preserving aspect ratio, whereas the vector `_patch.svg` retains exact un-clamped millimeter coordinates.
## (Alternatively) using QT Creator

Open the .pro file, all the path in the .pri should be already ok.

## The output of parafashion consists of several files:
- The output patch subdivided mesh (suffix patch.obj): Per face, per patch colored mesh.
- The output patch index per face (suffix patch.txt)
- The output per face per vert UV (suffix UV.txt)
- For each patch the UV and 3D (suffix patch_UV_#.obj and  patch_3D_#.obj)
- patch decomposition ready to be fabricated (suffix patch.svg)

---

## Note
The code has slightly changed and the results could be different from the ones showed in the paper.

## License
[GPL3](LICENSE) licensed
([FAQ](https://www.gnu.org/licenses/gpl-faq.html))




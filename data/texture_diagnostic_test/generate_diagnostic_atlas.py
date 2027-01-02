#!/usr/bin/env python3
"""
Deterministic, non-learning-based exact per-pixel 3D surface texture baker
for Parafashion's texture diagnostic dataset (`wet_3d_painted.obj`).

Built on widely maintained scientific/3D Python libraries (managed via uv in
`env/diagnostic-texture/`):
  - trimesh:    OBJ loading, welded smooth vertex normals, 3D face adjacency,
                and closest-point-on-surface queries
  - scipy:      3D surface geodesic reach (`sparse.csgraph.dijkstra`),
                bilinear sprite sampling (`ndimage.map_coordinates`), and
                exact 2D Euclidean distance transform (`ndimage.distance_transform_edt`)
  - matplotlib: C++-backed planar UV triangle lookup (`tri.Triangulation.get_trifinder`)
  - numpy:      vectorized 4x4 supersampled surface & decal evaluation
  - Pillow:     anti-aliased Tissot circle decal sprites and PNG I/O
  - pyvista:    offscreen VTK 4-angle textured orthographic 3D verification render

Usage (from repository root):
  uv run --project env/diagnostic-texture python data/texture_diagnostic_test/generate_diagnostic_atlas.py
"""

from __future__ import annotations

import os
from pathlib import Path
from typing import NamedTuple

import matplotlib.tri as mtri
import numpy as np
import pyvista as pv
import trimesh
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage, sparse
from scipy.sparse.csgraph import dijkstra

SCRIPT_DIR = Path(__file__).resolve().parent
OBJ_PATH = SCRIPT_DIR / "wet_3d_painted.obj"
ATLAS_OUT = SCRIPT_DIR / "wet_3d_painted_atlas.png"
PREVIEW_OUT = SCRIPT_DIR / "3d_before_flattening.png"

ATLAS_SIZE = 2048
SUPERSAMPLE = 4
DILATION_PX = 16
SPRITE_SIZE = 512

DECAL_SPECS = [
    # (label, symX, y, z, dir_hint, radius_m)
    ("FRONT",   0.00,  0.92,  0.55, ( 0.0, 0.0,  1.0), 0.190),
    ("BELLY",   0.00,  0.20,  0.50, ( 0.0, 0.0,  1.0), 0.180),
    ("BACK",    0.00,  0.92, -0.35, ( 0.0, 0.0, -1.0), 0.190),
    ("LO-BACK", 0.00,  0.20, -0.25, ( 0.0, 0.0, -1.0), 0.180),
    ("R-HIP",   0.56, -0.10,  0.12, ( 1.0, 0.0,  0.0), 0.160),
    ("L-HIP",  -0.56, -0.10,  0.12, (-1.0, 0.0,  0.0), 0.160),
    ("R-THIGH", 0.35, -0.97,  0.34, ( 0.0, 0.0,  1.0), 0.145),
    ("L-THIGH",-0.35, -0.97,  0.34, ( 0.0, 0.0,  1.0), 0.145),
    ("R-CALF",  0.41, -1.72, -0.29, ( 0.0, 0.0, -1.0), 0.125),
    ("L-CALF", -0.41, -1.72, -0.29, ( 0.0, 0.0, -1.0), 0.125),
    ("R-ARM",   0.80,  0.62,  0.18, ( 0.0, 0.0,  1.0), 0.095),
    ("L-ARM",  -0.80,  0.62,  0.18, ( 0.0, 0.0,  1.0), 0.095),
]

# High-contrast Front-warm / Back-cool palettes (strictly disjoint from the
# neon-magenta gutter trap: R > 180 && B > 180 && G < 60).
WARM_PALETTE = np.array([
    [0.91, 0.28, 0.24],  # Red
    [0.95, 0.68, 0.16],  # Amber-Gold
    [0.18, 0.74, 0.42],  # Emerald Green
    [0.89, 0.43, 0.62],  # Warm Rose (G ~ 110)
], dtype=np.float64)

COOL_PALETTE = np.array([
    [0.20, 0.48, 0.88],  # Royal Blue
    [0.31, 0.34, 0.76],  # Indigo
    [0.58, 0.35, 0.78],  # Violet (R ~ 148, G ~ 89)
    [0.12, 0.68, 0.66],  # Teal
], dtype=np.float64)


class ResolvedDecal(NamedTuple):
    label: str
    center: np.ndarray      # (3,)
    n_c: np.ndarray         # (3,) outward unit normal
    u_c: np.ndarray         # (3,) viewer-right unit tangent
    v_c: np.ndarray         # (3,) world-up unit tangent
    radius: float
    face_geo_dist: np.ndarray  # (F,) geodesic distance from seed face
    sprite: np.ndarray      # (S, S, 4) float64 in [0, 1]


def load_font(size: int) -> ImageFont.FreeTypeFont:
    for path in (
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
    ):
        if os.path.isfile(path):
            return ImageFont.truetype(path, size=size)
    return ImageFont.load_default()


def render_decal_sprite(label: str, size: int = SPRITE_SIZE) -> np.ndarray:
    """Render a 2x-supersampled anti-aliased RGBA Tissot circle decal sprite."""
    ss = size * 2
    img = Image.new("RGBA", (ss, ss), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    cx = cy = ss / 2.0
    r_outer = ss * 0.485

    def circ(r: float, **kwargs) -> None:
        draw.ellipse([cx - r, cy - r, cx + r, cy + r], **kwargs)

    # Outer dark ring -> crisp white ring -> dark translucent interior
    circ(r_outer, fill=(18, 18, 22, 245))
    circ(r_outer * 0.965, fill=(248, 248, 250, 250))
    circ(r_outer * 0.915, fill=(38, 26, 36, 200))

    # Hairline crosshairs
    lw = max(2, int(ss * 0.005))
    draw.line([cx - r_outer * 0.89, cy, cx + r_outer * 0.89, cy], fill=(235, 235, 240, 140), width=lw)
    draw.line([cx, cy - r_outer * 0.89, cx, cy + r_outer * 0.89], fill=(235, 235, 240, 140), width=lw)

    # Inner gold reference circle
    circ(r_outer * 0.56, outline=(245, 205, 50, 235), width=max(3, int(ss * 0.011)))

    # Bright yellow UP arrow
    shaft_w = r_outer * 0.13
    head_w = r_outer * 0.30
    tip_y = cy - r_outer * 0.84
    neck_y = cy - r_outer * 0.50
    base_y = cy - r_outer * 0.20
    draw.polygon(
        [
            (cx, tip_y),
            (cx + head_w, neck_y),
            (cx + shaft_w, neck_y),
            (cx + shaft_w, base_y),
            (cx - shaft_w, base_y),
            (cx - shaft_w, neck_y),
            (cx - head_w, neck_y),
        ],
        fill=(255, 235, 20, 255),
        outline=(15, 15, 15, 255),
    )

    # Bold center label
    font = load_font(int(ss * (0.165 if len(label) <= 5 else 0.135)))
    stroke_w = int(ss * 0.014)
    bb = draw.textbbox((0, 0), label, font=font, stroke_width=stroke_w)
    tx = cx - (bb[2] - bb[0]) / 2.0 - bb[0]
    ty = cy + r_outer * 0.02 - (bb[3] - bb[1]) / 2.0 - bb[1]
    draw.text((tx, ty), label, font=font, fill=(255, 255, 255, 255), stroke_width=stroke_w, stroke_fill=(15, 15, 20, 255))

    # Secondary upright tag "UP ^"
    sub_font = load_font(int(ss * 0.105))
    sub_stroke = int(ss * 0.010)
    sb = draw.textbbox((0, 0), "UP ^", font=sub_font, stroke_width=sub_stroke)
    sx = cx - (sb[2] - sb[0]) / 2.0 - sb[0]
    sy = cy + r_outer * 0.48 - (sb[3] - sb[1]) / 2.0 - sb[1]
    draw.text((sx, sy), "UP ^", font=sub_font, fill=(255, 230, 45, 255), stroke_width=sub_stroke, stroke_fill=(15, 15, 20, 255))

    img = img.resize((size, size), Image.Resampling.LANCZOS)
    return np.asarray(img, dtype=np.float64) / 255.0


def smoothstep(e0: float, e1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def build_face_geodesic_graph(welded: trimesh.Trimesh) -> sparse.csr_matrix:
    """Build weighted dual face adjacency graph across all welded 3D edges (including UV seams)."""
    adj = welded.face_adjacency
    centers = welded.triangles_center
    weights = np.linalg.norm(centers[adj[:, 0]] - centers[adj[:, 1]], axis=1)
    n_faces = len(welded.faces)
    rows = np.concatenate([adj[:, 0], adj[:, 1]])
    cols = np.concatenate([adj[:, 1], adj[:, 0]])
    data = np.concatenate([weights, weights])
    return sparse.csr_matrix((data, (rows, cols)), shape=(n_faces, n_faces))


def resolve_decals(
    welded: trimesh.Trimesh,
    dual_graph: sparse.csr_matrix,
    bbox_cx: float,
) -> list[ResolvedDecal]:
    """Snap each decal onto the closest front-facing 3D surface point via trimesh + scipy dijkstra."""
    face_normals = welded.face_normals
    vert_normals = welded.vertex_normals
    resolved: list[ResolvedDecal] = []

    for label, sym_x, y, z, dir_hint, radius in DECAL_SPECS:
        hint = np.asarray(dir_hint, dtype=np.float64)
        hint /= np.linalg.norm(hint)
        target = np.array([[sym_x + bbox_cx, y, z]], dtype=np.float64)

        # Restrict closest-point snap to faces pointing in the requested hemisphere
        front_ids = np.flatnonzero(face_normals @ hint > 0.25)
        sub = welded.submesh([front_ids], append=True)
        closest, _, local_tri = trimesh.proximity.closest_point(sub, target)
        seed_face = int(front_ids[int(local_tri[0])])
        center = closest[0]

        # Interpolate smooth welded normal at snapped surface point
        tri_pts = welded.triangles[seed_face : seed_face + 1]
        bary = trimesh.triangles.points_to_barycentric(tri_pts, closest)[0]
        n_c = bary @ vert_normals[welded.faces[seed_face]]
        n_c /= np.linalg.norm(n_c)

        # Orthonormal surface tangent frame (u_c = viewer right, v_c = world up projected onto tangent plane)
        up = np.array([0.0, 1.0, 0.0], dtype=np.float64)
        v_c = up - np.dot(up, n_c) * n_c
        v_c /= np.linalg.norm(v_c)
        u_c = np.cross(v_c, n_c)
        u_c /= np.linalg.norm(u_c)

        geo_dist = dijkstra(dual_graph, directed=False, indices=seed_face, limit=3.5 * radius)
        sprite = render_decal_sprite(label, SPRITE_SIZE)
        resolved.append(ResolvedDecal(label, center, n_c, u_c, v_c, radius, geo_dist, sprite))
        print(
            f"Decal {label:7s} -> center=({center[0]:+.3f},{center[1]:+.3f},{center[2]:+.3f}) "
            f"N=({n_c[0]:+.2f},{n_c[1]:+.2f},{n_c[2]:+.2f}) seedFace={seed_face}"
        )
    return resolved


def evaluate_surface_batch(
    pts: np.ndarray,
    norms: np.ndarray,
    face_ids: np.ndarray,
    bbox_cx: float,
    bbox_cy: float,
    decals: list[ResolvedDecal],
) -> np.ndarray:
    """Vectorized 3D surface color + osculating-circle geodesic-arc decal evaluation."""
    x_sym = pts[:, 0] - bbox_cx
    y_rel = pts[:, 1] - bbox_cy

    # 1. Smooth Front-warm / Back-cool rainbow bands
    band_idx = np.floor(y_rel / 0.20).astype(np.int64) % 4
    front_w = smoothstep(-0.25, 0.25, norms[:, 2])[:, None]
    rgb = COOL_PALETTE[band_idx] * (1.0 - front_w) + WARM_PALETTE[band_idx] * front_w

    # 2. 0.20 m horizontal iso-height ruler lines & vertical X-plane grid lines
    mod_y = np.mod(y_rel, 0.20)
    dist_y = np.minimum(mod_y, 0.20 - mod_y)
    mod_x = np.mod(x_sym, 0.20)
    dist_x = np.minimum(mod_x, 0.20 - mod_x)

    alpha_y = 1.0 - smoothstep(0.0032, 0.0052, dist_y)
    alpha_x = np.where(np.abs(x_sym) > 0.018, 1.0 - smoothstep(0.0032, 0.0052, dist_x), 0.0)
    line_alpha = (np.maximum(alpha_y, alpha_x) * 0.88)[:, None]
    rgb = rgb * (1.0 - line_alpha) + 0.08 * line_alpha

    # 3. Symmetry-centered dashed X=0 centerline on front/back torso (y > -0.35)
    center_mask = (pts[:, 1] > -0.35) & (np.abs(norms[:, 2]) > 0.45) & (np.abs(x_sym) < 0.010)
    if np.any(center_mask):
        idx = np.flatnonzero(center_mask)
        dash_edge = (1.0 - smoothstep(0.0055, 0.0075, np.abs(x_sym[idx])))[:, None]
        is_white = (np.floor(y_rel[idx] / 0.055).astype(np.int64) % 2) == 0
        dash_col = np.where(is_white, 0.98, 0.06)[:, None]
        rgb[idx] = rgb[idx] * (1.0 - dash_edge) + dash_col * dash_edge

    # 4. Exact per-pixel geodesic-arc Tissot decals (zero face-centroid culling)
    for dec in decals:
        cand = np.flatnonzero(dec.face_geo_dist[face_ids] <= 3.2 * dec.radius)
        if cand.size == 0:
            continue
        d = pts[cand] - dec.center
        keep = np.einsum("ij,ij->i", d, d) <= (1.35 * dec.radius) ** 2
        if not np.any(keep):
            continue
        cand = cand[keep]
        d = d[keep]

        keep_n = (norms[cand] @ dec.n_c) >= -0.15
        if not np.any(keep_n):
            continue
        cand = cand[keep_n]
        d = d[keep_n]

        u0 = d @ dec.u_c
        v0 = d @ dec.v_c
        w0 = d @ dec.n_c
        keep_w = w0 >= -1.25 * dec.radius
        if not np.any(keep_w):
            continue
        cand = cand[keep_w]
        u0, v0, w0 = u0[keep_w], v0[keep_w], w0[keep_w]

        r_tan = np.hypot(u0, v0)
        chord = np.sqrt(r_tan * r_tan + w0 * w0)
        theta = np.where(r_tan > 1e-8, 2.0 * np.arctan2(np.abs(w0), r_tan), 0.0)
        half_theta = 0.5 * theta
        arc_scale = np.where(theta > 1e-6, half_theta / np.sin(np.where(theta > 1e-6, half_theta, 1.0)), 1.0)
        r_arc = chord * arc_scale

        in_disc = r_arc < dec.radius
        if not np.any(in_disc):
            continue
        cand = cand[in_disc]
        u0, v0, r_tan, r_arc = u0[in_disc], v0[in_disc], r_tan[in_disc], r_arc[in_disc]

        safe_r = np.where(r_tan > 1e-10, r_tan, 1.0)
        s = np.where(r_tan > 1e-10, (u0 / safe_r) * (r_arc / dec.radius), 0.0)
        t = np.where(r_tan > 1e-10, (v0 / safe_r) * (r_arc / dec.radius), 0.0)

        n_sp = dec.sprite.shape[0]
        fx = np.clip((s * 0.5 + 0.5) * (n_sp - 1), 0.0, n_sp - 1.0)
        fy = np.clip((0.5 - t * 0.5) * (n_sp - 1), 0.0, n_sp - 1.0)
        coords = np.vstack([fy, fx])

        da = ndimage.map_coordinates(dec.sprite[:, :, 3], coords, order=1, mode="nearest")
        vis = da > 1e-4
        if not np.any(vis):
            continue
        cand_v = cand[vis]
        coords_v = coords[:, vis]
        da_v = da[vis][:, None]
        d_rgb = np.column_stack([
            ndimage.map_coordinates(dec.sprite[:, :, c], coords_v, order=1, mode="nearest")
            for c in range(3)
        ])
        rgb[cand_v] = rgb[cand_v] * (1.0 - da_v) + d_rgb * da_v

    return np.clip(rgb, 0.0, 1.0)


def bake_atlas(
    uv_mesh: trimesh.Trimesh,
    welded: trimesh.Trimesh,
    decals: list[ResolvedDecal],
    bbox_cx: float,
    bbox_cy: float,
) -> np.ndarray:
    """Rasterize UV atlas via matplotlib C++ TriFinder with 4x4 SSAA and scipy EDT dilation."""
    uv = np.asarray(uv_mesh.visual.uv, dtype=np.float64)
    uv_faces = np.asarray(uv_mesh.faces, dtype=np.int64)
    welded_faces = np.asarray(welded.faces, dtype=np.int64)
    welded_verts = np.asarray(welded.vertices, dtype=np.float64)
    welded_norms = np.asarray(welded.vertex_normals, dtype=np.float64)

    # C++-backed planar triangulation lookup across all disconnected UV charts
    triang = mtri.Triangulation(uv[:, 0], uv[:, 1], uv_faces)
    trifinder = triang.get_trifinder()

    # Precompute 2D UV triangle inverses for vectorized barycentric coordinates
    a_uv = uv[uv_faces[:, 0]]
    b_uv = uv[uv_faces[:, 1]]
    c_uv = uv[uv_faces[:, 2]]
    ab_uv = b_uv - a_uv
    ac_uv = c_uv - a_uv
    det_uv = ab_uv[:, 0] * ac_uv[:, 1] - ab_uv[:, 1] * ac_uv[:, 0]

    # Pixel coordinates (x in [0..W-1], y in [0..H-1])
    xs = np.arange(ATLAS_SIZE, dtype=np.float64)
    ys = np.arange(ATLAS_SIZE, dtype=np.float64)
    grid_x, grid_y = np.meshgrid(xs, ys)

    accum_rgb = np.zeros((ATLAS_SIZE, ATLAS_SIZE, 3), dtype=np.float64)
    accum_cnt = np.zeros((ATLAS_SIZE, ATLAS_SIZE), dtype=np.int32)

    sub_offsets = (np.arange(SUPERSAMPLE, dtype=np.float64) + 0.5) / SUPERSAMPLE
    for sy in sub_offsets:
        v_grid = 1.0 - (grid_y + sy) / ATLAS_SIZE
        for sx in sub_offsets:
            u_grid = (grid_x + sx) / ATLAS_SIZE
            f_grid = trifinder(u_grid, v_grid)
            hit_mask = f_grid >= 0
            if not np.any(hit_mask):
                continue

            f_ids = f_grid[hit_mask]
            u_hit = u_grid[hit_mask]
            v_hit = v_grid[hit_mask]

            # Vectorized barycentrics in UV space
            du = u_hit - a_uv[f_ids, 0]
            dv = v_hit - a_uv[f_ids, 1]
            inv_det = 1.0 / det_uv[f_ids]
            wb = (du * ac_uv[f_ids, 1] - dv * ac_uv[f_ids, 0]) * inv_det
            wc = (ab_uv[f_ids, 0] * dv - ab_uv[f_ids, 1] * du) * inv_det
            wa = 1.0 - wb - wc

            wa = np.clip(wa, 0.0, 1.0)
            wb = np.clip(wb, 0.0, 1.0)
            wc = np.clip(wc, 0.0, 1.0)
            w_sum = wa + wb + wc
            wa /= w_sum
            wb /= w_sum
            wc /= w_sum

            wf = welded_faces[f_ids]
            pts = (
                welded_verts[wf[:, 0]] * wa[:, None]
                + welded_verts[wf[:, 1]] * wb[:, None]
                + welded_verts[wf[:, 2]] * wc[:, None]
            )
            norms = (
                welded_norms[wf[:, 0]] * wa[:, None]
                + welded_norms[wf[:, 1]] * wb[:, None]
                + welded_norms[wf[:, 2]] * wc[:, None]
            )
            norms /= np.maximum(np.linalg.norm(norms, axis=1, keepdims=True), 1e-12)

            rgb = evaluate_surface_batch(pts, norms, f_ids, bbox_cx, bbox_cy, decals)
            accum_rgb[hit_mask] += rgb
            accum_cnt[hit_mask] += 1

    covered = accum_cnt > 0
    atlas = np.zeros((ATLAS_SIZE, ATLAS_SIZE, 3), dtype=np.uint8)
    atlas[covered] = np.clip(
        np.rint((accum_rgb[covered] / accum_cnt[covered, None]) * 255.0), 0, 255
    ).astype(np.uint8)

    # Exact 2D Euclidean distance transform (scipy) for 16 px UV-island margin dilation
    dist, (near_y, near_x) = ndimage.distance_transform_edt(~covered, return_indices=True)
    dilate_mask = (~covered) & (dist <= DILATION_PX)
    atlas[dilate_mask] = atlas[near_y[dilate_mask], near_x[dilate_mask]]

    # Neon-magenta / black 8x8 checkerboard far-gutter diagnostic trap
    gutter_mask = (~covered) & (dist > DILATION_PX)
    checker = (((grid_x.astype(np.int32) // 8) + (grid_y.astype(np.int32) // 8)) % 2) == 0
    atlas[gutter_mask & checker] = (255, 0, 255)
    atlas[gutter_mask & (~checker)] = (0, 0, 0)
    return atlas


def render_3d_preview(obj_path: Path, atlas_path: Path, out_path: Path) -> None:
    """Render 4-angle orthographic textured 3D verification sheet via PyVista (VTK offscreen)."""
    pv_mesh = pv.read(str(obj_path))
    tex = pv.read_texture(str(atlas_path))
    bounds = pv_mesh.bounds
    center = np.array([
        0.5 * (bounds[0] + bounds[1]),
        0.5 * (bounds[2] + bounds[3]),
        0.5 * (bounds[4] + bounds[5]),
    ])
    height = bounds[3] - bounds[2]

    views = [
        ("Front (+Z, yaw 0 deg)", 0.0, 0.0),
        ("Right Flank (+X, yaw 90 deg)", 90.0, 0.0),
        ("Back (-Z, yaw 180 deg)", 180.0, 0.0),
        ("3/4 View (yaw 38, pitch 12)", 38.0, 12.0),
    ]

    pw, ph = 520, 920
    header_h = 46
    sheet = Image.new("RGB", (pw * 4, ph), (244, 244, 244))

    for i, (_, yaw_deg, pitch_deg) in enumerate(views):
        pl = pv.Plotter(off_screen=True, window_size=(pw, ph - header_h))
        pl.set_background("#f4f4f4")
        pl.add_mesh(pv_mesh, texture=tex, smooth_shading=True, ambient=0.72, diffuse=0.35, specular=0.05)

        yaw = np.deg2rad(yaw_deg)
        pitch = np.deg2rad(pitch_deg)
        dist = 10.0
        cam_dir = np.array([
            np.sin(yaw) * np.cos(pitch),
            np.sin(pitch),
            np.cos(yaw) * np.cos(pitch),
        ])
        pl.camera.focal_point = tuple(center)
        pl.camera.position = tuple(center + cam_dir * dist)
        pl.camera.up = (0.0, 1.0, 0.0)
        pl.camera.parallel_projection = True
        pl.camera.parallel_scale = height * 0.57
        img = pl.screenshot(return_img=True)
        pl.close()

        panel = Image.fromarray(img).convert("RGB")
        sheet.paste(panel, (i * pw, header_h))

    draw = ImageDraw.Draw(sheet)
    draw.rectangle([0, 0, pw * 4, header_h], fill=(24, 28, 38))
    font = load_font(18)
    for i, (title, _, _) in enumerate(views):
        if i > 0:
            draw.line([i * pw, 0, i * pw, ph], fill=(175, 180, 190), width=2)
        tb = draw.textbbox((0, 0), title, font=font)
        tw = tb[2] - tb[0]
        draw.text((i * pw + (pw - tw) / 2.0, 12), title, font=font, fill=(245, 247, 250))

    sheet.save(out_path, optimize=True)


def main() -> int:
    if not OBJ_PATH.is_file():
        raise FileNotFoundError(f"Missing OBJ: {OBJ_PATH}")

    # Load UV-preserving mesh and welded 3D geometry via trimesh
    uv_mesh = trimesh.load(str(OBJ_PATH), process=False, force="mesh")
    welded = trimesh.Trimesh(vertices=uv_mesh.vertices, faces=uv_mesh.faces, process=True)
    bbox_min, bbox_max = welded.bounds
    bbox_cx = 0.5 * (bbox_min[0] + bbox_max[0])
    bbox_cy = 0.5 * (bbox_min[1] + bbox_max[1])

    dual_graph = build_face_geodesic_graph(welded)
    decals = resolve_decals(welded, dual_graph, bbox_cx)

    atlas = bake_atlas(uv_mesh, welded, decals, bbox_cx, bbox_cy)
    Image.fromarray(atlas, mode="RGB").save(ATLAS_OUT, optimize=True)
    print(f"Wrote {ATLAS_OUT} ({atlas.shape[1]}x{atlas.shape[0]})")

    render_3d_preview(OBJ_PATH, ATLAS_OUT, PREVIEW_OUT)
    print(f"Wrote {PREVIEW_OUT} (2080x920)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

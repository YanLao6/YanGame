"""Build the upper Japanese shrine architecture of Malevolent Shrine (V2).

Fixes from V1 visual review:
  1. FIXED GABLE CLIPPING BUG: Front/Back hipped skirt roof deck & red tiles
     now cleanly terminate at `GABLE_BASE_Z = 7.14m` right along `y = +-GABLE_Y`,
     leaving the entire triangular wooden slatted gable wall (`妻壁格子`) and
     carved trefoil pendant (`悬鱼`) 100% open and crystal clear!
  2. FINER, CRISPER CRIMSON CLAY TILES: 37 vertical columns on Front/Back +
     43 horizontal rows on Left/Right (`tile_r = 0.062m`) embedded halfway into
     the roof deck with realistic overlapping course steps & round `轩丸瓦` caps!
  3. REFINED GIANT HORNS: sleeker sweeping diagonal reach in Top View + bold
     inward-curving crescent silhouettes in Front View + deep sculpted annuli!
  4. DARKER CAVITY AO on apex horned skulls so their hollow eye sockets & nasal
     cavity pop crisply against the crimson ridge!
  5. SLEEKER SCULPTED CRIMSON CRESCENT CORNER FINIALS!
"""
import math
import bpy
import bmesh
from mathutils import Vector, Matrix, Euler

import config as C
import geom_utils as G


def _add_bracket_complex(bm_wood, base_pos: Vector, out_x: float, out_y: float):
    """3-tier traditional Japanese Dougong (masu + hijiki) bracket cluster."""
    G.add_beveled_box(bm_wood, base_pos + Vector((0, 0, 0.10)), Vector((0.52, 0.52, 0.20)), bevel=0.016)

    for dz, reach, arm_w, blk_s in [
        (0.27, 0.42, 0.22, 0.24),
        (0.49, 0.86, 0.20, 0.22),
        (0.70, 1.32, 0.18, 0.20),
    ]:
        if abs(out_x) > 0.1:
            len_x = 0.72 + reach
            cx = base_pos.x + out_x * (reach * 0.48)
            G.add_beveled_box(bm_wood, Vector((cx, base_pos.y, base_pos.z + dz)), Vector((len_x, arm_w, 0.14)), bevel=0.014)
            G.add_beveled_box(bm_wood, Vector((base_pos.x + out_x * (reach + 0.15), base_pos.y, base_pos.z + dz + 0.11)),
                              Vector((blk_s, blk_s + 0.04, 0.12)), bevel=0.012)
        if abs(out_y) > 0.1:
            len_y = 0.72 + reach
            cy = base_pos.y + out_y * (reach * 0.48)
            # Stagger Y-arm height by -0.010m so crossing X/Y arms have ZERO coplanar z-fighting!
            G.add_beveled_box(bm_wood, Vector((base_pos.x, cy, base_pos.z + dz)), Vector((arm_w, len_y, 0.128)), bevel=0.014)
            G.add_beveled_box(bm_wood, Vector((base_pos.x, base_pos.y + out_y * (reach + 0.15), base_pos.z + dz + 0.11)),
                              Vector((blk_s + 0.04, blk_s, 0.112)), bevel=0.012)
        if abs(out_x) > 0.1 and abs(out_y) > 0.1:
            diag_ang = math.atan2(out_y, out_x)
            d_len = 0.85 + reach * 1.25
            d_off = reach * 0.56
            dc = Vector((base_pos.x + out_x * d_off, base_pos.y + out_y * d_off, base_pos.z + dz + 0.018))
            G.add_beveled_box(bm_wood, dc, Vector((d_len, arm_w * 0.90, 0.118)),
                              rot_euler=Euler((0.0, 0.0, diag_ang), "XYZ"), bevel=0.014)


def _add_carved_gegyo_pendant(bm_wood, y_plane: float, face_sign: float):
    """Ornate sculpted Japanese trefoil/cloud-scroll shrine pendant (Gegyo) at gable apex."""
    tmp = bmesh.new()
    steps = 14
    rings_u = 14
    ring_list = []
    for i in range(steps):
        t = i / (steps - 1)
        z = 7.70 + t * 0.82
        if t < 0.25:
            w = 0.04 + 0.24 * (t / 0.25) ** 0.72
        elif t < 0.64:
            u = (t - 0.25) / 0.39
            w = 0.28 + 0.18 * math.sin(u * math.pi)
        else:
            u = (t - 0.64) / 0.36
            w = 0.28 * (1.0 - 0.52 * u) + 0.06 * math.sin(u * math.pi)
        thick = 0.11 + 0.03 * math.sin(t * math.pi)
        ring = []
        for j in range(rings_u):
            ang = 2.0 * math.pi * j / rings_u
            ca, sa = math.cos(ang), math.sin(ang)
            relief = 0.035 * (abs(sa) ** 2) * (1.0 - abs(ca))
            px = ca * w
            py = y_plane + face_sign * (0.05 + sa * thick + (relief if sa * face_sign > 0 else 0.0))
            ring.append(tmp.verts.new(Vector((px, py, z))))
        ring_list.append(ring)

    for i in range(steps - 1):
        for j in range(rings_u):
            jn = (j + 1) % rings_u
            tmp.faces.new((ring_list[i][j], ring_list[i][jn], ring_list[i + 1][jn], ring_list[i + 1][j]))
    c_bot = tmp.verts.new(Vector((0.0, y_plane + face_sign * 0.05, 7.60)))
    c_top = tmp.verts.new(Vector((0.0, y_plane + face_sign * 0.05, 8.54)))
    for j in range(rings_u):
        jn = (j + 1) % rings_u
        tmp.faces.new((c_bot, ring_list[0][jn], ring_list[0][j]))
        tmp.faces.new((c_top, ring_list[-1][j], ring_list[-1][jn]))

    for side in (-1.0, 1.0):
        pts = G.cubic_bezier(
            Vector((side * 0.14, y_plane + face_sign * 0.06, 8.24)),
            Vector((side * 0.48, y_plane + face_sign * 0.08, 8.22)),
            Vector((side * 0.55, y_plane + face_sign * 0.08, 7.96)),
            Vector((side * 0.28, y_plane + face_sign * 0.06, 7.88)),
            10,
        )
        rads = [0.068 * (1.0 - 0.35 * (k / 9.0)) for k in range(10)]
        G.add_lofted_tube(tmp, pts, rads, rings_u=8, oval_ratio=0.72)

    res = bmesh.ops.create_icosphere(tmp, subdivisions=2, radius=0.095)
    for v in res["verts"]:
        v.co.y *= 0.45
        v.co += Vector((0.0, y_plane + face_sign * 0.16, 8.12))

    G._merge_bmesh_into(tmp, bm_wood)
    tmp.free()


def _add_curved_tile_strip(bm_tiles, pts: list, radius: float, with_eave_cap: bool = True, rings_u: int = 7, courses: int = 10):
    """Crisp semi-cylindrical Japanese Marugawara barrel tile strip with overlapping
    stepped course ripples and embossed round Nokimarugawara eave-end medallion!
    """
    n = len(pts)
    if n < 2:
        return
    rads = []
    for i in range(n):
        t = i / (n - 1)
        # Sawtooth-like overlapping clay tile course steps!
        frac = (t * courses) % 1.0
        step_wave = 1.0 + 0.085 * (1.0 - frac)
        rads.append(radius * step_wave)

    G.add_lofted_tube(bm_tiles, pts, rads, rings_u=rings_u, oval_ratio=0.82, cap_start=True, cap_end=True)

    if with_eave_cap:
        t_dir = (pts[0] - pts[1]).normalized()
        c0 = pts[0] + t_dir * 0.015
        c1 = pts[0] + t_dir * 0.062
        G.add_lofted_tube(bm_tiles, [c0, c1], [radius * 1.15, radius * 1.02], rings_u=8, oval_ratio=1.0)


def _build_deck_panel(bm_deck, x_vals, y_vals, z_func, thick=0.14):
    """Build one clean, closed, manifold curved roof deck slab over grid (x_vals x y_vals)."""
    nx = len(x_vals) - 1
    ny = len(y_vals) - 1
    top_g, bot_g = [], []
    for wy in y_vals:
        t_row, b_row = [], []
        for wx in x_vals:
            wz = z_func(wx, wy)
            t_row.append(bm_deck.verts.new(Vector((wx, wy, wz))))
            b_row.append(bm_deck.verts.new(Vector((wx, wy, wz - thick))))
        top_g.append(t_row)
        bot_g.append(b_row)

    for iy in range(ny):
        for ix in range(nx):
            bm_deck.faces.new((top_g[iy][ix], top_g[iy][ix + 1], top_g[iy + 1][ix + 1], top_g[iy + 1][ix]))
            bm_deck.faces.new((bot_g[iy][ix], bot_g[iy + 1][ix], bot_g[iy + 1][ix + 1], bot_g[iy][ix + 1]))
    for ix in range(nx):
        bm_deck.faces.new((top_g[0][ix], bot_g[0][ix], bot_g[0][ix + 1], top_g[0][ix + 1]))
        bm_deck.faces.new((top_g[ny][ix + 1], bot_g[ny][ix + 1], bot_g[ny][ix], top_g[ny][ix]))
    for iy in range(ny):
        bm_deck.faces.new((top_g[iy + 1][0], bot_g[iy + 1][0], bot_g[iy][0], top_g[iy][0]))
        bm_deck.faces.new((top_g[iy][nx], bot_g[iy][nx], bot_g[iy + 1][nx], top_g[iy + 1][nx]))


def build_shrine_roof(root_col):
    col_ent = G.get_or_create_collection("Shrine_Entablature", root_col)
    col_roof = G.get_or_create_collection("Shrine_Roof", root_col)
    col_horns = G.get_or_create_collection("Shrine_Horns", root_col)

    created = {}

    # ==================================================================
    # 1. Weathered Wooden Entablature Beams, Keystones, Dougong Brackets
    # ==================================================================
    bm_wood = bmesh.new()
    bm_dark = bmesh.new()

    beam_levels = [
        (5.30, 0.28, 2.00, 0.42, 0.34),
        (5.66, 0.30, 2.10, 0.46, 0.46),
        (6.00, 0.24, 2.36, 0.44, 0.54),
    ]
    for zc, bh, hspan, thick, ext in beam_levels:
        full_len = (hspan + ext) * 2.0
        for sy in (-1.0, 1.0):
            G.add_beveled_box(bm_wood, Vector((0.0, sy * hspan, zc)), Vector((full_len, thick, bh)), bevel=0.018, wood_warp=0.008)
        for sx in (-1.0, 1.0):
            # Stagger perpendicular beam height by -0.016m -> zero coplanar corner z-fighting!
            G.add_beveled_box(bm_wood, Vector((sx * hspan, 0.0, zc)), Vector((thick, full_len, bh - 0.016)), bevel=0.018, wood_warp=0.008)

    # Central carved keystones & wall struts on all 4 faces (proud of beams -> 0 coplanar z-fighting!)
    for k in range(4):
        rot_m = Matrix.Rotation(k * math.pi * 0.5, 4, "Z")
        tmp_k = bmesh.new()
        G.add_beveled_box(tmp_k, Vector((0.0, -2.27, 5.42)), Vector((0.72, 0.24, 0.21)), bevel=0.016)
        G.add_beveled_box(tmp_k, Vector((0.0, -2.31, 5.65)), Vector((0.50, 0.28, 0.23)), bevel=0.016)
        G.add_beveled_box(tmp_k, Vector((0.0, -2.35, 5.89)), Vector((0.88, 0.32, 0.17)), bevel=0.016)
        for side in (-1.0, 1.0):
            G.add_beveled_box(tmp_k, Vector((side * 0.94, -2.26, 5.68)), Vector((0.24, 0.24, 0.41)), bevel=0.014)
        bmesh.ops.transform(tmp_k, matrix=rot_m, verts=tmp_k.verts[:])
        G._merge_bmesh_into(tmp_k, bm_wood)
        tmp_k.free()

    # 4 Major Corner Dougong Complexes + Intermediate Wall Brackets (staggered cleanly -> 0 z-fighting!)
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            _add_bracket_complex(bm_wood, Vector((sx * C.PILLAR_XY, sy * C.PILLAR_XY, 5.41)), sx, sy)
    for sy in (-1.0, 1.0):
        for ix in (-0.82, 0.82):
            _add_bracket_complex(bm_wood, Vector((ix, sy * 2.18, 5.46)), 0.0, sy)
    for sx in (-1.0, 1.0):
        for iy in (-0.82, 0.82):
            _add_bracket_complex(bm_wood, Vector((sx * 2.18, iy, 5.49)), sx, 0.0)

    # Outer purlin support ring under rafters
    for sy in (-1.0, 1.0):
        G.add_beveled_box(bm_dark, Vector((0.0, sy * 3.45, 6.24)), Vector((7.30, 0.28, 0.24)), bevel=0.016)
    for sx in (-1.0, 1.0):
        G.add_beveled_box(bm_dark, Vector((sx * 2.92, 0.0, 6.24)), Vector((0.28, 8.60, 0.24)), bevel=0.016)

    # ==================================================================
    # 2. Dense Radiating Underside Wooden Rafters (Taruki) & Fascia Beams
    # ==================================================================
    n_raf_x = 31
    for sy in (-1.0, 1.0):
        for i in range(n_raf_x):
            u = (i / (n_raf_x - 1)) * 2.0 - 1.0
            rx_outer = u * (C.EAVES_HALF_X - 0.08)
            rx_inner = u * 2.45
            y_in = sy * 2.02
            y_out = sy * (C.EAVES_HALF_Y - 0.06)
            z_in = 5.95 + 0.16 * (abs(u) ** 2)
            z_out = C.hip_skirt_z(rx_outer, y_out) - 0.16
            p0 = Vector((rx_inner, y_in, z_in))
            p1 = Vector((rx_outer, y_out, z_out))
            pm = p0.lerp(p1, 0.52) + Vector((0, 0, -0.06))
            G.add_lofted_tube(bm_dark, [p0, pm, p1], [0.060, 0.056, 0.050], rings_u=6, oval_ratio=1.15)

    n_raf_y = 33
    for sx in (-1.0, 1.0):
        for i in range(n_raf_y):
            u = (i / (n_raf_y - 1)) * 2.0 - 1.0
            ry_outer = u * (C.EAVES_HALF_Y - 0.14)
            ry_inner = u * 2.45
            x_in = sx * 2.02
            x_out = sx * (C.EAVES_HALF_X - 0.06)
            z_in = 5.95 + 0.16 * (abs(u) ** 2)
            z_out = C.main_slope_z(x_out, ry_outer) - 0.16
            p0 = Vector((x_in, ry_inner, z_in))
            p1 = Vector((x_out, ry_outer, z_out))
            pm = p0.lerp(p1, 0.52) + Vector((0, 0, -0.06))
            G.add_lofted_tube(bm_dark, [p0, pm, p1], [0.060, 0.056, 0.050], rings_u=6, oval_ratio=1.15)

    # Curved wooden eaves fascia beams (Kayaoi)
    for sy in (-1.0, 1.0):
        f_pts = [Vector((u * (C.EAVES_HALF_X - 0.02), sy * (C.EAVES_HALF_Y - 0.02),
                         C.hip_skirt_z(u * (C.EAVES_HALF_X - 0.02), sy * (C.EAVES_HALF_Y - 0.02)) - 0.13))
                 for u in [(i / 28.0) * 2.0 - 1.0 for i in range(29)]]
        G.add_lofted_tube(bm_wood, f_pts, [0.105] * len(f_pts), rings_u=8, oval_ratio=0.75)

    for sx in (-1.0, 1.0):
        f_pts = [Vector((sx * (C.EAVES_HALF_X - 0.02), u * (C.EAVES_HALF_Y - 0.02),
                         C.main_slope_z(sx * (C.EAVES_HALF_X - 0.02), u * (C.EAVES_HALF_Y - 0.02)) - 0.13))
                 for u in [(i / 32.0) * 2.0 - 1.0 for i in range(33)]]
        G.add_lofted_tube(bm_wood, f_pts, [0.105] * len(f_pts), rings_u=8, oval_ratio=0.75)

    created["beams_brackets"] = G.finalize_bmesh(bm_wood, "SM_WoodEntablature", col_ent, C.MAT_WOOD_WEATHERED, smooth=False)
    created["rafters"] = G.finalize_bmesh(bm_dark, "SM_WoodRafters", col_ent, C.MAT_WOOD_DARK, smooth=False)

    # ==================================================================
    # 3. Clean 3-Part Solid Irimoya Roof Deck (ZERO Gable-Wall Clipping!)
    #    - Main upper N-S roof (|y| <= GABLE_Y, |x| <= EAVES_HALF_X)
    #    - Front hipped skirt (y in [-EAVES_HALF_Y, -GABLE_Y])
    #    - Back hipped skirt (y in [+GABLE_Y, +EAVES_HALF_Y])
    # ==================================================================
    bm_deck = bmesh.new()

    # Main upper slopes between Front & Back gables (|y| <= GABLE_Y)
    x_main = [-C.EAVES_HALF_X + i * (2.0 * C.EAVES_HALF_X / 36.0) for i in range(37)]
    y_main = [-C.GABLE_Y + i * (2.0 * C.GABLE_Y / 24.0) for i in range(25)]
    _build_deck_panel(bm_deck, x_main, y_main, C.main_slope_z, thick=0.14)

    # Front & Back lower hipped skirts (strictly using hip_skirt_z inside hip lines, main_slope_z outside!)
    # Offset inner edge 0.04m into main deck & lower by 0.008m at seam -> 0 non-manifold edges, 0 z-fighting!
    def _skirt_deck_z(wx, wy):
        ax, ay = abs(wx), abs(wy)
        ty = max(0.0, min(1.0, (ay - C.GABLE_Y) / max(C.EAVES_HALF_Y - C.GABLE_Y, 1e-4)))
        hip_x = C.GABLE_HALF_X + (C.EAVES_HALF_X - C.GABLE_HALF_X) * ty
        if ax <= hip_x:
            return C.hip_skirt_z(wx, wy) - 0.006
        return C.main_slope_z(wx, wy) - 0.006

    for sy in (-1.0, 1.0):
        x_sk = [-C.EAVES_HALF_X + 0.006 + i * (2.0 * (C.EAVES_HALF_X - 0.006) / 36.0) for i in range(37)]
        y_in = C.GABLE_Y - 0.04
        if sy < 0:
            y_sk = [-C.EAVES_HALF_Y + i * ((C.EAVES_HALF_Y - y_in) / 14.0) for i in range(15)]
        else:
            y_sk = [y_in + i * ((C.EAVES_HALF_Y - y_in) / 14.0) for i in range(15)]
        _build_deck_panel(bm_deck, x_sk, y_sk, _skirt_deck_z, thick=0.13)

    created["roof_deck"] = G.finalize_bmesh(bm_deck, "SM_RoofDeck", col_roof, C.MAT_ROOF_TILE, smooth=True, merge_dist=0.0)

    # ==================================================================
    # 4. Crisp Finer 3D Japanese Crimson Clay Tiles (Hon-Gawara!)
    # ==================================================================
    bm_tiles = bmesh.new()
    tile_r = 0.062

    # A. Front (-Y) & Back (+Y) Hipped Skirt Tiles (39 crisp columns — terminates cleanly at GABLE_BASE_Z!)
    n_cols_fb = 39
    for sy in (-1.0, 1.0):
        for ic in range(n_cols_fb):
            u = (ic / (n_cols_fb - 1)) * 2.0 - 1.0
            tx = u * (C.EAVES_HALF_X - 0.12)
            ax = abs(tx)
            if ax <= C.GABLE_HALF_X:
                y_end_abs = C.GABLE_Y + 0.02  # stops cleanly at gable wall bottom!
            else:
                ty = min(0.95, (ax - C.GABLE_HALF_X) / max(C.EAVES_HALF_X - C.GABLE_HALF_X, 1e-4))
                y_end_abs = C.GABLE_Y + ty * (C.EAVES_HALF_Y - C.GABLE_Y)

            y_start_abs = C.EAVES_HALF_Y + 0.03
            if y_start_abs - y_end_abs < 0.20:
                continue

            pts = []
            segs = 12
            for s in range(segs):
                t = s / (segs - 1)
                wy = sy * (y_start_abs + t * (y_end_abs - y_start_abs))
                wz = C.hip_skirt_z(tx, wy) + tile_r * 0.25  # embedded halfway so clean semi-cylinder shows!
                pts.append(Vector((tx, wy, wz)))
            _add_curved_tile_strip(bm_tiles, pts, radius=tile_r, with_eave_cap=True, rings_u=7, courses=8)

    # B. Left (-X) & Right (+X) Main Slope Tiles (43 crisp horizontal rows in Top View!)
    n_rows_lr = 43
    for sx in (-1.0, 1.0):
        for ir in range(n_rows_lr):
            u = (ir / (n_rows_lr - 1)) * 2.0 - 1.0
            ty = u * (C.EAVES_HALF_Y - 0.14)
            ay = abs(ty)
            if ay <= C.GABLE_Y - 0.02:
                x_end_abs = 0.12
            else:
                frac_y = min(0.95, (ay - C.GABLE_Y) / max(C.EAVES_HALF_Y - C.GABLE_Y, 1e-4))
                x_end_abs = C.GABLE_HALF_X + frac_y * (C.EAVES_HALF_X - C.GABLE_HALF_X)

            x_start_abs = C.EAVES_HALF_X + 0.03
            if x_start_abs - x_end_abs < 0.20:
                continue

            pts = []
            segs = 14 if ay <= C.GABLE_Y else 8
            for s in range(segs):
                t = s / (segs - 1)
                wx = sx * (x_start_abs + t * (x_end_abs - x_start_abs))
                wz = C.main_slope_z(wx, ty) + tile_r * 0.25
                pts.append(Vector((wx, ty, wz)))
            _add_curved_tile_strip(bm_tiles, pts, radius=tile_r, with_eave_cap=True, rings_u=7, courses=11 if ay <= C.GABLE_Y else 5)

    created["roof_tiles"] = G.finalize_bmesh(bm_tiles, "SM_RoofTiles", col_roof, C.MAT_ROOF_TILE, smooth=True)

    # ==================================================================
    # 5. Central Main Ridge (Omune), 4 Diagonal Hip Ridges (Sumimune),
    #    Cross-Gable Bars & Sleek Upturned Crimson Crescent Corner Finials
    # ==================================================================
    bm_ridge = bmesh.new()

    # Main central N-S ridge beam along X=0, Y in [-GABLE_Y, +GABLE_Y]
    main_pts_base = [Vector((0.0, -C.GABLE_Y - 0.04 + t * (2.0 * C.GABLE_Y + 0.08), C.RIDGE_Z + 0.06)) for t in [i / 14.0 for i in range(15)]]
    main_pts_cap = [Vector((0.0, -C.GABLE_Y - 0.05 + t * (2.0 * C.GABLE_Y + 0.10), C.RIDGE_Z + 0.23)) for t in [i / 14.0 for i in range(15)]]
    G.add_lofted_tube(bm_ridge, main_pts_base, [0.22] * len(main_pts_base), rings_u=10, oval_ratio=0.72)
    G.add_lofted_tube(bm_ridge, main_pts_cap, [0.155] * len(main_pts_cap), rings_u=12, ring_ridges_amp=0.05, ring_ridges_freq=20.0, ring_ridges_fade_end=1.0)

    # Horizontal crimson eaves flashing beam right along base of Front & Back gables!
    for sy in (-1.0, 1.0):
        cb_pts = [Vector((u * (C.GABLE_HALF_X + 0.04), sy * (C.GABLE_Y + 0.05),
                          C.hip_skirt_z(u * (C.GABLE_HALF_X + 0.04), sy * (C.GABLE_Y + 0.05)) + 0.08))
                  for u in [(i / 16.0) * 2.0 - 1.0 for i in range(17)]]
        G.add_lofted_tube(bm_ridge, cb_pts, [0.125] * len(cb_pts), rings_u=8, oval_ratio=0.80)

    # 4 Diagonal Hip Ridges + Sleek Sculpted Crimson Crescent Corner Finials!
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            hip_pts, hip_rads = [], []
            n_hip = 18
            for i in range(n_hip):
                t = i / (n_hip - 1)
                hx = sx * (C.GABLE_HALF_X + t * (C.EAVES_HALF_X - C.GABLE_HALF_X + 0.26))
                hy = sy * (C.GABLE_Y + t * (C.EAVES_HALF_Y - C.GABLE_Y + 0.30))
                hz = C.main_slope_z(min(abs(hx), C.EAVES_HALF_X) * sx, min(abs(hy), C.EAVES_HALF_Y) * sy) + 0.10
                if t > 0.80:
                    u_tip = (t - 0.80) / 0.20
                    hz += 0.22 * (u_tip ** 1.7)
                hip_pts.append(Vector((hx, hy, hz)))
                hip_rads.append(0.155 - 0.03 * t)
            G.add_lofted_tube(bm_ridge, hip_pts, hip_rads, rings_u=10, oval_ratio=0.88)

            # Iconic compact upturned crescent horn finial at the roof corner tip (matches Image 1!)
            tip_base = hip_pts[-1]
            # Smooth continuous crescent arc sweeping from outer point through saddle to inner spur
            cres_pts = G.cubic_bezier(
                tip_base + Vector((sx * 0.26, sy * 0.30, 0.36)),
                tip_base + Vector((sx * 0.16, sy * 0.18, 0.04)),
                tip_base + Vector((-sx * 0.04, -sy * 0.04, 0.02)),
                tip_base + Vector((-sx * 0.09, -sy * 0.11, 0.32)),
                15,
            )
            cres_rads = [0.015 + 0.082 * math.sin((k / 14.0) * math.pi) for k in range(15)]
            G.add_lofted_tube(bm_ridge, cres_pts, cres_rads, rings_u=10, oval_ratio=0.82)

    # ==================================================================
    # 6. Front (-Y) & Back (+Y) Triangular Concave Gables (Hafu) — 100% OPEN & CRISP!
    # ==================================================================
    bm_gable_wood = bmesh.new()
    bm_apex_skulls = bmesh.new()
    cav_apex = bm_apex_skulls.loops.layers.color.new("CavityAO")

    for sy in (-1.0, 1.0):
        # Offset gable wall front plane +0.025m outside GABLE_Y so zero coplanar overlap with RoofDeck!
        y_wall = sy * (C.GABLE_Y + 0.025)
        y_barge = sy * (C.GABLE_Y + 0.19)

        # Solid closed watertight triangular wooden backing wall (`妻壁`)!
        tmp_w = bmesh.new()
        n_seg = 16
        front_v, back_v, bot_f, bot_b = [], [], [], []
        for i in range(n_seg + 1):
            u = (i / n_seg) * 2.0 - 1.0
            gx = u * (C.GABLE_HALF_X - 0.08)
            gz = C.gable_profile_z(abs(gx)) - 0.05
            z_b = C.GABLE_BASE_Z - 0.14
            front_v.append(tmp_w.verts.new(Vector((gx, y_wall, gz))))
            back_v.append(tmp_w.verts.new(Vector((gx, y_wall - sy * 0.24, gz))))
            bot_f.append(tmp_w.verts.new(Vector((gx, y_wall, z_b))))
            bot_b.append(tmp_w.verts.new(Vector((gx, y_wall - sy * 0.24, z_b))))
        for i in range(n_seg):
            tmp_w.faces.new((bot_f[i], bot_f[i + 1], front_v[i + 1], front_v[i]))
            tmp_w.faces.new((bot_b[i + 1], bot_b[i], back_v[i], back_v[i + 1]))
            tmp_w.faces.new((front_v[i], front_v[i + 1], back_v[i + 1], back_v[i]))
            tmp_w.faces.new((bot_b[i], bot_b[i + 1], bot_f[i + 1], bot_f[i]))
        # Close left & right side end-caps so boundary_edges == 0!
        tmp_w.faces.new((bot_f[0], front_v[0], back_v[0], bot_b[0]))
        tmp_w.faces.new((bot_f[-1], bot_b[-1], back_v[-1], front_v[-1]))
        bmesh.ops.recalc_face_normals(tmp_w, faces=tmp_w.faces[:])
        G._merge_bmesh_into(tmp_w, bm_gable_wood)
        tmp_w.free()

        # Crisp fine vertical slatted wood lattice (`格子`) + horizontal beams across the gable!
        n_slats = 25
        for si in range(n_slats):
            u = (si / (n_slats - 1)) * 2.0 - 1.0
            sx_pos = u * (C.GABLE_HALF_X - 0.24)
            z_top = C.gable_profile_z(abs(sx_pos)) - 0.10
            z_bot = C.GABLE_BASE_Z - 0.04
            if z_top - z_bot > 0.12:
                G.add_beveled_box(
                    bm_gable_wood,
                    Vector((sx_pos, y_wall + sy * 0.04, 0.5 * (z_top + z_bot))),
                    Vector((0.052, 0.065, z_top - z_bot)),
                    bevel=0.008,
                )
        for hz_bar in (7.44, 7.78):
            span_w = C.GABLE_HALF_X * max(0.25, (C.RIDGE_Z - hz_bar) / (C.RIDGE_Z - C.GABLE_BASE_Z)) * 1.72
            G.add_beveled_box(bm_gable_wood, Vector((0.0, y_wall + sy * 0.06, hz_bar)), Vector((span_w, 0.08, 0.072)), bevel=0.01)

        # Carved ornate trefoil wooden pendant (`悬鱼 / Gegyo`) hanging cleanly from apex!
        _add_carved_gegyo_pendant(bm_gable_wood, y_wall + sy * 0.05, sy)

        # Double-layered sweeping concave gable bargeboards (red outer + dark carved wood inner trim)
        for side in (-1.0, 1.0):
            red_pts, red_rads = [], []
            wood_pts, wood_rads = [], []
            n_bg = 18
            for i in range(n_bg):
                t = i / (n_bg - 1)
                bx = side * t * (C.GABLE_HALF_X + 0.22)
                bz = C.gable_profile_z(min(abs(bx), C.GABLE_HALF_X))
                if t > 0.85:
                    bz += 0.05 * ((t - 0.85) / 0.15) ** 1.5
                red_pts.append(Vector((bx, y_barge, bz + 0.09)))
                red_rads.append(0.145 * (1.0 - 0.12 * t))
                wood_pts.append(Vector((bx, y_barge - sy * 0.04, bz - 0.085)))
                wood_rads.append(0.112 * (1.0 - 0.12 * t))
            G.add_lofted_tube(bm_ridge, red_pts, red_rads, rings_u=10, oval_ratio=0.78)
            G.add_lofted_tube(bm_gable_wood, wood_pts, wood_rads, rings_u=8, oval_ratio=0.76)

    # Winged Onigawara Pedestal Saddle (organic curved saddle + flared wings, no boxy rectangle!)
        G.add_lofted_tube(
            bm_ridge,
            [Vector((-0.34, y_barge - sy * 0.06, C.RIDGE_Z + 0.18)),
             Vector((0.0, y_barge - sy * 0.04, C.RIDGE_Z + 0.24)),
             Vector((0.34, y_barge - sy * 0.06, C.RIDGE_Z + 0.18))],
            [0.14, 0.20, 0.14], rings_u=10, oval_ratio=0.88,
        )
        for side in (-1.0, 1.0):
            w_pts = G.cubic_bezier(
                Vector((side * 0.18, y_barge - sy * 0.06, C.RIDGE_Z + 0.14)),
                Vector((side * 0.46, y_barge - sy * 0.05, C.RIDGE_Z + 0.20)),
                Vector((side * 0.54, y_barge - sy * 0.05, C.RIDGE_Z + 0.40)),
                Vector((side * 0.32, y_barge - sy * 0.06, C.RIDGE_Z + 0.46)),
                10,
            )
            G.add_lofted_tube(bm_ridge, w_pts, [0.10 - 0.028 * (k / 9.0) for k in range(10)], rings_u=8, oval_ratio=0.72)

        # HERO APEX HORNED DEMON SKULL (seated snugly onto the onigawara saddle, tips at Z=10.0m!)
        yaw_sk = 0.0 if sy < 0 else math.pi
        m_apex = Matrix.Translation((0.0, y_barge + sy * 0.06, C.RIDGE_Z + 0.44)) @ Euler((0.04, 0.0, yaw_sk), "XYZ").to_matrix().to_4x4()
        G.add_human_skull(bm_apex_skulls, m_apex, scale=1.96, with_horns=True, horn_scale=1.02, detail=2, cav_layer=cav_apex)

    created["roof_ridges"] = G.finalize_bmesh(bm_ridge, "SM_RoofRidges", col_roof, C.MAT_ROOF_RIDGE, smooth=True)
    created["gable_wood"] = G.finalize_bmesh(bm_gable_wood, "SM_GableWoodwork", col_roof, C.MAT_WOOD_WEATHERED, smooth=False)
    created["apex_skulls"] = G.finalize_bmesh(bm_apex_skulls, "SM_ApexHornedSkulls", col_roof, C.MAT_BONE_AGED, smooth=True)

    # ==================================================================
    # 7. ALL 12 GIANT RINGED CURVED ROOF HORNS (Refined for BOTH Front & Top Views!)
    # ==================================================================
    bm_horns = bmesh.new()
    uv_h = bm_horns.loops.layers.uv.new("UVMap")
    vcol_h = bm_horns.loops.layers.color.new("HornGrad")

    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            # --- PAIR 1 (OUTER): 4 MASSIVE DIAGONAL CORNER HIP HORNS ---
            # Sleeker sweeping diagonal reach along the 4 hip ridges (matches Top View!)
            # curving strongly up & gracefully inward (matches Front View outermost horns!)
            x0_o, y0_o = sx * 2.66, sy * 3.30
            z0_o = C.main_slope_z(x0_o, y0_o) - 0.16
            G.add_curved_horn(
                bm_horns,
                p0=Vector((x0_o, y0_o, z0_o)),
                p1=Vector((sx * 3.74, sy * 4.52, z0_o + 0.24)),
                p2=Vector((sx * 4.42, sy * 5.24, 8.08)),
                p3=Vector((sx * 3.92, sy * 4.82, 9.02)),
                r_base=0.33, r_tip=0.012,
                steps=28, rings_u=18, ring_amp=0.082, ring_freq=17.0,
                uv_layer=uv_h, vcol_layer=vcol_h,
            )

            # --- PAIR 2 (MIDDLE): 4 MASSIVE CROSS-GABLE FLANKING HORNS ---
            # Sweeps proudly outward in X along the gable shoulder (exact Top View flanking horns!)
            # and arcs majestically UP & IN (exact Front View middle horn pair!)
            x0_m, y0_m = sx * 1.62, sy * 2.66
            z0_m = C.main_slope_z(x0_m, y0_m) - 0.18
            G.add_curved_horn(
                bm_horns,
                p0=Vector((x0_m, y0_m, z0_m)),
                p1=Vector((sx * 2.72, sy * 2.78, z0_m + 0.26)),
                p2=Vector((sx * 3.18, sy * 2.86, 8.56)),
                p3=Vector((sx * 2.58, sy * 2.74, 9.42)),
                r_base=0.32, r_tip=0.012,
                steps=28, rings_u=18, ring_amp=0.082, ring_freq=17.0,
                uv_layer=uv_h, vcol_layer=vcol_h,
            )

            # --- PAIR 3 (INNER): 4 TALL INNER-RIDGE HORNS ---
            # Frames the central apex horned skull cleanly in Front View & Top View!
            x0_i, y0_i = sx * 0.66, sy * 2.38
            z0_i = C.main_slope_z(x0_i, y0_i) - 0.18
            G.add_curved_horn(
                bm_horns,
                p0=Vector((x0_i, y0_i, z0_i)),
                p1=Vector((sx * 1.40, sy * 2.50, z0_i + 0.28)),
                p2=Vector((sx * 1.76, sy * 2.54, 9.04)),
                p3=Vector((sx * 1.30, sy * 2.40, 9.78)),
                r_base=0.28, r_tip=0.011,
                steps=26, rings_u=16, ring_amp=0.078, ring_freq=15.0,
                uv_layer=uv_h, vcol_layer=vcol_h,
            )

    created["roof_horns"] = G.finalize_bmesh(bm_horns, "SM_RoofGiantHorns", col_horns, C.MAT_HORN, smooth=True, auto_uv=False)

    return created

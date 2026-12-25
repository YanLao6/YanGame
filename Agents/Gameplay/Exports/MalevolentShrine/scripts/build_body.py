"""Build the 4-way symmetric lower architecture of Malevolent Shrine (V2).

Fixes from V1 visual review:
  1. Compacted central structural core so it NEVER intersects the throat cavern;
     deep throat fades via CavityAO into pitch-black abyssal darkness!
  2. Refined jaw geometry: sleeker sculpted maxilla/mandible tucked cleanly
     between the corner pillars; ONLY the upper jaw arch & fangs flare outward
     as a fierce overbite brow so Left & Right side jaws match Image 1's iconic
     upper-jaw-and-fang side silhouette (zero puffy X-shaped lower loops!).
  3. Wider, tightly-packed chiseled front incisors + bold razor curved fangs!
  4. Rounded organic mound bed tucked inside the bone perimeter (no flat square corners!),
     grounded cleanly at Z = 0.000!
  5. Hero bull skulls & human skulls with dark CavityAO sockets, oriented directly
     matching Image 1 (Front) and wrapping out around all 4 sides matching Image 2 (Top)!
  6. Bull skull horns routed to M_Horn_Ringed for authentic dark-base -> ivory-tip shading!
"""
import math
import random
import bpy
import bmesh
from mathutils import Vector, Matrix, Euler, noise

import config as C
import geom_utils as G


def _build_single_mouth(bm_jaws, cav_jaws, bm_teeth, bm_throat, cav_throat, bm_tongue, rot_z: float):
    """Build one complete giant gaping demon mouth facing -Y, then rotate by rot_z."""
    rot_m = Matrix.Rotation(rot_z, 4, "Z")

    def xform(bm_tmp, dst_bm, cav_dst=None):
        bmesh.ops.transform(bm_tmp, matrix=rot_m, verts=bm_tmp.verts[:])
        G._merge_bmesh_into(bm_tmp, dst_bm, cav_layer=cav_dst)
        bm_tmp.free()

    # ------------------------------------------------------------------
    # 1. Sculpted Skeletal Upper & Lower Jaw Bone Arches (Matches Image 1!)
    #    - Upper jaw arches up between pillars and juts forward as a bold
    #      overbite brow (y = -2.86m at crest -> projects cleanly past the
    #      +-2.07m corner pillars when viewed from the perpendicular side!).
    #    - Lower jaw & cheek hinges tuck neatly at y = -2.02..-2.18m so they
    #      NEVER poke out sideways past the vertical pillars!
    # ------------------------------------------------------------------
    tmp_j = bmesh.new()
    tmp_jc = tmp_j.loops.layers.color.new("CavityAO")

    # Upper jaw sculpted bone brow arch (slightly rounder arch so side-peeking jaws match Image 1!)
    n_u = 23
    u_pts, u_rads = [], []
    for i in range(n_u):
        frac = (i / (n_u - 1)) * 2.0 - 1.0  # -1..+1
        ang = frac * (math.pi * 0.50)
        ca = max(0.0, math.cos(ang))
        jx = math.sin(ang) * 1.44
        jz = 3.62 + (ca ** 0.74) * 1.36  # fuller rounded arch crest at Z=4.98m!
        # Bold forward overbite brow crest (y = -2.84m at front center, tucking cleanly to -1.94m at sides)
        jy = -(1.94 + 0.90 * (ca ** 0.68))
        u_pts.append(Vector((jx, jy, jz)))
        r = 0.175 + 0.080 * ca + 0.025 * abs(math.sin(frac * 6.5 * math.pi))
        u_rads.append(r)

    G.add_lofted_tube(
        tmp_j, u_pts, u_rads,
        rings_u=14, oval_ratio=0.80,
        flute_amp=0.06, flute_count=6,
        noise_amp=0.05, noise_scale=3.4,
    )

    # Secondary upper alveolar gum/socket ridge right above tooth roots
    ug_pts, ug_rads = [], []
    for i in range(19):
        frac = (i / 18.0) * 2.0 - 1.0
        ang = frac * (math.pi * 0.48)
        ca = max(0.0, math.cos(ang))
        ug_pts.append(Vector((math.sin(ang) * 1.32, -(1.92 + 0.84 * (ca ** 0.70)), 3.55 + (ca ** 0.74) * 1.22)))
        ug_rads.append(0.135 + 0.032 * abs(math.sin(frac * 6.0 * math.pi)))
    G.add_lofted_tube(tmp_j, ug_pts, ug_rads, rings_u=12, noise_amp=0.055, noise_scale=4.5)

    # Lower jaw bone mandible (tucked cleanly inside pillar plane y = -2.14m so side silhouette stays crisp!)
    n_l = 21
    l_pts, l_rads = [], []
    for i in range(n_l):
        frac = (i / (n_l - 1)) * 2.0 - 1.0
        ang = frac * (math.pi * 0.50)
        ca = max(0.0, math.cos(ang))
        jx = math.sin(ang) * 1.36
        jz = 2.75 - ca * 1.38  # chin rests cleanly at Z = 1.37m above stairs!
        jy = -(1.90 + 0.28 * (ca ** 0.85))  # stays inside +-2.18m!
        l_pts.append(Vector((jx, jy, jz)))
        r = 0.165 + 0.065 * ca + 0.020 * abs(math.sin(frac * 5.5 * math.pi))
        l_rads.append(r)

    G.add_lofted_tube(
        tmp_j, l_pts, l_rads,
        rings_u=14, oval_ratio=0.82,
        flute_amp=0.05, flute_count=5,
        noise_amp=0.05, noise_scale=3.8,
    )

    # Sculpted vertical jaw-hinge / cheek tendon folds tucked cleanly inside the corner pillars
    for side in (-1.0, 1.0):
        for k_idx, (dy_off, rad_mul) in enumerate([(0.0, 1.0), (0.16, 0.78)]):
            c_pts, c_rads = [], []
            for s in range(10):
                t = s / 9.0
                cx = side * (1.35 + 0.05 * math.sin(t * math.pi) - k_idx * 0.13)
                cy = -(1.92 + 0.06 * math.sin(t * math.pi)) + dy_off
                cz = 2.25 + t * 1.55
                c_pts.append(Vector((cx, cy, cz)))
                c_rads.append((0.155 + 0.03 * math.sin(t * math.pi * 2.0)) * rad_mul)
            G.add_lofted_tube(tmp_j, c_pts, c_rads, rings_u=10, oval_ratio=1.1, noise_amp=0.055, noise_scale=4.0)

    # Continuous smooth sculpted maxillary bone hood tying the protruding upper jaw
    # seamlessly back into the wooden lintel & shrine core (zero separate strut sausages!)
    n_hood_u = 21
    n_hood_v = 6
    hood_top, hood_bot = [], []
    for iv in range(n_hood_v):
        tv = iv / (n_hood_v - 1)  # 0 = jaw arch front crest, 1 = shrine wall backing
        t_row, b_row = [], []
        for iu in range(n_hood_u):
            frac = (iu / (n_hood_u - 1)) * 2.0 - 1.0
            ang = frac * (math.pi * 0.49)
            ca = max(0.0, math.cos(ang))
            # Front arch point -> back wall point
            x0 = math.sin(ang) * 1.40
            y0 = -(1.94 + 0.88 * (ca ** 0.68))
            z0 = 3.62 + (ca ** 0.74) * 1.38
            x1 = math.sin(ang) * 1.50
            y1 = -1.78
            z1 = min(5.24, z0 + 0.34 * (1.0 - 0.35 * ca))
            px = x0 + tv * (x1 - x0)
            py = y0 + tv * (y1 - y0)
            pz = z0 + tv * (z1 - z0) + 0.05 * math.sin(tv * math.pi)
            nv = noise.noise(Vector((px * 2.8, py * 2.8, pz * 2.8))) * 0.025
            t_row.append(tmp_j.verts.new(Vector((px, py, pz + 0.14 + nv))))
            b_row.append(tmp_j.verts.new(Vector((px, py, pz - 0.14 + nv))))
        hood_top.append(t_row)
        hood_bot.append(b_row)

    for iv in range(n_hood_v - 1):
        for iu in range(n_hood_u - 1):
            tmp_j.faces.new((hood_top[iv][iu], hood_top[iv][iu + 1], hood_top[iv + 1][iu + 1], hood_top[iv + 1][iu]))
            tmp_j.faces.new((hood_bot[iv][iu], hood_bot[iv + 1][iu], hood_bot[iv + 1][iu + 1], hood_bot[iv][iu + 1]))
    # Stitch hood edges closed (watertight!)
    for iu in range(n_hood_u - 1):
        tmp_j.faces.new((hood_top[0][iu], hood_bot[0][iu], hood_bot[0][iu + 1], hood_top[0][iu + 1]))
        tmp_j.faces.new((hood_top[-1][iu + 1], hood_bot[-1][iu + 1], hood_bot[-1][iu], hood_top[-1][iu]))
    for iv in range(n_hood_v - 1):
        tmp_j.faces.new((hood_top[iv + 1][0], hood_bot[iv + 1][0], hood_bot[iv][0], hood_top[iv][0]))
        tmp_j.faces.new((hood_top[iv][-1], hood_bot[iv][-1], hood_bot[iv + 1][-1], hood_top[iv + 1][-1]))

    for f in tmp_j.faces:
        for l in f.loops:
            # Slightly darker AO where jaw meets inner mouth cavity
            a = 0.65 if l.vert.co.y > -2.02 else 1.0
            l[tmp_jc] = (a, a, a, 1.0)
    xform(tmp_j, bm_jaws, cav_jaws)

    # ------------------------------------------------------------------
    # 2. 28 Bold, Tightly-Packed Sculpted Teeth & Razor Curved Fangs!
    # ------------------------------------------------------------------
    tmp_t = bmesh.new()

    # Upper teeth: broad snug front incisors + MASSIVE downward curved fangs + receding molars!
    upper_specs = [
        # (ang_frac, width, thick, length, is_fang, curve_in, curve_side)
        (-0.088, 0.34, 0.20, 0.56, False, 0.14, 0.0),   # Broad central incisors touching snugly!
        (0.088,  0.34, 0.20, 0.56, False, 0.14, 0.0),
        (-0.265, 0.31, 0.19, 0.52, False, 0.14, 0.0),   # Lateral incisors
        (0.265,  0.31, 0.19, 0.52, False, 0.14, 0.0),
        (-0.45,  0.32, 0.24, 0.96, True,  0.18, 0.08),  # HUGE Left upper razor fang!
        (0.45,   0.32, 0.24, 0.96, True,  0.18, -0.08), # HUGE Right upper razor fang!
        (-0.61,  0.24, 0.20, 0.52, True,  0.14, 0.05),  # Sharp premolar 1
        (0.61,   0.24, 0.20, 0.52, True,  0.14, -0.05),
        (-0.74,  0.22, 0.19, 0.40, False, 0.10, 0.0),
        (0.74,   0.22, 0.19, 0.40, False, 0.10, 0.0),
        (-0.86,  0.20, 0.19, 0.34, False, 0.08, 0.0),
        (0.86,   0.20, 0.19, 0.34, False, 0.08, 0.0),
        (-0.97,  0.18, 0.18, 0.28, False, 0.05, 0.0),
        (0.97,   0.18, 0.18, 0.28, False, 0.05, 0.0),
    ]

    for frac, tw, th, tl, is_fang, c_in, c_side in upper_specs:
        ang = frac * (math.pi * 0.48)
        ca = max(0.0, math.cos(ang))
        tx = math.sin(ang) * 1.28
        tz = 3.55 + (ca ** 0.74) * 1.22
        ty = -(1.92 + 0.84 * (ca ** 0.70))
        yaw = -ang * 0.72
        pitch = math.pi - 0.12 * ca
        roll = -ang * 0.20
        m = Matrix.Translation((tx, ty, tz)) @ Euler((pitch, roll, yaw), "XYZ").to_matrix().to_4x4()
        G.add_sculpted_tooth(tmp_t, m, tw, th, tl, is_fang=is_fang, curve_inward=-c_in, curve_side=c_side)

    # Lower teeth: snug chiseled lower incisors + prominent curved lower fangs!
    lower_specs = [
        (-0.085, 0.29, 0.18, 0.46, False, 0.10, 0.0),
        (0.085,  0.29, 0.18, 0.46, False, 0.10, 0.0),
        (-0.255, 0.27, 0.17, 0.44, False, 0.10, 0.0),
        (0.255,  0.27, 0.17, 0.44, False, 0.10, 0.0),
        (-0.43,  0.27, 0.22, 0.72, True,  0.14, 0.08),
        (0.43,   0.27, 0.22, 0.72, True,  0.14, -0.08),
        (-0.59,  0.21, 0.18, 0.42, True,  0.10, 0.05),
        (0.59,   0.21, 0.18, 0.42, True,  0.10, -0.05),
        (-0.73,  0.19, 0.18, 0.34, False, 0.08, 0.0),
        (0.73,   0.19, 0.18, 0.34, False, 0.08, 0.0),
        (-0.86,  0.18, 0.18, 0.29, False, 0.06, 0.0),
        (0.86,   0.18, 0.18, 0.29, False, 0.06, 0.0),
        (-0.97,  0.16, 0.16, 0.24, False, 0.04, 0.0),
        (0.97,   0.16, 0.16, 0.24, False, 0.04, 0.0),
    ]

    for frac, tw, th, tl, is_fang, c_in, c_side in lower_specs:
        ang = frac * (math.pi * 0.48)
        ca = max(0.0, math.cos(ang))
        tx = math.sin(ang) * 1.22
        tz = 2.75 - ca * 1.28
        ty = -(1.90 + 0.28 * (ca ** 0.85))
        yaw = -ang * 0.72
        pitch = 0.10 * ca
        roll = ang * 0.18
        m = Matrix.Translation((tx, ty, tz)) @ Euler((pitch, roll, yaw), "XYZ").to_matrix().to_4x4()
        G.add_sculpted_tooth(tmp_t, m, tw, th, tl, is_fang=is_fang, curve_inward=c_in, curve_side=c_side)

    xform(tmp_t, bm_teeth)

    # ------------------------------------------------------------------
    # 3. Deep Concentric Ribbed Dark Throat Tunnel (fades into pitch black!)
    # ------------------------------------------------------------------
    tmp_th = bmesh.new()
    tmp_thc = tmp_th.loops.layers.color.new("CavityAO")
    n_depth = 16
    n_circ = 24
    rings = []
    ring_depth_ao = []
    for i in range(n_depth):
        t = i / (n_depth - 1)  # 0 = mouth opening (-2.01), 1 = deep abyss (-0.49)
        y_pos = -2.01 + t * C.MOUTH_DEPTH
        rib = 1.0 + 0.095 * math.sin(t * 7.5 * math.pi)
        rx = (1.30 * (1.0 - 0.56 * (t ** 1.1))) * rib
        rz = (1.60 * (1.0 - 0.50 * (t ** 1.1))) * rib
        zc = 3.16 - 0.18 * t

        # Smooth falloff into pitch-black abyssal throat depth!
        ao_d = max(0.0, (1.0 - t * 1.25)) ** 1.65
        ring_depth_ao.append(ao_d)

        ring = []
        for j in range(n_circ):
            ang = 2.0 * math.pi * j / n_circ
            ca, sa = math.cos(ang), math.sin(ang)
            fold = 1.0 + 0.06 * math.sin(ang * 9.0 + t * 2.5) + 0.035 * noise.noise(Vector((ca * 2.0, t * 4.0, sa * 2.0)))
            ring.append(tmp_th.verts.new(Vector((ca * rx * fold, y_pos, zc + sa * rz * fold))))
        rings.append(ring)

    # Inner walls
    for i in range(n_depth - 1):
        a0, a1 = ring_depth_ao[i], ring_depth_ao[i + 1]
        for j in range(n_circ):
            jn = (j + 1) % n_circ
            f = tmp_th.faces.new((rings[i][j], rings[i + 1][j], rings[i + 1][jn], rings[i][jn]))
            f.loops[0][tmp_thc] = (a0, a0, a0, 1.0)
            f.loops[1][tmp_thc] = (a1, a1, a1, 1.0)
            f.loops[2][tmp_thc] = (a1, a1, a1, 1.0)
            f.loops[3][tmp_thc] = (a0, a0, a0, 1.0)

    # Outer backing shell (watertight closed manifold!)
    outer_rings = []
    for i in range(n_depth):
        t = i / (n_depth - 1)
        y_pos = -1.95 + t * (C.MOUTH_DEPTH + 0.05)
        rx = 1.38 * (1.0 - 0.45 * t)
        rz = 1.68 * (1.0 - 0.42 * t)
        zc = 3.16 - 0.18 * t
        outer_rings.append([tmp_th.verts.new(Vector((math.cos(2 * math.pi * j / n_circ) * rx, y_pos, zc + math.sin(2 * math.pi * j / n_circ) * rz))) for j in range(n_circ)])

    for i in range(n_depth - 1):
        for j in range(n_circ):
            jn = (j + 1) % n_circ
            f = tmp_th.faces.new((outer_rings[i][j], outer_rings[i][jn], outer_rings[i + 1][jn], outer_rings[i + 1][j]))
            for l in f.loops:
                l[tmp_thc] = (0.0, 0.0, 0.0, 1.0)

    # Front lip seam + deep pitch-black back cap!
    for j in range(n_circ):
        jn = (j + 1) % n_circ
        f = tmp_th.faces.new((rings[0][j], rings[0][jn], outer_rings[0][jn], outer_rings[0][j]))
        for l in f.loops:
            l[tmp_thc] = (0.8, 0.8, 0.8, 1.0)

    c_in = tmp_th.verts.new(Vector((0.0, -2.01 + C.MOUTH_DEPTH + 0.04, 2.98)))
    c_out = tmp_th.verts.new(Vector((0.0, -1.95 + C.MOUTH_DEPTH + 0.10, 2.98)))
    for j in range(n_circ):
        jn = (j + 1) % n_circ
        f1 = tmp_th.faces.new((c_in, rings[-1][jn], rings[-1][j]))
        f2 = tmp_th.faces.new((c_out, outer_rings[-1][j], outer_rings[-1][jn]))
        for f in (f1, f2):
            for l in f.loops:
                l[tmp_thc] = (0.0, 0.0, 0.0, 1.0)

    xform(tmp_th, bm_throat, cav_throat)

    # ------------------------------------------------------------------
    # 4. Sculpted Muscular Tongue resting on lower mouth floor
    # ------------------------------------------------------------------
    tmp_tg = bmesh.new()
    bmesh.ops.create_uvsphere(tmp_tg, u_segments=20, v_segments=14, radius=1.0)
    for v in tmp_tg.verts:
        x, y, z = v.co.x, v.co.y, v.co.z
        tx = x * 0.90 * (1.0 - 0.25 * max(0.0, -y))
        ty = -1.38 + y * 0.78
        tz = 1.88 + z * 0.25
        if y < 0.0:
            tz -= 0.20 * ((-y) ** 1.5)
        if z > 0.0:
            sulcus = math.exp(-(x / 0.22) ** 2) * (1.0 - abs(y) * 0.45)
            tz -= 0.095 * sulcus
            tz += 0.038 * math.exp(-((abs(x) - 0.46) / 0.28) ** 2)
        tz += 0.022 * noise.noise(Vector((tx * 3.5, ty * 3.5, tz * 3.5)))
        v.co = Vector((tx, ty, tz))

    xform(tmp_tg, bm_tongue)


def _build_staircase(bm_steps, bm_femurs, rot_z: float, end_r: float):
    """Build 1 weathered 4-step stone staircase + landing + 2 femur side rails along -Y, then rotate."""
    rot_m = Matrix.Rotation(rot_z, 4, "Z")

    def xform(tmp, dst):
        bmesh.ops.transform(tmp, matrix=rot_m, verts=tmp.verts[:])
        G._merge_bmesh_into(tmp, dst)
        tmp.free()

    tmp_s = bmesh.new()
    w = C.STAIR_WIDTH
    n = C.STAIR_NUM_STEPS
    top_z = C.STAIR_TOP_Z
    step_h = top_z / n
    stair_run = 1.38
    first_step_y = -(end_r - stair_run)

    # Raised landing connecting lower jaw base (-1.92) out to top step edge
    # Landing top sits 0.022m above step 0 top -> natural carved threshold lip & ZERO coplanar overlap!
    landing_len = abs(first_step_y) - 1.85
    landing_cy = -1.85 - 0.5 * landing_len
    landing_z_top = top_z + 0.022
    G.add_beveled_box(
        tmp_s,
        center=Vector((0.0, landing_cy, 0.045 + (landing_z_top - 0.045) * 0.5)),
        size=Vector((w + 0.12, landing_len + 0.04, landing_z_top - 0.045)),
        bevel=0.024, segments=1, wood_warp=0.010,
    )

    tread_d = stair_run / n
    for i in range(n):
        step_z_top = top_z - i * step_h
        # Bottom step (i==n-1) rests dead-flat on Z=0.000; inner steps raise bottom cleanly
        step_z_bot = 0.0 if i == n - 1 else 0.032 + (n - 1 - i) * 0.018
        y_outer = first_step_y - (i + 1) * tread_d
        y_inner = first_step_y - i * tread_d + 0.12
        depth = y_inner - y_outer
        cy = 0.5 * (y_outer + y_inner)
        G.add_beveled_box(
            tmp_s,
            center=Vector((0.0, cy, step_z_bot + (step_z_top - step_z_bot) * 0.5)),
            size=Vector((w + i * 0.024, depth, step_z_top - step_z_bot)),
            bevel=0.024, segments=1, wood_warp=0.0 if i == n - 1 else 0.010,
        )

    xform(tmp_s, bm_steps)

    # 2 Chunky Femur Bone Side Rails flanking staircase (distinct non-overlapping segments!)
    tmp_f = bmesh.new()
    for side in (-1.0, 1.0):
        rx = side * (w * 0.5 + 0.15)
        p_top = Vector((rx, first_step_y + 0.22, top_z + 0.12))
        p_bot = Vector((rx, -end_r - 0.05, 0.18))
        G.add_femur_bone(tmp_f, p_top, p_bot, radius=0.15, arch=0.03, rings_u=12)

        # Separate landing curb femur bone tucked behind the upper knuckle (0 coplanar overlap!)
        p_mid = Vector((rx * 1.03, -2.30, top_z + 0.10))
        p_join = Vector((rx * 1.03, first_step_y + 0.62, top_z + 0.11))
        G.add_femur_bone(tmp_f, p_mid, p_join, radius=0.12, arch=0.02, rings_u=10)

    xform(tmp_f, bm_femurs)


def build_shrine_body(root_col):
    col_body = G.get_or_create_collection("Shrine_Body", root_col)
    col_mouths = G.get_or_create_collection("Shrine_Mouths", root_col)
    col_mound = G.get_or_create_collection("Shrine_BoneMound", root_col)

    created = {}

    # ==================================================================
    # 1. Core Shrine Structure (compact center hub strictly behind all 4 throat backs!)
    # ==================================================================
    bm_core = bmesh.new()
    # Grounded foundation slab (bottom at Z=0.04m, cleanly inside MoundBed & Stairs -> 0 z-fighting!)
    G.add_beveled_box(bm_core, Vector((0.0, 0.0, 0.60)), Vector((4.40, 4.40, 1.12)), bevel=0.04)
    # Compact pitch-black inner hub strictly behind all 4 throat backs (|x|,|y| <= 0.27m vs throat -0.45m!)
    G.add_beveled_box(bm_core, Vector((0.0, 0.0, 3.20)), Vector((0.54, 0.54, 4.28)), bevel=0.02)
    # 4 corner interior solid structural piers tucked neatly inside the 4 bone pillars
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            G.add_beveled_box(bm_core, Vector((sx * 1.54, sy * 1.54, 3.22)), Vector((0.70, 0.70, 4.30)), bevel=0.02)
    # Ceiling slab sealing shrine core below beams (Z = 5.05 -> 5.45m)
    G.add_beveled_box(bm_core, Vector((0.0, 0.0, 5.25)), Vector((4.18, 4.18, 0.40)), bevel=0.03)
    created["core"] = G.finalize_bmesh(bm_core, "SM_ShrineCore", col_body, C.MAT_BONE_DARK, smooth=False, clamp_ground=True)

    # Organic ROUNDED elliptical mound bed tucked cleanly INSIDE the bone perimeter
    # Bottom sits at Z = 0.024m (cleanly above flat stair base Z = 0.000 -> 0 z-fighting!)
    bm_bed = bmesh.new()
    n_rad = 14
    n_ang = 48
    top_rings = []
    bot_rings = []
    c_top = bm_bed.verts.new(Vector((0.0, 0.0, 1.04)))
    c_bot = bm_bed.verts.new(Vector((0.0, 0.0, 0.024)))

    for ir in range(1, n_rad + 1):
        tr = ir / n_rad  # 0..1
        t_ring, b_ring = [], []
        for ia in range(n_ang):
            ang = 2.0 * math.pi * ia / n_ang
            ca, sa = math.cos(ang), math.sin(ang)
            rx_max = (C.MOUND_OUTER_X - 0.38) * (1.0 + 0.06 * math.cos(4.0 * ang))
            ry_max = (C.MOUND_OUTER_Y - 0.40) * (1.0 + 0.06 * math.cos(4.0 * ang))
            wx = ca * rx_max * tr
            wy = sa * ry_max * tr

            base_h = max(0.0, 1.0 - (tr ** 1.75)) * 1.42
            stair_cut_fb = math.exp(-(wx / 1.32) ** 4) * (1.0 if abs(wy) > 3.1 else 0.0)
            stair_cut_lr = math.exp(-(wy / 1.32) ** 4) * (1.0 if abs(wx) > 2.7 else 0.0)
            base_h *= (1.0 - 0.85 * max(stair_cut_fb, stair_cut_lr))
            corner_peak = math.exp(-((abs(wx) - 2.65) ** 2 + (abs(wy) - 2.85) ** 2) / 3.4) * 0.68
            nv = (noise.noise(Vector((wx * 0.85, wy * 0.85, 1.7))) * 0.5 + 0.5) * 0.22 * (1.0 - tr)
            hz = 0.042 if ir == n_rad else max(0.042, base_h + corner_peak * (1.0 - tr * 0.65) + nv)

            t_ring.append(bm_bed.verts.new(Vector((wx, wy, hz))))
            b_ring.append(bm_bed.verts.new(Vector((wx, wy, 0.024))))
        top_rings.append(t_ring)
        bot_rings.append(b_ring)

    # Connect center fans & rings + outer closed rim
    for ia in range(n_ang):
        ian = (ia + 1) % n_ang
        bm_bed.faces.new((c_top, top_rings[0][ia], top_rings[0][ian]))
        bm_bed.faces.new((c_bot, bot_rings[0][ian], bot_rings[0][ia]))
    for ir in range(len(top_rings) - 1):
        for ia in range(n_ang):
            ian = (ia + 1) % n_ang
            bm_bed.faces.new((top_rings[ir][ia], top_rings[ir + 1][ia], top_rings[ir + 1][ian], top_rings[ir][ian]))
            bm_bed.faces.new((bot_rings[ir][ia], bot_rings[ir][ian], bot_rings[ir + 1][ian], bot_rings[ir + 1][ia]))
    for ia in range(n_ang):
        ian = (ia + 1) % n_ang
        bm_bed.faces.new((top_rings[-1][ia], bot_rings[-1][ia], bot_rings[-1][ian], top_rings[-1][ian]))

    created["mound_bed"] = G.finalize_bmesh(bm_bed, "SM_MoundBed", col_mound, C.MAT_BONE_DARK, smooth=True, clamp_ground=True)

    # ==================================================================
    # 2. 4 Organic Corner Bone Pillars & 8 Pillar-Top Skulls (Dark Eye/Nose AO!)
    # ==================================================================
    bm_pil = bmesh.new()
    bm_pil_skulls = bmesh.new()
    cav_ps = bm_pil_skulls.loops.layers.color.new("CavityAO")

    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            px, py = sx * C.PILLAR_XY, sy * C.PILLAR_XY
            steps = 20
            pts, rads = [], []
            for i in range(steps):
                t = i / (steps - 1)
                pz = C.PILLAR_Z_BOT + t * (C.PILLAR_Z_TOP - C.PILLAR_Z_BOT)
                sway_x = sx * 0.03 * math.sin(t * math.pi * 1.4)
                sway_y = sy * 0.03 * math.sin(t * math.pi * 1.4)
                pts.append(Vector((px + sway_x, py + sway_y, pz)))
                flare = math.exp(-(t / 0.14) ** 2) * 0.24 + math.exp(-((1.0 - t) / 0.13) ** 2) * 0.26
                rads.append(C.PILLAR_RADIUS * (0.86 + flare))
            G.add_lofted_tube(bm_pil, pts, rads, rings_u=16, oval_ratio=0.95, flute_amp=0.08, flute_count=6, noise_amp=0.045, noise_scale=2.4)

            yaw_y = 0.0 if sy < 0 else math.pi
            m_sy = Matrix.Translation((px, py + sy * 0.26, 4.94)) @ Euler((0.05, 0.0, yaw_y), "XYZ").to_matrix().to_4x4()
            G.add_human_skull(bm_pil_skulls, m_sy, scale=1.82, detail=2, cav_layer=cav_ps)

            yaw_x = -math.pi * 0.5 if sx < 0 else math.pi * 0.5
            m_sx = Matrix.Translation((px + sx * 0.26, py, 4.94)) @ Euler((0.05, 0.0, yaw_x), "XYZ").to_matrix().to_4x4()
            G.add_human_skull(bm_pil_skulls, m_sx, scale=1.82, detail=2, cav_layer=cav_ps)

    created["pillars"] = G.finalize_bmesh(bm_pil, "SM_BonePillars", col_body, C.MAT_BONE_PILLAR, smooth=True)
    created["pillar_skulls"] = G.finalize_bmesh(bm_pil_skulls, "SM_PillarSkulls", col_body, C.MAT_BONE_AGED, smooth=True)

    # ==================================================================
    # 3. 4 Identical Giant Gaping Demon Mouths (-Y, +Y, -X, +X)
    # ==================================================================
    bm_jaws = bmesh.new()
    cav_jaws = bm_jaws.loops.layers.color.new("CavityAO")
    bm_teeth = bmesh.new()
    bm_throat = bmesh.new()
    cav_throat = bm_throat.loops.layers.color.new("CavityAO")
    bm_tongue = bmesh.new()
    for k in range(4):
        _build_single_mouth(bm_jaws, cav_jaws, bm_teeth, bm_throat, cav_throat, bm_tongue, rot_z=k * math.pi * 0.5)

    created["jaws"] = G.finalize_bmesh(bm_jaws, "SM_MouthJaws", col_mouths, C.MAT_BONE_AGED, smooth=True)
    created["teeth"] = G.finalize_bmesh(bm_teeth, "SM_MouthTeeth", col_mouths, C.MAT_TEETH, smooth=True)
    created["throats"] = G.finalize_bmesh(bm_throat, "SM_MouthThroats", col_mouths, C.MAT_FLESH_THROAT, smooth=True, recalc_normals=False)
    created["tongues"] = G.finalize_bmesh(bm_tongue, "SM_MouthTongues", col_mouths, C.MAT_FLESH_TONGUE, smooth=True)

    # ==================================================================
    # 4. 4 Identical Staircases + Femur Bone Side Rails
    # ==================================================================
    bm_steps = bmesh.new()
    bm_femurs = bmesh.new()
    _build_staircase(bm_steps, bm_femurs, 0.0, C.STAIR_END_FB)
    _build_staircase(bm_steps, bm_femurs, math.pi, C.STAIR_END_FB)
    _build_staircase(bm_steps, bm_femurs, math.pi * 0.5, C.STAIR_END_LR)
    _build_staircase(bm_steps, bm_femurs, -math.pi * 0.5, C.STAIR_END_LR)

    created["stairs"] = G.finalize_bmesh(bm_steps, "SM_StoneStairs", col_body, C.MAT_STONE_STEPS, smooth=False, clamp_ground=True)
    created["stair_femurs"] = G.finalize_bmesh(bm_femurs, "SM_StairFemurs", col_body, C.MAT_BONE_AGED, smooth=True, clamp_ground=True)

    # ==================================================================
    # 5. Dense 4-Corner Bone Mounds (framing ALL 4 sides in Front & Top views!)
    # ==================================================================
    bm_bull = bmesh.new()
    cav_bull = bm_bull.loops.layers.color.new("CavityAO")
    bm_hskull = bmesh.new()
    cav_hs = bm_hskull.loops.layers.color.new("CavityAO")
    bm_ribs = bmesh.new()
    bm_mhorns = bmesh.new()
    uv_mh = bm_mhorns.loops.layers.uv.new("UVMap")
    vcol_mh = bm_mhorns.loops.layers.color.new("HornGrad")
    bm_lbones = bmesh.new()
    bm_branch = bmesh.new()

    rng = random.Random(20260412)

    for q_idx, (sx, sy) in enumerate([(-1.0, -1.0), (1.0, -1.0), (1.0, 1.0), (-1.0, 1.0)]):
        base_yaw = math.atan2(sy, sx) + math.pi * 0.5
        front_yaw = 0.0 if sy < 0 else math.pi
        side_yaw = -math.pi * 0.5 if sx < 0 else math.pi * 0.5

        # ---- A. HERO HORNED BULL / OX SKULLS (6 per corner = 24 unmistakable bull skulls!) ----
        # POSITIVE X-pitch tilts the long bovine snout DOWNWARD toward ground and pitches the
        # broad forehead, deep dark eye orbits, nasal cleft & sweeping bull horns directly toward viewer!
        # 1. Foreground Hero Bull Skull perched right atop/beside Front/Back stair femur rail!
        m_b1 = (
            Matrix.Translation((sx * 1.98, sy * 4.86, 0.92))
            @ Euler((0.68, sx * 0.16, front_yaw + sx * 0.24), "XYZ").to_matrix().to_4x4()
        )
        G.add_bull_skull(bm_bull, bm_mhorns, m_b1, scale=1.58, horn_spread=1.06, horn_curl=1.08, detail=2,
                         cav_layer=cav_bull, horn_uv=uv_mh, horn_vcol=vcol_mh)

        # 2. Giant Outer-Front Bull Skull angled dramatically outward at far-left / far-right of Front View!
        m_b2 = (
            Matrix.Translation((sx * 3.45, sy * 4.38, 0.76))
            @ Euler((0.56, sx * -0.14, front_yaw + sx * 0.62), "XYZ").to_matrix().to_4x4()
        )
        G.add_bull_skull(bm_bull, bm_mhorns, m_b2, scale=1.52, horn_spread=1.10, horn_curl=1.06, detail=2,
                         cav_layer=cav_bull, horn_uv=uv_mh, horn_vcol=vcol_mh)

        # 3. Perimeter Side Bull Skull spilling OUTSIDE the roof eaves in Top View!
        m_b3 = (
            Matrix.Translation((sx * 4.52, sy * 3.18, 0.56))
            @ Euler((0.46, sy * 0.12, side_yaw - sx * 0.22), "XYZ").to_matrix().to_4x4()
        )
        G.add_bull_skull(bm_bull, bm_mhorns, m_b3, scale=1.42, horn_spread=1.06, horn_curl=1.10, detail=1,
                         cav_layer=cav_bull, horn_uv=uv_mh, horn_vcol=vcol_mh)

        # 4. Side Staircase Hero Bull Skull flanking Left/Right femur rail (visible in Top View & Side View!)
        m_b4 = (
            Matrix.Translation((sx * 4.24, sy * 1.98, 0.88))
            @ Euler((0.66, sy * -0.16, side_yaw + sy * 0.24), "XYZ").to_matrix().to_4x4()
        )
        G.add_bull_skull(bm_bull, bm_mhorns, m_b4, scale=1.48, horn_spread=1.04, horn_curl=1.06, detail=2,
                         cav_layer=cav_bull, horn_uv=uv_mh, horn_vcol=vcol_mh)

        # 5. Upper-tier Bull Skull leaning high against corner pillar base
        m_b5 = (
            Matrix.Translation((sx * 2.52, sy * 2.85, 1.42))
            @ Euler((0.58, sx * 0.10, base_yaw - sx * 0.10), "XYZ").to_matrix().to_4x4()
        )
        G.add_bull_skull(bm_bull, bm_mhorns, m_b5, scale=1.26, horn_spread=0.96, horn_curl=1.10, detail=1,
                         cav_layer=cav_bull, horn_uv=uv_mh, horn_vcol=vcol_mh)

        # 6. Front/Back outer eaves-edge bull skull (peeks right out past front/back roof in Top View!)
        m_b6 = (
            Matrix.Translation((sx * 2.55, sy * 5.40, 0.50))
            @ Euler((0.44, sx * -0.12, front_yaw + sx * 0.16), "XYZ").to_matrix().to_4x4()
        )
        G.add_bull_skull(bm_bull, bm_mhorns, m_b6, scale=1.32, horn_spread=1.02, horn_curl=1.02, detail=1,
                         cav_layer=cav_bull, horn_uv=uv_mh, horn_vcol=vcol_mh)

        # ---- B. HUMAN SKULLS with dark eye/nose CavityAO (11 per corner = 44 skulls!) ----
        h_placements = [
            # Iconic ground skulls right beside bottom stair femur knuckles (facing viewer!)
            (sx * 1.72, sy * 5.58, 0.28, 0.08, sx * 0.12, front_yaw + sx * 0.18, 1.92),
            # Weathered skulls resting cleanly on stair landing facing slightly UP toward viewer!
            (sx * 0.76, sy * 3.58, 1.32, -0.22, sx * -0.14, front_yaw + sx * 0.34, 1.54),
            (sx * 2.98, sy * 5.25, 0.28, 0.08, sx * -0.14, front_yaw + sx * 0.40, 1.82),
            (sx * 3.92, sy * 4.35, 0.28, 0.10, sx * 0.16, base_yaw + sx * 0.18, 1.78),
            (sx * 4.68, sy * 2.68, 0.28, 0.08, sy * -0.14, side_yaw - sy * 0.18, 1.78),
            (sx * 4.62, sy * 1.68, 0.28, 0.10, sy * 0.14, side_yaw + sy * 0.22, 1.88),
            (sx * 4.72, sy * 3.62, 0.32, 0.10, sy * 0.12, side_yaw - sy * 0.35, 1.68),
            (sx * 2.45, sy * 3.85, 0.92, 0.12, sx * 0.10, front_yaw + sx * 0.50, 1.58),
            (sx * 3.42, sy * 2.45, 0.96, 0.12, sy * -0.12, side_yaw + sy * 0.32, 1.58),
            # Anchored firmly into pillar base & mound bed (zero floating!)
            (sx * 2.02, sy * 2.06, 1.28, 0.14, sx * 0.10, base_yaw, 1.52),
            (sx * 3.98, sy * 3.48, 0.72, 0.12, sx * -0.20, base_yaw - sx * 0.28, 1.52),
        ]
        for idx_h, (hx, hy, hz, rx, ry, rz, hsc) in enumerate(h_placements):
            m_h = Matrix.Translation((hx, hy, hz)) @ Euler((rx, ry, rz), "XYZ").to_matrix().to_4x4()
            # Hero foreground skulls (stair-side & stair-landing) get full ZBrush-smooth detail=2!
            G.add_human_skull(bm_hskull, m_h, scale=hsc, detail=2 if idx_h < 3 else 1, cav_layer=cav_hs)

        # ---- C. ARCHED RIBCAGES bursting from bone mound (2 per corner = 8!) ----
        m_r1 = (
            Matrix.Translation((sx * 1.88, sy * 3.45, 1.15))
            @ Euler((0.40, sx * -0.32, front_yaw + sx * 0.52), "XYZ").to_matrix().to_4x4()
        )
        G.add_ribcage_section(bm_ribs, m_r1, scale=1.22, num_ribs=7)

        m_r2 = (
            Matrix.Translation((sx * 3.12, sy * 2.25, 0.94))
            @ Euler((0.34, sy * 0.26, side_yaw + sy * 0.42), "XYZ").to_matrix().to_4x4()
        )
        G.add_ribcage_section(bm_ribs, m_r2, scale=1.08, num_ribs=6)

        # ---- D. FEWER, THICKER, DRAMATICALLY CURVED LOOSE MOUND HORNS (3 per corner = 12) ----
        # (Bull skulls already contribute 48 sweeping curved horns!)
        horn_specs = [
            # Far outer bold curved tusk framing far left/right silhouette of Front View!
            ((sx * 4.05, sy * 3.55, 0.32), (sx * 4.62, sy * 3.82, 0.78), (sx * 4.82, sy * 3.85, 1.42), (sx * 4.38, sy * 3.65, 2.02), 0.20),
            # Low curved horn curving organically around ground corner beside stairs
            ((sx * 2.15, sy * 5.05, 0.24), (sx * 2.85, sy * 5.38, 0.46), (sx * 3.48, sy * 5.20, 0.65), (sx * 3.72, sy * 4.85, 0.98), 0.16),
            # Side outer bold horn visible along perimeter in Top View!
            ((sx * 4.18, sy * 2.38, 0.38), (sx * 4.78, sy * 2.55, 0.76), (sx * 5.08, sy * 2.60, 1.32), (sx * 4.78, sy * 2.42, 1.88), 0.18),
        ]
        for p0, p1, p2, p3, rb in horn_specs:
            G.add_curved_horn(
                bm_mhorns, Vector(p0), Vector(p1), Vector(p2), Vector(p3),
                r_base=rb, r_tip=0.014, steps=16, rings_u=11, ring_amp=0.072, ring_freq=10.0,
                uv_layer=uv_mh, vcol_layer=vcol_mh,
            )

        # ---- E. SCATTERED LONG LIMB BONES / FEMURS along ground perimeter (5 per corner = 20) ----
        bone_pairs = [
            ((sx * 1.48, sy * 5.38, 0.175), (sx * 2.75, sy * 5.58, 0.195), 0.088),
            ((sx * 2.95, sy * 5.25, 0.235), (sx * 4.12, sy * 4.55, 0.275), 0.085),
            ((sx * 4.25, sy * 3.85, 0.215), (sx * 4.72, sy * 2.58, 0.235), 0.085),
            ((sx * 4.48, sy * 2.25, 0.195), (sx * 4.85, sy * 1.48, 0.215), 0.082),
            ((sx * 2.38, sy * 4.15, 0.875), (sx * 3.25, sy * 3.42, 1.195), 0.078),
        ]
        for bp0, bp1, brad in bone_pairs:
            G.add_femur_bone(bm_lbones, Vector(bp0), Vector(bp1), radius=brad, arch=0.04, rings_u=9)

        # ---- F. GNARLED DARK DEAD BRANCHES sprouting behind mounds (matches Front View!) ----
        b_root1 = Vector((sx * 2.48, sy * 3.10, 1.12))
        b_dir1 = Vector((sx * 0.45, sy * 0.16, 0.90))
        G.add_gnarled_branch(bm_branch, b_root1, b_dir1, length=1.82, radius=0.105, rng=rng, depth=2)

        b_root2 = Vector((sx * 2.92, sy * 2.42, 0.96))
        b_dir2 = Vector((sx * 0.54, sy * -0.14, 0.84))
        G.add_gnarled_branch(bm_branch, b_root2, b_dir2, length=1.48, radius=0.088, rng=rng, depth=2)

    created["bull_skulls"] = G.finalize_bmesh(bm_bull, "SM_MoundBullSkulls", col_mound, C.MAT_BONE_AGED, smooth=True, clamp_ground=True, clamp_z=0.005)
    created["human_skulls"] = G.finalize_bmesh(bm_hskull, "SM_MoundHumanSkulls", col_mound, C.MAT_BONE_AGED, smooth=True, clamp_ground=True, clamp_z=0.0)
    created["ribcages"] = G.finalize_bmesh(bm_ribs, "SM_MoundRibcages", col_mound, C.MAT_BONE_AGED, smooth=True, clamp_ground=True, clamp_z=0.009)
    created["mound_horns"] = G.finalize_bmesh(bm_mhorns, "SM_MoundHorns", col_mound, C.MAT_HORN, smooth=True, auto_uv=False, clamp_ground=True, clamp_z=0.012)
    created["mound_bones"] = G.finalize_bmesh(bm_lbones, "SM_MoundBones", col_mound, C.MAT_BONE_AGED, smooth=True, clamp_ground=True, clamp_z=0.015)
    created["dead_branches"] = G.finalize_bmesh(bm_branch, "SM_DeadBranches", col_mound, C.MAT_DEAD_BRANCH, smooth=True, clamp_ground=True, clamp_z=0.018)

    return created

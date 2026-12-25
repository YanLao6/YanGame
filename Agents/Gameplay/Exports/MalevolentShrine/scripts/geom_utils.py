"""Reusable high-detail organic & architectural bmesh builders (V2).

Upgrades over V1:
  - Sculpted vertex-color AO ("CavityAO") inside skull eye sockets, nasal apertures,
    bull skull orbits/nasal clefts, and deep throat cavities so dark anatomical
    features pop crisply just like the reference artwork!
  - Cleaner, slightly tighter triangle budgets so full asset stays under 270k tris
    and passes full qa_check z-fighting + floating validation.
  - Built-in ground clamping option so nothing dips below Z = 0.0.
"""
import math
import random
import bpy
import bmesh
from mathutils import Vector, Matrix, Euler, noise


def get_or_create_collection(name: str, parent=None):
    col = bpy.data.collections.get(name)
    if col is None:
        col = bpy.data.collections.new(name)
        if parent is None:
            bpy.context.scene.collection.children.link(col)
        else:
            parent.children.link(col)
    return col


def assign_material(obj, mat_name: str):
    mat = bpy.data.materials.get(mat_name)
    if mat is None:
        mat = bpy.data.materials.new(mat_name)
    if len(obj.data.materials) == 0:
        obj.data.materials.append(mat)
    else:
        obj.data.materials[0] = mat
    return mat


def _fix_island_winding(bm: bmesh.types.BMesh):
    """Ensure every closed connected island has strictly positive signed volume (outward normals)."""
    bm.verts.ensure_lookup_table()
    bm.faces.ensure_lookup_table()
    bm.edges.ensure_lookup_table()
    n = len(bm.verts)
    if n == 0:
        return
    parent = list(range(n))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    for e in bm.edges:
        a, b = find(e.verts[0].index), find(e.verts[1].index)
        if a != b:
            parent[a] = b

    isl_faces = {}
    isl_closed = {}
    for f in bm.faces:
        r = find(f.verts[0].index)
        isl_faces.setdefault(r, []).append(f)
        isl_closed.setdefault(r, True)
    for e in bm.edges:
        if len(e.link_faces) != 2:
            isl_closed[find(e.verts[0].index)] = False

    for r, faces in isl_faces.items():
        if not isl_closed.get(r, False):
            continue
        ref = faces[0].verts[0].co
        vol = 0.0
        for f in faces:
            v0 = f.verts[0].co - ref
            for k in range(1, len(f.verts) - 1):
                v1 = f.verts[k].co - ref
                v2 = f.verts[k + 1].co - ref
                vol += v0.dot(v1.cross(v2)) / 6.0
        if vol < -1e-9:
            for f in faces:
                f.normal_flip()


def finalize_bmesh(
    bm: bmesh.types.BMesh,
    name: str,
    collection,
    mat_name: str = None,
    smooth: bool = True,
    auto_uv: bool = True,
    merge_dist: float = 1e-5,
    clamp_ground: bool = False,
    clamp_z: float = 0.0,
    recalc_normals: bool = True,
):
    """Clean, ground-clamp, validate, UV-map, and materialize a bmesh into a scene object."""
    if clamp_ground:
        for v in bm.verts:
            if v.co.z < clamp_z:
                v.co.z = clamp_z

    if merge_dist > 0:
        bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=merge_dist)
    bmesh.ops.dissolve_degenerate(bm, dist=1e-5, edges=bm.edges[:])
    if recalc_normals:
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    _fix_island_winding(bm)

    if auto_uv and not bm.loops.layers.uv:
        uv_layer = bm.loops.layers.uv.new("UVMap")
        _box_project_uv(bm, uv_layer, scale=0.35)

    # Ensure CavityAO color attribute exists (default 1.0 = unoccluded) so shaders can read it cleanly
    if "CavityAO" not in bm.loops.layers.color:
        cl = bm.loops.layers.color.new("CavityAO")
        for f in bm.faces:
            for l in f.loops:
                l[cl] = (1.0, 1.0, 1.0, 1.0)

    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()

    me.polygons.foreach_set("use_smooth", [bool(smooth)] * len(me.polygons))
    me.update()

    obj = bpy.data.objects.new(name, me)
    collection.objects.link(obj)
    if mat_name:
        assign_material(obj, mat_name)
    return obj


def _box_project_uv(bm: bmesh.types.BMesh, uv_layer, scale: float = 0.35):
    for f in bm.faces:
        n = f.normal
        ax, ay, az = abs(n.x), abs(n.y), abs(n.z)
        for loop in f.loops:
            co = loop.vert.co
            if az >= ax and az >= ay:
                u, v = co.x * scale, co.y * scale
            elif ax >= ay and ax >= az:
                u, v = co.y * scale, co.z * scale
            else:
                u, v = co.x * scale, co.z * scale
            loop[uv_layer].uv = (u, v)


def normalize_uvs_to_unit(me):
    if not me.uv_layers:
        return
    uv = me.uv_layers.active.data
    if len(uv) == 0:
        return
    us = [d.uv[0] for d in uv]
    vs = [d.uv[1] for d in uv]
    min_u, max_u = min(us), max(us)
    min_v, max_v = min(vs), max(vs)
    span = max(max_u - min_u, max_v - min_v, 1e-4)
    for d in uv:
        d.uv[0] = (d.uv[0] - min_u) / span
        d.uv[1] = (d.uv[1] - min_v) / span


# ---------------------------------------------------------------------------
# Parametric lofted tube / curved horn / fang / bone shaft builder
# ---------------------------------------------------------------------------
def add_lofted_tube(
    bm: bmesh.types.BMesh,
    points: list,
    radii: list,
    rings_u: int = 14,
    oval_ratio: float = 1.0,
    cap_start: bool = True,
    cap_end: bool = True,
    ring_ridges_amp: float = 0.0,
    ring_ridges_freq: float = 16.0,
    ring_ridges_fade_end: float = 0.72,
    flute_amp: float = 0.0,
    flute_count: int = 6,
    noise_amp: float = 0.0,
    noise_scale: float = 2.0,
    store_t_color: bool = False,
    uv_layer=None,
    vcol_layer=None,
):
    n_pts = len(points)
    assert n_pts >= 2 and len(radii) == n_pts

    tangents = []
    for i in range(n_pts):
        if i == 0:
            t = (points[1] - points[0]).normalized()
        elif i == n_pts - 1:
            t = (points[-1] - points[-2]).normalized()
        else:
            t = (points[i + 1] - points[i - 1]).normalized()
        if t.length < 1e-6:
            t = Vector((0, 0, 1))
        tangents.append(t)

    up_ref = Vector((0, 0, 1)) if abs(tangents[0].z) < 0.92 else Vector((1, 0, 0))
    n0 = tangents[0].cross(up_ref).normalized()
    b0 = tangents[0].cross(n0).normalized()

    normals = [n0]
    binormals = [b0]
    for i in range(1, n_pts):
        rot = tangents[i - 1].rotation_difference(tangents[i])
        ni = (rot @ normals[-1]).normalized()
        bi = tangents[i].cross(ni).normalized()
        normals.append(ni)
        binormals.append(bi)

    rings = []
    for i in range(n_pts):
        t_param = i / (n_pts - 1)
        p = points[i]
        r_base = max(radii[i], 0.002)
        ni, bi = normals[i], binormals[i]

        annulus = 1.0
        if ring_ridges_amp > 0.0 and t_param < ring_ridges_fade_end:
            fade = (1.0 - t_param / ring_ridges_fade_end) ** 0.70
            wave = math.sin(t_param * ring_ridges_freq * 2.0 * math.pi)
            wave2 = 0.38 * math.sin(t_param * ring_ridges_freq * 4.0 * math.pi + 0.9)
            annulus += ring_ridges_amp * fade * (wave + wave2)

        ring_verts = []
        for j in range(rings_u):
            ang = 2.0 * math.pi * j / rings_u
            ca, sa = math.cos(ang), math.sin(ang)

            flute = 1.0
            if flute_amp > 0.0:
                flute += flute_amp * math.sin(flute_count * ang + t_param * 1.4)

            rx = r_base * annulus * flute
            ry = r_base * oval_ratio * annulus * flute
            co = p + ni * (ca * rx) + bi * (sa * ry)

            if noise_amp > 0.0:
                nval = noise.noise(co * noise_scale)
                co += (ni * ca + bi * sa) * (nval * noise_amp * r_base)

            v = bm.verts.new(co)
            ring_verts.append((v, t_param, j / rings_u))
        rings.append(ring_verts)

    faces = []
    for i in range(n_pts - 1):
        r0, r1 = rings[i], rings[i + 1]
        for j in range(rings_u):
            jn = (j + 1) % rings_u
            v00, t0, u0 = r0[j]
            v01, _, u1 = r0[jn]
            v11, t1, _ = r1[jn]
            v10, _, _ = r1[j]
            try:
                f = bm.faces.new((v00, v01, v11, v10))
                faces.append((f, t0, t1, u0, (j + 1) / rings_u))
            except ValueError:
                pass

    if cap_start:
        c0 = bm.verts.new(points[0] - tangents[0] * (radii[0] * 0.12))
        r0 = rings[0]
        for j in range(rings_u):
            jn = (j + 1) % rings_u
            try:
                f = bm.faces.new((c0, r0[jn][0], r0[j][0]))
                faces.append((f, 0.0, 0.0, j / rings_u, (j + 1) / rings_u))
            except ValueError:
                pass

    if cap_end:
        c1 = bm.verts.new(points[-1] + tangents[-1] * (radii[-1] * 0.95))
        r1 = rings[-1]
        for j in range(rings_u):
            jn = (j + 1) % rings_u
            try:
                f = bm.faces.new((c1, r1[j][0], r1[jn][0]))
                faces.append((f, 1.0, 1.0, j / rings_u, (j + 1) / rings_u))
            except ValueError:
                pass

    if uv_layer is not None or (store_t_color and vcol_layer is not None):
        for f, t0, t1, u0, u1 in faces:
            n_l = len(f.loops)
            for idx, loop in enumerate(f.loops):
                if n_l == 4:
                    u = u0 if idx in (0, 3) else u1
                    t = t0 if idx in (0, 1) else t1
                else:
                    # Non-degenerate triangle cap UVs (zero-area UV faces = 0!)
                    dt = 0.015 if t0 < 0.5 else -0.015
                    if idx == 0:
                        u, t = 0.5 * (u0 + u1), t0
                    elif idx == 1:
                        u, t = u0, t0 + dt
                    else:
                        u, t = u1, t0 + dt
                if uv_layer is not None:
                    loop[uv_layer].uv = (u, t)
                if store_t_color and vcol_layer is not None:
                    loop[vcol_layer] = (t0, t0, t0, 1.0) if n_l == 3 else (t, t, t, 1.0)


def cubic_bezier(p0: Vector, p1: Vector, p2: Vector, p3: Vector, n: int) -> list:
    pts = []
    for i in range(n):
        t = i / (n - 1)
        mt = 1.0 - t
        p = (mt ** 3) * p0 + 3 * (mt ** 2) * t * p1 + 3 * mt * (t ** 2) * p2 + (t ** 3) * p3
        pts.append(p)
    return pts


def add_curved_horn(
    bm: bmesh.types.BMesh,
    p0: Vector, p1: Vector, p2: Vector, p3: Vector,
    r_base: float, r_tip: float = 0.012,
    steps: int = 26, rings_u: int = 16,
    ring_amp: float = 0.082, ring_freq: float = 16.0,
    oval_ratio: float = 0.86,
    uv_layer=None, vcol_layer=None,
):
    """Sculpt a bold curved bone horn with deep base annuli and dark-to-ivory HornGrad."""
    pts = cubic_bezier(p0, p1, p2, p3, steps)
    radii = []
    for i in range(steps):
        t = i / (steps - 1)
        r = r_base * ((1.0 - t) ** 0.85) + r_tip * (t ** 0.85)
        if t < 0.08:
            r *= 1.0 + 0.14 * (1.0 - t / 0.08)
        radii.append(max(r, r_tip))
    add_lofted_tube(
        bm, pts, radii,
        rings_u=rings_u, oval_ratio=oval_ratio,
        cap_start=True, cap_end=True,
        ring_ridges_amp=ring_amp, ring_ridges_freq=ring_freq, ring_ridges_fade_end=0.74,
        flute_amp=0.028, flute_count=7,
        noise_amp=0.022, noise_scale=3.5,
        store_t_color=(vcol_layer is not None),
        uv_layer=uv_layer, vcol_layer=vcol_layer,
    )


# ---------------------------------------------------------------------------
# Anatomical Sculpted Human Skull WITH Dark Sculpted CavityAO in Eyes & Nose!
# ---------------------------------------------------------------------------
def add_human_skull(
    bm: bmesh.types.BMesh,
    matrix: Matrix,
    scale: float = 1.0,
    with_horns: bool = False,
    horn_scale: float = 1.0,
    detail: int = 2,
    cav_layer=None,
):
    """Build a crisp anatomical human skull facing -Y with dark-shaded hollow eye
    sockets, piriform nasal cavity, prominent brow/cheekbones, and upper tooth row!
    """
    tmp = bmesh.new()
    tmp_cav = tmp.loops.layers.color.new("CavityAO")
    # High-precision sculpted cranial resolution (zero polygonal faceting on eye orbits in close-ups!)
    segs = 36 if detail >= 2 else 26
    rings = 28 if detail >= 2 else 20
    bmesh.ops.create_uvsphere(tmp, u_segments=segs, v_segments=rings, radius=1.0)

    vert_ao = {}
    for v in tmp.verts:
        x, y, z = v.co.x, v.co.y, v.co.z
        nx = x * 0.82
        ny = y * 0.96
        nz = z * 0.98
        ao_val = 1.0

        if z < 0.05:
            t_low = min(1.0, (0.05 - z) / 1.05)
            nx *= (1.0 - 0.34 * (t_low ** 1.25))
            if y < 0.0:
                ny -= 0.16 * t_low * (-y)
                nz -= 0.22 * (t_low ** 1.3) * max(0.0, -y)
            else:
                ny *= (1.0 - 0.38 * (t_low ** 1.1))
                nz += 0.28 * (t_low ** 1.3) * y

        # Prominent supraorbital brow ridge
        brow = math.exp(-((z - 0.19) / 0.11) ** 2) * math.exp(-((abs(x) - 0.30) / 0.34) ** 2)
        if y < -0.30:
            ny -= 0.16 * brow * max(0.0, -y)

        # Prominent cheekbones / zygoma
        cheek = math.exp(-((abs(x) - 0.55) / 0.21) ** 2) * math.exp(-((z + 0.14) / 0.15) ** 2) * math.exp(-((y + 0.38) / 0.34) ** 2)
        nx += math.copysign(0.19 * cheek, x)
        ny -= 0.13 * cheek

        # Deep carved EYE SOCKETS + bold smooth orbital rim & dark CavityAO!
        if y < -0.28:
            for side in (-1.0, 1.0):
                dx = (x - side * 0.31) / 0.23
                dz = (z - 0.015) / 0.175
                d2 = dx * dx + dz * dz
                # Subtle raised bony orbital rim just outside the hollow socket!
                if 0.65 < d2 < 1.85:
                    rim = math.exp(-((math.sqrt(d2) - 1.08) / 0.24) ** 2)
                    ny -= 0.065 * rim
                if d2 < 1.35:
                    depth = math.exp(-d2 * 2.15)
                    ny += 0.56 * depth
                    ao_val = min(ao_val, max(0.025, 1.0 - 1.32 * depth))

            # Deep carved NASAL PIRIFORM APERTURE + crisp nasal bridge & dark CavityAO!
            w_scale = 1.30 if z < -0.25 else 0.70
            dxn = x / (0.130 * w_scale)
            dzn = (z + 0.25) / 0.180
            dn2 = dxn * dxn + dzn * dzn
            if dn2 < 1.35:
                ndepth = math.exp(-dn2 * 2.25)
                ny += 0.48 * ndepth
                ao_val = min(ao_val, max(0.03, 1.0 - 1.28 * ndepth))

            # Subtle dark shadow under cheekbones
            for side in (-1.0, 1.0):
                cf = math.exp(-((x - side * 0.34) / 0.18) ** 2) * math.exp(-((z + 0.36) / 0.16) ** 2)
                ny += 0.12 * cf
                ao_val = min(ao_val, 1.0 - 0.35 * cf)

        n_bump = noise.noise(Vector((nx, ny, nz)) * 4.5) * 0.016
        v.co = Vector((nx, ny, nz)) * (0.165 * scale)
        v.co += v.co.normalized() * (n_bump * 0.165 * scale)
        vert_ao[v] = ao_val

    for f in tmp.faces:
        for l in f.loops:
            a = vert_ao.get(l.vert, 1.0)
            l[tmp_cav] = (a, a, a, 1.0)

    # Crisp sculpted upper teeth along maxilla arch!
    n_teeth = 6
    for ti in range(n_teeth):
        frac = (ti / (n_teeth - 1)) * 2.0 - 1.0
        ang = frac * 0.88
        tx = math.sin(ang) * 0.070 * scale
        ty = (-0.118 - math.cos(ang) * 0.048) * scale
        tz = (-0.148 + abs(frac) * 0.012) * scale
        tw = 0.015 * scale
        th = 0.032 * scale
        td = 0.013 * scale
        m_tooth = Matrix.Translation((tx, ty, tz)) @ Euler((0.12, 0.0, -ang), "XYZ").to_matrix().to_4x4()
        res = bmesh.ops.create_icosphere(tmp, subdivisions=1, radius=1.0)
        for tv in res["verts"]:
            tv.co.x *= tw
            tv.co.y *= td
            tv.co.z *= th
            tv.co = m_tooth @ tv.co
        for tv in res["verts"]:
            for l in tv.link_loops:
                l[tmp_cav] = (0.95, 0.95, 0.95, 1.0)

    # Optional twin curving horns on the apex demon skulls!
    if with_horns:
        hs = scale * horn_scale
        for side in (-1.0, 1.0):
            p0 = Vector((side * 0.088 * scale, -0.02 * scale, 0.085 * scale))
            p1 = Vector((side * 0.25 * hs, -0.05 * hs, 0.15 * hs))
            p2 = Vector((side * 0.35 * hs, -0.04 * hs, 0.33 * hs))
            p3 = Vector((side * 0.20 * hs, 0.02 * hs, 0.49 * hs))
            add_curved_horn(
                tmp, p0, p1, p2, p3,
                r_base=0.058 * hs, r_tip=0.006 * hs,
                steps=16, rings_u=12, ring_amp=0.06, ring_freq=10.0,
            )

    bmesh.ops.transform(tmp, matrix=matrix, verts=tmp.verts[:])
    _merge_bmesh_into(tmp, bm, cav_layer=cav_layer)
    tmp.free()


# ---------------------------------------------------------------------------
# Anatomical Sculpted Bull / Ox Skull (crisp dark eye sockets + nasal cleft + horns!)
# ---------------------------------------------------------------------------
def add_bull_skull(
    bm_bone: bmesh.types.BMesh,
    bm_horns: bmesh.types.BMesh,
    matrix: Matrix,
    scale: float = 1.0,
    horn_spread: float = 1.0,
    horn_curl: float = 1.0,
    detail: int = 2,
    cav_layer=None,
    horn_uv=None,
    horn_vcol=None,
):
    """Build an unmistakable anatomical horned bull/ox skull.
    Separates skull bone (`bm_bone`) from dark-to-ivory ringed bull horns (`bm_horns`)
    so the bull horns get the exact authentic charcoal-base -> ivory-tip horn shader!
    Local orientation: snout points toward -Y, forehead is +Z, horns spread +-X.
    """
    tmp = bmesh.new()
    tmp_cav = tmp.loops.layers.color.new("CavityAO")
    segs = 30 if detail >= 2 else 20
    rings = 26 if detail >= 2 else 18
    bmesh.ops.create_uvsphere(tmp, u_segments=segs, v_segments=rings, radius=1.0)

    vert_ao = {}
    for v in tmp.verts:
        s = v.co.z        # -1 (snout tip) .. +1 (poll / forehead top)
        up = v.co.y       # -1 (palate) .. +1 (forehead/nasal ridge)
        side = v.co.x     # -1 .. +1
        ao_val = 1.0

        # Authentic long narrow bovine cranium proportions!
        if s > 0.20:
            w = 0.250 * (1.0 - 0.18 * max(0.0, s - 0.58))
            h = 0.165 * (1.0 - 0.14 * max(0.0, s - 0.50))
        elif s > -0.18:
            t = (s - (-0.18)) / 0.38
            w = 0.155 + 0.135 * math.sin(t * math.pi * 0.80)  # bold flared eye orbits!
            h = 0.145 + 0.025 * t
        else:
            t = max(0.0, (-0.18 - s) / 0.82)
            w = 0.150 * (1.0 - 0.62 * (t ** 0.85))  # slim tapered bovine snout!
            h = 0.135 * (1.0 - 0.60 * (t ** 1.10))

        lx = -side * w  # Right-handed mapping (x->-x, y->z, z->y has det=+1 -> zero inside-out normals!)
        ly = s * 0.48 - 0.08  # long proud snout extending forward (-Y)
        lz = up * h

        if s < -0.1:
            lz -= 0.095 * ((-0.1 - s) ** 1.35)
        if up > 0.35 and s > 0.0:
            lz *= 0.86

        # Prominent flared orbital bone rims
        orbit_rim = math.exp(-((s - 0.16) / 0.16) ** 2) * math.exp(-((abs(side) - 0.84) / 0.26) ** 2)
        lx += math.copysign(0.085 * orbit_rim, side)
        lz += 0.042 * orbit_rim * (1.0 if up > 0 else -0.5)

        # Deep carved DARK EYE SOCKETS (visible from both front-3/4 and side!)
        eye_d = ((s - 0.12) / 0.16) ** 2 + ((up - 0.05) / 0.42) ** 2
        if abs(side) > 0.35 and eye_d < 1.35:
            edepth = math.exp(-eye_d * 2.0) * max(0.0, (abs(side) - 0.35) / 0.65)
            lx -= math.copysign(0.13 * edepth, side)
            lz -= 0.03 * edepth
            ao_val = min(ao_val, max(0.04, 1.0 - 1.25 * edepth))

        # Deep carved DARK NASAL CAVITY cleft along front half of snout!
        if s < -0.32 and up > -0.15:
            nt = min(1.0, (-0.32 - s) / 0.48)
            nc = math.exp(-(side / 0.42) ** 2) * nt
            lz -= 0.095 * nc
            ao_val = min(ao_val, max(0.05, 1.0 - 1.18 * nc))

        # Cheekbone hollow & ridge
        cheek_h = math.exp(-((s + 0.16) / 0.24) ** 2) * math.exp(-((up + 0.12) / 0.36) ** 2)
        if abs(side) > 0.45:
            lx -= math.copysign(0.055 * cheek_h, side)
            ao_val = min(ao_val, 1.0 - 0.32 * cheek_h)

        nv = noise.noise(Vector((lx, ly, lz)) * 7.5) * 0.011
        v.co = Vector((lx, ly, lz)) * scale
        v.co += Vector((side, 0.2 * s, up)) * (nv * scale)
        vert_ao[v] = ao_val

    for f in tmp.faces:
        for l in f.loops:
            a = vert_ao.get(l.vert, 1.0)
            l[tmp_cav] = (a, a, a, 1.0)

    bmesh.ops.transform(tmp, matrix=matrix, verts=tmp.verts[:])
    _merge_bmesh_into(tmp, bm_bone, cav_layer=cav_layer)
    tmp.free()

    # Twin sweeping ringed BULL HORNS routed straight into `bm_horns` (dark base -> ivory tip!)
    tmp_h = bmesh.new()
    h_uv = tmp_h.loops.layers.uv.new("UVMap")
    h_vc = tmp_h.loops.layers.color.new("HornGrad")
    for side in (-1.0, 1.0):
        p0 = Vector((side * 0.17 * scale, 0.26 * scale, 0.08 * scale))
        p1 = Vector((side * 0.48 * scale * horn_spread, 0.24 * scale, 0.14 * scale))
        p2 = Vector((side * 0.62 * scale * horn_spread, 0.02 * scale, 0.38 * scale * horn_curl))
        p3 = Vector((side * 0.34 * scale * horn_spread, -0.18 * scale, 0.66 * scale * horn_curl))
        add_curved_horn(
            tmp_h, p0, p1, p2, p3,
            r_base=0.082 * scale, r_tip=0.009 * scale,
            steps=16 if detail >= 2 else 12,
            rings_u=12 if detail >= 2 else 9,
            ring_amp=0.072, ring_freq=12.0,
            uv_layer=h_uv, vcol_layer=h_vc,
        )
    bmesh.ops.transform(tmp_h, matrix=matrix, verts=tmp_h.verts[:])
    _merge_bmesh_into(tmp_h, bm_horns, uv_layer=horn_uv, vcol_layer=horn_vcol)
    tmp_h.free()


# ---------------------------------------------------------------------------
# Femur / Long Bone
# ---------------------------------------------------------------------------
def add_femur_bone(
    bm: bmesh.types.BMesh,
    p_start: Vector,
    p_end: Vector,
    radius: float = 0.08,
    arch: float = 0.04,
    rings_u: int = 10,
    cav_layer=None,
):
    delta = p_end - p_start
    length = delta.length
    if length < 1e-4:
        return
    axis = delta.normalized()
    ref = Vector((0, 0, 1)) if abs(axis.z) < 0.9 else Vector((1, 0, 0))
    side = axis.cross(ref).normalized()
    up = side.cross(axis).normalized()

    steps = 12
    pts, radii = [], []
    for i in range(steps):
        t = i / (steps - 1)
        bow = math.sin(t * math.pi) * arch * length
        p = p_start.lerp(p_end, t) + up * bow
        end_flare = math.exp(-(t / 0.14) ** 2) + math.exp(-((1.0 - t) / 0.14) ** 2)
        r = radius * (0.72 + 0.55 * end_flare)
        pts.append(p)
        radii.append(r)

    add_lofted_tube(
        bm, pts, radii,
        rings_u=rings_u, oval_ratio=0.88,
        cap_start=True, cap_end=True,
        flute_amp=0.05, flute_count=4,
        noise_amp=0.035, noise_scale=5.0,
    )

    tmp = bmesh.new()
    for end_pt, sgn in ((p_start, -1.0), (p_end, 1.0)):
        for k_side in (-1.0, 1.0):
            center = end_pt + axis * (sgn * radius * 0.35) + side * (k_side * radius * 0.72)
            res = bmesh.ops.create_icosphere(tmp, subdivisions=1, radius=radius * 0.90)
            for v in res["verts"]:
                v.co.z *= 0.85
                v.co += center
    _merge_bmesh_into(tmp, bm, cav_layer=cav_layer)
    tmp.free()


# ---------------------------------------------------------------------------
# Curved Thoracic Ribcage Section
# ---------------------------------------------------------------------------
def add_ribcage_section(bm: bmesh.types.BMesh, matrix: Matrix, scale: float = 1.0, num_ribs: int = 7, cav_layer=None):
    tmp = bmesh.new()
    spine_pts, spine_r = [], []
    for i in range(num_ribs + 2):
        t = i / (num_ribs + 1)
        sx = (t - 0.5) * 1.15 * scale
        sy = math.sin(t * math.pi) * 0.15 * scale
        sz = math.sin(t * math.pi) * 0.32 * scale
        spine_pts.append(Vector((sx, sy, sz)))
        spine_r.append((0.068 + 0.018 * math.sin(i * 2.5)) * scale)
    add_lofted_tube(tmp, spine_pts, spine_r, rings_u=8, flute_amp=0.08, flute_count=5)

    for i in range(num_ribs):
        t = (i + 0.5) / num_ribs
        idx_f = t * (len(spine_pts) - 1)
        i0 = int(idx_f)
        i1 = min(i0 + 1, len(spine_pts) - 1)
        root = spine_pts[i0].lerp(spine_pts[i1], idx_f - i0)
        rib_len = (0.72 + 0.24 * math.sin(t * math.pi)) * scale
        for side in (-1.0, 1.0):
            p0 = root.copy()
            p1 = root + Vector((0.08 * scale, side * 0.42 * rib_len, 0.32 * rib_len))
            p2 = root + Vector((0.18 * scale, side * 0.65 * rib_len, -0.05 * rib_len))
            p3 = root + Vector((0.24 * scale, side * 0.36 * rib_len, -0.45 * rib_len))
            pts = cubic_bezier(p0, p1, p2, p3, 10)
            rads = [(0.032 * (1.0 - 0.38 * (k / 9.0))) * scale for k in range(10)]
            add_lofted_tube(tmp, pts, rads, rings_u=7, oval_ratio=0.58)

    bmesh.ops.transform(tmp, matrix=matrix, verts=tmp.verts[:])
    _merge_bmesh_into(tmp, bm, cav_layer=cav_layer)
    tmp.free()


# ---------------------------------------------------------------------------
# Gnarled Dead Twisted Branches
# ---------------------------------------------------------------------------
def add_gnarled_branch(bm: bmesh.types.BMesh, root: Vector, direction: Vector, length: float, radius: float, rng: random.Random, depth: int = 2):
    d = direction.normalized()
    steps = 9 if depth >= 2 else 6
    pts = [root.copy()]
    rads = [radius]
    cur = root.copy()
    cur_d = d.copy()
    seg_len = length / (steps - 1)
    for i in range(1, steps):
        t = i / (steps - 1)
        jitter = Vector((rng.uniform(-0.38, 0.38), rng.uniform(-0.38, 0.38), rng.uniform(0.08, 0.40)))
        cur_d = (cur_d + jitter * 0.58).normalized()
        cur = cur + cur_d * seg_len
        pts.append(cur.copy())
        rads.append(max(radius * ((1.0 - t) ** 0.78), 0.012))

    add_lofted_tube(bm, pts, rads, rings_u=7 if depth >= 2 else 5, noise_amp=0.09)

    if depth > 0:
        n_forks = rng.randint(2, 3) if depth == 2 else rng.randint(1, 2)
        for _ in range(n_forks):
            fork_i = rng.randint(max(2, steps // 3), steps - 2)
            fork_pt = pts[fork_i]
            fork_r = rads[fork_i] * 0.74
            side_v = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), rng.uniform(0.35, 1.1))).normalized()
            fork_dir = (cur_d * 0.42 + side_v * 0.88).normalized()
            add_gnarled_branch(bm, fork_pt, fork_dir, length * rng.uniform(0.45, 0.70), fork_r, rng, depth=depth - 1)


# ---------------------------------------------------------------------------
# Sculpted Tooth & Curved Fang Builder
# ---------------------------------------------------------------------------
def add_sculpted_tooth(bm: bmesh.types.BMesh, matrix: Matrix, width: float, thickness: float, length: float,
                       is_fang: bool = False, curve_inward: float = 0.0, curve_side: float = 0.0):
    if is_fang:
        steps = 12
        pts, rads = [], []
        for i in range(steps):
            t = i / (steps - 1)
            px = curve_side * length * (t ** 1.65)
            py = curve_inward * length * (t ** 1.8)
            pz = length * t
            if t < 0.15:
                r = 0.5 * width * (0.86 + 0.20 * math.sin((t / 0.15) * math.pi * 0.5))
            else:
                u = (t - 0.15) / 0.85
                r = 0.5 * width * (1.06 * ((1.0 - u) ** 0.90))
            pts.append(matrix @ Vector((px, py, pz)))
            rads.append(max(r, 0.009))
        add_lofted_tube(bm, pts, rads, rings_u=10, oval_ratio=thickness / max(width, 1e-4), flute_amp=0.03, flute_count=4)
    else:
        tmp = bmesh.new()
        steps = 8
        rings_u = 10
        ring_list = []
        for i in range(steps):
            t = i / (steps - 1)
            if t < 0.22:
                w_fac = 0.82 + 0.18 * (t / 0.22)
                th_fac = 0.86 + 0.14 * (t / 0.22)
            elif t < 0.84:
                w_fac = 1.0 - 0.04 * ((t - 0.22) / 0.62)
                th_fac = 1.0 - 0.34 * ((t - 0.22) / 0.62)
            else:
                u = (t - 0.84) / 0.16
                w_fac = 0.96 * (1.0 - 0.18 * (u ** 2))
                th_fac = 0.66 * (1.0 - 0.58 * (u ** 1.5))

            pz = length * t
            py_curve = curve_inward * length * (t ** 1.6)
            ring = []
            for j in range(rings_u):
                ang = 2.0 * math.pi * j / rings_u
                ca, sa = math.cos(ang), math.sin(ang)
                sx = math.copysign(abs(ca) ** 0.60, ca) * (0.5 * width * w_fac)
                sy = math.copysign(abs(sa) ** 0.72, sa) * (0.5 * thickness * th_fac) + py_curve
                if sa < 0:
                    sy -= 0.08 * thickness * (1.0 - abs(ca))
                ring.append(tmp.verts.new(Vector((sx, sy, pz))))
            ring_list.append(ring)

        for i in range(steps - 1):
            for j in range(rings_u):
                jn = (j + 1) % rings_u
                tmp.faces.new((ring_list[i][j], ring_list[i][jn], ring_list[i + 1][jn], ring_list[i + 1][j]))
        c_bot = tmp.verts.new(Vector((0, 0, -0.02 * length)))
        c_top = tmp.verts.new(Vector((0, curve_inward * length, length * 1.02)))
        for j in range(rings_u):
            jn = (j + 1) % rings_u
            tmp.faces.new((c_bot, ring_list[0][jn], ring_list[0][j]))
            tmp.faces.new((c_top, ring_list[-1][j], ring_list[-1][jn]))

        bmesh.ops.transform(tmp, matrix=matrix, verts=tmp.verts[:])
        _merge_bmesh_into(tmp, bm)
        tmp.free()


# ---------------------------------------------------------------------------
# Architectural Beveled Box / Timber Beam
# ---------------------------------------------------------------------------
def add_beveled_box(bm: bmesh.types.BMesh, center: Vector, size: Vector, rot_euler: Euler = None,
                    bevel: float = 0.018, segments: int = 1, wood_warp: float = 0.0):
    tmp = bmesh.new()
    bmesh.ops.create_cube(tmp, size=1.0)
    for v in tmp.verts:
        v.co.x *= size.x
        v.co.y *= size.y
        v.co.z *= size.z
    if bevel > 0.0:
        b = min(bevel, min(size.x, size.y, size.z) * 0.28)
        bmesh.ops.bevel(
            tmp, geom=tmp.edges[:], offset=b, offset_type="OFFSET",
            segments=segments, profile=0.5, affect="EDGES", clamp_overlap=True,
        )
    if wood_warp > 0.0:
        for v in tmp.verts:
            v.co += Vector((
                noise.noise(v.co * 2.5 + Vector((1.3, 0, 0))),
                noise.noise(v.co * 2.5 + Vector((0, 2.7, 0))),
                noise.noise(v.co * 2.5 + Vector((0, 0, 4.1))),
            )) * wood_warp
    mat = Matrix.Translation(center)
    if rot_euler is not None:
        mat = mat @ rot_euler.to_matrix().to_4x4()
    bmesh.ops.transform(tmp, matrix=mat, verts=tmp.verts[:])
    _merge_bmesh_into(tmp, bm)
    tmp.free()


def _merge_bmesh_into(src: bmesh.types.BMesh, dst: bmesh.types.BMesh, uv_layer=None, vcol_layer=None, cav_layer=None):
    src_uv = src.loops.layers.uv.active
    src_vc = src.loops.layers.color.get("HornGrad")
    src_cav = src.loops.layers.color.get("CavityAO")
    vmap = {}
    for v in src.verts:
        vmap[v] = dst.verts.new(v.co)
    for f in src.faces:
        try:
            nf = dst.faces.new([vmap[v] for v in f.verts])
            nf.smooth = True
            for sl, dl in zip(f.loops, nf.loops):
                if uv_layer is not None and src_uv is not None:
                    dl[uv_layer].uv = sl[src_uv].uv
                if vcol_layer is not None and src_vc is not None:
                    dl[vcol_layer] = sl[src_vc]
                if cav_layer is not None:
                    dl[cav_layer] = sl[src_cav] if src_cav is not None else (1.0, 1.0, 1.0, 1.0)
        except ValueError:
            pass

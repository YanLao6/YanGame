"""Final high-res Cycles showcase renders (1280px, 128 spp OPTIX), high-precision
2K (2048x2048) AAA PBR texture synthesis, Unreal FBX + glTF GLB export, and
round-trip verification.

Usage:
  blender -b SM_MalevolentShrine.blend --factory-startup --python-exit-code 1 \
      -P export_and_render.py
"""
import json
import math
import os
import sys

import bpy
import numpy as np
from mathutils import Vector

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
BASE_DIR = os.path.dirname(SCRIPT_DIR)
SKILLS_DIR = os.path.abspath(os.path.join(BASE_DIR, "..", "..", ".agents", "skills"))
sys.path.insert(0, os.path.join(SKILLS_DIR, "blender-export-pipelines", "scripts"))
import export_asset  # noqa: E402


# ---------------------------------------------------------------------------
# 1. High-Precision 2K (2048x2048) AAA PBR Texture Synthesizer (NumPy -> PNG)
#    Synthesizes realistic multi-scale BaseColor (_BC), ORM (_ORM), and
#    high-frequency micro-detail Normal (_N) maps matching the Cycles shaders!
# ---------------------------------------------------------------------------
def _tileable_fbm(res: int, freq: int, octaves: int = 5, seed: int = 1, stretch_x: float = 1.0, stretch_y: float = 1.0):
    rng = np.random.default_rng(seed)
    out = np.zeros((res, res), dtype=np.float32)
    amp = 1.0
    norm = 0.0
    for o in range(octaves):
        fx = max(2, min(res // 2, int(freq * stretch_x * (2 ** o))))
        fy = max(2, min(res // 2, int(freq * stretch_y * (2 ** o))))
        grid = rng.random((fy, fx), dtype=np.float32)
        ys = np.linspace(0, fy, res, endpoint=False)
        xs = np.linspace(0, fx, res, endpoint=False)
        y0 = np.floor(ys).astype(int) % fy
        x0 = np.floor(xs).astype(int) % fx
        y1 = (y0 + 1) % fy
        x1 = (x0 + 1) % fx
        ty = (ys - np.floor(ys))[:, None]
        tx = (xs - np.floor(xs))[None, :]
        sy = ty * ty * (3.0 - 2.0 * ty)
        sx = tx * tx * (3.0 - 2.0 * tx)
        v00 = grid[y0[:, None], x0[None, :]]
        v10 = grid[y0[:, None], x1[None, :]]
        v01 = grid[y1[:, None], x0[None, :]]
        v11 = grid[y1[:, None], x1[None, :]]
        val = (v00 * (1 - sx) + v10 * sx) * (1 - sy) + (v01 * (1 - sx) + v11 * sx) * sy
        out += val * amp
        norm += amp
        amp *= 0.54
    return np.clip(out / norm, 0.0, 1.0)


def _linear_to_srgb(x):
    x = np.clip(x, 0.0, 1.0)
    return np.where(x <= 0.0031308, x * 12.92, 1.055 * (x ** (1.0 / 2.4)) - 0.055)


def _height_to_normal(h: np.ndarray, strength: float = 3.0):
    # Sobel-weighted gradient for crisp noise-free 2K normal maps!
    dx = (
        (np.roll(h, -1, axis=1) - np.roll(h, 1, axis=1)) * 2.0
        + (np.roll(np.roll(h, -1, axis=0), -1, axis=1) - np.roll(np.roll(h, -1, axis=0), 1, axis=1))
        + (np.roll(np.roll(h, 1, axis=0), -1, axis=1) - np.roll(np.roll(h, 1, axis=0), 1, axis=1))
    ) * (strength * 0.25)
    dy = (
        (np.roll(h, -1, axis=0) - np.roll(h, 1, axis=0)) * 2.0
        + (np.roll(np.roll(h, -1, axis=0), -1, axis=1) - np.roll(np.roll(h, 1, axis=0), -1, axis=1))
        + (np.roll(np.roll(h, -1, axis=0), 1, axis=1) - np.roll(np.roll(h, 1, axis=0), 1, axis=1))
    ) * (strength * 0.25)
    nx = -dx
    ny = -dy
    nz = np.ones_like(h)
    inv = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz + 1e-8)
    rgb = np.stack([nx * inv * 0.5 + 0.5, ny * inv * 0.5 + 0.5, nz * inv * 0.5 + 0.5], axis=-1)
    return np.clip(rgb, 0.0, 1.0)


def _save_png(arr_rgb: np.ndarray, filepath: str, is_data: bool = False):
    h, w, _ = arr_rgb.shape
    rgba = np.ones((h, w, 4), dtype=np.float32)
    rgba[:, :, :3] = arr_rgb
    im = bpy.data.images.new(os.path.basename(filepath), width=w, height=h, alpha=False)
    im.colorspace_settings.name = "Non-Color" if is_data else "sRGB"
    im.pixels.foreach_set(rgba.ravel())
    im.filepath_raw = filepath
    im.file_format = "PNG"
    im.save()
    bpy.data.images.remove(im)


def generate_engine_textures(tex_dir: str):
    """Generate crisp 2K (hero) & 1K (secondary) AAA PBR texture sets (_BC, _ORM, _N)."""
    os.makedirs(tex_dir, exist_ok=True)
    # (col_hi, col_lo, r_lo, r_hi, bump_s, mode, res, seed)
    specs = {
        "M_Bone_Aged":        ((0.40, 0.33, 0.23),   (0.17, 0.13, 0.088),  0.42, 0.84, 4.5, "bone",   2048, 11),
        "M_Bone_Pillar":      ((0.33, 0.265, 0.185), (0.135, 0.102, 0.068), 0.48, 0.88, 5.2, "pillar", 2048, 12),
        "M_Bone_Dark":        ((0.065, 0.052, 0.040), (0.025, 0.020, 0.015), 0.80, 0.96, 4.0, "stone", 1024, 13),
        "M_Teeth_Enamel":     ((0.68, 0.62, 0.50),   (0.36, 0.29, 0.19),   0.14, 0.32, 1.6, "teeth",  1024, 14),
        "M_Horn_Ringed":      ((0.54, 0.45, 0.31),   (0.036, 0.030, 0.025), 0.24, 0.82, 5.5, "horn",  2048, 15),
        "M_Flesh_Throat":     ((0.035, 0.009, 0.012), (0.004, 0.001, 0.002), 0.24, 0.60, 3.8, "flesh", 1024, 16),
        "M_Flesh_Tongue":     ((0.145, 0.035, 0.042), (0.048, 0.012, 0.016), 0.12, 0.30, 4.2, "tongue", 1024, 17),
        "M_Wood_Weathered":   ((0.082, 0.044, 0.025), (0.022, 0.011, 0.006), 0.56, 0.88, 5.2, "wood",  2048, 18),
        "M_Wood_Dark":        ((0.050, 0.026, 0.015), (0.014, 0.007, 0.004), 0.58, 0.90, 4.8, "wood",  1024, 19),
        "M_Roof_CrimsonTile": ((0.30, 0.014, 0.010),  (0.068, 0.003, 0.002), 0.24, 0.52, 3.0, "tile",  2048, 20),
        "M_Roof_RidgeRed":    ((0.24, 0.010, 0.008),  (0.050, 0.002, 0.002), 0.20, 0.46, 2.6, "tile",  1024, 21),
        "M_Stone_Steps":      ((0.145, 0.130, 0.110),  (0.048, 0.043, 0.037), 0.62, 0.94, 5.4, "stone", 2048, 22),
        "M_Dead_Branch":      ((0.055, 0.028, 0.016), (0.014, 0.007, 0.004), 0.72, 0.94, 5.8, "bark",  1024, 23),
    }

    paths = {}
    for mat_name, (col_hi, col_lo, r_lo, r_hi, bump_s, mode, res, seed) in specs.items():
        short = mat_name.replace("M_", "T_")
        rng = np.random.default_rng(seed + 500)

        if mode == "horn":
            fbm = _tileable_fbm(res, freq=6, octaves=5, seed=seed)
            fib = _tileable_fbm(res, freq=22, octaves=4, seed=seed + 50, stretch_x=2.5, stretch_y=0.3)
            v_grad = np.broadcast_to(np.linspace(0.0, 1.0, res, dtype=np.float32)[:, None], (res, res))
            ring_mask = np.clip(1.0 - v_grad / 0.72, 0.0, 1.0)
            rings = ((v_grad * 18.0 + fbm * 0.65) % 1.0)
            rings = (1.0 - rings) * ring_mask
            fac = np.clip((v_grad + (fib - 0.5) * 0.14 - 0.05) / 0.67, 0.0, 1.0)
            h_map = fib * 0.42 + rings * 0.58
            rough = r_hi * (1.0 - fac) + r_lo * fac
            ao = np.clip(0.68 + 0.32 * (1.0 - rings * 0.75), 0.35, 1.0)
            fac = np.clip(fac * (1.0 - rings * 0.35), 0.0, 1.0)

        elif mode in ("wood", "bark"):
            sy = 4.5 if mode == "wood" else 2.2
            fbm = _tileable_fbm(res, freq=6, octaves=5, seed=seed, stretch_x=0.6, stretch_y=sy)
            u_grid = np.broadcast_to(np.linspace(0.0, 1.0, res, dtype=np.float32)[None, :], (res, res))
            rings = 0.5 + 0.5 * np.sin((u_grid * (16.0 if mode == "wood" else 28.0) + fbm * 4.5) * 2.0 * math.pi)
            splint = _tileable_fbm(res, freq=26, octaves=4, seed=seed + 70, stretch_x=0.5, stretch_y=3.0)
            fac = np.clip(rings * 0.58 + splint * 0.42, 0.0, 1.0)
            h_map = fac
            rough = r_hi - (r_hi - r_lo) * fac
            ao = np.clip(0.65 + 0.35 * fac, 0.35, 1.0)

        elif mode in ("bone", "pillar"):
            macro = _tileable_fbm(res, freq=5, octaves=5, seed=seed)
            fib = _tileable_fbm(res, freq=14, octaves=4, seed=seed + 30,
                                stretch_x=(2.5 if mode == "pillar" else 1.2),
                                stretch_y=(0.35 if mode == "pillar" else 1.2))
            pores = rng.random((res, res), dtype=np.float32) * 0.35 + _tileable_fbm(res, freq=48, octaves=3, seed=seed + 90) * 0.65
            # Localized desiccation cracks
            cr_src = _tileable_fbm(res, freq=9, octaves=3, seed=seed + 130)
            cracks = np.clip(1.0 - np.abs(cr_src - 0.5) * 38.0, 0.0, 1.0) * (macro > 0.45)
            fac = np.clip(macro * 0.62 + fib * 0.38 - cracks * 0.45, 0.0, 1.0)
            h_map = np.clip(fib * 0.48 + pores * 0.38 + macro * 0.14 - cracks * 0.65, 0.0, 1.0)
            rough = r_lo + (r_hi - r_lo) * (1.0 - fac * 0.7 + pores * 0.25)
            ao = np.clip(0.72 + 0.28 * fac - cracks * 0.4, 0.3, 1.0)

        elif mode == "tile":
            macro = _tileable_fbm(res, freq=6, octaves=5, seed=seed, stretch_x=1.4, stretch_y=0.6)
            clay = _tileable_fbm(res, freq=28, octaves=4, seed=seed + 60)
            # Subtle kiln tile grid color shift
            gx = (np.linspace(0, 8, res, endpoint=False).astype(int))[None, :]
            gy = (np.linspace(0, 8, res, endpoint=False).astype(int))[:, None]
            tile_hash = ((gx * 73 + gy * 151 + seed * 31) % 100) / 100.0
            fac = np.clip(macro * 0.68 + tile_hash * 0.22 + clay * 0.10, 0.0, 1.0)
            h_map = clay * 0.7 + macro * 0.3
            rough = r_lo + (r_hi - r_lo) * (1.0 - macro * 0.65)
            ao = np.clip(0.76 + 0.24 * fac, 0.45, 1.0)

        elif mode == "stone":
            macro = _tileable_fbm(res, freq=5, octaves=5, seed=seed)
            speck = rng.random((res, res), dtype=np.float32) * 0.45 + _tileable_fbm(res, freq=64, octaves=3, seed=seed + 80) * 0.55
            cr_src = _tileable_fbm(res, freq=7, octaves=3, seed=seed + 140)
            cracks = np.clip(1.0 - np.abs(cr_src - 0.5) * 32.0, 0.0, 1.0)
            fac = np.clip(macro * 0.60 + speck * 0.40 - cracks * 0.45, 0.0, 1.0)
            h_map = np.clip(macro * 0.45 + speck * 0.55 - cracks * 0.65, 0.0, 1.0)
            rough = r_lo + (r_hi - r_lo) * (0.4 + 0.6 * (1.0 - macro))
            ao = np.clip(0.68 + 0.32 * fac - cracks * 0.42, 0.25, 1.0)

        else:  # teeth / flesh / tongue
            macro = _tileable_fbm(res, freq=8, octaves=5, seed=seed)
            micro = _tileable_fbm(res, freq=48 if mode == "tongue" else 24, octaves=3, seed=seed + 110)
            fac = np.clip(macro * 0.72 + micro * 0.28, 0.0, 1.0)
            h_map = macro * 0.45 + micro * 0.55
            rough = r_lo + (r_hi - r_lo) * (1.0 - fac * 0.6)
            ao = np.clip(0.75 + 0.25 * fac, 0.4, 1.0)

        c_hi = np.array(col_hi, dtype=np.float32)[None, None, :]
        c_lo = np.array(col_lo, dtype=np.float32)[None, None, :]
        bc_lin = c_lo * (1.0 - fac[:, :, None]) + c_hi * fac[:, :, None]
        bc_srgb = _linear_to_srgb(bc_lin)

        orm = np.stack([ao, np.clip(rough, 0.05, 0.99), np.zeros_like(rough)], axis=-1)
        nrm = _height_to_normal(h_map, strength=bump_s)

        p_bc = os.path.join(tex_dir, f"{short}_BC.png")
        p_orm = os.path.join(tex_dir, f"{short}_ORM.png")
        p_n = os.path.join(tex_dir, f"{short}_N.png")
        _save_png(bc_srgb, p_bc, is_data=False)
        _save_png(orm, p_orm, is_data=True)
        _save_png(nrm, p_n, is_data=True)
        paths[mat_name] = (p_bc, p_orm, p_n)
    return paths


def rewire_materials_for_engine_export(tex_paths: dict):
    """Replace procedural shaders IN-MEMORY with clean 2K image-texture -> Principled BSDF chains."""
    for mat_name, (p_bc, p_orm, p_n) in tex_paths.items():
        mat = bpy.data.materials.get(mat_name)
        if mat is None:
            continue
        if hasattr(mat, "use_nodes"):
            mat.use_nodes = True
        nt = mat.node_tree
        nt.nodes.clear()

        out = nt.nodes.new("ShaderNodeOutputMaterial")
        out.location = (520, 0)
        bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
        bsdf.location = (200, 0)
        nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

        img_bc = bpy.data.images.load(p_bc, check_existing=True)
        img_bc.colorspace_settings.name = "sRGB"
        t_bc = nt.nodes.new("ShaderNodeTexImage")
        t_bc.image = img_bc
        t_bc.location = (-320, 260)
        nt.links.new(t_bc.outputs["Color"], bsdf.inputs["Base Color"])

        img_orm = bpy.data.images.load(p_orm, check_existing=True)
        img_orm.colorspace_settings.name = "Non-Color"
        t_orm = nt.nodes.new("ShaderNodeTexImage")
        t_orm.image = img_orm
        t_orm.location = (-320, 0)
        sep = nt.nodes.new("ShaderNodeSeparateColor")
        sep.location = (-40, 0)
        nt.links.new(t_orm.outputs["Color"], sep.inputs["Color"])
        nt.links.new(sep.outputs["Green"], bsdf.inputs["Roughness"])
        nt.links.new(sep.outputs["Blue"], bsdf.inputs["Metallic"])

        img_n = bpy.data.images.load(p_n, check_existing=True)
        img_n.colorspace_settings.name = "Non-Color"
        t_n = nt.nodes.new("ShaderNodeTexImage")
        t_n.image = img_n
        t_n.location = (-320, -260)
        nmap = nt.nodes.new("ShaderNodeNormalMap")
        nmap.location = (-40, -260)
        nmap.inputs["Strength"].default_value = 0.85
        nt.links.new(t_n.outputs["Color"], nmap.inputs["Color"])
        nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])


# ---------------------------------------------------------------------------
# 2. Final High-Res Cycles Showcase Suite (1280px, 128 spp OPTIX) + QA Sheet
# ---------------------------------------------------------------------------
def render_final_suite(render_dir: str, samples: int = 128, res: int = 1280):
    os.makedirs(render_dir, exist_ok=True)
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    prefs = bpy.context.preferences.addons.get("cycles")
    if prefs:
        cp = prefs.preferences
        for dev_type in ("OPTIX", "CUDA", "HIP", "METAL", "ONEAPI"):
            try:
                cp.compute_device_type = dev_type
                cp.get_devices()
                if any(d.type == dev_type for d in cp.devices):
                    for d in cp.devices:
                        d.use = (d.type == dev_type)
                    sc.cycles.device = "GPU"
                    try:
                        sc.cycles.denoiser = "OPTIX" if dev_type == "OPTIX" else "OPENIMAGEDENOISE"
                    except Exception:
                        pass
                    break
            except Exception:
                continue
    sc.cycles.samples = samples
    sc.cycles.use_adaptive_sampling = True
    sc.cycles.adaptive_threshold = 0.012
    sc.cycles.use_denoising = True
    sc.render.film_transparent = False
    sc.render.image_settings.file_format = "PNG"

    shots = [
        ("Cam_Front_Ortho",   "01_Front_Ortho.png",          res, res),
        ("Cam_Top_Ortho",     "02_Top_Ortho.png",            int(res * 0.85), res),
        ("Cam_Side_Ortho",    "03_Side_Ortho.png",           res, res),
        ("Cam_Hero_34",       "04_Hero_34_Front.png",        res, res),
        ("Cam_Low_Dramatic",  "05_Low_Dramatic.png",         res, res),
        ("Cam_Closeup_Mouth", "06_Closeup_Mouth_Stairs.png", res, res),
        ("Cam_Closeup_Roof",  "07_Closeup_Roof_Gable.png",   res, res),
    ]
    out_paths = []
    for cname, fname, rx, ry in shots:
        cam = bpy.data.objects.get(cname)
        if cam is None:
            continue
        sc.camera = cam
        sc.render.resolution_x = rx
        sc.render.resolution_y = ry
        p = os.path.join(render_dir, fname)
        sc.render.filepath = p
        bpy.ops.render.render(write_still=True)
        out_paths.append(p)

    # Workbench QA Contact Sheet
    r, sh = sc.render, sc.display.shading
    saved_eng = r.engine
    r.engine = "BLENDER_WORKBENCH"
    r.resolution_x = r.resolution_y = 640
    sh.light = "STUDIO"
    sh.show_cavity = True
    sh.show_object_outline = True
    sh.color_type = "RANDOM"

    g_obj = bpy.data.objects.get("LD_GroundPlane")
    if g_obj:
        g_obj.hide_render = True

    qa_cams = ["Cam_Front_Ortho", "Cam_Top_Ortho", "Cam_Side_Ortho", "Cam_Hero_34"]
    tiles = []
    for cname in qa_cams:
        sc.camera = bpy.data.objects[cname]
        tmp_p = os.path.join(render_dir, f"_tmp_{cname}.png")
        r.filepath = tmp_p
        bpy.ops.render.render(write_still=True)
        im = bpy.data.images.load(tmp_p, check_existing=False)
        buf = np.empty(640 * 640 * 4, dtype=np.float32)
        im.pixels.foreach_get(buf)
        tiles.append(buf.reshape(640, 640, 4))
        bpy.data.images.remove(im)
        os.remove(tmp_p)

    sheet = np.ones((1280, 1280, 4), dtype=np.float32)
    for i, a in enumerate(tiles):
        rr, cc = 1 - i // 2, i % 2
        sheet[rr * 640:(rr + 1) * 640, cc * 640:(cc + 1) * 640] = a
    im_s = bpy.data.images.new("QA_Sheet", 1280, 1280, alpha=True)
    im_s.pixels.foreach_set(sheet.ravel())
    qa_path = os.path.join(render_dir, "08_QA_RandomColor_Sheet.png")
    im_s.filepath_raw = qa_path
    im_s.file_format = "PNG"
    im_s.save()
    bpy.data.images.remove(im_s)
    out_paths.append(qa_path)

    if g_obj:
        g_obj.hide_render = False
    r.engine = saved_eng
    return out_paths


def verify_fbx_roundtrip(fbx_path: str):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=fbx_path)
    bpy.context.view_layer.update()
    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    pts = [o.matrix_world @ Vector(c) for o in meshes for c in o.bound_box]
    lo = Vector((min(p.x for p in pts), min(p.y for p in pts), min(p.z for p in pts)))
    hi = Vector((max(p.x for p in pts), max(p.y for p in pts), max(p.z for p in pts)))
    dims = hi - lo
    tris = sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in meshes)
    scales_ok = all(all(abs(s - 1.0) < 1e-3 for s in o.scale) for o in meshes)
    return {
        "fbx_reimport_objects": len(meshes),
        "fbx_reimport_materials": len(bpy.data.materials),
        "fbx_reimport_tris": tris,
        "fbx_reimport_dimensions_m": [round(dims.x, 3), round(dims.y, 3), round(dims.z, 3)],
        "fbx_reimport_scales_ok": scales_ok,
    }


def main():
    render_dir = os.path.join(BASE_DIR, "Renders_Final")
    tex_dir = os.path.join(BASE_DIR, "Textures")
    fbx_out = os.path.join(BASE_DIR, "SM_MalevolentShrine.fbx")
    glb_out = os.path.join(BASE_DIR, "SM_MalevolentShrine.glb")

    rendered = render_final_suite(render_dir, samples=128, res=1280)
    tex_paths = generate_engine_textures(tex_dir)
    rewire_materials_for_engine_export(tex_paths)

    fbx_res = export_asset.run(
        preset="unreal",
        collection="ASSET_MalevolentShrine",
        out=fbx_out,
        no_anim=True,
        set=["path_mode=COPY", "embed_textures=true"],
    )
    glb_res = export_asset.run(
        preset="gltf",
        collection="ASSET_MalevolentShrine",
        out=glb_out,
        no_anim=True,
    )
    rt_info = verify_fbx_roundtrip(fbx_out)

    result = {
        "ok": fbx_res["ok"] and glb_res["ok"],
        "rendered": rendered,
        "textures_generated": len(tex_paths) * 3,
        "fbx": fbx_res,
        "glb": glb_res,
        "fbx_roundtrip": rt_info,
    }
    print("@@JSON@@" + json.dumps(result, ensure_ascii=False))


if __name__ == "__main__":
    main()

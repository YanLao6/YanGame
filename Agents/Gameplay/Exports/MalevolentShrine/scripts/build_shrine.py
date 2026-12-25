"""Master headless builder for Sukuna's Malevolent Shrine (伏魔御厨子).

Usage:
  blender -b --factory-startup --python-exit-code 1 -P build_shrine.py -- \
      [--save //SM_MalevolentShrine.blend] [--render-dir //Renders] \
      [--samples 64] [--res 1024] [--skip-renders]
"""
import argparse
import json
import math
import os
import sys

import bpy
import bmesh
from mathutils import Vector, Euler

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

import config as C
import geom_utils as G
import build_body
import build_roof
import materials


def _clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.unit_settings.system = "METRIC"
    sc.unit_settings.scale_length = 1.0
    sc.unit_settings.length_unit = "METERS"


def _configure_cycles(samples: int = 64, res_x: int = 1024, res_y: int = 1024):
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    # Auto-select OPTIX / CUDA GPU on RTX 4070 Ti SUPER!
    prefs = bpy.context.preferences.addons.get("cycles")
    gpu_used = "CPU"
    if prefs:
        cp = prefs.preferences
        for dev_type in ("OPTIX", "CUDA", "HIP", "METAL", "ONEAPI"):
            try:
                cp.compute_device_type = dev_type
                cp.get_devices()
                gpu_devs = [d for d in cp.devices if d.type == dev_type]
                if gpu_devs:
                    for d in cp.devices:
                        d.use = (d.type == dev_type)
                    sc.cycles.device = "GPU"
                    gpu_used = dev_type
                    break
            except Exception:
                continue

    sc.cycles.samples = samples
    sc.cycles.use_adaptive_sampling = True
    sc.cycles.adaptive_threshold = 0.025 if samples <= 96 else 0.012
    sc.cycles.use_denoising = True
    try:
        sc.cycles.denoiser = "OPTIX" if gpu_used == "OPTIX" else "OPENIMAGEDENOISE"
    except Exception:
        sc.cycles.denoiser = "OPENIMAGEDENOISE"
    sc.cycles.max_bounces = 8
    sc.cycles.diffuse_bounces = 4
    sc.cycles.glossy_bounces = 3
    sc.cycles.sample_clamp_indirect = 8.0

    sc.render.resolution_x = res_x
    sc.render.resolution_y = res_y
    sc.render.resolution_percentage = 100
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_mode = "RGBA"

    # Neutral AgX look for crisp photographic readability matching concept art
    sc.view_settings.view_transform = "AgX"
    try:
        sc.view_settings.look = "AgX - Punchy"
    except Exception:
        try:
            sc.view_settings.look = "None"
        except Exception:
            pass
    sc.view_settings.exposure = -0.35
    return gpu_used


def _setup_lookdev_rig():
    """Build studio 3-point + soft dome lighting and orthographic/hero cameras in LD_Lookdev."""
    sc = bpy.context.scene
    col_ld = G.get_or_create_collection("LD_Lookdev")

    # Photographic Procedural Studio HDRI Environment:
    # - Camera rays see a clean neutral studio backdrop (0.28 linear ~ neutral mid-grey)
    # - Glossy/diffuse/transmission rays see a dynamic studio softbox dome with
    #   warm overhead highlight, cool side bounce, and darker floor reflection so
    #   wet fangs, glazed crimson clay tiles, polished horn tips & wet tongue pop!
    world = bpy.data.worlds.new("W_ShrineStudio")
    sc.world = world
    if hasattr(world, "use_nodes"):
        world.use_nodes = True
    nt = world.node_tree
    nt.nodes.clear()

    tc = nt.nodes.new("ShaderNodeTexCoord")
    tc.location = (-720, 120)
    sep = nt.nodes.new("ShaderNodeSeparateXYZ")
    sep.location = (-520, 120)
    nt.links.new(tc.outputs["Generated"], sep.inputs["Vector"])

    # Studio sky-to-horizon-to-floor reflection dome gradient
    dome_ramp = nt.nodes.new("ShaderNodeValToRGB")
    dome_ramp.location = (-300, 180)
    e0 = dome_ramp.color_ramp.elements[0]
    e0.position = 0.0
    e0.color = (0.05, 0.05, 0.06, 1.0)    # Dark grounded floor reflection
    e1 = dome_ramp.color_ramp.elements[1]
    e1.position = 0.92
    e1.color = (0.85, 0.82, 0.78, 1.0)    # Balanced warm overhead studio skylight dome
    e_h = dome_ramp.color_ramp.elements.new(0.48)
    e_h.color = (0.18, 0.20, 0.24, 1.0)   # Cool neutral studio horizon band
    e_s = dome_ramp.color_ramp.elements.new(0.68)
    e_s.color = (0.44, 0.43, 0.41, 1.0)
    nt.links.new(sep.outputs["Z"], dome_ramp.inputs["Fac"])

    bg_env = nt.nodes.new("ShaderNodeBackground")
    bg_env.location = (-40, 180)
    bg_env.inputs["Strength"].default_value = 0.42
    nt.links.new(dome_ramp.outputs["Color"], bg_env.inputs["Color"])

    # Clean studio camera backdrop (keeps orthographic/hero shots crisp & distraction-free!)
    bg_cam = nt.nodes.new("ShaderNodeBackground")
    bg_cam.location = (-40, -20)
    bg_cam.inputs["Color"].default_value = (0.22, 0.22, 0.23, 1.0)
    bg_cam.inputs["Strength"].default_value = 1.0

    lp = nt.nodes.new("ShaderNodeLightPath")
    lp.location = (-40, 360)

    mix_s = nt.nodes.new("ShaderNodeMixShader")
    mix_s.location = (220, 120)
    nt.links.new(lp.outputs["Is Camera Ray"], mix_s.inputs["Fac"])
    nt.links.new(bg_env.outputs["Background"], mix_s.inputs[1])
    nt.links.new(bg_cam.outputs["Background"], mix_s.inputs[2])

    wout = nt.nodes.new("ShaderNodeOutputWorld")
    wout.location = (440, 120)
    nt.links.new(mix_s.outputs["Shader"], wout.inputs["Surface"])

    # 3-Point Photographic Softbox Rig (crisper directional specular & shadow sculpting!)
    def add_area(name, loc, target, energy, size, color=(1.0, 1.0, 1.0), spread_deg=110.0):
        ld = bpy.data.lights.new(name, type="AREA")
        ld.energy = energy
        ld.size = size
        ld.color = color
        if hasattr(ld, "spread"):
            ld.spread = math.radians(spread_deg)
        lo = bpy.data.objects.new(name, ld)
        lo.location = Vector(loc)
        lo.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        col_ld.objects.link(lo)
        return lo

    target = (0.0, 0.0, 4.6)
    # Key softbox: focused warm directional sunlight-style studio key (crisp sculpted shadows!)
    add_area("L_Key", (-11.0, -12.5, 14.2), target, energy=11000.0, size=5.5, color=(1.0, 0.95, 0.87), spread_deg=78.0)
    # Fill softbox: cool sky reflection opposite side
    add_area("L_Fill", (13.2, -9.5, 7.2), target, energy=3000.0, size=9.5, color=(0.80, 0.89, 1.0), spread_deg=115.0)
    # Crisp Back-Top Rim light: carves glowing silhouette rims along horns, skulls & glazed red tiles!
    add_area("L_Rim", (4.5, 14.0, 15.2), target, energy=9500.0, size=5.8, color=(1.0, 0.91, 0.82), spread_deg=75.0)
    # Subtle low-angle specular kicker so wet tongue & fangs catch razor highlights inside dark maw!
    add_area("L_FrontFill", (-2.2, -14.2, 3.6), (0.0, 0.0, 3.5), energy=1800.0, size=7.0, color=(1.0, 0.96, 0.92), spread_deg=95.0)

    # Ground shadow catcher / studio cyclorama disc (hidden from asset QA, only in LD_Lookdev)
    bm_g = bmesh.new()
    bmesh.ops.create_circle(bm_g, cap_ends=True, radius=32.0, segments=48)
    for v in bm_g.verts:
        v.co.z = -0.002
    g_me = bpy.data.meshes.new("LD_GroundPlane")
    bm_g.to_mesh(g_me)
    bm_g.free()
    g_obj = bpy.data.objects.new("LD_GroundPlane", g_me)
    col_ld.objects.link(g_obj)
    g_obj.is_shadow_catcher = True

    # Cameras
    cams = {}
    def add_cam(name, loc, aim, ortho=False, ortho_scale=11.4, lens=65.0):
        cd = bpy.data.cameras.new(name)
        cd.clip_start = 0.2
        cd.clip_end = 150.0
        if ortho:
            cd.type = "ORTHO"
            cd.ortho_scale = ortho_scale
        else:
            cd.type = "PERSP"
            cd.lens = lens
        co = bpy.data.objects.new(name, cd)
        co.location = Vector(loc)
        co.rotation_euler = (Vector(aim) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        col_ld.objects.link(co)
        cams[name] = co
        return co

    # 1. Orthographic Front View (direct 1:1 comparison with Reference Image 1!)
    add_cam("Cam_Front_Ortho", (0.0, -24.0, 5.05), (0.0, 0.0, 5.05), ortho=True, ortho_scale=11.2)
    # 2. Orthographic Top View (direct 1:1 comparison with Reference Image 2!)
    add_cam("Cam_Top_Ortho", (0.0, -0.001, 26.0), (0.0, 0.0, 4.0), ortho=True, ortho_scale=13.2)
    # 3. Orthographic Right Side View
    add_cam("Cam_Side_Ortho", (24.0, 0.0, 5.05), (0.0, 0.0, 5.05), ortho=True, ortho_scale=12.4)
    # 4. Hero 3/4 Perspective Shot
    add_cam("Cam_Hero_34", (13.8, -16.2, 8.6), (0.0, 0.0, 4.75), ortho=False, lens=55.0)
    # 5. Low Monumental Dramatic Angle (looking up at the demonic jaws & horns!)
    add_cam("Cam_Low_Dramatic", (-10.2, -15.5, 3.2), (0.0, 0.0, 4.9), ortho=False, lens=42.0)
    # 6. Closeup: Mouth, Fangs, Stairs & Bull Skulls
    add_cam("Cam_Closeup_Mouth", (2.6, -11.2, 3.3), (0.0, -1.8, 2.8), ortho=False, lens=55.0)
    # 7. Closeup: Roof Gable, Gegyo, Brackets, Apex Skull & Giant Horns
    add_cam("Cam_Closeup_Roof", (3.8, -12.5, 8.2), (0.0, -1.8, 7.6), ortho=False, lens=55.0)

    sc.camera = cams["Cam_Hero_34"]
    return cams, col_ld


def _apply_clean_uvs(objects):
    """Normalize UVs across every object so zero-area faces and OOB issues stay clean."""
    for ob in objects:
        if ob.type != "MESH":
            continue
        G.normalize_uvs_to_unit(ob.data)


def run(save_path="", render_dir="", samples=64, res=1024, skip_renders=False, views=None):
    _clear_scene()
    root_col = G.get_or_create_collection("ASSET_MalevolentShrine")

    # Author PBR materials first
    materials.create_all_materials()

    # Build lower 4-way symmetric architecture & upper Irimoya roof + horns
    body_objs = build_body.build_shrine_body(root_col)
    roof_objs = build_roof.build_shrine_roof(root_col)
    all_asset_objs = list(body_objs.values()) + list(roof_objs.values())

    # Clean transforms & UVs
    bpy.context.view_layer.update()
    _apply_clean_uvs(all_asset_objs)
    bpy.data.orphans_purge(do_recursive=True)

    # Compute exact bounding box & poly stats
    pts = [o.matrix_world @ Vector(c) for o in all_asset_objs for c in o.bound_box]
    lo = Vector((min(p.x for p in pts), min(p.y for p in pts), min(p.z for p in pts)))
    hi = Vector((max(p.x for p in pts), max(p.y for p in pts), max(p.z for p in pts)))
    dims = hi - lo
    total_tris = sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in all_asset_objs)
    per_obj = {o.name: sum(len(p.vertices) - 2 for p in o.data.polygons) for o in all_asset_objs}

    # Setup look-dev lighting & cameras
    cams, _ = _setup_lookdev_rig()
    gpu_used = _configure_cycles(samples=samples, res_x=res, res_y=res)

    if save_path:
        save_abs = os.path.abspath(save_path)
        os.makedirs(os.path.dirname(save_abs), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=save_abs)

    rendered = []
    if render_dir and not skip_renders:
        r_abs = os.path.abspath(render_dir)
        os.makedirs(r_abs, exist_ok=True)
        sc = bpy.context.scene
        sc.render.film_transparent = False
        target_views = views or ["Cam_Front_Ortho", "Cam_Top_Ortho", "Cam_Side_Ortho", "Cam_Hero_34"]
        for cname in target_views:
            if cname not in cams:
                continue
            sc.camera = cams[cname]
            # Adjust aspect ratio for Top Ortho (matches vertical proportion of Image 2!)
            if cname == "Cam_Top_Ortho":
                sc.render.resolution_x = int(res * 0.85)
                sc.render.resolution_y = res
            else:
                sc.render.resolution_x = res
                sc.render.resolution_y = res
            out_png = os.path.join(r_abs, f"{cname.replace('Cam_', '')}.png")
            sc.render.filepath = out_png
            bpy.ops.render.render(write_still=True)
            rendered.append(out_png)

    res_dict = {
        "ok": True,
        "gpu": gpu_used,
        "objects": len(all_asset_objs),
        "materials": len(bpy.data.materials),
        "total_tris": total_tris,
        "bbox_min": [round(lo.x, 3), round(lo.y, 3), round(lo.z, 3)],
        "bbox_max": [round(hi.x, 3), round(hi.y, 3), round(hi.z, 3)],
        "dimensions_m": [round(dims.x, 3), round(dims.y, 3), round(dims.z, 3)],
        "per_object_tris": per_obj,
        "saved": os.path.abspath(save_path) if save_path else "",
        "rendered": rendered,
    }
    print("@@JSON@@" + json.dumps(res_dict, ensure_ascii=False))
    return res_dict


if __name__ == "__main__":
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    ap = argparse.ArgumentParser()
    ap.add_argument("--save", default="")
    ap.add_argument("--render-dir", default="")
    ap.add_argument("--samples", type=int, default=48)
    ap.add_argument("--res", type=int, default=800)
    ap.add_argument("--skip-renders", action="store_true")
    ap.add_argument("--views", nargs="*", default=None)
    args = ap.parse_args(argv)
    run(
        save_path=args.save,
        render_dir=args.render_dir,
        samples=args.samples,
        res=args.res,
        skip_renders=args.skip_renders,
        views=args.views,
    )

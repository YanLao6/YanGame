---
name: blender-local-45-pitfalls
description: >-
  Local workstation Blender 4.5.0 pitfalls & overrides when using the blender-*
  (5.2-targeted) skills: BLENDER_EXE path, 4.5 vs 5.x API differences
  (BLENDER_EEVEE_NEXT, use_nodes, missing image_settings.media_type in
  review_shots.py), and --factory-startup Cycles OPTIX GPU activation.
---

# Local Workstation Pitfalls (Blender 4.5.0)

The `blender-*` skills target Blender 5.2+, while this workstation runs **Blender 4.5.0** with an **NVIDIA GeForce RTX 4070 Ti SUPER**. Keep these concrete overrides in mind before running any headless script:

1. **Blender executable path (`BLENDER_EXE`)**:
   - Not on `PATH` and not under `C:\Program Files\Blender Foundation\`.
   - Installed at `D:\donw\blender-4.5.0-windows-x64\blender.exe`.
   - Always set `$env:BLENDER_EXE = "D:\donw\blender-4.5.0-windows-x64\blender.exe"` before invoking `blender-core/scripts/run_in_blender.py`.

2. **4.5.0 vs 5.x API differences**:
   - **EEVEE engine ID**: `BLENDER_EEVEE_NEXT` (not `BLENDER_EEVEE`).
   - **Node tree activation**: `mat.use_nodes = True` and `world.use_nodes = True` are still required on newly created materials/worlds (guard with `if hasattr(x, "use_nodes"): x.use_nodes = True`).
   - **`image_settings.media_type` missing**: `r.image_settings.media_type = "IMAGE"` is Blender 5.0+ only, so `blender-asset-qa/scripts/review_shots.py` raises `AttributeError` on 4.5.0 unless bypassed/guarded with a custom Workbench render helper.

3. **Headless Cycles GPU with `--factory-startup`**:
   - `run_in_blender.py` passes `--factory-startup` by default, which resets Cycles compute backend to `NONE` (CPU) on every launch — even if the `.blend` file was saved with `scene.cycles.device = "GPU"`.
   - Every headless render script MUST re-enable GPU explicitly:
     ```python
     cp = bpy.context.preferences.addons["cycles"].preferences
     cp.compute_device_type = "OPTIX"
     cp.get_devices()
     for d in cp.devices:
         d.use = (d.type == "OPTIX")
     bpy.context.scene.cycles.device = "GPU"
     ```
   - **AO node performance**: keep `ShaderNodeAmbientOcclusion.samples <= 4` (using `16` multiplies ray count across bounces and slows Cycles renders 4–10× even on RTX 4070 Ti SUPER).

4. **Procedural bmesh modeling + `qa_check.py` gotchas**:
   - Right-handed coordinate remapping (`(x, y, z) -> (x, z, y)`) has determinant `-1` and turns closed sculpted shells inside-out (`inside_out_islands`); always negate one axis (`(-x, z, y)`) or run a per-island signed-volume normal fixer before finalizing.
   - Cylindrical tube start/end triangle caps MUST receive 3 distinct UV coordinates (not a shared `(u0, t0)`), otherwise `qa_check.py` flags `uv_zero_area_faces`.
   - Stagger overlapping architectural boxes/beams/steps by `>= 5–10 mm` (`eps=0.002`) so coplanar internal faces never trigger `z-fighting` errors.

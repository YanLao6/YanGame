"""Cinema-grade photorealistic multi-layer Cycles PBR materials for Malevolent Shrine.

Upgrades over V4:
  - Bone: multi-scale porous cortical pitting, directional marrow striations,
    noise-masked localized hairline fractures, Pointiness bleached edge wear,
    world-Z ground mud/ash staining, up-facing dust roughness, warm bone SSS,
    and deep ray-traced AO + sculpted CavityAO.
  - Teeth & Fangs: dark burgundy-sepia gum/socket staining, translucent ivory
    enamel SSS, subtle vertical enamel crazing, wet glossy clearcoat.
  - Ringed Horns: UV-stretched fibrous keratin ridges, flaky ringed charcoal base
    with root grime -> worn polished glossy amber-ivory tips with subtle SSS.
  - Crimson Roof Tiles: per-tile kiln color/roughness variation, fine glaze
    crazing, chipped convex terracotta edge wear vs glossy ceramic glaze coat,
    rain-streaked dark soot/moss in pan valleys.
  - Shrine Cedar Wood & Branches: stretched Wave+Noise annual grain rings,
    splintered micro-bump, silvered weathered edge wear, and ShaderNodeBevel
    micro-chamfer highlights on every timber block and gable slat!
  - Temple Granite Steps: high-freq mineral speckle, worn polished tread nosings,
    ground-contact dampness/grime gradient, organic cracks + ShaderNodeBevel.
  - Tongue & Throat: Voronoi taste-bud papillae micro-bump, deep mucosal SSS,
    wet saliva clearcoat (0.92), smoothly fading via CavityAO into zero-specular
    velvety pitch-black abyss deep inside the throat.
"""
import bpy
import config as C


def _setup_mat(name: str):
    mat = bpy.data.materials.get(name)
    if mat is None:
        mat = bpy.data.materials.new(name)
    if hasattr(mat, "use_nodes"):
        mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    out.location = (820, 0)
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.location = (460, 0)
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    return mat, nt, bsdf


def _mix_vec(nt, fac: float, vec_a, vec_b, loc=(0, 0)):
    m = nt.nodes.new("ShaderNodeMix")
    m.data_type = "VECTOR"
    m.location = loc
    m.inputs["Factor"].default_value = float(fac)
    nt.links.new(vec_a, m.inputs["A"])
    nt.links.new(vec_b, m.inputs["B"])
    return m.outputs["Result"]


def _mix_rgba(nt, fac_sock, col_a, col_b, blend_type="MIX", loc=(0, 0)):
    m = nt.nodes.new("ShaderNodeMix")
    m.data_type = "RGBA"
    m.blend_type = blend_type
    m.location = loc
    if isinstance(fac_sock, (int, float)):
        m.inputs["Factor"].default_value = float(fac_sock)
    else:
        nt.links.new(fac_sock, m.inputs["Factor"])
    if isinstance(col_a, tuple):
        m.inputs["A"].default_value = col_a
    else:
        nt.links.new(col_a, m.inputs["A"])
    if isinstance(col_b, tuple):
        m.inputs["B"].default_value = col_b
    else:
        nt.links.new(col_b, m.inputs["B"])
    return m.outputs["Result"]


def _add_cavity_ao(nt, base_socket, dark_rgba, ao_dist=0.50, use_vcol_cav=False, grime_mod_sock=None):
    """Combine Cycles ray-traced Ambient Occlusion + sculpted CavityAO + organic grime noise."""
    ao = nt.nodes.new("ShaderNodeAmbientOcclusion")
    ao.samples = 4
    ao.inputs["Distance"].default_value = ao_dist
    ao.location = (-460, 360)

    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.location = (-240, 360)
    ramp.color_ramp.elements[0].position = 0.22
    ramp.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
    ramp.color_ramp.elements[1].position = 0.90
    ramp.color_ramp.elements[1].color = (1.0, 1.0, 1.0, 1.0)
    nt.links.new(ao.outputs["AO"], ramp.inputs["Fac"])

    fac_out = ramp.outputs["Color"]

    if grime_mod_sock is not None:
        # Modulate AO slightly with blotchy noise so crevice dirt looks organic, never uniform!
        g_map = nt.nodes.new("ShaderNodeMapRange")
        g_map.location = (-240, 560)
        g_map.inputs["To Min"].default_value = 0.72
        g_map.inputs["To Max"].default_value = 1.15
        nt.links.new(grime_mod_sock, g_map.inputs["Value"])
        fac_out = _mix_rgba(nt, 1.0, fac_out, g_map.outputs["Result"], blend_type="MULTIPLY", loc=(-40, 440))

    if use_vcol_cav:
        vc = nt.nodes.new("ShaderNodeVertexColor")
        vc.layer_name = "CavityAO"
        vc.location = (-460, 560)
        fac_out = _mix_rgba(nt, 1.0, fac_out, vc.outputs["Color"], blend_type="MULTIPLY", loc=(80, 400))

    return _mix_rgba(nt, fac_out, dark_rgba, base_socket, loc=(220, 220))


def _add_pointiness_edge_mask(nt, lo=0.515, hi=0.59, loc=(-420, 620)):
    """Extract convex raised edges (cheekbones, brow ridges, tile ridges, timber corners)."""
    geom = nt.nodes.new("ShaderNodeNewGeometry")
    geom.location = (loc[0] - 200, loc[1])
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.location = loc
    ramp.color_ramp.elements[0].position = lo
    ramp.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
    ramp.color_ramp.elements[1].position = hi
    ramp.color_ramp.elements[1].color = (1.0, 1.0, 1.0, 1.0)
    nt.links.new(geom.outputs["Pointiness"], ramp.inputs["Fac"])
    return geom, ramp.outputs["Color"]


def _add_up_dust_mask(nt, geom, noise_sock, thresh_lo=0.58, thresh_hi=0.88, strength=0.45):
    """Mask for upward-facing surfaces catching fine dry ash/dust."""
    sep = nt.nodes.new("ShaderNodeSeparateXYZ")
    sep.location = (-460, -560)
    nt.links.new(geom.outputs["Normal"], sep.inputs["Vector"])

    rmp = nt.nodes.new("ShaderNodeMapRange")
    rmp.location = (-260, -560)
    rmp.inputs["From Min"].default_value = thresh_lo
    rmp.inputs["From Max"].default_value = thresh_hi
    rmp.inputs["To Min"].default_value = 0.0
    rmp.inputs["To Max"].default_value = strength
    nt.links.new(sep.outputs["Z"], rmp.inputs["Value"])

    mul = nt.nodes.new("ShaderNodeMath")
    mul.operation = "MULTIPLY"
    mul.location = (-60, -560)
    nt.links.new(rmp.outputs["Result"], mul.inputs[0])
    nt.links.new(noise_sock, mul.inputs[1])
    return mul.outputs["Value"]


def _chain_bump_with_optional_bevel(nt, height_sock, strength=0.25, distance=0.018, bevel_radius=0.0):
    """Build bump normal node optionally layered over ShaderNodeBevel for hard-surface edge realism."""
    bump = nt.nodes.new("ShaderNodeBump")
    bump.location = (220, -240)
    bump.inputs["Strength"].default_value = strength
    bump.inputs["Distance"].default_value = distance
    nt.links.new(height_sock, bump.inputs["Height"])

    if bevel_radius > 0.0:
        bev = nt.nodes.new("ShaderNodeBevel")
        bev.samples = 4
        bev.inputs["Radius"].default_value = bevel_radius
        bev.location = (20, -340)
        nt.links.new(bev.outputs["Normal"], bump.inputs["Normal"])

    return bump.outputs["Normal"]


# ---------------------------------------------------------------------------
# 1. PHOTOREALISTIC AGED BONE (Porous cortex, striations, masked cracks,
#    ground-grime Z gradient, bleached edge highlights, warm bone SSS!)
# ---------------------------------------------------------------------------
def _build_bone_material(
    name: str,
    light_col,
    mid_col,
    edge_col,
    cavity_col,
    rough_lo=0.40,
    rough_hi=0.84,
    noise_scale=4.5,
    bump_strength=0.34,
    ao_dist=0.52,
    subsurf=0.14,
    coat=0.08,
    use_vcol_cav=True,
    crack_strength=0.24,
    ground_grime_z=1.35,
    fiber_stretch_z=1.0,
):
    mat, nt, bsdf = _setup_mat(name)
    mat.diffuse_color = (*light_col[:3], 1.0)

    tc = nt.nodes.new("ShaderNodeTexCoord")
    tc.location = (-1180, 0)

    # Macro mottled calcium weathering
    n_macro = nt.nodes.new("ShaderNodeTexNoise")
    n_macro.location = (-900, 180)
    n_macro.inputs["Scale"].default_value = noise_scale
    n_macro.inputs["Detail"].default_value = 9.0
    n_macro.inputs["Roughness"].default_value = 0.66
    nt.links.new(tc.outputs["Object"], n_macro.inputs["Vector"])

    # Stretched directional cortical bone striations
    mp_fib = nt.nodes.new("ShaderNodeMapping")
    mp_fib.location = (-980, -40)
    mp_fib.inputs["Scale"].default_value = (4.5, 4.5, 4.5 / max(fiber_stretch_z, 0.25))
    nt.links.new(tc.outputs["Object"], mp_fib.inputs["Vector"])

    n_fiber = nt.nodes.new("ShaderNodeTexNoise")
    n_fiber.location = (-780, -40)
    n_fiber.inputs["Scale"].default_value = noise_scale * 2.2
    n_fiber.inputs["Detail"].default_value = 10.0
    n_fiber.inputs["Roughness"].default_value = 0.72
    n_fiber.inputs["Distortion"].default_value = 0.65
    nt.links.new(mp_fib.outputs["Vector"], n_fiber.inputs["Vector"])

    # High-frequency cortical bone micro-pores (trabecular pitting!)
    n_pores = nt.nodes.new("ShaderNodeTexNoise")
    n_pores.location = (-780, -240)
    n_pores.inputs["Scale"].default_value = 68.0
    n_pores.inputs["Detail"].default_value = 8.0
    n_pores.inputs["Roughness"].default_value = 0.78
    nt.links.new(tc.outputs["Object"], n_pores.inputs["Vector"])

    # Noise-masked localized desiccation hairline fractures (appear ONLY in weathered patches!)
    n_warp = nt.nodes.new("ShaderNodeTexNoise")
    n_warp.location = (-980, -420)
    n_warp.inputs["Scale"].default_value = noise_scale * 0.9
    n_warp.inputs["Detail"].default_value = 6.0
    nt.links.new(tc.outputs["Object"], n_warp.inputs["Vector"])

    vec_warp = _mix_vec(nt, 0.28, tc.outputs["Object"], n_warp.outputs["Color"], loc=(-800, -420))
    vor = nt.nodes.new("ShaderNodeTexVoronoi")
    vor.feature = "DISTANCE_TO_EDGE"
    vor.location = (-620, -420)
    vor.inputs["Scale"].default_value = noise_scale * 1.15
    nt.links.new(vec_warp, vor.inputs["Vector"])

    crack_raw = nt.nodes.new("ShaderNodeValToRGB")
    crack_raw.location = (-440, -420)
    crack_raw.color_ramp.elements[0].position = 0.0
    crack_raw.color_ramp.elements[0].color = (1.0, 1.0, 1.0, 1.0)
    crack_raw.color_ramp.elements[1].position = 0.018
    crack_raw.color_ramp.elements[1].color = (0.0, 0.0, 0.0, 1.0)
    nt.links.new(vor.outputs["Distance"], crack_raw.inputs["Fac"])

    # Mask cracks by macro patch noise so cracks cluster realistically instead of tiling uniformly
    crack_mask = nt.nodes.new("ShaderNodeMath")
    crack_mask.operation = "MULTIPLY"
    crack_mask.location = (-220, -420)
    nt.links.new(crack_raw.outputs["Color"], crack_mask.inputs[0])
    nt.links.new(n_macro.outputs["Fac"], crack_mask.inputs[1])

    crack_amt = nt.nodes.new("ShaderNodeMath")
    crack_amt.operation = "MULTIPLY"
    crack_amt.location = (-60, -420)
    nt.links.new(crack_mask.outputs["Value"], crack_amt.inputs[0])
    crack_amt.inputs[1].default_value = crack_strength

    # Base bone color ramp (aged ochre-ivory <-> warm weathered sepia)
    col_ramp = nt.nodes.new("ShaderNodeValToRGB")
    col_ramp.location = (-600, 180)
    col_ramp.color_ramp.elements[0].position = 0.24
    col_ramp.color_ramp.elements[0].color = mid_col
    col_ramp.color_ramp.elements[1].position = 0.78
    col_ramp.color_ramp.elements[1].color = light_col
    nt.links.new(n_macro.outputs["Fac"], col_ramp.inputs["Fac"])

    # Blend strong fibrous marrow streaks into base bone color (authentic organic bone!)
    c_fib = _mix_rgba(nt, 0.42, col_ramp.outputs["Color"], mid_col, blend_type="MULTIPLY", loc=(-380, 160))

    # Crisp localized sun-bleached bone highlights ONLY on sharp raised ridges (lo=0.555..0.64!)
    geom, edge_mask = _add_pointiness_edge_mask(nt, lo=0.555, hi=0.64)
    edge_patch = nt.nodes.new("ShaderNodeMath")
    edge_patch.operation = "MULTIPLY"
    edge_patch.location = (-280, 620)
    nt.links.new(edge_mask, edge_patch.inputs[0])
    nt.links.new(n_macro.outputs["Fac"], edge_patch.inputs[1])
    c_edge = _mix_rgba(nt, edge_patch.outputs["Value"], c_fib, edge_col, loc=(-180, 180))

    # Local hairline crack darkening
    c_crack = _mix_rgba(nt, crack_amt.outputs["Value"], c_edge, cavity_col, loc=(0, 160))

    # World-Z ground mud/blood-ash staining near ground plane Z = 0..ground_grime_z!
    c_gz = c_crack
    if ground_grime_z > 0.0:
        sep_p = nt.nodes.new("ShaderNodeSeparateXYZ")
        sep_p.location = (-440, 800)
        nt.links.new(geom.outputs["Position"], sep_p.inputs["Vector"])

        z_map = nt.nodes.new("ShaderNodeMapRange")
        z_map.location = (-240, 800)
        z_map.inputs["From Min"].default_value = 0.0
        z_map.inputs["From Max"].default_value = ground_grime_z
        z_map.inputs["To Min"].default_value = 0.42
        z_map.inputs["To Max"].default_value = 0.0
        nt.links.new(sep_p.outputs["Z"], z_map.inputs["Value"])

        z_mul = nt.nodes.new("ShaderNodeMath")
        z_mul.operation = "MULTIPLY"
        z_mul.location = (-40, 800)
        nt.links.new(z_map.outputs["Result"], z_mul.inputs[0])
        nt.links.new(n_macro.outputs["Fac"], z_mul.inputs[1])
        c_gz = _mix_rgba(nt, z_mul.outputs["Value"], c_crack, (0.048, 0.032, 0.022, 1.0), loc=(100, 180))

    # Up-facing subtle dry ash/dust layer
    dust_mask = _add_up_dust_mask(nt, geom, n_macro.outputs["Fac"], thresh_lo=0.62, thresh_hi=0.92, strength=0.22)
    c_dust = _mix_rgba(nt, dust_mask, c_gz, (0.36, 0.33, 0.28, 1.0), loc=(160, 180))

    # Ray-traced AO + sculpted CavityAO
    final_col = _add_cavity_ao(nt, c_dust, cavity_col, ao_dist=ao_dist, use_vcol_cav=use_vcol_cav, grime_mod_sock=n_macro.outputs["Fac"])
    nt.links.new(final_col, bsdf.inputs["Base Color"])

    # Multi-scale roughness: worn smooth raised edges (~0.40) vs rough porous hollows (~0.84) + dust
    r_base = nt.nodes.new("ShaderNodeMapRange")
    r_base.location = (-160, -80)
    r_base.inputs["From Min"].default_value = 0.22
    r_base.inputs["From Max"].default_value = 0.78
    r_base.inputs["To Min"].default_value = rough_lo
    r_base.inputs["To Max"].default_value = rough_hi
    nt.links.new(n_fiber.outputs["Fac"], r_base.inputs["Value"])

    # Smoother polished bone on raised worn edges
    r_edge = nt.nodes.new("ShaderNodeMix")
    r_edge.data_type = "FLOAT"
    r_edge.location = (60, -80)
    nt.links.new(edge_mask, r_edge.inputs["Factor"])
    nt.links.new(r_base.outputs["Result"], r_edge.inputs["A"])
    r_edge.inputs["B"].default_value = max(0.28, rough_lo - 0.10)

    # Rougher dusty tops
    r_final = nt.nodes.new("ShaderNodeMix")
    r_final.data_type = "FLOAT"
    r_final.location = (240, -80)
    nt.links.new(dust_mask, r_final.inputs["Factor"])
    nt.links.new(r_edge.outputs["Result"], r_final.inputs["A"])
    r_final.inputs["B"].default_value = 0.90
    nt.links.new(r_final.outputs["Result"], bsdf.inputs["Roughness"])

    # Multi-scale Bump: fibrous grain + micro-pores - sharp localized hairline cracks!
    b_mix1 = nt.nodes.new("ShaderNodeMath")
    b_mix1.operation = "MULTIPLY_ADD"
    b_mix1.location = (-240, -240)
    nt.links.new(n_pores.outputs["Fac"], b_mix1.inputs[0])
    b_mix1.inputs[1].default_value = 0.45
    nt.links.new(n_fiber.outputs["Fac"], b_mix1.inputs[2])

    b_sub = nt.nodes.new("ShaderNodeMath")
    b_sub.operation = "SUBTRACT"
    b_sub.location = (-40, -240)
    nt.links.new(b_mix1.outputs["Value"], b_sub.inputs[0])
    nt.links.new(crack_amt.outputs["Value"], b_sub.inputs[1])

    norm_out = _chain_bump_with_optional_bevel(nt, b_sub.outputs["Value"], strength=bump_strength, distance=0.018, bevel_radius=0.0)
    nt.links.new(norm_out, bsdf.inputs["Normal"])

    bsdf.inputs["Metallic"].default_value = 0.0
    if "Subsurface Weight" in bsdf.inputs and subsurf > 0.0:
        bsdf.inputs["Subsurface Weight"].default_value = subsurf
        bsdf.inputs["Subsurface Scale"].default_value = 0.018
        if "Subsurface Radius" in bsdf.inputs:
            bsdf.inputs["Subsurface Radius"].default_value = (1.0, 0.55, 0.26)
    if "Coat Weight" in bsdf.inputs and coat > 0.0:
        bsdf.inputs["Coat Weight"].default_value = coat
        bsdf.inputs["Coat Roughness"].default_value = 0.24
    return mat


# ---------------------------------------------------------------------------
# 2. WET ENAMEL TEETH & RAZOR FANGS (Gum-line calculus/blood stain + wet coat + SSS!)
# ---------------------------------------------------------------------------
def _build_teeth_material():
    mat, nt, bsdf = _setup_mat(C.MAT_TEETH)
    mat.diffuse_color = (0.64, 0.58, 0.46, 1.0)

    tc = nt.nodes.new("ShaderNodeTexCoord")
    tc.location = (-960, 0)

    # Vertical enamel fluting & micro-crazing
    mp = nt.nodes.new("ShaderNodeMapping")
    mp.location = (-780, -100)
    mp.inputs["Scale"].default_value = (8.0, 8.0, 1.4)
    nt.links.new(tc.outputs["Object"], mp.inputs["Vector"])

    n_enamel = nt.nodes.new("ShaderNodeTexNoise")
    n_enamel.location = (-580, -100)
    n_enamel.inputs["Scale"].default_value = 4.5
    n_enamel.inputs["Detail"].default_value = 8.0
    n_enamel.inputs["Roughness"].default_value = 0.6
    nt.links.new(mp.outputs["Vector"], n_enamel.inputs["Vector"])

    n_stain = nt.nodes.new("ShaderNodeTexNoise")
    n_stain.location = (-580, 140)
    n_stain.inputs["Scale"].default_value = 6.5
    n_stain.inputs["Detail"].default_value = 7.0
    nt.links.new(tc.outputs["Object"], n_stain.inputs["Vector"])

    # Warm ivory enamel <-> slightly aged yellow-ochre dentin
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.location = (-340, 140)
    ramp.color_ramp.elements[0].position = 0.22
    ramp.color_ramp.elements[0].color = (0.38, 0.31, 0.21, 1.0)
    ramp.color_ramp.elements[1].position = 0.78
    ramp.color_ramp.elements[1].color = (0.68, 0.62, 0.50, 1.0)
    nt.links.new(n_stain.outputs["Fac"], ramp.inputs["Fac"])

    # Dark gum-line & dried-blood socket staining via AO!
    final_col = _add_cavity_ao(nt, ramp.outputs["Color"], (0.065, 0.024, 0.018, 1.0), ao_dist=0.38, grime_mod_sock=n_stain.outputs["Fac"])
    nt.links.new(final_col, bsdf.inputs["Base Color"])

    # Wet glossy tooth enamel (0.14..0.30)
    r_map = nt.nodes.new("ShaderNodeMapRange")
    r_map.location = (-80, -60)
    r_map.inputs["From Min"].default_value = 0.2
    r_map.inputs["From Max"].default_value = 0.8
    r_map.inputs["To Min"].default_value = 0.14
    r_map.inputs["To Max"].default_value = 0.32
    nt.links.new(n_enamel.outputs["Fac"], r_map.inputs["Value"])
    nt.links.new(r_map.outputs["Result"], bsdf.inputs["Roughness"])

    norm_out = _chain_bump_with_optional_bevel(nt, n_enamel.outputs["Fac"], strength=0.12, distance=0.008)
    nt.links.new(norm_out, bsdf.inputs["Normal"])

    bsdf.inputs["Metallic"].default_value = 0.0
    bsdf.inputs["IOR"].default_value = 1.60  # Real tooth enamel IOR!
    if "Subsurface Weight" in bsdf.inputs:
        bsdf.inputs["Subsurface Weight"].default_value = 0.22
        bsdf.inputs["Subsurface Scale"].default_value = 0.022
        if "Subsurface Radius" in bsdf.inputs:
            bsdf.inputs["Subsurface Radius"].default_value = (1.0, 0.62, 0.32)
    if "Coat Weight" in bsdf.inputs:
        bsdf.inputs["Coat Weight"].default_value = 0.78
        bsdf.inputs["Coat Roughness"].default_value = 0.08
    return mat


# ---------------------------------------------------------------------------
# 3. PHOTOREALISTIC KERATIN RINGED HORNS (Flaky dark ringed base -> fibrous
#    keratin grain -> glossy worn translucent amber-ivory tips!)
# ---------------------------------------------------------------------------
def _build_horn_material():
    mat, nt, bsdf = _setup_mat(C.MAT_HORN)
    mat.diffuse_color = (0.42, 0.36, 0.28, 1.0)

    vcol = nt.nodes.new("ShaderNodeVertexColor")
    vcol.layer_name = "HornGrad"
    vcol.location = (-1040, 260)

    tc = nt.nodes.new("ShaderNodeTexCoord")
    tc.location = (-1080, -80)

    # UV-stretched longitudinal keratin fibers running cleanly from base to tip!
    mp_uv = nt.nodes.new("ShaderNodeMapping")
    mp_uv.location = (-880, -80)
    mp_uv.inputs["Scale"].default_value = (26.0, 2.8, 1.0)
    nt.links.new(tc.outputs["UV"], mp_uv.inputs["Vector"])

    n_fib = nt.nodes.new("ShaderNodeTexNoise")
    n_fib.location = (-660, -80)
    n_fib.inputs["Scale"].default_value = 2.6
    n_fib.inputs["Detail"].default_value = 10.0
    n_fib.inputs["Roughness"].default_value = 0.74
    n_fib.inputs["Distortion"].default_value = 0.45
    nt.links.new(mp_uv.outputs["Vector"], n_fib.inputs["Vector"])

    # Horizontal flaky keratin growth-ring micro-texture along V!
    wave_r = nt.nodes.new("ShaderNodeTexWave")
    wave_r.wave_type = "BANDS"
    wave_r.bands_direction = "Y"
    wave_r.wave_profile = "SAW"
    wave_r.location = (-660, -320)
    wave_r.inputs["Scale"].default_value = 18.0
    wave_r.inputs["Distortion"].default_value = 3.2
    wave_r.inputs["Detail"].default_value = 6.0
    nt.links.new(tc.outputs["UV"], wave_r.inputs["Vector"])

    # Fade horizontal flaky rings away toward smooth polished tip!
    inv_t = nt.nodes.new("ShaderNodeMapRange")
    inv_t.location = (-660, 120)
    inv_t.inputs["From Min"].default_value = 0.0
    inv_t.inputs["From Max"].default_value = 0.72
    inv_t.inputs["To Min"].default_value = 1.0
    inv_t.inputs["To Max"].default_value = 0.0
    nt.links.new(vcol.outputs["Color"], inv_t.inputs["Value"])

    ring_masked = nt.nodes.new("ShaderNodeMath")
    ring_masked.operation = "MULTIPLY"
    ring_masked.location = (-400, -260)
    nt.links.new(wave_r.outputs["Fac"], ring_masked.inputs[0])
    nt.links.new(inv_t.outputs["Result"], ring_masked.inputs[1])

    # Perturb color gradient with keratin fibers + rings
    m_grad = nt.nodes.new("ShaderNodeMath")
    m_grad.operation = "MULTIPLY_ADD"
    m_grad.location = (-440, 240)
    nt.links.new(n_fib.outputs["Fac"], m_grad.inputs[0])
    m_grad.inputs[1].default_value = 0.14
    nt.links.new(vcol.outputs["Color"], m_grad.inputs[2])

    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.location = (-220, 240)
    e0 = ramp.color_ramp.elements[0]
    e0.position = 0.05
    e0.color = (0.036, 0.030, 0.025, 1.0)    # Deep charred charcoal-umber base
    e1 = ramp.color_ramp.elements[1]
    e1.position = 0.72
    e1.color = (0.54, 0.45, 0.31, 1.0)       # Warm translucent aged ivory tip!
    em1 = ramp.color_ramp.elements.new(0.28)
    em1.color = (0.15, 0.125, 0.098, 1.0)    # Smoky dark keratin transition
    em2 = ramp.color_ramp.elements.new(0.50)
    em2.color = (0.34, 0.28, 0.20, 1.0)      # Weathered horn mid-ochre
    nt.links.new(m_grad.outputs["Value"], ramp.inputs["Fac"])

    # Darken recessed growth-ring grooves slightly
    c_ring = _mix_rgba(nt, ring_masked.outputs["Value"], ramp.outputs["Color"], (0.04, 0.032, 0.025, 1.0), blend_type="MULTIPLY", loc=(20, 220))
    final_col = _add_cavity_ao(nt, c_ring, (0.016, 0.013, 0.010, 1.0), ao_dist=0.50, grime_mod_sock=n_fib.outputs["Fac"])
    nt.links.new(final_col, bsdf.inputs["Base Color"])

    # Roughness: very rough flaky matte base (0.82) -> glossy rubbed polished tip (0.24)!
    r_map = nt.nodes.new("ShaderNodeMapRange")
    r_map.location = (-40, -20)
    r_map.inputs["From Min"].default_value = 0.05
    r_map.inputs["From Max"].default_value = 0.85
    r_map.inputs["To Min"].default_value = 0.82
    r_map.inputs["To Max"].default_value = 0.24
    nt.links.new(vcol.outputs["Color"], r_map.inputs["Value"])
    nt.links.new(r_map.outputs["Result"], bsdf.inputs["Roughness"])

    # Glossy clearcoat ONLY on upper polished ivory half of horn!
    coat_map = nt.nodes.new("ShaderNodeMapRange")
    coat_map.location = (160, -60)
    coat_map.inputs["From Min"].default_value = 0.35
    coat_map.inputs["From Max"].default_value = 0.90
    coat_map.inputs["To Min"].default_value = 0.0
    coat_map.inputs["To Max"].default_value = 0.48
    nt.links.new(vcol.outputs["Color"], coat_map.inputs["Value"])
    if "Coat Weight" in bsdf.inputs:
        nt.links.new(coat_map.outputs["Result"], bsdf.inputs["Coat Weight"])
        bsdf.inputs["Coat Roughness"].default_value = 0.16

    # Combine fibrous longitudinal cracks + flaky horizontal growth annuli into rich Bump!
    b_comb = nt.nodes.new("ShaderNodeMath")
    b_comb.operation = "MULTIPLY_ADD"
    b_comb.location = (-80, -240)
    nt.links.new(ring_masked.outputs["Value"], b_comb.inputs[0])
    b_comb.inputs[1].default_value = 0.65
    nt.links.new(n_fib.outputs["Fac"], b_comb.inputs[2])

    norm_out = _chain_bump_with_optional_bevel(nt, b_comb.outputs["Value"], strength=0.45, distance=0.025)
    nt.links.new(norm_out, bsdf.inputs["Normal"])

    bsdf.inputs["Metallic"].default_value = 0.0
    if "Subsurface Weight" in bsdf.inputs:
        bsdf.inputs["Subsurface Weight"].default_value = 0.11
        bsdf.inputs["Subsurface Scale"].default_value = 0.02
        if "Subsurface Radius" in bsdf.inputs:
            bsdf.inputs["Subsurface Radius"].default_value = (1.0, 0.56, 0.22)
    return mat


# ---------------------------------------------------------------------------
# 4. CENTURIES-OLD CRIMSON GLAZED JAPANESE ROOF TILES
#    (Per-tile kiln firing shift + ceramic glaze coat + chipped terracotta edge
#    wear + rain-streak soot & crevice moss in concave valleys!)
# ---------------------------------------------------------------------------
def _build_roof_tile_material(name: str, bright_red, mid_red, dark_red, rough_lo=0.22, rough_hi=0.52, coat_w=0.58):
    mat, nt, bsdf = _setup_mat(name)
    mat.diffuse_color = (*mid_red[:3], 1.0)

    tc = nt.nodes.new("ShaderNodeTexCoord")
    tc.location = (-1160, 0)

    # Per-tile kiln firing variation (quantized Voronoi cells at tile pitch ~0.24m!)
    vor_tile = nt.nodes.new("ShaderNodeTexVoronoi")
    vor_tile.feature = "F1"
    vor_tile.inputs["Randomness"].default_value = 0.08  # Regular tile grid with subtle hand-laid shift!
    vor_tile.inputs["Scale"].default_value = 4.4
    vor_tile.location = (-880, 260)
    nt.links.new(tc.outputs["Object"], vor_tile.inputs["Vector"])

    # Macro rain-streak & soot weathering patches
    mp_rain = nt.nodes.new("ShaderNodeMapping")
    mp_rain.location = (-960, 40)
    mp_rain.inputs["Scale"].default_value = (2.2, 2.2, 0.55)  # Rain streaks running down slope!
    nt.links.new(tc.outputs["Object"], mp_rain.inputs["Vector"])

    n_rain = nt.nodes.new("ShaderNodeTexNoise")
    n_rain.location = (-740, 40)
    n_rain.inputs["Scale"].default_value = 2.6
    n_rain.inputs["Detail"].default_value = 8.0
    n_rain.inputs["Roughness"].default_value = 0.66
    nt.links.new(mp_rain.outputs["Vector"], n_rain.inputs["Vector"])

    # Fine hand-molded ceramic clay ripples & glaze micro-crazing
    n_clay = nt.nodes.new("ShaderNodeTexNoise")
    n_clay.location = (-740, -180)
    n_clay.inputs["Scale"].default_value = 28.0
    n_clay.inputs["Detail"].default_value = 9.0
    n_clay.inputs["Roughness"].default_value = 0.62
    nt.links.new(tc.outputs["Object"], n_clay.inputs["Vector"])

    # Fine ceramic glaze crackle (crazing)
    vor_craze = nt.nodes.new("ShaderNodeTexVoronoi")
    vor_craze.feature = "DISTANCE_TO_EDGE"
    vor_craze.inputs["Scale"].default_value = 42.0
    vor_craze.location = (-740, -380)
    nt.links.new(tc.outputs["Object"], vor_craze.inputs["Vector"])

    # Combine per-tile kiln hash + rain patina into rich crimson color ramp!
    m_col = nt.nodes.new("ShaderNodeMath")
    m_col.operation = "MULTIPLY_ADD"
    m_col.location = (-520, 200)
    nt.links.new(vor_tile.outputs["Color"], m_col.inputs[0])
    m_col.inputs[1].default_value = 0.38
    nt.links.new(n_rain.outputs["Fac"], m_col.inputs[2])

    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.location = (-320, 200)
    ramp.color_ramp.elements[0].position = 0.30
    ramp.color_ramp.elements[0].color = dark_red     # Burnt oxblood kiln-dark tile
    ramp.color_ramp.elements[1].position = 1.05
    ramp.color_ramp.elements[1].color = bright_red   # Rich vermilion crimson glaze
    em = ramp.color_ramp.elements.new(0.68)
    em.color = mid_red
    nt.links.new(m_col.outputs["Value"], ramp.inputs["Fac"])

    # Subtle chipped raw terracotta clay edge wear ONLY on sharpest tile lips/ridges!
    geom, edge_mask = _add_pointiness_edge_mask(nt, lo=0.56, hi=0.65)
    edge_noise = nt.nodes.new("ShaderNodeMath")
    edge_noise.operation = "MULTIPLY"
    edge_noise.location = (-160, 560)
    nt.links.new(edge_mask, edge_noise.inputs[0])
    nt.links.new(n_rain.outputs["Fac"], edge_noise.inputs[1])

    c_wear = _mix_rgba(nt, edge_noise.outputs["Value"], ramp.outputs["Color"], (0.18, 0.042, 0.024, 1.0), loc=(-40, 200))

    # Subtle ash dust on upward tile flats
    dust_mask = _add_up_dust_mask(nt, geom, n_rain.outputs["Fac"], thresh_lo=0.76, thresh_hi=0.96, strength=0.08)
    c_dust = _mix_rgba(nt, dust_mask, c_wear, (0.14, 0.085, 0.072, 1.0), loc=(80, 200))

    # Deep dark mossy-soot AO between every barrel tile & course step!
    final_col = _add_cavity_ao(nt, c_dust, (0.015, 0.004, 0.003, 1.0), ao_dist=0.34, grime_mod_sock=n_rain.outputs["Fac"])
    nt.links.new(final_col, bsdf.inputs["Base Color"])

    # Roughness: glossy ceramic glaze (0.22..0.48) broken up by matte chipped terracotta edges (0.78)!
    r_map = nt.nodes.new("ShaderNodeMapRange")
    r_map.location = (-120, -40)
    r_map.inputs["From Min"].default_value = 0.25
    r_map.inputs["From Max"].default_value = 0.85
    r_map.inputs["To Min"].default_value = rough_lo
    r_map.inputs["To Max"].default_value = rough_hi
    nt.links.new(n_rain.outputs["Fac"], r_map.inputs["Value"])

    r_chip = nt.nodes.new("ShaderNodeMix")
    r_chip.data_type = "FLOAT"
    r_chip.location = (120, -40)
    nt.links.new(edge_noise.outputs["Value"], r_chip.inputs["Factor"])
    nt.links.new(r_map.outputs["Result"], r_chip.inputs["A"])
    r_chip.inputs["B"].default_value = 0.78
    nt.links.new(r_chip.outputs["Result"], bsdf.inputs["Roughness"])

    # Ceramic glaze clearcoat (refined satin-gloss sheen so crimson stays deeply saturated, never washed pink!)
    if "Coat Weight" in bsdf.inputs:
        c_inv = nt.nodes.new("ShaderNodeMath")
        c_inv.operation = "SUBTRACT"
        c_inv.location = (120, -160)
        c_inv.inputs[0].default_value = coat_w
        nt.links.new(edge_noise.outputs["Value"], c_inv.inputs[1])
        c_inv.use_clamp = True
        nt.links.new(c_inv.outputs["Value"], bsdf.inputs["Coat Weight"])
        bsdf.inputs["Coat Roughness"].default_value = 0.24

    # Hand-molded clay ripples + subtle glaze crazing bump
    b_mix = nt.nodes.new("ShaderNodeMath")
    b_mix.operation = "MULTIPLY_ADD"
    b_mix.location = (-140, -240)
    nt.links.new(vor_craze.outputs["Distance"], b_mix.inputs[0])
    b_mix.inputs[1].default_value = 0.18
    nt.links.new(n_clay.outputs["Fac"], b_mix.inputs[2])

    norm_out = _chain_bump_with_optional_bevel(nt, b_mix.outputs["Value"], strength=0.22, distance=0.012)
    nt.links.new(norm_out, bsdf.inputs["Normal"])

    bsdf.inputs["Metallic"].default_value = 0.0
    return mat


# ---------------------------------------------------------------------------
# 5. ANCIENT WEATHERED JAPANESE SHRINE CEDAR WOOD (Wave+Noise annual rings,
#    deep fibrous grain bump, silvered edge wear, ShaderNodeBevel highlights!)
# ---------------------------------------------------------------------------
def _build_wood_material(name: str, light_wood, dark_wood, silver_edge, cavity_wood, grain_scale=3.2,
                         bump_str=0.46, bevel_r=0.014, is_bark=False):
    mat, nt, bsdf = _setup_mat(name)
    mat.diffuse_color = (*light_wood[:3], 1.0)

    tc = nt.nodes.new("ShaderNodeTexCoord")
    tc.location = (-1160, 0)

    mp = nt.nodes.new("ShaderNodeMapping")
    mp.location = (-960, 0)
    mp.inputs["Scale"].default_value = (1.0, 1.0, 7.5 if not is_bark else 2.2)
    nt.links.new(tc.outputs["Object"], mp.inputs["Vector"])

    # Authentic annual cedar growth rings (Wave Rings + organic distortion!)
    wave = nt.nodes.new("ShaderNodeTexWave")
    wave.wave_type = "RINGS" if not is_bark else "BANDS"
    wave.rings_direction = "X"
    wave.location = (-740, 140)
    wave.inputs["Scale"].default_value = grain_scale * (1.2 if not is_bark else 3.2)
    wave.inputs["Distortion"].default_value = 5.5 if not is_bark else 8.5
    wave.inputs["Detail"].default_value = 10.0
    wave.inputs["Detail Scale"].default_value = 2.4
    nt.links.new(mp.outputs["Vector"], wave.inputs["Vector"])

    # Fine splintered fibrous wood grain micro-texture
    n_splint = nt.nodes.new("ShaderNodeTexNoise")
    n_splint.location = (-740, -140)
    n_splint.inputs["Scale"].default_value = grain_scale * 9.0
    n_splint.inputs["Detail"].default_value = 10.0
    n_splint.inputs["Roughness"].default_value = 0.78
    nt.links.new(mp.outputs["Vector"], n_splint.inputs["Vector"])

    # Blend rings + fibers
    g_mix = nt.nodes.new("ShaderNodeMath")
    g_mix.operation = "MULTIPLY_ADD"
    g_mix.location = (-500, 60)
    nt.links.new(n_splint.outputs["Fac"], g_mix.inputs[0])
    g_mix.inputs[1].default_value = 0.35
    nt.links.new(wave.outputs["Fac"], g_mix.inputs[2])

    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.location = (-300, 140)
    ramp.color_ramp.elements[0].position = 0.25
    ramp.color_ramp.elements[0].color = dark_wood
    ramp.color_ramp.elements[1].position = 0.95
    ramp.color_ramp.elements[1].color = light_wood
    nt.links.new(g_mix.outputs["Value"], ramp.inputs["Fac"])

    # Localized weathered edge highlight ONLY on sharpest timber corners (lo=0.56..0.64!)
    geom, edge_mask = _add_pointiness_edge_mask(nt, lo=0.56, hi=0.64)
    edge_p = nt.nodes.new("ShaderNodeMath")
    edge_p.operation = "MULTIPLY"
    edge_p.location = (-180, 540)
    nt.links.new(edge_mask, edge_p.inputs[0])
    nt.links.new(n_splint.outputs["Fac"], edge_p.inputs[1])
    c_edge = _mix_rgba(nt, edge_p.outputs["Value"], ramp.outputs["Color"], silver_edge, loc=(-40, 140))

    # Deep pitch-dark mortise & bracket crevices (`AO`)
    final_col = _add_cavity_ao(nt, c_edge, cavity_wood, ao_dist=0.55, grime_mod_sock=n_splint.outputs["Fac"])
    nt.links.new(final_col, bsdf.inputs["Base Color"])

    # Matte fibrous rough timber (0.58..0.92), smoother slightly on worn edges
    r_map = nt.nodes.new("ShaderNodeMapRange")
    r_map.location = (-80, -80)
    r_map.inputs["From Min"].default_value = 0.2
    r_map.inputs["From Max"].default_value = 1.1
    r_map.inputs["To Min"].default_value = 0.88
    r_map.inputs["To Max"].default_value = 0.56
    nt.links.new(g_mix.outputs["Value"], r_map.inputs["Value"])
    nt.links.new(r_map.outputs["Result"], bsdf.inputs["Roughness"])

    # Deep splintered wood grain Bump layered cleanly onto ShaderNodeBevel!
    norm_out = _chain_bump_with_optional_bevel(nt, g_mix.outputs["Value"], strength=bump_str, distance=0.016, bevel_radius=bevel_r)
    nt.links.new(norm_out, bsdf.inputs["Normal"])

    bsdf.inputs["Metallic"].default_value = 0.0
    return mat


# ---------------------------------------------------------------------------
# 6. ANCIENT CHISELED VOLCANIC TEMPLE GRANITE STEPS
#    (Crystalline speckle + worn polished step edges + ground damp moss/grime + Bevel!)
# ---------------------------------------------------------------------------
def _build_stone_steps_material():
    mat, nt, bsdf = _setup_mat(C.MAT_STONE_STEPS)
    mat.diffuse_color = (0.30, 0.27, 0.23, 1.0)

    tc = nt.nodes.new("ShaderNodeTexCoord")
    tc.location = (-1160, 0)

    n_macro = nt.nodes.new("ShaderNodeTexNoise")
    n_macro.location = (-880, 180)
    n_macro.inputs["Scale"].default_value = 3.2
    n_macro.inputs["Detail"].default_value = 9.0
    n_macro.inputs["Roughness"].default_value = 0.70
    nt.links.new(tc.outputs["Object"], n_macro.inputs["Vector"])

    # Fine crystalline andesite/granite mineral speckle!
    n_speck = nt.nodes.new("ShaderNodeTexNoise")
    n_speck.location = (-880, -40)
    n_speck.inputs["Scale"].default_value = 85.0
    n_speck.inputs["Detail"].default_value = 8.0
    n_speck.inputs["Roughness"].default_value = 0.82
    nt.links.new(tc.outputs["Object"], n_speck.inputs["Vector"])

    # Chiseled weathered stone fractures (warped Voronoi)
    n_warp = nt.nodes.new("ShaderNodeTexNoise")
    n_warp.location = (-960, -280)
    n_warp.inputs["Scale"].default_value = 2.8
    nt.links.new(tc.outputs["Object"], n_warp.inputs["Vector"])
    vw = _mix_vec(nt, 0.30, tc.outputs["Object"], n_warp.outputs["Color"], loc=(-780, -280))

    vor = nt.nodes.new("ShaderNodeTexVoronoi")
    vor.feature = "DISTANCE_TO_EDGE"
    vor.inputs["Scale"].default_value = 2.4
    vor.location = (-600, -280)
    nt.links.new(vw, vor.inputs["Vector"])

    cr_rmp = nt.nodes.new("ShaderNodeValToRGB")
    cr_rmp.location = (-400, -280)
    cr_rmp.color_ramp.elements[0].position = 0.0
    cr_rmp.color_ramp.elements[0].color = (1.0, 1.0, 1.0, 1.0)
    cr_rmp.color_ramp.elements[1].position = 0.022
    cr_rmp.color_ramp.elements[1].color = (0.0, 0.0, 0.0, 1.0)
    nt.links.new(vor.outputs["Distance"], cr_rmp.inputs["Fac"])

    # Combine macro stone + crisp high-contrast granite speckles
    m_st = nt.nodes.new("ShaderNodeMath")
    m_st.operation = "MULTIPLY_ADD"
    m_st.location = (-580, 120)
    nt.links.new(n_speck.outputs["Fac"], m_st.inputs[0])
    m_st.inputs[1].default_value = 0.45
    nt.links.new(n_macro.outputs["Fac"], m_st.inputs[2])

    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.location = (-360, 160)
    ramp.color_ramp.elements[0].position = 0.35
    ramp.color_ramp.elements[0].color = (0.048, 0.043, 0.037, 1.0)
    ramp.color_ramp.elements[1].position = 1.05
    ramp.color_ramp.elements[1].color = (0.145, 0.130, 0.110, 1.0)
    nt.links.new(m_st.outputs["Value"], ramp.inputs["Fac"])

    # Subtle foot-worn granite nosing highlights ONLY on sharp step corners (lo=0.56..0.65!)
    geom, edge_mask = _add_pointiness_edge_mask(nt, lo=0.56, hi=0.65)
    c_edge = _mix_rgba(nt, edge_mask, ramp.outputs["Color"], (0.19, 0.17, 0.145, 1.0), loc=(-140, 160))

    # Subtle natural stone hairline fractures (masked by macro noise so not overly busy!)
    cr_masked = nt.nodes.new("ShaderNodeMath")
    cr_masked.operation = "MULTIPLY"
    cr_masked.location = (-220, -280)
    nt.links.new(cr_rmp.outputs["Color"], cr_masked.inputs[0])
    cr_masked.inputs[1].default_value = 0.46
    c_cr = _mix_rgba(nt, cr_masked.outputs["Value"], c_edge, (0.018, 0.015, 0.013, 1.0), loc=(20, 160))

    # Ground-contact damp moss/mud staining (Z < 0.48m)
    sep_p = nt.nodes.new("ShaderNodeSeparateXYZ")
    sep_p.location = (-440, 620)
    nt.links.new(geom.outputs["Position"], sep_p.inputs["Vector"])
    z_m = nt.nodes.new("ShaderNodeMapRange")
    z_m.location = (-240, 620)
    z_m.inputs["From Min"].default_value = 0.0
    z_m.inputs["From Max"].default_value = 0.50
    z_m.inputs["To Min"].default_value = 0.45
    z_m.inputs["To Max"].default_value = 0.0
    nt.links.new(sep_p.outputs["Z"], z_m.inputs["Value"])

    c_gz = _mix_rgba(nt, z_m.outputs["Result"], c_cr, (0.045, 0.042, 0.030, 1.0), loc=(140, 180))
    final_col = _add_cavity_ao(nt, c_gz, (0.022, 0.019, 0.016, 1.0), ao_dist=0.45, grime_mod_sock=n_macro.outputs["Fac"])
    nt.links.new(final_col, bsdf.inputs["Base Color"])

    # Roughness: rough chiseled granite (0.72..0.94), smoother foot-worn nosings (0.52) & damp bottom!
    r_base = nt.nodes.new("ShaderNodeMapRange")
    r_base.location = (-120, -80)
    r_base.inputs["To Min"].default_value = 0.68
    r_base.inputs["To Max"].default_value = 0.94
    nt.links.new(n_macro.outputs["Fac"], r_base.inputs["Value"])

    r_edge = nt.nodes.new("ShaderNodeMix")
    r_edge.data_type = "FLOAT"
    r_edge.location = (120, -80)
    nt.links.new(edge_mask, r_edge.inputs["Factor"])
    nt.links.new(r_base.outputs["Result"], r_edge.inputs["A"])
    r_edge.inputs["B"].default_value = 0.52
    nt.links.new(r_edge.outputs["Result"], bsdf.inputs["Roughness"])

    # Deep granite pitting + crack recesses + ShaderNodeBevel step-edge highlights!
    b_sub = nt.nodes.new("ShaderNodeMath")
    b_sub.operation = "SUBTRACT"
    b_sub.location = (-120, -240)
    nt.links.new(m_st.outputs["Value"], b_sub.inputs[0])
    nt.links.new(cr_rmp.outputs["Color"], b_sub.inputs[1])

    norm_out = _chain_bump_with_optional_bevel(nt, b_sub.outputs["Value"], strength=0.48, distance=0.020, bevel_radius=0.015)
    nt.links.new(norm_out, bsdf.inputs["Normal"])

    bsdf.inputs["Metallic"].default_value = 0.0
    return mat


# ---------------------------------------------------------------------------
# 7. VISCERAL WET MUCOSAL FLESH (Tongue papillae + SSS + saliva sheen;
#    Throat wet rim plunging via CavityAO into zero-specular pitch-black abyss!)
# ---------------------------------------------------------------------------
def _build_flesh_material(name: str, col_a, col_b, rough_lo=0.14, rough_hi=0.34,
                          coat=0.90, subsurf=0.34, use_vcol_cav=False, papillae=False):
    mat, nt, bsdf = _setup_mat(name)
    mat.diffuse_color = (*col_a[:3], 1.0)

    tc = nt.nodes.new("ShaderNodeTexCoord")
    tc.location = (-1040, 0)

    n_vein = nt.nodes.new("ShaderNodeTexNoise")
    n_vein.location = (-740, 140)
    n_vein.inputs["Scale"].default_value = 5.2
    n_vein.inputs["Detail"].default_value = 10.0
    n_vein.inputs["Roughness"].default_value = 0.68
    n_vein.inputs["Distortion"].default_value = 1.4
    nt.links.new(tc.outputs["Object"], n_vein.inputs["Vector"])

    # Fine taste-bud papillae or organic mucosal micro-bumps
    vor_pap = nt.nodes.new("ShaderNodeTexVoronoi")
    vor_pap.feature = "F1"
    vor_pap.inputs["Scale"].default_value = 68.0 if papillae else 28.0
    vor_pap.location = (-740, -140)
    nt.links.new(tc.outputs["Object"], vor_pap.inputs["Vector"])

    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.location = (-440, 140)
    ramp.color_ramp.elements[0].position = 0.24
    ramp.color_ramp.elements[0].color = col_b
    ramp.color_ramp.elements[1].position = 0.78
    ramp.color_ramp.elements[1].color = col_a
    nt.links.new(n_vein.outputs["Fac"], ramp.inputs["Fac"])

    final_col = _add_cavity_ao(nt, ramp.outputs["Color"], (0.001, 0.0005, 0.0006, 1.0), ao_dist=0.85, use_vcol_cav=use_vcol_cav)
    nt.links.new(final_col, bsdf.inputs["Base Color"])

    r_map = nt.nodes.new("ShaderNodeMapRange")
    r_map.location = (-100, -40)
    r_map.inputs["To Min"].default_value = rough_lo
    r_map.inputs["To Max"].default_value = rough_hi
    nt.links.new(n_vein.outputs["Fac"], r_map.inputs["Value"])
    nt.links.new(r_map.outputs["Result"], bsdf.inputs["Roughness"])

    # Combine mucosal folds + Voronoi papillae into tactile organic Bump!
    b_mix = nt.nodes.new("ShaderNodeMath")
    b_mix.operation = "MULTIPLY_ADD"
    b_mix.location = (-160, -240)
    nt.links.new(vor_pap.outputs["Distance"], b_mix.inputs[0])
    b_mix.inputs[1].default_value = 0.42 if papillae else 0.22
    nt.links.new(n_vein.outputs["Fac"], b_mix.inputs[2])

    norm_out = _chain_bump_with_optional_bevel(nt, b_mix.outputs["Value"], strength=0.38 if papillae else 0.30, distance=0.022)
    nt.links.new(norm_out, bsdf.inputs["Normal"])

    if "Coat Weight" in bsdf.inputs:
        if use_vcol_cav:
            # Zero out Specular, Coat & SSS deep inside throat abyss -> velvety pitch black!
            vc_s = nt.nodes.new("ShaderNodeVertexColor")
            vc_s.layer_name = "CavityAO"
            vc_s.location = (-200, -400)
            m_coat = nt.nodes.new("ShaderNodeMath")
            m_coat.operation = "MULTIPLY"
            m_coat.location = (80, -380)
            nt.links.new(vc_s.outputs["Color"], m_coat.inputs[0])
            m_coat.inputs[1].default_value = coat
            nt.links.new(m_coat.outputs["Value"], bsdf.inputs["Coat Weight"])

            if "Specular IOR Level" in bsdf.inputs:
                m_spec = nt.nodes.new("ShaderNodeMath")
                m_spec.operation = "MULTIPLY"
                m_spec.location = (80, -500)
                nt.links.new(vc_s.outputs["Color"], m_spec.inputs[0])
                m_spec.inputs[1].default_value = 0.48
                nt.links.new(m_spec.outputs["Value"], bsdf.inputs["Specular IOR Level"])
        else:
            bsdf.inputs["Coat Weight"].default_value = coat
        bsdf.inputs["Coat Roughness"].default_value = 0.06 if papillae else 0.16
        if "Coat IOR" in bsdf.inputs:
            bsdf.inputs["Coat IOR"].default_value = 1.38

    if "Subsurface Weight" in bsdf.inputs and subsurf > 0.0:
        bsdf.inputs["Subsurface Weight"].default_value = subsurf
        bsdf.inputs["Subsurface Scale"].default_value = 0.028
        if "Subsurface Radius" in bsdf.inputs:
            bsdf.inputs["Subsurface Radius"].default_value = (1.0, 0.15, 0.09)
    return mat


def create_all_materials():
    # 1. Aged Weathered Ochre-Ivory Bone (rich tactile cortical pores, sepia patina & ground grime!)
    _build_bone_material(
        C.MAT_BONE_AGED,
        light_col=(0.40, 0.33, 0.23, 1.0),
        mid_col=(0.17, 0.13, 0.088, 1.0),
        edge_col=(0.54, 0.47, 0.35, 1.0),
        cavity_col=(0.014, 0.010, 0.007, 1.0),
        rough_lo=0.42, rough_hi=0.84, noise_scale=4.8, bump_strength=0.46, ao_dist=0.54,
        subsurf=0.06, coat=0.06, use_vcol_cav=True, crack_strength=0.26, ground_grime_z=1.40,
    )
    # 2. Corner Vertical Fluted Bone Pillars (strong vertical marrow striations & deep aged sepia!)
    _build_bone_material(
        C.MAT_BONE_PILLAR,
        light_col=(0.33, 0.265, 0.185, 1.0),
        mid_col=(0.135, 0.102, 0.068, 1.0),
        edge_col=(0.45, 0.38, 0.27, 1.0),
        cavity_col=(0.014, 0.010, 0.007, 1.0),
        rough_lo=0.48, rough_hi=0.88, noise_scale=4.0, bump_strength=0.52, ao_dist=0.64,
        subsurf=0.04, coat=0.03, use_vcol_cav=False, crack_strength=0.30, ground_grime_z=1.60,
        fiber_stretch_z=4.6,
    )
    # 3. Dark Ground Mound Bed & Hidden Core (charcoal-umber earth/bone shadow bed)
    _build_bone_material(
        C.MAT_BONE_DARK,
        light_col=(0.065, 0.052, 0.040, 1.0),
        mid_col=(0.025, 0.020, 0.015, 1.0),
        edge_col=(0.085, 0.070, 0.055, 1.0),
        cavity_col=(0.006, 0.005, 0.004, 1.0),
        rough_lo=0.80, rough_hi=0.96, noise_scale=6.5, bump_strength=0.48, ao_dist=0.80,
        subsurf=0.0, coat=0.0, use_vcol_cav=False, crack_strength=0.18, ground_grime_z=0.0,
    )
    # 4. Wet Enamel Teeth & Razor Fangs
    _build_teeth_material()

    # 5. Giant Ringed Roof & Bull Horns (fibrous charcoal keratin -> glossy worn ivory!)
    _build_horn_material()

    # 6. Deep Ribbed Throat Cavern (wet crimson folds plunging into pitch-black abyss!)
    _build_flesh_material(
        C.MAT_FLESH_THROAT,
        col_a=(0.050, 0.012, 0.016, 1.0),
        col_b=(0.010, 0.003, 0.005, 1.0),
        rough_lo=0.20, rough_hi=0.48, coat=0.55, subsurf=0.04, use_vcol_cav=True, papillae=False,
    )
    # 7. Wet Muscular Tongue (Voronoi papillae + rich crimson SSS + 0.92 saliva clearcoat!)
    _build_flesh_material(
        C.MAT_FLESH_TONGUE,
        col_a=(0.145, 0.035, 0.042, 1.0),
        col_b=(0.048, 0.012, 0.016, 1.0),
        rough_lo=0.12, rough_hi=0.30, coat=0.92, subsurf=0.32, use_vcol_cav=False, papillae=True,
    )
    # 8. Ancient Weathered Oiled Shrine Cedar Wood (rich dark espresso-umber Japanese temple timber!)
    _build_wood_material(
        C.MAT_WOOD_WEATHERED,
        light_wood=(0.082, 0.044, 0.025, 1.0),
        dark_wood=(0.022, 0.011, 0.006, 1.0),
        silver_edge=(0.135, 0.088, 0.056, 1.0),
        cavity_wood=(0.007, 0.004, 0.002, 1.0),
        grain_scale=2.8, bump_str=0.52, bevel_r=0.013, is_bark=False,
    )
    # 9. Dark Under-Eaves Rafters Cedar Wood
    _build_wood_material(
        C.MAT_WOOD_DARK,
        light_wood=(0.050, 0.026, 0.015, 1.0),
        dark_wood=(0.014, 0.007, 0.004, 1.0),
        silver_edge=(0.082, 0.052, 0.034, 1.0),
        cavity_wood=(0.004, 0.002, 0.001, 1.0),
        grain_scale=3.6, bump_str=0.48, bevel_r=0.009, is_bark=False,
    )
    # 10. Centuries-Old Deep Blood-Crimson Glazed Japanese Roof Clay Tiles
    _build_roof_tile_material(
        C.MAT_ROOF_TILE,
        bright_red=(0.30, 0.014, 0.010, 1.0),
        mid_red=(0.19, 0.008, 0.006, 1.0),
        dark_red=(0.068, 0.003, 0.002, 1.0),
        rough_lo=0.24, rough_hi=0.52, coat_w=0.34,
    )
    # 11. Deep Lacquered Crimson Roof Ridges, Bargeboards & Crescent Finials
    _build_roof_tile_material(
        C.MAT_ROOF_RIDGE,
        bright_red=(0.24, 0.010, 0.008, 1.0),
        mid_red=(0.145, 0.006, 0.005, 1.0),
        dark_red=(0.050, 0.002, 0.002, 1.0),
        rough_lo=0.20, rough_hi=0.46, coat_w=0.38,
    )
    # 12. Ancient Chiseled Volcanic Temple Granite Steps
    _build_stone_steps_material()

    # 13. Charred Gnarled Dead Bark Branches
    _build_wood_material(
        C.MAT_DEAD_BRANCH,
        light_wood=(0.055, 0.028, 0.016, 1.0),
        dark_wood=(0.014, 0.007, 0.004, 1.0),
        silver_edge=(0.085, 0.052, 0.034, 1.0),
        cavity_wood=(0.004, 0.002, 0.001, 1.0),
        grain_scale=5.0, bump_str=0.64, bevel_r=0.0, is_bark=True,
    )

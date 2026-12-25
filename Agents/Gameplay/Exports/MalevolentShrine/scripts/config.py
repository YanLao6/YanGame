"""Dimensional blueprint and parametric roof math for Sukuna's Malevolent Shrine (V2).

All measurements are in real-world meters (1 Blender unit = 1 meter).
Ground plane is Z = 0.0; apex skull horn tips reach Z = 10.0m.
Front elevation faces -Y (standard Blender front).
"""
import math

# ---------------------------------------------------------------------------
# Global architectural dimensions (matched to Front & Top reference sheets)
# ---------------------------------------------------------------------------
TOTAL_HEIGHT = 10.0

# Core body & 4 corner bone pillars (strictly 4-way symmetric around Z)
PILLAR_XY = 1.78            # Pillar center at (+-1.78, +-1.78)
PILLAR_RADIUS = 0.29        # Outer pillar edge at +-2.07m (4.14m total)
PILLAR_Z_BOT = 0.80
PILLAR_Z_TOP = 5.36

CORE_HALF = 1.88
CORE_Z_BOT = 0.0
CORE_Z_TOP = 5.42

# Giant gaping mouths (identical on -Y, +Y, -X, +X)
MOUTH_Z_BOT = 1.32
MOUTH_Z_TOP = 5.02
MOUTH_Z_MID = 0.5 * (MOUTH_Z_BOT + MOUTH_Z_TOP)
MOUTH_HALF_W = 1.46
MOUTH_DEPTH = 1.52          # Deep cavernous throat tunnel inward (clear of compact inner core!)

# 4 identical staircases on -Y, +Y, -X, +X
STAIR_WIDTH = 2.26
STAIR_NUM_STEPS = 4
STAIR_TOP_Z = 1.12
STAIR_START_FB = 2.75
STAIR_END_FB = 5.82         # Cleanly protrudes past front/back eaves (5.36m) in Top View
STAIR_START_LR = 2.55
STAIR_END_LR = 5.05         # Cleanly protrudes past left/right eaves (4.42m) in Top View

# Entablature / Wooden beams / Dougong brackets
BEAM_Z_BOT = 5.16
BEAM_Z_TOP = 6.02

# Irimoya Roof (exact match to Front View gable + Top View 1.21x aspect ratio)
EAVES_HALF_X = 4.42
EAVES_HALF_Y = 5.36
GABLE_Y = 2.90              # Front & Back vertical gable wall plane Y = +-2.90m
GABLE_HALF_X = 2.66         # Half-span of triangular gable base at y = +-GABLE_Y
RIDGE_Z = 8.64              # Main central N-S ridge Z height
EAVES_CENTER_Z = 6.46       # Height at middle of eaves edges
CORNER_UPTURN_DZ = 0.78     # Sweeping Japanese sori upturn at 4 corners -> Z=7.24m
GABLE_BASE_Z = 7.14         # Horizontal eaves base under the triangular gable wall!

# Bone mound footprints (slightly fuller around perimeter so skulls frame all 4 sides in Top View!)
MOUND_OUTER_X = 4.92
MOUND_OUTER_Y = 5.62


def gable_profile_z(ax: float) -> float:
    """Height along the Front/Back triangular concave gable bargeboard for |x| = ax."""
    u = max(0.0, min(1.0, ax / GABLE_HALF_X))
    drop = (RIDGE_Z - GABLE_BASE_Z) * (1.0 - (1.0 - u) ** 1.36)
    return RIDGE_Z - drop


def main_slope_z(x: float, y: float) -> float:
    """Height Z on the Left/Right main Irimoya slopes (|y| <= GABLE_Y, plus outer corner wings)."""
    ax = abs(x)
    ay = abs(y)
    ux = max(0.0, min(1.0, ax / EAVES_HALF_X))
    uy = max(0.0, min(1.0, ay / EAVES_HALF_Y))

    # Concave slope from central ridge x=0 down to side eaves x=EAVES_HALF_X
    # Match GABLE_BASE_Z cleanly at (ax = GABLE_HALF_X, ay = GABLE_Y)!
    z_side = RIDGE_Z - (RIDGE_Z - EAVES_CENTER_Z) * (1.0 - (1.0 - ux) ** 1.48)
    z_side += CORNER_UPTURN_DZ * (ux ** 1.85) * (uy ** 2.35)
    return z_side


def hip_skirt_z(x: float, y: float) -> float:
    """Height Z on the Front/Back lower hipped skirts (|y| >= GABLE_Y).

    Crucially, at |y| == GABLE_Y inside |x| <= GABLE_HALF_X, this stays cleanly
    at GABLE_BASE_Z (7.14m), NEVER jumping up across the wooden gable triangle!
    """
    ax = abs(x)
    ay = max(abs(y), GABLE_Y)
    ux = max(0.0, min(1.0, ax / EAVES_HALF_X))
    ty = max(0.0, min(1.0, (ay - GABLE_Y) / max(EAVES_HALF_Y - GABLE_Y, 1e-4)))

    # Top edge along y = GABLE_Y
    z_shoulder = main_slope_z(GABLE_HALF_X, GABLE_Y)
    if ax <= GABLE_HALF_X:
        # Smooth very gentle crown from center (GABLE_BASE_Z + 0.04) to shoulder
        u_g = ax / GABLE_HALF_X
        z_start = GABLE_BASE_Z + (z_shoulder - GABLE_BASE_Z) * (u_g ** 2.2)
    else:
        z_start = main_slope_z(ax, GABLE_Y)

    # Front/Back eaves edge height (curving smoothly upward toward corners!)
    z_eave = EAVES_CENTER_Z + CORNER_UPTURN_DZ * (ux ** 2.30)

    # Concave sweeping skirt from z_start down to z_eave
    return z_start - (z_start - z_eave) * (1.0 - (1.0 - ty) ** 1.42)


def roof_surface_z(x: float, y: float) -> float:
    """Unified surface height Z at (x, y) across the entire Irimoya roof."""
    ax = abs(x)
    ay = abs(y)
    if ay < GABLE_Y:
        return main_slope_z(x, y)

    ty = max(0.0, min(1.0, (ay - GABLE_Y) / max(EAVES_HALF_Y - GABLE_Y, 1e-4)))
    hip_x = GABLE_HALF_X + (EAVES_HALF_X - GABLE_HALF_X) * ty
    if ax <= hip_x:
        return hip_skirt_z(x, y)
    return main_slope_z(x, y)


# Material names
MAT_BONE_AGED = "M_Bone_Aged"
MAT_BONE_PILLAR = "M_Bone_Pillar"
MAT_BONE_DARK = "M_Bone_Dark"
MAT_TEETH = "M_Teeth_Enamel"
MAT_HORN = "M_Horn_Ringed"
MAT_FLESH_THROAT = "M_Flesh_Throat"
MAT_THROAT_ABYSS = "M_Throat_Abyss"
MAT_FLESH_TONGUE = "M_Flesh_Tongue"
MAT_WOOD_WEATHERED = "M_Wood_Weathered"
MAT_WOOD_DARK = "M_Wood_Dark"
MAT_ROOF_TILE = "M_Roof_CrimsonTile"
MAT_ROOF_RIDGE = "M_Roof_RidgeRed"
MAT_STONE_STEPS = "M_Stone_Steps"
MAT_DEAD_BRANCH = "M_Dead_Branch"

"""Step 2: ground tiles (make_ground.py OBJs) and the street surface.

  * imports exports/pcgtest/ground/*.obj into /Game/PCGTest/Ground (Nanite, complex collision),
    material M_Reborn_Ground (our layout-driven ground material: City Sample / PBG textures)
  * places one actor per ground tile, and one per street surface tile from
    /Game/AtlasReborn/RoadSurface (our own generated asphalt / sidewalk / curb / marking meshes,
    referenced, not changed)
  * all on the "Far" runtime grid (1024 m cells, 3 km range) so the ground never streams out
PCGTEST_SKIP_IMPORT=1 reuses meshes imported earlier."""
import glob
import os
import unreal
from common import *  # noqa

require_map()
SRC = os.environ.get("PCGTEST_GROUND", r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\pcgtest\ground")
DST = ROOT + ("/Ground2" if os.environ.get("PCGTEST_V2") else "/Ground")
V2 = os.environ.get("PCGTEST_V2")
OX, OY = (-860.0, -555.0) if V2 else (-849.0, -1067.0)


def ground_material():
    """v2: grass (PBG T_GroundGrass_D, 3 m, with a 25 m PBG T_LV_Soul_grass_D variation) turning to sand
    (PBG T_LV_Soul_BaseDirt_D) at the shore, by world height. Pack textures only."""
    path = ROOT + "/Materials/M_PCGT_Ground"
    m = el.load_asset(path) or tools.create_asset("M_PCGT_Ground", ROOT + "/Materials", unreal.Material, unreal.MaterialFactoryNew())
    mel.delete_all_material_expressions(m)
    E = lambda cls, x, y, **k: (lambda e: ([e.set_editor_property(a, b) for a, b in k.items()], e)[1])(mel.create_material_expression(m, cls, x, y))
    L = lambda a, ao, b, bi: mel.connect_material_expressions(a, ao, b, bi)
    wp = E(unreal.MaterialExpressionWorldPosition, -1600, 0)
    xy = E(unreal.MaterialExpressionComponentMask, -1400, 0, r=True, g=True, b=False, a=False)
    L(wp, "", xy, "")
    zc = E(unreal.MaterialExpressionComponentMask, -1400, 300, r=False, g=False, b=True, a=False)
    L(wp, "", zc, "")
    def tex(path, div, y):
        d = E(unreal.MaterialExpressionDivide, -1200, y, const_b=div)
        L(xy, "", d, "A")
        t = E(unreal.MaterialExpressionTextureSample, -1000, y, texture=el.load_asset(path))
        L(d, "", t, "UVs")
        return t
    g1 = tex("/Game/ProceduralBuildingGenerator/Landscape/Texture/T_GroundGrass_D", 300.0, -300)
    g2 = tex("/Game/ProceduralBuildingGenerator/Landscape/Texture/T_LV_Soul_grass_D", 2500.0, -50)
    sd = tex("/Game/ProceduralBuildingGenerator/Landscape/Texture/T_LV_Soul_BaseDirt_D", 400.0, 200)
    mix = E(unreal.MaterialExpressionLinearInterpolate, -700, -200, const_alpha=0.35)
    L(g1, "RGB", mix, "A"); L(g2, "RGB", mix, "B")
    tint = E(unreal.MaterialExpressionMultiply, -500, -200)
    L(mix, "", tint, "A")
    tc = E(unreal.MaterialExpressionConstant3Vector, -700, -50, constant=unreal.LinearColor(0.95, 1.0, 0.85, 1))
    L(tc, "", tint, "B")
    stint = E(unreal.MaterialExpressionMultiply, -700, 250)
    L(sd, "RGB", stint, "A")
    sc = E(unreal.MaterialExpressionConstant3Vector, -900, 400, constant=unreal.LinearColor(1.15, 1.0, 0.75, 1))
    L(sc, "", stint, "B")
    # sand where world Z < ~0: alpha = saturate((20 - Z) / 60)
    sub = E(unreal.MaterialExpressionSubtract, -1200, 300, const_a=20.0)
    L(zc, "", sub, "B")
    dv = E(unreal.MaterialExpressionDivide, -1050, 300, const_b=60.0)
    L(sub, "", dv, "A")
    sat = E(unreal.MaterialExpressionSaturate, -900, 300)
    L(dv, "", sat, "")
    out = E(unreal.MaterialExpressionLinearInterpolate, -300, 0)
    L(tint, "", out, "A"); L(stint, "", out, "B"); L(sat, "", out, "Alpha")
    mel.connect_material_property(out, "", unreal.MaterialProperty.MP_BASE_COLOR)
    r = E(unreal.MaterialExpressionConstant, -300, 300, r=0.92)
    mel.connect_material_property(r, "", unreal.MaterialProperty.MP_ROUGHNESS)
    mel.recompile_material(m)
    el.save_loaded_asset(m)
    return m


GROUND_MAT = ground_material() if V2 else el.load_asset("/Game/AtlasReborn/Materials/M_Reborn_Ground")
TILE = 256
print("cleared", clear_folder("PCGTest/Ground"), clear_folder("PCGTest/Streets"))
files = sorted(glob.glob(os.path.join(SRC, "*.obj")))
if not os.environ.get("PCGTEST_SKIP_IMPORT"):
    tasks = []
    for f in files:
        t = unreal.AssetImportTask()
        t.filename = f
        t.destination_path = DST
        t.destination_name = os.path.splitext(os.path.basename(f))[0]
        t.replace_existing = True
        t.automated = True
        t.save = False
        tasks.append(t)
    tools.import_asset_tasks(tasks)
n = 0
for f in files:
    name = os.path.splitext(os.path.basename(f))[0]
    m = el.load_asset(DST + "/" + name)
    if not m:
        print("missing", name)
        continue
    for i in range(len(m.get_editor_property("static_materials"))):
        m.set_material(i, GROUND_MAT)
    ns = m.get_editor_property("nanite_settings")
    ns.enabled = True
    m.set_editor_property("nanite_settings", ns)
    bs = m.get_editor_property("body_setup")
    if bs:
        bs.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    _, _, _, tx, ty = name.split("_")
    a = spawn(m, OX + int(tx) * TILE, OY + int(ty) * TILE, 0, label=name.replace("SM_", ""), folder="PCGTest/Ground")
    c = a.static_mesh_component
    c.set_collision_profile_name("BlockAll")
    set_grid(a, "Far")
    n += 1
el.save_directory(DST, only_if_is_dirty=True, recursive=True)
print("ground tiles", n, "of", len(files))
b = el.load_asset(DST + "/" + os.path.splitext(os.path.basename(files[0]))[0]).get_bounding_box()
print("tile 0 bounds (cm)", b.min, b.max)

r = 0
for p in ([] if V2 else el.list_assets("/Game/AtlasReborn/RoadSurface", recursive=False)):
    name = p.split("/")[-1].split(".")[0]
    if not name.startswith("SM_Road_T_"):
        continue
    m = el.load_asset(p.split(".")[0])
    _, _, _, sx, sy = name.split("_")
    tx = float(sx[1:]) * (-1 if sx[0] == "m" else 1)
    ty = float(sy[1:]) * (-1 if sy[0] == "m" else 1)
    a = spawn(m, tx, ty, 0, label=name.replace("SM_", "PCGT_"), folder="PCGTest/Streets")
    a.static_mesh_component.set_editor_property("cast_shadow", False)
    a.static_mesh_component.set_collision_profile_name("BlockAll")
    set_grid(a, "Far")
    r += 1
print("street surface tiles", r)
save()

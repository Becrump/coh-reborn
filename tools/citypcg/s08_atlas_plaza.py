"""Atlas Plaza: put the project's City Hall and Atlas statue models (already in the project under
/Game/CityOfHeroes, they were in Epic's Startup map copy) on the placeholder spots, clear the generated
park instances from the plaza square and pave it. Hall faces down Paragon Ave (-Y), the statue stands
in front of the steps. CITYPCG_HALL_YAW / CITYPCG_STATUE_YAW override the facing (degrees).
Regenerating PCG_4_2 / 3_2_x brings the cleared instances back: rerun this step after a regen."""
import json, os
import unreal
from cpcommon import *  # noqa
G = json.load(open(os.path.join(OUT, "guides.json")))
FOLDER = "CoHCity/AtlasPlaza"
PH = {p["name"]: p for p in G["placeholders"]}
HALL, STAT = PH["PH_ParagonHall"], PH["PH_AtlasStatue"]
PAVE = (-40.0, 20.0, 120.0, 240.0)       # paved square x0, y0, x1, y1 (m); lawns stay either side
CLEAR = (-45.0, 15.0, 125.0, 262.0)      # generated instances removed here (roads volume kept)
w = world()
for a in actors.get_all_level_actors():
    if str(a.get_folder_path()) == FOLDER:
        actors.destroy_actor(a)
for a in actors.get_all_level_actors():   # hide the cyan boxes of the two spots now taken
    if str(a.get_folder_path()) == "CoHCity/Placeholders" and any(n in a.get_actor_label() for n in ("PH_ParagonHall", "PH_AtlasStatue")):
        a.set_is_temporarily_hidden_in_editor(True)
        a.set_actor_hidden_in_game(True)


def ground(x, y):
    hit = unreal.SystemLibrary.line_trace_single(w, unreal.Vector(x * 100, y * 100, 100000), unreal.Vector(x * 100, y * 100, -100000),
                                                 unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, True, [], unreal.DrawDebugTrace.NONE, True)
    return hit.to_tuple()[4].z / 100 if hit else 0.0


# 1) clear generated instances in the plaza square (before tracing, so traces hit the terrain)
removed = 0
for a in actors.get_all_level_actors():
    if a.get_class().get_name() != "PCGVolume" or "Roads" in a.get_actor_label():
        continue
    for c in a.get_components_by_class(unreal.InstancedStaticMeshComponent):
        idx = []
        for i in range(c.get_instance_count()):
            t = c.get_instance_transform(i, True).translation
            if CLEAR[0] * 100 <= t.x <= CLEAR[2] * 100 and CLEAR[1] * 100 <= t.y <= CLEAR[3] * 100:
                idx.append(i)
        if idx:
            c.modify()
            c.remove_instances(idx)
            removed += len(idx)
print("instances removed from the plaza:", removed)

# 2) paving: one slab fitted to the terrain slope (least squares z = a + b x + c y)
pts = [(x, y, ground(x, y)) for x in range(int(PAVE[0]), int(PAVE[2]) + 1, 20) for y in range(int(PAVE[1]), int(PAVE[3]) + 1, 20)]
n = len(pts); sx = sum(p[0] for p in pts); sy = sum(p[1] for p in pts); sz = sum(p[2] for p in pts)
mx, my, mz = sx / n, sy / n, sz / n
sxx = sum((p[0] - mx) ** 2 for p in pts); syy = sum((p[1] - my) ** 2 for p in pts); sxy = sum((p[0] - mx) * (p[1] - my) for p in pts)
sxz = sum((p[0] - mx) * (p[2] - mz) for p in pts); syz = sum((p[1] - my) * (p[2] - mz) for p in pts)
det = sxx * syy - sxy * sxy
b = (sxz * syy - syz * sxy) / det; cc = (syz * sxx - sxz * sxy) / det
resid = max(abs(p[2] - (mz + b * (p[0] - mx) + cc * (p[1] - my))) for p in pts)
import math
pitch = math.degrees(math.atan(b)); roll = -math.degrees(math.atan(cc))
cx, cy = (PAVE[0] + PAVE[2]) / 2, (PAVE[1] + PAVE[3]) / 2
cz = mz + b * (cx - mx) + cc * (cy - my)


def pick_material():
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    cands = []
    for d in ar.get_assets_by_class(unreal.TopLevelAssetPath("/Script/Engine", "MaterialInstanceConstant"), False):
        nm = str(d.asset_name); pk = str(d.package_name)
        low = nm.lower()
        if any(k in low for k in ("sidewalk", "plaza", "concrete", "pavement", "paver")) and not any(k in low for k in ("decal", "curb", "dirt", "wet", "puddle")):
            cands.append(pk + "." + nm)
    cands.sort(key=lambda s: (0 if "plaza" in s.lower() else 1 if "sidewalk" in s.lower() else 2 if "paver" in s.lower() else 3, len(s)))
    print("paving candidates:", cands[:8])
    pref = os.environ.get("CITYPCG_PAVE_MAT")
    return el.load_asset(pref) if pref else (el.load_asset(cands[0]) if cands else None)


mat = pick_material()
cube = el.load_asset("/Engine/BasicShapes/Cube")
slab = actors.spawn_actor_from_object(cube, unreal.Vector(cx * 100, cy * 100, (cz - 0.35 + resid * 0.5) * 100), unreal.Rotator(roll, pitch, 0))
slab.set_actor_label("AtlasPlaza_Paving"); slab.set_folder_path(FOLDER)
slab.set_actor_scale3d(unreal.Vector(PAVE[2] - PAVE[0], PAVE[3] - PAVE[1], 1.0))
if mat:
    slab.static_mesh_component.set_material(0, mat)
print("paving %.0f x %.0f m at z %.1f, slope pitch %.2f roll %.2f, terrain residual %.1f m, material %s" % (
    PAVE[2] - PAVE[0], PAVE[3] - PAVE[1], cz, pitch, roll, resid, mat.get_path_name() if mat else None))


def surface(x, y):
    return cz + b * (x - cx) + cc * (y - cy) + 0.15 + resid * 0.5


def place(path, label, x, y, fit_xy, yaw, z_extra=0.0, fit_mode="max"):
    m = el.load_asset(path)
    bb = m.get_bounding_box()
    ex = (bb.max.x - bb.min.x) / 100; ey = (bb.max.y - bb.min.y) / 100; ez = (bb.max.z - bb.min.z) / 100
    s = fit_xy / max(ex, ey)
    z = surface(x, y) + z_extra
    a = actors.spawn_actor_from_object(m, unreal.Vector(x * 100, y * 100, z * 100 - bb.min.z * s), unreal.Rotator(0, 0, yaw))
    a.set_actor_label(label); a.set_folder_path(FOLDER); a.set_actor_scale3d(unreal.Vector(s, s, s))
    print("%s: mesh %.1f x %.1f x %.1f units-m, scale %.2f -> %.0f x %.0f x %.0f m, yaw %.0f" % (label, ex, ey, ez, s, ex * s, ey * s, ez * s, yaw))
    return a, ez * s


hy = float(os.environ.get("CITYPCG_HALL_YAW", "0")); sy_ = float(os.environ.get("CITYPCG_STATUE_YAW", "0"))
place("/Game/CityOfHeroes/AtlasPark/SM_CityHall", "Atlas_CityHall", HALL["x"], HALL["y"] + 10, 95.0, hy)
ped, ph = place("/Game/CityOfHeroes/Statues/SM_Atlas_Square_Pedestal", "Atlas_StatuePedestal", STAT["x"], STAT["y"], 30.0, sy_)
place("/Game/CityOfHeroes/Statues/SM_Atlas_Statue_Original", "Atlas_Statue", STAT["x"], STAT["y"], 22.0, sy_, z_extra=ph - 0.15)
unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
print("saved")

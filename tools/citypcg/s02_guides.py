"""step 2: swap the demo's guide splines for our loose-Atlas anchors (guides.json from build_guides.py).

Epic's graphs read world splines by tag: City (city outline), HighRise (tall zones), Arteries (main
avenues), Highway, LandmarkPark (open landmark ground), LAKE, FOREST_EXCLUSION, USER_SPLINE (park paths).
We reuse those actors (same class and components), only move their points; extra ones are duplicates.
IMPORTANT: Epic's graphs reference several actors of /CitySamplePCG/Levels/L_CitySamplePCG_Demo by
actor path (volumes, the plaza spline, two highway splines), so the city must be built IN that map
(CITYPCG_MAPOK=L_CitySamplePCG_Demo) and those actors must stay. Highways and the main tower are kept
but not generated (Atlas has none; the plaza keeps a Paragon Hall placeholder). Park paths and forest
exclusions are removed."""
import json
import os
import unreal
from cpcommon import *  # noqa

G = json.load(open(os.environ.get("CITYPCG_GUIDES", os.path.join(OUT, "guides.json"))))
MAPOK = os.environ.get("CITYPCG_MAPOK", "L_CoHAtlas")
assert MAPOK in world().get_path_name(), world().get_path_name()
by = {a.get_actor_label(): a for a in actors.get_all_level_actors()}


def set_spline(a, pts, closed, z=None):
    s = a.get_component_by_class(unreal.SplineComponent)
    if z is None:
        z = s.get_location_at_spline_point(0, unreal.SplineCoordinateSpace.WORLD).z / 100
    ptype = s.get_spline_point_type(0)
    s.clear_spline_points(False)
    for x, y in pts:
        s.add_spline_point(unreal.Vector(x * 100, y * 100, z * 100), unreal.SplineCoordinateSpace.WORLD, False)
    for i in range(len(pts)):
        s.set_spline_point_type(i, ptype if not closed else unreal.SplinePointType.LINEAR, False)
    s.set_closed_loop(closed, True)
    s.update_spline()
    a.post_edit_change() if hasattr(a, "post_edit_change") else None


def family(template_label, items, closed, prefix):
    """reuse the template actor for the first item, duplicates for the rest; delete leftover originals"""
    tpl = by[template_label]
    out = []
    for i, it in enumerate(items):
        a = tpl if i == 0 else actors.duplicate_actor(tpl)
        a.set_actor_label("%s_%s" % (prefix, it.get("name", i + 1)) if isinstance(it, dict) else "%s_%d" % (prefix, i + 1))
        set_spline(a, it["pts"] if isinstance(it, dict) else it, closed)
        out.append(a)
    return out


def drop(*labels):
    for l in labels:
        if l in by:
            actors.destroy_actor(by.pop(l))
            print("removed", l)


set_spline(by["CityShape"], G["city"], True)
family("HighRise_Zone_1", G["highrise"], True, "HighRise")
drop("HighRise_Zone_2")
family("Artery_1", G["arteries"], False, "Artery")
drop("Artery_2", "Artery_3")   # HighWay_2/3 stay: the Highways graph references them by actor path
family("MainTowerPark", G["landmark_parks"] + [p for p in G["parks"] if p["name"] == "West_Park"], True, "LandmarkPark")
family("Lake_1", G["lakes"], True, "LAKE")
drop("Lake_2", "ParkPath_1", "ParkPath_2", "ForestExclusion_1", "ForestExclusion_2")
# PCG_2_1 / PCG_4_1 (main tower) and the highways stay in the level (other graphs reference them by
# actor path) but are not generated: gen_all skips them and their output is cleaned up
# central park = Lake Park: move the park footprint volume onto it (box extent 100 cm -> scale = half size in m)
lp = [p for p in G["parks"] if p["name"] == "Lake_Park"][0]["pts"]
xs, ys = [p[0] for p in lp], [p[1] for p in lp]
v = by["PCG_2_2_CentralPark_Footprint"]
z = v.get_actor_location().z
v.set_actor_location(unreal.Vector((min(xs) + max(xs)) * 50, (min(ys) + max(ys)) * 50, z), False, False)
v.set_actor_scale3d(unreal.Vector((max(xs) - min(xs)) / 2 + 20, (max(ys) - min(ys)) / 2 + 20, 10))
unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
print("guides swapped; actors now", len(actors.get_all_level_actors()))

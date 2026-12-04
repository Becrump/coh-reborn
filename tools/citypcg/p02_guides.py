import collections
import unreal
from cpcommon import *  # noqa
tags = collections.Counter()
rows = []
for a in actors.get_all_level_actors():
    s = a.get_component_by_class(unreal.SplineComponent)
    if not s or a.get_component_by_class(unreal.PCGComponent):
        continue
    t = ",".join(str(x) for x in a.tags)
    tags[(str(a.get_folder_path()), t, s.is_closed_loop())] += 1
    n = s.get_number_of_spline_points()
    pts = [s.get_location_at_spline_point(i, unreal.SplineCoordinateSpace.WORLD) for i in range(n)]
    xs = [p.x for p in pts]; ys = [p.y for p in pts]; zs = [p.z for p in pts]
    rows.append({"label": a.get_actor_label(), "tags": t, "folder": str(a.get_folder_path()), "closed": s.is_closed_loop(), "n": n,
                 "bbox_m": [round(min(xs) / 100), round(min(ys) / 100), round(max(xs) / 100), round(max(ys) / 100)], "z_m": [round(min(zs) / 100), round(max(zs) / 100)],
                 "class": a.get_class().get_name(), "comps": sorted({c.get_class().get_name() for c in a.get_components_by_class(unreal.ActorComponent)})})
for k, v in sorted(tags.items()):
    print(v, k)
for r in rows:
    if r["tags"] in ("City", "HighRise", "LandmarkPark", "LAKE") or "Terrain" in r["tags"]:
        print(r)
print(dump("demo_guides.json", rows))

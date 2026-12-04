"""step 3: coast - reshape Epic's TerrainShaping spline to our land outline (sea north/east, land runs on
west/south). Only ONE TerrainShaping spline works: extra copies with the same tag make the Terrain graph
output nothing, so the islands are not terrain yet (they stay as park guides)."""
import json
import os
import unreal
from cpcommon import *  # noqa
G = json.load(open(os.path.join(OUT, "guides.json")))
by = {a.get_actor_label(): a for a in actors.get_all_level_actors()}
tpl = by["TerrainShaping"]
for i, pts in enumerate(G["terrain"][:1]):
    a = tpl if i == 0 else actors.duplicate_actor(tpl)
    if i:
        a.set_actor_label("TerrainShaping_Island_%d" % i)
    s = a.get_component_by_class(unreal.SplineComponent)
    z = s.get_location_at_spline_point(0, unreal.SplineCoordinateSpace.WORLD).z
    ptype = s.get_spline_point_type(0)
    s.clear_spline_points(False)
    for x, y in pts:
        s.add_spline_point(unreal.Vector(x * 100, y * 100, z), unreal.SplineCoordinateSpace.WORLD, False)
    for k in range(len(pts)):
        s.set_spline_point_type(k, unreal.SplinePointType.LINEAR, False)
    s.set_closed_loop(True, True)
    s.update_spline()
    print(a.get_actor_label(), len(pts), "pts", ptype)
unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)

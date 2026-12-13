import os
import unreal
from cpcommon import *  # noqa
mode = os.environ.get("CITYPCG_MODE", "info")
for a in actors.get_all_level_actors():
    l = a.get_actor_label()
    if not l.startswith("TerrainShaping"): continue
    s = a.get_component_by_class(unreal.SplineComponent)
    n = s.get_number_of_spline_points()
    pts = [s.get_location_at_spline_point(i, unreal.SplineCoordinateSpace.WORLD) for i in range(n)]
    area = sum(pts[i].x * pts[(i + 1) % n].y - pts[(i + 1) % n].x * pts[i].y for i in range(n)) / 2e4
    print(l, n, "signed area m2 %.0f" % area, "tags", [str(t) for t in a.tags], "z", pts[0].z)
    if mode == "noislands" and l != "TerrainShaping":
        actors.destroy_actor(a); print("  removed")
    if mode == "reverse" and l == "TerrainShaping":
        s.clear_spline_points(False)
        for p in reversed(pts): s.add_spline_point(p, unreal.SplineCoordinateSpace.WORLD, False)
        s.set_closed_loop(True, True); s.update_spline(); print("  reversed")

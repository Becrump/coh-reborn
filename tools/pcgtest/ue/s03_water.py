"""Step 3: water with the Water plugin, kept cheap: the bay (ocean, no far mesh) and the two park
lakes at their layout outlines and levels. No swimming volumes beyond the plugin defaults."""
import unreal
from common import *  # noqa

require_map()
P = plan()
print("cleared", clear_folder("PCGTest/Water"))


def zone(label, cx, cy, ex, ey):
    z = spawn(unreal.WaterZone, cx, cy, 0, label=label, folder="PCGTest/Water")
    z.set_editor_property("zone_extent", unreal.Vector2D(ex * 100, ey * 100))
    z.get_editor_property("water_mesh").set_editor_property("far_distance_mesh_extent", 0.0)
    set_grid(z, "Far")
    return z


def body(cls, label, pts, z, wz):
    cx = sum(p[0] for p in pts) / len(pts)
    cy = sum(p[1] for p in pts) / len(pts)
    a = spawn(cls, cx, cy, z, label=label, folder="PCGTest/Water")
    s = a.get_editor_property("spline_comp")
    s.clear_spline_points(False)
    for x, y in pts:
        s.add_spline_point(unreal.Vector(x * 100, y * 100, z * 100), unreal.SplineCoordinateSpace.WORLD, False)
    s.set_closed_loop(True, True)
    c = a.get_editor_property("water_body_component")
    for prop, val in [("affects_landscape", False), ("water_zone_override", wz)]:
        try:
            c.set_editor_property(prop, val)
        except Exception as e:
            print("skip", prop, e)
    set_grid(a, "Far")
    return a


if "sea" in P:   # v2: sea, inlet and lakes as flat lakes in one zone (cheapest water)
    x0, y0, x1, y1 = P["extent_m"]
    zw = zone("PCGT_Water_Zone", (x0 + x1) / 2, (y0 + y1) / 2, x1 - x0 + 200, y1 - y0 + 200)
    body(unreal.WaterBodyLake, "PCGT_Water_Sea", P["sea"]["poly"][:-1], P["sea"]["z"], zw)
    for i, w in enumerate(P["lakes"]):
        body(unreal.WaterBodyLake, "PCGT_Water_Lake_%d" % i, w["poly"][:-1], w["z"], zw)
    print("water v2: sea +", len(P["lakes"]), "lakes")
    save()
else:
    bay = P["bay"]
    zb = zone("PCGT_Water_BayZone", 150, -1300, 2600, 1400)
    loop = [(x, y - 4) for x, y in bay["coast"]] + [(1180, -1070), (-860, -1070)]
    ocean = body(unreal.WaterBodyOcean, "PCGT_Water_Bay", loop, float(bay["z"]), zb)
    oc = ocean.get_editor_property("water_body_component")
    oc.set_editor_property("ocean_extents", unreal.Vector2D(205000, 72000))
    oc.set_editor_property("collision_extents", unreal.Vector(102500, 36000, 5000))
    lakes = P["lakes"]
    xs = [p[0] for w in lakes for p in w["poly"]]
    ys = [p[1] for w in lakes for p in w["poly"]]
    zl = zone("PCGT_Water_ParkZone", (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2,
              max(xs) - min(xs) + 80, max(ys) - min(ys) + 80)
    for i, w in enumerate(lakes):
        lk = body(unreal.WaterBodyLake, "PCGT_Water_Lake_%d" % i, w["poly"][:-1], float(w["z"]), zl)
    print("water: bay +", len(lakes), "lakes")
    save()

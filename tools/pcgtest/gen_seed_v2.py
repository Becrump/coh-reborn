"""v2 seed for L_AtlasPCG: procedural streets + editable zones around a few Atlas Park anchors.

    python gen_seed_v2.py [out dir]

Only these anchors come from Atlas Park: the plaza with Paragon Hall at its head and the statue spot,
the two lakes, the bay shoreline. Everything else is generated here and then handed to PCG:

  roads   procedural network: two avenues meeting at the plaza (Paragon Ave N-S, Atlas Ave E-W), a
          diagonal avenue to the waterfront, the plaza ring, a coastal boulevard and grid streets
          whose block size grows with distance from the plaza (core 80 m, mid 110 m, edge 140 m).
          Each becomes a spline actor tagged PCGT_Road_Avenue / PCGT_Road_Street.
  zones   closed spline actors, tagged PCGT_Zone_<Type>[_<Band>]:
            City (Band Core / MidRise / LowRise, one zone per 256 m cell; change the band tag or
            reshape the spline and regenerate), Park, LandmarkPad (paved open ground for a future
            landmark, trees on the edge), Water (lakes; the bay is the Water plugin ocean)
          The two placeholders (PH_AtlasStatue, PH_ParagonHall) are Landmark exclusions (s04).
  ground  flat Nanite ground tiles at 0 m that slope into the bay and dip under the lakes.
The PCG graphs (s12_pcg_v2.py) do all the filling: buildings along the street frontage of City
zones by band, trees in parks and on pad edges, paving, road surface, markings, street lights.
"""
import json
import math
import os
import sys

import numpy as np
from shapely.geometry import LineString, MultiLineString, Point, Polygon, box
from shapely.ops import unary_union

DST = sys.argv[1] if len(sys.argv) > 1 else r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\pcgtest\v2"
SRC = r"C:\Users\rtcru\CoHReborn\out\atlas_reborn"
os.makedirs(DST, exist_ok=True)
lay = json.load(open(os.path.join(SRC, "layout.json")))

# ---- frame: UE X = game x, UE Y = -game z (map east = -X, map north = +Y); Atlas Park at 0,0 as in
# docs/zones/zone_offsets.json. The map only grows into space no neighbouring zone rect uses:
#   left  (map east)  up to The Hollows  (x > -871)     right (map west) up to Perez Park (x < 1499)
#   top   (map south) up to Skyway City  (y > -564)     bottom (map north) up to Steel Canyon (y < 1151)
# The sea lies map north-east (bottom-left) with two small islands; the inlet / river mouth comes in
# from map north-west (bottom-right) between Atlas and Steel Canyon.
X0, Y0, X1, Y1 = -860.0, -555.0, 1480.0, 1140.0
NEIGHBOURS = {"The Hollows": "left", "Perez Park": "right", "Skyway City": "top", "Steel Canyon": "bottom-right",
              "Kings Row": "top-right", "Galaxy City": "right (beyond Perez)"}
STATUE, HALL = (40.17, 95.39), (38.69, 201.26)
C = (40.0, 140.0)                                   # city centre (plaza)
coast = [(-860, -60), (-800, 40), (-760, 180), (-740, 330), (-690, 460), (-600, 560), (-480, 640), (-330, 700),
         (-180, 760), (-40, 800), (90, 830), (190, 870), (240, 940), (330, 960), (520, 955), (760, 975),
         (1000, 985), (1250, 975), (1480, 990)]
coast_line = LineString(coast)
river_s = [(1480, 1200), (300, 1200)]
sea = Polygon([(X0 - 60, -60), *coast, (X1 + 60, 990), (X1 + 60, 1080), *river_s[1:], (X0 - 60, Y1 + 60)]).buffer(0)
islands = [Point(-560, 980).buffer(60).union(Point(-500, 1010).buffer(45)), Point(-120, 1060).buffer(40)]
bay = sea.difference(unary_union(islands))
lakes = [Polygon(w["poly"]).buffer(0) for w in lay["waters"] if w["kind"] == "pond"]
land = box(X0, Y0, X1, Y1).difference(sea.buffer(2))

plaza = box(-105, 10, 185, 280)                     # Paragon Hall at the south head, statue in front
lake_park = unary_union(lakes).convex_hull.buffer(30, join_style=2)
west_park = box(820, 130, 990, 340)
promenade = land.intersection(coast_line.buffer(28)).difference(box(200, 850, X1, Y1))
parks = [lake_park, west_park]
pads = [box(-420, 560, -330, 640), box(-5, -500, 85, -420), box(1180, 600, 1270, 690)]
blocked = unary_union([plaza, lake_park, west_park] + pads)

roads = []


def add(line, kind, name):
    w = 24.0 if kind == "Avenue" else 16.0
    g = line.intersection(box(X0, Y0, X1, Y1)).difference(sea.buffer(14))
    for part in getattr(g, "geoms", [g]):
        if part.geom_type == "LineString" and part.length > 30:
            roads.append({"name": name, "kind": kind, "width": w, "pts": [[round(x, 1), round(y, 1)] for x, y in part.coords]})


def cut(line, extra=None):
    """remove what crosses the plaza, parks and pads (streets stop at their edges)"""
    b = blocked if extra is None else unary_union([blocked, extra])
    return line.difference(b.buffer(2))


# coastal boulevard: 55 m inland of the shoreline
boulevard = coast_line.parallel_offset(48, "right", join_style=2).simplify(4)
if boulevard.geom_type == "MultiLineString":
    boulevard = max(boulevard.geoms, key=lambda g: g.length)
if boulevard.coords[0][0] > boulevard.coords[-1][0]:
    boulevard = LineString(list(boulevard.coords)[::-1])
add(boulevard, "Avenue", "Coastal_Boulevard")
north_of = Polygon(list(boulevard.coords) + [(X1 + 50, Y1 + 80), (X0 - 50, Y1 + 80)]).buffer(0)

# avenues
add(cut(LineString([(C[0], Y0), (C[0], Y1)])), "Avenue", "Paragon_Ave")
add(cut(LineString([(X0, -40), (X1, -40)])), "Avenue", "Atlas_Ave")
add(cut(LineString([(-105, 280), (-420, 600)])), "Avenue", "Harbor_Diagonal")
# bridges over the inlet: stubs to the Steel Canyon boundary (built when that zone is added)
for bx in (620, 1100):
    roads.append({"name": "Bridge_%d" % bx, "kind": "Avenue", "width": 20.0, "pts": [[bx, 1000.0], [bx, Y1]], "stub": "Steel Canyon"})
# plaza ring (12 m off the plaza edge)
ring = plaza.buffer(12, join_style=2).exterior
add(LineString(ring.coords), "Avenue", "Plaza_Ring")


def ladder(c, lo, hi):
    """grid positions outward from c; spacing grows with distance from the plaza"""
    out, p = [c], c
    while p < hi:
        d = abs(p - c)
        p += 80 if d < 380 else 110 if d < 720 else 140
        out.append(p)
    p = c
    while p > lo:
        d = abs(p - c)
        p -= 80 if d < 380 else 110 if d < 720 else 140
        out.append(p)
    return sorted(v for v in out if lo + 40 < v < hi - 40)


xs = [x for x in ladder(C[0], X0, X1) if abs(x - C[0]) > 30]
ys = [y for y in ladder(-40, Y0, Y1) if abs(y + 40) > 30]
for x in xs:
    add(cut(LineString([(x, Y0), (x, Y1)]), north_of), "Street", "St_X%d" % x)
for y in ys:
    add(cut(LineString([(X0, y), (X1, y)]), north_of), "Street", "St_Y%d" % y)
# piers into the sea off the promenade
for i, (px, py, dx, dy) in enumerate([(-600, 540, -60, 90), (-250, 715, -20, 110)]):
    roads.append({"name": "Pier_%d" % (i + 1), "kind": "Street", "width": 12.0, "pts": [[px, py], [px + dx, py + dy]], "pier": True})
# road stubs at the map edge toward the neighbours (Atlas Ave both ways, Paragon Ave south)
for r in roads:
    a, b = r["pts"][0], r["pts"][-1]
    for p in (a, b):
        if abs(p[0] - X0) < 40 or abs(p[0] - X1) < 40 or abs(p[1] - Y0) < 40:
            r.setdefault("edge", True)

road_area = unary_union([LineString(r["pts"]).buffer(r["width"] / 2 + 4.5, cap_style=2) for r in roads])

# ------------------------------------------------------------------ zones
zones = []


def zone(kind, poly, band=None, name=None):
    poly = poly.simplify(1.0)
    for p in getattr(poly, "geoms", [poly]):
        if p.geom_type != "Polygon" or p.area < 400:
            continue
        zones.append({"type": kind, "band": band, "name": name or "%s_%d" % (kind, len(zones)),
                      "pts": [[round(x, 1), round(y, 1)] for x, y in list(p.exterior.coords)[:-1]]})


zone("LandmarkPad", plaza, name="Atlas_Plaza")
for i, p in enumerate(pads):
    zone("LandmarkPad", p, name="LandmarkPad_%d" % (i + 1))
zone("Park", lake_park, name="Lake_Park")
zone("Park", west_park, name="West_Park")
for i, l in enumerate(lakes):
    zone("Water", l, name="Lake_%d" % (i + 1))
zone("Water", bay.intersection(box(X0, Y0, X1, Y1)), name="Sea")
for i, isl in enumerate(islands):
    zone("Park", isl, name="Island_%d" % (i + 1))
zone("Park", promenade.difference(road_area), name="Promenade")
# city: one zone per 256 m cell of land, band by distance from the plaza and from the shore
CELL = 256
for ix in range(int((X1 - X0) // CELL) + 1):
    for iy in range(int((Y1 - Y0) // CELL) + 1):
        cell = box(X0 + ix * CELL, Y0 + iy * CELL, X0 + (ix + 1) * CELL, Y0 + (iy + 1) * CELL).intersection(land)
        if cell.is_empty or cell.area < 2000:
            continue
        c = cell.centroid
        d = math.dist((c.x, c.y), C)
        shore = coast_line.distance(c)
        band = "LowRise" if shore < 200 else "Core" if d < 420 else "MidRise" if d < 760 else "LowRise"
        zone("City", cell, band, "City_%d_%d" % (ix, iy))

json.dump({"anchors": {"statue": STATUE, "hall": HALL, "plaza": list(plaza.bounds)},
           "roads": roads, "zones": zones, "coast": coast, "bay_z": -1.0,
           "lakes": [{"poly": [list(p) for p in l.exterior.coords], "z": -0.4} for l in lakes],
           "sea": {"poly": [list(p) for p in bay.intersection(box(X0 - 40, Y0, X1 + 40, Y1 + 40)).exterior.coords], "z": -0.6},
           "islands": [[list(p) for p in i.exterior.coords] for i in islands],
           "extent_m": [X0, Y0, X1, Y1], "neighbours": NEIGHBOURS,
           "placeholders": [
               {"name": "PH_AtlasStatue", "x": STATUE[0], "y": STATUE[1], "z": 0.0, "yaw": 0.0, "shape": "round", "diameter": 30.0},
               {"name": "PH_ParagonHall", "x": HALL[0], "y": HALL[1], "z": 0.0, "yaw": 0.0, "shape": "box", "size": [90.0, 60.0]}],
           "bounds": [X0, Y0, X1, Y1]}, open(os.path.join(DST, "seed_v2.json"), "w"))
print("roads", len(roads), "km %.1f" % (sum(LineString(r["pts"]).length for r in roads) / 1000),
      "zones", {t: sum(1 for z in zones if z["type"] == t) for t in ("City", "Park", "LandmarkPad", "Water")},
      "bands", {b: sum(1 for z in zones if z["band"] == b) for b in ("Core", "MidRise", "LowRise")})

# ------------------------------------------------------------------ ground tiles (flat city, bay shelf, lake basins)
STEP, TILE = 4, 256
OX, OY = X0, Y0
NX, NY = int(math.ceil((X1 - X0) / TILE)) * TILE, int(math.ceil((Y1 - Y0) / TILE)) * TILE
xs_ = np.arange(0, NX + 1, STEP) + OX
ys_ = np.arange(0, NY + 1, STEP) + OY
gx, gy = np.meshgrid(xs_, ys_)
pts = np.stack([gx.ravel(), gy.ravel()], 1)
from shapely import contains_xy, distance as sdist, points as spoints
inside_bay = contains_xy(bay, pts[:, 0], pts[:, 1])
dshore = sdist(spoints(pts), bay.boundary)
# land at 0 m easing down to a 1.2 m drop at the shore (beach / rocks); sea floor to -12 m
z = np.where(inside_bay, -np.minimum(12, 1.5 + dshore * 0.2), -(1 - np.clip(dshore / 25, 0, 1)) * 1.2)
for l in lakes:
    inl = contains_xy(l.buffer(3), pts[:, 0], pts[:, 1])
    z = np.where(inl, -2.5, z)
Z = z.reshape(gy.shape)
gdir = os.path.join(DST, "ground")
os.makedirs(gdir, exist_ok=True)
n = 0
k = TILE // STEP
for ty in range(0, Z.shape[0] - 1, k):
    for tx in range(0, Z.shape[1] - 1, k):
        sub = Z[ty:ty + k + 1, tx:tx + k + 1]
        nr, nc = sub.shape
        name = "SM_PCGT2_Ground_%02d_%02d" % (tx // k, ty // k)
        with open(os.path.join(gdir, name + ".obj"), "w") as f:
            f.write("o %s\n" % name)
            for r in range(nr):
                for c in range(nc):
                    f.write("v %.1f %.1f %.1f\n" % (c * STEP * 100, -r * STEP * 100, sub[r, c] * 100))
            for r in range(nr - 1):
                for c in range(nc - 1):
                    a = r * nc + c + 1
                    f.write("f %d %d %d\nf %d %d %d\n" % (a, a + nc, a + 1, a + 1, a + nc, a + nc + 1))
        n += 1
print("ground tiles", n)

# ------------------------------------------------------------------ check picture
try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, ax = plt.subplots(figsize=(12, 12))
    col = {"Core": "#b03a2e", "MidRise": "#e67e22", "LowRise": "#2e86c1"}
    for zz in zones:
        p = np.array(zz["pts"] + [zz["pts"][0]])
        if zz["type"] == "City":
            ax.fill(p[:, 0], p[:, 1], color=col[zz["band"]], alpha=0.25, ec="k", lw=0.3)
        else:
            ax.fill(p[:, 0], p[:, 1], color={"Park": "#2e8b57", "LandmarkPad": "#c9b37a", "Water": "#5dade2"}[zz["type"]], alpha=0.8)
    for r in roads:
        p = np.array(r["pts"])
        ax.plot(p[:, 0], p[:, 1], color="#333", lw=2.2 if r["kind"] == "Avenue" else 1.2)
    ax.plot(*zip(*coast), color="b")
    ax.scatter(*zip(STATUE, HALL), c="m", s=40)
    ax.set_aspect("equal")
    ax.invert_yaxis()
    ax.set_title("L_AtlasPCG v2 seed: %d roads, %d zones" % (len(roads), len(zones)))
    fig.savefig(os.path.join(DST, "seed_v2.png"), dpi=80, bbox_inches="tight")
except ImportError:
    pass

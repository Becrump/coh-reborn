"""Offline plan for the PCG test map L_AtlasPCG (frontage-first city on the Atlas Park layout).

    python plan_city.py [atlas_reborn out dir] [plan out dir]

Reads the Atlas Park Reborn layout data (tools/reborn output: roads.json, corridor.wkt,
layout.json, lots_plan.json, ground_z.npy). Only the layout is reused: street network,
ground heights, water outlines, parks and the plaza position. No original geometry.

Writes city_plan.json:
  buildings  [{tpl, ground_tpl, x, y, z, yaw, h, district, w, d}]  City Sample packed buildings
  trees      [{mesh, x, y, z, yaw, s}]                               parks and woods
  shrubs     [{mesh, x, y, z, yaw, s}]
  lamps      [{x, y, z, yaw}]                                         along every street, both sides
  placeholders  PH_AtlasStatue / PH_ParagonHall
and plan.png (top view) for a quick check.

Rules (thread brief): frontage-first lots along block edges, 0-3 m setback, 0-1 m gaps in
core and mid-rise, corner buildings, tall core near the plaza, mid-rise ring, low-rise edge
and waterfront; free-standing only on park edges; nothing in water or within 12 m of shore;
every building on the lowest ground under its footprint, both parts of two-part buildings.
"""
import json
import math
import os
import random
import sys

import numpy as np
from shapely import wkt
from shapely.affinity import rotate, translate
from shapely.geometry import LineString, Point, Polygon, box
from shapely.ops import unary_union
from shapely.prepared import prep

SRC = sys.argv[1] if len(sys.argv) > 1 else r"C:\Users\rtcru\CoHReborn\out\atlas_reborn"
DST = sys.argv[2] if len(sys.argv) > 2 else r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\pcgtest\plan"
os.makedirs(DST, exist_ok=True)
rng = random.Random(20261204)

lay = json.load(open(os.path.join(SRC, "layout.json")))
lots = json.load(open(os.path.join(SRC, "lots_plan.json")))
roads = json.load(open(os.path.join(SRC, "roads.json")))
corridor = wkt.loads(open(os.path.join(SRC, "corridor.wkt")).read())
road_area = wkt.loads(open(os.path.join(SRC, "road_area.wkt")).read())
G = np.load(os.path.join(SRC, "ground_z.npy"))
OX, OY = lay["landscape"]["origin_cm"][0] / 100, lay["landscape"]["origin_cm"][1] / 100
N = G.shape[0]
MAP = box(OX + 4, OY + 4, OX + N - 5, OY + N - 5)


def gz(x, y):
    c = min(max(int(round(x - OX)), 0), N - 1)
    r = min(max(int(round(y - OY)), 0), N - 1)
    return float(G[r, c])


def ground_range(poly):
    x0, y0, x1, y1 = poly.bounds
    zs = []
    for x in np.linspace(x0, x1, 7):
        for y in np.linspace(y0, y1, 7):
            if poly.buffer(0.5).contains(Point(x, y)):
                zs.append(gz(x, y))
    if not zs:
        zs = [gz(*poly.centroid.coords[0])]
    return min(zs), max(zs)


# ------------------------------------------------------------ fixed features
STATUE = (40.17, 95.39)
HALL = (38.69, 201.26)
placeholders = [
    {"name": "PH_AtlasStatue", "x": STATUE[0], "y": STATUE[1], "z": gz(*STATUE), "yaw": 0.0,
     "shape": "round", "diameter": 30.0},
    {"name": "PH_ParagonHall", "x": HALL[0], "y": HALL[1], "z": gz(*HALL), "yaw": 0.0,
     "shape": "box", "size": [90.0, 60.0]},
]
ph_area = unary_union([Point(*STATUE).buffer(15 + 6), box(HALL[0] - 45 - 6, HALL[1] - 30 - 6, HALL[0] + 45 + 6, HALL[1] + 30 + 6)])

bay = [w for w in lay["waters"] if w["kind"] == "bay"][0]
coast = bay["coast"]
bay_poly = Polygon([(x, y) for x, y in coast] + [(coast[-1][0], OY - 50), (coast[0][0], OY - 50)])
waters = [Polygon(w["poly"]).buffer(0) for w in lay["waters"] if "poly" in w]
lakes = [w for w in lay["waters"] if w["kind"] == "pond"]
water_all = unary_union([bay_poly] + waters)
water_keep = water_all.buffer(12.0)            # no buildings in water or within 12 m of shore
coast_line = LineString(coast)

# plaza: the whole block (between streets) that holds City Hall and the statue
faces = MAP.difference(corridor)
faces = [f for f in getattr(faces, "geoms", [faces])]
plaza = [f for f in faces if f.contains(Point(*HALL))][0]
# parks: the larger parks of the layout plus the woods / park woods zones of the old plan
parks = [Polygon(p["poly"]).buffer(0) for p in lay["parks"] if p["area"] >= 2500]
woods = [Polygon(z["poly"]).buffer(0) for z in lots["zones"] if z["kind"] in ("woods", "park_woods")]
lake_park = unary_union([Polygon(w["poly"]).buffer(35) for w in lakes]).difference(corridor)
green = unary_union(parks + woods + [lake_park])

no_build = unary_union([water_keep, plaza.buffer(1.0), green, ph_area])
buildable = MAP.difference(corridor).difference(no_build)
buildable = [f for f in getattr(buildable, "geoms", [buildable]) if f.area > 250]
corr_edge = prep(corridor.buffer(1.5))

# ------------------------------------------------------------ building kit
KIT = []
for b in lots["buildings"]:
    KIT.append({"tpl": b["path"] + "." + b["name"] + "_C",
                "ground_tpl": (b["ground_path"] + "." + b["ground_name"] + "_C") if b.get("ground_name") else "",
                "name": b["name"], "long": b["long"], "short": b["short"], "byaw": b["yaw"], "h": b["h"],
                "off": b["off"]})


def district(x, y):
    d_plaza = math.hypot(x - HALL[0], y - (HALL[1] - 60))
    d_coast = coast_line.distance(Point(x, y)) if not bay_poly.contains(Point(x, y)) else 0
    if d_coast < 140:
        return "waterfront"
    if d_plaza < 430:
        return "core"
    if d_plaza < 760:
        return "mid"
    return "low"


TIERS = {"core": [(100, 999), (50, 100), (0, 50)],
         "mid": [(35, 160), (0, 35)],
         "low": [(0, 40), (40, 60)],
         "waterfront": [(0, 40), (40, 60)]}


def kit_for(dist):
    """tallest fitting tier first: shuffled within a tier"""
    pool = []
    for lo, hi in TIERS[dist]:
        t = [k for k in KIT if lo <= k["h"] < hi]
        rng.shuffle(t)
        pool += t
    return pool


GAP = {"core": (0.0, 1.0), "mid": (0.0, 1.0), "low": (1.0, 3.0), "waterfront": (1.5, 4.0)}
SETBACK = {"core": (0.0, 1.5), "mid": (0.5, 3.0), "low": (1.0, 3.0), "waterfront": (1.0, 3.0)}
MAX_STEP = 3.0   # ground difference under one footprint (m)

placed = []      # footprint polygons
buildings = []


def footprint(p0, ux, uy, s, w, sb, d):
    nx, ny = -uy, ux   # inward normal (exterior ring is counter-clockwise)
    ax, ay = p0[0] + ux * s + nx * sb, p0[1] + uy * s + ny * sb
    return Polygon([(ax, ay), (ax + ux * w, ay + uy * w), (ax + ux * w + nx * d, ay + uy * w + ny * d),
                    (ax + nx * d, ay + ny * d)])


def try_place(face_p, p0, ux, uy, s, dist, edge_len):
    pool = kit_for(dist)
    sb = rng.uniform(*SETBACK[dist])
    tried = set()
    for k in pool:
        if k["name"] in tried:
            continue
        tried.add(k["name"])
        # long side on the street first; small row houses only that way
        for along_long in (True, False):
            w, d = (k["long"], k["short"]) if along_long else (k["short"], k["long"])
            if s + w > edge_len + 2.0:
                continue
            fp = footprint(p0, ux, uy, s, w, sb, d)
            if not face_p.contains(fp):
                continue
            if any(fp.intersects(q) for q in placed_near(fp)):
                continue
            z0, z1 = ground_range(fp)
            if z1 - z0 > MAX_STEP:
                continue
            theta = math.degrees(math.atan2(uy, ux))
            yaw = theta + k["byaw"] + (0 if along_long else 90) + (180 if rng.random() < 0.5 else 0)
            c = fp.centroid
            r = math.radians(yaw)
            ox, oy = k["off"]
            ax = c.x - (ox * math.cos(r) - oy * math.sin(r))
            ay = c.y - (ox * math.sin(r) + oy * math.cos(r))
            buildings.append({"name": k["name"], "tpl": k["tpl"], "ground_tpl": k["ground_tpl"],
                              "x": round(ax, 2), "y": round(ay, 2), "z": round(z0, 2),
                              "yaw": round(((yaw + 180) % 360) - 180, 2), "h": k["h"], "district": dist,
                              "w": w, "d": d, "fp": [list(map(lambda v: round(v, 2), pt)) for pt in fp.exterior.coords[:-1]]})
            placed.append(fp.buffer(-0.05))
            return w
    return 0.0


GRID = {}


def placed_near(fp):
    return [q for q in placed if q.bounds[0] < fp.bounds[2] and q.bounds[2] > fp.bounds[0]
            and q.bounds[1] < fp.bounds[3] and q.bounds[3] > fp.bounds[1]]


from shapely.geometry.polygon import orient

for f in sorted(buildable, key=lambda f: -f.area):
    f = orient(f.simplify(0.8), 1.0)
    fp_ = prep(f.buffer(0.02))
    ring = list(f.exterior.coords)
    for i in range(len(ring) - 1):
        p0, p1 = ring[i], ring[i + 1]
        L = math.dist(p0, p1)
        if L < 10:
            continue
        mid = ((p0[0] + p1[0]) / 2, (p0[1] + p1[1]) / 2)
        if not corr_edge.contains(Point(mid)):
            continue  # not a street frontage (park, water, plaza side)
        ux, uy = (p1[0] - p0[0]) / L, (p1[1] - p0[1]) / L
        dist = district(*mid)
        s = 0.0
        while s < L - 8:
            w = try_place(fp_, p0, ux, uy, s, dist, L)
            if w:
                s += w + rng.uniform(*GAP[dist])
            else:
                s += 3.0

print("buildings", len(buildings), {d: sum(1 for b in buildings if b["district"] == d) for d in GAP})

# ------------------------------------------------------------ planting
TREES = ["/Game/Nanite_Plants_Sample_Collection/Geometries/SM_3DGardenPlants_Acer_buergerianum_01_003_Free.SM_3DGardenPlants_Acer_buergerianum_01_003_Free",
         "/Game/Nanite_Plants_Sample_Collection/Geometries/SM_3DGardenPlants_Acer_buergerianum_02_002_Free.SM_3DGardenPlants_Acer_buergerianum_02_002_Free"]
SHRUBS = ["/Game/Nanite_Plants_Sample_Collection/Geometries/SM_Abelia_x_grandiflora_Nanite_Free_Sample.SM_Abelia_x_grandiflora_Nanite_Free_Sample"]
blocked = unary_union([corridor, water_all.buffer(3), unary_union(placed).buffer(3), ph_area])
plant_area = unary_union([green, plaza.difference(plaza.buffer(-12))]).difference(blocked)
pa = prep(plant_area)


def scatter(area, spacing, n_max):
    x0, y0, x1, y1 = area.bounds
    pts = []
    occ = {}
    cell = spacing / math.sqrt(2)
    tries = int(area.area / (spacing * spacing) * 4)
    for _ in range(tries):
        x, y = rng.uniform(x0, x1), rng.uniform(y0, y1)
        if not pa.contains(Point(x, y)):
            continue
        cx, cy = int(x // cell), int(y // cell)
        ok = True
        for dx in (-2, -1, 0, 1, 2):
            for dy in (-2, -1, 0, 1, 2):
                q = occ.get((cx + dx, cy + dy))
                if q and math.dist(q, (x, y)) < spacing:
                    ok = False
        if ok:
            occ[(cx, cy)] = (x, y)
            pts.append((x, y))
            if len(pts) >= n_max:
                break
    return pts


trees = [{"mesh": rng.choice(TREES), "x": round(x, 2), "y": round(y, 2), "z": round(gz(x, y) - 0.1, 2),
          "yaw": round(rng.uniform(0, 360), 1), "s": round(rng.uniform(2.6, 3.8), 2)}
         for x, y in scatter(plant_area, 9.0, 9000)]
shrubs = [{"mesh": rng.choice(SHRUBS), "x": round(x, 2), "y": round(y, 2), "z": round(gz(x, y) - 0.05, 2),
           "yaw": round(rng.uniform(0, 360), 1), "s": round(rng.uniform(0.8, 1.4), 2)}
          for x, y in scatter(plant_area, 6.0, 9000)]
print("trees", len(trees), "shrubs", len(shrubs))

# ------------------------------------------------------------ street lights
walk = corridor.difference(road_area.buffer(0.4))
wp = prep(walk)
jun = [Point(*j["center"]) for j in roads["junctions"]]
lamps = []
lamp_pts = []
for r in roads["roads"]:
    pts = r.get("dense") or [p + [0] for p in r["points"]]
    line = LineString([(p[0], p[1]) for p in pts])
    if line.length < 20:
        continue
    zs = [p[2] for p in pts]
    off = r["width"] / 2 + 1.0
    side = 1
    s = 12.0
    while s < line.length - 12:
        a, b = line.interpolate(s), line.interpolate(min(s + 1, line.length))
        dx, dy = b.x - a.x, b.y - a.y
        l = math.hypot(dx, dy) or 1
        nx, ny = -dy / l * side, dx / l * side
        x, y = a.x + nx * off, a.y + ny * off
        if wp.contains(Point(x, y)) and all(j.distance(Point(x, y)) > 14 for j in jun) \
                and all(math.dist(q, (x, y)) > 18 for q in lamp_pts[-40:]):
            i = min(int(s / max(line.length, 1) * (len(zs) - 1)), len(zs) - 1)
            yaw = math.degrees(math.atan2(-ny, -nx))   # arm towards the road
            lamps.append({"x": round(x, 2), "y": round(y, 2), "z": round(zs[i] + 0.15, 2), "yaw": round(yaw, 1)})
            lamp_pts.append((x, y))
        side = -side
        s += 22.0
print("lamps", len(lamps))

plan = {"source": SRC, "buildings": buildings, "trees": trees, "shrubs": shrubs, "lamps": lamps,
        "placeholders": placeholders, "plaza": [list(map(lambda v: round(v, 2), p)) for p in plaza.exterior.coords],
        "lakes": [{"poly": w["poly"], "z": w["z"]} for w in lakes],
        "pools": [{"poly": w["poly"], "z": w["z"]} for w in lay["waters"] if w["kind"] == "pool"],
        "bay": {"coast": coast, "z": bay["z"]},
        "bounds": [OX, OY, OX + N - 1, OY + N - 1]}
json.dump(plan, open(os.path.join(DST, "city_plan.json"), "w"))

# ------------------------------------------------------------ check picture
try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, ax = plt.subplots(figsize=(14, 14))
    def fill(g, **kw):
        for p in getattr(g, "geoms", [g]):
            if p.geom_type == "Polygon":
                ax.fill(*p.exterior.xy, **kw)
    pass
    ax.set_facecolor("#666")
    fill(unary_union(faces), color="#d9d4c7")
    fill(green.intersection(MAP).difference(corridor), color="#a6d49f")
    fill(water_all.intersection(MAP), color="#7fb2e5")
    fill(plaza, color="#e8d9b0")
    col = {"core": "#b03a2e", "mid": "#e67e22", "low": "#2e86c1", "waterfront": "#17a589"}
    for b in buildings:
        ax.fill(*zip(*b["fp"]), color=col[b["district"]], ec="k", lw=0.3)
    fill(ph_area, color="#8e44ad")
    ax.scatter([t["x"] for t in trees], [t["y"] for t in trees], s=0.3, c="#145a32")
    ax.scatter([l["x"] for l in lamps], [l["y"] for l in lamps], s=0.3, c="y")
    ax.set_aspect("equal"); ax.invert_yaxis()
    ax.set_title("L_AtlasPCG plan: %d buildings (red core, orange mid, blue low, teal waterfront), %d trees, %d lamps"
                 % (len(buildings), len(trees), len(lamps)))
    fig.savefig(os.path.join(DST, "plan.png"), dpi=90, bbox_inches="tight")
except ImportError:
    pass
print("wrote", DST)

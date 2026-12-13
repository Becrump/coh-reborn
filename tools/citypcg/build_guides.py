"""Loose-Atlas anchors for Epic's City Sample PCG graphs (offline, no Unreal needed).

    python build_guides.py [seed_v2.json] [guides.json]

Takes only the anchors of the v2 seed (tools/pcgtest/gen_seed_v2.py): land vs sea/inlet, the plaza
with the two landmark placeholders, lakes, parks, islands, landmark pads, the Core height band and
four main avenues. Everything else (street grid, lots, buildings) is left to Epic's graphs.
Coordinates: UE metres in the one-world frame (X = game x, Y = -game z), same as the v2 plan.

guides.json -> s02_guides.py turns them into the demo's guide splines (tags City, HighRise,
Arteries, LandmarkPark, LAKE, FOREST_EXCLUSION) plus our own Water / Park / LandmarkPad zones."""
import json
import os
import sys

from shapely.geometry import LineString, Polygon, box, mapping
from shapely.ops import unary_union

SEED = sys.argv[1] if len(sys.argv) > 1 else r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\pcgtest\v2\seed_v2.json"
OUT = sys.argv[2] if len(sys.argv) > 2 else r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg\guides.json"
P = json.load(open(SEED))
X0, Y0, X1, Y1 = P["extent_m"]
ext = box(X0, Y0, X1, Y1)
sea = Polygon(P["sea"]["poly"]).buffer(0)
lakes = [Polygon(l["poly"]).buffer(0) for l in P["lakes"]]


def ring(poly, tol=6.0):
    poly = poly.simplify(tol)
    if poly.geom_type == "MultiPolygon":
        poly = max(poly.geoms, key=lambda g: g.area)
    pts = [list(map(lambda v: round(v, 1), p)) for p in poly.exterior.coords[:-1]]
    return pts


zones = {z["name"]: z for z in P["zones"]}
land = ext.difference(sea.buffer(30))            # 30 m waterfront strip stays outside the city shape
core = unary_union([Polygon(z["pts"]) for z in P["zones"] if z["type"] == "City" and z["band"] == "Core"]).buffer(-10)
mid = unary_union([Polygon(z["pts"]) for z in P["zones"] if z["type"] == "City" and z["band"] == "MidRise"])
plaza = Polygon(zones["Atlas_Plaza"]["pts"])
pads = [Polygon(zones[n]["pts"]) for n in zones if n.startswith("LandmarkPad_")]
parks = {n: Polygon(zones[n]["pts"]) for n in ("Lake_Park", "West_Park")}
islands = [Polygon(i) for i in P["islands"]]
arteries = [r for r in P["roads"] if r["name"] in ("Paragon_Ave", "Atlas_Ave", "Coastal_Boulevard", "Harbor_Diagonal")]
terr = box(X0 - 400, Y0 - 400, X1, Y1).difference(sea.buffer(-10))
terr = unary_union([terr] + [i.buffer(10) for i in islands])
G = {
    "frame": "UE metres, one-world frame (X = game x, Y = -game z); same as tools/pcgtest v2",
    "extent_m": P["extent_m"],
    "city": ring(land, 8),
    "highrise": [ring(g, 8) for g in getattr(core, "geoms", [core]) if g.area > 5000],
    "midrise": [ring(g, 8) for g in getattr(mid, "geoms", [mid]) if g.area > 5000],
    "arteries": [{"name": r["name"], "pts": r["pts"]} for r in arteries],
    "landmark_parks": [{"name": "Atlas_Plaza", "pts": ring(plaza, 1)}] + [{"name": "LandmarkPad_%d" % (i + 1), "pts": ring(p, 1)} for i, p in enumerate(pads)],
    "parks": [{"name": n, "pts": ring(p, 3)} for n, p in parks.items()] + [{"name": "Island_%d" % (i + 1), "pts": ring(p, 3)} for i, p in enumerate(islands)],
    "lakes": [{"name": "Lake_%d" % (i + 1), "pts": ring(l, 1.5), "z": P["lakes"][i]["z"]} for i, l in enumerate(lakes)],
    "sea": ring(sea, 4),
    # terrain outline(s) for Epic's TerrainShaping spline: land runs on past the west/south edges
    # (neighbour zones come later) and stops 10 m into the sea; islands get their own outline
    "terrain": [ring(g, 4) for g in sorted(getattr(terr, "geoms", [terr]), key=lambda g: -g.area) if g.area > 2000 and len(ring(g, 4)) > 3],
    "bridges": [{"name": r["name"], "pts": r["pts"]} for r in P["roads"] if r["name"].lower().startswith("bridge")],
    "placeholders": P["placeholders"],
    "stubs": [{"name": r["name"], "end": r["pts"][-1]} for r in P["roads"] if r.get("edge") or r.get("stub")],
}
os.makedirs(os.path.dirname(OUT), exist_ok=True)
json.dump(G, open(OUT, "w"), indent=1)
print("city pts", len(G["city"]), "highrise", len(G["highrise"]), "arteries", len(G["arteries"]), "parks", len(G["parks"]),
      "landmark parks", len(G["landmark_parks"]), "lakes", len(G["lakes"]), "land km2 %.2f" % (land.area / 1e6))

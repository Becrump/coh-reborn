"""Full Atlas street plan (UE metres, frame of guides.json: +X = map west, +Y = map north).
core  : the original Atlas Park streets (C:\\Users\\rtcru\\CoHReborn\\out\\atlas_reborn\\roads.json, traced from the
        zone geometry), kept only where they lie on road pixels of the game's own map (RV_Atlas_Map01),
        clipped to the old zone rectangle
ring  : an avenue where the War Wall stood (zone rectangle, rounded corners)
outer : the v2 regular grid (110 m blocks) outside the old zone, the coastal boulevard on the bay, the two
        inlet bridge stubs; the sea/coast/islands are the v2 ones
writes exports/citypcg/plan3/atlas_streets.json and plan3/atlas_streets_plan.png"""
import json, math, os
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from shapely.geometry import LineString, MultiLineString, Point, Polygon, box, mapping, shape
from shapely.ops import linemerge, polygonize, unary_union, snap

OUT = r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg\plan3"
ROADS = r"C:\Users\rtcru\CoHReborn\out\atlas_reborn\roads.json"
RV = r"C:\Users\rtcru\CoHReborn\out\atlas_park\textures\RV_Atlas_Map01.png"
SEED = r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\pcgtest\v2\seed_v2.json"
GUIDES = r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg\guides.json"
CORE = (-545.0, -317.0, 863.0, 746.0)
FR = (30, 93, 482, 432)
os.makedirs(OUT, exist_ok=True)
seed = json.load(open(SEED)); G = json.load(open(GUIDES))
X0, Y0, X1, Y1 = seed["bounds"]
islands = [Polygon(p).buffer(0) for p in seed.get("islands", [])]
sea = Polygon(seed["sea"]["poly"]).buffer(0).difference(unary_union(islands))
land = box(X0, Y0, X1, Y1).difference(sea)
core = box(*CORE)

# ---- core: hand-drawn over the original overhead (core_streets.py); main runs extended to the old wall line
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from core_streets import CORE_STREETS
EXTEND = {"West_Ave", "West_Outer_Ave", "Lake_East_St", "East_Mid_St", "East_Outer_Ave", "Paragon_Ave_S",
          "North_Ave", "North_Mid_St", "South_Ave", "South_Edge_Ave", "West_Edge_St"}
inner = box(*CORE).buffer(-2)
def to_wall(pts):
    (x0, y0), (x1, y1) = pts[0], pts[-1]
    out = list(pts)
    for end, (ax, ay), (bx, by) in ((0, (x1, y1), (x0, y0)), (1, (x0, y0), (x1, y1))):
        dx, dy = bx - ax, by - ay; n = math.hypot(dx, dy); dx, dy = dx / n, dy / n
        far = LineString([(bx, by), (bx + dx * 3000, by + dy * 3000)])
        hit = far.intersection(box(*CORE).exterior)
        if hit.is_empty: continue
        hp = min(getattr(hit, "geoms", [hit]), key=lambda g: g.distance(Point(bx, by)))
        if end == 0: out.insert(0, (hp.x, hp.y))
        else: out.append((hp.x, hp.y))
    return out
core_lines = []
for nm, kind, pts in CORE_STREETS:
    p = to_wall(pts) if nm in EXTEND else pts
    core_lines.append((LineString(p), "avenue" if kind == "Avenue" else "street"))

# ---- ring where the War Wall stood
ring = box(*CORE).buffer(-30, join_style=2).buffer(30, join_style=1).exterior
ring = LineString(ring.coords)

# ---- outer grid from v2, outside the old zone
outer = []
for r in seed["roads"]:
    if r["name"] in ("Plaza_Ring", "Harbor_Diagonal"):
        continue
    L = LineString(r["pts"]).difference(core.buffer(2))
    for part in getattr(L, "geoms", [L]):
        if part.geom_type == "LineString" and part.length > 30:
            outer.append((part, "avenue" if r["kind"] == "Avenue" else "street", r["name"]))

# ---- merge, snap ends onto the network, drop tiny bits
allg = [l for l, _ in core_lines] + [ring] + [l for l, _, _ in outer]
net = unary_union(allg)
def extend_ends(line, net, tol=16.0):
    cs = list(line.coords)
    for end in (0, -1):
        p = Point(cs[end]); other = net.difference(line.buffer(0.5))
        if other.is_empty: continue
        d = p.distance(other)
        if 0.5 < d <= tol:
            q = other.interpolate(other.project(p)) if other.geom_type == "LineString" else min(
                (g.interpolate(g.project(p)) for g in getattr(other, "geoms", [other])), key=lambda z: z.distance(p))
            if end == 0: cs.insert(0, (q.x, q.y))
            else: cs.append((q.x, q.y))
    return LineString(cs)
streets = []
for i, (l, cls) in enumerate(core_lines):
    streets.append({"name": "Core_%03d" % i, "kind": "Avenue" if cls == "avenue" else "Street", "width": 16.0, "pts": list(extend_ends(l, net).coords)})
streets.append({"name": "WarWall_Boulevard", "kind": "Avenue", "width": 24.0, "pts": list(ring.coords)})
for i, (l, cls, nm) in enumerate(outer):
    streets.append({"name": "%s_%d" % (nm, i), "kind": "Avenue" if cls == "avenue" else "Street", "width": 24.0 if cls == "avenue" else 16.0,
                    "pts": list(extend_ends(l, net).coords)})
for s in streets:
    s["pts"] = [[round(x, 1), round(y, 1)] for x, y in LineString(s["pts"]).simplify(1.5).coords]

# ---- blocks: the land the streets enclose
lines = unary_union([LineString(s["pts"]) for s in streets])
blocks = [p for p in polygonize(lines) if p.area > 400]
road_area = unary_union([LineString(s["pts"]).buffer(s["width"] / 2 + 3, cap_style=2) for s in streets])
blocks = [b.difference(road_area).intersection(land) for b in blocks]
blocks = [b for b in blocks if not b.is_empty and b.area > 300]
areas = sorted(b.area for b in blocks)
plaza = box(-134, -101, 203, 395)
anchors = {"statue": G["placeholders"][0], "hall": G["placeholders"][1]}
json.dump({"frame": G["frame"], "streets": streets, "core": CORE, "plaza_block": list(plaza.bounds),
           "blocks": [list(map(list, b.exterior.coords)) if b.geom_type == "Polygon" else [list(map(list, g.exterior.coords)) for g in b.geoms] for b in blocks],
           "lakes": G["lakes"], "parks": G["parks"], "pads": G["landmark_parks"][1:], "placeholders": G["placeholders"]},
          open(os.path.join(OUT, "atlas_streets.json"), "w"))
km = sum(LineString(s["pts"]).length for s in streets) / 1000
print("streets", len(streets), "km %.1f" % km, "core", len(core_lines), "outer", len(outer), "blocks", len(blocks),
      "block m2 median %.0f p10 %.0f p90 %.0f" % (areas[len(areas) // 2], areas[len(areas) // 10], areas[9 * len(areas) // 10]))

# ---- plan image: left = game map + our core streets; right = full plan. map frame: +X left, +Y up
def font(sz):
    for f in ("arialbd.ttf", "arial.ttf"):
        try: return ImageFont.truetype(f, sz)
        except OSError: pass
    return ImageFont.load_default()
S1 = 0.62
W1, H1 = int((CORE[2] - CORE[0]) * S1), int((CORE[3] - CORE[1]) * S1)
# true overhead render of the original zone geometry: 0.5 m/px, blender x -870..1182, y -1064..636,
# UE X = bx, UE Y = -by; image top = by 636. Flipped left-right into map orientation (+X left).
top = Image.open(r"C:\Users\rtcru\CoHReborn\out\atlas_reborn\guide\color_top.png").convert("RGB")
def tp(x, y): return ((x + 870) / 0.5, (636 + y) / 0.5)
c0, r0 = tp(CORE[0], CORE[1]); c1, r1 = tp(CORE[2], CORE[3])
left = top.crop((int(c0), int(min(r0, r1)), int(c1), int(max(r0, r1)))).transpose(Image.FLIP_LEFT_RIGHT).resize((W1, H1), Image.LANCZOS)
d1 = ImageDraw.Draw(left)
def P(x, y, fr, s): return ((fr[2] - x) * s, (fr[3] - y) * s)
for st in streets:
    pts = [P(x, y, CORE, S1) for x, y in st["pts"]]
    d1.line(pts, fill=(255, 60, 200) if st["kind"] == "Avenue" else (255, 230, 40), width=3)
S2 = 0.36
FULL = (X0, Y0, X1, Y1)
W2, H2 = int((X1 - X0) * S2), int((Y1 - Y0) * S2)
right = Image.new("RGB", (W2, H2), (205, 200, 186))
d2 = ImageDraw.Draw(right)
def poly(g, fill, outline=None):
    for p in getattr(g, "geoms", [g]):
        if p.geom_type == "Polygon":
            d2.polygon([P(x, y, FULL, S2) for x, y in p.exterior.coords], fill=fill, outline=outline)
poly(sea, (92, 140, 180))
for isl in islands: poly(isl, (150, 180, 120))
for b in blocks: poly(b, (176, 172, 160))
poly(plaza.intersection(land), (226, 218, 190))
for p in G["parks"]:
    if p["name"] in ("Lake_Park", "West_Park"): poly(Polygon(p["pts"]), (130, 170, 110))
for p in G["lakes"]: poly(Polygon(p["pts"]), (92, 140, 180))
for st in streets:
    d2.line([P(x, y, FULL, S2) for x, y in st["pts"]], fill=(60, 60, 66), width=max(2, int(st["width"] * S2)))
cb = [P(CORE[0], CORE[1], FULL, S2), P(CORE[2], CORE[3], FULL, S2)]
d2.rectangle([min(cb[0][0], cb[1][0]), min(cb[0][1], cb[1][1]), max(cb[0][0], cb[1][0]), max(cb[0][1], cb[1][1])], outline=(230, 120, 0), width=2)
for ph, col in ((G["placeholders"][0], (0, 200, 255)), (G["placeholders"][1], (0, 200, 255))):
    x, y = P(ph["x"], ph["y"], FULL, S2); d2.ellipse((x - 5, y - 5, x + 5, y + 5), fill=col)
PAD, TOP = 20, 60
img = Image.new("RGB", (PAD * 3 + W1 + W2, TOP + max(H1, H2) + PAD), (16, 20, 24))
img.paste(left, (PAD, TOP)); img.paste(right, (PAD * 2 + W1, TOP))
d = ImageDraw.Draw(img)
d.text((PAD, 16), "Original Atlas map + our drawn streets (pink avenues, yellow streets)", fill=(235, 235, 235), font=font(20))
d.text((PAD * 2 + W1, 16), "Full plan: old zone (orange box), ring where the War Wall was, grid beyond, bay N/E", fill=(235, 235, 235), font=font(20))
img.save(os.path.join(OUT, "atlas_streets_plan.png"))
print(os.path.join(OUT, "atlas_streets_plan.png"), img.size)

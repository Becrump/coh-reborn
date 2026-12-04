"""Atlas Park at double scale (Robert 2026-12-04: the original was shrunk for old tech; use it as the general
layout, 2x linear, and fill the room with real-city detail).
- main network = the hand-drawn Atlas streets (core_streets.py) scaled 2x about the plaza centre; they keep
  their role as boulevards (old avenues 32 m, old streets 24 m)
- the old War Wall line (zone rectangle, 2x) becomes a ring boulevard
- every block bigger than ~170 m gets secondary streets (16 m) about every 115 m: real-city blocks
- outside the ring: a band of 115 m grid, a waterfront boulevard, the bay to the north and east with islands
- plaza block, lake park and the other parks keep their (scaled) places; their inside is free design
UE metres, guides frame (+X = map west, +Y = map north). Standalone: neighbour zones would shift.
writes exports/citypcg/plan4/atlas2x.json + atlas2x_overlay.png + atlas2x_plan.png"""
import json, math, os, sys
from PIL import Image, ImageDraw, ImageFont
from shapely.affinity import scale as sscale
from shapely.geometry import LineString, Point, Polygon, box
from shapely.ops import polygonize, unary_union
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from core_streets import CORE_STREETS
OUT = r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg\plan4"
os.makedirs(OUT, exist_ok=True)
K = 2.0
C = (40.0, 145.0)                                  # plaza centre: the scaling origin
CORE1 = (-545.0, -317.0, 863.0, 746.0)             # old zone rectangle (1x)
def S(x, y): return (C[0] + (x - C[0]) * K, C[1] + (y - C[1]) * K)
CORE = S(CORE1[0], CORE1[1]) + S(CORE1[2], CORE1[3])
BAND = 360.0                                       # outer city band beyond the old wall
X0, Y0 = CORE[0] - BAND, CORE[1] - BAND            # map east (-X) and south (-Y) ... see sea below
X1, Y1 = CORE[2] + BAND, CORE[3] + BAND
# bay: north (+Y) and east (-X) beyond the outer band; a wavy shore; two islands
shore = [(X1 + 50, Y1 - 40), (1500, Y1 - 10), (1000, Y1 + 20), (500, Y1 - 30), (0, Y1 - 60), (-500, Y1 - 120),
         (-900, Y1 - 210), (X0 + 120, Y1 - 330), (X0 + 40, 900), (X0 - 10, 400), (X0 + 30, -100), (X0 - 20, -600), (X0 - 20, Y0 - 50)]
sea = Polygon(shore + [(X0 - 900, Y0 - 50), (X0 - 900, Y1 + 900), (X1 + 50, Y1 + 900)]).buffer(0)
islands = [Point(-900, Y1 + 330).buffer(130).union(Point(-760, Y1 + 400).buffer(90)), Point(200, Y1 + 420).buffer(85),
           Point(X0 - 380, 300).buffer(110)]
sea = sea.difference(unary_union(islands))
land = box(X0 - 200, Y0, X1, Y1 + 200).difference(sea).buffer(-1).buffer(1)

AVE, ST, SEC = 32.0, 24.0, 16.0
streets = []
def add(name, kind, w, line):
    g = line.intersection(land.buffer(-6))
    for i, part in enumerate(getattr(g, "geoms", [g])):
        if part.geom_type == "LineString" and part.length > 25:
            streets.append({"name": name if i == 0 else "%s_%d" % (name, i), "kind": kind, "width": w,
                            "pts": [[round(x, 1), round(y, 1)] for x, y in part.coords]})

# main network (2x), main runs out to the ring
EXTEND = {"West_Ave", "West_Outer_Ave", "Lake_East_St", "East_Mid_St", "East_Outer_Ave", "Paragon_Ave_S",
          "North_Ave", "North_Mid_St", "South_Ave", "South_Edge_Ave", "West_Edge_St"}
ringbox = box(*CORE)
def to_wall(p):
    out = list(p)
    for end in (0, 1):
        (ax, ay), (bx, by) = (p[-1], p[0]) if end == 0 else (p[0], p[-1])
        dx, dy = bx - ax, by - ay; n = math.hypot(dx, dy); dx, dy = dx / n, dy / n
        hit = LineString([(bx, by), (bx + dx * 5000, by + dy * 5000)]).intersection(ringbox.exterior)
        if hit.is_empty: continue
        hp = min(getattr(hit, "geoms", [hit]), key=lambda g: g.distance(Point(bx, by)))
        if end == 0: out.insert(0, (hp.x, hp.y))
        else: out.append((hp.x, hp.y))
    return out
for nm, kind, pts in CORE_STREETS:
    p = [S(x, y) for x, y in pts]
    add(nm, "Avenue", AVE if kind == "Avenue" else ST, LineString(to_wall(p) if nm in EXTEND else p))
ring = LineString(list(box(*CORE).buffer(-60, join_style=2).buffer(60, join_style=1).exterior.coords))
add("WarWall_Ring", "Avenue", AVE, ring)
# Paragon Ave and Atlas Ave carry on through the outer band (to the edge / the bay)
add("Paragon_Ave_Out", "Avenue", AVE, LineString([(C[0], CORE[1]), (C[0], Y0)]))
add("Atlas_Ave_West", "Avenue", AVE, LineString([(CORE[2], S(0, -93)[1]), (X1, S(0, -93)[1])]))
# waterfront boulevard ~70 m inland of the shore
wf = LineString(shore[1:-1]).parallel_offset(70, "left", join_style=2)
wf = max(getattr(wf, "geoms", [wf]), key=lambda g: g.length).simplify(8)
add("Waterfront_Blvd", "Avenue", AVE, wf)

# parks / plaza / lakes (1x shapes from the overhead, scaled)
def SP(b): return box(*S(b[0], b[1]), *S(b[2], b[3]))
plaza = SP((-140, 20, 217, 380)).buffer(-AVE / 2 - 4, join_style=2)
lake_park = SP((217, 147, 369, 380)).buffer(-ST / 2 - 4, join_style=2)
lake = Polygon([S(x, y) for x, y in [(410, 300), (330, 310), (290, 280), (280, 220), (300, 185), (360, 180), (400, 200), (420, 250)]])
# real city parks (Robert: proper parks, not little lawns); positions from the Atlas layout, insides free
parks = {"Atlas_Plaza": plaza, "Lake_Park": lake_park,
         "North_Park": SP((330, 600, 640, 746)).buffer(-ST / 2 - 4, join_style=2),
         "South_Park": SP((0, -317, 200, -185)).buffer(-ST / 2 - 4, join_style=2),
         "Bay_Park": SP((-545, 520, -400, 746)).buffer(-ST / 2 - 4, join_style=2)}
promenade = land.intersection(LineString(shore[1:-1]).buffer(55)).buffer(-1)
parks["Waterfront_Promenade"] = max(getattr(promenade, "geoms", [promenade]), key=lambda g: g.area)
nobuild = unary_union(list(parks.values()))

# secondary streets: split big blocks about every 115 m (axis-aligned; blocks are near-rectangular)
def secondary(lines, spacing=115.0, minside=170.0, tag="Sec"):
    net = unary_union(lines)
    blocks = [b for b in polygonize(net) if b.area > 2000]
    n = 0
    for b in blocks:
        if b.intersection(nobuild).area > 0.4 * b.area or b.intersection(land).area < 0.5 * b.area:
            continue
        x0, y0, x1, y1 = b.bounds
        for axis, lo, hi in (("x", x0, x1), ("y", y0, y1)):
            span = hi - lo
            if span < minside: continue
            k = max(2, round(span / spacing))
            for i in range(1, k):
                v = lo + span * i / k
                L = LineString([(v, y0 - 5), (v, y1 + 5)]) if axis == "x" else LineString([(x0 - 5, v), (x1 + 5, v)])
                seg = L.intersection(b.buffer(-1)).difference(nobuild.buffer(4))
                for part in getattr(seg, "geoms", [seg]):
                    if part.geom_type == "LineString" and part.length > 40:
                        n += 1
                        add("%s_%03d" % (tag, n), "Street", SEC, LineString([part.coords[0], part.coords[-1]]).buffer(0).boundary.envelope.exterior if False else part)
    return n
main_lines = [LineString(s["pts"]) for s in streets]
n_in = secondary(main_lines + [ring], tag="Sec")
parks_cut = unary_union([v for k, v in parks.items() if k not in ("Atlas_Plaza", "Waterfront_Promenade")]).buffer(2)
kept = []
for s_ in streets:
    g = LineString(s_["pts"]).difference(parks_cut)
    for i, part in enumerate(getattr(g, "geoms", [g])):
        if part.geom_type == "LineString" and part.length > 30:
            kept.append(dict(s_, name=s_["name"] if i == 0 else "%s_p%d" % (s_["name"], i), pts=[[round(x, 1), round(y, 1)] for x, y in part.coords]))
streets[:] = kept
# outer band grid (outside the ring, inside the land and the waterfront boulevard)
outer = []
for x in [CORE[2] + 115 * i for i in range(1, 4)] + [CORE[0] - 115 * i for i in range(1, 3)]:
    outer.append(LineString([(x, Y0), (x, Y1 + 200)]))
for y in [CORE[1] - 115 * i for i in range(1, 4)] + [CORE[3] + 115 * i for i in range(1, 3)]:
    outer.append(LineString([(X0 - 200, y), (X1, y)]))
for i, L in enumerate(outer):
    add("Outer_%02d" % i, "Street", ST, L.difference(ringbox.buffer(1)).difference(parks_cut))
lines = unary_union([LineString(s["pts"]) for s in streets])
blocks = [b for b in polygonize(lines) if b.area > 600]
road_area = unary_union([LineString(s["pts"]).buffer(s["width"] / 2 + 3, cap_style=2) for s in streets])
city_blocks = []
for b in blocks:
    g = b.difference(road_area).intersection(land).difference(nobuild)
    for p in getattr(g, "geoms", [g]):
        if p.geom_type == "Polygon" and p.area > 400: city_blocks.append(p)
areas = sorted(p.area for p in city_blocks)
hall, statue = S(38.69, 201.26), S(40.17, 95.39)
city = land.intersection(box(X0 - 200, Y0, X1, Y1 + 200))
plan = {"frame": "UE metres, guides frame (+X = map west, +Y = map north), Atlas 2x about the plaza centre", "scale": K,
        "extent_m": [round(v) for v in city.bounds], "old_zone_2x": [round(v) for v in CORE],
        "streets": streets, "city": [list(map(list, max(getattr(city, "geoms", [city]), key=lambda g: g.area).exterior.coords))],
        "sea": [list(map(list, g.exterior.coords)) for g in getattr(sea, "geoms", [sea])],
        "islands": [list(map(list, g.exterior.coords)) for g in islands],
        "parks": {k: list(map(list, v.exterior.coords)) for k, v in parks.items()},
        "lakes": [list(map(list, lake.exterior.coords))],
        "placeholders": [{"name": "PH_AtlasStatue", "x": round(statue[0], 1), "y": round(statue[1], 1), "shape": "round", "diameter": 40.0},
                         {"name": "PH_ParagonHall", "x": round(hall[0], 1), "y": round(hall[1], 1), "shape": "box", "size": [130.0, 90.0]}],
        "blocks": [list(map(list, p.exterior.coords)) for p in city_blocks]}
json.dump(plan, open(os.path.join(OUT, "atlas2x.json"), "w"))
ex = city.bounds
print("extent %.0f x %.0f m; streets %d (%.1f km, %d secondary); city blocks %d, block m2 median %.0f p10 %.0f p90 %.0f" % (
    ex[2] - ex[0], ex[3] - ex[1], len(streets), sum(LineString(s["pts"]).length for s in streets) / 1000, n_in,
    len(city_blocks), areas[len(areas) // 2], areas[len(areas) // 10], areas[9 * len(areas) // 10]))

# ---------- images (map orientation: +X left, +Y up)
def font(sz):
    for f in ("arialbd.ttf", "arial.ttf"):
        try: return ImageFont.truetype(f, sz)
        except OSError: pass
    return ImageFont.load_default()
FULL = (min(ex[0], X0 - 200), Y0 - 60, X1 + 60, max(ex[3], Y1 + 600))
def draw_plan(sc, under=None):
    W, H = int((FULL[2] - FULL[0]) * sc), int((FULL[3] - FULL[1]) * sc)
    im = Image.new("RGB", (W, H), (205, 200, 186)) if under is None else under
    d = ImageDraw.Draw(im, "RGBA")
    P = lambda x, y: ((FULL[2] - x) * sc, (FULL[3] - y) * sc)
    def poly(g, fill, outline=None):
        for p in getattr(g, "geoms", [g]):
            if p.geom_type == "Polygon": d.polygon([P(x, y) for x, y in p.exterior.coords], fill=fill, outline=outline)
    if under is None:
        poly(sea, (92, 140, 180)); [poly(i, (150, 180, 120)) for i in islands]
        for b in city_blocks: poly(b, (178, 172, 160))
        poly(plaza, (230, 220, 190)); [poly(v, (130, 170, 110)) for k, v in parks.items() if k != "Atlas_Plaza"]
        poly(lake, (92, 140, 180))
    for s in streets:
        col = (60, 60, 66, 255) if under is None else ((255, 60, 200, 230) if s["width"] >= ST else (255, 230, 40, 200))
        d.line([P(x, y) for x, y in s["pts"]], fill=col, width=max(2, int(s["width"] * sc * (1 if under is None else 0.5))))
    for (x, y), nm in ((hall, "City Hall"), (statue, "Atlas")):
        px, py = P(x, y); d.ellipse((px - 6, py - 6, px + 6, py + 6), fill=(0, 200, 255, 255)); d.text((px + 8, py - 8), nm, fill=(0, 0, 0, 255), font=font(14))
    a, b = P(CORE[0], CORE[1]), P(CORE[2], CORE[3])
    d.rectangle([min(a[0], b[0]), min(a[1], b[1]), max(a[0], b[0]), max(a[1], b[1])], outline=(230, 120, 0, 255), width=2)
    return im
# overlay: original overhead (0.5 m/px; UE X = bx, Y = -by) scaled 2x about C, under our streets
sc = 0.22
W, H = int((FULL[2] - FULL[0]) * sc), int((FULL[3] - FULL[1]) * sc)
top = Image.open(r"C:\Users\rtcru\CoHReborn\out\atlas_reborn\guide\color_top.png").convert("RGB")
def tp(x, y): return ((x + 870) / 0.5, (636 + y) / 0.5)
c0, r0 = tp(CORE1[0], CORE1[1]); c1, r1 = tp(CORE1[2], CORE1[3])
core_img = top.crop((int(c0), int(r0), int(c1), int(r1))).rotate(180)
cw, ch = int((CORE[2] - CORE[0]) * sc), int((CORE[3] - CORE[1]) * sc)
core_img = core_img.resize((cw, ch), Image.LANCZOS)
under = Image.new("RGB", (W, H), (40, 44, 48)); under.paste(core_img, (int((FULL[2] - CORE[2]) * sc), int((FULL[3] - CORE[3]) * sc)))
ov = draw_plan(sc, under)
pl = draw_plan(sc)
PAD, TOP = 18, 56
img = Image.new("RGB", (PAD * 3 + W * 2, TOP + H + PAD), (16, 20, 24))
img.paste(ov, (PAD, TOP)); img.paste(pl, (PAD * 2 + W, TOP))
d = ImageDraw.Draw(img)
d.text((PAD, 14), "Original Atlas overhead at 2x, our streets on top (pink = main, yellow = new streets)", fill=(235, 235, 235), font=font(19))
d.text((PAD * 2 + W, 14), "New plan: %.1f x %.1f km, orange = old wall line (2x), bay N/E" % ((ex[2] - ex[0]) / 1000, (ex[3] - ex[1]) / 1000), fill=(235, 235, 235), font=font(19))
img.save(os.path.join(OUT, "atlas2x_overlay.png")); print(os.path.join(OUT, "atlas2x_overlay.png"), img.size)

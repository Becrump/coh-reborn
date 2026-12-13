"""Top-down layout map of the v2 plan (seed_v2.json) in the one-world frame, north up.

    python plot_plan_v2.py [seed_v2.json] [out.png]

UE/layout coords: X = game x, Y = -game z. Map east = game -x, so the image plots -X to the right.
Neighbour rects come from docs/zones/zone_offsets.json; the inset shows the original Atlas Park
zone rect and its old 480-road network (layout guide only) against the v2 extent."""
import json
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import Polygon, Rectangle, Circle

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
SEED = sys.argv[1] if len(sys.argv) > 1 else r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\pcgtest\v2\seed_v2.json"
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(SEED), "plan_v2_map.png")
OLD_ROADS = r"C:\Users\rtcru\CoHReborn\out\atlas_reborn\roads.json"
P = json.load(open(SEED))
Z = json.load(open(os.path.join(REPO, "docs", "zones", "zone_offsets.json")))["zones"]


def T(pts):  # UE (X, Y) -> image (east, north)
    return [(-x, y) for x, y in pts]


ZC = {"Water": "#7fb3e0", "Park": "#8cc97a", "LandmarkPad": "#e8d9a8", "Landmark": "#f2b84b"}
BAND = {"Core": "#6e6e7e", "MidRise": "#9a9aa8", "LowRise": "#c4c4cc"}
fig = plt.figure(figsize=(17.0, 10.6), dpi=150)
ax = fig.add_axes([0.01, 0.02, 0.70, 0.91])
X0, Y0, X1, Y1 = P["extent_m"]
VX0, VX1, VY0, VY1 = -X1 - 700, -X0 + 700, Y0 - 520, Y1 + 420
ax.set_facecolor("#eef0ea")

# neighbour zones
for k, z in Z.items():
    gx0, gz0, gx1, gz1 = z["world_rect_m"]
    ex0, ex1 = -gx1, -gx0
    ny0, ny1 = -gz1, -gz0
    if z["name"] == "Atlas Park":
        continue
    vis = ex1 > VX0 and ex0 < VX1 and ny1 > VY0 and ny0 < VY1
    if vis:
        ax.add_patch(Rectangle((ex0, ny0), ex1 - ex0, ny1 - ny0, fc="#d9d4e8", ec="#6a5a9a", lw=1.4, ls="--", alpha=0.55, zorder=1))
        cx = min(max((ex0 + ex1) / 2, VX0 + 260), VX1 - 260)
        cy = min(max((ny0 + ny1) / 2, VY0 + 80), VY1 - 80)
        ax.text(cx, cy, z["name"], ha="center", va="center", fontsize=13, color="#4a3a7a", weight="bold", zorder=9,
                bbox=dict(fc="white", ec="none", alpha=0.7, pad=2))
    elif z["name"] in ("Talos Island", "Galaxy City", "Independence Port", "Peregrine Island", "Brickstown"):
        cx, cy = (ex0 + ex1) / 2, (ny0 + ny1) / 2
        px = min(max(cx, VX0 + 200), VX1 - 200)
        py = min(max(cy, VY0 + 60), VY1 - 60)
        lbl = ("\u2190 " + z["name"]) if cx < VX0 + 200 else (z["name"] + " \u2192")
        ax.annotate(lbl, (px, py), fontsize=11, color="#4a3a7a", ha="center", va="center", zorder=9,
                    rotation=0, bbox=dict(fc="white", ec="#6a5a9a", alpha=0.8, pad=2))

# original Atlas rect + v2 extent
a = Z["city_01_01"]["world_rect_m"]
ax.add_patch(Rectangle((-a[2], -a[3]), a[2] - a[0], a[3] - a[1], fc="none", ec="#c0392b", lw=1.6, ls=":", zorder=8))
ax.text(-a[2] + 10, -a[3] + 12, "original Atlas Park zone", color="#c0392b", fontsize=10, ha="left", va="bottom", zorder=9)
ax.add_patch(Rectangle((-X1, Y0), X1 - X0, Y1 - Y0, fc="#f6f4ee", ec="#222", lw=2.0, zorder=2))

# zones
for zn in P["zones"]:
    if zn["type"] == "Water" and zn["name"] == "Sea":
        continue
    c = BAND.get(zn["band"]) if zn["type"] == "City" else ZC.get(zn["type"], "#ccc")
    ax.add_patch(Polygon(T(zn["pts"]), closed=True, fc=c, ec="white" if zn["type"] == "City" else "#5a5a5a",
                         lw=0.6 if zn["type"] == "City" else 1.0, alpha=0.95, zorder=3 if zn["type"] == "City" else 4))
ax.add_patch(Polygon(T(P["sea"]["poly"]), closed=True, fc=ZC["Water"], ec="#3b78b0", lw=1.2, zorder=5))
for lk in P["lakes"]:
    ax.add_patch(Polygon(T(lk["poly"]), closed=True, fc=ZC["Water"], ec="#3b78b0", lw=1.0, zorder=6))
for isl in P["islands"]:
    ax.add_patch(Polygon(T(isl), closed=True, fc=ZC["Park"], ec="#4f8a3c", lw=1.2, zorder=6))
cx, cy = zip(*T(P["coast"]))
ax.plot(cx, cy, color="#c8a96a", lw=5, alpha=0.8, zorder=5.5, solid_capstyle="round")  # beach / rocks band

# roads
for r in P["roads"]:
    xs, ys = zip(*T(r["pts"]))
    av = r["kind"] == "Avenue"
    bridge = r["name"].lower().startswith("bridge")
    pier = r["name"].lower().startswith("pier")
    col = "#8b4513" if bridge else ("#7a6a55" if pier else ("#e08a1e" if av else "#ffffff"))
    ax.plot(xs, ys, color="#333", lw=(4.6 if av else 2.6), zorder=6.5, solid_capstyle="round")
    ax.plot(xs, ys, color=col, lw=(3.2 if av else 1.5), zorder=7, solid_capstyle="round")
    for ex, ey in ((xs[0], ys[0]), (xs[-1], ys[-1])):  # stub = road end on the region boundary
        if min(abs(-ex - X0), abs(-ex - X1), abs(ey - Y0), abs(ey - Y1)) < 15 or r.get("stub"):
            if not (r.get("stub") and (ex, ey) == (xs[0], ys[0])):
                ax.plot(ex, ey, marker="o", ms=9, mfc="#d62728", mec="white", zorder=10)
for r in P["roads"]:
    if r["kind"] == "Avenue" and not r["name"].lower().startswith(("bridge", "pier", "grid")):
        pts = T(r["pts"])
        m = pts[len(pts) // 2]
        ax.text(m[0], m[1], r["name"].replace("_", " "), fontsize=8.5, color="#5a3000", ha="center", va="center", zorder=11,
                bbox=dict(fc="white", ec="none", alpha=0.75, pad=1))

# placeholders
for ph in P["placeholders"]:
    x, y = -ph["x"], ph["y"]
    if ph["shape"] == "round":
        ax.add_patch(Circle((x, y), ph["diameter"] / 2 + 6, fc="#00c8e8", ec="#005f73", lw=1.5, zorder=12))
        ax.annotate("Atlas Statue (placeholder)", (x, y), xytext=(x + 150, y - 120), fontsize=11, weight="bold", color="#005f73",
                    arrowprops=dict(arrowstyle="-", color="#005f73"), zorder=13, bbox=dict(fc="white", ec="#005f73", pad=2))
    else:
        w, h = ph["size"]
        ax.add_patch(Rectangle((x - w / 2, y - h / 2), w, h, fc="#00c8e8", ec="#005f73", lw=1.5, zorder=12))
        ax.annotate("Paragon Hall (placeholder)", (x, y), xytext=(x + 150, y + 110), fontsize=11, weight="bold", color="#005f73",
                    arrowprops=dict(arrowstyle="-", color="#005f73"), zorder=13, bbox=dict(fc="white", ec="#005f73", pad=2))
for zn in P["zones"]:
    if zn["type"] in ("Park", "LandmarkPad") and zn["name"] != "Promenade":
        xs, ys = zip(*T(zn["pts"]))
        ax.text(sum(xs) / len(xs), sum(ys) / len(ys) - (30 if zn["name"] == "Atlas_Plaza" else 0), zn["name"].replace("_", " "),
                fontsize=8.5, ha="center", va="center", zorder=11, color="#333", style="italic")

ax.set_xlim(VX0, VX1)
ax.set_ylim(VY0, VY1)
ax.set_aspect("equal")
ax.set_xticks([])
ax.set_yticks([])
# scale bar + north arrow
sx, sy = VX0 + 120, VY0 + 300
for i in range(5):
    ax.add_patch(Rectangle((sx + i * 100, sy), 100, 18, fc="#222" if i % 2 == 0 else "white", ec="#222", zorder=14))
ax.text(sx, sy + 32, "0", fontsize=9, ha="center", zorder=14)
ax.text(sx + 500, sy + 32, "500 m", fontsize=9, ha="center", zorder=14)
nx, ny = VX1 - 140, VY1 - 260
ax.annotate("", xy=(nx, ny + 180), xytext=(nx, ny), arrowprops=dict(arrowstyle="-|>", lw=3, color="#222", mutation_scale=28), zorder=14)
ax.text(nx, ny + 205, "N", fontsize=18, weight="bold", ha="center", zorder=14)

# legend
from matplotlib.lines import Line2D
from matplotlib.patches import Patch
H = [Patch(fc=BAND["Core"], label="City - Core (tall)"), Patch(fc=BAND["MidRise"], label="City - MidRise"),
     Patch(fc=BAND["LowRise"], label="City - LowRise"), Patch(fc=ZC["Park"], label="Park / islands"),
     Patch(fc=ZC["LandmarkPad"], label="LandmarkPad (open, future landmark)"), Patch(fc="#00c8e8", label="Landmark placeholder"),
     Patch(fc=ZC["Water"], label="Water (sea, inlet, lakes)"), Line2D([], [], color="#c8a96a", lw=5, label="beach / rocks"),
     Line2D([], [], color="#e08a1e", lw=3.2, label="main avenue (24 m)"), Line2D([], [], color="#888", lw=1.5, label="street (16 m)"),
     Line2D([], [], color="#8b4513", lw=3, label="bridge"), Line2D([], [], color="#7a6a55", lw=2, label="pier"),
     Line2D([], [], marker="o", color="none", mfc="#d62728", mec="white", ms=9, label="road stub to neighbour"),
     Patch(fc="#d9d4e8", ec="#6a5a9a", ls="--", label="neighbour zone (not touched)"),
     Line2D([], [], color="#c0392b", ls=":", lw=1.6, label="original Atlas Park zone")]
fig.legend(handles=H, loc="lower left", bbox_to_anchor=(0.725, 0.02), fontsize=9.5, framealpha=0.95)
w, h = (X1 - X0) / 1000, (Y1 - Y0) / 1000
fig.suptitle("L_AtlasPCG v2 plan - one-world frame, north up  (extent %.2f x %.2f km incl. water)" % (w, h), fontsize=15, weight="bold", y=0.975)

# inset: original Atlas footprint (old road network) vs v2 extent, same scale
ia = fig.add_axes([0.725, 0.52, 0.27, 0.40])
ia.set_facecolor("white")
try:
    for rd in json.load(open(OLD_ROADS))["roads"]:
        xs, ys = zip(*T(rd["points"]))
        ia.plot(xs, ys, color="#666", lw=0.5)
except Exception as e:
    print("old roads not drawn:", e)
ia.add_patch(Rectangle((-a[2], -a[3]), a[2] - a[0], a[3] - a[1], fc="none", ec="#c0392b", lw=1.5, ls=":"))
ia.add_patch(Rectangle((-X1, Y0), X1 - X0, Y1 - Y0, fc="none", ec="#222", lw=1.5))
for ph in P["placeholders"]:
    ia.plot(-ph["x"], ph["y"], "o", color="#00c8e8", ms=4)
ia.set_xlim(-X1 - 80, -X0 + 80)
ia.set_ylim(min(Y0, -1100) - 60, Y1 + 60)
ia.set_aspect("equal")
ia.set_xticks([])
ia.set_yticks([])
ia.set_title("Original Atlas (old roads, red) vs v2 extent (black)", fontsize=8.5)
fig.savefig(OUT, dpi=150, facecolor="white")
print("wrote", OUT, "extent X %.0f..%.0f Y %.0f..%.0f m" % (X0, X1, Y0, Y1))

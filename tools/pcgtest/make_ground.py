"""Ground tiles for L_AtlasPCG: OBJ meshes from the layout's ground heights (no original geometry).

    python make_ground.py [atlas_reborn out dir] [tile out dir]

ground_z.npy (1 m grid over the 2 km map) is sampled every STEP metres into TILE x TILE metre
tiles (one OBJ each, vertices relative to the tile's south-west corner). Under the street
corridor the ground drops 8 cm so the road surface meshes sit on top without z-fighting.
OBJ vertices are written in centimetres as (X, -Y, Z): the 5.8 OBJ importer keeps the units and
mirrors Y, so the mesh lands in UE axes unchanged. s02_ground.py checks the imported bounds.
"""
import os
import sys

import numpy as np

SRC = sys.argv[1] if len(sys.argv) > 1 else r"C:\Users\rtcru\CoHReborn\out\atlas_reborn"
DST = sys.argv[2] if len(sys.argv) > 2 else r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\pcgtest\ground"
TILE, STEP = 256, 2
os.makedirs(DST, exist_ok=True)
G = np.load(os.path.join(SRC, "ground_z.npy")).astype(np.float64)
corr = np.load(os.path.join(SRC, "corridor_mask.npy"))
# the plaza is one flat paved level (the layout heights there carry the old terraces):
# median height inside the plaza block, eased over 15 m; placeholders and the player start follow
import json
import cv2
PLAN = os.path.join(os.path.dirname(DST), "plan", "city_plan.json")
plan = json.load(open(PLAN))
mask = np.zeros(G.shape, np.uint8)
poly = np.array([[x + 849.0, y + 1067.0] for x, y in plan["plaza"]], np.int32)
cv2.fillPoly(mask, [poly], 1)
inner = cv2.erode(mask, np.ones((3, 3), np.uint8), iterations=2)
pz = float(np.median(G[(inner > 0) & (corr == 0)]))
w = cv2.GaussianBlur(inner.astype(np.float32), (0, 0), 6)
w = np.clip(w * 1.6, 0, 1) * (corr == 0)
G = G * (1 - w) + pz * w
for ph in plan["placeholders"]:
    ph["z"] = round(pz, 2)
plan["plaza_z"] = round(pz, 2)
json.dump(plan, open(PLAN, "w"))
print("plaza flattened to %.2f m" % pz)
G = np.where(corr > 0, G - 0.08, G)
N = G.shape[0]
OX, OY = -849.0, -1067.0
n = 0
for ty in range(0, N - 1, TILE):
    for tx in range(0, N - 1, TILE):
        cols = np.arange(tx, min(tx + TILE, N - 1) + 1, STEP)
        rows = np.arange(ty, min(ty + TILE, N - 1) + 1, STEP)
        if cols[-1] != min(tx + TILE, N - 1):
            cols = np.append(cols, min(tx + TILE, N - 1))
        if rows[-1] != min(ty + TILE, N - 1):
            rows = np.append(rows, min(ty + TILE, N - 1))
        nc, nr = len(cols), len(rows)
        name = "SM_PCGT_Ground_%02d_%02d" % (tx // TILE, ty // TILE)
        with open(os.path.join(DST, name + ".obj"), "w") as f:
            f.write("# %s origin %.1f %.1f m\no %s\n" % (name, OX + tx, OY + ty, name))
            for r in rows:
                for c in cols:
                    x, y, z = c - tx, r - ty, G[r, c]
                    f.write("v %.1f %.1f %.1f\n" % (x * 100, -y * 100, z * 100))
            for r in range(nr - 1):
                for c in range(nc - 1):
                    a = r * nc + c + 1
                    b, d, e = a + 1, a + nc, a + nc + 1
                    f.write("f %d %d %d\nf %d %d %d\n" % (a, d, b, b, d, e))
        n += 1
print("tiles", n, "->", DST)

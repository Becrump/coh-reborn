"""Close-up review renders for every fitted body (spec 9, 11.9).

Outfits are rendered separately so items do not hide each other:
  greystone: the 10 Greystone pieces (skinned + rigid), body hidden under them
  hero:      flat face mask, chest star, belt + rigid buckle
  strap:     shoulder strap alone
Each outfit: bind pose full body + close-ups, and every test pose.
"""
import os, sys, json, pickle
import numpy as np

from . import bodyio, render, skeleton as sk

OUT = os.environ.get("FITTER_OUT", "out")
HERE = os.path.dirname(__file__)

OUTFITS = {
    "greystone": lambda n: n.startswith("greystone_"),
    "hero": lambda n: n in ("face_mask", "chest_insignia", "belt", "belt_buckle"),
    "strap": lambda n: n == "shoulder_strap",
}


def views(J, outfit):
    """Camera (target, direction, distance) per view, from the body's joints."""
    head = (J["head"] + J["head_top"]) / 2
    face = head + np.array([0, -0.06, -0.01])
    chest = (J["spine_base"] * 0.35 + J["neck"] * 0.65)
    waist = J["pelvis"] + np.array([0, 0, 0.07])
    sh_l = J["upperarm_l"]
    h = J["head_top"][2]
    v = {"full_front": ((0, 0, h * 0.52), (0.25, -1, 0.12), h * 2.2),
         "full_back": ((0, 0, h * 0.52), (-0.3, 1, 0.15), h * 2.2)}
    if outfit == "hero":
        v.update({"face": (face, (0.25, -1, 0.05), 0.55), "face_side": (face, (1, -0.45, 0.05), 0.55),
                  "chest": (chest, (0.15, -1, 0.1), 0.75), "waist": (waist, (0.5, -1, 0.15), 0.9)})
    elif outfit == "strap":
        v.update({"shoulder": (sh_l + np.array([-0.05, 0, 0.03]), (0.8, -0.7, 0.6), 0.8),
                  "chest": (chest, (0.15, -1, 0.1), 0.9), "back": (chest, (-0.2, 1, 0.2), 0.9)})
    else:
        v.update({"shoulder": (sh_l, (0.9, -0.8, 0.4), 0.85), "waist": (waist, (0.4, -1, 0.1), 1.0),
                  "hand": (J["hand_l"], (0.6, -1, 0.3), 0.6), "knee": ((J["calf_l"] + J["calf_r"]) / 2,
                                                                        (0.3, -1, 0.1), 1.0)})
    return v


def render_body(bid, A, only_outfits=None):
    body = bodyio.load(f"{OUT}/bodies/{bid}.npz")
    R = pickle.load(open(f"{OUT}/fit_{bid}.pkl", "rb"))
    res = json.load(open(f"{OUT}/fit_{bid}.json"))
    os.makedirs(f"{OUT}/renders/{bid}", exist_ok=True)
    sheets = {}
    for outfit, pick in OUTFITS.items():
        if only_outfits and outfit not in only_outfits:
            continue
        names = [n for n in A["items"] if pick(n) and n in R["fitted"]]
        hide = R["hidden"] if outfit == "greystone" else np.zeros(len(body["F"]), bool)
        paths, labels = [], []
        for pose in ["bind"] + list(R["poses"]):
            render.new_scene(res=(640, 640), samples=20)
            if pose == "bind":
                BV = body["V"]; mats = None
            else:
                BV = R["posed_body"][pose]; mats = R["poses"][pose]
            render.add_mesh("body", BV, body["F"][~hide])
            for n in names:
                it = A["items"][n]; f = R["fitted"][n]
                P = f["P"] if mats is None else sk.lbs(f["P"], f["W"], mats)
                render.add_mesh(n, P, it["F"], color=it["color"], smooth=it["kind"] != "rigid")
            if pose == "bind":
                for vn, (t, d, dist) in views(body["J"], outfit).items():
                    p = f"{OUT}/renders/{bid}/{outfit}_bind_{vn}.png"
                    render.shot(p, t, d, dist)
                    paths.append(p); labels.append(f"{bid} {outfit} bind {vn}")
            else:
                h = body["J"]["head_top"][2]
                p = f"{OUT}/renders/{bid}/{outfit}_{pose}.png"
                render.shot(p, (0, 0, h * 0.5), (0.45, -1, 0.15), h * 2.3)
                paths.append(p); labels.append(f"{bid} {outfit} {pose}")
                if outfit == "strap" or (outfit == "greystone" and pose == "arms_up"):
                    J = body["J"]
                    p = f"{OUT}/renders/{bid}/{outfit}_{pose}_shoulder.png"
                    sh = (mats[sk.BONE_INDEX["uparm_l"]] @ np.r_[J["upperarm_l"], 1])[:3]
                    render.shot(p, sh, (0.8, -0.8, 0.5), 0.85)
                    paths.append(p); labels.append(f"{bid} {outfit} {pose} shoulder")
        sheet = f"{OUT}/renders/{bid}_{outfit}.jpg"
        render.contact_sheet(paths, sheet, 4, labels, cell=420)
        sheets[outfit] = sheet
    return sheets


if __name__ == "__main__":
    A = pickle.load(open(f"{OUT}/authored.pkl", "rb"))
    ids = sys.argv[1].split(",")
    outfits = sys.argv[2].split(",") if len(sys.argv) > 2 else None
    for bid in ids:
        print(render_body(bid, A, outfits), flush=True)

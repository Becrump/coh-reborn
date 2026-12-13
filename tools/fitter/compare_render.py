"""Side-by-side close-ups: cage fit vs Shrinkwrap for chosen items/bodies."""
import os, sys, pickle
import numpy as np
from . import bodyio, render
from .run_render import views

OUT = os.environ.get("FITTER_OUT", "out")


def main(ids, items, view, mode):
    A = pickle.load(open(f"{OUT}/authored.pkl", "rb"))
    paths, labels = [], []
    for bid in ids:
        body = bodyio.load(f"{OUT}/bodies/{bid}.npz")
        cf = pickle.load(open(f"{OUT}/fit_{bid}.pkl", "rb"))["fitted"]
        sw = pickle.load(open(f"{OUT}/shrinkwrap_{bid}.pkl", "rb"))
        t, d, dist = views(body["J"], "hero" if view in ("face", "face_side", "chest", "waist") else "strap")[view]
        for label, src in (("cage", lambda n: cf[n]["P"]), (f"shrinkwrap {mode}", lambda n: sw[f"{n}|{mode}"]["P"])):
            render.new_scene(res=(560, 560), samples=16)
            render.add_mesh("body", body["V"], body["F"])
            for n in items:
                it = A["items"][n]
                render.add_mesh(n, src(n), it["F"], color=it["color"], smooth=it["kind"] != "rigid")
            p = f"{OUT}/renders/cmp_{bid}_{view}_{label.split()[0]}.png"
            render.shot(p, t, d, dist)
            paths.append(p); labels.append(f"{bid} {view} {label}")
    out = f"{OUT}/renders/compare_{view}.jpg"
    render.contact_sheet(paths, out, 4, labels, cell=400)
    print(out)


if __name__ == "__main__":
    main(sys.argv[1].split(","), sys.argv[2].split(","), sys.argv[3], sys.argv[4])

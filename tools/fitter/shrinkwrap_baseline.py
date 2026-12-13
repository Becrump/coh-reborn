"""Baseline: plain Blender Shrinkwrap ("sprayed-on skin"), for comparison.

Each item is first carried to the target body by the skeleton alone (the
same bone mapping the cage fit uses), then the contact side is shrinkwrapped
onto the body (nearest surface / project along normal / target-normal
project), with an offset of epsilon, then smoothed. Rigid parts get no
special handling here: that is how plain shrinkwrap behaves.
Same metrics as the cage fit. Blender-only by nature (Shrinkwrap modifier).

  FITTER_OUT=... python -m tools.fitter.shrinkwrap_baseline [body,body]
"""
import os, sys, json, pickle
import numpy as np
import bpy

from . import config, bodyio, cage, fit, evaluate as ev, meshops as mo, skeleton as sk

OUT = os.environ.get("FITTER_OUT", "out")
MODES = {
    "nearest": dict(wrap_method="NEAREST_SURFACEPOINT", wrap_mode="OUTSIDE_SURFACE"),
    "project": dict(wrap_method="PROJECT", wrap_mode="OUTSIDE_SURFACE"),
    "target_normal": dict(wrap_method="TARGET_PROJECT", wrap_mode="OUTSIDE_SURFACE"),
}
SW = dict(smooth_factor=0.5, smooth_iters=5)


def _obj(name, V, F):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in V], [], [tuple(int(i) for i in f) for f in F])
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


def shrinkwrap(P, F, c, target_ob, mode):
    ob = _obj("item", P, F)
    vg = ob.vertex_groups.new(name="contact")
    for i, w in enumerate(c):
        if w > 0:
            vg.add([i], float(w), "REPLACE")
    m = ob.modifiers.new("sw", "SHRINKWRAP")
    m.target = target_ob
    m.vertex_group = "contact"
    m.offset = config.FIT["epsilon_m"]
    for k, v in MODES[mode].items():
        setattr(m, k, v)
    if mode == "project":
        m.use_project_z = False
        m.use_negative_direction = True
        m.use_positive_direction = True
        m.project_limit = config.FIT["conform_max_m"]
    s = ob.modifiers.new("sm", "SMOOTH")
    s.factor = SW["smooth_factor"]
    s.iterations = SW["smooth_iters"]
    s.vertex_group = "contact"
    dg = bpy.context.evaluated_depsgraph_get()
    me = ob.evaluated_get(dg).to_mesh()
    out = np.empty(len(me.vertices) * 3)
    me.vertices.foreach_get("co", out)
    bpy.data.objects.remove(ob)
    return out.reshape(-1, 3)


def run_body(bid, A, ref):
    body = bodyio.load(f"{OUT}/bodies/{bid}.npz")
    bpy.ops.wm.read_factory_settings(use_empty=True)
    tgt = _obj("body", body["V"], body["F"])
    tree = mo.bvh(body["V"], body["F"])
    mats = cage.bone_mats(ref["J"], body["J"], body["height"] / ref["height"])
    poses = {p: ev.pose_mats(body["J"], spec) for p, spec in ev.POSES.items()}
    posed = {p: sk.lbs(body["V"], body["W"], m) for p, m in poses.items()}
    res, fitted = {}, {}
    for name, it in A["items"].items():
        Pexp = sk.lbs(it["V"], it["W_ref"], mats)       # skeleton-only placement
        c = np.maximum(it["c"], 0)
        for mode in MODES:
            key = f"{name}|{mode}"
            try:
                P = shrinkwrap(Pexp, it["F"], c, tgt, mode)
                W = fit.transfer_weights(P, it["F"], body, tree, False)
                m = dict(bind=ev.penetration(body["V"], body["F"], P))
                m["bind"].update(ev.tri_quality(P, it["F"], it["V"], it["area0"]))
                for p, pm in poses.items():
                    Pp = sk.lbs(P, W, pm)
                    m[p] = ev.penetration(posed[p], body["F"], Pp)
                    m[p].update(ev.tri_quality(Pp, it["F"], it["V"], it["area0"]))
                m["pass"] = all(ev.verdict(m[k]) for k in ["bind"] + list(poses))
                fitted[key] = dict(P=P, W=W)
            except Exception as e:
                m = {"error": repr(e), "pass": False}
            res[key] = m
            print(bid, key, json.dumps(m)[:300], flush=True)
    json.dump(res, open(f"{OUT}/shrinkwrap_{bid}.json", "w"), indent=1)
    pickle.dump(fitted, open(f"{OUT}/shrinkwrap_{bid}.pkl", "wb"))


if __name__ == "__main__":
    ts = json.load(open(os.path.join(os.path.dirname(__file__), "testset.json")))
    A = pickle.load(open(f"{OUT}/authored.pkl", "rb"))
    ref = bodyio.load(f"{OUT}/bodies/{ts['reference']}.npz")
    rep = json.load(open(f"{OUT}/import_report.json"))
    ids = sys.argv[1].split(",") if len(sys.argv) > 1 else [b["id"] for b in ts["bodies"] if rep[b["id"]]["ok"]]
    for bid in ids:
        run_body(bid, A, ref)

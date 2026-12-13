"""Run the fitting prototype end to end, headless, with a log.

  FITTER_ASSETS=<staged assets> FITTER_OUT=<out dir> python -m tools.fitter.run_suite [stage]

Stages: import (bodies -> npz), author (reference cages + items + bindings),
fit (every body x every item, bind pose + 4 poses, metrics), render.
"""
import os, sys, json, time, pickle, traceback
import numpy as np

from . import config, bodyio, cage, sdf as sdfm, fit, author, evaluate as ev, meshops as mo
from . import skeleton as sk

HERE = os.path.dirname(__file__)
OUT = os.environ.get("FITTER_OUT", "out")
ASSETS = os.environ.get("FITTER_ASSETS", ".")


def log(*a):
    msg = time.strftime("%H:%M:%S ") + " ".join(str(x) for x in a)
    print(msg, flush=True)
    with open(f"{OUT}/run.log", "a") as f:
        f.write(msg + "\n")


def stage_author():
    ts = json.load(open(f"{HERE}/testset.json"))
    ref = bodyio.load(f"{OUT}/bodies/{ts['reference']}.npz")
    log("reference cages")
    bc = cage.build_reference_body_cage(ref)
    hc = cage.build_reference_head_cage(ref)
    bc["self_x"] = cage.self_intersections(bc["V"], bc["F"])
    hc["self_x"] = cage.self_intersections(hc["V"], hc["F"])
    log("body cage", len(bc["V"]), "verts,", bc["self_x"], "self-intersections in the reference;",
        "head cage", len(hc["V"]), "verts,", hc["self_x"])
    log("reference SDF")
    sp = f"{OUT}/sdf_{ts['reference']}.pkl"
    if os.path.exists(sp):
        rsdf = pickle.load(open(sp, "rb"))
    else:
        rsdf = sdfm.BodySDF(ref["V"], ref["F"], ref["J"])
        pickle.dump(rsdf, open(sp, "wb"))
    rtree = mo.bvh(ref["V"], ref["F"])
    log("authoring items")
    refbody = next(b for b in ts["bodies"] if b["id"] == ts["reference"])
    items = author.load_greystone(os.path.join(ASSETS, refbody["file"]))
    items["face_mask"] = author.face_mask(ref)
    items["chest_insignia"] = author.chest_insignia(ref)
    items["belt"], items["belt_buckle"] = author.belt(ref)
    items["shoulder_strap"] = author.shoulder_strap(ref)
    cages = dict(body=bc, head=hc)
    for name, it in items.items():
        cg = cages[it["cage"]]
        it["binding"] = fit.bind(it["V"], cg["V"], cg["F"])
        it["c"] = fit.contact_weights(it["V"], it["F"], rsdf, it["mode"])
        it["pairs"] = fit.shell_pairs(it["V"], it["c"])
        it["W_ref"] = fit.transfer_weights(it["V"], it["F"], ref, rtree, it["kind"] == "rigid")
        it["area0"] = mo.face_areas(it["V"], it["F"])
        # body-hide region on the reference cage: triangles under contact verts
        strong = it["c"] > 0.5
        it["hide_tris"] = np.unique(it["binding"]["tris"][strong, 0]) if it["hide_body"] else np.zeros(0, int)
        s = rsdf(it["V"])
        it["authored"] = dict(verts=len(it["V"]), tris=len(it["F"]),
                              contact_frac=round(float((it["c"] > 0.5).mean()), 3),
                              ref_min_gap_mm=round(float(s.min()) * 1000, 1))
        log("item", name, it["kind"], it["mode"], it["authored"])
    pickle.dump(dict(cages=cages, items=items), open(f"{OUT}/authored.pkl", "wb"))


def fit_body(bid, A, ref):
    body = bodyio.load(f"{OUT}/bodies/{bid}.npz")
    t0 = time.time()
    wr = cage.wrap_body(body, ref, A["cages"]["body"], A["cages"]["head"])
    log(bid, "cages", json.dumps(wr["body"]["validation"]), json.dumps(wr["head"]["validation"]),
        f"{time.time()-t0:.0f}s")
    t0 = time.time()
    sp = f"{OUT}/sdf_{bid}.pkl"
    if os.path.exists(sp):
        bsdf = pickle.load(open(sp, "rb"))
    else:
        bsdf = sdfm.BodySDF(body["V"], body["F"], body["J"])
        pickle.dump(bsdf, open(sp, "wb"))
    log(bid, "SDF baked", f"{time.time()-t0:.0f}s")
    tree = mo.bvh(body["V"], body["F"])
    cageV = dict(body=wr["body"]["V"], head=wr["head"]["V"])
    # body vertex -> body cage triangle (import-time correspondence for 7.6)
    ctree = mo.bvh(cageV["body"], A["cages"]["body"]["F"])
    _, _, b2c, _ = mo.nearest_on_mesh(ctree, body["V"])
    # skeleton map used only for the "expected orientation" check
    mats_ref2tgt = cage.bone_mats(ref["J"], body["J"], body["height"] / ref["height"])
    poses = {p: ev.pose_mats(body["J"], spec) for p, spec in ev.POSES.items()}
    posed_body = {p: sk.lbs(body["V"], body["W"], m) for p, m in poses.items()}
    res = dict(body=bid, cage=wr["body"]["validation"], head_cage=wr["head"]["validation"],
               items={})
    fitted = {}
    hidden = np.zeros(len(body["F"]), bool)
    for name, it in A["items"].items():
        t1 = time.time()
        cg = A["cages"][it["cage"]]
        try:
            if it["kind"] == "rigid":
                P, extra = fit.fit_rigid(it["V"], it["binding"], cageV[it["cage"]], cg["F"], bsdf, it["c"])
            else:
                P0 = fit.rebuild(it["binding"], cageV[it["cage"]], cg["F"])
                P0 = fit.smooth_rebuild(it["V"], P0, it["F"])
                P = fit.press(P0, it["F"], it["c"], bsdf, it["mode"])
                P = fit.keep_thickness(P, P0, it["pairs"], it["mode"])
                extra = {}
            W = fit.transfer_weights(P, it["F"], body, tree, it["kind"] == "rigid")
            Pexp = sk.lbs(it["V"], it["W_ref"], mats_ref2tgt)
            m = dict(bind=ev.penetration(body["V"], body["F"], P))
            m["weights"] = ev.weight_quality(W, it["F"])
            m["bind"].update(ev.tri_quality(P, it["F"], it["V"], it["area0"]))
            for p, mats in poses.items():
                Pp = sk.lbs(P, W, mats)
                m[p] = ev.penetration(posed_body[p], body["F"], Pp)
                m[p].update(ev.tri_quality(Pp, it["F"], it["V"], it["area0"]))
                m[p].update(ev.stretch(P, Pp, it["F"]))
            if it["hide_body"]:
                hidden |= fit.hide_mask(b2c, it["hide_tris"], body["F"], len(body["V"]))
            sdf_after = bsdf(P)
            m["gap_mm"] = dict(min=round(float(sdf_after.min()) * 1000, 1),
                               contact_median=round(float(np.median(sdf_after[it["c"] > 0.5])) * 1000, 1)
                               if (it["c"] > 0.5).any() else None)
            m["pass"] = all(ev.verdict(m[k]) for k in ["bind"] + list(poses))
            m.update(extra)
            fitted[name] = dict(P=P, W=W)
        except Exception as e:
            m = dict(error=repr(e), tb=traceback.format_exc()[-1500:], **{"pass": False})
        m["sec"] = round(time.time() - t1, 1)
        res["items"][name] = m
        log(bid, name, json.dumps({k: v for k, v in m.items() if k != "tb"}))
    res["hidden_body_tris"] = int(hidden.sum())
    pickle.dump(dict(fitted=fitted, hidden=hidden, cageV=cageV, poses=poses,
                     posed_body=posed_body), open(f"{OUT}/fit_{bid}.pkl", "wb"))
    json.dump(res, open(f"{OUT}/fit_{bid}.json", "w"), indent=1)
    return res


def stage_fit():
    ts = json.load(open(f"{HERE}/testset.json"))
    A = pickle.load(open(f"{OUT}/authored.pkl", "rb"))
    ref = bodyio.load(f"{OUT}/bodies/{ts['reference']}.npz")
    rep = json.load(open(f"{OUT}/import_report.json"))
    only = os.environ.get("FITTER_ONLY")
    for b in ts["bodies"]:
        if not rep.get(b["id"], {}).get("ok"):
            log(b["id"], "SKIPPED: failed import:", rep.get(b["id"], {}).get("reason"))
            continue
        if only and b["id"] not in only.split(","):
            continue
        try:
            fit_body(b["id"], A, ref)
        except Exception:
            log(b["id"], "CRASH", traceback.format_exc())


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    st = sys.argv[1] if len(sys.argv) > 1 else "all"
    if st in ("author", "all"):
        stage_author()
    if st in ("fit", "all"):
        stage_fit()

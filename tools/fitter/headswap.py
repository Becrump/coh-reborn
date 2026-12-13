"""Head-swap neck seam test (Robert, 2026-12-13): put heads from several
bodies onto one target body and measure how the neck join holds.

Uses the cage idea, not an assembly system:
  * every body is cut at the same canonical neck height (a fraction between
    its neck and head joints);
  * the donor head is placed RIGIDLY by matching the shared-topology body
    cages around the neck (cage vertex i on the donor corresponds to cage
    vertex i on the target, so no search is needed);
  * a band of the donor neck just above the cut is bound to the donor cage
    and rebuilt on the target cage, then blended in, so the neck opening
    takes the target's neck shape while the face keeps its own shape;
  * skin weights for the head come from the target body (7.5).
Reports seam gap, normal mismatch and skin-weight jump at the join, in the
bind pose and in the twist pose.
"""
import numpy as np

from . import config, fit, meshops as mo, skeleton as sk

HS = dict(
    cut_frac=0.45,        # cut height between neck joint (0) and head joint (1)
    band_m=0.04,          # height of the blended neck band above the cut
    ring_band_m=0.05,     # cage vertices within this of the cut drive the placement
    head_radius_m=0.32,   # donor head part = above the cut and within this of the head centre
)
config.HEADSWAP = HS


def cut_z(J):
    return J["neck"][2] + HS["cut_frac"] * (J["head"][2] - J["neck"][2])


def split(body):
    V, F, J = body["V"], body["F"], body["J"]
    z = cut_z(J)
    above = (V[:, 2] > z) & (np.linalg.norm((V - J["head_center"])[:, :2], axis=1) < HS["head_radius_m"])
    head_f = above[F].all(1)
    body_f = ~above[F].any(1)
    return head_f, body_f, z


def boundary_verts(F, n):
    e = np.sort(np.r_[F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]], 1)
    u, c = np.unique(e, axis=0, return_counts=True)
    return np.unique(u[c == 1])


def kabsch(P, Q):
    mp, mq = P.mean(0), Q.mean(0)
    U, _, Vt = np.linalg.svd((P - mp).T @ (Q - mq))
    d = np.sign(np.linalg.det(Vt.T @ U.T))
    Rm = Vt.T @ np.diag([1, 1, d]) @ U.T
    return Rm, mq - Rm @ mp


def swap(donor, donor_cage, target, target_cage, cageF, target_tree):
    dhf, _, dz = split(donor)
    _, tbf, tz = split(target)
    HV, HF, used = mo.compact(donor["V"], donor["F"], dhf)
    # rigid placement from the cage ring around the neck cut (shared topology)
    ring = np.abs(donor_cage[:, 2] - dz) < HS["ring_band_m"]
    ring &= np.abs(target_cage[:, 2] - tz) < HS["ring_band_m"] * 1.5
    if ring.sum() < 8:
        raise RuntimeError("too few cage vertices around the neck to place the head")
    Rm, t = kabsch(donor_cage[ring], target_cage[ring])
    P_rigid = HV @ Rm.T + t
    # neck band: rebuild on the target cage through the donor-cage binding
    h = HV[:, 2] - dz
    b = np.clip(1 - h / HS["band_m"], 0, 1)
    b = b * b * (3 - 2 * b)
    band = b > 0
    P = P_rigid.copy()
    if band.any():
        bd = fit.bind(HV[band], donor_cage, cageF)
        P_conf = fit.rebuild(bd, target_cage, cageF)
        P[band] = (1 - b[band, None]) * P_rigid[band] + b[band, None] * P_conf
    W = fit.transfer_weights(P, HF, target, target_tree)
    TV, TF, tused = mo.compact(target["V"], target["F"], tbf)
    return dict(P=P, F=HF, W=W, TV=TV, TF=TF, TW=target["W"][tused])


def seam_metrics(P, F, W, TV, TF, TW):
    hb = boundary_verts(F, len(P))
    tb = boundary_verts(TF, len(TV))
    # keep only the boundary loops at the neck (lowest loops of each part)
    hb = hb[P[hb, 2] < P[hb, 2].min() + 0.03]
    tb = tb[TV[tb, 2] > TV[tb, 2].max() - 0.03]
    if len(hb) == 0 or len(tb) == 0:
        return dict(error="no neck boundary found")
    from scipy.spatial import cKDTree
    d, j = cKDTree(TV[tb]).query(P[hb])
    hn = mo.vertex_normals(P, F)[hb]
    tn = mo.vertex_normals(TV, TF)[tb[j]]
    ang = np.degrees(np.arccos(np.clip((hn * tn).sum(1), -1, 1)))
    wj = np.abs(W[hb] - TW[tb[j]]).sum(1) / 2
    # radial step: difference in distance from the neck axis
    c = TV[tb].mean(0)
    rs = np.abs(np.linalg.norm((P[hb] - c)[:, :2], axis=1) - np.linalg.norm((TV[tb[j]] - c)[:, :2], axis=1))
    return dict(gap_mean_mm=round(float(d.mean()) * 1000, 1), gap_max_mm=round(float(d.max()) * 1000, 1),
                step_mean_mm=round(float(rs.mean()) * 1000, 1), step_max_mm=round(float(rs.max()) * 1000, 1),
                normal_mean_deg=round(float(ang.mean()), 1), normal_max_deg=round(float(ang.max()), 1),
                weight_jump_mean=round(float(wj.mean()), 3), weight_jump_max=round(float(wj.max()), 3),
                head_loop_verts=int(len(hb)), body_loop_verts=int(len(tb)))


def run(out, targets, donors, A):
    import json, pickle, os
    from . import bodyio, render, evaluate as ev
    cageF = A["cages"]["body"]["F"]
    results = {}
    os.makedirs(f"{out}/renders/headswap", exist_ok=True)
    sheets = []
    for tid in targets:
        target = bodyio.load(f"{out}/bodies/{tid}.npz")
        tcage = pickle.load(open(f"{out}/fit_{tid}.pkl", "rb"))["cageV"]["body"]
        ttree = mo.bvh(target["V"], target["F"])
        twist = ev.pose_mats(target["J"], ev.POSES["twist"])
        paths, labels = [], []
        for did in donors:
            key = f"{did} -> {tid}"
            try:
                donor = bodyio.load(f"{out}/bodies/{did}.npz")
                dcage = pickle.load(open(f"{out}/fit_{did}.pkl", "rb"))["cageV"]["body"]
                r = swap(donor, dcage, target, tcage, cageF, ttree)
                m = dict(bind=seam_metrics(r["P"], r["F"], r["W"], r["TV"], r["TF"], r["TW"]))
                Pp = sk.lbs(r["P"], r["W"], twist)
                TVp = sk.lbs(r["TV"], r["TW"], twist)
                m["twist"] = seam_metrics(Pp, r["F"], r["W"], TVp, r["TF"], r["TW"])
                m["weights"] = ev.weight_quality(r["W"], r["F"])
                results[key] = m
                # close-ups of the neck join
                J = target["J"]
                nk = np.array([0, J["neck"][1], cut_z(J)])
                for pose, (HV, BV) in (("bind", (r["P"], r["TV"])), ("twist", (Pp, TVp))):
                    render.new_scene(res=(560, 560), samples=16)
                    render.add_mesh("body", BV, r["TF"])
                    render.add_mesh("head", HV, r["F"], color="skin")
                    views = (("front", (0.2, -1, 0.15)), ("side", (1, -0.2, 0.1)), ("back", (-0.3, 1, 0.2))) \
                        if pose == "bind" else (("front", (0.2, -1, 0.15)),)
                    for vn, d in views:
                        p = f"{out}/renders/headswap/{tid}__{did}_{pose}_{vn}.png"
                        render.shot(p, nk, d, 0.55)
                        paths.append(p); labels.append(f"{did} on {tid} {pose} {vn}")
                    if pose == "bind":
                        p = f"{out}/renders/headswap/{tid}__{did}_full.png"
                        render.shot(p, (0, 0, J["head_top"][2] * 0.85), (0.3, -1, 0.1), 1.6)
                        paths.append(p); labels.append(f"{did} on {tid} head+torso")
            except Exception as e:
                import traceback
                results[key] = dict(error=repr(e), tb=traceback.format_exc()[-800:])
            print("HEADSWAP", key, json.dumps(results[key])[:400], flush=True)
        if paths:
            sheet = f"{out}/renders/headswap_{tid}.jpg"
            render.contact_sheet(paths, sheet, 5, labels, cell=380)
            sheets.append(sheet)
    json.dump(results, open(f"{out}/headswap.json", "w"), indent=1)
    return results, sheets


if __name__ == "__main__":
    import os, sys, pickle
    out = os.environ.get("FITTER_OUT", "out")
    A = pickle.load(open(f"{out}/authored.pkl", "rb"))
    run(out, sys.argv[1].split(","), sys.argv[2].split(","), A)

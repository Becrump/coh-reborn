"""Extreme test poses and per-pair metrics (spec 9).

Poses are defined by target bone DIRECTIONS in the body's own frame, so the
same pose works from an A-pose or a T-pose bind. Body and item are posed with
the same canonical-bone skinning, as the game would.
"""
import numpy as np

from . import config, skeleton as sk, meshops as mo

TS = config.TEST


def _unit(v):
    v = np.asarray(v, float)
    return v / np.linalg.norm(v)


POSES = {
    "arms_up": {"uparm_l": (0.30, 0.0, 0.95), "loarm_l": (0.20, 0.0, 0.98),
                "uparm_r": (-0.30, 0.0, 0.95), "loarm_r": (-0.20, 0.0, 0.98),
                "clav_l": ("raise", 25), "clav_r": ("raise", 25)},
    "arms_down": {"uparm_l": (0.12, 0.02, -0.99), "loarm_l": (0.10, -0.15, -0.98),
                  "uparm_r": (-0.12, 0.02, -0.99), "loarm_r": (-0.10, -0.15, -0.98)},
    "deep_squat": {"spine": ("lean", 30), "thigh_l": (0.25, -0.93, -0.25),
                   "thigh_r": (-0.25, -0.93, -0.25), "calf_l": (0.05, 0.45, -0.89),
                   "calf_r": (-0.05, 0.45, -0.89), "foot_l": ("keep",), "foot_r": ("keep",),
                   "uparm_l": (0.35, -0.6, -0.72), "uparm_r": (-0.35, -0.6, -0.72)},
    "twist": {"spine": ("twist", 40), "neck": ("twist", 20), "head": ("twist", 15),
              "uparm_l": (-0.25, -0.95, 0.10), "loarm_l": (-0.75, -0.65, 0.10),
              "uparm_r": (-0.20, 0.30, -0.93)},
}


def pose_mats(J, pose):
    """World matrices per canonical bone for a pose (forward kinematics)."""
    mats = {}
    for name, a, b, parent in sk.BONES:
        Mp = mats[parent] if parent else np.eye(4)
        j = (Mp @ np.r_[J[a], 1])[:3]
        rest_dir = (Mp[:3, :3] @ (J[b] - J[a]))
        spec = pose.get(name)
        Rw = np.eye(3)
        if spec is None:
            pass
        elif spec[0] == "keep":
            Rw = sk.rot_between(rest_dir, J[b] - J[a])
        elif spec[0] == "twist":
            Rw = sk.axis_angle([0, 0, 1], np.radians(spec[1]))
        elif spec[0] == "lean":
            Rw = sk.axis_angle([1, 0, 0], np.radians(spec[1]))   # +x rotation tips the chest to -Y (forward)
        elif spec[0] == "raise":
            side = 1 if name.endswith("_l") else -1
            Rw = sk.axis_angle([0, 1, 0], -side * np.radians(spec[1]))
        else:
            Rw = sk.rot_between(rest_dir, _unit(spec))
        mats[name] = sk.T(j) @ sk.R4(Rw) @ sk.T(-j) @ Mp
    return np.array([mats[n] for n in sk.BONE_NAMES])


def penetration(body_V, body_F, P):
    """Item vertices inside the body: count past tolerance, and max depth."""
    tree = mo.bvh(body_V, body_F)
    inside = mo.winding_inside(tree, P)
    if not inside.any():
        return dict(max_pen_mm=0.0, inside=0, inside_frac=0.0)
    _, _, _, d = mo.nearest_on_mesh(tree, P[inside])
    deep = d > TS["inside_tolerance_m"]
    return dict(max_pen_mm=round(float(d.max()) * 1000, 1), inside=int(deep.sum()),
                inside_frac=round(float(deep.sum()) / len(P), 4))


def _face_pairs(F):
    e = np.r_[F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]]
    fid = np.tile(np.arange(len(F)), 3)
    key = np.sort(e, 1)
    order = np.lexsort((key[:, 1], key[:, 0]))
    k, f = key[order], fid[order]
    same = (k[1:] == k[:-1]).all(1)
    return np.c_[f[:-1][same], f[1:][same]]


def tri_quality(P, F, Pauth, Fa_area):
    """Folds and collapsed triangles. A fold = two neighbouring triangles
    whose normals point more than ~120 deg apart in the fitted mesh but not
    in the authored one (a twist or crease the fit introduced). This does not
    count legitimate bending (a flat mask wrapping round a face)."""
    pairs = _face_pairs(F)
    n = mo.face_normals(P, F); na = mo.face_normals(Pauth, F)
    d = (n[pairs[:, 0]] * n[pairs[:, 1]]).sum(1)
    da = (na[pairs[:, 0]] * na[pairs[:, 1]]).sum(1)
    folds = (d < -0.5) & (da > -0.2)
    flipped = len(np.unique(pairs[folds].ravel()))
    a = mo.face_areas(P, F)
    degen = int((a < TS["degenerate_area_ratio"] * np.maximum(Fa_area, 1e-14)).sum())
    return dict(flipped=flipped, degenerate=degen)


def verdict(m):
    return (m["max_pen_mm"] <= TS["pass_max_penetration_m"] * 1000 and
            m["inside_frac"] <= TS["pass_max_inside_frac"] and
            m.get("flipped", 0) == 0 and m.get("degenerate", 0) == 0)


def weight_quality(W, F):
    """Skin weights transferred onto an unrigged item: influence counts and
    how smoothly they vary across edges (a jump makes a crease when posed)."""
    e = np.unique(np.sort(np.r_[F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]], 1), axis=0)
    jump = np.abs(W[e[:, 0]] - W[e[:, 1]]).sum(1) / 2
    infl = (W > 1e-4).sum(1)
    return dict(influences_max=int(infl.max()), influences_mean=round(float(infl.mean()), 2),
                edge_jump_mean=round(float(jump.mean()), 4), edge_jump_max=round(float(jump.max()), 3))


def stretch(P0, P1, F):
    """Edge length ratio posed / bind: max and 99th percentile."""
    e = np.unique(np.sort(np.r_[F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]], 1), axis=0)
    l0 = np.linalg.norm(P0[e[:, 0]] - P0[e[:, 1]], axis=1)
    l1 = np.linalg.norm(P1[e[:, 0]] - P1[e[:, 1]], axis=1)
    r = l1 / np.maximum(l0, 1e-9)
    return dict(stretch_max=round(float(r.max()), 2), stretch_p99=round(float(np.percentile(r, 99)), 2),
                squash_min=round(float(r.min()), 2))

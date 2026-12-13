"""Body signed distance field, baked once in the bind pose (spec 5.4).

A coarse grid over the whole body plus finer sub-grids at the head, neck,
wrists and ankles (spec 10). Distances come from dense surface samples
(KD-tree); inside/outside from signed ray crossings along X, Y and Z with a
2-of-3 vote, which tolerates small holes and overlapping shells. The SDF is
only needed at fit time; it is not shipped.
"""
import numpy as np
from scipy.spatial import cKDTree
from scipy.ndimage import map_coordinates
from mathutils import Vector

from . import config, meshops as mo

S = config.SDF


def _surface_samples(V, F, spacing):
    a = mo.face_areas(V, F)
    n = np.maximum(1, np.ceil(a / (spacing * spacing))).astype(np.int64)
    n = np.minimum(n, 400)
    fi = np.repeat(np.arange(len(F)), n)
    r1 = np.sqrt(np.random.default_rng(0).random(len(fi)))
    r2 = np.random.default_rng(1).random(len(fi))
    A, B, Cc = V[F[fi, 0]], V[F[fi, 1]], V[F[fi, 2]]
    P = (1 - r1)[:, None] * A + (r1 * (1 - r2))[:, None] * B + (r1 * r2)[:, None] * Cc
    return np.vstack([V, P])


def _column_winding(tree, origin, axis, ts, eps=1e-6, max_hits=200):
    """Winding number at each sample t along one axis-aligned column,
    counting signed crossings from -inf (ray cast from far below)."""
    d = np.zeros(3); d[axis] = 1.0
    dv = Vector(d)
    o = Vector(origin)
    hits, signs = [], []
    for _ in range(max_hits):
        loc, nor, fi, dist = tree.ray_cast(o, dv)
        if loc is None:
            break
        hits.append(loc[axis])
        signs.append(1 if nor.dot(dv) < 0 else -1)   # entering = +1
        o = loc + dv * eps
    if not hits:
        return np.zeros(len(ts))
    hits = np.array(hits); cs = np.cumsum(signs)
    k = np.searchsorted(hits, ts, side="right")
    return np.where(k > 0, cs[np.maximum(k - 1, 0)], 0)


class Grid:
    def __init__(self, lo, hi, res, tree, kd):
        ext = hi - lo
        self.h = float(ext.max() / res)
        self.n = np.maximum(2, np.ceil(ext / self.h).astype(int) + 1)
        self.lo = lo
        axes = [lo[i] + np.arange(self.n[i]) * self.h for i in range(3)]
        X, Y, Z = np.meshgrid(*axes, indexing="ij")
        P = np.c_[X.ravel(), Y.ravel(), Z.ravel()]
        dist, _ = kd.query(P, workers=-1)
        # exact distances in a narrow band around the surface (where the
        # press works); sample-based distances are fine further out
        band = np.where(dist < S["exact_band_m"])[0]
        for i in band:
            r = tree.find_nearest(tuple(P[i]))
            if r[0] is not None:
                dist[i] = r[3]
        votes = np.zeros(self.n, np.int8)
        for ax in range(3):
            o_axes = [i for i in range(3) if i != ax]
            start = lo[ax] - 1.0
            wind = np.zeros(self.n)
            for i in range(self.n[o_axes[0]]):
                for j in range(self.n[o_axes[1]]):
                    org = np.zeros(3)
                    org[ax] = start
                    org[o_axes[0]] = axes[o_axes[0]][i]
                    org[o_axes[1]] = axes[o_axes[1]][j]
                    w = _column_winding(tree, org, ax, axes[ax])
                    idx = [slice(None)] * 3
                    idx[o_axes[0]] = i; idx[o_axes[1]] = j
                    wind[tuple(idx)] = w
            votes += (wind > S["winding_inside"]).astype(np.int8)
        inside = votes >= 2
        self.d = np.where(inside.ravel(), -dist, dist).reshape(self.n)

    def contains(self, P, margin=1):
        g = (P - self.lo) / self.h
        return np.all((g >= margin) & (g <= self.n - 1 - margin), axis=1)

    def sample(self, P):
        g = ((P - self.lo) / self.h).T
        return map_coordinates(self.d, g, order=1, mode="nearest")


class BodySDF:
    def __init__(self, V, F, J):
        tree = mo.bvh(V, F)
        kd = cKDTree(_surface_samples(V, F, S["surface_sample_m"]))
        pad = S["pad_m"]
        self.grids = []
        # fine first: the first grid that contains a point answers it
        hb = S["fine_head_box_m"] / 2
        hc = (J["head"] + J["head_top"]) / 2
        self.grids.append(Grid(hc - hb, hc + hb, S["fine_res"], tree, kd))
        jb = S["fine_joint_box_m"] / 2
        for j in ("neck", "hand_l", "hand_r", "foot_l", "foot_r"):
            self.grids.append(Grid(J[j] - jb, J[j] + jb, S["fine_res"] * 0.7, tree, kd))
        self.grids.append(Grid(V.min(0) - pad, V.max(0) + pad, S["body_res"], tree, kd))

    def __call__(self, P):
        P = np.atleast_2d(P)
        out = np.full(len(P), np.nan)
        todo = np.ones(len(P), bool)
        for g in self.grids:
            m = todo & g.contains(P)
            if m.any():
                out[m] = g.sample(P[m])
                todo &= ~m
        if todo.any():   # outside everything: treat as far outside
            out[todo] = self.grids[-1].sample(P[todo])
        return out

    def grad(self, P):
        P = np.atleast_2d(P)
        h = S["grad_step_m"]
        G = np.zeros_like(P)
        for k in range(3):
            e = np.zeros(3); e[k] = h
            G[:, k] = (self(P + e) - self(P - e)) / (2 * h)
        n = np.linalg.norm(G, axis=1, keepdims=True)
        return G / np.maximum(n, 1e-9)

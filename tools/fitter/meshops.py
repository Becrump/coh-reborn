"""Small mesh helpers shared by every stage (numpy + mathutils BVH)."""
import numpy as np
import scipy.sparse as sp
import bpy  # noqa: F401  (makes mathutils importable in the bpy module build)
from mathutils.bvhtree import BVHTree


def bvh(V, F):
    return BVHTree.FromPolygons([tuple(map(float, v)) for v in V],
                                [tuple(map(int, f)) for f in F], all_triangles=True)


def face_normals(V, F, unit=True):
    n = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    if unit:
        l = np.linalg.norm(n, axis=1, keepdims=True)
        n = n / np.maximum(l, 1e-20)
    return n


def face_areas(V, F):
    return 0.5 * np.linalg.norm(face_normals(V, F, unit=False), axis=1)


def vertex_normals(V, F):
    fn = face_normals(V, F, unit=False)
    vn = np.zeros_like(V)
    for k in range(3):
        np.add.at(vn, F[:, k], fn)
    return vn / np.maximum(np.linalg.norm(vn, axis=1, keepdims=True), 1e-20)


def adjacency(n, F):
    """Row-normalised vertex adjacency (umbrella operator) as a sparse matrix."""
    i = np.r_[F[:, 0], F[:, 1], F[:, 2], F[:, 1], F[:, 2], F[:, 0]]
    j = np.r_[F[:, 1], F[:, 2], F[:, 0], F[:, 0], F[:, 1], F[:, 2]]
    A = sp.coo_matrix((np.ones(len(i)), (i, j)), shape=(n, n)).tocsr()
    A.data[:] = 1.0
    deg = np.asarray(A.sum(1)).ravel()
    deg[deg == 0] = 1
    return sp.diags(1.0 / deg) @ A


def smooth_field(X, A, lam, passes, mask=None):
    for _ in range(passes):
        Y = (1 - lam) * X + lam * (A @ X)
        if mask is not None:
            m = mask.reshape(-1, *([1] * (X.ndim - 1)))
            Y = X + m * (Y - X)
        X = Y
    return X


def closest_point_on_tri(p, a, b, c):
    """Vectorised closest point on triangles (Ericson). All (n,3)."""
    ab, ac, ap = b - a, c - a, p - a
    d1 = (ab * ap).sum(1); d2 = (ac * ap).sum(1)
    bp = p - b
    d3 = (ab * bp).sum(1); d4 = (ac * bp).sum(1)
    cp = p - c
    d5 = (ab * cp).sum(1); d6 = (ac * cp).sum(1)
    va = d3 * d6 - d5 * d4
    vb = d5 * d2 - d1 * d6
    vc = d1 * d4 - d3 * d2
    denom = np.where(np.abs(va + vb + vc) < 1e-30, 1e-30, va + vb + vc)
    v = vb / denom
    w = vc / denom
    res = a + ab * v[:, None] + ac * w[:, None]
    # edge / vertex regions
    m = (d1 <= 0) & (d2 <= 0); res[m] = a[m]
    m = (d3 >= 0) & (d4 <= d3); res[m] = b[m]
    m = (d6 >= 0) & (d5 <= d6); res[m] = c[m]
    m = (vc <= 0) & (d1 >= 0) & (d3 <= 0)
    t = d1 / np.where(np.abs(d1 - d3) < 1e-30, 1e-30, d1 - d3)
    res[m] = (a + ab * t[:, None])[m]
    m = (vb <= 0) & (d2 >= 0) & (d6 <= 0)
    t = d2 / np.where(np.abs(d2 - d6) < 1e-30, 1e-30, d2 - d6)
    res[m] = (a + ac * t[:, None])[m]
    m = (va <= 0) & ((d4 - d3) >= 0) & ((d5 - d6) >= 0)
    t = (d4 - d3) / np.where(np.abs((d4 - d3) + (d5 - d6)) < 1e-30, 1e-30, (d4 - d3) + (d5 - d6))
    res[m] = (b + (c - b) * t[:, None])[m]
    return res


def barycentric(p, a, b, c):
    """Unclamped barycentrics of p's projection on each triangle's plane."""
    v0, v1, v2 = b - a, c - a, p - a
    d00 = (v0 * v0).sum(1); d01 = (v0 * v1).sum(1); d11 = (v1 * v1).sum(1)
    d20 = (v2 * v0).sum(1); d21 = (v2 * v1).sum(1)
    den = d00 * d11 - d01 * d01
    den = np.where(np.abs(den) < 1e-30, 1e-30, den)
    v = (d11 * d20 - d01 * d21) / den
    w = (d00 * d21 - d01 * d20) / den
    return np.c_[1 - v - w, v, w]


def nearest_on_mesh(tree, P, max_dist=None):
    """BVH nearest points. Returns loc (n,3), normal (n,3), face idx, dist."""
    n = len(P)
    loc = np.full((n, 3), np.nan); nor = np.zeros((n, 3))
    idx = -np.ones(n, np.int64); dist = np.full(n, np.inf)
    for i, p in enumerate(P):
        r = tree.find_nearest(tuple(map(float, p)), max_dist) if max_dist else \
            tree.find_nearest(tuple(map(float, p)))
        if r[0] is not None:
            loc[i] = r[0]; nor[i] = r[1]; idx[i] = r[2]; dist[i] = r[3]
    return loc, nor, idx, dist


def winding_inside(tree, P, eps=1e-5, max_hits=64):
    """Inside test robust to small holes and overlapping shells: signed ray
    crossings (entering +1, leaving -1) along +X, +Y, +Z; majority vote."""
    from mathutils import Vector
    votes = np.zeros(len(P), np.int32)
    for d in ((1, 0, 0), (0, 1, 0), (0, 0, 1)):
        dv = Vector(d)
        for i, p in enumerate(P):
            o = Vector(tuple(map(float, p)))
            wsum = 0
            for _ in range(max_hits):
                loc, nor, fi, dist = tree.ray_cast(o, dv)
                if loc is None:
                    break
                wsum += -1 if nor.dot(dv) < 0 else 1  # leaving through a face = we were inside
                o = loc + dv * eps
            if wsum > 0:
                votes[i] += 1
    return votes >= 2


def components(n, F):
    import scipy.sparse.csgraph as cg
    i = np.r_[F[:, 0], F[:, 1], F[:, 2]]
    j = np.r_[F[:, 1], F[:, 2], F[:, 0]]
    A = sp.coo_matrix((np.ones(len(i)), (i, j)), shape=(n, n))
    return cg.connected_components(A, directed=False)[1]


def compact(V, F, keep_faces):
    F = F[keep_faces]
    used = np.unique(F)
    remap = -np.ones(len(V), np.int64)
    remap[used] = np.arange(len(used))
    return V[used], remap[F], used

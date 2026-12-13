"""Item binding (spec 6) and the fit stage (spec 7, plus the rigid path 11.2).

No nearest-point lookups place item vertices at fit time: positions come
only from the saved cage binding, then the SDF press. The only nearest
lookups at fit time are for skin-weight transfer (7.5), which the spec allows.
"""
import numpy as np
from scipy.spatial import cKDTree

from . import config, meshops as mo, skeleton as sk

B = config.BIND
FT = config.FIT


# ------------------------------------------------------------ binding (6)
def bind(P, cageV, cageF):
    """Bind item vertices to the K nearest cage triangles (authoring time)."""
    K = B["k_tris"]
    cent = cageV[cageF].mean(1)
    kd = cKDTree(cent)
    cand = kd.query(P, k=min(4 * K, len(cageF)))[1]
    n = len(P)
    dists = np.zeros(cand.shape)
    for c in range(cand.shape[1]):
        tri = cageF[cand[:, c]]
        q = mo.closest_point_on_tri(P, cageV[tri[:, 0]], cageV[tri[:, 1]], cageV[tri[:, 2]])
        dists[:, c] = np.linalg.norm(P - q, axis=1)
    order = np.argsort(dists, axis=1)[:, :K]
    tris = np.take_along_axis(cand, order, 1)
    d = np.take_along_axis(dists, order, 1)
    w = 1.0 / (d + B["weight_eps_m"]) ** B["weight_power"]
    w /= w.sum(1, keepdims=True)
    bary = np.zeros((n, K, 3)); off = np.zeros((n, K))
    fn = mo.face_normals(cageV, cageF)
    for k in range(K):
        tri = cageF[tris[:, k]]
        a, b, c = (cageV[tri[:, i]] for i in range(3))
        nk = fn[tris[:, k]]
        off[:, k] = ((P - a) * nk).sum(1)
        bary[:, k] = mo.barycentric(P - off[:, k, None] * nk, a, b, c)
    return dict(tris=tris, w=w, bary=bary, off=off)


def rebuild(binding, cageV, cageF):
    """Spec 7.1: place every item vertex from its binding. No searches."""
    fn = mo.face_normals(cageV, cageF)
    tris, w, bary, off = binding["tris"], binding["w"], binding["bary"], binding["off"]
    P = np.zeros((len(tris), 3))
    for k in range(tris.shape[1]):
        tri = cageF[tris[:, k]]
        pk = sum(bary[:, k, i, None] * cageV[tri[:, i]] for i in range(3)) + off[:, k, None] * fn[tris[:, k]]
        P += w[:, k, None] * pk
    return P


def smooth_rebuild(Pauth, P, F):
    """Each vertex is rebuilt independently, so small differences between the
    K cage triangles it blends (amplified by its offset from the cage) show
    up as crumples. Keep the large-scale change, drop the noise: smooth the
    displacement from the authored shape with one sparse solve."""
    import scipy.sparse as sp
    import scipy.sparse.linalg as spl
    lam = FT["rebuild_smooth"]
    if lam <= 0:
        return P
    n = len(P)
    L = sp.eye(n) - mo.adjacency(n, F)
    M = (sp.eye(n) + lam * (L.T @ L)).tocsc()
    D = P - Pauth
    solve = spl.factorized(M)
    return Pauth + np.column_stack([solve(D[:, k]) for k in range(3)])


# ------------------------------------------------------------ authoring helpers
def contact_weights(P, F, ref_sdf, mode):
    """Auto contact map (spec 10): 1 near the reference body on the side that
    faces it, falling to 0. 'conform' items: every body-facing vertex."""
    s = ref_sdf(P)
    g = ref_sdf.grad(P)
    vn = mo.vertex_normals(P, F)
    facing = np.clip((-(vn * g).sum(1) + 0.2) / 0.5, 0, 1)
    if mode == "conform":
        # thin sheet: the whole body-facing layer is contact, all or nothing,
        # so the rim does not lag behind the rest of the sheet
        return ((s < FT["conform_max_m"]) & (facing >= 0.5)).astype(float)
    else:
        near = np.clip(1 - (s - FT["contact_band_m"]) / FT["contact_falloff_m"], 0, 1)
    return near * facing


def shell_pairs(P, c):
    """Authoring time: each non-contact (shell) vertex -> nearest contact vertex
    and the authored thickness, for the minimum-thickness rule (7.4)."""
    inner = np.where(c >= 0.5)[0]
    outer = np.where(c < 0.5)[0]
    if len(inner) == 0 or len(outer) == 0:
        return dict(outer=outer, inner=np.zeros(0, int), t0=np.zeros(0))
    d, j = cKDTree(P[inner]).query(P[outer])
    return dict(outer=outer, inner=inner[j], t0=d)


# ------------------------------------------------------------ fit (7)
def press(P0, F, c, sdf, mode):
    """7.2 + 7.3 as one small solve per round: contact vertices are pulled
    toward the epsilon offset of the body surface (SDF value and gradient;
    outward only, 'conform' items also inward), while a stiffness term on the
    Laplacian of the displacement spreads each dent smoothly (marshmallow)
    and lets thin sheets bridge hollows such as eye sockets. Stiffness drops
    each round. Non-contact vertices are weakly anchored to where the
    binding put them, so the outer shell stays as authored."""
    import scipy.sparse as sp
    import scipy.sparse.linalg as spl
    eps = FT["epsilon_m"]
    n = len(P0)
    A = mo.adjacency(n, F)
    L = sp.eye(n) - A
    LtL = (L.T @ L).tocsr()
    anchor = FT["press_anchor_weight"] if mode != "conform" else 0.0
    P = P0.copy()
    s0, s1 = FT["press_stiffness_start"], FT["press_stiffness_end"]
    R = FT["press_rounds"]
    allv = np.arange(n)
    for r in range(R):
        stiff = s0 * (s1 / s0) ** (r / max(R - 1, 1))
        T = P0.copy()
        w = np.full(n, anchor)
        for _ in range(FT["press_newton_steps"]):
            sd = sdf(P); g = sdf.grad(P)
            out = np.maximum(eps - sd, 0)                  # every vertex: never inside
            need = out
            if mode == "conform":                          # contact side also pulled in
                pull = (eps - sd) * (c > 0) * (np.abs(eps - sd) < FT["conform_max_m"])
                need = np.where(c > 0, pull, out)
            P += need[:, None] * g
        moved = np.linalg.norm(P - P0, axis=1) > 1e-6
        T[moved] = P[moved]
        w[moved] = np.maximum(np.where(c > 0, c, 1.0)[moved], anchor)
        if mode == "conform":
            w[c > 0] = 1.0
            T[c > 0] = P[c > 0]
        M = (sp.diags(w) + stiff * LtL).tocsc()
        D = np.column_stack([spl.spsolve(M, w * (T[:, k] - P0[:, k])) for k in range(3)])
        P = P0 + D
    # guarantee: no vertex ends inside the body
    for _ in range(3):
        sd = sdf(P); g = sdf.grad(P)
        P += np.maximum(eps - sd, 0)[:, None] * g
    return P


def keep_thickness(P, P0, pairs, mode):
    """7.4: shell never closer than min_thickness to its paired inner vertex.
    'conform' (thin sheet) items: the shell follows its inner vertex."""
    if len(pairs["outer"]) == 0:
        return P
    o, i, t0 = pairs["outer"], pairs["inner"], pairs["t0"]
    if mode == "conform":
        P[o] = P0[o] + (P[i] - P0[i])
        return P
    n = P0[o] - P0[i]
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
    gap = ((P[o] - P[i]) * n).sum(1)
    need = np.minimum(t0, FT["min_thickness_m"]) - gap
    m = need > 0
    P[o[m]] += need[m, None] * n[m]
    return P


def fit_rigid(Pauth, binding, cageV, cageF, sdf, c):
    """11.2: rigid parts keep their exact shape. Best rigid (+uniform scale)
    transform from authored to rebuilt positions, then pushed out as a whole."""
    Q = rebuild(binding, cageV, cageF)
    mp, mq = Pauth.mean(0), Q.mean(0)
    X, Y = Pauth - mp, Q - mq
    U, Sg, Vt = np.linalg.svd(X.T @ Y)
    dfix = np.sign(np.linalg.det(Vt.T @ U.T))
    Dm = np.diag([1, 1, dfix])
    Rm = Vt.T @ Dm @ U.T
    s = 1.0
    if FT["rigid_allow_scale"]:
        s = float((Sg * np.diag(Dm)).sum() / (X * X).sum())
        s = float(np.clip(s, *FT["rigid_scale_clamp"]))
    P = (s * (Rm @ X.T)).T + mq
    eps = FT["epsilon_m"]
    act = np.ones(len(P), bool)        # no vertex of a rigid part may end inside
    for _ in range(FT["rigid_press_steps"]):
        sd = sdf(P[act])
        bad = sd < eps
        if not bad.any():
            break
        g = sdf.grad(P[act][bad]).mean(0)
        g /= max(np.linalg.norm(g), 1e-9)
        P += (eps - sd.min()) * g
    return P, dict(scale=s)


def transfer_weights(P, F, body, tree, rigid=False):
    """7.5: weights from the nearest body surface, smoothed, top-N influences."""
    loc, _, fi, _ = mo.nearest_on_mesh(tree, P)
    tri = body["F"][fi]
    bc = np.clip(mo.barycentric(loc, *(body["V"][tri[:, k]] for k in range(3))), 0, 1)
    bc /= np.maximum(bc.sum(1, keepdims=True), 1e-9)
    W = sum(bc[:, k, None] * body["W"][tri[:, k]] for k in range(3))
    if rigid:
        b = W.sum(0).argmax()
        W = np.zeros_like(W); W[:, b] = 1
        return W
    A = mo.adjacency(len(P), F)
    W = mo.smooth_field(W, A, 0.5, FT["weight_smooth_iters"])
    k = FT["max_influences"]
    if W.shape[1] > k:
        cut = np.sort(W, 1)[:, -k][:, None]
        W = np.where(W >= cut, W, 0)
    return W / np.maximum(W.sum(1, keepdims=True), 1e-9)


def hide_mask(body_to_cage_tri, hide_cage_tris, bodyF, nverts):
    """7.6: body vertices whose cage triangle is covered, eroded by N rings
    so the body overlaps the item edge (11.7) instead of leaving a gap."""
    hv = np.isin(body_to_cage_tri, hide_cage_tris)
    for _ in range(FT["hide_erode_rings"]):
        vis = ~hv
        touch = np.zeros(nverts, bool)
        bad = vis[bodyF].any(1)
        touch[bodyF[bad].ravel()] = True
        hv &= ~touch
    return hv[bodyF].all(1)   # hidden triangles

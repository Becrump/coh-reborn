"""Fitting cages (spec 3, 5.2, 5.3, 5.5, and 11.4 head cage).

The REFERENCE cages are built once from the reference body and saved; every
other body gets a copy with the same topology, placed by the skeleton and
refined onto the surface. Two cages: a coarse body cage (no fingers/face)
and a finer head cage for masks, helmets and anything on the face.
"""
import numpy as np
import bpy
import bmesh

from . import config, skeleton as sk, meshops as mo

C = config.CAGE
R = config.REFINE
CV = config.CAGE_VALIDATION


# ------------------------------------------------------------ reference build
def _to_blender(V, F, name="tmp"):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in V], [], [tuple(int(i) for i in f) for f in F])
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


def _from_blender(ob):
    dg = bpy.context.evaluated_depsgraph_get()
    me = ob.evaluated_get(dg).to_mesh()
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    V = np.array([v.co[:] for v in bm.verts])
    F = np.array([[v.index for v in f.verts] for f in bm.faces], dtype=np.int64)
    bm.free()
    return V, F


def _decimate_to(ob, target_verts):
    n = len(ob.data.vertices)
    m = ob.modifiers.new("dec", "DECIMATE")
    m.ratio = min(1.0, target_verts / max(n, 1))
    m.use_collapse_triangulate = True


def build_reference_body_cage(ref):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    ob = _to_blender(ref["V"], ref["F"], "refbody")
    m = ob.modifiers.new("remesh", "REMESH")
    m.mode = "VOXEL"
    m.voxel_size = C["body_voxel_m"]
    m.use_smooth_shade = False
    V, F = _from_blender(ob)
    ob2 = _to_blender(V, F, "cage")
    _decimate_to(ob2, C["body_target_verts"])
    V, F = _from_blender(ob2)
    # keep the largest closed piece only
    lab = mo.components(len(V), F)
    big = np.bincount(lab).argmax()
    V, F, _ = mo.compact(V, F, lab[F[:, 0]] == big)
    return dict(V=V, F=F, W=_transfer_weights(ref, V, F))


def build_reference_head_cage(ref):
    J = ref["J"]
    V, F = ref["V"], ref["F"]
    zcut = J["neck"][2] + C["head_cut_frac"] * (J["head"][2] - J["neck"][2])
    hi = sk.BONE_INDEX["head"]
    inside = (V[:, 2] > zcut) & (ref["W"][:, hi] > 0.3)
    keep = inside[F].all(1)
    hv, hf, _ = mo.compact(V, F, keep)
    lab = mo.components(len(hv), hf)
    big = np.bincount(lab).argmax()
    hv, hf, _ = mo.compact(hv, hf, lab[hf[:, 0]] == big)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    ob = _to_blender(hv, hf, "headcage")
    _decimate_to(ob, C["head_target_verts"])
    hv, hf = _from_blender(ob)
    lab = mo.components(len(hv), hf)
    big = np.bincount(lab).argmax()
    hv, hf, _ = mo.compact(hv, hf, lab[hf[:, 0]] == big)
    # the cage is a smooth proxy: take out ears, nostrils and lips (Taubin
    # smoothing keeps the volume). Fine detail comes from the SDF at press time.
    A = mo.adjacency(len(hv), hf)
    for _ in range(C["head_taubin_iters"]):
        hv = hv + 0.5 * (A @ hv - hv)
        hv = hv - 0.53 * (A @ hv - hv)
    return dict(V=hv, F=hf, W=_transfer_weights(ref, hv, hf))


def _transfer_weights(body, V, F):
    """Authoring-time nearest lookup: cage weights from the reference body."""
    tree = mo.bvh(body["V"], body["F"])
    loc, _, fi, _ = mo.nearest_on_mesh(tree, V)
    tri = body["F"][fi]
    bc = mo.barycentric(loc, *(body["V"][tri[:, k]] for k in range(3)))
    bc = np.clip(bc, 0, 1)
    bc /= bc.sum(1, keepdims=True)
    W = sum(bc[:, k, None] * body["W"][tri[:, k]] for k in range(3))
    A = mo.adjacency(len(V), F)
    W = mo.smooth_field(W, A, 0.5, C["weight_smooth_iters"])
    return W / W.sum(1, keepdims=True)


# ------------------------------------------------------------ coarse fit (5.2)
def bone_mats(Jref, Jtgt, girth, uniform_bones=("head",)):
    """Per canonical bone: map the reference segment onto the target segment.
    Length scales along the bone; 'girth' scales across it."""
    mats = np.zeros((len(sk.BONES), 4, 4))
    for bi, (name, a, b, _) in enumerate(sk.BONES):
        a0, b0, a1, b1 = Jref[a], Jref[b], Jtgt[a], Jtgt[b]
        d0, d1 = b0 - a0, b1 - a1
        L0, L1 = np.linalg.norm(d0), np.linalg.norm(d1)
        rot = sk.rot_between(d0, d1)
        s = L1 / max(L0, 1e-6)
        u = d0 / max(L0, 1e-6)
        if name in uniform_bones:
            S = np.eye(3) * s
        else:
            S = girth * np.eye(3) + (s - girth) * np.outer(u, u)
        M = sk.T(a1) @ sk.R4(rot @ S) @ sk.T(-a0)
        mats[bi] = M
    return mats


def coarse_fit(cage_ref, Jref, Jtgt, href, htgt):
    girth = htgt / href
    mats = bone_mats(Jref, Jtgt, girth)
    return sk.lbs(cage_ref["V"], cage_ref["W"], mats)


def head_coarse_fit(cage_ref, Jref, Jtgt):
    """Head cage: uniform scale + translation between mesh-derived head
    centres. Heads are upright in the bind pose (import rule), and head bone
    placement differs too much between rigs to trust its direction."""
    s = (Jtgt["head_top"][2] - Jtgt["head_center"][2]) / (Jref["head_top"][2] - Jref["head_center"][2])
    return (cage_ref["V"] - Jref["head_center"]) * s + Jtgt["head_center"]


# ------------------------------------------------------------ refine (5.3)
def refine(Xc, F, body_tree, iters, max_snap, stiffness_end=None):
    """Non-rigid ICP with a stiffness term (Amberg-style, spec 5.3).
    Each round: find the nearest body point for every cage vertex, keep it
    only if the surfaces face the same way and it is not an outlier, then
    solve one sparse linear system that pulls matched vertices onto the
    body while penalising the Laplacian of the displacement (stiffness).
    Stiffness drops every round, so the cage tightens gradually without
    folding. Nearest-point lookups are allowed here (spec 8)."""
    import scipy.sparse as sp
    import scipy.sparse.linalg as spl
    n = len(Xc)
    A = mo.adjacency(n, F)
    L = sp.eye(n) - A
    LtL = (L.T @ L).tocsr()
    X = Xc.copy()
    log = []
    s0, s1 = R["stiffness_start"], stiffness_end or R["stiffness_end"]
    for it in range(iters):
        t = it / max(iters - 1, 1)
        stiff = s0 * (s1 / s0) ** t
        nX = mo.vertex_normals(X, F)
        loc, nor, fi, dist = mo.nearest_on_mesh(body_tree, X, max_snap)
        ok = np.isfinite(dist) & ((nX * nor).sum(1) > R["min_normal_dot"])
        if ok.sum() > 10:
            med = np.median(dist[ok])
            ok &= dist < max(R["outlier_factor"] * med, R["outlier_floor_m"])
        w = ok.astype(float)
        Wd = sp.diags(w)
        M = (Wd + stiff * LtL).tocsc()
        tgt = np.where(ok[:, None], loc, X)
        D = np.zeros_like(X)
        for k in range(3):
            rhs = w * (tgt[:, k] - X[:, k])
            D[:, k] = spl.spsolve(M, rhs)
        X = X + D
        log.append(dict(it=it, stiffness=round(stiff, 2), matched=round(float(ok.mean()), 3),
                        mean_dist_mm=round(float(np.mean(dist[ok])) * 1000, 1) if ok.any() else None))
    return X, log


# ------------------------------------------------------------ validate (5.5)
def validate(X, Xc, F, body_tree, kind, baseline_self=0):
    n_fit = mo.face_normals(X, F)
    n_c = mo.face_normals(Xc, F)
    flipped = int(((n_fit * n_c).sum(1) < 0).sum())
    a_fit, a_c = mo.face_areas(X, F), mo.face_areas(Xc, F)
    collapsed = int((a_fit < CV["min_area_ratio"] * np.maximum(a_c, 1e-12)).sum())
    _, _, _, dist = mo.nearest_on_mesh(body_tree, X)
    far = float((dist > CV["max_surface_dist_m"]).mean())
    self_x = max(0, self_intersections(X, F) - baseline_self)   # new ones only
    fails = []
    if flipped > CV["max_flipped_tris"]:
        fails.append(f"{flipped} cage triangles flipped")
    if collapsed > CV["max_collapsed_tris"]:
        fails.append(f"{collapsed} cage triangles collapsed")
    if far > CV["max_far_verts_frac"]:
        fails.append(f"{far:.1%} of cage verts > {CV['max_surface_dist_m']*100:.0f} cm from body")
    if self_x > CV["max_self_intersections"]:
        fails.append(f"{self_x} self-intersecting triangle pairs")
    return dict(kind=kind, ok=not fails, fails=fails, flipped=flipped, collapsed=collapsed,
                far_frac=round(far, 4), max_dist_m=round(float(dist.max()), 4),
                self_intersections=self_x)


def self_intersections(X, F):
    t = mo.bvh(X, F)
    pairs = t.overlap(t)
    Fs = [set(f) for f in F.tolist()]
    return sum(1 for a, b in pairs if a < b and not (Fs[a] & Fs[b]))


# ------------------------------------------------------------ per-body wrap
def wrap_body(body, ref, body_cage_ref, head_cage_ref):
    tree = mo.bvh(body["V"], body["F"])
    out = {}
    Xc = coarse_fit(body_cage_ref, ref["J"], body["J"], ref["height"], body["height"])
    X, log = refine(Xc, body_cage_ref["F"], tree, R["iterations"], R["max_snap_m"])
    out["body"] = dict(V=X, Vc=Xc, log=log,
                       validation=validate(X, Xc, body_cage_ref["F"], tree, "body",
                                           body_cage_ref.get("self_x", 0)))
    Hc = head_coarse_fit(head_cage_ref, ref["J"], body["J"])
    H, hlog = refine(Hc, head_cage_ref["F"], tree, R["head_iterations"], R["head_max_snap_m"],
                     R["head_stiffness_end"])
    out["head"] = dict(V=H, Vc=Hc, log=hlog,
                       validation=validate(H, Hc, head_cage_ref["F"], tree, "head",
                                           head_cage_ref.get("self_x", 0)))
    return out

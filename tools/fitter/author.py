"""Item authoring on the reference body (spec 6), run once per item.

Two sources:
  * Greystone pieces the parts factory already refit to the reference body
    (refit.blend), skinned or rigid as its manifest says.
  * Procedural test items Robert asked for: a FLAT face mask, a flat
    cookie-cutter chest insignia, a belt with a rigid buckle, and a shoulder
    strap. Their placement numbers below describe the item on the reference
    body only (that is authoring, not fitting), so they are fine as literals.
"""
import numpy as np
import bpy
import bmesh

from . import meshops as mo

GREYSTONE = {   # refit.blend object -> (kind, layer colour)
    "PART_chest": "skinned", "PART_legs": "skinned", "PART_boots": "skinned",
    "PART_gloves": "skinned", "PART_shoulder_l": "rigid", "PART_shoulder_r": "rigid",
    "PART_knee_l": "rigid", "PART_knee_r": "rigid", "PART_wrist_l": "rigid",
    "PART_wrist_r": "rigid",
}


def load_greystone(blend_path):
    bpy.ops.wm.open_mainfile(filepath=blend_path)
    dg = bpy.context.evaluated_depsgraph_get()
    items = {}
    for name, kind in GREYSTONE.items():
        ob = bpy.data.objects[name]
        arm_mods = [m for m in ob.modifiers if m.type == "ARMATURE"]
        for m in arm_mods:
            if m.object:
                m.object.data.pose_position = "REST"
        bpy.context.view_layer.update()
        me = ob.evaluated_get(dg).to_mesh()
        bm = bmesh.new(); bm.from_mesh(me)
        bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5)
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        mw = np.array(ob.matrix_world)
        V = np.array([v.co[:] for v in bm.verts]) @ mw[:3, :3].T + mw[:3, 3]
        F = np.array([[v.index for v in f.verts] for f in bm.faces], dtype=np.int64)
        bm.free()
        items["greystone_" + name[5:]] = dict(V=V, F=F, kind=kind, mode="press",
                                              hide_body=kind == "skinned",
                                              color="rigid" if kind == "rigid" else "item",
                                              cage="head" if False else "body")
    return items


# ------------------------------------------------------------ 2D outlines
def _poly_sdf(P, polys):
    """Signed distance to a set of closed polylines (outer + holes), even-odd."""
    d = np.full(len(P), np.inf)
    inside = np.zeros(len(P), bool)
    for poly in polys:
        a, b = poly, np.roll(poly, -1, 0)
        for s in range(len(a)):
            ab = b[s] - a[s]
            t = np.clip(((P - a[s]) @ ab) / (ab @ ab), 0, 1)
            d = np.minimum(d, np.linalg.norm(P - (a[s] + t[:, None] * ab), axis=1))
            c1 = (a[s][1] > P[:, 1]) != (b[s][1] > P[:, 1])
            xint = a[s][0] + (P[:, 1] - a[s][1]) * ab[0] / (ab[1] if ab[1] != 0 else 1e-12)
            inside ^= c1 & (P[:, 0] < xint)
    return np.where(inside, -d, d)


def _sheet_from_outline(polys, spacing):
    """Quad grid inside the outline, boundary vertices snapped onto it."""
    allp = np.vstack(polys)
    lo, hi = allp.min(0) - spacing, allp.max(0) + spacing
    nu = int(np.ceil((hi[0] - lo[0]) / spacing)) + 1
    nv = int(np.ceil((hi[1] - lo[1]) / spacing)) + 1
    U, Vv = np.meshgrid(lo[0] + np.arange(nu) * spacing, lo[1] + np.arange(nv) * spacing, indexing="ij")
    G = np.c_[U.ravel(), Vv.ravel()]
    sd = _poly_sdf(G, polys).reshape(nu, nv)
    quads = []
    for i in range(nu - 1):
        for j in range(nv - 1):
            c = sd[i:i + 2, j:j + 2]
            if (c < spacing * 0.35).all():
                quads.append((i * nv + j, (i + 1) * nv + j, (i + 1) * nv + j + 1, i * nv + j + 1))
    quads = np.array(quads)
    used = np.unique(quads)
    remap = -np.ones(len(G), np.int64); remap[used] = np.arange(len(used))
    P = G[used].copy(); Q = remap[quads]
    # boundary verts: on an edge used by one quad
    e = np.sort(np.c_[Q[:, [0, 1]], Q[:, [1, 2]], Q[:, [2, 3]], Q[:, [3, 0]]].reshape(-1, 2), 1)
    ue, cnt = np.unique(e, axis=0, return_counts=True)
    bnd = np.unique(ue[cnt == 1])
    for _ in range(6):
        h = spacing * 0.05
        s0 = _poly_sdf(P[bnd], polys)
        gx = (_poly_sdf(P[bnd] + [h, 0], polys) - _poly_sdf(P[bnd] - [h, 0], polys)) / (2 * h)
        gy = (_poly_sdf(P[bnd] + [0, h], polys) - _poly_sdf(P[bnd] - [0, h], polys)) / (2 * h)
        g = np.c_[gx, gy]
        g /= np.maximum(np.linalg.norm(g, axis=1, keepdims=True), 1e-9)
        P[bnd] -= s0[:, None] * g
    return P, Q


def _solidify(V3, quads, thickness):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    me = bpy.data.meshes.new("s")
    me.from_pydata([tuple(v) for v in V3], [], [tuple(int(i) for i in q) for q in quads])
    ob = bpy.data.objects.new("s", me)
    bpy.context.scene.collection.objects.link(ob)
    m = ob.modifiers.new("sol", "SOLIDIFY")
    m.thickness = thickness
    m.offset = 0.0
    m.use_even_offset = True
    dg = bpy.context.evaluated_depsgraph_get()
    bm = bmesh.new(); bm.from_mesh(ob.evaluated_get(dg).to_mesh())
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    V = np.array([v.co[:] for v in bm.verts])
    F = np.array([[v.index for v in f.verts] for f in bm.faces], dtype=np.int64)
    bm.free()
    return V, F


def _ellipse(cx, cz, rx, rz, n=64):
    t = np.linspace(0, 2 * np.pi, n, endpoint=False)
    return np.c_[cx + rx * np.cos(t), cz + rz * np.sin(t)]


def face_mask(ref):
    """Flat domino mask, 3 mm thick, floating in front of the reference brow."""
    eye_z = 1.632                     # reference body eye line
    t = np.linspace(0, 2 * np.pi, 160, endpoint=False)
    a, b, p = 0.088, 0.036, 0.55
    x = a * np.sign(np.cos(t)) * np.abs(np.cos(t)) ** p
    z = b * np.sign(np.sin(t)) * np.abs(np.sin(t)) ** p
    top, bot = z > 0, z < 0
    z[top] -= 0.006 * np.exp(-(x[top] / 0.02) ** 2)
    z[bot] += 0.018 * np.exp(-(x[bot] / 0.016) ** 2)    # nose notch
    outer = np.c_[x, z + eye_z]
    holes = [_ellipse(s * 0.034, eye_z - 0.001, 0.018, 0.0105)[::-1] for s in (1, -1)]
    P2, Q = _sheet_from_outline([outer] + holes, 0.0035)
    y0 = -0.112                        # in front of brow and nose bridge, flat
    V3 = np.c_[P2[:, 0], np.full(len(P2), y0), P2[:, 1]]
    V, F = _solidify(V3, Q, 0.003)
    return dict(V=V, F=F, kind="skinned", mode="conform", hide_body=False, color="mask", cage="head")


def chest_insignia(ref):
    """Flat 5-point star, 18 cm wide, 4 mm thick, held 1 cm off the sternum."""
    cz, R, r = 1.27, 0.09, 0.04
    ang = np.pi / 2 + np.arange(10) * np.pi / 5
    rad = np.where(np.arange(10) % 2 == 0, R, r)
    pts = np.c_[rad * np.cos(ang), cz + rad * np.sin(ang)]
    dense = []
    for i in range(10):
        a, b = pts[i], pts[(i + 1) % 10]
        for t in np.linspace(0, 1, 12, endpoint=False):
            dense.append(a + (b - a) * t)
    outline = np.array(dense)
    P2, Q = _sheet_from_outline([outline], 0.004)
    # flat plane just in front of the most forward chest point under the star
    V = ref["V"]
    m = (np.abs(V[:, 0]) < R) & (np.abs(V[:, 2] - cz) < R) & (V[:, 1] < 0)
    y0 = V[m, 1].min() - 0.01
    V3 = np.c_[P2[:, 0], np.full(len(P2), y0), P2[:, 1]]
    Vs, F = _solidify(V3, Q, 0.004)
    return dict(V=Vs, F=F, kind="skinned", mode="conform", hide_body=False, color="insignia", cage="body")


def _slice_loop(ref, center, u_axis, normal, n=128):
    """Closed loop where the plane (center, normal) meets the torso: rays from
    the center outward in the plane; first exit hit is the torso surface."""
    from mathutils import Vector
    tree = mo.bvh(ref["V"], ref["F"])
    u = u_axis / np.linalg.norm(u_axis)
    v = np.cross(normal, u); v /= np.linalg.norm(v)
    pts, nors = [], []
    for t in np.linspace(0, 2 * np.pi, n, endpoint=False):
        d = np.cos(t) * u + np.sin(t) * v
        loc, nor, _, _ = tree.ray_cast(Vector(center), Vector(d))
        if loc is None:
            raise RuntimeError("slice ray missed the torso")
        pts.append(np.array(loc)); nors.append(np.array(nor))
    pts, nors = np.array(pts), np.array(nors)
    # in-plane outward normal (keep the band perpendicular to the plane)
    nors -= np.outer(nors @ normal, normal)
    nors /= np.linalg.norm(nors, axis=1, keepdims=True)
    # smooth the loop a little so the band is not lumpy
    for _ in range(3):
        pts = 0.5 * pts + 0.25 * (np.roll(pts, 1, 0) + np.roll(pts, -1, 0))
    return pts, nors


def _band(pts, nors, axis, width, gap, thick):
    n = len(pts)
    axis = axis / np.linalg.norm(axis)
    rows = []
    for off, side in ((gap, -1), (gap, 1), (gap + thick, 1), (gap + thick, -1)):
        rows.append(pts + nors * off + axis * side * width / 2)
    V = np.vstack(rows)
    quads = []
    for r in range(4):
        r2 = (r + 1) % 4
        for i in range(n):
            j = (i + 1) % n
            quads.append((r * n + i, r * n + j, r2 * n + j, r2 * n + i))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bm = bmesh.new()
    vs = [bm.verts.new(tuple(p)) for p in V]
    for q in quads:
        bm.faces.new([vs[i] for i in q])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    # subdivide across the width so the band can bend
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    Vb = np.array([v.co[:] for v in bm.verts])
    Fb = np.array([[v.index for v in f.verts] for f in bm.faces], dtype=np.int64)
    bm.free()
    return Vb, Fb


def belt(ref):
    J = ref["J"]
    z = J["pelvis"][2] + 0.07
    c = np.array([0.0, (J["pelvis"][1] + J["spine_base"][1]) / 2, z])
    pts, nors = _slice_loop(ref, c, np.array([1.0, 0, 0]), np.array([0, 0, 1.0]), n=160)
    V, F = _band(pts, nors, np.array([0, 0, 1.0]), 0.045, 0.004, 0.005)
    belt_item = dict(V=V, F=F, kind="skinned", mode="press", hide_body=False, color="strap", cage="body")
    # rigid buckle centred on the front of the belt
    front = pts[np.argmin(pts[:, 1])]
    fn = nors[np.argmin(pts[:, 1])]
    ctr = front + fn * (0.004 + 0.005 + 0.008)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        v.co.x *= 0.075; v.co.y *= 0.016; v.co.z *= 0.058
    bmesh.ops.bevel(bm, geom=bm.verts[:] + bm.edges[:], offset=0.003, segments=2, affect="EDGES")
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    Vb = np.array([v.co[:] for v in bm.verts]) + ctr
    Fb = np.array([[v.index for v in f.verts] for f in bm.faces], dtype=np.int64)
    bm.free()
    buckle = dict(V=Vb, F=Fb, kind="rigid", mode="press", hide_body=False, color="rigid", cage="body")
    return belt_item, buckle


def shoulder_strap(ref):
    """Bandolier from the left shoulder top across the chest to the right hip."""
    J = ref["J"]
    A = (J["neck"] + J["upperarm_l"]) / 2 + np.array([0, 0, 0.05])
    Bp = J["thigh_r"] + np.array([-0.04, 0, 0.0])
    axis = Bp - A
    normal = np.cross(axis, [0, 1.0, 0]); normal /= np.linalg.norm(normal)
    c = (A + Bp) / 2
    c[1] = (J["spine_base"][1] + J["neck"][1]) / 2
    pts, nors = _slice_loop(ref, c, axis, normal, n=200)
    V, F = _band(pts, nors, normal, 0.05, 0.004, 0.005)
    return dict(V=V, F=F, kind="skinned", mode="press", hide_body=False, color="strap", cage="body")

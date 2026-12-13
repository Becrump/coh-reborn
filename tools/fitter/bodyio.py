"""Load a body file (FBX / glTF / .blend) into plain arrays (spec 5.1).

Output (dict of numpy arrays, saved as <body>.npz):
  V (n,3) rest-pose vertices in metres, Blender axes (x = character left,
  -y = front, z = up); F (m,3) triangles; W (n,B) skin weights on the
  canonical bones; J {joint: (3,)}; report (validation messages).
Import fails loudly: missing rig, unmapped joints, bad scale, too many tris.
"""
import os
import numpy as np
import bpy
import bmesh

from . import config, skeleton as sk


class ImportFailure(Exception):
    pass


def _clear():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def _import(path, collection=None):
    ext = os.path.splitext(path)[1].lower()
    if ext == ".blend":
        bpy.ops.wm.open_mainfile(filepath=path)
    elif ext == ".fbx":
        try:
            bpy.ops.import_scene.fbx(filepath=path)
        except RuntimeError:
            # the 5.x FBX importer can fail on light settings; retry without lights
            for o in list(bpy.data.objects):
                bpy.data.objects.remove(o)
            bpy.ops.import_scene.fbx(filepath=path, use_custom_props=False,
                                     use_image_search=False)
    elif ext in (".glb", ".gltf"):
        bpy.ops.import_scene.gltf(filepath=path)
    else:
        raise ImportFailure(f"unsupported file type {ext}")
    objs = [o for o in bpy.data.objects
            if not any(c.name == "glTF_not_exported" for c in o.users_collection)]
    if collection:
        objs = [o for o in objs if any(c.name == collection for c in o.users_collection)
                or o.type == "ARMATURE"]
    return objs


def load_body(path, collection=None, mesh_filter=None):
    _clear()
    objs = _import(path, collection)
    arms = [o for o in objs if o.type == "ARMATURE"]
    report = []
    if not arms:
        raise ImportFailure("no skeleton: body must be rigged to our skeleton or "
                            "auto-rigged first (spec 5.1)")
    arm = max(arms, key=lambda a: len(a.data.bones))
    meshes = [o for o in objs if o.type == "MESH" and o.find_armature() == arm]
    if mesh_filter:
        meshes = [m for m in meshes if mesh_filter(m.name)]
    if not meshes:
        raise ImportFailure("no mesh is skinned to the skeleton")

    bone_parent = {b.name: (b.parent.name if b.parent else None) for b in arm.data.bones}
    virtual_root = None
    if sk._norm(arm.name).split(".")[0] in sk.JOINT_ALIASES["pelvis"] and not any(
            sk._norm(b) in sk.JOINT_ALIASES["pelvis"] for b in bone_parent):
        # FBX importers can turn the root bone (Hips) into the armature object
        virtual_root = arm.name.split(".")[0]
        bone_parent = {b: (p if p is not None else virtual_root) for b, p in bone_parent.items()}
        bone_parent = {virtual_root: None, **bone_parent}
        report.append("pelvis taken from the armature object (FBX root bone)")
    jmap, missing = sk.map_rig(bone_parent)
    if missing:
        raise ImportFailure(f"rig joints not found: {missing}")
    owner = sk.rig_bone_to_canonical(bone_parent, jmap)

    arm.data.pose_position = "REST"
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    Vs, Fs, Ws = [], [], []
    off = 0
    nb = len(sk.BONE_NAMES)
    for m in meshes:
        ev = m.evaluated_get(dg)
        me = ev.to_mesh()
        n = len(me.vertices)
        if n != len(m.data.vertices):
            raise ImportFailure(f"{m.name}: modifiers change vertex count; cannot map weights")
        co = np.empty(n * 3)
        me.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        mw = np.array(m.matrix_world)
        co = co @ mw[:3, :3].T + mw[:3, 3]
        bm = bmesh.new()
        bm.from_mesh(me)
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        tris = np.array([[v.index for v in f.verts] for f in bm.faces], dtype=np.int64)
        bm.free()
        ev.to_mesh_clear()
        W = np.zeros((n, nb))
        gname = {g.index: g.name for g in m.vertex_groups}
        for v in m.data.vertices:
            for g in v.groups:
                b = gname.get(g.group)
                if b in owner and g.weight > 0:
                    W[v.index, owner[b]] += g.weight
        Vs.append(co)
        Fs.append(tris + off)
        Ws.append(W)
        off += n
    V = np.vstack(Vs)
    F = np.vstack(Fs)
    W = np.vstack(Ws)
    # auto-repair: weld vertices split at UV seams (Meshy/Tripo exports are
    # unwelded, which leaves every seam as an open edge)
    key = np.round(V / config.IMPORT["weld_m"]).astype(np.int64)
    _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
    inv = inv.ravel()
    if len(first) < len(V):
        Wn = np.zeros((len(first), W.shape[1]))
        np.add.at(Wn, inv, W)
        cnt = np.bincount(inv, minlength=len(first))[:, None]
        report.append(f"welded {len(V) - len(first)} duplicate vertices")
        V, W, F = V[first], Wn / cnt, inv[F]
        F = F[(F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 2] != F[:, 0])]
    s = W.sum(1)
    unweighted = s <= 1e-6
    if unweighted.mean() > 0.05:
        raise ImportFailure(f"{unweighted.mean():.0%} of vertices have no skin weights")
    if unweighted.any():
        report.append(f"warn: {int(unweighted.sum())} unweighted verts dropped")
    W[~unweighted] /= s[~unweighted, None]

    am = np.array(arm.matrix_world)
    J = {}
    for j, rb in jmap.items():
        if rb == virtual_root:
            J[j] = am[:3, 3].copy()
            continue
        h = np.array(arm.data.bones[rb].head_local)
        J[j] = am[:3, :3] @ h + am[:3, 3]

    # drop unweighted verts (and tris that use them)
    if unweighted.any():
        keep = ~unweighted
        remap = -np.ones(len(V), np.int64)
        remap[keep] = np.arange(keep.sum())
        F = F[keep[F].all(1)]
        F = remap[F]
        V, W = V[keep], W[keep]

    # facing: toes must point to -Y. Normalise by the skeleton, not per body.
    toe = (J["ball_l"] + J["ball_r"]) / 2 - (J["foot_l"] + J["foot_r"]) / 2
    if toe[1] > 0:
        R = sk.axis_angle([0, 0, 1], np.pi)
        V = V @ R.T
        J = {k: R @ v for k, v in J.items()}
        report.append("rotated 180 deg: body faced +Y")
    # side check: left joints must be on +X
    if J["upperarm_l"][0] < J["upperarm_r"][0]:
        raise ImportFailure("left/right swapped on the rig (left arm is on -X)")
    zmin = V[:, 2].min()
    V[:, 2] -= zmin
    for k in J:
        J[k] = J[k] - np.array([0, 0, zmin])

    h = V[:, 2].max()
    if not (config.IMPORT["min_height_m"] <= h <= config.IMPORT["max_height_m"]):
        raise ImportFailure(f"height {h:.2f} m out of range: wrong units?")
    if len(F) > config.IMPORT["max_triangles"]:
        raise ImportFailure(f"{len(F)} triangles > limit {config.IMPORT['max_triangles']}")

    _derive_tips(V, W, J)
    return dict(V=V, F=F, W=W, J=J, report=report, height=h,
                rig_bones=len(bone_parent), meshes=[m.name for m in meshes])


def _derive_tips(V, W, J):
    """Joints the rigs disagree on are taken from the mesh: crown of the head
    and the hand tips (furthest hand-weighted vertex along the forearm)."""
    hi = sk.BONE_INDEX["head"]
    head_v = V[W[:, hi] > 0.5]
    if len(head_v) < 20:
        raise ImportFailure("too few vertices weighted to the head")
    J["head_top"] = np.array([J["head"][0], J["head"][1], head_v[:, 2].max()])
    # head centre from the mesh (rigs disagree where the head bone starts)
    zc = J["neck"][2] + config.CAGE["head_cut_frac"] * (J["head"][2] - J["neck"][2])
    hv = head_v[head_v[:, 2] > zc]
    J["head_center"] = (hv.min(0) + hv.max(0)) / 2
    for s in sk.SIDES:
        hidx = sk.BONE_INDEX[f"hand_{s}"]
        hv = V[W[:, hidx] > 0.5]
        if len(hv) < 10:
            raise ImportFailure(f"too few vertices weighted to hand_{s}")
        d = J[f"hand_{s}"] - J[f"lowerarm_{s}"]
        d /= np.linalg.norm(d)
        proj = (hv - J[f"hand_{s}"]) @ d
        J[f"hand_tip_{s}"] = J[f"hand_{s}"] + d * max(proj.max(), 0.05)


def save(body, path):
    J = body["J"]
    np.savez_compressed(path, V=body["V"], F=body["F"], W=body["W"],
                        Jn=np.array(list(J.keys())), Jv=np.array(list(J.values())),
                        report=np.array(body["report"], dtype=object), height=body["height"])


def load(path):
    d = np.load(path, allow_pickle=True)
    J = {str(k): v for k, v in zip(d["Jn"], d["Jv"])}
    return dict(V=d["V"], F=d["F"], W=d["W"], J=J, report=list(d["report"]),
                height=float(d["height"]))

"""Stage 3: fit the cut pieces onto the base body and its skeleton.

blender -b --factory-startup --python refit.py -- --work <dir> --config slots.json

1. Uniform scale so the source is as tall as the base body.
2. Skeletal conform: pose the source rig so every mapped bone lies on the matching
   base bone (position, direction, length), then bake that pose into the pieces.
3. Skin weights: 'source' renames the character's own weights to base bones (unknown
   helper bones fold into their nearest known parent); 'base' copies weights from the
   base body surface (data transfer, nearest face interpolated).
4. fit=tight pulls a piece toward the body until it is within max_gap (smoothed
   displacement so the sculpted shape survives).
5. Push-out: skinned clothing that sits inside the body is pushed out to pushout_offset.
Rigid pieces lose their weights and are parented to their socket bone.
Writes <work>/refit.blend and <work>/refit.json.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy  # noqa: E402
from mathutils import Matrix, Vector  # noqa: E402
from mathutils.bvhtree import BVHTree  # noqa: E402
import pf_common as pf  # noqa: E402

NO_PUSHOUT = ("head", "face_detail", "hair", "helmet", "mask")


def chain_dirs(arm, inv, children):
    """canonical -> (head, primary dir (unnormalised)) in armature space."""
    out = {}
    for c, s in inv.items():
        b = arm.data.bones.get(s)
        if b is None:
            continue
        h = b.head_local.copy()
        ch = children.get(c)
        d = None
        if ch and ch in inv and inv[ch] in arm.data.bones:
            d = arm.data.bones[inv[ch]].head_local - h
        elif c == "head" and "neck_01" in inv:
            d = (h - arm.data.bones[inv["neck_01"]].head_local).normalized() * 0.18
        elif c.startswith("ball") and ("foot" + c[4:]) in inv:
            d = (h - arm.data.bones[inv["foot" + c[4:]]].head_local).normalized() * 0.06
        elif c.endswith(("_03_l", "_03_r")):
            prev = c.replace("_03_", "_02_")
            if prev in inv:
                d = (h - arm.data.bones[inv[prev]].head_local).normalized() * 0.02
        if d is None or d.length < 1e-5:
            d = b.tail_local - b.head_local
        out[c] = (h, d)
    return out


def lateral(arm, inv, c):
    def hd(n):
        return arm.data.bones[inv[n]].head_local if n in inv and inv[n] in arm.data.bones else None
    pairs = {
        "pelvis": ("thigh_l", "thigh_r"), "spine_01": ("thigh_l", "thigh_r"),
        "spine_03": ("clavicle_l", "clavicle_r"), "spine_05": ("clavicle_l", "clavicle_r"),
        "neck_01": ("clavicle_l", "clavicle_r"), "head": ("clavicle_l", "clavicle_r"),
        "hand_l": ("index_01_l", "pinky_01_l"), "hand_r": ("index_01_r", "pinky_01_r"),
    }
    if c in pairs:
        a, b = hd(pairs[c][0]), hd(pairs[c][1])
        if a is not None and b is not None:
            return a - b
    return None


def frame(p, s):
    p = p.normalized()
    s = (s - p * s.dot(p))
    if s.length < 1e-6:
        return None
    s.normalize()
    t = p.cross(s)
    return Matrix((p, s, t)).transposed()


def rot_between(ps, pt, ss=None, st=None):
    if ss is not None and st is not None:
        fs, ft = frame(ps, ss), frame(pt, st)
        if fs is not None and ft is not None:
            return ft @ fs.transposed()
    return ps.normalized().rotation_difference(pt.normalized()).to_matrix()


def conform(sarm, barm, mapping, report):
    bm = pf.bonemaps()
    children = bm["chain_children"]
    inv = {c: s for c, s in pf.canon_lookup(mapping).items() if c in barm.data.bones}
    src = chain_dirs(sarm, inv, children)
    tgt = chain_dirs(barm, {c: c for c in inv}, children)

    # The spine is fitted as one piece (pelvis -> neck), because spine bone spacing
    # differs a lot between rigs (UE4 has 3 spine bones, MetaHuman 5).
    torso = [c for c in ("pelvis", "spine_01", "spine_03", "spine_05") if c in src and c in tgt]
    if "pelvis" in src and "neck_01" in src and "neck_01" in tgt:
        Ps, Ns = src["pelvis"][0], src["neck_01"][0]
        Pt, Nt = tgt["pelvis"][0], tgt["neck_01"][0]
        Rt = rot_between(Ns - Ps, Nt - Pt, lateral(sarm, inv, "pelvis"), lateral(barm, {k: k for k in inv}, "pelvis"))
        kt = (Nt - Pt).length / max(1e-6, (Ns - Ps).length)
        for c in torso:
            hs, ds = src[c]
            tgt[c] = (Pt + Rt @ ((hs - Ps) * kt), Rt @ ds * kt)
        report["torso_scale"] = round(kt, 3)

    # Per-bone deformation: put the bone head on the target head, turn it onto the
    # target direction and stretch it along that direction to the target length.
    D = {}
    for c in inv:
        if c not in src or c not in tgt:
            continue
        hs, ds = src[c]
        ht, dt = tgt[c]
        R = rot_between(ds, dt, lateral(sarm, inv, c), lateral(barm, {k: k for k in inv}, c))
        k = dt.length / ds.length if ds.length > 1e-6 and c != "head" and not c.startswith("ball") else 1.0
        k = max(0.4, min(2.5, k))
        u = ds.normalized()
        S = Matrix.Identity(3) + (k - 1.0) * Matrix(((u.x * u.x, u.x * u.y, u.x * u.z),
                                                      (u.y * u.x, u.y * u.y, u.y * u.z),
                                                      (u.z * u.x, u.z * u.y, u.z * u.z)))
        D[inv[c]] = Matrix.Translation(ht) @ (R @ S).to_4x4() @ Matrix.Translation(-hs)
        report.setdefault("_moves", []).append((c, round((ht - hs).length, 4), round(k, 3)))
    # every other source bone follows its nearest mapped ancestor
    bone_D = {}
    for b in sarm.data.bones:
        x = b
        while x is not None and x.name not in D:
            x = x.parent
        bone_D[b.name] = D[x.name] if x is not None else Matrix.Identity(4)
    moved = report.pop("_moves", [])
    report["conform"] = {"bones": len(moved), "max_move_m": max(m[1] for m in moved) if moved else 0,
                         "length_ratios": {m[0]: m[2] for m in moved if abs(m[2] - 1) > 0.08}}
    return bone_D


def conform_mesh(ob, bone_D):
    """Linear-blend-skin the piece with the per-bone conform matrices (bakes the fit)."""
    names = {vg.index: vg.name for vg in ob.vertex_groups}
    me = ob.data
    for v in me.vertices:
        acc = Vector()
        tot = 0.0
        for g in v.groups:
            n = names.get(g.group)
            if n in bone_D and g.weight > 0:
                acc += (bone_D[n] @ v.co) * g.weight
                tot += g.weight
        if tot > 1e-6:
            v.co = acc / tot
    me.update()


def bake_armature(ob):
    """Detach a piece from the source rig (the conform skinning is done by conform_mesh)."""
    for m in list(ob.modifiers):
        if m.type == "ARMATURE":
            ob.modifiers.remove(m)
    mw = ob.matrix_world.copy()
    ob.parent = None
    ob.matrix_world = mw


def remap_source_weights(ob, sarm, barm, mapping):
    bnames = set(barm.data.bones.keys())
    target = {}
    for vg in ob.vertex_groups:
        n = vg.name
        t = None
        b = sarm.data.bones.get(n)
        while b is not None:
            if b.name in mapping and mapping[b.name] in bnames:
                t = mapping[b.name]
                break
            if b.name in bnames and b.name not in mapping:
                t = b.name
                break
            b = b.parent
        target[vg.index] = t or "pelvis"
    per_vert = []
    for v in ob.data.vertices:
        d = {}
        for g in v.groups:
            t = target.get(g.group)
            if t and g.weight > 0:
                d[t] = d.get(t, 0) + g.weight
        per_vert.append(d)
    for vg in list(ob.vertex_groups):
        ob.vertex_groups.remove(vg)
    groups = {}
    for vi, d in enumerate(per_vert):
        for t, w in d.items():
            g = groups.get(t) or ob.vertex_groups.new(name=t)
            groups[t] = g
            g.add([vi], w, "REPLACE")


BODY_W = None


def transfer_base_weights(ob, body, bvh):
    """Copy skin weights from the nearest point on the base body (barycentric over the face)."""
    global BODY_W
    from mathutils.interpolate import poly_3d_calc
    if BODY_W is None:
        BODY_W = pf.vertex_weights(body)
    bme = body.data
    for vg in list(ob.vertex_groups):
        ob.vertex_groups.remove(vg)
    groups = {}
    for v in ob.data.vertices:
        p = ob.matrix_world @ v.co
        loc, n, fi, dist = bvh.find_nearest(p)
        if loc is None:
            continue
        poly = bme.polygons[fi]
        vids = list(poly.vertices)
        cos = [body.matrix_world @ bme.vertices[i].co for i in vids]
        bw = poly_3d_calc(cos, loc)
        acc = {}
        for i, f in zip(vids, bw):
            for g, w in BODY_W[i].items():
                acc[g] = acc.get(g, 0) + w * f
        for g, w in acc.items():
            if w <= 1e-4:
                continue
            vg = groups.get(g) or ob.vertex_groups.new(name=g)
            groups[g] = vg
            vg.add([v.index], w, "REPLACE")


def clean_weights(ob, barm, max_infl):
    bn = set(barm.data.bones.keys())
    for vg in list(ob.vertex_groups):
        if vg.name not in bn:
            ob.vertex_groups.remove(vg)
    pf.select_only([ob])
    bpy.ops.object.mode_set(mode="WEIGHT_PAINT")
    bpy.ops.object.vertex_group_clean(group_select_mode="ALL", limit=0.005)
    bpy.ops.object.vertex_group_limit_total(group_select_mode="ALL", limit=max_infl)
    bpy.ops.object.vertex_group_normalize_all(group_select_mode="ALL", lock_active=False)
    bpy.ops.object.mode_set(mode="OBJECT")
    # remove empty groups
    used = set()
    for v in ob.data.vertices:
        for g in v.groups:
            if g.weight > 0:
                used.add(g.group)
    for vg in list(ob.vertex_groups):
        if vg.index not in used:
            ob.vertex_groups.remove(vg)
    unweighted = sum(1 for v in ob.data.vertices if not any(g.weight > 0 for g in v.groups))
    return unweighted


def body_bvh(body):
    dg = bpy.context.evaluated_depsgraph_get()
    be = body.evaluated_get(dg)
    me = be.to_mesh()
    verts = [be.matrix_world @ v.co for v in me.vertices]
    polys = [tuple(p.vertices) for p in me.polygons]
    be.to_mesh_clear()
    return BVHTree.FromPolygons(verts, polys)


def neighbours(me):
    nb = [[] for _ in me.vertices]
    for e in me.edges:
        a, b = e.vertices
        nb[a].append(b)
        nb[b].append(a)
    return nb


def smooth_field(disp, nb, iters):
    for _ in range(iters):
        new = []
        for i, d in enumerate(disp):
            if not nb[i]:
                new.append(d)
                continue
            s = Vector()
            for j in nb[i]:
                s += disp[j]
            new.append(d * 0.5 + (s / len(nb[i])) * 0.5)
        disp = new
    return disp


def signed(bvh, p):
    loc, n, _, dist = bvh.find_nearest(p)
    if loc is None:
        return None, None, None
    return (p - loc).dot(n), loc, n


def tighten(ob, bvh, max_gap):
    me = ob.data
    nb = neighbours(me)
    disp = []
    pulled = 0
    for v in me.vertices:
        p = ob.matrix_world @ v.co
        d, loc, n = signed(bvh, p)
        if d is not None and d > max_gap:
            disp.append(-n * (d - max_gap))
            pulled += 1
        else:
            disp.append(Vector())
    disp = smooth_field(disp, nb, 12)
    for v, d in zip(me.vertices, disp):
        v.co += d
    return pulled


def push_out(ob, bvh, offset):
    me = ob.data
    nb = neighbours(me)
    disp = []
    n_in = 0
    worst = 0.0
    for v in me.vertices:
        p = ob.matrix_world @ v.co
        d, loc, n = signed(bvh, p)
        if d is not None and d < offset and d > -0.08:
            disp.append(n * (offset - d))
            n_in += 1
            worst = max(worst, offset - d)
        else:
            disp.append(Vector())
    if n_in:
        sm = smooth_field(disp, nb, 4)
        # never push less than needed: keep the larger of raw and smoothed along the normal
        disp = [a if a.length > b.length else b for a, b in zip(disp, sm)]
        for v, d in zip(me.vertices, disp):
            v.co += d
    return n_in, worst


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--config", required=True)
    a = ap.parse_args(pf.script_args())
    cfg = pf.load_json(a.config)
    st = cfg["settings"]
    ing = pf.load_json(os.path.join(a.work, "ingest.json"))
    pf.open_blend(os.path.join(a.work, "cut.blend"))
    sarm = bpy.data.objects["SRC_rig"]
    barm = bpy.data.objects["BASE_rig"]
    body = bpy.data.objects["BASE_body"]
    parts = [o for o in bpy.data.collections["PARTS"].objects if o.type == "MESH"]
    src_meshes = [o for o in bpy.data.collections["SRC"].objects if o.type == "MESH"]
    for m in src_meshes:
        bpy.data.objects.remove(m)
    mapping = ing["bone_map"]
    report = {"parts": {}}

    s = ing["base_info"]["height_m"] / ing["source_info"]["height_m"] if st.get("height_match", True) else 1.0
    report["uniform_scale"] = round(s, 4)
    if abs(s - 1) > 1e-4:
        pf.scale_about_origin([sarm] + parts, s)
    bone_D = conform(sarm, barm, mapping, report)
    for ob in parts:
        bake_armature(ob)   # source rig is at rest: this only detaches the piece
        conform_mesh(ob, bone_D)

    # slot settings come from the config given to this stage (so refit can be re-run
    # with other weights/fit without cutting again)
    by_name = {}
    for sl in cfg["slots"]:
        by_name.setdefault(sl["name"], sl)
    for ob in parts:
        base_name = ob["pf_slot"][:-2] if ob["pf_slot"].endswith(("_l", "_r")) and ob["pf_slot"][:-2] in by_name else ob["pf_slot"]
        sl = by_name.get(base_name)
        if sl and ob["pf_kind"] == "skinned":
            ob["pf_weights"] = sl.get("weights", st.get("weights_default", "source"))
            ob["pf_fit"] = sl.get("fit", "conform")
            ob["pf_max_gap"] = sl.get("max_gap", 0.0)

    bvh = body_bvh(body)
    for ob in parts:
        info = {"kind": ob["pf_kind"], "verts": len(ob.data.vertices)}
        if ob["pf_kind"] == "rigid":
            for m in list(ob.modifiers):
                ob.modifiers.remove(m)
            for vg in list(ob.vertex_groups):
                ob.vertex_groups.remove(vg)
            sock = ob["pf_socket"] if ob["pf_socket"] in barm.data.bones else "pelvis"
            ob["pf_socket"] = sock
            # origin at the socket bone head, then parent to the bone keeping world transform
            head = barm.matrix_world @ barm.data.bones[sock].head_local
            me = ob.data
            me.transform(Matrix.Translation(-head))
            bone = barm.data.bones[sock]
            ob.parent = barm
            ob.parent_type = "BONE"
            ob.parent_bone = sock
            # bone parents sit at the bone tail; cancel the rest-pose parent matrix
            ob.matrix_parent_inverse = (barm.matrix_world @ bone.matrix_local @
                                        Matrix.Translation((0, bone.length, 0))).inverted()
            ob.matrix_basis = Matrix.Translation(head)
            info["socket"] = sock
        else:
            if ob["pf_weights"] == "base":
                transfer_base_weights(ob, body, bvh)
            else:
                remap_source_weights(ob, sarm, barm, mapping)
            if ob["pf_fit"] == "tight" and ob["pf_max_gap"] > 0:
                info["tight_pulled_verts"] = tighten(ob, bvh, float(ob["pf_max_gap"]))
            if ob["pf_slot"] not in NO_PUSHOUT and not ob["pf_drop"]:
                n_in, worst = push_out(ob, bvh, st.get("pushout_offset", 0.004))
                info["pushed_out_verts"] = n_in
                info["pushed_out_max_mm"] = round(worst * 1000, 1)
            info["unweighted_verts"] = clean_weights(ob, barm, st.get("max_influences", 8))
            info["bones_used"] = sorted(vg.name for vg in ob.vertex_groups)
            mod = ob.modifiers.new("Armature", "ARMATURE")
            mod.object = barm
            mw = ob.matrix_world.copy()
            ob.parent = barm
            ob.parent_type = "OBJECT"
            ob.matrix_world = mw
        report["parts"][ob["pf_slot"]] = info
        pf.log("refit %-14s %s" % (ob["pf_slot"], {k: v for k, v in info.items() if k != "bones_used"}))
    bpy.data.objects.remove(sarm)
    pf.save_json(os.path.join(a.work, "refit.json"), report)
    pf.save_blend(os.path.join(a.work, "refit.blend"))


main()

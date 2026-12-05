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
    """Keep base-skeleton bones only, drop tiny weights, keep the strongest max_infl, normalise.
    (Pure Python: the weight-paint operators left vertices unweighted on many-bone weights.)"""
    bn = set(barm.data.bones.keys())
    out = []
    for d in pf.vertex_weights(ob):
        d = {g: w for g, w in d.items() if g in bn and w >= 0.005}
        top = sorted(d.items(), key=lambda kv: -kv[1])[:max_infl]
        t = sum(w for _, w in top)
        out.append({g: w / t for g, w in top} if t > 0 else {})
    set_weights(ob, out)
    return sum(1 for d in out if not d)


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


def weights_of(ob):
    return pf.vertex_weights(ob)


def set_weights(ob, per_vert):
    for vg in list(ob.vertex_groups):
        ob.vertex_groups.remove(vg)
    groups = {}
    for vi, d in enumerate(per_vert):
        for g, w in d.items():
            if w <= 1e-4:
                continue
            vg = groups.get(g) or ob.vertex_groups.new(name=g)
            groups[g] = vg
            vg.add([vi], w, "REPLACE")


def base_weights_at(ob, body, bvh):
    """Per vertex: skin weights of the nearest base-body point (barycentric)."""
    global BODY_W
    from mathutils.interpolate import poly_3d_calc
    if BODY_W is None:
        BODY_W = pf.vertex_weights(body)
    bme = body.data
    out, dist = [], []
    for v in ob.data.vertices:
        p = ob.matrix_world @ v.co
        loc, n, fi, d = bvh.find_nearest(p)
        acc = {}
        if loc is not None:
            vids = list(bme.polygons[fi].vertices)
            bw = poly_3d_calc([body.matrix_world @ bme.vertices[i].co for i in vids], loc)
            for i, f in zip(vids, bw):
                for g, w in BODY_W[i].items():
                    acc[g] = acc.get(g, 0) + w * f
        out.append(acc)
        dist.append(d if loc is not None else 1.0)
    return out, dist


def smooth_weights(ob, per_vert, iters=3, keep=0.5):
    nb = neighbours(ob.data)
    for _ in range(iters):
        new = []
        for i, d in enumerate(per_vert):
            if not nb[i]:
                new.append(d)
                continue
            acc = {g: w * keep for g, w in d.items()}
            f = (1 - keep) / len(nb[i])
            for j in nb[i]:
                for g, w in per_vert[j].items():
                    acc[g] = acc.get(g, 0) + w * f
            new.append(acc)
        per_vert = new
    return per_vert


def blend_weights(ob, sarm, barm, mapping, body, bvh, near=0.01, far=0.08, smooth=8):
    """Close to the skin a piece moves like the skin (base-body weights); further out it keeps
    the character's own weights (loose cloth, plates). Then a light smoothing pass."""
    remap_source_weights(ob, sarm, barm, mapping)
    src = weights_of(ob)
    base, dist = base_weights_at(ob, body, bvh)
    out = []
    for s_w, b_w, d in zip(src, base, dist):
        t = (d - near) / (far - near)
        t = 0.0 if t < 0 else 1.0 if t > 1 else t
        a = 1.0 - t * t * (3 - 2 * t)     # 1 near the skin, 0 far out
        acc = {}
        ss, bs = sum(s_w.values()) or 1.0, sum(b_w.values()) or 1.0
        for g, w in s_w.items():
            acc[g] = acc.get(g, 0) + (1 - a) * w / ss
        for g, w in b_w.items():
            acc[g] = acc.get(g, 0) + a * w / bs
        out.append(acc)
    set_weights(ob, smooth_weights(ob, out, iters=smooth))


BARM = None


def head_verts(body, barm, above):
    """Base-body vertices of the head: above the top of the neck (+above m), near the head bone."""
    h = barm.matrix_world @ barm.data.bones["head"].head_local
    out = []
    for v in body.data.vertices:
        p = body.matrix_world @ v.co
        if p.z > h.z + above and (Vector((p.x, p.y)) - Vector((h.x, h.y))).length < 0.16:
            out.append(p)
    return out


def head_closure(region, barm, cut_above=0.03):
    """Share of directions from the head centre (above the neck seam) in which the head pieces
    close the head. A replacement head must be closed: a face-only mask scores low."""
    import math
    hb = barm.matrix_world @ barm.data.bones["head"].head_local
    c = hb + Vector((0, 0, 0.09))
    verts, polys = [], []
    for ob in region:
        o = len(verts)
        verts += [ob.matrix_world @ v.co for v in ob.data.vertices]
        polys += [tuple(o + i for i in p.vertices) for p in ob.data.polygons]
    if not polys:
        return 0.0
    gb = BVHTree.FromPolygons(verts, polys)
    n, hit = 0, 0
    for k in range(600):                    # Fibonacci sphere
        z = 1 - 2 * (k + 0.5) / 600
        r = math.sqrt(max(0.0, 1 - z * z))
        a = k * 2.399963
        d = Vector((r * math.cos(a), r * math.sin(a), z))
        # only directions that leave the head above the neck seam
        if c.z + d.z * 0.12 < hb.z + cut_above:
            continue
        n += 1
        if gb.ray_cast(c, d, 0.35)[0] is not None:
            hit += 1
    return hit / max(1, n)


def _ray_ratios(pieces, c, targets):
    verts, polys = [], []
    for ob in pieces:
        o = len(verts)
        verts += [ob.matrix_world @ v.co for v in ob.data.vertices]
        polys += [tuple(o + i for i in p.vertices) for p in ob.data.polygons]
    if not polys:
        return []
    gb = BVHTree.FromPolygons(verts, polys)
    out = []
    for p in targets:
        d = p - c
        hit = gb.ray_cast(c, d.normalized(), 0.4)
        if hit[0] is not None:
            out.append(d.length / max(1e-4, (hit[0] - c).length))
    out.sort()
    return out


def _scale_about(pieces, c, s, z0, z1):
    """Scale about c by s, fading to no scaling below z0 (so the neck seam stays put)."""
    for ob in pieces:
        mw, inv = ob.matrix_world, ob.matrix_world.inverted()
        for v in ob.data.vertices:
            p = mw @ v.co
            t = (p.z - z0) / (z1 - z0)
            t = 0.0 if t < 0 else 1.0 if t > 1 else t
            k = 1.0 + (s - 1.0) * t * t * (3 - 2 * t)
            v.co = inv @ (c + (p - c) * k)
        ob.data.update()


def fit_head(region, head, gear, barm, body):
    """1) Size the character's head to the base head (rays from the head centre: median ratio of
    base skin to character skin), fading out down the neck. 2) Grow hair/helmet/mask a little more
    if the base cranium still shows through (90th percentile ratio). Returns (head_s, gear_s)."""
    hb = barm.matrix_world @ barm.data.bones["head"].head_local
    c = hb + Vector((0, 0, 0.09))
    z0, z1 = hb.z - 0.01, hb.z + 0.05
    s_head = 1.0
    if head:
        r = _ray_ratios(head, c, head_verts(body, barm, 0.03))
        if len(r) > 50:
            s_head = max(0.8, min(1.5, r[len(r) // 2]))
            _scale_about(region, c, s_head, z0, z1)
    s_gear = 1.0
    if gear:
        r = _ray_ratios(gear, c, head_verts(body, barm, 0.08))
        if len(r) > 50:
            s_gear = max(1.0, min(1.25, r[int(0.9 * (len(r) - 1))] * 1.03))
            if s_gear > 1.0001:
                _scale_about(gear, c, s_gear, z0, z1)
    return round(s_head, 3), round(s_gear, 3)


def pose_aware_pushout(skinned, rigid, barm, body, poses, offset, rounds=2, cap=0.04):
    """Push pieces out of the body where it comes through them in any stress pose.
    Skinned: per-vertex, along the rest-pose body normal, smoothed. Rigid: one shift in the
    socket bone's frame. Returns {slot: {"moved_verts", "max_mm"}}."""
    from pf_pose import apply_pose, reset_pose, eval_mesh
    rep = {}
    rest_bvh = body_bvh(body)
    total = {ob.name: [0.0] * len(ob.data.vertices) for ob in skinned}
    for rnd in range(rounds):
        need = {ob.name: [0.0] * len(ob.data.vertices) for ob in skinned}
        shift = {ob.name: Vector() for ob in rigid}
        for pname, ops in poses.items():
            if not ops:
                continue
            apply_pose(barm, ops)
            bv, bp, _ = eval_mesh(body)
            pb = BVHTree.FromPolygons(bv, bp)
            for ob in skinned:
                pv, _, _ = eval_mesh(ob)
                nd = need[ob.name]
                for i, p in enumerate(pv):
                    loc, n, _, _ = pb.find_nearest(p)
                    if loc is None:
                        continue
                    d = (p - loc).dot(n)
                    if -0.06 < d < offset:
                        nd[i] = max(nd[i], offset - d)
            for ob in rigid:
                pv, _, _ = eval_mesh(ob)
                acc, cnt = Vector(), 0
                for p in pv[::max(1, len(pv) // 1500)]:
                    loc, n, _, _ = pb.find_nearest(p)
                    if loc is None:
                        continue
                    d = (p - loc).dot(n)
                    if -0.06 < d < offset:
                        acc += n * (offset - d)
                        cnt += 1
                if cnt:
                    bone = barm.pose.bones[ob.parent_bone]
                    local = (barm.matrix_world @ bone.matrix).to_3x3().inverted() @ (acc / cnt)
                    if local.length > shift[ob.name].length:
                        shift[ob.name] = local
        reset_pose(barm)
        for ob in skinned:
            nd = need[ob.name]
            tot = total[ob.name]
            disp = []
            for i, v in enumerate(ob.data.vertices):
                amt = min(nd[i], cap - tot[i])
                if amt <= 0:
                    disp.append(Vector())
                    continue
                loc, n, _, _ = rest_bvh.find_nearest(ob.matrix_world @ v.co)
                disp.append(n * amt if loc is not None else Vector())
            nb = neighbours(ob.data)
            sm = smooth_field(disp, nb, 4)
            disp = [a if a.length > b.length else b for a, b in zip(disp, sm)]
            inv = ob.matrix_world.inverted().to_3x3()
            moved = 0
            for i, (v, d) in enumerate(zip(ob.data.vertices, disp)):
                if d.length > 1e-5:
                    v.co += inv @ d
                    tot[i] += d.length
                    moved += 1
            ob.data.update()
            r = rep.setdefault(ob["pf_slot"], {"moved_verts": 0, "max_mm": 0.0})
            r["moved_verts"] = max(r["moved_verts"], moved)
            r["max_mm"] = round(max(tot) * 1000, 1) if tot else 0.0
        for ob in rigid:
            sh = shift[ob.name]
            if sh.length < 1e-5:
                continue
            if sh.length > 0.025:
                sh = sh.normalized() * 0.025
            bone = barm.data.bones[ob.parent_bone]
            world = (barm.matrix_world @ bone.matrix_local).to_3x3() @ sh
            ob.data.transform(Matrix.Translation(world))   # mesh is in socket-head space at rest
            ob.data.update()
            r = rep.setdefault(ob["pf_slot"], {"shift_mm": 0.0})
            r["shift_mm"] = round(r.get("shift_mm", 0.0) + sh.length * 1000, 1)
        bpy.context.view_layer.update()
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--config", required=True)
    ap.add_argument("--poses", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "poses.json"))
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
    # head: size the character's head (and everything on it) to the base head, then check that
    # it really is a whole head. A face-only mask cannot replace the base head: drop it with the
    # eyes/teeth/lashes that belong to that face, keep hair/helmets for the base head.
    global BARM
    BARM = barm
    region = [o for o in parts if o["pf_slot"] in ("head", "face_detail", "hair", "helmet", "mask") and not o["pf_drop"]]
    heads = [o for o in region if o["pf_slot"] == "head"]
    gear = [o for o in region if o["pf_slot"] in ("hair", "helmet", "mask")]
    if region and st.get("fit_head", True):
        s_head, s_gear = fit_head(region, heads, gear, barm, body)
        report["head_scale"], report["head_gear_scale"] = s_head, s_gear
        pf.log("head region scaled x%.3f, hair/helmet x%.3f more" % (s_head, s_gear))
    if heads:
        cov = head_closure([o for o in region if o["pf_slot"] in ("head", "hair", "helmet", "mask")], barm)
        report["head_closure"] = round(cov, 3)
        pf.log("head pieces close %.0f%% of the head" % (cov * 100))
        if cov < st.get("head_min_closure", 0.9):
            for o in parts:
                if o["pf_slot"] in ("head", "face_detail"):
                    o["pf_drop"] = 1
                    o["pf_drop_reason"] = "not a whole head: head+hair close only %d%% of it" % round(cov * 100)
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
            elif ob["pf_weights"] == "blend":
                blend_weights(ob, sarm, barm, mapping, body, bvh)
            else:
                remap_source_weights(ob, sarm, barm, mapping)
            if ob["pf_fit"] == "tight" and ob["pf_max_gap"] > 0:
                info["tight_pulled_verts"] = tighten(ob, bvh, float(ob["pf_max_gap"]))
            if ob["pf_slot"] not in NO_PUSHOUT and not ob["pf_drop"] or (ob["pf_slot"] == "hair" and not ob["pf_drop"]):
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
    # stress-pose push-out (the body bulges and turns into pieces in crouch, twist, punch...)
    if st.get("pose_pushout", True):
        poses = pf.load_json(a.poses)
        poses = {k: v for k, v in poses.items() if not k.startswith("_")}
        sk = [o for o in parts if o["pf_kind"] == "skinned" and not o["pf_drop"]
              and o["pf_slot"] not in NO_PUSHOUT + ("cape",)]
        rg = [o for o in parts if o["pf_kind"] == "rigid" and not o["pf_drop"] and o["pf_slot"] != "weapon"]
        rep = pose_aware_pushout(sk, rg, barm, body, poses, st.get("pose_pushout_offset", 0.003))
        for slot, r in rep.items():
            report["parts"].setdefault(slot, {})["pose_pushout"] = r
        pf.log("pose push-out", rep)
    for ob in parts:
        if ob.get("pf_drop_reason"):
            report["parts"].setdefault(ob["pf_slot"], {})["dropped"] = ob["pf_drop_reason"]
    bpy.data.objects.remove(sarm)
    pf.save_json(os.path.join(a.work, "refit.json"), report)
    pf.save_blend(os.path.join(a.work, "refit.blend"))


if __name__ == "__main__":
    main()

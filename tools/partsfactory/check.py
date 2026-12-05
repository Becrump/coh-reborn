"""Stage 4: stress-test every piece on the base body and render close-up contact tiles.

blender -b --factory-startup --python check.py -- --work <dir> [--poses poses.json] [--res 320]

For each pose in poses.json the base rig is posed and every piece is measured:
  stretch  edges longer than 1.6x / shorter than 0.55x their rest length (skinned pieces)
  poke     base-body vertices that come out through a covering piece (clipping), mm
  sink     piece vertices more than 5 mm inside the body
  gap      closest distance from the piece to the body (floating gear), mm
Writes <work>/check/check.json, tiles in <work>/check/tiles and layout_*.json for sheet.py.
"""
import argparse
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy  # noqa: E402
from mathutils import Matrix, Vector  # noqa: E402
from mathutils.bvhtree import BVHTree  # noqa: E402
import pf_common as pf  # noqa: E402
import pf_render as pr  # noqa: E402

NOT_COVERING = ("head", "face_detail", "hair", "cape", "coat", "helmet", "mask", "weapon", "offhand", "body_skin")
REPLACES_HEAD = ("head", "face_detail", "hair")  # these sit inside the base head on purpose
LIMITS = {"stretch_pct": 1.0, "stretch_max": 2.2, "poke_count": 25, "poke_mm": 6.0, "sink_pct": 3.0, "gap_mm_rigid": 15.0}


def reset_pose(arm):
    for pb in arm.pose.bones:
        pb.matrix_basis.identity()
    bpy.context.view_layer.update()


def bone_dir(arm, pb):
    """Direction of a bone toward its chain child (bone Y axes differ between rigs)."""
    ch = pf.bonemaps()["chain_children"].get(pb.name)
    cpb = arm.pose.bones.get(ch) if ch else None
    if cpb is not None and (cpb.head - pb.head).length > 1e-4:
        return (cpb.head - pb.head).normalized()
    return (pb.matrix.to_3x3() @ Vector((0, 1, 0))).normalized()


def apply_pose(arm, ops):
    reset_pose(arm)
    errs = []
    for op in ops:
        pb = arm.pose.bones.get(op["bone"])
        if pb is None:
            continue
        bpy.context.view_layer.update()
        M = pb.matrix.copy()
        h = M.to_translation()
        if "aim" in op:
            cur = bone_dir(arm, pb)
            want = Vector(op["aim"]).normalized()
            R = cur.rotation_difference(want).to_matrix().to_4x4()
            pb.matrix = Matrix.Translation(h) @ R @ Matrix.Translation(-h) @ M
        elif "rot" in op:
            ax, deg = op["rot"]
            R = Matrix.Rotation(math.radians(deg), 4, Vector(ax))
            pb.matrix = Matrix.Translation(h) @ R @ Matrix.Translation(-h) @ M
        elif "move" in op:
            pb.matrix = Matrix.Translation(Vector(op["move"])) @ M
        bpy.context.view_layer.update()
        if "aim" in op:
            got = bone_dir(arm, pb)
            errs.append(math.degrees(got.angle(Vector(op["aim"]).normalized())))
    return max(errs) if errs else 0.0


def eval_mesh(ob):
    dg = bpy.context.evaluated_depsgraph_get()
    oe = ob.evaluated_get(dg)
    me = oe.to_mesh()
    verts = [oe.matrix_world @ v.co for v in me.vertices]
    polys = [tuple(p.vertices) for p in me.polygons]
    edges = [tuple(e.vertices) for e in me.edges]
    oe.to_mesh_clear()
    return verts, polys, edges


def signed_to(bvh, p):
    loc, n, _, d = bvh.find_nearest(p)
    if loc is None:
        return None
    return (p - loc).dot(n)


def measure(part, kind, slot, rest, body_bvh, body_verts, covered):
    verts, polys, edges = eval_mesh(part)
    out = {}
    if kind == "skinned" and rest is not None:
        rv = rest["verts"]
        bad = 0
        worst = 1.0
        for a, b in edges:
            l0 = (rv[a] - rv[b]).length
            if l0 < 1e-5:
                continue
            r = (verts[a] - verts[b]).length / l0
            worst = max(worst, r, 1.0 / max(r, 1e-6))
            if r > 1.6 or r < 0.55:
                bad += 1
        out["stretch_pct"] = round(100.0 * bad / max(1, len(edges)), 2)
        out["stretch_max"] = round(worst, 2)
    # sink + gap against the posed body
    sink = 0
    gap = 1e9
    step = max(1, len(verts) // 4000)
    sample = verts[::step]
    for p in sample:
        loc, n, _, d = body_bvh.find_nearest(p)
        if loc is None:
            continue
        s = (p - loc).dot(n)
        if s < -0.005:
            sink += 1
        gap = min(gap, max(0.0, s))
    out["sink_pct"] = round(100.0 * sink / max(1, len(sample)), 2)
    out["gap_mm"] = round(gap * 1000, 1) if gap < 1e8 else None
    # poke: covered body verts that come out through the piece
    if covered:
        pbvh = BVHTree.FromPolygons(verts, polys)
        pk = 0
        worst = 0.0
        for vi in covered:
            s = signed_to(pbvh, body_verts[vi])
            if s is not None and s > 0.002:
                pk += 1
                worst = max(worst, s)
        out["poke_count"] = pk
        out["poke_mm"] = round(worst * 1000, 1)
    flags = []
    if out.get("stretch_pct", 0) > LIMITS["stretch_pct"] or out.get("stretch_max", 0) > LIMITS["stretch_max"]:
        flags.append("stretch")
    if out.get("poke_count", 0) > LIMITS["poke_count"] or out.get("poke_mm", 0) > LIMITS["poke_mm"]:
        flags.append("clip")
    if out["sink_pct"] > LIMITS["sink_pct"] and slot not in REPLACES_HEAD:
        flags.append("sink")
    if kind == "rigid" and out["gap_mm"] is not None and out["gap_mm"] > LIMITS["gap_mm_rigid"] and slot not in ("weapon", "offhand"):
        flags.append("float")
    out["flags"] = flags
    return out, verts


def covered_body_verts(part, body_verts):
    """Body vertices that lie under (inside) a covering piece at rest, within 4 cm of it."""
    verts, polys, _ = eval_mesh(part)
    if not polys:
        return []
    pbvh = BVHTree.FromPolygons(verts, polys)
    out = []
    for i, p in enumerate(body_verts):
        loc, n, _, d = pbvh.find_nearest(p, 0.04)
        if loc is not None and (p - loc).dot(n) < 0:
            out.append(i)
    return out


def focus_bbox(verts, pad=0.04):
    lo = Vector((min(v.x for v in verts), min(v.y for v in verts), min(v.z for v in verts)))
    hi = Vector((max(v.x for v in verts), max(v.y for v in verts), max(v.z for v in verts)))
    return lo - Vector((pad, pad, pad)), hi + Vector((pad, pad, pad))


def bone_box(arm, names, r=0.12):
    pts = []
    for n in names:
        pb = arm.pose.bones.get(n)
        if pb:
            pts.append(arm.matrix_world @ pb.head)
            pts.append(arm.matrix_world @ pb.tail)
    if not pts:
        return Vector((-0.3, -0.3, 0)), Vector((0.3, 0.3, 1.8))
    return focus_bbox(pts, r)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--poses", default=os.path.join(pf.HERE, "poses.json"))
    ap.add_argument("--res", type=int, default=320)
    ap.add_argument("--name", default=None)
    a = ap.parse_args(pf.script_args())
    poses = {k: v for k, v in pf.load_json(a.poses).items() if not k.startswith("_")}
    pf.open_blend(os.path.join(a.work, "refit.blend"))
    name = a.name or os.path.basename(os.path.normpath(a.work))
    out_dir = os.path.join(a.work, "check")
    tiles = os.path.join(out_dir, "tiles")
    arm = bpy.data.objects["BASE_rig"]
    body = bpy.data.objects["BASE_body"]
    parts = sorted([o for o in bpy.data.collections["PARTS"].objects if o.type == "MESH" and not o.get("pf_drop")],
                   key=lambda o: o.name)
    for o in bpy.data.objects:
        if o.type == "MESH" and o not in parts and o != body:
            o.hide_render = True
    cam = pr.setup(a.res)
    body.color = (0.62, 0.62, 0.64, 1)
    for i, o in enumerate(parts):
        o.color = pr.slot_color(o["pf_slot"], i)

    reset_pose(arm)
    body_rest, _, _ = eval_mesh(body)
    rest = {}
    covered = {}
    for o in parts:
        v, _, _ = eval_mesh(o)
        rest[o.name] = {"verts": v}
        covered[o.name] = covered_body_verts(o, body_rest) if (o["pf_kind"] == "skinned" and o["pf_slot"] not in NOT_COVERING) else []

    result = {"character": name, "limits": LIMITS, "poses": list(poses), "parts": {}, "pose_aim_error_deg": {}}
    part_rows = {o.name: [] for o in parts}
    asm_rows = []
    views = ("q_front_l", "q_back_r")
    for pose, ops in poses.items():
        result["pose_aim_error_deg"][pose] = round(apply_pose(arm, ops), 2)
        bv, bp, _ = eval_mesh(body)
        bbvh = BVHTree.FromPolygons(bv, bp)
        # assembled renders
        for o in parts:
            o.hide_render = False
        body.hide_render = False
        lo, hi = pr.eval_bbox(parts + [body])
        ts = []
        for v in ("front", "q_front_l", "left", "back"):
            p = os.path.join(tiles, "asm_%s_%s.png" % (pose, v))
            pr.frame(cam, lo, hi, v, 1.02)
            pr.render(p)
            ts.append({"img": p, "label": "%s %s" % (pose, v)})
        asm_rows.append({"label": pose, "tiles": ts})
        # per piece
        for o in parts:
            m, verts = measure(o, o["pf_kind"], o["pf_slot"], rest[o.name] if pose != "rest" else None,
                               bbvh, bv, covered[o.name])
            result["parts"].setdefault(o["pf_slot"], {"kind": o["pf_kind"], "socket": o.get("pf_socket", ""),
                                                      "poses": {}})["poses"][pose] = m
            for q in parts:
                q.hide_render = q is not o
            flo, fhi = focus_bbox(verts, 0.06)
            ts = []
            for v in views:
                p = os.path.join(tiles, "%s_%s_%s.png" % (o["pf_slot"], pose, v))
                pr.frame(cam, flo, fhi, v, 1.0)
                pr.render(p)
                ts.append({"img": p, "label": "%s %s %s" % (pose, v, " ".join(m["flags"])), "flag": bool(m["flags"])})
            part_rows[o.name].append((pose, ts, m))
    # close-ups of joints and seams on the assembled character
    close = []
    spots = [("head", ["head", "neck_01"], ["rest", "twist"], ("front", "left", "back")),
             ("hands", ["hand_l", "lowerarm_l"], ["rest", "punch"], ("q_front_l", "q_back_l")),
             ("hands", ["hand_r", "lowerarm_r"], ["rest", "punch"], ("q_front_r", "q_back_r")),
             ("shoulders", ["clavicle_l", "upperarm_l"], ["arms_up", "t_pose"], ("q_front_l", "q_back_l")),
             ("elbows", ["lowerarm_r", "upperarm_r"], ["punch", "arms_up"], ("q_front_r", "right")),
             ("knees", ["calf_l", "thigh_l"], ["crouch", "kick"], ("q_front_l", "left")),
             ("knees", ["calf_r", "thigh_r"], ["crouch", "kick"], ("q_front_r", "right")),
             ("waist", ["pelvis", "spine_01", "spine_03"], ["twist", "crouch"], ("front", "back"))]
    for o in parts:
        o.hide_render = False
    for label, bones, ps, vs in spots:
        for pose in ps:
            apply_pose(arm, poses.get(pose, []))
            lo, hi = bone_box(arm, bones, 0.1)
            ts = []
            for v in vs:
                p = os.path.join(tiles, "close_%s_%s_%s_%s.png" % (label, bones[0], pose, v))
                pr.frame(cam, lo, hi, v, 1.0)
                pr.render(p)
                ts.append({"img": p, "label": "%s %s" % (pose, v)})
            close.append({"label": "%s %s\n%s" % (label, bones[0], pose), "tiles": ts})
    # turntable at rest
    reset_pose(arm)
    lo, hi = pr.eval_bbox(parts + [body])
    turn = []
    for v in ("front", "q_front_l", "left", "q_back_l", "back", "q_back_r", "right", "q_front_r"):
        p = os.path.join(tiles, "turn_%s.png" % v)
        pr.frame(cam, lo, hi, v, 1.02)
        pr.render(p)
        turn.append({"img": p, "label": v})

    # summaries
    for slot, info in result["parts"].items():
        fl = sorted({f for m in info["poses"].values() for f in m["flags"]})
        info["flags"] = fl
        worst = {}
        for k in ("stretch_pct", "stretch_max", "poke_count", "poke_mm", "sink_pct", "gap_mm"):
            vals = [m[k] for m in info["poses"].values() if m.get(k) is not None]
            if vals:
                worst[k] = max(vals)
        info["worst"] = worst
    pf.save_json(os.path.join(out_dir, "check.json"), result)

    legend = [[o["pf_slot"], [round(c, 3) for c in o.color[:3]]] for o in parts]
    pf.save_json(os.path.join(out_dir, "layout_assembled.json"), {
        "title": "%s: assembled on base body (stress poses)" % name, "legend": legend,
        "rows": [{"label": "turntable", "tiles": turn}] + asm_rows})
    pf.save_json(os.path.join(out_dir, "layout_closeups.json"), {
        "title": "%s: close-ups (head, hands, joints, seams)" % name, "rows": close})
    for o in parts:
        slot = o["pf_slot"]
        info = result["parts"][slot]
        rows = []
        for pose, ts, m in part_rows[o.name]:
            note = "  ".join("%s %s" % (k, v) for k, v in m.items() if k != "flags" and v is not None)
            rows.append({"label": pose, "tiles": ts, "note": note.replace("  ", "\n"), "flag": bool(m["flags"])})
        pf.save_json(os.path.join(out_dir, "layout_part_%s.json" % slot), {
            "title": "%s: %s (%s%s)  flags: %s" % (name, slot, o["pf_kind"],
                                                  (", socket " + o["pf_socket"]) if o["pf_kind"] == "rigid" else "",
                                                  ", ".join(info["flags"]) or "none"),
            "rows": rows})
    pf.log("check done:", {s: i["flags"] for s, i in result["parts"].items()})
    pf.log("pose aim error deg:", result["pose_aim_error_deg"])


main()

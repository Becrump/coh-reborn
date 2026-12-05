"""Stage 1: load a rigged character and the base body, normalise both, report.

blender -b --factory-startup --python ingest.py -- --src <fbx|glb> --base <fbx> --work <dir>

Writes <work>/ingest.blend (collections SRC and BASE, metres, facing -Y, feet on z=0)
and <work>/ingest.json (skeleton, convention, bone map, material slots, islands, scale).
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy  # noqa: E402
from mathutils import Vector  # noqa: E402
import pf_common as pf  # noqa: E402


def normalise(objs, label, mapping=None, want_height=None):
    arm = pf.armature_of(objs)
    if arm is not None:
        # imported files can carry a posed frame: work from the rest pose only
        if arm.animation_data:
            arm.animation_data.action = None
        for pb in arm.pose.bones:
            pb.matrix_basis.identity()
        bpy.context.view_layer.update()
    meshes = pf.skinned_meshes(objs, arm)
    # drop stray objects (empties, cameras, unskinned helpers stay if mesh)
    pf.apply_transforms([o for o in objs if o.type in ("ARMATURE", "MESH")])
    lo, hi = pf.world_bbox(meshes)
    h = hi.z - lo.z
    unit_scale = 1.0
    if h > 20:          # authored in centimetres
        unit_scale = 0.01
    elif h < 0.2:       # authored in decimetres or tiny
        unit_scale = 10.0
    if want_height:
        unit_scale = want_height / h
    if abs(unit_scale - 1.0) > 1e-6:
        pf.scale_about_origin([o for o in objs if o.type in ("ARMATURE", "MESH")], unit_scale)
    turned = 0.0
    if arm is not None and mapping is not None:
        turned = pf.rotate_to_face_minus_y([o for o in objs if o.type in ("ARMATURE", "MESH")], arm, mapping)
    lo, hi = pf.world_bbox(meshes)
    inv = pf.canon_lookup(mapping or {})
    cx, cy = (lo.x + hi.x) / 2, (lo.y + hi.y) / 2
    if arm is not None and "pelvis" in inv:
        p = pf.bone_world(arm, inv["pelvis"])
        cx, cy = p.x, p.y
    pf.translate([o for o in objs if o.type in ("ARMATURE", "MESH")], Vector((-cx, -cy, -lo.z)))
    lo, hi = pf.world_bbox(meshes)
    pf.log(label, "height %.3f m, unit scale x%g, turned %.1f deg" % (hi.z - lo.z, unit_scale, turned))
    return arm, meshes, {"height_m": round(hi.z - lo.z, 4), "unit_scale": unit_scale, "turned_deg": round(turned, 2),
                         "bbox_min": [round(x, 4) for x in lo], "bbox_max": [round(x, 4) for x in hi]}


def apply_grip_pose(sarm, smeshes, anim_path, pattern):
    """Weapon/shield bones are often posed by animations, not in the bind pose (Paragon holds
    the sword in the idle, not in the reference pose). Copy those bones' local pose from the
    first frame of a grip animation and make it the rest pose of the pieces."""
    import re
    rx = re.compile(pattern, re.I)
    before = set(bpy.data.objects)
    pf.import_any(anim_path)
    new = [o for o in bpy.data.objects if o not in before]
    aarm = pf.armature_of(new)
    got = {}
    if aarm is not None and aarm.animation_data and aarm.animation_data.action:
        bpy.context.scene.frame_set(int(aarm.animation_data.action.frame_range[0]))
        bpy.context.view_layer.update()
        for pb in sarm.pose.bones:
            if rx.search(pb.name) and pb.name in aarm.pose.bones:
                pb.matrix_basis = aarm.pose.bones[pb.name].matrix_basis.copy()
                got[pb.name] = [round(x, 1) for x in pb.matrix_basis.to_euler()]
    for o in new:
        bpy.data.objects.remove(o)
    if not got:
        pf.log("grip pose: no matching animated bones in", anim_path)
        return got
    bpy.context.view_layer.update()
    # bake the posed mesh, then make the pose the new rest
    for m in smeshes:
        mod = next((md for md in m.modifiers if md.type == "ARMATURE"), None)
        if mod is None:
            continue
        dg = bpy.context.evaluated_depsgraph_get()
        me = m.evaluated_get(dg).to_mesh()
        posed = [v.co.copy() for v in me.vertices]
        m.evaluated_get(dg).to_mesh_clear()
        keys = m.data.shape_keys.key_blocks if m.data.shape_keys else []
        for v, p in zip(m.data.vertices, posed):
            d = p - v.co
            if d.length > 1e-7:
                v.co = p
                for kb in keys:
                    kb.data[v.index].co += d
        m.data.update()
    pf.select_only([sarm])
    bpy.ops.object.mode_set(mode="POSE")
    bpy.ops.pose.armature_apply(selected=False)
    bpy.ops.object.mode_set(mode="OBJECT")
    pf.log("grip pose from", os.path.basename(anim_path), got)
    return got


def island_report(mesh, arm, mapping):
    weights = pf.vertex_weights(mesh)
    me = mesh.data
    out = []
    for faces in pf.mesh_islands(mesh):
        verts = set()
        mats = {}
        for fi in faces:
            p = me.polygons[fi]
            verts.update(p.vertices)
            mn = me.materials[p.material_index].name if me.materials else "none"
            mats[mn] = mats.get(mn, 0) + 1
        mass = {}
        for vi in verts:
            for g, w in weights[vi].items():
                c = pf.ancestors_canonical(arm, g, mapping) if arm else None
                c = c or g
                mass[c] = mass.get(c, 0) + w
        top = sorted(mass.items(), key=lambda kv: -kv[1])[:4]
        tot = sum(mass.values()) or 1
        cos = [mesh.matrix_world @ me.vertices[v].co for v in verts]
        lo = [min(c[i] for c in cos) for i in range(3)]
        hi = [max(c[i] for c in cos) for i in range(3)]
        out.append({"faces": len(faces), "verts": len(verts), "materials": mats,
                    "bones": [[k, round(v / tot, 3)] for k, v in top],
                    "bbox_min": [round(x, 3) for x in lo], "bbox_max": [round(x, 3) for x in hi]})
    out.sort(key=lambda d: -d["faces"])
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--base", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--src-height", type=float, default=None, help="force source height in metres")
    ap.add_argument("--material-names", default=None, help="json {old material name: new name}")
    ap.add_argument("--grip-anim", default=None, help="animation whose first frame holds the weapon grip")
    ap.add_argument("--grip-bones", default="sword|shield|weapon|prop|gun|bow|staff",
                    help="regex of attachment bones to take from --grip-anim")
    a = ap.parse_args(pf.script_args())

    pf.clear_scene()
    # base body
    bobjs = pf.import_any(a.base)
    barm = pf.armature_of(bobjs)
    bmeshes = pf.skinned_meshes(bobjs, barm)
    pf.rename_canonical(barm, bmeshes)
    for o in bobjs:
        if o.type not in ("ARMATURE", "MESH"):
            bpy.data.objects.remove(o)
    bobjs = [barm] + bmeshes
    bconv, bmap = pf.detect_convention([b.name for b in barm.data.bones])
    barm, bmeshes, binfo = normalise(bobjs, "base", bmap)
    barm.name = "BASE_rig"
    body = max(bmeshes, key=lambda m: len(m.data.vertices))
    body.name = "BASE_body"
    pf.move_to_collection(bobjs, pf.ensure_collection("BASE"))

    # source character
    sobjs = pf.import_any(a.src)
    sarm = pf.armature_of(sobjs)
    if sarm is None:
        raise SystemExit("source has no armature: the factory needs a rigged character")
    smeshes = pf.skinned_meshes(sobjs, sarm)
    for o in sobjs:
        if o not in smeshes and o != sarm:
            bpy.data.objects.remove(o)
    grip = apply_grip_pose(sarm, smeshes, a.grip_anim, a.grip_bones) if a.grip_anim else {}
    sobjs = [sarm] + smeshes
    sconv, smap = pf.detect_convention([b.name for b in sarm.data.bones])
    sarm, smeshes, sinfo = normalise(sobjs, "source", smap, a.src_height)
    sarm.name = "SRC_rig"
    if a.material_names:
        ren = pf.load_json(a.material_names)
        for m in smeshes:
            for mat in m.data.materials:
                if mat and mat.name in ren:
                    mat.name = ren[mat.name]
    pf.move_to_collection(sobjs, pf.ensure_collection("SRC"))

    chain = pf.bonemaps()["canonical_chain"]
    mapped = sorted(set(smap.values()))
    missing = [c for c in chain if c not in set(smap.values())]
    report = {
        "source": os.path.abspath(a.src),
        "base": os.path.abspath(a.base),
        "base_info": dict(binfo, convention=bconv, bones=len(barm.data.bones),
                          mapped=len(set(bmap.values())), body_verts=len(body.data.vertices)),
        "source_info": dict(sinfo, convention=sconv, bones=len(sarm.data.bones),
                            bone_list=[b.name for b in sarm.data.bones]),
        "bone_map": smap,
        "grip_pose": grip,
        "canonical_mapped": len(mapped),
        "canonical_missing": missing,
        "meshes": [],
    }
    for m in smeshes:
        counts = {}
        for p in m.data.polygons:
            n = m.data.materials[p.material_index].name if m.data.materials else "none"
            counts[n] = counts.get(n, 0) + 1
        report["meshes"].append({
            "name": m.name, "verts": len(m.data.vertices), "faces": len(m.data.polygons),
            "material_slots": [{"index": i, "name": (mat.name if mat else None), "faces": counts.get(mat.name if mat else "none", 0)}
                               for i, mat in enumerate(m.data.materials)],
            "vertex_groups": len(m.vertex_groups),
            "shape_keys": len(m.data.shape_keys.key_blocks) if m.data.shape_keys else 0,
            "islands": island_report(m, sarm, smap),
        })
    pf.save_json(os.path.join(a.work, "ingest.json"), report)
    pf.save_blend(os.path.join(a.work, "ingest.blend"))
    pf.log("source convention", sconv, "mapped", len(mapped), "/", len(chain), "missing", missing[:10])
    pf.log("wrote", os.path.join(a.work, "ingest.json"))


main()

"""Stage 5: export every kept piece as a candidate FBX plus a manifest.

blender -b --factory-startup --python export.py -- --work <dir> --name <character>

Nothing here is approved: every piece gets status "pending". A person approves pieces on
the review page; `partsfactory.py approve` then copies only those to export/approved.

Skinned pieces: mesh + the FULL base skeleton (armature object named "Armature" so
Unreal does not add an extra root), weights only on the bones the piece uses.
Rigid pieces: static mesh whose origin is the socket bone's head (offsets in component
axes, rest pose), plus the socket bone name.
Every piece gets a vertex-colour layer "TintMask": R/G/B = its 1st/2nd/3rd material by
area (primary/secondary/accent tint channels for the hero creator).
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy  # noqa: E402
from mathutils import Matrix  # noqa: E402
import pf_common as pf  # noqa: E402


def tint_mask(ob):
    me = ob.data
    area = {}
    for p in me.polygons:
        area[p.material_index] = area.get(p.material_index, 0) + p.area
    order = sorted(area, key=lambda i: -area[i])
    chan = {}
    cols = [(1, 0, 0, 1), (0, 1, 0, 1), (0, 0, 1, 1)]
    for k, mi in enumerate(order):
        chan[mi] = cols[k] if k < 3 else (0, 0, 0, 1)
    if "TintMask" in me.color_attributes:
        me.color_attributes.remove(me.color_attributes["TintMask"])
    ca = me.color_attributes.new("TintMask", "BYTE_COLOR", "CORNER")
    for p in me.polygons:
        c = chan[p.material_index]
        for li in p.loop_indices:
            ca.data[li].color = c
    names = []
    for k, mi in enumerate(order[:3]):
        m = me.materials[mi] if mi < len(me.materials) else None
        names.append({"channel": "RGB"[k], "material": m.name if m else None,
                      "area_share": round(area[mi] / max(1e-9, sum(area.values())), 3)})
    return names


def export_fbx(path, objs, active):
    pf.select_only(objs, active)
    bpy.ops.export_scene.fbx(
        filepath=path, use_selection=True, object_types={"ARMATURE", "MESH"},
        apply_scale_options="FBX_SCALE_ALL", add_leaf_bones=False, bake_anim=False,
        mesh_smooth_type="FACE", use_armature_deform_only=False, primary_bone_axis="Y",
        secondary_bone_axis="X", colors_type="SRGB", use_tspace=False)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--name", required=True)
    a = ap.parse_args(pf.script_args())
    pf.open_blend(os.path.join(a.work, "refit.blend"))
    ing = pf.load_json(os.path.join(a.work, "ingest.json"))
    chk_path = os.path.join(a.work, "check", "check.json")
    chk = pf.load_json(chk_path) if os.path.exists(chk_path) else {"parts": {}}
    out = os.path.join(a.work, "export", "candidates")
    os.makedirs(out, exist_ok=True)
    arm = bpy.data.objects["BASE_rig"]
    arm.name = "Armature"
    parts = sorted([o for o in bpy.data.collections["PARTS"].objects if o.type == "MESH" and not o.get("pf_drop")],
                   key=lambda o: o.name)
    manifest = {
        "character": a.name, "source": ing["source"], "source_skeleton": ing["source_info"]["convention"],
        "base_body": ing["base"],
        "base_skeleton": "MetaHuman body bone names (metahuman_base_skel); %d bones" % len(arm.data.bones),
        "units": "FBX in centimetres; positions below are Blender metres (x = character left, -y = front, z = up)",
        "status_note": "Nothing is approved here. Approve pieces on review/<character>/index.html, then run partsfactory approve.",
        "pieces": [],
    }
    for ob in parts:
        slot = ob["pf_slot"]
        tint = tint_mask(ob)
        fn = "%s_%s.fbx" % (a.name, slot)
        path = os.path.join(out, fn)
        entry = {"slot": slot, "kind": ob["pf_kind"], "file": "candidates/" + fn,
                 "verts": len(ob.data.vertices), "tris": sum(len(p.vertices) - 2 for p in ob.data.polygons),
                 "materials": [m.name for m in ob.data.materials if m], "tint_channels": tint,
                 "lods": "later", "status": "pending"}
        c = chk["parts"].get(slot)
        if c:
            entry["check_flags"] = c.get("flags", [])
            entry["check_worst"] = c.get("worst", {})
        if ob["pf_kind"] == "rigid":
            sock = ob["pf_socket"]
            head = arm.matrix_world @ arm.data.bones[sock].head_local
            mw = ob.matrix_world.copy()
            par, ptype, pbone = ob.parent, ob.parent_type, ob.parent_bone
            ob.parent = None
            ob.matrix_world = Matrix.Identity(4)
            export_fbx(path, [ob], ob)
            ob.parent, ob.parent_type, ob.parent_bone = par, ptype, pbone
            ob.matrix_world = mw
            entry.update({"socket": sock, "socket_head_rest_m": [round(x, 4) for x in head],
                          "attach": "mesh origin = socket bone head; mesh axes = component axes in the base rest pose"})
        else:
            entry["bones_used"] = sorted(vg.name for vg in ob.vertex_groups)
            if slot == "head":
                entry["replaces_base_head"] = ("hide the base-body vertices weighted >= 0.5 to 'head' and its "
                                               "child bones (the check renders do the same)")
            export_fbx(path, [arm, ob], arm)
        manifest["pieces"].append(entry)
        pf.log("export", fn, ob["pf_kind"], entry.get("socket", ""), "flags:", entry.get("check_flags"))
    manifest["dropped"] = [{"slot": o["pf_slot"], "reason": o.get("pf_drop_reason", "drop rule in slots.json")}
                           for o in bpy.data.collections["PARTS"].objects if o.type == "MESH" and o.get("pf_drop")]
    pf.save_json(os.path.join(a.work, "export", "manifest.json"), manifest)


main()

"""Stage 2: split the source character into hero-creator slots.

blender -b --factory-startup --python cut.py -- --work <dir> --config slots.json

Reads <work>/ingest.blend, writes <work>/cut.blend (one object PART_<slot> per slot,
still skinned to SRC_rig) and <work>/cut.json (what went where, and what was left over).
"""
import argparse
import fnmatch
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy  # noqa: E402
import bmesh  # noqa: E402
from mathutils import Vector  # noqa: E402
import pf_common as pf  # noqa: E402


def region_of(canon, regions):
    for r, pats in regions.items():
        for p in pats:
            if fnmatch.fnmatch(canon, p):
                return r
    return None


def island_features(mesh, faces, weights, canon_of, raw_canon, regions, zscale):
    me = mesh.data
    verts = set()
    mats = {}
    for fi in faces:
        p = me.polygons[fi]
        verts.update(p.vertices)
        mn = me.materials[p.material_index].name if me.materials and me.materials[p.material_index] else "none"
        mats[mn] = mats.get(mn, 0) + p.area
    reg = {}
    raw = {}
    canon = {}
    for vi in verts:
        for g, w in weights[vi].items():
            raw[g] = raw.get(g, 0) + w
            c = canon_of.get(g) or g
            canon[c] = canon.get(c, 0) + w
            r = region_of(c, regions)
            if r:
                reg[r] = reg.get(r, 0) + w
    tot = sum(raw.values()) or 1.0
    reg = {k: v / tot for k, v in reg.items()}
    raw = {k: v / tot for k, v in raw.items()}
    canon = {k: v / tot for k, v in canon.items()}
    cos = [mesh.matrix_world @ me.vertices[v].co for v in verts]
    c = sum(cos, Vector()) / max(1, len(cos))
    return {
        "faces": len(faces), "verts": len(verts),
        "material": max(mats, key=mats.get) if mats else "none",
        "materials": mats,
        "regions": reg, "top_region": max(reg, key=reg.get) if reg else None,
        "raw": raw, "canon": canon, "top_canon": max(canon, key=canon.get) if canon else None,
        "center": c, "zmin": min(v.z for v in cos) * zscale, "zmax": max(v.z for v in cos) * zscale,
    }


def side_of(x):
    if x > 0.03:
        return "l"
    if x < -0.03:
        return "r"
    return "c"


def rule_ok(rule, f, body_center_y):
    if "materials" in rule:
        if not any(re.search(p, f["material"]) for p in rule["materials"]):
            return False
    if "top_region" in rule:
        want = rule["top_region"] if isinstance(rule["top_region"], list) else [rule["top_region"]]
        if f["top_region"] not in want:
            return False
    if "region" in rule:
        if f["regions"].get(rule["region"], 0.0) < rule.get("min_frac", 0.5):
            return False
    if "raw_bones" in rule:
        s = sum(w for b, w in f["raw"].items() if any(re.fullmatch(p, b) for p in rule["raw_bones"]))
        if s < rule.get("raw_frac", 0.5):
            return False
    if "side" in rule and side_of(f["center"].x) not in rule["side"]:
        return False
    if "y" in rule:
        front = f["center"].y < body_center_y
        if (rule["y"] == "front") != front:
            return False
    if "min_faces" in rule and f["faces"] < rule["min_faces"]:
        return False
    if "max_faces" in rule and f["faces"] > rule["max_faces"]:
        return False
    if "z_min" in rule and f["zmin"] < rule["z_min"]:
        return False
    if "z_max" in rule and f["zmax"] > rule["z_max"]:
        return False
    return True


def make_part(src, faces, name):
    ob = src.copy()
    ob.data = src.data.copy()
    ob.name = name
    ob.data.name = name
    for c in src.users_collection:
        c.objects.link(ob)
    keep = set(faces)
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    bm.faces.ensure_lookup_table()
    dead = [f for f in bm.faces if f.index not in keep]
    bmesh.ops.delete(bm, geom=dead, context="FACES")
    loose = [v for v in bm.verts if not v.link_faces]
    bmesh.ops.delete(bm, geom=loose, context="VERTS")
    bm.to_mesh(ob.data)
    bm.free()
    # drop empty material slots
    used = {p.material_index for p in ob.data.polygons}
    for i in reversed(range(len(ob.data.materials))):
        if i not in used:
            ob.active_material_index = i
            pf.select_only([ob])
            bpy.ops.object.material_slot_remove()
    return ob


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--config", required=True)
    a = ap.parse_args(pf.script_args())
    cfg = pf.load_json(a.config)
    ing = pf.load_json(os.path.join(a.work, "ingest.json"))
    pf.open_blend(os.path.join(a.work, "ingest.blend"))
    sarm = bpy.data.objects["SRC_rig"]
    smeshes = [o for o in bpy.data.collections["SRC"].objects if o.type == "MESH"]
    mapping = ing["bone_map"]
    canon_of = {}
    for b in sarm.data.bones:
        canon_of[b.name] = pf.ancestors_canonical(sarm, b.name, mapping) or b.name
    zscale = ing["base_info"]["height_m"] / ing["source_info"]["height_m"] if cfg["settings"].get("height_match", True) else 1.0
    inv = pf.canon_lookup(mapping)
    body_cy = pf.bone_world(sarm, inv["spine_05"]).y if "spine_05" in inv else 0.0

    assign = {}   # slot_name -> list of (mesh, faces)
    report = {"slots": {}, "unassigned": [], "islands": 0}
    for m in smeshes:
        weights = pf.vertex_weights(m)
        for faces in pf.mesh_islands(m):
            report["islands"] += 1
            f = island_features(m, faces, weights, canon_of, None, cfg["regions"], zscale)
            chosen = None
            for slot in cfg["slots"]:
                if rule_ok(slot.get("rule", {}), f, body_cy):
                    chosen = slot
                    break
            info = {"faces": f["faces"], "material": f["material"], "top_region": f["top_region"],
                    "top_bone": f["top_canon"], "center": [round(x, 3) for x in f["center"]]}
            if chosen is None:
                report["unassigned"].append(info)
                name = "unassigned"
                chosen = {"name": "unassigned", "kind": "skinned", "drop": True}
            name = chosen["name"]
            if chosen.get("sided"):
                name += "_" + ("r" if f["center"].x < 0 else "l")
            entry = assign.setdefault(name, {"slot": chosen, "parts": {}, "canon": {}, "islands": 0, "faces": 0, "materials": {}})
            entry["parts"].setdefault(m.name, []).extend(faces)
            entry["islands"] += 1
            entry["faces"] += f["faces"]
            entry["materials"][f["material"]] = entry["materials"].get(f["material"], 0) + f["faces"]
            for c, w in f["canon"].items():
                entry["canon"][c] = entry["canon"].get(c, 0) + w * f["faces"]

    coll = pf.ensure_collection("PARTS")
    for name, e in sorted(assign.items()):
        objs = []
        for mname, faces in e["parts"].items():
            objs.append(make_part(bpy.data.objects[mname], faces, "PART_" + name))
        if len(objs) > 1:
            pf.select_only(objs, objs[0])
            bpy.ops.object.join()
        ob = objs[0]
        ob.name = "PART_" + name
        pf.move_to_collection([ob], coll)
        slot = e["slot"]
        socket = slot.get("socket")
        if slot.get("kind") == "rigid" and not socket:
            socket = max(e["canon"], key=e["canon"].get)
        if slot.get("kind") == "rigid" and socket and slot.get("sided") and socket.endswith(("_l", "_r")):
            socket = socket[:-2] + name[-2:]
        ob["pf_slot"] = name
        ob["pf_kind"] = slot.get("kind", "skinned")
        ob["pf_socket"] = socket or ""
        ob["pf_weights"] = slot.get("weights", cfg["settings"].get("weights_default", "source"))
        ob["pf_fit"] = slot.get("fit", "conform")
        ob["pf_max_gap"] = slot.get("max_gap", 0.0)
        ob["pf_drop"] = bool(slot.get("drop", False))
        report["slots"][name] = {"kind": ob["pf_kind"], "socket": ob["pf_socket"], "drop": ob["pf_drop"],
                                 "islands": e["islands"], "faces": e["faces"],
                                 "materials": e["materials"], "weights": ob["pf_weights"], "fit": ob["pf_fit"]}
        pf.log("slot %-14s %-7s islands %4d faces %6d  %s" % (name, ob["pf_kind"], e["islands"], e["faces"],
                                                         ", ".join("%s:%d" % kv for kv in sorted(e["materials"].items(), key=lambda kv: -kv[1])[:3])))
    for m in smeshes:
        m.hide_render = True
        m.hide_set(True)
    pf.save_json(os.path.join(a.work, "cut.json"), report)
    pf.save_blend(os.path.join(a.work, "cut.blend"))
    pf.log("unassigned islands:", len(report["unassigned"]))


main()

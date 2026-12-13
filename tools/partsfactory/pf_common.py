"""Shared helpers for the parts factory. Runs inside Blender (bpy)."""
import json
import math
import os
import sys

import bpy
import bmesh
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))


def script_args():
    argv = sys.argv
    return argv[argv.index("--") + 1:] if "--" in argv else []


def log(*a):
    print("[pf]", *a, flush=True)


def load_json(p):
    with open(p, "r", encoding="utf-8") as f:
        return json.load(f)


def save_json(p, data):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)


BONEMAPS = None


def bonemaps():
    global BONEMAPS
    if BONEMAPS is None:
        BONEMAPS = load_json(os.path.join(HERE, "bonemaps.json"))
    return BONEMAPS


def strip_name(n):
    for p in bonemaps()["strip_prefixes"]:
        if n.startswith(p):
            n = n[len(p):]
    return n


def detect_convention(bone_names):
    """Pick the convention whose mapping covers the most canonical chain bones.
    Returns (convention_name, {source_bone: canonical_bone})."""
    bm = bonemaps()
    chain = set(bm["canonical_chain"])
    best = None
    for conv, spec in bm["conventions"].items():
        mapping = {}
        for b in bone_names:
            s = strip_name(b)
            if s in spec.get("extra", {}):
                mapping[b] = spec["extra"][s]
            elif spec.get("identity") and s in chain:
                mapping[b] = s
            elif spec.get("identity") and s.lower() in chain:
                mapping[b] = s.lower()
        # keep only one source bone per canonical bone
        inv = {}
        for src, can in mapping.items():
            inv.setdefault(can, src)
        mapping = {src: can for can, src in inv.items()}
        score = len(set(mapping.values()) & chain)
        # ue4 and metahuman both use identity; prefer the one whose spine fits
        names = {strip_name(b) for b in bone_names}
        if conv == "ue4" and "spine_05" in names:
            score -= 5
        if conv in ("metahuman", "accurig") and "spine_05" not in names:
            score -= 5
        if conv == "accurig" and not any(n.startswith("cc_base") for n in names):
            score -= 1
        if best is None or score > best[0]:
            best = (score, conv, mapping)
    return best[1], best[2]


def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def import_any(path):
    ext = os.path.splitext(path)[1].lower()
    before = set(bpy.data.objects)
    if ext == ".fbx":
        bpy.ops.import_scene.fbx(filepath=path, automatic_bone_orientation=False, ignore_leaf_bones=False)
    elif ext in (".glb", ".gltf"):
        bpy.ops.import_scene.gltf(filepath=path)
    elif ext == ".blend":
        with bpy.data.libraries.load(path) as (src, dst):
            dst.objects = src.objects
        for o in dst.objects:
            bpy.context.scene.collection.objects.link(o)
    else:
        raise RuntimeError("unsupported file " + path)
    return [o for o in bpy.data.objects if o not in before]


def armature_of(objs):
    arms = [o for o in objs if o.type == "ARMATURE"]
    if not arms:
        return None
    return max(arms, key=lambda a: len(a.data.bones))


def skinned_meshes(objs, arm):
    out = []
    for o in objs:
        if o.type != "MESH":
            continue
        if arm and (o.parent == arm or any(m.type == "ARMATURE" and m.object == arm for m in o.modifiers)):
            out.append(o)
        elif arm is None:
            out.append(o)
    return out


def select_only(objs, active=None):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    if active is None and objs:
        active = objs[0]
    bpy.context.view_layer.objects.active = active


def apply_transforms(objs):
    """Bake object transforms into data so every object has identity scale (metres)."""
    if bpy.context.object and bpy.context.object.mode != "OBJECT":
        bpy.ops.object.mode_set(mode="OBJECT")
    # clear parents' animation that may hold scale keys
    for o in objs:
        if o.animation_data:
            o.animation_data.action = None
    select_only(objs)
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)


def bone_world(arm, name, which="head"):
    b = arm.data.bones[name]
    return arm.matrix_world @ (b.head_local if which == "head" else b.tail_local)


def canon_lookup(mapping):
    """canonical -> source bone name"""
    return {c: s for s, c in mapping.items()}


def facing_vector(arm, mapping):
    """World-space forward vector of a character from its skeleton (horizontal)."""
    inv = canon_lookup(mapping)
    up = Vector((0, 0, 1))
    lat = None
    for l, r in (("upperarm_l", "upperarm_r"), ("thigh_l", "thigh_r"), ("clavicle_l", "clavicle_r")):
        if l in inv and r in inv:
            lat = bone_world(arm, inv[l]) - bone_world(arm, inv[r])
            break
    if lat is None:
        return Vector((0, -1, 0))
    fwd = lat.cross(up)
    fwd.z = 0
    return fwd.normalized() if fwd.length > 1e-6 else Vector((0, -1, 0))


def rotate_to_face_minus_y(objs, arm, mapping):
    fwd = facing_vector(arm, mapping)
    ang = math.atan2(fwd.x, -fwd.y)  # angle from -Y
    if abs(ang) < 1e-3:
        return 0.0
    R = Matrix.Rotation(-ang, 4, "Z")
    for o in objs:
        if o.parent is None:
            o.matrix_world = R @ o.matrix_world
    apply_transforms(objs)
    return math.degrees(ang)


def world_bbox(meshes):
    lo = Vector((1e9, 1e9, 1e9))
    hi = Vector((-1e9, -1e9, -1e9))
    for m in meshes:
        for v in m.data.vertices:
            w = m.matrix_world @ v.co
            lo = Vector(map(min, lo, w))
            hi = Vector(map(max, hi, w))
    return lo, hi


def translate(objs, d):
    for o in objs:
        if o.parent is None:
            o.location += d
    apply_transforms(objs)


def scale_about_origin(objs, s):
    for o in objs:
        if o.parent is None:
            o.scale *= s
            o.location *= s
    apply_transforms(objs)


def rename_canonical(arm, meshes, strip_only=True):
    """Strip known prefixes from bone and vertex group names (keeps the rig otherwise)."""
    for b in arm.data.bones:
        n = strip_name(b.name)
        if n != b.name:
            b.name = n
    for m in meshes:
        for vg in m.vertex_groups:
            n = strip_name(vg.name)
            if n != vg.name and n not in m.vertex_groups:
                vg.name = n


def ensure_collection(name):
    c = bpy.data.collections.get(name)
    if c is None:
        c = bpy.data.collections.new(name)
        bpy.context.scene.collection.children.link(c)
    return c


def move_to_collection(objs, coll):
    for o in objs:
        for c in list(o.users_collection):
            c.objects.unlink(o)
        coll.objects.link(o)


def mesh_islands(obj):
    """Return list of face-index lists, one per connected island (by shared verts)."""
    me = obj.data
    nv = len(me.vertices)
    parent = list(range(nv))

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    for p in me.polygons:
        vs = p.vertices
        r0 = find(vs[0])
        for v in vs[1:]:
            r = find(v)
            if r != r0:
                parent[r] = r0
    groups = {}
    for p in me.polygons:
        groups.setdefault(find(p.vertices[0]), []).append(p.index)
    return list(groups.values())


def vertex_weights(obj):
    """list per vertex of {group_name: weight}"""
    names = {vg.index: vg.name for vg in obj.vertex_groups}
    out = []
    for v in obj.data.vertices:
        d = {}
        for g in v.groups:
            if g.weight > 1e-4 and g.group in names:
                d[names[g.group]] = g.weight
        out.append(d)
    return out


def save_blend(path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=path, compress=False)


def open_blend(path):
    bpy.ops.wm.open_mainfile(filepath=path)


def ancestors_canonical(arm, bone_name, mapping):
    """Walk up from a source bone until a mapped bone is found; return canonical name."""
    b = arm.data.bones.get(bone_name)
    while b is not None:
        if b.name in mapping:
            return mapping[b.name]
        b = b.parent
    return None

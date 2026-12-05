"""Posing helpers shared by refit (pose-aware push-out) and check. Runs inside Blender."""
import math

import bpy
from mathutils import Matrix, Vector

import pf_common as pf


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

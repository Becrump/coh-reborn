"""Small Workbench render helpers (low GPU cost) for the parts factory."""
import colorsys
import math
import os

import bpy
from mathutils import Vector

SLOT_COLORS = {}


def slot_color(name, i=None):
    if name not in SLOT_COLORS:
        k = len(SLOT_COLORS) if i is None else i
        h = (k * 0.137) % 1.0
        r, g, b = colorsys.hsv_to_rgb(h, 0.65, 0.95)
        SLOT_COLORS[name] = (r, g, b, 1.0)
    return SLOT_COLORS[name]


def setup(res=320):
    sc = bpy.context.scene
    sc.render.engine = "BLENDER_WORKBENCH"
    sc.render.resolution_x = res
    sc.render.resolution_y = res
    sc.render.resolution_percentage = 100
    sc.render.film_transparent = False
    sc.render.image_settings.file_format = "PNG"
    sh = sc.display.shading
    sh.light = "STUDIO"
    sh.color_type = "OBJECT"
    sh.show_cavity = True
    sh.cavity_type = "WORLD"
    sh.show_object_outline = True
    sh.show_backface_culling = False
    sh.background_type = "VIEWPORT" if hasattr(sh, "background_type") else sh.background_type
    try:
        sc.display.shading.background_type = "VIEWPORT"
    except Exception:
        pass
    world = sc.world or bpy.data.worlds.new("W")
    sc.world = world
    world.color = (0.16, 0.17, 0.2)
    sc.display.render_aa = "8"
    cam = bpy.data.objects.get("PF_CAM")
    if cam is None:
        cd = bpy.data.cameras.new("PF_CAM")
        cam = bpy.data.objects.new("PF_CAM", cd)
        sc.collection.objects.link(cam)
    cam.data.lens = 50
    cam.data.clip_start = 0.01
    cam.data.clip_end = 100
    sc.camera = cam
    return cam


def frame(cam, lo, hi, view="front", pad=1.15):
    """Point camera at bbox (lo, hi) from a named view. Views: front, back, left, right, q_front_l, q_front_r, q_back_l, q_back_r, top."""
    c = (Vector(lo) + Vector(hi)) / 2
    size = (Vector(hi) - Vector(lo))
    radius = max(size.length / 2, 0.05) * pad
    dirs = {
        "front": (0, -1, 0.08), "back": (0, 1, 0.08), "left": (1, 0, 0.08), "right": (-1, 0, 0.08),
        "q_front_l": (0.7, -0.7, 0.2), "q_front_r": (-0.7, -0.7, 0.2),
        "q_back_l": (0.7, 0.7, 0.2), "q_back_r": (-0.7, 0.7, 0.2), "top": (0, -0.3, 1),
    }
    d = Vector(dirs[view]).normalized()
    fov = 2 * math.atan(18 / cam.data.lens)  # 36mm sensor
    dist = radius / math.sin(fov / 2)
    cam.location = c + d * dist
    cam.rotation_mode = "QUATERNION"
    cam.rotation_quaternion = (-d).to_track_quat("-Z", "Y")


def render(path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.context.scene.render.filepath = path
    bpy.ops.render.render(write_still=True)


def eval_bbox(objs):
    dg = bpy.context.evaluated_depsgraph_get()
    lo = Vector((1e9, 1e9, 1e9))
    hi = Vector((-1e9, -1e9, -1e9))
    any_ = False
    for o in objs:
        oe = o.evaluated_get(dg)
        me = oe.to_mesh()
        for v in me.vertices:
            w = oe.matrix_world @ v.co
            lo = Vector(map(min, lo, w))
            hi = Vector(map(max, hi, w))
            any_ = True
        oe.to_mesh_clear()
    if not any_:
        return Vector((-0.5, -0.5, 0)), Vector((0.5, 0.5, 2))
    return lo, hi

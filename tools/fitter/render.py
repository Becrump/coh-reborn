"""Headless Cycles renders of fitted results (close-up review, spec 9 / 11.9)."""
import numpy as np
import bpy
from mathutils import Vector

PALETTE = {
    "skin": (0.62, 0.60, 0.58, 1), "item": (0.15, 0.32, 0.75, 1),
    "rigid": (0.80, 0.55, 0.12, 1), "mask": (0.70, 0.08, 0.10, 1),
    "joint": (0.1, 0.9, 0.2, 1), "bad": (1.0, 0.0, 0.8, 1),
    "strap": (0.35, 0.22, 0.12, 1), "insignia": (0.95, 0.80, 0.10, 1),
}


def new_scene(res=(720, 720), samples=24):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.device = "CPU"
    sc.cycles.samples = samples
    sc.cycles.use_denoising = True
    try:
        sc.cycles.denoiser = "OPENIMAGEDENOISE"
    except Exception:
        pass
    sc.render.resolution_x, sc.render.resolution_y = res
    sc.render.film_transparent = False
    w = bpy.data.worlds.new("w")
    w.use_nodes = True
    w.node_tree.nodes["Background"].inputs[0].default_value = (0.82, 0.84, 0.88, 1)
    w.node_tree.nodes["Background"].inputs[1].default_value = 0.35
    sc.world = w
    for name, loc, energy, size in (("key", (2.5, -3.5, 3.5), 450, 3),
                                    ("fill", (-3, -2, 2), 150, 4),
                                    ("rim", (0, 3.5, 3), 250, 3)):
        ld = bpy.data.lights.new(name, "AREA")
        ld.energy, ld.size = energy, size
        lo = bpy.data.objects.new(name, ld)
        lo.location = loc
        d = Vector((0, 0, 1.0)) - Vector(loc)
        lo.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()
        sc.collection.objects.link(lo)
    return sc


def _mat(name, color, rough=0.55):
    m = bpy.data.materials.get(name)
    if m:
        return m
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = color
    b.inputs["Roughness"].default_value = rough
    return m


def add_mesh(name, V, F, color="skin", smooth=True, face_colors=None):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in V], [], [tuple(int(i) for i in f) for f in F])
    me.update()
    if smooth:
        me.shade_smooth()
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    ob.data.materials.append(_mat(color, PALETTE.get(color, PALETTE["item"])))
    if face_colors is not None:
        ob.data.materials.append(_mat("bad", PALETTE["bad"], 0.3))
        idx = np.asarray(face_colors, dtype=np.int32)
        me.polygons.foreach_set("material_index", idx)
    return ob


def add_points(name, P, radius=0.012, color="joint"):
    for i, p in enumerate(P):
        bpy.ops.mesh.primitive_uv_sphere_add(radius=radius, location=tuple(p), segments=12, ring_count=6)
        o = bpy.context.active_object
        o.name = f"{name}_{i}"
        o.data.materials.append(_mat(color, PALETTE[color]))


def shot(path, target, direction, dist, lens=50):
    sc = bpy.context.scene
    cam = sc.camera
    if cam is None:
        cd = bpy.data.cameras.new("cam")
        cam = bpy.data.objects.new("cam", cd)
        sc.collection.objects.link(cam)
        sc.camera = cam
    cam.data.lens = lens
    cam.data.clip_start = 0.01
    t = Vector(target)
    d = Vector(direction).normalized()
    cam.location = t + d * dist
    cam.rotation_euler = (t - cam.location).to_track_quat("-Z", "Y").to_euler()
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)


def contact_sheet(paths, out, cols, labels=None, cell=360):
    from PIL import Image, ImageDraw
    ims = [Image.open(p).convert("RGB").resize((cell, cell)) for p in paths]
    rows = (len(ims) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * cell, rows * cell), (255, 255, 255))
    dr = ImageDraw.Draw(sheet)
    for i, im in enumerate(ims):
        x, y = (i % cols) * cell, (i // cols) * cell
        sheet.paste(im, (x, y))
        if labels:
            dr.rectangle([x, y, x + cell, y + 18], fill=(0, 0, 0))
            dr.text((x + 4, y + 3), labels[i], fill=(255, 255, 255))
    sheet.save(out, quality=88)

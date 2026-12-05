"""Export skeletal meshes (plus base-colour textures) from an Unreal project for the parts factory.
Read-only: loads assets and writes files outside the project; saves nothing.

UnrealEditor-Cmd.exe <project.uproject> -run=pythonscript -script="<this file> <out root> <name>=<asset path> ..." -nullrhi -unattended -nosplash

For every character writes <out root>/<name>/gltf/<name>.gltf, materials.json (glTF Material_N ->
UE slot name + base-colour texture file) and tex/*.png.
Notes (UE 5.8): FBX AssetExportTask on a skeletal mesh crashes the commandlet (MeshObject assert),
so glTF is used with bake_material_inputs DISABLED (baking needs a GPU). The glTF exporter merges
slots that share a material asset and names them Material_0..N in first-use slot order.
"""
import json
import os
import sys

import unreal

argv = [a for a in sys.argv[1:] if a]
OUT_ROOT = argv[0]
JOBS = dict(a.split("=", 1) for a in argv[1:])

BASE_HINTS = ("basecolor", "base_color", "albedo", "diffuse", "_d.", "_d2.", "_bc.", "color")
BAD_HINTS = ("normal", "_n.", "rough", "mask", "_orm", "_mra", "opacity", "alpha", "depth", "root", "_id.",
             "flow", "noise", "spec", "emissive", "sss", "cavity", "height", "_ao.")


def base_texture(mi):
    """Best guess at the base-colour texture a material uses (editor-only data, no GPU)."""
    texs = []
    try:
        texs = list(unreal.MaterialEditingLibrary.get_used_textures(mi))
    except Exception as e:
        unreal.log_warning("PF used textures %s: %s" % (mi.get_name(), e))
    best, score = None, -99
    for t in texs:
        n = (t.get_name() + ".").lower()
        s = sum(2 for h in BASE_HINTS if h in n) - sum(3 for h in BAD_HINTS if h in n)
        if t.get_editor_property("srgb"):
            s += 2
        if s > score:
            best, score = t, s
    return best if score > 0 else None


def export_png(tex, path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    for cls in ("TextureExporterPNG", "TextureExporterTGA", "TextureExporterGeneric"):
        exp = getattr(unreal, cls, None)
        if exp is None:
            continue
        t = unreal.AssetExportTask()
        t.object = tex
        t.filename = path if cls != "TextureExporterTGA" else path[:-4] + ".tga"
        t.automated, t.prompt, t.replace_identical = True, False, True
        try:
            t.exporter = exp()
            if unreal.Exporter.run_asset_export_task(t) and os.path.exists(t.filename):
                return t.filename, cls
        except Exception as e:
            unreal.log_warning("PF %s %s: %s" % (cls, tex.get_name(), e))
    try:
        d, f = os.path.split(path)
        unreal.RenderingLibrary.export_texture2d(tex, tex, d, f)
        if os.path.exists(path):
            return path, "RenderingLibrary"
    except Exception as e:
        unreal.log_warning("PF RenderingLibrary %s: %s" % (tex.get_name(), e))
    return None, None


opts = unreal.GLTFExportOptions()
for k, v in [("bake_material_inputs", unreal.GLTFMaterialBakeMode.DISABLED), ("export_unlit_materials", False),
             ("export_vertex_skin_weights", True), ("export_level_sequences", False),
             ("export_animation_sequences", False), ("export_preview_mesh", False)]:
    try:
        opts.set_editor_property(k, v)
    except Exception as e:
        unreal.log_warning("PF option %s: %s" % (k, e))

for name, path in JOBS.items():
    out = os.path.join(OUT_ROOT, name)
    a = unreal.load_asset(path)
    if a is None:
        unreal.log_error("PF missing %s" % path)
        continue
    mapping, seen, texlog = {"_note": "glTF Material_N -> UE slot (first slot using that material) + base colour"}, [], []
    for slot in a.materials:
        mi = slot.material_interface
        key = mi.get_path_name() if mi else None
        if key in seen:
            continue
        seen.append(key)
        entry = {"slot": str(slot.material_slot_name), "material": key}
        tex = base_texture(mi) if mi else None
        if tex:
            fn, how = export_png(tex, os.path.join(out, "tex", tex.get_name() + ".png"))
            entry["base_color"] = os.path.relpath(fn, out).replace("\\", "/") if fn else None
            entry["base_color_asset"] = tex.get_path_name()
            texlog.append("%s %s %s" % (tex.get_name(), how, bool(fn)))
        mapping["Material_%d" % (len(seen) - 1)] = entry
    with open(os.path.join(out, "materials.json"), "w") as f:
        json.dump(mapping, f, indent=2)
    ok = unreal.GLTFExporter.export_to_gltf(a, os.path.join(out, "gltf", name + ".gltf"), opts, set())
    unreal.log("PF gltf %s ok=%s textures: %s" % (name, ok, "; ".join(texlog)))
unreal.log("PF done")

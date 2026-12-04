"""step 4: placeholder spots for imports later (Paragon Hall, Atlas statue) on the plaza, plus a marker on
each landmark pad. Translucent glowing blocks + a label, tag "Placeholder". No CoH geometry."""
import json
import os
import unreal
from cpcommon import *  # noqa
G = json.load(open(os.path.join(OUT, "guides.json")))
mel = unreal.MaterialEditingLibrary
FOLDER = "CoHCity/Placeholders"
for a in actors.get_all_level_actors():
    if str(a.get_folder_path()) == FOLDER:
        actors.destroy_actor(a)
mp = ROOT + "/Materials/M_CoH_Placeholder"
m = el.load_asset(mp) if el.does_asset_exist(mp) else None
if not m:
    m = tools.create_asset("M_CoH_Placeholder", ROOT + "/Materials", unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("two_sided", True)
    col = mel.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -400, 0)
    col.set_editor_property("constant", unreal.LinearColor(0.2, 1.6, 2.4, 1))
    op = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -400, 200)
    op.set_editor_property("r", 0.35)
    mel.connect_material_property(col, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.connect_material_property(op, "", unreal.MaterialProperty.MP_OPACITY)
    mel.recompile_material(m)
    el.save_loaded_asset(m)


def ground(x, y):
    hit = unreal.SystemLibrary.line_trace_single(world(), unreal.Vector(x * 100, y * 100, 100000), unreal.Vector(x * 100, y * 100, -100000),
                                                 unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, True, [], unreal.DrawDebugTrace.NONE, True)
    if hit:
        t = hit.to_tuple()
        return t[4].z / 100 if hasattr(t[4], "z") else 0.0
    return 0.0


def marker(name, x, y, sx, sy, h, shape):
    z = ground(x, y)
    mesh = el.load_asset("/Engine/BasicShapes/" + ("Cylinder" if shape == "round" else "Cube"))
    a = actors.spawn_actor_from_object(mesh, unreal.Vector(x * 100, y * 100, (z + h / 2) * 100))
    a.set_actor_label(name)
    a.set_folder_path(FOLDER)
    a.tags = [unreal.Name("Placeholder"), unreal.Name(name)]
    a.set_actor_scale3d(unreal.Vector(sx, sy, h))
    c = a.static_mesh_component
    c.set_material(0, m)
    c.set_collision_profile_name("NoCollision")
    c.set_editor_property("cast_shadow", False)
    t = actors.spawn_actor_from_class(unreal.TextRenderActor, unreal.Vector(x * 100, y * 100, (z + h + 8) * 100))
    t.set_actor_label(name + "_Label")
    t.set_folder_path(FOLDER)
    tc = t.text_render
    tc.set_editor_property("text", name + " (placeholder)")
    tc.set_editor_property("world_size", 300.0)
    tc.set_editor_property("horizontal_alignment", unreal.HorizTextAligment.EHTA_CENTER)
    tc.set_editor_property("text_render_color", unreal.Color(255, 230, 60, 255))
    print(name, "ground z %.1f m" % z)
    return {"name": name, "x": x, "y": y, "ground_z_m": z, "size_m": [sx, sy, h]}


out = []
for ph in G["placeholders"]:
    sx, sy = (ph["diameter"], ph["diameter"]) if ph["shape"] == "round" else ph["size"]
    out.append(marker(ph["name"], ph["x"], ph["y"], sx, sy, 2.0, ph["shape"]))
for p in G["landmark_parks"][1:]:
    xs, ys = [q[0] for q in p["pts"]], [q[1] for q in p["pts"]]
    out.append(marker("PH_" + p["name"], sum(xs) / len(xs), sum(ys) / len(ys), (max(xs) - min(xs)) * 0.6, (max(ys) - min(ys)) * 0.6, 1.0, "box"))
dump("placeholders.json", out)
unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)

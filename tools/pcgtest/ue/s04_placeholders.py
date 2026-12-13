"""Step 4: two empty, clearly marked placeholder spots for later imports.

PH_AtlasStatue  plaza centre, 30 m round plinth area (translucent emissive cylinder 30 m x 1 m)
PH_ParagonHall  City Hall / Paragon Hall footprint at the plaza head, 90 x 60 m (box 90 x 60 x 1 m)
Each: StaticMeshActor with the marker material, a TextRender label 12 m up, actor tag "Placeholder".
The PCG graphs cull every point inside actors tagged Placeholder (s05_pcg.py), and the offline plan
keeps 6 m clear around both. Transforms go to exports/pcgtest/placeholders.json."""
import json
import os
import unreal
from common import *  # noqa

require_map()
P = plan()
print("cleared", clear_folder("PCGTest/Placeholders"))
mat_path = ROOT + "/Materials/M_PCGT_Placeholder"
m = el.load_asset(mat_path)
if not m:
    m = tools.create_asset("M_PCGT_Placeholder", ROOT + "/Materials", unreal.Material, unreal.MaterialFactoryNew())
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
shapes = {"round": el.load_asset("/Engine/BasicShapes/Cylinder"), "box": el.load_asset("/Engine/BasicShapes/Cube")}
out = []
for ph in P["placeholders"]:
    mesh = shapes[ph["shape"]]
    if ph["shape"] == "round":
        sx = sy = ph["diameter"]
    else:
        sx, sy = ph["size"]
    # basic shapes are 100 cm, centred: lift by half the 1 m height
    a = spawn(mesh, ph["x"], ph["y"], ph["z"] + 0.5, ph["yaw"], label=ph["name"], folder="PCGTest/Placeholders",
              tags=("Placeholder", ph["name"]))
    a.set_actor_scale3d(unreal.Vector(sx, sy, 1.0))
    c = a.static_mesh_component
    c.set_material(0, m)
    c.set_collision_profile_name("NoCollision")
    c.set_editor_property("cast_shadow", False)
    t = spawn(unreal.TextRenderActor, ph["x"], ph["y"], ph["z"] + 12, 0, label=ph["name"] + "_Label",
              folder="PCGTest/Placeholders", tags=("Placeholder",))
    tc = t.text_render
    tc.set_editor_property("text", ph["name"] + "  (placeholder for import)")
    tc.set_editor_property("world_size", 260.0)
    tc.set_editor_property("horizontal_alignment", unreal.HorizTextAligment.EHTA_CENTER)
    tc.set_editor_property("text_render_color", unreal.Color(255, 230, 60, 255))
    t.set_actor_rotation(unreal.Rotator(0, 0, 90), False)   # face south, towards the plaza approach
    tr = a.get_actor_transform()
    out.append({"name": ph["name"], "location_cm": [tr.translation.x, tr.translation.y, tr.translation.z],
                "rotation_deg": [tr.rotation.rotator().roll, tr.rotation.rotator().pitch, tr.rotation.rotator().yaw],
                "scale": [tr.scale3d.x, tr.scale3d.y, tr.scale3d.z], "footprint_m": [sx, sy],
                "ground_z_m": ph["z"]})
dst = os.path.join(os.path.dirname(PLAN), "..", "placeholders.json")
json.dump(out, open(dst, "w"), indent=1)
print(json.dumps(out, indent=1))
save()

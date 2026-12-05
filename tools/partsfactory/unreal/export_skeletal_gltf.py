"""Export skeletal meshes from an Unreal project to glTF for the parts factory.
Read-only: loads assets and writes files outside the project; saves nothing.

UnrealEditor-Cmd.exe <project.uproject> -run=pythonscript -script="<this file>" -nullrhi -unattended -nosplash

Edit OUT and ASSETS below. Notes (UE 5.8):
- FBX AssetExportTask on a skeletal mesh crashes the commandlet (MeshObject assert), so glTF is used.
- bake_material_inputs must be DISABLED headless; materials come through as Material_0..N in UE slot
  order, so write a materials.json {"Material_0": "<slot name>", ...} and pass it to --material-names.
- Textures do not export headless (no PNG exporter for Texture2D); the factory renders flat colours.
"""
import unreal

OUT = r"C:/Users/rtcru/ClaudeProjects/COHReborn/partsfactory-src/greystone"
ASSETS = {
    "Greystone": "/Game/ParagonGreystone/Characters/Heroes/Greystone/Meshes/Greystone",
}

o = unreal.GLTFExportOptions()
for k, v in [("bake_material_inputs", unreal.GLTFMaterialBakeMode.DISABLED), ("export_unlit_materials", False),
             ("export_vertex_skin_weights", True), ("export_level_sequences", False),
             ("export_animation_sequences", False), ("export_preview_mesh", False)]:
    try:
        o.set_editor_property(k, v)
    except Exception as e:
        unreal.log_warning("PF option %s: %s" % (k, e))
for name, path in ASSETS.items():
    a = unreal.load_asset(path)
    for i, m in enumerate(getattr(a, "materials", []) or []):
        unreal.log("PF %s Material_%d = %s" % (name, i, m.material_slot_name))
    ok = unreal.GLTFExporter.export_to_gltf(a, OUT + "/gltf/%s.gltf" % name, o, set())
    unreal.log("PF gltf %s ok=%s" % (name, ok))
unreal.log("PF done")

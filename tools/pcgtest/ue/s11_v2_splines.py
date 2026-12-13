"""v2 step: road and zone spline actors from the seed (gen_seed_v2.py) - the editable inputs of PCG.

BP_PCGT_Spline (Actor + SplineComponent, made here once). Roads: open splines tagged PCGT_Road plus
PCGT_Road_Avenue / PCGT_Road_Street (and PCGT_Edge for stubs toward neighbouring zones). Zones:
closed splines tagged PCGT_Zone, PCGT_Zone_<Type> and, for City, PCGT_Zone_City_<Band>
(Core / MidRise / LowRise). Change a tag or move spline points in the editor, then regenerate the
PCG volumes (s12) to rebuild. All are editor-only (they never ship in the game)."""
import unreal
from common import *  # noqa

require_map()
P = plan()
BP = ROOT + "/Blueprints/BP_PCGT_Spline"
if not el.does_asset_exist(BP):
    f = unreal.BlueprintFactory()
    f.set_editor_property("parent_class", unreal.Actor)
    bp = tools.create_asset("BP_PCGT_Spline", ROOT + "/Blueprints", unreal.Blueprint, f)
    ss = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    root = ss.k2_gather_subobject_data_for_blueprint(bp)[0]
    ss.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=root, new_class=unreal.SplineComponent, blueprint_context=bp))
    unreal.BlueprintEditorLibrary.compile_blueprint(bp)
    el.save_loaded_asset(bp)
cls = el.load_blueprint_class(BP)
print("cleared", clear_folder("PCGTest/Splines"))


def make(label, folder, pts, closed, tags, z=0.0):
    a = spawn(cls, pts[0][0], pts[0][1], z, label=label, folder=folder, tags=tags)
    s = a.get_component_by_class(unreal.SplineComponent)
    s.clear_spline_points(False)
    for x, y in pts:
        s.add_spline_point(unreal.Vector(x * 100, y * 100, z * 100), unreal.SplineCoordinateSpace.WORLD, False)
    for i in range(len(pts)):
        s.set_spline_point_type(i, unreal.SplinePointType.LINEAR, False)
    s.set_closed_loop(closed, True)
    s.set_editor_property("spline_has_been_edited", True)
    try:
        a.set_editor_property("is_editor_only_actor", True)
    except Exception:
        pass
    return a


for r in P["roads"]:
    tags = ["PCGT_Road", "PCGT_Road_" + r["kind"]] + (["PCGT_Edge"] if r.get("edge") or r.get("stub") else [])
    make("Road_" + r["name"], "PCGTest/Splines/Roads", r["pts"], False, tags)
for zn in P["zones"]:
    tags = ["PCGT_Zone", "PCGT_Zone_" + zn["type"]] + (["PCGT_Zone_City_" + zn["band"]] if zn["band"] else [])
    make("Zone_" + zn["name"], "PCGTest/Splines/Zones/" + zn["type"], zn["pts"], True, tags)
print("road splines", len(P["roads"]), "zone splines", len(P["zones"]))
save()

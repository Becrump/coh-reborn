"""probe: open Epic's PCG demo map and list what drives its PCG components"""
import collections
import unreal
from cpcommon import *  # noqa

ar = unreal.AssetRegistryHelpers.get_asset_registry()
maps = [str(a.package_name) for a in ar.get_assets_by_path("/CitySamplePCG", True) if str(a.asset_class_path.asset_name) == "World"]
print("maps", maps)
les.load_level([m for m in maps if "Demo" in m][0])
w = world()
cls = collections.Counter(a.get_class().get_name() for a in actors.get_all_level_actors())
print("actor classes", cls.most_common(40))
info = []
for a in actors.get_all_level_actors():
    for c in a.get_components_by_class(unreal.PCGComponent):
        g = c.get_graph()
        d = {"actor": a.get_actor_label(), "class": a.get_class().get_name(), "loc": a.get_actor_location(),
             "scale": a.get_actor_scale3d(), "tags": [str(t) for t in a.tags], "graph": g.get_path_name() if g else None,
             "partitioned": c.get_editor_property("is_component_partitioned"),
             "trigger": str(c.get_editor_property("generation_trigger"))}
        try:
            gi = c.get_editor_property("graph_instance")
            pb = gi.get_editor_property("parameters_overrides")
            d["params"] = str(pb)[:600]
        except Exception as e:
            d["params"] = "n/a " + str(e)[:80]
        info.append(d)
for a in actors.get_all_level_actors():
    if a.get_component_by_class(unreal.SplineComponent) and not a.get_component_by_class(unreal.PCGComponent):
        info.append({"spline_actor": a.get_actor_label(), "class": a.get_class().get_name(), "tags": [str(t) for t in a.tags],
                     "loc": a.get_actor_location(), "folder": str(a.get_folder_path())})
print(dump("demo_probe.json", info))
for d in info[:60]:
    print(d)

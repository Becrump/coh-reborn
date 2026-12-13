"""probe: for each demo graph, list nodes that read world actors (tags / classes) and graph user parameters"""
import unreal
from cpcommon import *  # noqa
ar = unreal.AssetRegistryHelpers.get_asset_registry()
out = {}
paths = sorted(str(a.package_name) for a in ar.get_assets_by_path("/CitySamplePCG/Levels/PCG", True))
for p in paths:
    g = el.load_asset(p)
    if not isinstance(g, unreal.PCGGraph):
        continue
    rows = []
    def walk(graph, depth=0):
        for n in graph.nodes:
            s = n.get_settings()
            if s is None:
                continue
            cn = s.get_class().get_name()
            d = None
            for prop in ("actor_selector",):
                try:
                    sel = s.get_editor_property(prop)
                    d = "%s tag=%s class=%s filter=%s" % (cn, sel.get_editor_property("actor_selection_tag"),
                                                     sel.get_editor_property("actor_selection_class"), sel.get_editor_property("actor_filter"))
                except Exception:
                    pass
            if "Subgraph" in cn:
                try:
                    sg = s.get_editor_property("subgraph")
                    d = "%s -> %s" % (cn, sg.get_path_name() if sg else None)
                    if sg and depth < 2:
                        walk(sg, depth + 1)
                except Exception:
                    pass
            if d or any(k in cn for k in ("GetSpline", "DataFromActor", "GetActor", "GetPrimitive", "Landscape", "Volume", "WorldRay", "Water")):
                rows.append(("  " * depth) + (d or cn))
    walk(g)
    try:
        ups = str(g.get_editor_property("user_parameters"))[:400]
    except Exception as e:
        ups = "?"
    out[p] = {"inputs": rows, "user_params": ups}
    print("==", p.split("/")[-1])
    for r in rows:
        print("   ", r)
dump("graph_inputs.json", out)

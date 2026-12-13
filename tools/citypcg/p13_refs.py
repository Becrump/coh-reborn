"""values of the Get_ActorData(ByRef) subgraph-node parameters in every demo graph"""
import os
import unreal
from cpcommon import *  # noqa
H = unreal.PCGGraphParametersHelpers
GETTERS = ["get_soft_object_parameter", "get_soft_object_path_parameter", "get_object_parameter", "get_name_parameter", "get_string_parameter", "get_bool_parameter", "get_enum_parameter", "get_int32_parameter", "get_double_parameter"]
ar = unreal.AssetRegistryHelpers.get_asset_registry()
out = []
for nm in sorted(str(a.asset_name) for a in ar.get_assets_by_path("/CitySamplePCG/Levels/PCG", True)):
    g = el.load_asset("/CitySamplePCG/Levels/PCG/" + nm)
    if not isinstance(g, unreal.PCGGraph): continue
    for n in g.nodes:
        s = n.get_settings()
        if not s or s.get_class().get_name() != "PCGSubgraphSettings": continue
        inst = s.get_editor_property("subgraph_instance")
        sub = inst.get_editor_property("graph") if inst else None
        if not sub or not sub.get_name().startswith("Get_ActorData"): continue
        pn = set()
        for m in sub.nodes:
            ss = m.get_settings()
            if ss and "UserParameterGet" in ss.get_class().get_name():
                try: pn.add(str(ss.get_editor_property("property_name")))
                except Exception: pass
        vals = []
        for p in sorted(pn):
            for gt in GETTERS:
                try:
                    v = getattr(H, gt)(inst, p); vals.append("%s=%s" % (p, v)); break
                except Exception: continue
        out.append("%s | %s | %s" % (nm, n.get_editor_property("node_title"), "; ".join(vals)))
p = os.path.join(OUT, "refs.txt"); open(p, "w", encoding="utf-8").write("\n".join(out)); print(p)

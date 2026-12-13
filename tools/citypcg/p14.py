import unreal
from cpcommon import *  # noqa
g = el.load_asset("/CitySamplePCG/Levels/PCG/PCG_3_1_4_Lots")
for n in g.nodes:
    s = n.get_settings()
    if s and s.get_class().get_name() == "PCGSubgraphSettings" and str(n.get_editor_property("node_title")) == "Get Landmark":
        inst = s.get_editor_property("subgraph_instance")
        sub = inst.get_editor_property("graph")
        print(sub.get_path_name())
        print([m for m in dir(sub) if "param" in m.lower() or "user" in m.lower()])
        for m in sub.nodes:
            ss = m.get_settings()
            if ss: print("  ", m.get_editor_property("node_title"), ss.get_class().get_name(), [ (a, str(ss.get_editor_property(a))[:120]) for a in dir(ss) if "name" in a.lower() and not a.startswith("_") and not callable(getattr(ss,a,None))][:6])
        try: print("params", inst.get_editor_property("parameters_overrides"))
        except Exception as e: print("e", e)
        print([m for m in dir(inst) if "param" in m.lower() or "override" in m.lower()])
        try: print(s.get_editor_property("pins"))
        except Exception as e: print(e)
        break

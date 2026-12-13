import os, collections
import unreal
from cpcommon import *  # noqa
g = el.load_asset("/CitySamplePCG/Levels/PCG/PCG_3_1_4_Lots")
for n in g.nodes:
    s = n.get_settings()
    if not s: continue
    cn = s.get_class().get_name()
    if "Subgraph" in cn or "UserParameter" in cn or "Get" in cn:
        attrs = [a for a in dir(s) if not a.startswith("_") and a not in dir(unreal.PCGSettings)]
        print(cn, attrs[:40])
        for a in ("subgraph", "subgraph_override", "subgraph_instance", "property_name"):
            try: print("   ", a, s.get_editor_property(a))
            except Exception as e: pass
        break
print([ (n.get_settings().get_class().get_name() if n.get_settings() else None) for n in g.nodes])

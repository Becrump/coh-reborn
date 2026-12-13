"""print the upstream chain (3 levels) of the DataFromActor nodes at the top of a graph"""
import os, re
import unreal
from cpcommon import *  # noqa
base = set(dir(unreal.PCGSettings))
def props(s):
    out = []
    for a in dir(s):
        if a.startswith("_") or a in base: continue
        try: v = s.get_editor_property(a)
        except Exception: continue
        if callable(v): continue
        out.append("%s=%s" % (a, re.sub(r"\s+", " ", str(v))[:300]))
    return "; ".join(out)
g = el.load_asset("/CitySamplePCG/Levels/PCG/" + os.environ.get("CITYPCG_GRAPH", "PCG_3_1_4_Lots"))
def pin_upstream(pin):
    res = []
    for e in pin.get_editor_property("edges"):
        for side in ("input_pin", "output_pin"):
            try:
                op = e.get_editor_property(side)
            except Exception:
                continue
            if op and op != pin:
                res.append(op.get_editor_property("node"))
    return res
def title(n):
    s = n.get_settings()
    return "%s[%s]" % (n.get_editor_property("node_title"), s.get_class().get_name().replace("PCG", "").replace("Settings", "") if s else "?")
def up(n, d, seen):
    if d > 4 or n in seen: return
    seen.add(n)
    for ip in n.get_editor_property("input_pins"):
        for u in pin_upstream(ip):
            s = u.get_settings()
            extra = ""
            if s and s.get_class().get_name() == "PCGSubgraphSettings":
                inst = s.get_editor_property("subgraph_instance")
                sub = s.get_editor_property("subgraph_override") or (inst.get_editor_property("graph") if inst else None)
                extra = " -> " + (sub.get_name() if sub else "?")
            elif s:
                extra = " | " + props(s)[:500]
            print("  " * d + "<-%s- %s%s" % (ip.get_editor_property("properties").get_editor_property("label"), title(u), extra))
            up(u, d + 1, seen)
for n in g.nodes:
    s = n.get_settings()
    if s and s.get_class().get_name() == "PCGSubgraphSettings":
        inst = s.get_editor_property("subgraph_instance")
        sub = s.get_editor_property("subgraph_override") or (inst.get_editor_property("graph") if inst else None)
        if not sub or not sub.get_name().startswith("Get_ActorData"): continue
        print("##", title(n), sub.get_name())
        up(n, 1, set())

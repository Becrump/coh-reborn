"""why lots stay empty: dump every Write_Attribute_fromTexture / Density / Filter subgraph call in the
Buildings, LeftOverLots, Lots, OuterForest graphs with its parameter overrides and the textures it uses"""
import os, re
import unreal
from cpcommon import *  # noqa
names = os.environ.get("CITYPCG_GRAPHS", "PCG_3_3_1_Buildings,PCG_3_2_2_LeftOverLots,PCG_3_1_4_Lots,PCG_5_2_OuterForest").split(",")
base = set(dir(unreal.PCGSettings))
H = unreal.PCGGraphParametersHelpers
lines = []
def props(s, n=900):
    out = []
    for a in dir(s):
        if a.startswith("_") or a in base: continue
        try: v = s.get_editor_property(a)
        except Exception: continue
        if callable(v): continue
        out.append("%s=%s" % (a, re.sub(r"\s+", " ", str(v))[:200]))
    return "; ".join(out)[:n]
def inst_params(inst):
    try:
        bag = inst.get_editor_property("parameters_overrides")
        return re.sub(r"\s+", " ", str(bag))[:600]
    except Exception as e:
        return "?"
def walk(g, depth, path):
    if g is None: return
    for n in g.nodes:
        s = n.get_settings()
        if not s: continue
        cn = s.get_class().get_name().replace("PCG", "").replace("Settings", "")
        title = str(n.get_editor_property("node_title")) if hasattr(n, "node_title") else ""
        if cn == "Subgraph":
            inst = s.get_editor_property("subgraph_instance")
            sub = s.get_editor_property("subgraph_override") or (inst.get_editor_property("graph") if inst else None)
            sn = sub.get_name() if sub else "?"
            if any(k in sn for k in ("Texture", "Density", "Filter", "Random", "Noise", "Area", "Size", "Select")):
                lines.append("  " * depth + "* %s/%s  overrides: %s" % (path, sn, inst_params(inst) if inst else "-"))
            if sub and depth < 6:
                walk(sub, depth + 1, path + "/" + sn)
            continue
        if any(k in cn for k in ("Texture", "Density", "Filter", "Noise")):
            lines.append("  " * depth + "- %s %s | %s" % (cn, title, props(s)))
for nm in names:
    lines.append("#### " + nm)
    g = el.load_asset("/CitySamplePCG/Levels/PCG/" + nm)
    if g is None: lines.append("  (not found)"); continue
    walk(g, 0, nm)
p = os.path.join(OUT, "tex_filters.txt")
open(p, "w", encoding="utf-8").write("\n".join(lines))
print(p, len(lines))

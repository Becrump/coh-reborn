"""walk a graph and its subgraphs; list source nodes (actor/component/asset data) with their properties"""
import os, re
import unreal
from cpcommon import *  # noqa
names = os.environ.get("CITYPCG_GRAPHS", "PCG_3_1_4_Lots,PCG_3_3_1_Buildings").split(",")
SKIP = ("Reroute", "Subgraph", "Metadata", "Attribute", "Tag", "Branch", "Gather", "Filter", "Select", "Merge", "Transform", "Sort", "Copy", "Density", "Bounds", "Debug", "Loop", "Switch", "Point", "Math", "Boolean", "Union", "Difference", "Intersection", "Project", "Sampler", "Spawn", "Static", "Create", "Make", "Polygon", "Spline")
base = set(dir(unreal.PCGSettings))
seen = {}
lines = []
def props(s):
    out = []
    for a in dir(s):
        if a.startswith("_") or a in base:
            continue
        try:
            v = s.get_editor_property(a)
        except Exception:
            continue
        if callable(v):
            continue
        out.append("%s=%s" % (a, re.sub(r"\s+", " ", str(v))[:160]))
    return "; ".join(out)
def walk(g, depth):
    if g is None:
        return
    pn = g.get_path_name()
    if pn in seen:
        lines.append("  " * depth + "## (again) " + pn); return
    seen[pn] = 1
    lines.append("  " * depth + "## " + pn)
    for n in g.nodes:
        s = n.get_settings()
        if not s:
            continue
        cn = s.get_class().get_name().replace("PCG", "").replace("Settings", "")
        if cn == "Subgraph":
            inst = s.get_editor_property("subgraph_instance")
            sub = s.get_editor_property("subgraph_override") or (inst.get_editor_property("graph") if inst else None)
            walk(sub, depth + 1)
            continue
        if any(k in cn for k in ("GetActor", "GetSpline", "GetLandscape", "GetVolume", "GetPrimitive", "GetTexture", "GetVirtual", "LoadData", "DataTable", "GetPCGComponent", "DataFromActor", "WorldRay", "GetResource", "Input", "UserParameter", "Collision", "ExternalData", "LoadPCG")):
            lines.append("  " * depth + "- %s | %s" % (cn, props(s)[:700]))
for nm in names:
    walk(el.load_asset("/CitySamplePCG/Levels/PCG/" + nm), 0)
p = os.path.join(OUT, "tree_%s.txt" % os.environ.get("CITYPCG_TAG", "x"))
open(p, "w", encoding="utf-8").write("\n".join(lines))
print(p, len(lines))

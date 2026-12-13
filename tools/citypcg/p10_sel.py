"""every DataFromActor/GetSpline/GetActor* node (recursive) with its full actor selector, per graph"""
import os
import unreal
from cpcommon import *  # noqa
names = os.environ.get("CITYPCG_GRAPHS", "").split(",") or []
ar = unreal.AssetRegistryHelpers.get_asset_registry()
if not names or names == [""]:
    names = sorted(str(a.asset_name) for a in ar.get_assets_by_path("/CitySamplePCG/Levels/PCG", True))
F = ("actor_filter", "actor_selection", "actor_selection_tag", "actor_selection_class", "must_overlap_self", "include_children", "select_multiple")
out = []
def walk(g, path, seen):
    if g is None or g.get_path_name() in seen:
        return
    seen.add(g.get_path_name())
    for n in g.nodes:
        s = n.get_settings()
        if not s:
            continue
        cn = s.get_class().get_name().replace("PCG", "").replace("Settings", "")
        if cn == "Subgraph":
            inst = s.get_editor_property("subgraph_instance")
            sub = s.get_editor_property("subgraph_override") or (inst.get_editor_property("graph") if inst else None)
            walk(sub, path + [sub.get_name() if sub else "?"], seen)
            continue
        try:
            sel = s.get_editor_property("actor_selector")
        except Exception:
            continue
        d = {}
        for f in F:
            try: d[f] = str(sel.get_editor_property(f))
            except Exception: pass
        try:
            cs = s.get_editor_property("component_selector")
            d["comp"] = "%s/%s" % (cs.get_editor_property("component_selection"), cs.get_editor_property("component_selection_tag"))
        except Exception: pass
        try: d["mode"] = str(s.get_editor_property("mode"))
        except Exception: pass
        try: d["pins"] = str([p.label for p in s.get_editor_property("expected_pins")])
        except Exception: pass
        try: d["ovr"] = str(s.get_editor_property("cached_overridable_params") and "")
        except Exception: pass
        out.append("%s | %s | %s | %s" % (path[0], "/".join(path[1:]), cn, d))
for nm in names:
    g = el.load_asset("/CitySamplePCG/Levels/PCG/" + nm)
    if isinstance(g, unreal.PCGGraph):
        walk(g, [nm], set())
p = os.path.join(OUT, "selectors.txt")
open(p, "w", encoding="utf-8").write("\n".join(out))
print(p, len(out))

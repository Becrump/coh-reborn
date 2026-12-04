import collections
import unreal
from cpcommon import *  # noqa
ar = unreal.AssetRegistryHelpers.get_asset_registry()
for p in sorted(str(a.package_name) for a in ar.get_assets_by_path("/CitySamplePCG/Levels/PCG", True)):
    g = el.load_asset(p)
    if not isinstance(g, unreal.PCGGraph):
        continue
    c = collections.Counter()
    extra = []
    for n in g.nodes:
        s = n.get_settings()
        if not s:
            continue
        cn = s.get_class().get_name().replace("PCG", "").replace("Settings", "")
        c[cn] += 1
        txt = s.export_text() if hasattr(s, "export_text") else ""
        for key in ("ActorSelectionTag=", "Tag=", "TagsToSelect", "ComponentSelectionTag=", "SubgraphOverride", "Subgraph=", "ActorSelectionClass="):
            i = txt.find(key)
            if i >= 0:
                extra.append(cn + ": " + txt[i:i + 120].split(",")[0])
    print("==", p.split("/")[-1], dict(c.most_common(25)))
    for e in sorted(set(extra))[:25]:
        print("     ", e)

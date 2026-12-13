"""per volume: user parameter names used by the top-level graph and their values in this level's instance"""
import os
import unreal
from cpcommon import *  # noqa
H = unreal.PCGGraphParametersHelpers
GETTERS = ["get_soft_object_parameter", "get_object_parameter", "get_soft_object_path_parameter", "get_name_parameter", "get_string_parameter", "get_bool_parameter", "get_double_parameter", "get_float_parameter", "get_int32_parameter", "get_vector_parameter", "get_enum_parameter"]
out = []
for a in sorted(actors.get_all_level_actors(), key=lambda a: a.get_actor_label()):
    if a.get_class().get_name() != "PCGVolume":
        continue
    c = a.get_component_by_class(unreal.PCGComponent)
    gi = c.get_editor_property("graph_instance")
    g = gi.get_editor_property("graph")
    names = set()
    for n in g.nodes:
        s = n.get_settings()
        if s and "UserParameterGet" in s.get_class().get_name():
            for prop in ("property_name",):
                try: names.add(str(s.get_editor_property(prop)))
                except Exception: pass
    out.append("== %s (%s)" % (a.get_actor_label(), g.get_name()))
    for nm in sorted(names):
        val = None
        for gt in GETTERS:
            try:
                v = getattr(H, gt)(gi, nm)
                val = "%s: %s" % (gt[4:-10], v)
                break
            except Exception:
                continue
        out.append("   %-28s %s%s" % (nm, val, "  (overridden)" if H.is_overridden(gi, nm) else ""))
p = os.path.join(OUT, "params_%s.txt" % os.environ.get("CITYPCG_TAG", "x"))
open(p, "w", encoding="utf-8").write("\n".join(out))
print(p)

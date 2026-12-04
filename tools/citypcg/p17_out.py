import unreal
from cpcommon import *  # noqa
for a in sorted(actors.get_all_level_actors(), key=lambda a: a.get_actor_label()):
    if a.get_class().get_name() != "PCGVolume": continue
    c = a.get_component_by_class(unreal.PCGComponent)
    o = c.get_generated_graph_output()
    items = o.get_editor_property("tagged_data")
    kinds = {}
    for t in items:
        d = t.get_editor_property("data")
        try: k = d.get_editor_property("data").get_class().get_name()
        except Exception: k = type(d).__name__
        kinds[k] = kinds.get(k, 0) + 1
    print("%-32s gen=%s items=%d %s" % (a.get_actor_label(), c.get_editor_property("generated"), len(items), kinds))

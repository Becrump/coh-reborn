import collections
import unreal
from cpcommon import *  # noqa
tot = collections.Counter()
for a in actors.get_all_level_actors():
    comps = a.get_components_by_class(unreal.InstancedStaticMeshComponent)
    n = sum(c.get_instance_count() for c in comps)
    if a.get_class().get_name() == "PCGVolume" or n:
        o, e = a.get_actor_bounds(False)
        print("%-34s %-22s ism=%4d inst=%7d  center=(%d,%d,%d) ext=(%d,%d,%d) m" % (a.get_actor_label()[:34], a.get_class().get_name()[:22], len(comps), n,
              o.x / 100, o.y / 100, o.z / 100, e.x / 100, e.y / 100, e.z / 100))
    tot[a.get_class().get_name()] += 1
print(tot.most_common(20))

import collections
import unreal
from cpcommon import *  # noqa
w = world()
ws = w.get_world_settings()
print("WP:", [m for m in dir(ws) if "partition" in m.lower()][:5])
try: print("world_partition", ws.get_editor_property("world_partition"))
except Exception as e: print("e", e)
al = actors.get_all_level_actors()
sl = collections.Counter()
for a in al:
    try: s = a.get_editor_property("is_spatially_loaded")
    except Exception: s = "?"
    sl[(a.get_class().get_name() if a.get_class().get_name() in ("PCGVolume", "Actor", "MeshPartition", "StaticMeshActor") else "other", s)] += 1
print(len(al), "actors"); print(sl)
ism = sum(len(a.get_components_by_class(unreal.InstancedStaticMeshComponent)) for a in al)
inst = sum(c.get_instance_count() for a in al for c in a.get_components_by_class(unreal.InstancedStaticMeshComponent))
print("ISM components", ism, "instances", inst)

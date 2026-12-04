"""HLOD probe: world default HLOD layer, instances per PCG volume, partitioning, partition actors"""
import collections, unreal
from cpcommon import *  # noqa
w = world(); ws = w.get_world_settings()
for k in ("default_hlod_layer",):
    try: print(k, ws.get_editor_property(k))
    except Exception as e: print(k, "ERR", e)
al = actors.get_all_level_actors()
cls = collections.Counter(a.get_class().get_name() for a in al); print(cls.most_common(12))
for a in al:
    if a.get_class().get_name() != "PCGVolume": continue
    pc = a.get_component_by_class(unreal.PCGComponent)
    n = sum(c.get_instance_count() for c in a.get_components_by_class(unreal.InstancedStaticMeshComponent))
    ism = len(a.get_components_by_class(unreal.InstancedStaticMeshComponent))
    sm = len(a.get_components_by_class(unreal.StaticMeshComponent)) - ism
    try: part = pc.get_editor_property("is_partitioned")
    except Exception as e: part = "?"
    try: hl = a.get_editor_property("hlod_layer")
    except Exception as e: hl = "?"
    print("%-36s inst=%8d ism=%5d sm=%4d partitioned=%s hlod=%s" % (a.get_actor_label(), n, ism, sm, part, hl))

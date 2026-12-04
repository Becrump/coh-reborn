"""Step 5b: report the PCG output (partition actors, ISM components / instances) and save the level.
Run after s05_pcg.py once generation has settled (run it twice: same numbers = done)."""
import unreal
from common import *  # noqa

require_map()
parts = [a for a in actors.get_all_level_actors() if a.get_class().get_name() == "PCGPartitionActor"]
isms, inst = 0, 0
for a in parts:
    for c in a.get_components_by_class(unreal.InstancedStaticMeshComponent):
        isms += 1
        inst += c.get_instance_count()
gen = [a for a in actors.get_all_level_actors() if a.get_actor_label().startswith("PCGT_")
       and a.get_component_by_class(unreal.PCGComponent)]
print("PCG volumes", len(gen), "partition actors", len(parts), "ISM components", isms, "instances", inst)
print("level actors total", len(actors.get_all_level_actors()))
if unreal.SystemLibrary.get_command_line().find("PCGTEST_NOSAVE") < 0:
    save()
    print("saved")

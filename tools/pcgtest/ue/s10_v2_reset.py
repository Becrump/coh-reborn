"""v2 step 0: clear the v1 build out of L_AtlasPCG (PCG output, PCG volumes, ground, street tiles,
water). Keeps the sky, placeholders and player start (s04 / s06 re-place those)."""
import unreal
from common import *  # noqa

require_map()
for a in actors.get_all_level_actors():
    c = a.get_component_by_class(unreal.PCGComponent)
    if c and a.get_actor_label().startswith("PCGT_"):
        c.cleanup(True)
n = 0
for a in actors.get_all_level_actors():
    if a.get_class().get_name() == "PCGPartitionActor":
        actors.destroy_actor(a)
        n += 1
print("partition actors removed", n)
for f in ("PCGTest/Generators", "PCGTest/Ground", "PCGTest/Streets", "PCGTest/Water", "PCGTest/Splines"):
    print(f, clear_folder(f))
save()

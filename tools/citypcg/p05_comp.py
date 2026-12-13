import unreal
from cpcommon import *  # noqa
a = [a for a in actors.get_all_level_actors() if a.get_actor_label() == "PCG_1_1_Terrain"][0]
c = a.get_component_by_class(unreal.PCGComponent)
print([m for m in dir(c) if "gen" in m.lower() or "clean" in m.lower() or "dirty" in m.lower()])
s = unreal.get_editor_subsystem(unreal.PCGSubsystem) if hasattr(unreal, "PCGSubsystem") else None
print("subsystem", s, [m for m in dir(s) if not m.startswith("_")][:80] if s else "")
print([x for x in dir(unreal) if x.startswith("PCG") and ("Subsystem" in x or "Library" in x or "Blueprint" in x)])

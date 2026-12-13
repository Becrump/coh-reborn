import unreal
from cpcommon import *  # noqa
for a in actors.get_all_level_actors():
    if a.get_class().get_name() == "PCGVolume":
        print(a.get_name(), a.get_actor_label())

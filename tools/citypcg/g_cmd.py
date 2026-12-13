"""one small editor command for gen_all.py: CITYPCG_CMD=list|start|clean|status|save, CITYPCG_VOL=<volume label>"""
import os
import unreal
from cpcommon import *  # noqa
cmd = os.environ["CITYPCG_CMD"]
vols = {a.get_actor_label(): a for a in actors.get_all_level_actors() if a.get_class().get_name() == "PCGVolume"}
if cmd == "list":
    print("VOLS=" + ";".join(sorted(vols)))
elif cmd == "save":
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print("SAVED")
else:
    c = vols[os.environ["CITYPCG_VOL"]].get_component_by_class(unreal.PCGComponent)
    if cmd == "start":
        c.cleanup(True)
        c.generate(True)
        print("STARTED")
    elif cmd == "clean":
        c.cleanup(True)
        print("CLEANED")
    elif cmd == "status":
        busy = not c.get_editor_property("generated")
        n = len(c.get_generated_graph_output().get_editor_property("tagged_data"))
        print("BUSY=%s ITEMS=%d" % (busy, n))

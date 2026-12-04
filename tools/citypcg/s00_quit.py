import unreal
from cpcommon import *  # noqa
for a in actors.get_all_level_actors():
    if a.get_class().get_name() == "CameraActor":
        actors.destroy_actor(a)
unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
unreal.SystemLibrary.quit_editor()

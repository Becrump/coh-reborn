import unreal
from cpcommon import *  # noqa
print(world().get_path_name())
print(sorted(a.get_actor_label() for a in actors.get_all_level_actors() if a.get_actor_label().startswith(("Artery", "LandmarkPark", "LAKE", "HighWay", "HighRise", "Terrain"))))
try:
    les.editor_set_viewport_realtime(False) if hasattr(les, "editor_set_viewport_realtime") else unreal.SystemLibrary.execute_console_command(None, "r.ScreenPercentage 50")
except Exception as e: print(e)

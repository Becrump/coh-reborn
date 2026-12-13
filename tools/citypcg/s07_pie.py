"""PIE control for the benchmark (the -game build crashes at start in 5.8: MeshPartitionEditor
'Assertion failed: DescriptorCache', MeshPartitionWorldUpdater.cpp:67, so the flythrough runs in a
1920x1080 PIE window instead; the window size/mode is not exposed to Python, bench_pie.py
writes it into EditorPerProjectUserSettings.ini while the editor is closed).  CITYPCG_PIE=start | cmd:<console command> | stop"""
import os, unreal
act = os.environ.get("CITYPCG_PIE", "start")
les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
ues = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
if act == "start":
    les.editor_request_begin_play()
    print("PIE requested")
elif act.startswith("cmd:"):
    w = ues.get_game_world()
    print("game world:", w.get_name() if w else None)
    for c in act[4:].split(";"):
        unreal.SystemLibrary.execute_console_command(w, c)
        print("ran", c)
elif act == "stop":
    les.editor_request_end_play()
    print("PIE stop requested")

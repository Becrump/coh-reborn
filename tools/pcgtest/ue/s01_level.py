"""Step 1a: an empty (not yet partitioned) level /Game/PCGTest/L_AtlasPCG plus the conversion ini next to it.

Python cannot reach the World Partition runtime hash classes and the console `set` command is
blocked in the editor, so the level is made plain here and then converted by
WorldPartitionConvertCommandlet (s01b_convert.cmd) with L_AtlasPCG.ini, which picks the classic
RuntimeSpatialHash and its grids: MainGrid 256 m cells / 768 m range, Far 1024 m / 3000 m.
Deletes an earlier L_AtlasPCG (only that map and its HLOD layers). Leaves the editor on Entry."""
import os
import unreal
from common import *  # noqa

INI = r"""[/Script/UnrealEd.WorldPartitionConvertCommandlet]
EditorHashClass=/Script/CoreUObject.Class'/Script/Engine.WorldPartitionEditorSpatialHash'
RuntimeHashClass=/Script/CoreUObject.Class'/Script/Engine.WorldPartitionRuntimeSpatialHash'

[/Script/Engine.WorldPartitionRuntimeSpatialHash]
Grids=(GridName="MainGrid",CellSize=25600,LoadingRange=76800.000000,bBlockOnSlowStreaming=False,Priority=0)
Grids=(GridName="Far",CellSize=102400,LoadingRange=300000.000000,bBlockOnSlowStreaming=False,Priority=1)
"""

if world().get_path_name().startswith(MAP):
    levels.load_level("/Engine/Maps/Entry")
for p in el.list_assets(ROOT, recursive=False):
    nm = p.split("/")[-1].split(".")[0]
    if nm == "L_AtlasPCG" or nm.startswith("L_AtlasPCG_HLODLayer"):
        print("delete", p, el.delete_asset(p.split(".")[0]))
assert levels.new_level(MAP, False), "new_level failed"
levels.save_current_level()
levels.load_level("/Engine/Maps/Entry")
content = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir())
ini = os.path.join(content, "PCGTest", "L_AtlasPCG.ini")
with open(ini, "w") as f:
    f.write(INI)
print("plain level saved; ini", ini)

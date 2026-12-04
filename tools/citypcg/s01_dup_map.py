"""step 1: copy Epic's PCG demo map to /Game/CoHCity/Maps/L_CoHAtlas (the demo itself is left untouched)"""
import os
import unreal
from cpcommon import *  # noqa
SRC = "/CitySamplePCG/Levels/L_CitySamplePCG_Demo"
DST = ROOT + "/Maps/" + os.environ.get("CITYPCG_MAPNAME", "L_CoHAtlas")
les.load_level("/Engine/Maps/Entry")
unreal.SystemLibrary.collect_garbage()
if el.does_asset_exist(DST):
    print("exists already", DST)
else:
    ok = el.duplicate_asset(SRC, DST)
    print("duplicated", ok)
    el.save_directory(ROOT)
if os.environ.get("CITYPCG_LOAD", "1") == "1":
    les.load_level(DST)
n = len(actors.get_all_level_actors())
print("actors in copy", n)

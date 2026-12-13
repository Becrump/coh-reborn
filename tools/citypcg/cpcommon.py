"""shared helpers for the CoHCityPCG editor steps (run through run.py)"""
import json
import os
import unreal

ROOT = "/Game/CoHCity"
el = unreal.EditorAssetLibrary
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
tools = unreal.AssetToolsHelpers.get_asset_tools()
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg"


def world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def dump(name, obj):
    os.makedirs(OUT, exist_ok=True)
    p = os.path.join(OUT, name)
    json.dump(obj, open(p, "w"), indent=1, default=str)
    return p

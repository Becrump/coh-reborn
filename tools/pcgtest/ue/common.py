"""Shared helpers for the PCG test map scripts (run inside the editor with run.py)."""
import json
import os

import unreal

ROOT = "/Game/PCGTest"
MAP = ROOT + "/L_AtlasPCG"
PLAN = os.environ.get("PCGTEST_PLAN", r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\pcgtest\plan\city_plan.json")
REBORN_OUT = os.environ.get("ATLAS_REBORN_OUT", r"C:\Users\rtcru\CoHReborn\out\atlas_reborn")

el = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
mel = unreal.MaterialEditingLibrary


def plan():
    with open(PLAN) as f:
        return json.load(f)


def world():
    return editor.get_editor_world()


def console(cmd):
    unreal.SystemLibrary.execute_console_command(world(), cmd)


def require_map():
    path = world().get_path_name()
    assert path.startswith(MAP), "open %s first (current: %s)" % (MAP, path)


def by_folder(prefix):
    return [a for a in actors.get_all_level_actors() if str(a.get_folder_path()).startswith(prefix)]


def clear_folder(prefix):
    n = 0
    for a in by_folder(prefix):
        actors.destroy_actor(a)
        n += 1
    return n


def spawn(cls_or_obj, x, y, z, yaw=0.0, label=None, folder=None, tags=()):
    loc = unreal.Vector(x * 100, y * 100, z * 100)
    rot = unreal.Rotator(roll=0, pitch=0, yaw=yaw)
    if isinstance(cls_or_obj, (type, unreal.Class)):
        a = actors.spawn_actor_from_class(cls_or_obj, loc, rot)
    else:
        a = actors.spawn_actor_from_object(cls_or_obj, loc, rot)
    if label:
        a.set_actor_label(label)
    if folder:
        a.set_folder_path(folder)
    if tags:
        a.tags = [unreal.Name(t) for t in tags]
    return a


def set_grid(actor, grid):
    """runtime grid of a World Partition actor (RuntimeSpatialHash grid name)"""
    actor.set_editor_property("runtime_grid", grid)


def save():
    levels.save_current_level()
    el.save_directory(ROOT, only_if_is_dirty=True, recursive=True)

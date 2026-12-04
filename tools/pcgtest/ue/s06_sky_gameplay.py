"""Step 6: lighting and gameplay.

SkyAtmosphere, sun (DirectionalLight, atmosphere sun, 10 lux like the engine Open World template,
afternoon angle), SkyLight (real-time capture), ExponentialHeightFog, VolumetricCloud; project
defaults otherwise (Lumen from project settings). All non-spatially-loaded (always present).
PlayerStart on the plaza south of the statue placeholder. No GameMode override: the Atlas HD map
(AtlasPark_DressingStudy_Nanite) has none either, both use the project default CoHGameMode."""
import unreal
from common import *  # noqa

require_map()
print("cleared", clear_folder("PCGTest/Lighting"), clear_folder("PCGTest/Gameplay"))
F = "PCGTest/Lighting"


def always(a):
    a.set_editor_property("is_spatially_loaded", False)
    return a


always(spawn(unreal.SkyAtmosphere, 0, 0, 0, label="PCGT_SkyAtmosphere", folder=F))
sun = always(spawn(unreal.DirectionalLight, 0, 0, 200, label="PCGT_Sun", folder=F))
sun.set_actor_rotation(unreal.Rotator(roll=0, pitch=-38, yaw=-125), False)
lc = sun.get_component_by_class(unreal.DirectionalLightComponent)
lc.set_editor_property("intensity", 10.0)
lc.set_editor_property("atmosphere_sun_light", True)
lc.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
sky = always(spawn(unreal.SkyLight, 0, 0, 300, label="PCGT_SkyLight", folder=F))
sc = sky.get_component_by_class(unreal.SkyLightComponent)
sc.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
sc.set_editor_property("real_time_capture", True)
fog = always(spawn(unreal.ExponentialHeightFog, 0, 0, 0, label="PCGT_HeightFog", folder=F))
fc = fog.get_component_by_class(unreal.ExponentialHeightFogComponent)
fc.set_editor_property("fog_density", 0.008)
fc.set_editor_property("fog_height_falloff", 0.05)
try:
    always(spawn(unreal.VolumetricCloud, 0, 0, 0, label="PCGT_Clouds", folder=F))
except Exception as e:
    print("no clouds", e)
P = plan()
st = P["placeholders"][0]
ps = always(spawn(unreal.PlayerStart, st["x"], st["y"] - 40, st["z"] + 1.2, 90, label="PCGT_PlayerStart",
                  folder="PCGTest/Gameplay"))
ws = world().get_world_settings()
print("game mode override", ws.get_editor_property("default_game_mode"))
save()
print("sky, sun, sky light, fog, clouds, player start at", ps.get_actor_location())

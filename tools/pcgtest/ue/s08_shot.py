"""Editor screenshot from a named camera spot (one per call; the shot is written a frame later).

    python run.py s08_shot.py PCGTEST_SHOT=<name>
Spots are in SPOTS (metres / degrees); "street_*" spots stand at the plan's street light nearest
to the given point, 1.7 m up, looking along the street. Output: <project>/Saved/Screenshots/..."""
import math
import os
import unreal
from common import *  # noqa

require_map()
P = plan()
SPOTS = {
    "aerial_overview": (40, 1050, 520, 90 + 180, -28),
    "plaza_placeholders": (40, -75, 28, 90, -12),
    "plaza_ground": (-60, 330, 2.2, -55, 4),
    "park_lakes": (300, 345, 22, -60, -10),
    "skyline_from_bay": (40, -860, 25, 90, 2),
    "high_aerial": (-300, 700, 1100, -50, -45),
    "street_core": (-200, 120),
    "street_mid": (620, 330),
    "street_waterfront": (100, -560),
    "street_lowrise": (-700, 300),
}
name = os.environ["PCGTEST_SHOT"]
s = SPOTS[name]
if len(s) == 2:
    l = min(P["lamps"], key=lambda q: (q["x"] - s[0]) ** 2 + (q["y"] - s[1]) ** 2)
    r = math.radians(l["yaw"])
    # step 4 m into the street from the lamp, look along it
    x, y, z = l["x"] + 4 * math.cos(r), l["y"] + 4 * math.sin(r), l["z"] + 1.7
    yaw, pitch = l["yaw"] + 90, 3
else:
    x, y, z, yaw, pitch = s
for a in actors.get_all_level_actors():
    if a.get_actor_label() == "PCGT_ShotCam":
        actors.destroy_actor(a)
cam = spawn(unreal.CameraActor, x, y, z, label="PCGT_ShotCam", folder="PCGTest/Cameras")
cam.set_actor_rotation(unreal.Rotator(roll=0, pitch=pitch, yaw=yaw), False)
cam.get_component_by_class(unreal.CameraComponent).set_editor_property("field_of_view", 75.0)
unreal.AutomationLibrary.take_high_res_screenshot(1920, 1080, "PCGTest_" + name + ".png", cam)
print("shot queued", name, round(x, 1), round(y, 1), round(z, 1), round(yaw, 1), pitch)

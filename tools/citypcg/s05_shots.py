"""screenshots (1920x1080) from fixed spots; heights are above the traced ground.
CITYPCG_SHOTS=name,name limits; files: <project>/Saved/Screenshots/WindowsEditor/CoHCity_<name>.png"""
import os
import unreal
from cpcommon import *  # noqa

SPOTS = {  # name: (cam x, y, height above ground m), (target x, y, height m)  -- UE metres
    "aerial_overview": ((900, -1500, 650), (250, 350, 0)),
    "plaza_hall": ((40, -70, 25), (40, 200, 15)),
    "cs_street_canyon": ((40, -330, 1.8), (40, 0, 20)),
    "cs_intersection": ((75, -85, 1.7), (-10, 20, 8)),
    "cs_aerial_skyline": ((420, 1250, 90), (60, -100, 60)),
    "atlas_ave": ((520, -40, 6), (0, -40, 15)),
    "lake_park": ((560, 160, 60), (430, 300, 0)),
    "waterfront": ((-300, 760, 12), (-600, 500, 0)),
    "high_aerial": ((300, 300, 2600), (300, 301, 0)),
    "demo_aerial": ((-100, -1500, 900), (-100, 0, 0)),
}
only = [s for s in os.environ.get("CITYPCG_SHOTS", "").split(",") if s]
w = world()


def ground(x, y):
    hit = unreal.SystemLibrary.line_trace_single(w, unreal.Vector(x * 100, y * 100, 200000), unreal.Vector(x * 100, y * 100, -100000),
                                                 unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, True, [], unreal.DrawDebugTrace.NONE, True)
    if hit:
        return hit.to_tuple()[4].z / 100  # impact point
    return 0.0


for name, ((cx, cy, ch), (tx, ty, th)) in SPOTS.items():
    if only and name not in only:
        continue
    c = unreal.Vector(cx * 100, cy * 100, (ground(cx, cy) + ch) * 100)
    t = unreal.Vector(tx * 100, ty * 100, (ground(tx, ty) + th) * 100)
    # one camera per shot: the screenshots are taken on later frames (s05b removes the cameras)
    cam = actors.spawn_actor_from_class(unreal.CameraActor, c, unreal.MathLibrary.find_look_at_rotation(c, t))
    cam.camera_component.set_editor_property("field_of_view", 70)
    unreal.AutomationLibrary.take_high_res_screenshot(1920, 1080, "CoHCity_%s.png" % name, cam)
    print("shot", name, round(c.z / 100, 1))

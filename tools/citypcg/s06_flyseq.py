"""step 6: flythrough camera for benchmarking in -game (CitySample has no CoH flythrough code).
Builds /Game/CoHCity/Bench/LS_Flythrough from flythrough_cohcity.txt (same X,Y,Z cm format as the CoH
tool's path files): 20 s hold at the start so the city streams in, then 30 m/s along the path, looking
where it flies, 15 deg down. CITYPCG_FLY=add puts an auto-playing LevelSequenceActor (label
BENCH_Flythrough) in the open map; CITYPCG_FLY=remove deletes it again (do that before normal play)."""
import math
import os
import unreal
from cpcommon import *  # noqa
MODE = os.environ.get("CITYPCG_FLY", "add")
for a in actors.get_all_level_actors():
    if a.get_actor_label() == "BENCH_Flythrough":
        actors.destroy_actor(a)
if MODE == "remove":
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print("removed"); raise SystemExit
here = os.path.dirname(os.path.abspath(__file__))
pts = [tuple(map(float, l.split("#")[0].split(","))) for l in open(os.path.join(here, "flythrough_cohcity.txt")) if l.strip() and not l.startswith("#")]
FPS, SPEED, HOLD, PITCH = 30, 3000.0, 20.0, -15.0
path = ROOT + "/Bench/LS_Flythrough"
if el.does_asset_exist(path):
    el.delete_asset(path)
seq = tools.create_asset("LS_Flythrough", ROOT + "/Bench", unreal.LevelSequence, unreal.LevelSequenceFactoryNew())
seq.set_display_rate(unreal.FrameRate(FPS, 1))
cam = seq.add_spawnable_from_class(unreal.CineCameraActor)
tr = cam.add_track(unreal.MovieScene3DTransformTrack)
sec = tr.add_section()
ch = sec.get_all_channels()   # loc x y z, rot roll pitch yaw, scale x y z
yaws = []
for a, b in zip(pts, pts[1:]):
    y = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
    if yaws:
        while y - yaws[-1] > 180: y -= 360
        while y - yaws[-1] < -180: y += 360
    yaws.append(y)
t = HOLD
times = [0.0, HOLD]
for a, b in zip(pts, pts[1:]):
    t += math.dist(a, b) / SPEED
    times.append(t)
end = int(math.ceil(times[-1] * FPS))


def key(c, sec_t, v):
    ch[c].add_key(unreal.FrameNumber(int(round(sec_t * FPS))), v, 0.0, unreal.MovieSceneTimeUnit.DISPLAY_RATE, unreal.MovieSceneKeyInterpolation.LINEAR)


key(0, 0, pts[0][0]); key(1, 0, pts[0][1]); key(2, 0, pts[0][2])
for i, p in enumerate(pts):
    key(0, times[i + 1], p[0]); key(1, times[i + 1], p[1]); key(2, times[i + 1], p[2])
for c in (3,):
    key(c, 0, 0.0)
key(4, 0, PITCH)
key(5, 0, yaws[0])
for i, y in enumerate(yaws):
    t0, t1 = times[i + 1], times[i + 2]
    key(5, min(t0 + 2.0, (t0 + t1) / 2), y)
    key(5, max(t1 - 0.5, (t0 + t1) / 2 + 0.1), y)
for c in (6, 7, 8):
    key(c, 0, 1.0)
sec.set_range(0, end)
seq.set_playback_start(0)
seq.set_playback_end(end)
cut = seq.add_track(unreal.MovieSceneCameraCutTrack)
cs = cut.add_section()
cs.set_range(0, end)
try:
    bid = seq.get_portable_binding_id(seq, cam)
except Exception:
    bid = unreal.MovieSceneSequenceExtensions.get_binding_id(seq, cam)
cs.set_camera_binding_id(bid)
el.save_loaded_asset(seq)
print("sequence %.0f s, %d frames, %.2f km" % (times[-1], end, sum(math.dist(a, b) for a, b in zip(pts, pts[1:])) / 1e5))
if MODE == "add":
    a = actors.spawn_actor_from_class(unreal.LevelSequenceActor, unreal.Vector(0, 0, 0))
    a.set_actor_label("BENCH_Flythrough")
    a.set_sequence(seq)
    ps = a.get_editor_property("playback_settings")
    ps.set_editor_property("auto_play", True)
    lc = ps.get_editor_property("loop_count")
    lc.set_editor_property("value", -1)
    ps.set_editor_property("loop_count", lc)
    a.set_editor_property("playback_settings", ps)
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print("BENCH_Flythrough added (auto play, loops)")

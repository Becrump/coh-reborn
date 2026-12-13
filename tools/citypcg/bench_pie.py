"""flythrough benchmark of the CoHCityPCG map in a PIE window (see s07_pie.py for why not -game).
Restarts the editor at normal (not the generation-time low) settings, starts PIE (the BENCH_Flythrough
sequence auto-plays), records a CSV profile for hold + flight seconds, stops, analyzes.
    python bench_pie.py [seconds_of_flight]"""
import glob, os, subprocess, sys, time
here = os.path.dirname(os.path.abspath(__file__))
sys.argv = [sys.argv[0], "/CitySamplePCG/Levels/L_CitySamplePCG_Demo"] + sys.argv[1:]
import bench_cohcity as B
py = sys.executable
def run(a): 
    p = subprocess.run([py, os.path.join(here, "run.py"), os.path.join(here, "s07_pie.py"), "CITYPCG_PIE=" + a], capture_output=True, text=True)
    print(p.stdout.strip()[-400:], p.stderr.strip()[-400:]); return p
INI = r"G:\Projects\CoHCityPCG\Saved\Config\WindowsEditor\EditorPerProjectUserSettings.ini"
subprocess.run([py, os.path.join(here, "run.py"), os.path.join(here, "s00_quit.py")], capture_output=True)
for _ in range(60):
    if "UnrealEditor.exe" not in subprocess.run(["tasklist"], capture_output=True, text=True).stdout: break
    time.sleep(5)
time.sleep(5)
# PIE in a floating 1920x1080 window (these settings are not exposed to Python; the editor rewrites
# this ini on exit, so it is edited while the editor is closed)
want = {"NewWindowWidth": "1920", "NewWindowHeight": "1080", "NewWindowPosition": "(X=0,Y=0)",
        "CenterNewWindow": "False", "LastExecutedPlayModeType": "PlayMode_InEditorFloating"}
lines, sec = [], None
for l in open(INI, encoding="utf-8-sig").read().splitlines():
    if l.startswith("["):
        sec = l
        lines.append(l)
        if l == "[/Script/UnrealEd.LevelEditorPlaySettings]":
            lines += ["%s=%s" % kv for kv in want.items()]
        continue
    if sec == "[/Script/UnrealEd.LevelEditorPlaySettings]" and l.split("=", 1)[0] in want:
        continue
    lines.append(l)
open(INI, "w", encoding="utf-8").write("\n".join(lines) + "\n")
env = dict(os.environ, CITYPCG_NOLOW="1", CITYPCG_CMDS="gc.TimeBetweenPurgingPendingKillObjects 900")
if subprocess.run([py, os.path.join(here, "restart.py"), B.MAP], env=env).returncode:
    sys.exit("editor did not come up")
time.sleep(60)  # let the editor settle (shader/asset loading after ready)
csvdir = r"G:\Projects\CoHCityPCG\Saved\Profiling\CSV"
before = set(glob.glob(os.path.join(csvdir, "*.csv")))
run("start")
time.sleep(15)
run("cmd:scalability 2;r.ScreenPercentage 87;t.MaxFPS 0;r.VSync 0;csvprofile start")
t0 = time.time(); peak = 0
while time.time() - t0 < B.FLIGHT + 10:
    time.sleep(5)
    out = subprocess.run(["tasklist", "/fi", "imagename eq UnrealEditor.exe", "/fo", "csv", "/nh"], capture_output=True, text=True).stdout
    try: peak = max(peak, int(out.split('","')[4].replace(" K", "").replace(",", "").replace('"', "").strip()) // 1024)
    except Exception: pass
run("cmd:csvprofile stop")
time.sleep(20)
run("stop")
new = sorted(set(glob.glob(os.path.join(csvdir, "*.csv"))) - before)
if not new: sys.exit("no CSV written")
B.HOLD = 0.0  # the capture starts after the sequence hold; the path loops, so every captured second is flight
B.analyze(new[-1], peak, "pie")

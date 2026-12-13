"""run gen_all.py over a volume list; if the editor dies (UE 5.8 PCG/GC race, GPU hang) restart it on MAP
and continue from the volume that was running. Each finished volume is saved by gen_all.
    python gen_supervised.py <map> <substr,substr,...> <logfile>"""
import os, subprocess, sys, time
here = os.path.dirname(os.path.abspath(__file__))
MAP, todo, LOG = sys.argv[1], sys.argv[2].split(","), sys.argv[3]
done = set()
for attempt in range(6):
    rest = [t for t in todo if t not in done]
    if not rest:
        break
    if "UnrealEditor.exe" not in subprocess.run(["tasklist"], capture_output=True, text=True).stdout:
        open(LOG, "a").write("restarting editor (attempt %d)\n" % attempt)
        subprocess.run([sys.executable, os.path.join(here, "restart.py"), MAP])
    p = subprocess.Popen([sys.executable, "-u", os.path.join(here, "gen_all.py"), ",".join(rest)], stdout=subprocess.PIPE, text=True)
    for line in p.stdout:
        open(LOG, "a").write(line)
        for t in rest:
            if line.startswith("PCG_") and t in line.split()[0] and "SAVED" in line:
                done.add(t)
    p.wait()
    if p.returncode == 0 and len(done) == len(todo):
        break
    # editor gone or hung: make sure it is closed before restarting
    time.sleep(10)
    subprocess.run(["taskkill", "/F", "/IM", "UnrealEditor.exe"], capture_output=True)
    time.sleep(10)
open(LOG, "a").write("DONE %d/%d\n" % (len(done), len(todo)))

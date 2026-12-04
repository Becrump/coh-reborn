"""generate every PCG volume of the open map in numbered order, waiting for each; times -> generate_times.json
    python gen_all.py [substring,substring...]"""
import json, os, subprocess, sys, time
here = os.path.dirname(os.path.abspath(__file__))
OUT = r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg"


def cmd(c, vol=""):
    p = subprocess.run([sys.executable, os.path.join(here, "run.py"), os.path.join(here, "g_cmd.py"), "CITYPCG_CMD=" + c, "CITYPCG_VOL=" + vol],
                       capture_output=True, text=True)
    return p.stdout


only = [s for s in (sys.argv[1].split(",") if len(sys.argv) > 1 else []) if s]
vols = [l for l in cmd("list").split("VOLS=")[1].split()[0].split(";") if l]
times = []
T0 = time.time()
for v in vols:
    if only and not any(o in v for o in only):
        continue
    t0 = time.time()
    cmd("start", v)
    time.sleep(2)
    st = cmd("start", v) if False else None
    while True:
        for _try in range(40):          # the editor does not answer while a big graph runs
            st = cmd("status", v)
            if "BUSY=" in st:
                break
            time.sleep(15)
        if "BUSY=" not in st:
            print("EDITOR GONE during", v, st[-200:]); sys.exit(2)
        if "BUSY=False" in st:
            time.sleep(8)                # PCG can flip back while queued work runs: must stay generated
            st2 = cmd("status", v)
            if "BUSY=False" in st2:
                break
        time.sleep(3)
        if time.time() - t0 > 1200:
            print("TIMEOUT", v); break
    dt = time.time() - t0
    if "BUSY=False" not in cmd("status", v) and not os.environ.get("CITYPCG_RETRIED"):
        print("  %s lost its output, generating again" % v, flush=True)
    times.append([v, round(dt, 1)])
    sv = cmd("save").strip() if os.environ.get("CITYPCG_SAVE_EACH", "1") == "1" else "-"
    if not sv:
        print("EDITOR GONE while saving", v); sys.exit(2)
    print("%-36s %7.1f s  %s" % (v, dt, sv.splitlines()[0]), flush=True)
print(cmd("save").strip())
print("total %.1f s" % (time.time() - T0))
json.dump(times, open(os.path.join(OUT, "generate_times.json"), "w"), indent=1)

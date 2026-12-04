"""benchmark the CoHCityPCG map in -game: the BENCH_Flythrough sequence (s06_flyseq.py) flies the path, a
CSV profile records every frame. Same idea as tools/build/flythrough_city.cmd for COHREBORN maps: 20 s to
stream in, then 30 m/s along the path at the High preset, 1920x1080.
    python bench_cohcity.py [map] [seconds_of_flight]
Editor must be closed. Result: one line appended to exports/citypcg/bench_results.txt + frame CSV copy."""
import csv, glob, os, shutil, statistics, subprocess, sys, time
PROJ = r"G:\Projects\CoHCityPCG"
EXE = r"C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe"
OUT = r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg"
MAP = sys.argv[1] if len(sys.argv) > 1 else "/CitySamplePCG/Levels/L_CitySamplePCG_Demo"
FLIGHT = float(sys.argv[2]) if len(sys.argv) > 2 else 204.0
HOLD = 20.0
def analyze(path, peak_ram=0, tag="game"):
    rows = list(csv.reader(open(path, newline="")))
    hdr = rows[0]
    fi0 = hdr.index("FrameTime")
    def _num(x):
        try: float(x); return True
        except ValueError: return False
    data = [r for r in rows[1:] if len(r) > fi0 and _num(r[fi0])]  # col 0 is EVENTS; rows grow as new stats appear
    open(os.path.join(OUT, "bench_csv_columns.txt"), "w").write("\n".join(hdr))
    fi = hdr.index("FrameTime")
    ft = [float(r[fi]) for r in data]
    cum, sel = 0.0, []
    for i, f in enumerate(ft):
        cum += f / 1000
        if HOLD <= cum <= HOLD + FLIGHT:
            sel.append(i)
    fts = [ft[i] for i in sel]
    def col_peak(name):
        if name in hdr:
            j = hdr.index(name)
            vals = [float(data[i][j]) for i in sel if len(data[i]) > j and data[i][j]]
            return max(vals) if vals else None
    s = sorted(fts)
    res = {
        "map": MAP, "frames": len(fts), "seconds": round(sum(fts) / 1000, 1),
        "avg_fps": round(1000 * len(fts) / sum(fts), 1),
        "low1_fps": round(1000 / s[int(len(s) * 0.99) - 1], 1),
        "worst_ms": round(s[-1], 1),
        "hitch50": sum(1 for f in fts if f > 50), "hitch200": sum(1 for f in fts if f > 200),
        "gpu_ms_median": round(statistics.median(float(data[i][hdr.index("GPUTime")]) for i in sel if len(data[i]) > hdr.index("GPUTime")), 1) if "GPUTime" in hdr else None,
        "ram_peak_mb_tasklist": peak_ram,
        "physical_used_peak_mb": col_peak("PhysicalUsedMB"),
        "vram_local_used_peak_mb": col_peak("GPUMem/LocalUsedMB"),
    }
    line = "%s FLYTHROUGH[%s] %s" % (time.strftime("%Y-%m-%d %H:%M"), tag, res)
    open(os.path.join(OUT, "bench_results.txt"), "a").write(line + "\n")
    shutil.copy(path, os.path.join(OUT, "bench_cohcity_frames_%s.csv" % tag))
    print(line)
    return res


if __name__ == "__main__":
    if os.environ.get("CITYPCG_FORCE_GAME") != "1":
        sys.exit("-game crashes in 5.8 (MeshPartitionEditor DescriptorCache); use bench_pie.py, or set CITYPCG_FORCE_GAME=1 for a fixed engine")
    if "UnrealEditor.exe" in subprocess.run(["tasklist"], capture_output=True, text=True).stdout:
        sys.exit("close the editor first")
    csvdir = os.path.join(PROJ, "Saved", "Profiling", "CSV")
    before = set(glob.glob(os.path.join(csvdir, "*.csv")))
    cmds = "scalability 2,r.ScreenPercentage 87,t.MaxFPS 0,csvprofile frames=20000"
    p = subprocess.Popen([EXE, os.path.join(PROJ, "CitySample.uproject"), MAP, "-game", "-windowed", "-ResX=1920", "-ResY=1080", "-WinX=0", "-WinY=0",
                          "-nosplash", "-unattended", "-NoVSync", "-log=CoHCityPCG_Bench.log", "-csvExitOnCompletion", "-ExecCmds=" + cmds])
    t0 = time.time()
    peak_ram = 0
    new = []
    while time.time() - t0 < 1800:
        time.sleep(5)
        try:
            out = subprocess.run(["tasklist", "/fi", "pid eq %d" % p.pid, "/fo", "csv", "/nh"], capture_output=True, text=True).stdout
            kb = int(out.split('","')[4].replace(" K", "").replace(",", "").replace('"', "").strip())
            peak_ram = max(peak_ram, kb // 1024)
        except Exception:
            pass
        # stop once the capture covers hold + flight (the sequence loops; frames=20000 is only a ceiling)
        new = sorted(set(glob.glob(os.path.join(csvdir, "*.csv"))) - before)
        if new or p.poll() is not None:
            break
        if time.time() - t0 > HOLD + FLIGHT + 120:
            subprocess.run(["powershell", "-NoProfile", "-Command", "Start-Sleep 1"])  # keep going until frames run out
    if p.poll() is None:
        time.sleep(10)
        subprocess.run(["taskkill", "/F", "/PID", str(p.pid)], capture_output=True)
    new = sorted(set(glob.glob(os.path.join(csvdir, "*.csv"))) - before)
    if not new:
        sys.exit("no CSV written")
    analyze(new[-1], peak_ram)

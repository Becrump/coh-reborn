"""run the COHREBORN flythrough (coh.flythrough, -cohflythrough) on Atlas Park HD and Kings Row with the
same settings as tools/build/flythrough_city.cmd (High, 1920x1080, 30 m/s); results go to
exports/citypcg/bench_results.txt next to the CoHCityPCG numbers. Editor and other game copies closed."""
import os, subprocess, sys, time
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EXE = r"C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe"
UPROJ = r"C:\UnrealProjects\COHREBORN\COHREBORN.uproject"
OUT = r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg\bench_results.txt"
RUNS = [("/Game/AtlasPark4/AtlasPark", os.path.join(REPO, "tools", "build", "flythrough_atlas.txt"), "atlashd"),
        ("/Game/Zones/KingsRow/L_KingsRow", os.path.join(REPO, "tools", "build", "flythrough_kingsrow.txt"), "kingsrow")]
for m, path, tag in RUNS:
    if len(sys.argv) > 1 and tag not in sys.argv[1:]:
        continue
    if "UnrealEditor.exe" in subprocess.run(["tasklist"], capture_output=True, text=True).stdout:
        sys.exit("an Unreal editor or game is running")
    log = os.path.join(os.path.dirname(OUT), "flythrough_%s.log" % tag)
    t0 = time.time()
    with open(OUT, "a") as f:
        f.write("--- %s %s (COHREBORN flythrough, High, 1920x1080, 30 m/s)\n" % (time.strftime("%Y-%m-%d %H:%M"), m))
    p = subprocess.Popen([EXE, UPROJ, m, "-game", "-windowed", "-ResX=1920", "-ResY=1080", "-WinX=0", "-WinY=0", "-NOSTEAM", "-nosplash",
                          "-log", "-Hero=Bench", "-cohquality=2", "-cohflythrough=" + path, "-cohflyspeed=3000", "-cohflyout=" + OUT, "-abslog=" + log])
    try:
        p.wait(timeout=1500)
    except subprocess.TimeoutExpired:
        p.kill()
        open(OUT, "a").write("TIMEOUT %s\n" % m)
    print(tag, "%.0f s" % (time.time() - t0), flush=True)
print(open(OUT).read()[-3000:])

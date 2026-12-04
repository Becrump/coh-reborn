"""quit the CoHCityPCG editor (saving) and start it again on a map:  python restart.py /Game/CoHCity/Maps/L_CoHAtlas"""
import os, subprocess, sys, time
here = os.path.dirname(os.path.abspath(__file__))
MAP = sys.argv[1] if len(sys.argv) > 1 else "/Engine/Maps/Entry"
subprocess.run([sys.executable, os.path.join(here, "run.py"), os.path.join(here, "s00_quit.py")], capture_output=True)
for _ in range(60):
    if "UnrealEditor.exe" not in subprocess.run(["tasklist"], capture_output=True, text=True).stdout:
        break
    time.sleep(5)
subprocess.Popen([r"C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe", r"G:\Projects\CoHCityPCG\CitySample.uproject",
                  MAP, "-nosplash", "-log=CoHCityPCG_Editor.log", "-NoLiveCoding", "-unattended",
                  ("-ExecCmds=" + os.environ.get("CITYPCG_CMDS", "") if os.environ.get("CITYPCG_NOLOW") else "-ExecCmds=t.MaxFPS 20,sg.ShadowQuality 1,sg.GlobalIlluminationQuality 1,sg.ReflectionQuality 1,sg.EffectsQuality 1,sg.TextureQuality 1,r.ScreenPercentage 50,r.Shadow.Virtual.Enable 0,r.Streaming.PoolSize 1200,r.Lumen.DiffuseIndirect.Allow 0,gc.TimeBetweenPurgingPendingKillObjects 900" + os.environ.get("CITYPCG_EXTRA", ""))])
sys.exit(subprocess.run([sys.executable, os.path.join(here, "wait_ready.py")]).returncode)

"""wait until the editor answers python remote execution (max 60 min)"""
import os, subprocess, sys, time
ue = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "unreal", "scripts", "ue_exec.py")
t0 = time.time()
while time.time() - t0 < 3600:
    p = subprocess.run([sys.executable, ue, "-"], input="print('READY_' + 'OK')", text=True, capture_output=True)
    if "READY_OK" in p.stdout:
        print("ready after %d s" % (time.time() - t0)); sys.exit(0)
    time.sleep(20)
print("timeout"); sys.exit(1)

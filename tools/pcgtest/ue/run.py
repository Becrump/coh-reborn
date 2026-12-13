"""usage: python run.py <step.py> [KEY=VALUE ...]  -- runs a step inside the open editor (Python remote execution)"""
import os
import subprocess
import sys

here = os.path.dirname(os.path.abspath(__file__))
script = os.path.abspath(sys.argv[1])
env = dict(a.split("=", 1) for a in sys.argv[2:])
code = ("import os, sys, gc\nsys.path.insert(0, %r)\nsys.modules.pop('common', None)\n"
        "for _k in [k for k in os.environ if k.startswith('PCGTEST_')]: del os.environ[_k]\n" % here) + \
    "".join("os.environ[%r]=%r\n" % kv for kv in env.items()) + \
    "_g = {'__file__': %r, '__name__': '__main__'}\nexec(compile(open(%r).read(), %r, 'exec'), _g)\ndel _g\ngc.collect()\n" % (script, script, script)
ue = os.path.join(here, "..", "..", "..", "unreal", "scripts", "ue_exec.py")
p = subprocess.run([sys.executable, ue, "-", "--timeout", "7200"], input=code, text=True, capture_output=True)
sys.stdout.write(p.stdout)
sys.stderr.write(p.stderr)
# ue_exec prints FAILED but exits 0: turn that into an exit code
sys.exit(1 if (p.returncode or "FAILED" in p.stdout.splitlines()[-1:]) else 0)

"""Stage 1: import every test body, validate, save arrays. Usage:
FITTER_ASSETS=... FITTER_OUT=... python -m tools.fitter.run_import"""
import os, json, sys, time, traceback
import numpy as np
from . import bodyio

HERE = os.path.dirname(__file__)

def main():
    assets = os.environ["FITTER_ASSETS"]; out = os.environ["FITTER_OUT"]
    os.makedirs(f"{out}/bodies", exist_ok=True)
    ts = json.load(open(f"{HERE}/testset.json"))
    only = os.environ.get("FITTER_ONLY")
    res = {}
    for b in ts["bodies"]:
        if only and b["id"] not in only.split(","):
            continue
        t0 = time.time()
        try:
            body = bodyio.load_body(os.path.join(assets, b["file"]), b.get("collection"))
            bodyio.save(body, f"{out}/bodies/{b['id']}.npz")
            res[b["id"]] = dict(ok=True, verts=len(body["V"]), tris=len(body["F"]),
                                height=round(body["height"], 3), notes=body["report"])
        except bodyio.ImportFailure as e:
            res[b["id"]] = dict(ok=False, reason=str(e))
        except Exception as e:
            res[b["id"]] = dict(ok=False, reason="crash: " + repr(e), tb=traceback.format_exc()[-800:])
        res[b["id"]]["sec"] = round(time.time() - t0, 1)
        print("IMPORT", b["id"], json.dumps(res[b["id"]]), flush=True)
    prev = {}
    p = f"{out}/import_report.json"
    if os.path.exists(p):
        prev = json.load(open(p))
    prev.update(res)
    json.dump(prev, open(p, "w"), indent=1)

if __name__ == "__main__":
    main()

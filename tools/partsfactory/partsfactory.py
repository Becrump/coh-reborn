"""Parts factory: cut a rigged character into hero-creator pieces, fit them to the base
body, stress-test them and build a review page. Plain Python; runs Blender headless.

  python partsfactory.py run <character.fbx|glb|gltf> --config slots.json [options]
  python partsfactory.py approve --work <work dir> --decisions <decisions.json>

Environment: PF_BLENDER (blender.exe), PF_BASE (base body FBX).
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_BLENDER = r"C:\Program Files\Blender Foundation\Blender 5.2\blender.exe"
DEFAULT_BASE = (r"G:\Projects\VaultCache\FabLibrary\Male_Base_Mesh_-_Rigged_metahuman_UE5-a59cefb2\fbx"
                r"\male-base-mesh-rigged-me_extracted\source\Rigged_M_med_nrw_combined.fbx")
STAGES = ["ingest", "cut", "refit", "check", "export"]


def blender(script, args, log):
    exe = os.environ.get("PF_BLENDER", DEFAULT_BLENDER)
    cmd = [exe, "-b", "--factory-startup", "--python", os.path.join(HERE, script), "--"] + args
    t = time.time()
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    with open(log, "a", encoding="utf-8") as f:
        f.write("\n==== %s %s\n" % (script, " ".join(args)))
        f.write(r.stdout)
        f.write(r.stderr)
    lines = [ln for ln in r.stdout.splitlines() if ln.startswith("[pf]")]
    failed = r.returncode != 0 or "Traceback" in r.stdout or "Traceback" in r.stderr
    print("  %-10s %5.1fs %s" % (script, time.time() - t, "FAILED" if failed else "ok"))
    if failed:
        tail = (r.stdout + r.stderr).splitlines()[-25:]
        print("\n".join(tail))
        raise SystemExit("stage %s failed, see %s" % (script, log))
    return lines


def build_sheets(work):
    sys.path.insert(0, HERE)
    import sheet
    chk = os.path.join(work, "check")
    out = []
    for fn in sorted(os.listdir(chk)):
        if fn.startswith("layout_") and fn.endswith(".json"):
            lay = json.load(open(os.path.join(chk, fn), encoding="utf-8"))
            png = os.path.join(chk, fn.replace("layout_", "sheet_").replace(".json", ".png"))
            sheet.build(lay, png, cols=8)
            out.append(png)
    return out


def esc(s):
    return str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def review_page(work, name, review_root):
    man = json.load(open(os.path.join(work, "export", "manifest.json"), encoding="utf-8"))
    rd = os.path.join(review_root, name)
    os.makedirs(os.path.join(rd, "sheets"), exist_ok=True)
    chk = os.path.join(work, "check")
    for fn in os.listdir(chk):
        if fn.startswith("sheet_") and fn.endswith(".png"):
            shutil.copy2(os.path.join(chk, fn), os.path.join(rd, "sheets", fn))
    cards = []
    for p in man["pieces"]:
        slot = p["slot"]
        flags = p.get("check_flags", [])
        worst = p.get("check_worst", {})
        sock = (" &middot; socket <b>%s</b>" % esc(p["socket"])) if p.get("socket") else ""
        cards.append("""
<section class="card %s" id="%s">
  <h2>%s <small>%s%s &middot; %d tris</small></h2>
  <p class="flags">%s</p>
  <p class="metrics">%s</p>
  <p class="tint">tint: %s</p>
  <a href="sheets/sheet_part_%s.png"><img src="sheets/sheet_part_%s.png" loading="lazy"></a>
  <div class="choice">
    <label><input type="radio" name="%s" value="approve"> approve</label>
    <label><input type="radio" name="%s" value="reject"> reject</label>
    <input class="note" data-slot="%s" placeholder="note (why)">
  </div>
</section>""" % ("flagged" if flags else "", esc(slot), esc(slot), esc(p["kind"]), sock, p["tris"],
                 ("flags: " + ", ".join(esc(f) for f in flags)) if flags else "no automatic flags (still look closely)",
                 esc(", ".join("%s %s" % kv for kv in worst.items())),
                 esc(", ".join("%s=%s" % (t["channel"], t["material"]) for t in p.get("tint_channels", []))),
                 esc(slot), esc(slot), esc(slot), esc(slot), esc(slot)))
    html = """<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Parts review: %(name)s</title>
<style>
body{font-family:system-ui,Segoe UI,Arial,sans-serif;background:#16171b;color:#e6e6e6;margin:0;padding:24px;max-width:1500px}
h1{margin:0 0 6px} .lead{color:#aab} img{max-width:100%%;border:1px solid #333;margin-top:8px}
.card{background:#202228;border-radius:10px;padding:14px 18px;margin:18px 0;border-left:6px solid #3a6}
.card.flagged{border-left-color:#d55} .flags{color:#f99;margin:4px 0} .card:not(.flagged) .flags{color:#9c9}
.metrics,.tint{color:#9ab;font-size:13px;margin:2px 0} small{color:#99a;font-weight:normal}
.choice{margin-top:8px;font-size:16px} .choice label{margin-right:18px} .note{width:50%%;padding:4px;background:#111;color:#ddd;border:1px solid #444}
textarea{width:100%%;height:160px;background:#111;color:#cfc;font-family:monospace}
button{font-size:16px;padding:8px 16px;margin:8px 0}
</style></head><body>
<h1>Parts review: %(name)s</h1>
<p class="lead">Source: %(src)s<br>Base body: %(base)s<br>Nothing is approved until you choose. Red = automatic check flags (clip, stretch, sink, float); green = none found, which is not the same as good. Look at every sheet.</p>
<h2>Assembled on the base body</h2>
<a href="sheets/sheet_assembled.png"><img src="sheets/sheet_assembled.png"></a>
<h2>Close-ups: head, hands, joints, seams</h2>
<a href="sheets/sheet_closeups.png"><img src="sheets/sheet_closeups.png"></a>
<h2>Pieces</h2>
%(dropped)s
%(cards)s
<h2>Decisions</h2>
<p>Press the button, save the text as <code>decisions.json</code> next to this page, then run
<code>python tools/partsfactory/partsfactory.py approve --work %(work)s --decisions decisions.json</code>.</p>
<button onclick="dump()">Make decisions.json</button>
<textarea id="out"></textarea>
<script>
function dump(){
  const slots=[...document.querySelectorAll('section.card')].map(s=>s.id);
  const d={character:%(jname)s,decisions:{}};
  for(const s of slots){
    const r=document.querySelector('input[name="'+s+'"]:checked');
    const n=document.querySelector('input.note[data-slot="'+s+'"]').value;
    d.decisions[s]={status:r?r.value:'pending',note:n};
  }
  document.getElementById('out').value=JSON.stringify(d,null,2);
}
</script>
</body></html>""" % {"name": esc(name), "src": esc(man["source"]), "base": esc(man["base_body"]), "cards": "\n".join(cards),
                     "work": esc(work), "jname": json.dumps(name),
                     "dropped": ("<p class=\"lead\">Not offered: " + "; ".join(
                         "<b>%s</b> (%s)" % (esc(d["slot"]), esc(d["reason"])) for d in man.get("dropped", [])) + "</p>")
                     if man.get("dropped") else ""}
    path = os.path.join(rd, "index.html")
    with open(path, "w", encoding="utf-8") as f:
        f.write(html)
    return path


def cmd_run(a):
    name = a.name or os.path.splitext(os.path.basename(a.src))[0].lower()
    work = os.path.abspath(a.work or os.path.join(os.getcwd(), "partsfactory-work", name))
    os.makedirs(work, exist_ok=True)
    log = os.path.join(work, "run.log")
    config = os.path.abspath(a.config)
    base = a.base or os.environ.get("PF_BASE", DEFAULT_BASE)
    stages = a.stages or STAGES
    print("parts factory: %s -> %s" % (a.src, work))
    if "ingest" in stages:
        args = ["--src", os.path.abspath(a.src), "--base", base, "--work", work]
        if a.material_names:
            args += ["--material-names", os.path.abspath(a.material_names)]
        if a.src_height:
            args += ["--src-height", str(a.src_height)]
        if a.grip_anim:
            args += ["--grip-anim", os.path.abspath(a.grip_anim)]
        for ln in blender("ingest.py", args, log):
            print("   ", ln)
    if "cut" in stages:
        for ln in blender("cut.py", ["--work", work, "--config", config], log):
            print("   ", ln)
    if "refit" in stages:
        blender("refit.py", ["--work", work, "--config", config], log)
    if "check" in stages:
        shutil.rmtree(os.path.join(work, "check"), ignore_errors=True)
        args = ["--work", work, "--name", name]
        if a.poses:
            args += ["--poses", os.path.abspath(a.poses)]
        for ln in blender("check.py", args, log):
            print("   ", ln)
        build_sheets(work)
    if "export" in stages:
        blender("export.py", ["--work", work, "--name", name], log)
    page = review_page(work, name, os.path.abspath(a.review or os.path.join(os.path.dirname(work), "review")))
    print("review page:", page)


def cmd_approve(a):
    man_path = os.path.join(a.work, "export", "manifest.json")
    man = json.load(open(man_path, encoding="utf-8"))
    dec = json.load(open(a.decisions, encoding="utf-8"))["decisions"]
    appr = os.path.join(a.work, "export", "approved")
    os.makedirs(appr, exist_ok=True)
    out = dict(man, pieces=[])
    for p in man["pieces"]:
        d = dec.get(p["slot"], {"status": "pending"})
        p = dict(p, status=d.get("status", "pending"), review_note=d.get("note", ""))
        if p["status"] == "approve":
            dst = os.path.join(appr, os.path.basename(p["file"]))
            shutil.copy2(os.path.join(a.work, "export", p["file"]), dst)
            p["file"] = "approved/" + os.path.basename(p["file"])
            out["pieces"].append(p)
        print("%-14s %s" % (p["slot"], p["status"]))
    with open(os.path.join(appr, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump(out, f, indent=2)
    print("approved pieces:", len(out["pieces"]), "->", appr)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("src")
    r.add_argument("--config", default=os.path.join(HERE, "slots.json"))
    r.add_argument("--base", default=None)
    r.add_argument("--name", default=None)
    r.add_argument("--work", default=None)
    r.add_argument("--review", default=None, help="folder for review/<name>/index.html")
    r.add_argument("--material-names", default=None)
    r.add_argument("--src-height", type=float, default=None)
    r.add_argument("--poses", default=None)
    r.add_argument("--grip-anim", default=None, help="animation (glb/fbx) whose first frame holds weapons/shields")
    r.add_argument("--stages", nargs="*", choices=STAGES)
    p = sub.add_parser("approve")
    p.add_argument("--work", required=True)
    p.add_argument("--decisions", required=True)
    a = ap.parse_args()
    {"run": cmd_run, "approve": cmd_approve}[a.cmd](a)


if __name__ == "__main__":
    main()

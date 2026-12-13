"""Summarise a run into report.md (tables per body x item, cage fit vs Shrinkwrap)."""
import os, json, glob

OUT = os.environ.get("FITTER_OUT", "out")
POSES = ["bind", "arms_up", "arms_down", "deep_squat", "twist"]


def worst(m):
    pen = max(m[p]["max_pen_mm"] for p in POSES if p in m)
    ins = max(m[p]["inside_frac"] for p in POSES if p in m)
    fl = max(m[p].get("flipped", 0) for p in POSES if p in m)
    st = max((m[p].get("stretch_max", 1) for p in POSES if p in m), default=1)
    return pen, ins, fl, st


def main():
    lines = ["# Fitting prototype results", ""]
    imp = json.load(open(f"{OUT}/import_report.json"))
    lines += ["## Import", "", "| body | result |", "|---|---|"]
    for k, v in imp.items():
        lines.append(f"| {k} | {'ok' if v['ok'] else 'FAILED: ' + v['reason']} |")
    lines += ["", "## Cage validation", "", "| body | body cage | head cage |", "|---|---|---|"]
    fits = {os.path.basename(p)[4:-5]: json.load(open(p)) for p in sorted(glob.glob(f"{OUT}/fit_*.json"))}
    for b, r in fits.items():
        def cv(x):
            return "ok" if x["ok"] else "; ".join(x["fails"])
        lines.append(f"| {b} | {cv(r['cage'])} | {cv(r['head_cage'])} |")
    items = list(next(iter(fits.values()))["items"].keys()) if fits else []
    lines += ["", "## Cage fit: worst over bind + 4 poses",
              "", "Cell = max penetration mm / % verts inside / flipped tris / max edge stretch. PASS needs <= 4 mm, <= 0.2 %, 0 flips.", ""]
    lines.append("| item | " + " | ".join(fits) + " |")
    lines.append("|---|" + "---|" * len(fits))
    for it in items:
        row = []
        for b in fits:
            m = fits[b]["items"].get(it, {})
            if "error" in m or "bind" not in m:
                row.append("error")
                continue
            pen, ins, fl, st = worst(m)
            row.append(f"{'PASS ' if m['pass'] else ''}{pen:.0f}/{ins*100:.1f}%/{fl}/{st:.1f}")
        lines.append(f"| {it} | " + " | ".join(row) + " |")
    sw = {os.path.basename(p)[11:-5]: json.load(open(p)) for p in sorted(glob.glob(f"{OUT}/shrinkwrap_*.json"))}
    if sw:
        lines += ["", "## Shrinkwrap baseline (best of 3 modes per pair)", "",
                  "| item | " + " | ".join(sw) + " |", "|---|" + "---|" * len(sw)]
        for it in items:
            row = []
            for b in sw:
                best = None
                for mode in ("nearest", "project", "target_normal"):
                    m = sw[b].get(f"{it}|{mode}")
                    if not m or "error" in m:
                        continue
                    w = worst(m)
                    if best is None or (w[0], w[1]) < (best[1][0], best[1][1]):
                        best = (mode, w, m["pass"])
                row.append("error" if best is None else
                           f"{'PASS ' if best[2] else ''}{best[1][0]:.0f}/{best[1][1]*100:.1f}%/{best[1][2]} ({best[0]})")
            lines.append(f"| {it} | " + " | ".join(row) + " |")
    if os.path.exists(f"{OUT}/headswap.json"):
        hs = json.load(open(f"{OUT}/headswap.json"))
        lines += ["", "## Head swap neck seam", "",
                  "| head -> body | gap mean/max mm | step mean/max mm | normal mean/max deg | weight jump mean/max | twist gap max mm |",
                  "|---|---|---|---|---|---|"]
        for k, m in hs.items():
            if "error" in m or "error" in m.get("bind", {}):
                lines.append(f"| {k} | error: {m.get('error', m.get('bind', {}).get('error'))} | | | | |")
                continue
            b, t = m["bind"], m["twist"]
            lines.append(f"| {k} | {b['gap_mean_mm']}/{b['gap_max_mm']} | {b['step_mean_mm']}/{b['step_max_mm']} | "
                         f"{b['normal_mean_deg']}/{b['normal_max_deg']} | {b['weight_jump_mean']}/{b['weight_jump_max']} | {t['gap_max_mm']} |")
    open(f"{OUT}/report.md", "w").write("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()

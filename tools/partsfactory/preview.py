"""Render a colour-coded overview of the parts in a stage .blend (front, back, sides).

blender -b --factory-startup --python preview.py -- --blend <stage.blend> --out <dir> [--with-base]
Writes tiles + <out>/layout.json for sheet.py.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy  # noqa: E402
import pf_common as pf  # noqa: E402
import pf_render as pr  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--blend", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--with-base", action="store_true")
    ap.add_argument("--title", default="parts")
    a = ap.parse_args(pf.script_args())
    pf.open_blend(a.blend)
    cam = pr.setup(420)
    parts = sorted([o for o in bpy.data.collections["PARTS"].objects if o.type == "MESH"], key=lambda o: o.name)
    for o in bpy.data.objects:
        if o.type == "MESH" and o not in parts:
            o.hide_render = True
    body = bpy.data.objects.get("BASE_body")
    if body and a.with_base:
        body.hide_render = False
        body.color = (0.55, 0.55, 0.55, 1)
    legend = []
    for i, o in enumerate(parts):
        o.hide_render = False
        o.color = pr.slot_color(o.name, i)
        legend.append([o.name.replace("PART_", ""), [round(c, 3) for c in o.color[:3]]])
    lo, hi = pr.eval_bbox(parts)
    tiles = []
    for v in ("front", "back", "left", "right"):
        p = os.path.join(a.out, "overview_%s.png" % v)
        pr.frame(cam, lo, hi, v, 1.05)
        pr.render(p)
        tiles.append({"img": p, "label": v})
    # per part solo, front and back, others ghosted out
    rows = [{"label": "all parts", "tiles": tiles}]
    for o in parts:
        for q in parts:
            q.hide_render = q is not o
        plo, phi = pr.eval_bbox([o])
        ts = []
        for v in ("q_front_l", "q_back_r"):
            p = os.path.join(a.out, "solo_%s_%s.png" % (o.name, v))
            pr.frame(cam, plo, phi, v, 1.1)
            pr.render(p)
            ts.append({"img": p, "label": v})
        rows.append({"label": o.name.replace("PART_", ""), "tiles": ts})
    pf.save_json(os.path.join(a.out, "layout.json"), {"title": a.title, "legend": legend, "rows": rows})


main()

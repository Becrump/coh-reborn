"""Build PNG contact sheets from a layout.json written by the Blender stages (plain Python + Pillow).

python sheet.py <layout.json> <out.png> [--cols N]
layout: {"title":..., "legend":[[name,[r,g,b]],...], "rows":[{"label":..., "tiles":[{"img":..., "label":..., "flag":bool}], "note":...}]}
Rows with more tiles than --cols wrap. Tiles with flag=true get a red frame.
"""
import json
import sys

from PIL import Image, ImageDraw, ImageFont


def font(sz):
    for f in ("arial.ttf", "DejaVuSans.ttf", "segoeui.ttf"):
        try:
            return ImageFont.truetype(f, sz)
        except OSError:
            pass
    return ImageFont.load_default()


def build(layout, out, cols=8, tile=None):
    rows = layout["rows"]
    first = next((t["img"] for r in rows for t in r["tiles"]), None)
    tw, th = Image.open(first).size if first else (320, 320)
    if tile:
        tw, th = tile, tile
    label_w = 190
    f_big, f_small = font(26), font(14)
    lines = []
    for r in rows:
        ts = r["tiles"]
        for i in range(0, max(1, len(ts)), cols):
            lines.append((r if i == 0 else None, ts[i:i + cols], r))
    legend = layout.get("legend") or []
    leg_h = 28 * ((len(legend) + 5) // 6) + 8 if legend else 0
    head_h = 46 + leg_h
    W = label_w + cols * tw
    H = head_h + len(lines) * (th + 22)
    img = Image.new("RGB", (W, H), (24, 25, 30))
    d = ImageDraw.Draw(img)
    d.text((10, 8), layout.get("title", ""), fill=(240, 240, 240), font=f_big)
    for i, (name, col) in enumerate(legend):
        x = 10 + (i % 6) * ((W - 20) // 6)
        y = 46 + (i // 6) * 28
        d.rectangle([x, y + 4, x + 18, y + 22], fill=tuple(int(c * 255) for c in col))
        d.text((x + 24, y + 4), name, fill=(230, 230, 230), font=f_small)
    y = head_h
    for first_row, ts, r in lines:
        if first_row is not None:
            d.text((8, y + 8), r["label"], fill=(255, 255, 255), font=font(17))
            if r.get("note"):
                yy = y + 34
                for ln in str(r["note"]).split("\n"):
                    d.text((8, yy), ln, fill=(255, 190, 120) if r.get("flag") else (190, 200, 210), font=f_small)
                    yy += 17
        for j, t in enumerate(ts):
            x = label_w + j * tw
            try:
                im = Image.open(t["img"]).convert("RGB").resize((tw, th))
                img.paste(im, (x, y))
            except Exception:
                d.rectangle([x, y, x + tw - 1, y + th - 1], outline=(255, 0, 0))
            if t.get("flag"):
                d.rectangle([x, y, x + tw - 1, y + th - 1], outline=(255, 40, 40), width=4)
            d.text((x + 4, y + th + 2), t.get("label", ""), fill=(255, 120, 120) if t.get("flag") else (200, 200, 200), font=f_small)
        y += th + 22
    img.save(out)
    return out


if __name__ == "__main__":
    lay = json.load(open(sys.argv[1], encoding="utf-8"))
    cols = 8
    if "--cols" in sys.argv:
        cols = int(sys.argv[sys.argv.index("--cols") + 1])
    print(build(lay, sys.argv[2], cols))

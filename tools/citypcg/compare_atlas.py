"""side-by-side: the original game's Atlas Park map (RV_Atlas_Map01, from the client data) next to the
new city's orthographic top-down (s09_topdown.py), same frame (+X left, +Y up = map north up), same
scale, same features ringed at the same coordinates.  python compare_atlas.py [topdown.png] [out.png]"""
import json, os, sys
from PIL import Image, ImageDraw, ImageFont
OUT = r"C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg"
TD = sys.argv[1] if len(sys.argv) > 1 else os.path.join(OUT, "tmp", "topdown.png")
DST = sys.argv[2] if len(sys.argv) > 2 else os.path.join(OUT, "page", "img", "atlas_compare.png")
RV = r"C:\Users\rtcru\CoHReborn\out\atlas_park\textures\RV_Atlas_Map01.png"
CORE = (-545.0, -317.0, 863.0, 746.0)          # the in-game map's frame (cyan box) in UE metres
FR = (30, 93, 482, 432)                         # that frame in RV_Atlas_Map01 pixels
TDC = (310.0, 290.0, 2400.0)                    # s09 default: centre x, y, width (m)
S = 0.62                                        # px per metre in the output panels
G = json.load(open(os.path.join(OUT, "guides.json")))
FEAT = [("Atlas Plaza", 40, 145), ("City Hall", 39, 211), ("Atlas statue", 40, 95), ("Lake park", 360, 237),
        ("Paragon Ave", 40, -200), ("Atlas Ave", 600, -40)]

def font(sz):
    for f in ("arialbd.ttf", "arial.ttf", "segoeui.ttf"):
        try: return ImageFont.truetype(f, sz)
        except OSError: pass
    return ImageFont.load_default()

W = int((CORE[2] - CORE[0]) * S); H = int((CORE[3] - CORE[1]) * S)
def to_px(x, y, frame=CORE, s=S):           # map frame: +X left, +Y up
    return ((frame[2] - x) * s, (frame[3] - y) * s)

rv = Image.open(RV).convert("RGB").crop(FR).resize((W, H), Image.LANCZOS)
td = Image.open(TD).convert("RGB").rotate(90, expand=True)   # CCW: captured top (+X) -> left, right (+Y) -> top
n = td.size[0]; mpp = TDC[2] / n
x0, y0 = TDC[0] + TDC[2] / 2, TDC[1] + TDC[2] / 2            # +X at left edge, +Y at top edge
crop = td.crop((int((x0 - CORE[2]) / mpp), int((y0 - CORE[3]) / mpp), int((x0 - CORE[0]) / mpp), int((y0 - CORE[1]) / mpp))).resize((W, H), Image.LANCZOS)
full_s = 0.30
full = td.resize((int(n * mpp * full_s), int(n * mpp * full_s)), Image.LANCZOS)

PAD, TOP = 24, 70
img = Image.new("RGB", (PAD * 3 + W * 2, TOP + H + PAD + full.size[1] + 60), (16, 20, 24))
d = ImageDraw.Draw(img)
d.text((PAD, 18), "Original Atlas Park (in-game map)", fill=(235, 235, 235), font=font(26))
d.text((PAD * 2 + W, 18), "New city, same area, same scale (north up)", fill=(235, 235, 235), font=font(26))
for i, pan in enumerate((rv, crop)):
    ox = PAD + i * (W + PAD)
    img.paste(pan, (ox, TOP))
    for name, x, y in FEAT:
        px, py = to_px(x, y)
        r = 16
        d.ellipse((ox + px - r, TOP + py - r, ox + px + r, TOP + py + r), outline=(255, 214, 64), width=3)
        d.text((ox + px + r + 4, TOP + py - 12), name, fill=(255, 214, 64), font=font(19), stroke_width=3, stroke_fill=(0, 0, 0))
# whole new city below, with the original frame dashed
fy = TOP + H + PAD + 40
d.text((PAD, fy - 34), "Whole new city (2.3 x 1.7 km); dashed box = the original Atlas Park area above; bay to the north and east", fill=(235, 235, 235), font=font(22))
img.paste(full, (PAD, fy))
fx0, fy0 = TDC[0] + TDC[2] / 2, TDC[1] + TDC[2] / 2
bx0, by0 = (fx0 - CORE[2]) * full_s, (fy0 - CORE[3]) * full_s
bx1, by1 = (fx0 - CORE[0]) * full_s, (fy0 - CORE[1]) * full_s
for t in range(0, int(bx1 - bx0), 14):
    d.line((PAD + bx0 + t, fy + by0, PAD + bx0 + min(t + 7, bx1 - bx0), fy + by0), fill=(255, 214, 64), width=3)
    d.line((PAD + bx0 + t, fy + by1, PAD + bx0 + min(t + 7, bx1 - bx0), fy + by1), fill=(255, 214, 64), width=3)
for t in range(0, int(by1 - by0), 14):
    d.line((PAD + bx0, fy + by0 + t, PAD + bx0, fy + by0 + min(t + 7, by1 - by0)), fill=(255, 214, 64), width=3)
    d.line((PAD + bx1, fy + by0 + t, PAD + bx1, fy + by0 + min(t + 7, by1 - by0)), fill=(255, 214, 64), width=3)
img.save(DST)
print(DST, img.size)

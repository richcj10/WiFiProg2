"""wifiprog + chip-2 logo as hole-free filled polygons, for Fusion PCB silkscreen.
Outputs SVG (mm), a 1-bit BMP for the import-bmp ULP, and a PNG preview."""
import math, sys
from PIL import Image, ImageDraw

OUT = sys.argv[1]
WIDTH_MM = float(sys.argv[2]) if len(sys.argv) > 2 else 30.0
STEPS = 48  # points per 180 deg of arc

polys = []  # each: list of (x, y) in design units, y up, baseline 0

def rect(x0, y0, x1, y1):
    polys.append([(x0, y0), (x1, y0), (x1, y1), (x0, y1)])

def arc_pts(cx, cy, r, a0, a1):
    n = max(4, int(abs(a1 - a0) / 180 * STEPS))
    return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
             cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]

def band(cx, cy, r, t, a0, a1):
    """Arc band (no hole) between r-t/2 and r+t/2 from a0 to a1 degrees."""
    polys.append(arc_pts(cx, cy, r + t / 2, a0, a1) + arc_pts(cx, cy, r - t / 2, a1, a0))

def ring(cx, cy, r, t):
    band(cx, cy, r, t, -1, 181)   # two halves: no polygon ever has a hole
    band(cx, cy, r, t, 179, 361)

def dot(cx, cy, r):
    polys.append(arc_pts(cx, cy, r, 0, 360)[:-1])

def capsule(x0, y0, x1, y1, t):
    a = math.degrees(math.atan2(y1 - y0, x1 - x0))
    polys.append(arc_pts(x1, y1, t / 2, a - 90, a + 90) + arc_pts(x0, y0, t / 2, a + 90, a + 270))

H, A, D = 10.0, 13.5, -4.7   # x-height, ascender, descender

def w(x, t):
    p = [(0, H), (2.4, 0), (4.85, 7.2), (7.3, 0), (9.7, H)]
    p = [(x + t / 2 + px * (9.7 - t) / 9.7, min(max(py, t / 2), H - t / 2)) for px, py in p]
    for a, b in zip(p, p[1:]):
        capsule(*a, *b, t)
    return x + 9.7

def i_(x, t):
    rect(x, 0, x + t, H)
    dot(x + t / 2, H + 2.6, t * 0.68)
    return x + t

def f(x, t):
    r = 2.4
    rect(x + 1.4, 0, x + 1.4 + t, A - r)
    band(x + 1.4 + t / 2 + r, A - r, r, t, 180, 25)
    rect(x, H - t, x + 1.4 + t + 3.0, H)
    return x + 1.4 + t + 3.6

def o(x, t):
    ring(x + 5, 5, 5 - t / 2, t)
    return x + 10

def p_(x, t):
    rect(x, D, x + t, H)
    ring(x + 5, 5, 5 - t / 2, t)
    return x + 10

def r_(x, t):
    rad = 3.9
    rect(x, 0, x + t, H)
    band(x + t / 2 + rad, H - t / 2 - rad, rad, t, 180, 50)
    return x + t / 2 + rad + rad * math.cos(math.radians(50)) + t / 2

def g(x, t):
    ring(x + 5, 5, 5 - t / 2, t)
    rect(x + 10 - t, -1.0, x + 10, H)
    rh = 2.9
    band(x + 10 - t / 2 - rh, -1.0, rh, t, 0, -165)
    return x + 10

def chip(x, t):
    w_, top, bot, rc = 13.0, 13.8, -3.6, 2.2
    l, rgt = x + 2.6, x + 2.6 + w_
    # outline: straight bars + rounded corners, notch at top middle
    nr = 1.5
    cx = (l + rgt) / 2
    rect(l, bot + rc, l + t, top - rc)                    # left
    rect(rgt - t, bot + rc, rgt, top - rc)                # right
    rect(l + rc, bot, rgt - rc, bot + t)                  # bottom
    rect(l + rc, top - t, cx - nr - t / 2, top)           # top left of notch
    rect(cx + nr + t / 2, top - t, rgt - rc, top)         # top right of notch
    band(cx, top - t / 2, nr + t / 2, t, 180, 360)  # notch dip
    for (ccx, ccy, a0) in [(l + rc, bot + rc, 180), (rgt - rc, bot + rc, 270),
                           (rgt - rc, top - rc, 0), (l + rc, top - rc, 90)]:
        band(ccx, ccy, rc - t / 2, t, a0 - 1, a0 + 91)
    # pins
    for py in (top - 4.4, (top + bot) / 2, bot + 4.4):
        rect(x, py - 0.75, l + 0.2, py + 0.75)
        rect(rgt - 0.2, py - 0.75, rgt + 2.6, py + 0.75)
    # solid "2"
    t2 = 2.0
    r2 = 2.5
    c2x, c2y = cx, 5.6
    band(c2x, c2y, r2, t2, 165, -35)
    ex = c2x + r2 * math.cos(math.radians(-35)); ey = c2y + r2 * math.sin(math.radians(-35))
    bx, by = c2x - 3.1, -0.6 + t2 / 2
    capsule(ex, ey, bx, by, t2)
    rect(bx - t2 / 2, -0.6, c2x + 3.3, -0.6 + t2)
    return rgt + 2.6

T1, T2, GAP = 1.5, 2.4, 1.7
x = 0.0
x = w(x, T1) + GAP
x = i_(x, T1) + GAP
x = f(x, T1) + GAP + 0.8
x = i_(x, T1) + GAP
x = p_(x, T2) + GAP
x = r_(x, T2) + GAP - 0.2
x = o(x, T2) + GAP
x = g(x, T2) + 2.4
x = chip(x, 1.6)

xs = [p[0] for q in polys for p in q]; ys = [p[1] for q in polys for p in q]
minx, maxx, miny, maxy = min(xs), max(xs), min(ys), max(ys)
s = WIDTH_MM / (maxx - minx)          # mm per unit
Wmm, Hmm = WIDTH_MM, (maxy - miny) * s

def mm(pt):  # to SVG mm coords, y down
    return ((pt[0] - minx) * s, (maxy - pt[1]) * s)

with open(f"{OUT}.svg", "w", encoding="ascii") as fh:
    fh.write(f'<svg xmlns="http://www.w3.org/2000/svg" width="{Wmm:.3f}mm" height="{Hmm:.3f}mm" '
             f'viewBox="0 0 {Wmm:.5f} {Hmm:.5f}">\n')
    for q in polys:
        d = "M" + " L".join(f"{a:.5f} {b:.5f}" for a, b in map(mm, q)) + " Z"
        fh.write(f'<path fill="#000000" d="{d}"/>\n')
    fh.write("</svg>\n")

def raster(dpi, fname, mode):
    px = dpi / 25.4
    img = Image.new("1", (math.ceil(Wmm * px) + 4, math.ceil(Hmm * px) + 4), 1)
    dr = ImageDraw.Draw(img)
    for q in polys:
        dr.polygon([(a * px + 2, b * px + 2) for a, b in map(mm, q)], fill=0)
    if mode == "png":
        img = img.convert("L").resize((img.width // 2, img.height // 2), Image.LANCZOS)
    img.save(fname)
    return img.size

print(f"size {Wmm:.2f} x {Hmm:.2f} mm, {len(polys)} shapes, mm/unit {s:.4f}")
print(f"thinnest stroke {T1 * s:.3f} mm (wifi), chip outline {1.6 * s:.3f} mm, letter gap {GAP * s:.3f} mm")
print("bmp", raster(1000, f"{OUT}-1000dpi.bmp", "bmp"))
print("png", raster(800, f"{OUT}-preview.png", "png"))

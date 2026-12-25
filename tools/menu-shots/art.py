# Makes the README pictures: assets/logo.svg, assets/readme/banner.jpg (wallpaper), menu.jpg (first look)
# and menu-*.jpg (every page), from the pages drawn by menu_shots.exe.
# usage: python -I tools/menu-shots/art.py <folder with the .tga pages>   (needs Pillow, numpy, fonttools)
import math, os, random, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "assets", "readme")
PINK, PURPLE = (255, 61, 129), (139, 92, 255)


def lerp(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(3))


def ramp(stops, n):
    """n x 3 colours through (position, colour) stops."""
    pos = [p for p, _ in stops]
    t = np.linspace(0, 1, n)
    return np.stack([np.interp(t, pos, [c[k] for _, c in stops]) for k in range(3)], 1)


# ---- logo ------------------------------------------------------------------------------------
def logo():
    from fontTools.ttLib import TTFont
    from fontTools.pens.svgPathPen import SVGPathPen
    from fontTools.pens.transformPen import TransformPen

    def text(font, s, size, x, base, spacing=0):
        f = TTFont(os.path.join(os.environ.get("WINDIR", "C:\\Windows"), "Fonts", font))
        gs, cmap, k = f.getGlyphSet(), f.getBestCmap(), size / f["head"].unitsPerEm
        pen = SVGPathPen(gs, ntos=lambda v: ("%.1f" % v).rstrip("0").rstrip("."))
        for ch in s:
            g = gs[cmap[ord(ch)]]
            g.draw(TransformPen(pen, (k, 0, 0, -k, x, base)))
            x += g.width * k + spacing
        return pen.getCommands(), x - spacing

    r, cx, cy = 46, 50, 54
    cp, x = text("segoeuil.ttf", "cp", 64, 116, 76)
    vice, x = text("seguibl.ttf", "VICE", 64, x + 4, 76, 6)
    w, h = math.ceil(x + 4), 108
    bands = "".join(f'<rect x="0" y="{y}" width="100" height="{t}" fill="#000"/>' for y, t in ((58, 3), (68, 5), (79, 7), (92, 9)))
    svg = f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" role="img" aria-label="cpVICE">
  <defs>
    <linearGradient id="sun" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#FF3D81"/><stop offset="1" stop-color="#8B5CFF"/></linearGradient>
    <linearGradient id="word" gradientUnits="userSpaceOnUse" x1="116" y1="0" x2="{w}" y2="0"><stop offset="0" stop-color="#FF3D81"/><stop offset="1" stop-color="#8B5CFF"/></linearGradient>
    <mask id="cut"><rect width="100" height="{h}" fill="#fff"/>{bands}</mask>
  </defs>
  <circle cx="{cx}" cy="{cy}" r="{r}" fill="url(#sun)" mask="url(#cut)"/>
  <path fill="url(#word)" d="{cp}"/>
  <path fill="url(#word)" d="{vice}"/>
</svg>
'''
    with open(os.path.join(ROOT, "assets", "logo.svg"), "w", encoding="utf-8", newline="\n") as f:
        f.write(svg)


# ---- wallpaper -------------------------------------------------------------------------------
SKY = [(0, (9, 8, 20)), (.30, (30, 14, 62)), (.55, (92, 28, 112)), (.78, (214, 50, 124)), (.93, (255, 112, 122)), (1, (255, 176, 128))]


def skyline(d, rng, x0, x1, hor, hmax, tint, lights):
    x = x0
    while x < x1:
        w = rng.randint(34, 92)
        mid = 1 - abs((x - x0) / (x1 - x0) - .45) * 1.3
        h = int(hmax * (0.25 + 0.75 * rng.random() * max(.2, mid)))
        d.rectangle([x, hor - h, x + w, hor], fill=tint)
        k = rng.random()
        if k < .25:
            d.rectangle([x + w * .25, hor - h - 16, x + w * .75, hor - h], fill=tint)
        elif k < .4:
            d.line([x + w / 2, hor - h - 46, x + w / 2, hor - h], fill=tint, width=3)
        elif k < .52:
            d.pieslice([x, hor - h - w / 2, x + w, hor - h + w / 2], 180, 360, fill=tint)
        for wy in range(int(hor - h + 10), int(hor - 8), 13):
            for wx in range(int(x + 7), int(x + w - 7), 11):
                if rng.random() < .2:
                    lights.append((wx, wy, rng.choice([(255, 196, 150), (255, 120, 170), (190, 150, 255), (255, 226, 190)])))
        x += w + rng.choice([0, 0, 3, 8])


def palm(d, rng, x, base, height, lean, size, col):
    pts = []
    for i in range(41):
        t = i / 40
        pts.append((x + lean * t * t, base - height * t))
    for i, (px, py) in enumerate(pts):
        r = size * (.052 - .028 * i / 40) * (1 + .10 * (i % 2))
        d.ellipse([px - r, py - r, px + r, py + r], fill=col)
    for a, b in zip(pts, pts[1:]):
        d.line([a, b], fill=col, width=max(2, int(size * .06)))
    tx, ty = pts[-1]
    for k in range(5):
        a = rng.uniform(.2, 2.9)
        d.ellipse([tx + math.cos(a) * size * .06 - 9, ty + math.sin(a) * size * .06 - 9, tx + math.cos(a) * size * .06 + 9, ty + math.sin(a) * size * .06 + 9], fill=col)
    n = 13
    for k in range(n):
        ang = math.pi * (1.13 - 1.26 * k / (n - 1)) + rng.uniform(-.06, .06)
        L = size * rng.uniform(.86, 1.08)
        droop = L * (.40 + .46 * abs(math.cos(ang)))
        prev = (tx, ty)
        for i in range(1, 47):
            t = i / 46
            px, py = tx + math.cos(ang) * L * t, ty - math.sin(ang) * L * t * .85 + droop * t * t
            d.line([prev, (px, py)], fill=col, width=max(2, int(size * .022 * (1 - t) + 2)))
            dx, dy = px - prev[0], py - prev[1]
            m = math.hypot(dx, dy) or 1
            ll = size * .27 * math.sin(math.pi * min(1, .10 + t * .92)) ** .7
            for s in (-1, 1):
                ex = px + (dx / m) * ll * .62 + (-dy / m) * s * ll * .42
                ey = py + (dy / m) * ll * .62 + (dx / m) * s * ll * .42 + ll * .52
                d.polygon([(px - 3, py - 2), (px + 3, py + 2), (ex, ey)], fill=col)
            prev = (px, py)


def wallpaper(w, h, horizon=.70, sun_x=.5, seed=11, palms=True, sun=.33):
    S = 2
    W, H = w * S, h * S
    hor = int(H * horizon)
    rng, nr = random.Random(seed), np.random.default_rng(seed)
    a = np.zeros((H, W, 3), np.float32)
    a[:hor] = ramp(SKY, hor)[:, None]
    yy, xx = np.mgrid[0:hor, 0:W].astype(np.float32)
    cx, cy, r = W * sun_x, hor - H * .15, H * sun
    dist = np.sqrt((xx - cx) ** 2 + (yy - cy) ** 2)
    glow = np.clip(1 - dist / (r * 3.0), 0, 1) ** 2.4
    a[:hor] += glow[..., None] * np.array([150, 40, 90], np.float32)
    # stars, denser near the top
    for _ in range(int(w * .35)):
        sx, sy = nr.integers(0, W), int(nr.random() ** 2.2 * hor * .55)
        v = nr.uniform(60, 210) * (1 - sy / (hor * .6))
        a[sy:sy + 2, sx:sx + 2] += v
    # thin clouds
    cl = np.zeros((hor, W), np.float32)
    for _ in range(26):
        y0, x0 = nr.uniform(.30, .92) * hor, nr.uniform(-.1, 1.1) * W
        cw, chh = nr.uniform(.08, .26) * W, nr.uniform(3, 11) * S
        band = slice(max(0, int(y0 - chh * 4)), min(hor, int(y0 + chh * 4)))
        cl[band] += np.exp(-((xx[band] - x0) / cw) ** 2 - ((yy[band] - y0) / chh) ** 2) * nr.uniform(.2, .55)
    a[:hor] += np.clip(cl, 0, 1)[..., None] * np.array([110, 34, 60], np.float32)
    # the sliced sun of the logo
    top = cy - r
    t = np.clip((yy - top) / (2 * r), 0, 1)
    body = np.stack([np.interp(t, [0, .5, 1], [c0, c1, c2]) for c0, c1, c2 in zip((255, 214, 150), (255, 84, 134), (176, 74, 232))], -1)
    cover = np.clip(r - dist + .5, 0, 1)
    for f, th in ((.50, .022), (.59, .034), (.69, .048), (.80, .062), (.92, .08)):
        y0, y1 = top + 2 * r * f, top + 2 * r * (f + th)
        cover *= 1 - np.clip(np.minimum(yy - y0, y1 - yy) + .5, 0, 1)
    a[:hor] = a[:hor] * (1 - cover[..., None]) + body * cover[..., None]
    img = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))
    # two rows of city
    for tint, hm, fade in (((112, 32, 104), .20, .35), ((34, 14, 52), .27, 1)):
        d, lights = ImageDraw.Draw(img), []
        skyline(d, rng, -20, int(W * (sun_x - .15)), hor, int(H * hm), tint, lights)
        skyline(d, rng, int(W * (sun_x + .16)), W + 20, hor, int(H * hm), tint, lights)
        for lx, ly, c in lights:
            d.rectangle([lx, ly, lx + 3, ly + 5], fill=tuple(int(v) for v in lerp(tint, c, .9 * fade)))
    a = np.asarray(img).astype(np.float32).copy()
    # water: mirrored sky with ripples that widen towards the viewer
    n = H - hor
    k = np.arange(n, dtype=np.float32)
    src = np.clip(hor - 1 - (k * 1.55 + np.sin(k * .55) * (1 + k * .012)), 0, hor - 1).astype(int)
    amp = 2 + k * .085
    xs = np.arange(W, dtype=np.float32)
    for i in range(n):
        shift = amp[i] * (math.sin(i * .9 + math.sin(i * .13) * 3) + .6 * np.sin(xs * .006 + i * .37))
        a[hor + i] = a[src[i], np.clip(xs + shift, 0, W - 1).astype(int)] * (.66 - .36 * i / n) + np.array([10, 5, 26], np.float32)
    for _ in range(int(w * .55)):  # glints under the sun
        i = int(nr.random() ** 1.3 * n)
        spread = r * (.30 + .75 * i / n)
        gx, gl = int(cx + nr.normal() * spread * .5), int(nr.uniform(8, 46) * (.5 + i / n))
        y0 = hor + i
        a[y0:y0 + 2, max(0, gx - gl):max(0, gx + gl)] += np.array([120, 60, 80], np.float32) * nr.uniform(.35, 1)
    a[hor - 1:hor + 2] += np.array([90, 40, 50], np.float32)
    img = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))
    if palms:
        d, ink = ImageDraw.Draw(img), (10, 7, 20)
        for px, ph, lean, ps in ((.055, .78, .035, .34), (.135, .58, .045, .26), (.945, .84, -.04, .36), (.862, .60, -.035, .25), (.985, .52, -.01, .22)):
            palm(d, rng, W * px, H * 1.02, H * ph, W * lean, H * ps, ink)
        for x in range(-40, W + 40, 9):  # beach grass
            edge = min(1, abs(x / W - .5) * 2.5) ** 3
            g = H * .10 * edge * rng.uniform(.4, 1)
            if g > 6:
                d.polygon([(x - 7, H), (x + 7, H), (x + rng.uniform(-24, 24), H - g)], fill=ink)
    bloom = img.resize((W // 8, H // 8), Image.BILINEAR).filter(ImageFilter.GaussianBlur(9)).resize((W, H), Image.BILINEAR)
    a = np.asarray(img).astype(np.float32)
    a = 255 - (255 - a) * (255 - np.asarray(bloom).astype(np.float32) * .28) / 255
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8)).resize((w, h), Image.LANCZOS)


# ---- menu pictures ---------------------------------------------------------------------------
def page(folder, name, scale):
    i = Image.open(os.path.join(folder, name + ".tga")).convert("RGBA")
    return i.resize((round(i.width * scale), round(i.height * scale)), Image.LANCZOS)


def place(bg, im, x, y, radius):
    """Panel with rounded corners, a soft shadow and a pink-purple glow."""
    m = Image.new("L", im.size, 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, im.width - 1, im.height - 1], radius, fill=255)
    solid = Image.composite(im.getchannel("A"), Image.new("L", im.size, 0), m)
    for blur, off, col, op in ((34, 0, (190, 60, 190), .40), (16, 12, (0, 0, 0), .75)):
        pad = blur * 3
        s = Image.new("L", (im.width + pad * 2, im.height + pad * 2), 0)
        s.paste(solid.point(lambda v: int(v * op)), (pad, pad))
        s = s.filter(ImageFilter.GaussianBlur(blur))
        bg.paste(Image.new("RGB", s.size, col), (x - pad, y - pad + off), s)
    bg.paste(im.convert("RGB"), (x, y), solid)


def backdrop(w, h, seed=3):
    """Dark version of the wallpaper, blurred, for the menu pictures."""
    b = wallpaper(800, max(300, min(900, round(800 * h / w))), seed=seed, palms=True, horizon=.66).filter(ImageFilter.GaussianBlur(5))
    a = np.asarray(b.resize((w, h), Image.BICUBIC)).astype(np.float32) * .46 + np.array([6, 4, 12], np.float32)
    a += np.random.default_rng(1).normal(0, 1.2, a.shape)  # no banding
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))


def first_look(folder):
    ims = [page(folder, n, .62) for n in ("hero_player", "hero_home", "hero_vehicle")]
    gap, pad = 34, 60
    w, h = sum(i.width for i in ims) + gap * 2 + pad * 2, max(i.height for i in ims) + pad * 2
    bg, x = backdrop(w, h), pad
    for i in ims:
        place(bg, i, x, (h - i.height) // 2, 10)
        x += i.width + gap
    return bg


def gallery(folder, columns, scale=.5):
    cols = [[page(folder, n, scale) for n in c] for c in columns]
    gap, pad, cw = 22, 34, cols[0][0].width
    h = max(sum(i.height + gap for i in c) for c in cols) - gap
    bg = backdrop(pad * 2 + len(cols) * (cw + gap) - gap, h + pad * 2)
    for k, c in enumerate(cols):
        y = pad
        for i in c:
            place(bg, i, pad + k * (cw + gap), y, 8)
            y += i.height + gap
    return bg


GALLERY = {
    "player-world": [["player"], ["teleport", "hud"], ["move", "player__pl.x.stats", "world"]],
    "money-weapons": [["money"], ["weapon__wep.x.handling", "money__money.ent"], ["weapon", "progress"], ["settings", "settings__set.layout"]],
    "vehicle": [["vehicle__veh.x.spawn", "vehicle__veh.x.wheels"], ["vehicle", "vehicle__veh.x.handling", "vehicle__veh.x.plate"],
                ["vehicle__veh.x.look", "vehicle__veh.x.care", "vehicle__veh.x.tune"], ["vehicle__veh.x.theft", "vehicle__veh.x.drive", "vehicle__veh.x.paint"]],
}


def main():
    folder = sys.argv[1]
    os.makedirs(OUT, exist_ok=True)
    logo()
    pics = {"banner": lambda: wallpaper(1600, 560), "menu": lambda: first_look(folder)}
    for k, columns in GALLERY.items():
        pics["menu-" + k] = lambda columns=columns: gallery(folder, columns)
    only = sys.argv[2:]
    for k, make in pics.items():
        if only and k not in only:
            continue
        p = os.path.join(OUT, k + ".jpg")
        im = make()
        im.save(p, quality=84, optimize=True, progressive=True)
        print(k, im.size, os.path.getsize(p) // 1024, "KB")


if __name__ == "__main__":
    main()

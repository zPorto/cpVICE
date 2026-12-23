# Draws assets/cpVICE.ico: the sunset-sun mark of the in-game menu logo (pink -> purple disc cut by
# horizon bands), anti-aliased by 8x supersampling, one hand-rendered image per icon size.
# The launcher shows this same icon in its header, so the window logo and the .exe icon match.
# usage: python -I scripts/make_icon.py   (needs Pillow)
import os
from PIL import Image, ImageDraw

PINK, PURPLE = (255, 61, 129), (139, 92, 255)
SIZES = [16, 20, 24, 32, 40, 48, 56, 64, 72, 96, 128, 256]
SS = 8  # supersampling factor


def mark(size):
    n = size * SS
    img = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    # vertical gradient, top pink -> bottom purple
    grad = Image.new("RGBA", (1, n))
    for y in range(n):
        t = y / (n - 1)
        grad.putpixel((0, y), tuple(int(PINK[i] + (PURPLE[i] - PINK[i]) * t) for i in range(3)) + (255,))
    grad = grad.resize((n, n))
    pad = n * 0.04
    mask = Image.new("L", (n, n), 0)
    d = ImageDraw.Draw(mask)
    d.ellipse([pad, pad, n - pad, n - pad], fill=255)
    # horizon bands in the lower half, thicker towards the bottom (fewer at tiny sizes)
    r = (n - 2 * pad) / 2
    cy = n / 2
    bands = [(0.10, 0.065), (0.32, 0.10), (0.55, 0.14), (0.80, 0.20)] if size >= 24 else [(0.30, 0.14), (0.70, 0.24)]
    for top, h in bands:
        y0 = cy + r * top
        d.rectangle([0, y0, n, y0 + r * h], fill=0)
    img.paste(grad, (0, 0), mask)
    return img.resize((size, size), Image.LANCZOS)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = os.path.join(root, "assets", "cpVICE.ico")
    imgs = [mark(s) for s in SIZES]
    imgs[-1].save(out, format="ICO", sizes=[(s, s) for s in SIZES], append_images=imgs[:-1])
    print("wrote", out)


if __name__ == "__main__":
    main()

"""Repaint the rabbit's eyes on its straight-on face render (used by fix_rabbit.py).

The input is the face as Tripo modelled it (sunken sockets, eyeballs, speckled
gradients, mismatched highlights), rendered unlit and straight on. This trims
the render's dark border, covers each socket with the cream eye patch and
paints a clean tall eye: iris gradient, soft rim, warm lower glow and
top-left highlights (the block textures' light rule), matching the deer.
Positions are fractions of the face, so any render size works.
"""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

CREAM = (243, 216, 192)
EYES = [(0.147, 0.525), (0.862, 0.525)]  # centres, fractions of width / height


def lerp(a, b, t): return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def paint(src, dst):
    im = Image.open(src).convert('RGB')
    W, H = im.size
    b = max(4, W // 85)  # the render's dark edge
    im = im.crop((b, b, W - b, H - b)).resize((W, H), Image.LANCZOS)
    S = 2
    big = im.resize((W * S, H * S), Image.LANCZOS).convert('RGBA')
    for fx, fy in EYES:
        _eye(big, fx * W * S, fy * H * S, W * S)
    big.resize((W, H), Image.LANCZOS).convert('RGB').save(dst)


def _eye(big, cx, cy, W):
    Wb, Hb = big.size
    # Cream patch over the old socket, feathered.
    # It wraps round the head's corner like the side's cream band (0.26..0.70
    # of the height), so it is an ellipse joined to a band out to the edge.
    prx = 0.158 * W
    pcy, pry = 0.49 * Hb, 0.245 * Hb
    patch = Image.new('L', (Wb, Hb), 0)
    pd = ImageDraw.Draw(patch)
    pd.ellipse([cx - prx, pcy - pry, cx + prx, pcy + pry], fill=255)
    edge = -10 if cx < Wb / 2 else Wb + 10
    pd.rectangle([min(edge, cx), pcy - pry, max(edge, cx), pcy + pry], fill=255)
    patch = patch.filter(ImageFilter.GaussianBlur(0.005 * W))
    big.paste(Image.new('RGBA', (Wb, Hb), CREAM + (255,)), (0, 0), patch)
    # Iris.
    rx, ry = 0.088 * W, 0.128 * W
    icy = cy + 0.01 * W
    grad = Image.new('RGBA', (Wb, Hb))
    gd = ImageDraw.Draw(grad)
    top, bottom = (33, 20, 17), (104, 64, 44)
    for y in range(int(icy - ry) - 2, int(icy + ry) + 3):
        t = min(max((y - (icy - ry)) / (2 * ry), 0), 1) ** 1.7
        gd.line([(cx - rx - 2, y), (cx + rx + 2, y)], fill=lerp(top, bottom, t) + (255,))
    mask = Image.new('L', (Wb, Hb), 0)
    ImageDraw.Draw(mask).ellipse([cx - rx, icy - ry, cx + rx, icy + ry], fill=255)
    big.paste(grad, (0, 0), mask)
    # Warm glow in the lower half.
    glow = Image.new('L', (Wb, Hb), 0)
    ImageDraw.Draw(glow).ellipse([cx - 0.62 * rx, icy + 0.05 * ry, cx + 0.62 * rx, icy + 0.8 * ry], fill=105)
    glow = glow.filter(ImageFilter.GaussianBlur(0.12 * rx))
    inner = Image.new('L', (Wb, Hb), 0)
    ImageDraw.Draw(inner).ellipse([cx - rx * 0.9, icy - ry * 0.92, cx + rx * 0.9, icy + ry * 0.92], fill=255)
    glow = Image.fromarray((np.asarray(glow).astype(np.float32) * np.asarray(inner) / 255).astype(np.uint8))
    big.paste(Image.new('RGBA', (Wb, Hb), (160, 98, 66, 255)), (0, 0), glow)
    d = ImageDraw.Draw(big)
    d.ellipse([cx - rx, icy - ry, cx + rx, icy + ry], outline=(42, 25, 19, 255), width=max(2, int(0.07 * rx)))
    # Highlights from the top-left.
    hx, hy, hr = cx - 0.33 * rx, icy - 0.42 * ry, 0.34 * rx
    d.ellipse([hx - hr, hy - hr * 1.1, hx + hr, hy + hr * 1.1], fill=(255, 251, 242, 255))
    sx, sy, sr = cx + 0.38 * rx, icy + 0.36 * ry, 0.13 * rx
    d.ellipse([sx - sr, sy - sr, sx + sr, sy + sr], fill=(255, 246, 232, 235))


def paint_side(src, dst, front_on_left):
    """A side of the head: the cream eye patch wraps onto it from the front.

    Repaint that band cleanly (same height as the front patch, so the two
    meet at the corner, rounded at the back end); it covers the old brow line.
    """
    im = Image.open(src).convert('RGB')
    W, H = im.size
    b = max(4, W // 85)
    im = im.crop((b, b, W - b, H - b)).resize((W, H), Image.LANCZOS)
    S = 2
    big = im.resize((W * S, H * S), Image.LANCZOS)
    Wb, Hb = big.size
    depth = 0.33 * Wb
    x_front, x_back = (-20, depth) if front_on_left else (Wb + 20, Wb - depth)
    lo, hi = min(x_front, x_back), max(x_front, x_back)
    top, bot = (0.49 - 0.245) * Hb, (0.49 + 0.245) * Hb
    mask = Image.new('L', (Wb, Hb), 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle([lo, top, hi, bot], radius=int(0.06 * Wb), fill=255)
    md.rectangle([lo, top, (lo + hi) / 2, bot] if front_on_left else [(lo + hi) / 2, top, hi, bot], fill=255)
    mask = mask.filter(ImageFilter.GaussianBlur(2))
    big.paste(Image.new('RGB', (Wb, Hb), CREAM), (0, 0), mask)
    big.resize((W, H), Image.LANCZOS).save(dst)


if __name__ == '__main__':
    paint(sys.argv[1], sys.argv[2])

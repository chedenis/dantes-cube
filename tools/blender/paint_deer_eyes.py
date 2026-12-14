"""Repaint the two eyes on the Tripo deer's 2048 face texture (used by fix_deer.py).

The face sits in the atlas turned a quarter: rows run along the model's x
axis, columns along z (column 0 = top of the head). Light comes from the
top-left in front view (the block textures' rule), so the big highlight sits
at a low column and high row.
"""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

S = 4  # supersample
EYES = [(952, 214), (1309, 211)]  # (row, col) centres of the painted eyes
R = 76
def lerp(a, b, t): return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def paint(src, dst):
    im = Image.open(src).convert('RGB')
    for (cy, cx) in EYES:
        _eye(im, cy, cx)
    im.save(dst)


def _eye(im, cy, cx):
    pad = R + 14
    box = (cx - pad, cy - pad, cx + pad, cy + pad)
    patch = im.crop(box)
    W = 2 * pad * S
    big = patch.resize((W, W), Image.LANCZOS)
    layer = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    c = W / 2
    r = R * S
    # Iris: vertical gradient (top of head = low col = image left here), dark at top, warm at bottom.
    grad = Image.new('RGBA', (W, W))
    gd = ImageDraw.Draw(grad)
    top, bottom = (34, 20, 17), (92, 56, 40)
    for x in range(W):
        t = min(max((x - (c - r)) / (2 * r), 0), 1) ** 1.6
        gd.line([(x, 0), (x, W)], fill=lerp(top, bottom, t) + (255,))
    mask = Image.new('L', (W, W), 0)
    ImageDraw.Draw(mask).ellipse([c - r, c - r, c + r, c + r], fill=255)
    layer.paste(grad, (0, 0), mask)
    # Soft dark rim.
    d.ellipse([c - r, c - r, c + r, c + r], outline=(42, 25, 19, 255), width=int(3 * S))
    # Warm lower crescent glow (storybook bounce light).
    glow = Image.new('L', (W, W), 0)
    gl = ImageDraw.Draw(glow)
    gl.ellipse([c - 0.10 * r, c - 0.62 * r, c + 0.78 * r, c + 0.62 * r], fill=110)
    glow = glow.filter(ImageFilter.GaussianBlur(8 * S))
    inner = Image.new('L', (W, W), 0)
    ImageDraw.Draw(inner).ellipse([c - r + 8 * S, c - r + 8 * S, c + r - 8 * S, c + r - 8 * S], fill=255)
    glow = Image.fromarray((np.asarray(glow).astype(np.float32) * np.asarray(inner) / 255).astype(np.uint8))
    layer.paste(Image.new('RGBA', (W, W), (150, 92, 62, 255)), (0, 0), glow)
    # Highlights: light from the top-left in front view = low col, high row in this space.
    hx, hy = c - 0.38 * r, c + 0.30 * r
    hr = 0.27 * r
    d = ImageDraw.Draw(layer)
    d.ellipse([hx - hr * 1.05, hy - hr * 0.9, hx + hr * 1.05, hy + hr * 0.9], fill=(255, 251, 242, 255))
    sx, sy = c + 0.36 * r, c - 0.34 * r
    sr = 0.11 * r
    d.ellipse([sx - sr, sy - sr, sx + sr, sy + sr], fill=(255, 246, 232, 235))
    big = Image.alpha_composite(big.convert('RGBA'), layer)
    small = big.resize((2 * pad, 2 * pad), Image.LANCZOS).convert('RGB')
    # Feather the patch edge so only the disc area changes.
    fm = Image.new('L', (2 * pad, 2 * pad), 0)
    ImageDraw.Draw(fm).ellipse([pad - R - 5, pad - R - 5, pad + R + 5, pad + R + 5], fill=255)
    fm = fm.filter(ImageFilter.GaussianBlur(1.5))
    im.paste(small, box[:2], fm)


if __name__ == '__main__':
    paint(sys.argv[1], sys.argv[2])

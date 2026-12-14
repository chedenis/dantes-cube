"""Tidy the rabbit's face and head sides (used by fix_rabbit.py).

The input is the head as Tripo modelled it (eye sockets, eyeballs, lids),
rendered unlit and straight on. Ches likes those eyes, so they are kept as
they look: the flat face simply carries the render. This only trims the
render's dark border and lifts the left eye's highlight, which Tripo left
grey, to the same white as the right one's.
"""
import sys
import numpy as np
from PIL import Image, ImageFilter


def _trim(im):
    W, H = im.size
    b = max(4, W // 85)  # the render's dark edge
    return im.crop((b, b, W - b, H - b)).resize((W, H), Image.LANCZOS)


def paint(src, dst):
    im = _trim(Image.open(src).convert('RGB'))
    a = np.asarray(im).astype(np.float32)
    H, W, _ = a.shape
    sat = a.max(2) - a.min(2)
    bright = a.mean(2)
    m = (sat < 18) & (bright > 100)
    m[:, W // 3:] = False  # left eye only
    m[:int(H * 0.3)] = False
    m[int(H * 0.6):] = False
    mask = Image.fromarray((m * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(5)).filter(ImageFilter.GaussianBlur(2))
    k = np.asarray(mask).astype(np.float32)[..., None] / 255.0
    white = np.array([246, 246, 244], np.float32)
    a = a * (1 - k) + white * k
    Image.fromarray(a.clip(0, 255).astype(np.uint8)).save(dst)


def paint_side(src, dst, front_on_left):
    """A side of the head: kept as modelled (the cream band wrapping round from the eye)."""
    _trim(Image.open(src).convert('RGB')).save(dst)


if __name__ == '__main__':
    paint(sys.argv[1], sys.argv[2])

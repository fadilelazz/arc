#!/usr/bin/env python3
"""Draws assets/arc.ico (needs Pillow). The .ico is committed, so builds do not need this script.

One icon for the app and every archive type: a squat violet crate, zipped shut. Violet is the
opposite of folder yellow, the box outline differs from a portrait document, and the dark edge with
a light rim inside it keeps it visible on both light and dark wallpapers. Small sizes are drawn
separately on their own pixel grid, so they stay sharp.
"""
from pathlib import Path
from PIL import Image, ImageDraw

EDGE = (38, 12, 84, 255)
LID = (139, 61, 255, 255)
BODY = (109, 40, 217, 255)
RIM = (214, 190, 255, 255)
ZIP = (255, 214, 10, 255)


def large() -> Image.Image:
    img = Image.new("RGBA", (1024, 1024), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    # lid, overhanging the body
    d.rounded_rectangle([20, 92, 1004, 392], radius=96, fill=EDGE)
    d.rounded_rectangle([60, 132, 964, 352], radius=60, fill=RIM)
    d.rounded_rectangle([78, 150, 946, 352], radius=48, fill=LID)
    # body
    d.rounded_rectangle([72, 352, 952, 964], radius=104, fill=EDGE)
    d.rounded_rectangle([112, 392, 912, 924], radius=68, fill=BODY)
    # zipper: a dark track, interlocking teeth and a large pull tab
    d.rectangle([418, 132, 606, 924], fill=EDGE)
    for i, y in enumerate(range(150, 560, 64)):
        x = 436 if i % 2 == 0 else 512
        d.rounded_rectangle([x, y, x + 76, y + 52], radius=10, fill=ZIP)
    d.rounded_rectangle([392, 548, 632, 668], radius=44, fill=EDGE)
    d.rounded_rectangle([420, 576, 604, 640], radius=24, fill=ZIP)
    d.rounded_rectangle([404, 632, 620, 868], radius=72, fill=EDGE)
    d.rounded_rectangle([436, 660, 588, 836], radius=48, fill=ZIP)
    d.rounded_rectangle([484, 724, 540, 796], radius=26, fill=EDGE)
    return img


def small(size: int) -> Image.Image:
    """16 to 32 px: whole-pixel shapes, supersampled only for the corners."""
    s = 16
    img = Image.new("RGBA", (size * s, size * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    u = size / 16
    px = lambda v: round(v * u)

    def box(x0, y0, x1, y1, fill, r=0):
        d.rounded_rectangle([px(x0) * s, px(y0) * s, px(x1) * s - 1, px(y1) * s - 1], radius=round(r * u * s), fill=fill)

    box(0, 1, 16, 6, EDGE, 1.5)
    box(1, 2, 15, 6, LID, 0.5)
    box(1, 6, 15, 16, EDGE, 1.5)
    box(2, 6, 14, 15, BODY, 0.5)
    box(6, 2, 10, 15, EDGE)
    for y, x in ((2, 7), (4, 8), (6, 7)):
        box(x, y, x + 1, y + 2, ZIP)
    box(6, 9, 10, 14, ZIP, 1)
    box(7, 11, 9, 12, EDGE)
    return img.resize((size, size), Image.LANCZOS)


SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]
images = [small(s) if s <= 24 else large().resize((s, s), Image.LANCZOS) for s in SIZES]
out = Path(__file__).with_name("arc.ico")
images[-1].save(out, format="ICO", sizes=[(s, s) for s in SIZES], append_images=images[:-1])

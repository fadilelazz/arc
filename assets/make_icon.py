#!/usr/bin/env python3
"""Draws assets/arc.ico (needs Pillow). The .ico is committed, so builds do not need this script."""
from pathlib import Path
from PIL import Image, ImageDraw

BIG = 1024


def draw(small: bool) -> Image.Image:
    img = Image.new("RGBA", (BIG, BIG), (0, 0, 0, 0))
    grad = Image.new("RGBA", (BIG, BIG))
    g = ImageDraw.Draw(grad)
    for y in range(BIG):
        t = y / BIG
        g.line([(0, y), (BIG, y)], fill=(int(64 - 52 * t), int(176 - 86 * t), int(250 - 74 * t), 255))
    mask = Image.new("L", (BIG, BIG), 0)
    pad = 24 if small else 56
    ImageDraw.Draw(mask).rounded_rectangle([pad, pad, BIG - pad, BIG - pad], radius=220, fill=255)
    img.paste(grad, (0, 0), mask)
    d = ImageDraw.Draw(img)
    white = (255, 255, 255, 255)
    # an archive box (lid + body) closed by a zipper
    blue = (16, 98, 184, 255)
    d.rounded_rectangle([150, 190, 874, 390], radius=56, fill=white)
    d.rounded_rectangle([206, 420, 818, 844], radius=56, fill=white)
    if small:
        d.rectangle([448, 190, 576, 690], fill=blue)
    else:
        for i, y in enumerate(range(206, 640, 62)):
            x = 440 if i % 2 == 0 else 512
            d.rounded_rectangle([x, y, x + 72, y + 46], radius=12, fill=blue)
        d.rounded_rectangle([446, 620, 578, 770], radius=44, fill=blue)
        d.rounded_rectangle([490, 682, 534, 738], radius=20, fill=white)
    return img


sizes = [16, 24, 32, 48, 64, 256]
images = [draw(s <= 24).resize((s, s), Image.LANCZOS) for s in sizes]
out = Path(__file__).with_name("arc.ico")
images[-1].save(out, format="ICO", sizes=[(s, s) for s in sizes], append_images=images[:-1])

#!/usr/bin/env python3
"""Draws assets/arc.ico (needs Pillow). The .ico is committed, so builds do not need this script."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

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


BADGES = {"7z": (46, 125, 50), "zip": (198, 120, 0), "rar": (123, 31, 162), "tar": (93, 64, 55),
          "gz": (0, 121, 107), "bz2": (173, 20, 87), "xz": (69, 90, 100), "zst": (191, 54, 12),
          "iso": (55, 71, 79), "cab": (40, 53, 147)}


def badge(img: Image.Image, text: str, colour) -> Image.Image:
    """A coloured label across the bottom with the format name."""
    img = img.copy()
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([40, 560, BIG - 40, BIG - 24], radius=110, fill=colour + (255,),
                        outline=(255, 255, 255, 255), width=28)
    size = 340
    while True:
        font = ImageFont.truetype("DejaVuSans-Bold.ttf", size)
        if d.textlength(text, font=font) <= BIG - 180:
            break
        size -= 10
    d.text((BIG / 2, (560 + BIG - 24) / 2), text, font=font, fill=(255, 255, 255, 255), anchor="mm")
    return img


def save(name: str, label: str = "", colour=None) -> None:
    sizes = [16, 24, 32, 48, 64, 256]
    images = []
    for s in sizes:
        img = draw(s <= 24)
        if label and s >= 32:  # unreadable any smaller
            img = badge(img, label, colour)
        images.append(img.resize((s, s), Image.LANCZOS))
    out = Path(__file__).with_name(name)
    images[-1].save(out, format="ICO", sizes=[(s, s) for s in sizes], append_images=images[:-1])


save("arc.ico")
for key, colour in BADGES.items():
    save(f"arc-{key}.ico", key.upper(), colour)

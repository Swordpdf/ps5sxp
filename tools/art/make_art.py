#!/usr/bin/env python3
"""Makes the title's pictures: icon0.png (the tile) and pic0.dds (the background behind it on the home screen).
   make_art.py <font.ttf> <bc7_mode6 encoder> <folder> [preview folder]
PS5SX2's picture in blue, so that the tiles can be told apart: the name over ribbons of light."""
import struct, subprocess, sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

WHITE, ACCENT = (245, 247, 255), (142, 200, 255)
RIBBONS = [  # colour, middle, height of the wave, waves across, phase, thickness, lines
    ((70, 130, 255), 0.805, 0.040, 1.05, 0.3, 0.060, 16), ((60, 215, 255), 0.835, 0.034, 1.35, 2.4, 0.050, 14),
    ((140, 110, 255), 0.780, 0.055, 0.85, 4.2, 0.075, 16), ((215, 120, 255), 0.815, 0.045, 1.20, 5.3, 0.045, 12),
]


def picture(w, h, spread, name_size):
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    u, v = x / w, y / h
    # Deep blue, lighter in the middle.
    light = np.exp(-(((u - 0.5) / 0.62) ** 2 + ((v - 0.42) / 0.45) ** 2))
    image = np.empty((h, w, 3), np.float32)
    for i, (dark, mid) in enumerate(zip((6, 9, 26), (24, 44, 122))):
        image[..., i] = dark + (mid - dark) * light
    glow = np.zeros_like(image)
    unit = h / 512.0
    for colour, middle, height, waves, phase, thick, lines in RIBBONS:
        a = u * waves * spread * 2 * np.pi + phase
        for n in range(lines):
            t = n / (lines - 1) - 0.5
            line = middle + height * np.sin(a) + 0.4 * height * np.sin(a * 1.9 + phase) + thick * t * np.cos(a * 0.6 + phase * 1.7)
            distance = np.abs(v - line) * h / unit
            edge = 1.0 if n in (0, lines - 1) else 0.34
            strength = edge * (0.95 * np.exp(-(distance / 1.0) ** 2) + 0.10 * np.exp(-distance / 9.0))
            for i in range(3):
                glow[..., i] += colour[i] * strength
    glow = 255 * (1 - np.exp(-glow / 255 * 1.15))
    image = 255 - (255 - image) * (255 - glow) / 255
    rng = np.random.default_rng(5)
    image += rng.uniform(-0.8, 0.8, image.shape)  # against banding
    out = Image.fromarray(np.clip(image, 0, 255).astype(np.uint8))
    sparks = Image.new("L", (w, h))
    draw = ImageDraw.Draw(sparks)
    for _ in range(int(26 * spread)):
        px, py, r = rng.uniform(0, w), rng.normal(0.81, 0.055) * h, rng.uniform(0.7, 1.7) * unit
        draw.ellipse([px - r, py - r, px + r, py + r], fill=int(rng.uniform(90, 230)))
    sparks = ImageChops.lighter(sparks, sparks.filter(ImageFilter.GaussianBlur(2.2 * unit)))
    out = Image.composite(Image.new("RGB", (w, h), (225, 240, 255)), out, sparks)

    if name_size:
        font = ImageFont.truetype(sys.argv[1], name_size)
        total = font.getlength("PS5SXP")
        left, base = (w - total) / 2, h * 0.527
        masks = []
        for text, at in (("PS5", left), ("SXP", left + total - font.getlength("SXP"))):
            mask = Image.new("L", (w, h))
            ImageDraw.Draw(mask).text((at, base), text, font=font, fill=255, anchor="ls")
            masks.append(mask)
        for mask, colour, strength in ((masks[0], (170, 190, 255), 0.55), (masks[1], (80, 150, 255), 0.75)):
            blur = mask.filter(ImageFilter.GaussianBlur(11 * unit)).point(lambda p, s=strength: int(p * s))
            out = Image.composite(Image.new("RGB", (w, h), colour), out, blur)
        for mask, colour in zip(masks, (WHITE, ACCENT)):
            out = Image.composite(Image.new("RGB", (w, h), colour), out, mask)
    return out


def dds(image, encoder, path):
    w, h = image.size
    raw, blocks = path.with_suffix(".rgba"), path.with_suffix(".bc7")
    raw.write_bytes(image.convert("RGBA").tobytes())
    subprocess.check_call([encoder, str(raw), str(w), str(h), str(blocks)])
    data = blocks.read_bytes()
    raw.unlink(); blocks.unlink()
    assert len(data) == w * h
    header = struct.pack("<4sIIIIIII44x", b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000, h, w, len(data), 1, 1)
    header += struct.pack("<II4s20x", 32, 4, b"DX10") + struct.pack("<I16x", 0x1000)
    header += struct.pack("<IIIII", 98, 3, 0, 1, 0)  # BC7_UNORM, a 2D texture
    assert len(header) == 148
    path.write_bytes(header + data)
    back = np.asarray(Image.open(path).convert("RGB"), np.float32)
    error = float(np.mean((back - np.asarray(image, np.float32)) ** 2))
    print(f"{path.name}: {path.stat().st_size} bytes, PSNR {10 * np.log10(65025 / error):.1f} dB")


folder = Path(sys.argv[3])
folder.mkdir(parents=True, exist_ok=True)
icon = picture(1024, 1024, 1.0, 218).resize((512, 512), Image.LANCZOS)
icon.save(folder / "icon0.png", optimize=True)
background = picture(3840, 2160, 1.55, 0)
if len(sys.argv) > 4:
    background.resize((1280, 720), Image.LANCZOS).save(Path(sys.argv[4]) / "pic0-preview.png")
dds(background, sys.argv[2], folder / "pic0.dds")

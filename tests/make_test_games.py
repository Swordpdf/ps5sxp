#!/usr/bin/env python3
"""Makes a folder of PSP homebrew files with made-up names and art, to look at the shelf with.
   make_test_games.py <a homebrew .pbp to take the program from> <folder>"""
import io, math, os, random, struct, sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

GAMES = [
    ("Neon Drift Portable", "UCES90001", (255, 60, 160), (40, 20, 120)), ("Crystal Hollow", "ULUS90002", (90, 230, 220), (10, 50, 90)),
    ("Skyfall Tactics", "ULES90003", (255, 170, 60), (110, 30, 30)), ("Moonlit Garden", "ULJM90004", (170, 160, 255), (20, 20, 70)),
    ("Rust & Thunder", "UCUS90005", (220, 110, 50), (50, 30, 20)), ("Paper Pilots", "ULES90006", (250, 240, 200), (80, 140, 190)),
    ("Deep Signal", "NPEH90007", (60, 250, 140), (5, 30, 40)), ("Harbour Lights: The Very Long Story of a Small Town", "ULUS90008", (255, 210, 120), (30, 40, 90)),
    ("Quiet Machines", "NPUH90009", (200, 200, 220), (40, 40, 60)),
]


def sfo(values):
    values = sorted(values.items())
    keys, data, index = b"", b"", b""
    for key, value in values:
        if isinstance(value, int):
            raw, kind, room = struct.pack("<I", value), 0x0404, 4
        else:
            raw, kind = value.encode() + b"\0", 0x0204
            room = (len(raw) + 3) & ~3
        index += struct.pack("<HHIII", len(keys), kind, len(raw), room, len(data))
        keys += key.encode() + b"\0"
        data += raw.ljust(room, b"\0")
    keys = keys.ljust((len(keys) + 3) & ~3, b"\0")
    start = 20 + len(index)
    return b"\0PSF" + struct.pack("<IIII", 0x101, start, start + len(keys), len(values)) + index + keys + data


def png(image):
    out = io.BytesIO()
    image.save(out, "PNG")
    return out.getvalue()


def art(title, light, dark, w, h, seed):
    rng = random.Random(seed)
    image = Image.new("RGB", (w, h))
    draw = ImageDraw.Draw(image)
    for y in range(h):
        t = y / h
        draw.line([(0, y), (w, y)], tuple(int(dark[i] * (1 - t) + light[i] * t * 0.7) for i in range(3)))
    for _ in range(9):
        x, y, r = rng.randrange(w), rng.randrange(h), rng.randrange(h // 10, h // 3)
        layer = Image.new("RGBA", (w, h))
        ImageDraw.Draw(layer).ellipse([x - r, y - r, x + r, y + r], fill=(*light, rng.randrange(30, 110)))
        image.paste(layer, (0, 0), layer.filter(ImageFilter.GaussianBlur(r / 8)))
    draw = ImageDraw.Draw(image)
    base = h * 0.72
    points = [(x, base + math.sin(x / w * 9 + seed) * h * 0.07 + rng.random() * h * 0.05) for x in range(0, w + 8, 8)]
    draw.polygon([(0, h)] + points + [(w, h)], fill=tuple(c // 3 for c in dark))
    return image


def main():
    source, folder = sys.argv[1:3]
    font = os.path.join(os.path.dirname(os.path.abspath(sys.argv[0])), "font.ttf") if len(sys.argv) < 4 else sys.argv[3]
    data = open(source, "rb").read()
    offsets = struct.unpack_from("<8I", data, 8)
    program = data[offsets[6]:offsets[7]]
    os.makedirs(folder, exist_ok=True)
    for i, (title, game_id, light, dark) in enumerate(GAMES):
        icon = art(title, light, dark, 144, 80, i)
        ImageDraw.Draw(icon).multiline_text((72, 40), "\n".join(title.split(":")[0].rsplit(" ", 1)), (255, 255, 255), ImageFont.truetype(font, 21), "mm",
                                            align="center", stroke_width=2, stroke_fill=(0, 0, 0))
        # The last two have less, as homebrew often does.
        parts = [sfo({"CATEGORY": "MG", "DISC_ID": game_id, "TITLE": title, "BOOTABLE": 1, "PSP_SYSTEM_VER": "3.71", "MEMSIZE": 1}),
                 png(icon) if i < 8 else b"", b"", b"", png(art(title, light, dark, 480, 272, i)) if i < 7 else b"", b"", program, b""]
        at, table = 40, []
        for part in parts:
            table.append(at)
            at += len(part)
        open(os.path.join(folder, title.split(":")[0] + ".pbp"), "wb").write(b"\0PBP" + struct.pack("<I8I", 0x10000, *table) + b"".join(parts))


main()

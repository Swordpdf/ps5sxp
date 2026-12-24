#!/usr/bin/env python3
"""Makes a small PSP disc image with a made-up game, to test the shelf's UMD with.
   make_test_umd.py <a game of make_test_games.py's (.pbp)> <disc ID> <title> <image> [size in MB]"""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.argv, args = sys.argv[:1] + ["", ""], sys.argv[1:]
source = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "make_test_games.py")).read().rsplit("\nmain()", 1)[0]
games = {}
exec(compile(source, "make_test_games", "exec"), games)
SECTOR = 2048


def both(n, size=4):
    return n.to_bytes(size, "little") + n.to_bytes(size, "big")


def record(name, sector, length, folder):
    body = b"\0" + both(sector) + both(length) + bytes(7) + (b"\2" if folder else b"\0") + b"\0\0" + both(1, 2) + bytes([len(name)]) + name
    body += b"\0" * (len(body) % 2 == 0)
    return bytes([len(body) + 1]) + body


def main():
    pbp, disc_id, title, path = args[:4]
    size = int(args[4]) << 20 if len(args) > 4 else 8 << 20
    data = open(pbp, "rb").read()
    at = list(struct.unpack_from("<8I", data, 8)) + [len(data)]
    part = lambda i: data[at[i]:at[i + 1]]
    sfo = games["sfo"]({"CATEGORY": "UG", "DISC_ID": disc_id, "DISC_VERSION": "1.00", "TITLE": title, "BOOTABLE": 1, "PSP_SYSTEM_VER": "3.71", "PARENTAL_LEVEL": 1})
    tree = {"PSP_GAME": {"ICON0.PNG": part(1), "PARAM.SFO": sfo, "PIC1.PNG": part(4), "SYSDIR": {"BOOT.BIN": part(6), "EBOOT.BIN": part(6)}},
            "UMD_DATA.BIN": (disc_id[:4] + "-" + disc_id[4:] + "|0000000000000001|0001|G").encode().ljust(48, b" ")}
    image = {}
    free = [20]

    def place(raw):
        sector = free[0]
        image[sector] = raw
        free[0] += max(1, (len(raw) + SECTOR - 1) // SECTOR)
        return sector

    def folder(items, up):
        sector = free[0]
        free[0] += 1
        entries = [record(b"\0", sector, SECTOR, True), record(b"\1", up or sector, SECTOR, True)]
        for name, item in sorted(items.items()):
            is_folder = isinstance(item, dict)
            where = folder(item, sector) if is_folder else place(item)
            entries.append(record(name.encode(), where, SECTOR if is_folder else len(item), is_folder))
        image[sector] = b"".join(entries)
        return sector

    root = folder(tree, 0)
    sectors = max(free[0] + 16, size // SECTOR)
    # A path table with only the root: PPSSPP reads the folders themselves.
    table = bytes([1, 0]) + root.to_bytes(4, "little") + b"\1\0\0\0"
    image[18] = table
    head = bytearray(SECTOR)
    head[0:7] = b"\1CD001\1"
    head[8:40] = b"PSP GAME".ljust(32)
    head[40:72] = disc_id.encode().ljust(32)
    head[80:88] = both(sectors)
    head[120:132] = both(1, 2) + both(1, 2) + both(SECTOR, 2)
    head[132:140] = both(len(table))
    head[140:144] = (18).to_bytes(4, "little")
    head[156:190] = record(b"\0", root, SECTOR, True).ljust(34, b"\0")[:34]
    head[883:883 + 32] = (disc_id[:4] + "-" + disc_id[4:] + "|0000000000000001|0001").encode().ljust(32)
    image[16] = bytes(head)
    image[17] = b"\xffCD001\1"
    with open(path, "wb") as out:
        out.truncate(sectors * SECTOR)
        for sector, raw in image.items():
            out.seek(sector * SECTOR)
            out.write(raw)


main()

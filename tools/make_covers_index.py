#!/usr/bin/env python3
"""Makes overlay/assets/psp-covers.txt: which picture on LaunchBox's Games Database belongs to which PSP game. PS5SXP ships only this list. Each
console downloads the pictures itself, for the games on its shelf (overlay/UI/SXCovers.cpp). PS5SX2's make_launchbox_covers.py, for the PSP.

  python3 tools/make_covers_index.py --metadata <Metadata.xml> --redump <PPSSPP's assets/redump.csv> [--out <file>] [--audit <file>]

Metadata.xml is in LaunchBox's daily export, https://gamesdb.launchbox-app.com/Metadata.zip. LaunchBox knows no game IDs, so a disc is matched by its
title: PPSSPP's disc list says which title an ID has. The PSP's store games aren't in that list, so every LaunchBox title has a line of its own too.

The file:   ULUS10041 f=<front>* b=<back> s=<spine> d=<UMD>    an ID; * is a picture from the ID's own region
            ~grand theft auto vice city stories| f=...    a title, as Squash() in SXCovers.cpp writes it
Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse, csv, json, os, re, unicodedata
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
PLATFORMS = ("Sony PSP", "Sony PSP Minis")
KIND_TYPES = {"f": ["Box - Front", "Box - Front - Reconstructed"], "b": ["Box - Back", "Box - Back - Reconstructed"], "s": ["Box - Spine"], "d": ["Disc", "Fanart - Disc"]}

NA = ["North America", "United States", "Canada"]
EU = ["Europe", "United Kingdom", "Australia", "Oceania"]
ANY = ["World", "North America", "Europe", "United Kingdom", "Australia", "Oceania", "Japan", "United States", "Canada", "Germany", "France",
       "Spain", "Italy", "The Netherlands", "Korea", "Asia", "Russia", "Finland", "Sweden", "Norway", "Brazil", "China", "Greece", "South America",
       "Hong Kong", ""]
EXACT = {"USA": NA, "Europe": EU, "UK": EU, "Australia": ["Australia", "Oceania"] + EU, "Japan": ["Japan"], "Korea": ["Korea"], "Asia": ["Asia", "Hong Kong", "China"],
         "Germany": ["Germany"], "France": ["France"], "Italy": ["Italy"], "Spain": ["Spain"], "Russia": ["Russia"], "Netherlands": ["The Netherlands"]}


def exact_regions(region):
    out = []
    for r in region.split(","):
        out += [x for x in EXACT.get(r.strip(), []) if x not in out]
    return out


def read_launchbox(path):
    """The PSP part of Metadata.xml: games {id: {name, ...}}, alternate names {id: [(name, region)]}, images {id: [{f, t, r}]}."""
    games, alts, images = {}, {}, {}
    for _, el in ET.iterparse(path, events=("end",)):
        tag = el.tag
        if tag == "Game":
            if el.findtext("Platform") in PLATFORMS:
                games[el.findtext("DatabaseID")] = {
                    "name": el.findtext("Name") or "",
                    "date": el.findtext("ReleaseDate") or el.findtext("ReleaseYear") or "",
                }
            el.clear()
        elif tag == "GameAlternateName":
            alts.setdefault(el.findtext("DatabaseID"), []).append((el.findtext("AlternateName") or "", el.findtext("Region") or ""))
            el.clear()
        elif tag == "GameImage":
            images.setdefault(el.findtext("DatabaseID"), []).append(
                {"f": el.findtext("FileName") or "", "t": el.findtext("Type") or "", "r": el.findtext("Region") or ""})
            el.clear()
    return ({i: g for i, g in games.items()}, {i: v for i, v in alts.items() if i in games}, {i: v for i, v in images.items() if i in games})


ROMAN = {"ii": "2", "iii": "3", "iv": "4", "v": "5", "vi": "6", "vii": "7", "viii": "8", "ix": "9", "x": "10", "xi": "11", "xii": "12"}
NOTE_WORDS = re.compile(
    r"limited|special|collector|deluxe|premium|first (?:press|print)|greatest hits|platinum|\bbest\b|budget|ultimate hits|essentials|"
    r"player'?s choice|demo|trial|promo|not for resale|\bdisc\b|\bcd\s*\d|\bdvd\b|bonus|\bpack\b|edition|version|complete|import|\busa\b|"
    r"europe|japan|\bntsc\b|\bpal\b|\bmega\b|\bkorea|\bcomplete\b|\bmovie\b",
    re.I)


def squash(s):
    s = unicodedata.normalize("NFKC", s)
    s = "".join(c for c in unicodedata.normalize("NFKD", s) if not unicodedata.combining(c))
    s = s.lower().replace("&", " and ").replace("+", " plus ")
    s = re.sub(r"[™®©]", "", s)
    s = re.sub(r"[^\w]+", " ", s, flags=re.UNICODE).replace("_", " ")
    toks = [t for t in s.split() if t]
    if toks and toks[0] == "the":
        toks = toks[1:]
    toks = [ROMAN.get(t, t) if i > 0 else t for i, t in enumerate(toks)]
    return " ".join(toks)



def strip_notes(s):
    """Edition notes out: every [bracket], and every (parenthesis) that holds an edition/region word; a trailing ' - Platinum'-like tail."""
    s = re.sub(r"\[[^\]]*\]", " ", s)
    s = re.sub(r"\(([^)]*)\)", lambda m: " " if NOTE_WORDS.search(m.group(1)) else m.group(0), s)
    return s


def keys_for(name):
    """Match keys of one title, strongest first: exact, then with the notes dropped."""
    out = []
    for cand in (name, strip_notes(name)):
        k = squash(cand)
        if k and k not in out:
            out.append(k)
    return out


# ---- choosing images ----

def region_rank(image_region, exact):
    if image_region in exact:
        return exact.index(image_region)
    if image_region in ANY:
        return 100 + ANY.index(image_region)
    return 200


def pick(images, kind, exact):
    """The best image of `kind` for a serial with these exact regions: (file, is_region_exact) or None."""
    types = KIND_TYPES[kind]
    best, best_key = None, None
    for im in images:
        if im["t"] not in types or not im["f"]:
            continue
        ext = im["f"].rsplit(".", 1)[-1].lower()
        key = (
            region_rank(im["r"], exact),
            types.index(im["t"]),
            0 if (ext in ("jpg", "jpeg")) else 1,
            1 if im["f"].startswith("r2_") else 0,
            im["f"],
        )
        if best_key is None or key < best_key:
            best, best_key = im, key
    if best is None:
        return None
    return best["f"], 1 if best["r"] in exact else 0


def score(images, own, gid, exact):
    front = pick(images[gid], "f", exact)
    return (0 if own else 1, 0 if front and front[1] else 1, 0 if front else 1, -len(images[gid]), int(gid))


def line(key, images, exact):
    parts = [key]
    for kind in "fbsd":
        p = pick(images, kind, exact)
        if p:
            parts.append("%s=%s%s" % (kind, p[0], "*" if p[1] else ""))
    return " ".join(parts) if len(parts) > 1 else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--metadata", required=True)
    ap.add_argument("--redump", required=True)
    ap.add_argument("--out", default=os.path.join(HERE, "..", "overlay", "assets", "psp-covers.txt"))
    ap.add_argument("--audit")
    a = ap.parse_args()
    games, alts, images = read_launchbox(a.metadata)
    print("LaunchBox: %d PSP games, %d with pictures" % (len(games), len(images)))

    by_key = {}
    for gid, g in games.items():
        if gid not in images:
            continue
        for own, name in [(True, g["name"])] + [(False, n) for n, _ in alts.get(gid, [])]:
            k = keys_for(name)
            if k:
                entry = by_key.setdefault(k[0], {})
                entry[gid] = entry.get(gid, False) or own

    discs, matched, lines, audit, missing = 0, 0, {}, [], []
    for r in csv.DictReader(open(a.redump, encoding="utf-8-sig")):
        if r["Category"] not in ("Games", "Add-Ons", "Applications"):
            continue  # a demo isn't the game in its box
        ids = {m[0] + m[1] for m in re.findall(r"\b([A-Z]{4})[- ]?(\d{5})", r["Serial"])}
        discs += len(ids)
        exact = exact_regions(r["Region"])
        hits, tier = None, 0
        for tier in (0, 1):
            for name in (r["Title"], r["Foreign Title"]):
                k = keys_for(name) if name else []
                if len(k) > tier or (k and tier == 0):
                    hits = by_key.get(k[min(tier, len(k) - 1)])
                if hits:
                    break
            if hits:
                break
        if not hits:
            missing += [(i, r["Title"], r["Region"]) for i in ids]
            continue
        gid = min(hits, key=lambda g: score(images, hits[g], g, exact))
        for i in ids:
            text = line(i, images[gid], exact)
            if text and i not in lines:
                lines[i] = text
                matched += 1
                audit.append({"id": i, "title": r["Title"], "region": r["Region"], "launchbox": games[gid]["name"], "own_name": hits[gid], "tier": tier + 1})
    titles = {}
    for key, hits in by_key.items():
        if len(key) < 3 or not key.isascii():
            continue
        gid = min(hits, key=lambda g: score(images, hits[g], g, NA + EU))
        text = line("~" + key + "|", images[gid], [])
        if text:
            titles[key] = text
    with open(a.out, "w", encoding="utf-8", newline="\n") as f:
        f.write("# Which picture on LaunchBox's Games Database belongs to which PSP game: made by tools/make_covers_index.py\n")
        for text in [lines[k] for k in sorted(lines)] + [titles[k] for k in sorted(titles)]:
            f.write(text + "\n")
    if a.audit:
        json.dump({"matched": audit, "missing": missing}, open(a.audit, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    kinds = {k: sum(1 for t in lines.values() if " %s=" % k in t) for k in "fbsd"}
    print("IDs: %d of %d matched; front/back/spine/disc: %s; titles: %d; %d bytes" % (matched, discs, kinds, len(titles), os.path.getsize(a.out)))


if __name__ == "__main__":
    main()

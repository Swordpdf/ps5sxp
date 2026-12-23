#!/usr/bin/env bash
# Makes the files of a release from the packaged title: tools/make_release.sh. Publishes nothing.
#   <work>/out/PS5SXP-<tag>.zip and PS5SXPInstaller.elf, for a GitHub release with that tag
set -euo pipefail
repo=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)
work=${PS5SXP_WORK:-$HOME/ps5sxp}
tag=$(sed -n 's/^#define PS5SXP_TAG "\(.*\)"$/\1/p' "$repo/overlay/UI/SXUpdate.h")
version=$(sed -n 's/^#define PS5SXP_VERSION "\(.*\)"$/\1/p' "$repo/overlay/UI/SXUpdate.h")
[[ $tag == "sxp-${version//./-}" ]] || { echo "[release] SXUpdate.h: tag $tag, version $version" >&2; exit 1; }
grep -qa "\[boot\] build=$tag" "$work/out/PPSA99403/eboot.bin" || { echo "[release] eboot.bin is another build" >&2; exit 1; }
python3 - "$work/out" "$tag" "$repo" <<'PY'
import os, sys, zipfile
out, tag, repo = sys.argv[1:]
top = "PS5SXP-" + tag
with zipfile.ZipFile(os.path.join(out, top + ".zip"), "w", zipfile.ZIP_DEFLATED) as z:
    for folder in ("PS5SXP", "PS5SXP/games", "PS5SXP/covers", "PS5SXP/lossless"):
        z.mkdir(top + "/" + folder)
    for name in ("README.md", "LICENSE"):
        z.write(os.path.join(repo, name), top + "/" + name)
    for base, folders, files in os.walk(os.path.join(out, "PPSA99403")):
        folders.sort()
        for name in sorted(files):
            path = os.path.join(base, name)
            z.write(path, top + "/" + os.path.relpath(path, out))
PY
cp -- "$work/out/PPSA99403/PS5SXPInstaller.elf" "$work/out/"
(cd "$work/out" && sha256sum "PS5SXP-$tag.zip" PS5SXPInstaller.elf && ls -la "PS5SXP-$tag.zip")

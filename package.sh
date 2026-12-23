#!/usr/bin/env bash
# Makes the title folder: package.sh [work folder]. Called by build.sh.
#   <work>/out/PPSA99403/  eboot.bin, sce_module/libc.prx, sce_sys, assets, licenses
#   <work>/out/PPSA99403.sha256
set -euo pipefail
repo=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
work=${1:-${PS5SXP_WORK:-$HOME/ps5sxp}}
PS5SXP_ENV=$repo/tools/env.sh
. "$repo/tools/env.sh"
src=$work/ppsspp
eboot=$work/link/eboot.bin
[[ -f $eboot ]] || { echo "[package] no $eboot, run build.sh link" >&2; exit 1; }

title=$(python3 - "$repo/sce_sys/param.json" <<'PY'
import json, re, sys
param = json.load(open(sys.argv[1]))
title = param["titleId"]
assert re.fullmatch(r"PPSA\d{5}", title) and re.fullmatch(r"[A-Z]{2}\d{4}-%s_00-[A-Z0-9]{16}" % title, param["contentId"]), "param.json: titleId or contentId"
print(title)
PY
)
grep -q "PS5SXP_TITLE_ID \"$title\"" "$repo/overlay/ps5/PS5Title.h" || { echo "[package] PS5Title.h has another title ID than param.json" >&2; exit 1; }

# The libc module homebrew titles load, from its recorded API surface. The image is checked against PS5_Vulkan's digest.
tools=$work/package-tools
libc_raw=8ee6e124993e1af26420cb455890fd002f5d6c7e78883c860ce45734e7d002bb
mkdir -p "$tools"
g++ -std=c++20 -O2 "$PS5_LIBC_BUILDER/libc_builder.cpp" -o "$tools/libc-builder"
"$tools/libc-builder" "$PS5_LIBC_BUILDER/runtime/api-surface.txt" "$PS5_LIBC_BUILDER/runtime/imports.txt" "$tools/libc.elf" > /dev/null
echo "$libc_raw  $tools/libc.elf" | sha256sum -c --quiet
"$PS5_NATIVE_TOOL" self --sign --in "$tools/libc.elf" --out "$tools/libc.prx" > /dev/null

# The installer. PS5SXP starts it for an update, and it works on its own.
bash "$repo/installer/fetch-deps.sh" > /dev/null
make -s -C "$repo/installer" -j "${JOBS:-12}" ps5 BUILD="$work/installer-build" PS5_PAYLOAD_SDK="$PS5_HELPER_SDK"
bash "$repo/tools/check_firmware.sh" "$work/installer-build/ps5/PS5SXPInstaller.elf"

app=$work/out/$title
rm -rf -- "$app"
mkdir -p "$app/sce_sys" "$app/sce_module" "$app/licenses"
cp -- "$eboot" "$app/eboot.bin"
cp -- "$tools/libc.prx" "$app/sce_module/"
cp -- "$work/installer-build/ps5/PS5SXPInstaller.elf" "$app/"
cp -- "$repo"/sce_sys/{param.json,icon0.png,pic0.dds} "$app/sce_sys/"
# What only other platforms use stays out.
rsync -a --exclude=gamecontrollerdb.txt --exclude=upload --exclude=mime "$src/assets" "$app/"
cp -- "$src/LICENSE.TXT" "$app/licenses/PPSSPP-LICENSE.txt"
cp -- "$repo/LICENSE" "$app/licenses/GPL-3.0.txt"
cp -- "$repo"/licenses/* "$app/licenses/"
"$PS5_NATIVE_TOOL" self --inspect --file "$app/eboot.bin" | grep -i integrity
(cd "$work/out" && find "$title" -type f -print0 | sort -z | xargs -0 sha256sum > "$title.sha256")
echo "[package] $app: $(find "$app" -type f | wc -l) files, $(du -sh "$app" | cut -f1)"

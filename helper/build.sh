#!/usr/bin/env bash
# Builds the helper and writes it as a C array: helper/build.sh <file to write>
set -euo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
PS5SXP_ENV=$here/../tools/env.sh
. "$here/../tools/env.sh"
export LLVM_CONFIG=${LLVM_CONFIG:-/usr/bin/llvm-config-18}
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
"$PS5_HELPER_SDK/bin/prospero-clang" -std=gnu11 -Wall -Wextra -Werror -O2 -o "$tmp/helper.elf" "$here/helper.c"
"$PS5_HELPER_SDK/bin/prospero-strip" "$tmp/helper.elf"
[[ $(grep -aoF 'PS5SXP-ELEVATE-V1 pid=' "$tmp/helper.elf" | wc -l) == 1 ]] || { echo "[helper] the request's marker must be there once" >&2; exit 1; }
bash "$here/../tools/check_firmware.sh" "$tmp/helper.elf"
od -An -v -tu1 -w32 "$tmp/helper.elf" | sed -E 's/ +/ /g; s/^ //; s/ /,/g; s/$/,/' > "$tmp/helper.inc"
# Unchanged: the title isn't compiled again.
cmp -s "$tmp/helper.inc" "$1" || cp "$tmp/helper.inc" "$1"
echo "[helper] $(stat -c %s "$tmp/helper.elf") bytes"

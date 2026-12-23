#!/usr/bin/env bash
# Writes what was changed in PPSSPP's own files to patches/ppsspp-ps5.patch, and checks that it applies to a clean tree.
set -euo pipefail
repo=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)
src=${PS5SXP_WORK:-$HOME/ps5sxp}/ppsspp
mkdir -p "$repo/patches"
git -C "$src" diff --ignore-submodules HEAD > "$repo/patches/ppsspp-ps5.patch"
index=$(mktemp -u)
GIT_INDEX_FILE=$index git -C "$src" read-tree HEAD
GIT_INDEX_FILE=$index git -C "$src" apply --cached --whitespace=nowarn "$repo/patches/ppsspp-ps5.patch"
rm -f "$index"
echo "patches/ppsspp-ps5.patch: $(grep -c '^diff --git' "$repo/patches/ppsspp-ps5.patch") files, applies to $(git -C "$src" describe --tags --always)"

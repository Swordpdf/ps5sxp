#!/usr/bin/env bash
# Makes the PS5 payload SDK that the installer and the helper are built with: tools/make_sdk.sh [folder, ~/ps5sxp/sdk-1442]
# It is release v0.50 with the start-up code (crt/) of a later commit. A payload exits at once on a firmware that this code
# doesn't know: v0.50 knows up to 14.22, the commit up to 14.42. All of the commits after v0.50 are in crt/.
# patches/payload-sdk-crt.patch: since v0.43 every payload searches kernel memory for the IOMMU's data at its start and exits
# when it isn't found. Only a few functions need it and no payload here uses them, so it's looked for when they are called.
#   PS5_SDK_ZIP, PS5_SDK_GIT: the release's zip and a clone, when they are on this PC already (only read)
set -euo pipefail
repo=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)
commit=dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0
release=v0.50
digest=2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2
url=https://github.com/ps5-payload-dev/sdk
to=${1:-${PS5SXP_WORK:-$HOME/ps5sxp}/sdk-1442}
export LLVM_CONFIG=${LLVM_CONFIG:-/usr/bin/llvm-config-18}
[[ ! -e $to ]] || { echo "[sdk] $to is there already" >&2; exit 1; }

tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
zip=${PS5_SDK_ZIP:-$tmp/sdk.zip}
[[ -f $zip ]] || curl -fsSL -o "$zip" "$url/releases/download/$release/ps5-payload-sdk.zip"
echo "$digest  $zip" | sha256sum -c --quiet
git clone -q --no-hardlinks "${PS5_SDK_GIT:-$url}" "$tmp/src"
git -C "$tmp/src" checkout -q --detach "$commit"
if git -C "$tmp/src" diff --name-only "$release" "$commit" | grep -v '^crt/'; then
	echo "[sdk] these changed too, the release's files don't cover them" >&2; exit 1
fi
git -C "$tmp/src" apply "$repo/patches/payload-sdk-crt.patch"
unzip -q "$zip" -d "$tmp/zip"
make -s -C "$tmp/src/crt" crt1.o
cp "$tmp/src/crt/crt1.o" "$tmp/zip/ps5-payload-sdk/target/lib/crt1.o"
printf '%s + crt %s + payload-sdk-crt.patch\n' "$release" "$commit" > "$tmp/zip/ps5-payload-sdk/PS5SXP-SDK.txt"
mkdir -p "$(dirname "$to")"
mv "$tmp/zip/ps5-payload-sdk" "$to"
echo "[sdk] $to: $(cat "$to/PS5SXP-SDK.txt")"

#!/usr/bin/env bash
# Builds PS5SXP. Run in WSL (or Linux):  bash build.sh [sync|configure|compile|link|package|all|host]
# The PPSSPP tree and the build live outside this repository (PS5SXP_WORK, ~/ps5sxp), where the disk is fast.
set -euo pipefail
export PATH=$HOME/.local/bin:$PATH
repo=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
work=${PS5SXP_WORK:-$HOME/ps5sxp}
src=$work/ppsspp
out=$work/build
tag=v2.0.2
step=${1:-all}

sync_tree() {
	if [[ ! -d $src/.git ]]; then
		git clone --depth 1 --branch $tag --recurse-submodules --shallow-submodules https://github.com/hrydgard/ppsspp "$src"
	fi
	if [[ -f $repo/patches/ppsspp-ps5.patch ]] && ! grep -q PLATFORM_PS5 "$src/ppsspp_config.h"; then
		git -C "$src" apply --whitespace=nowarn "$repo/patches/ppsspp-ps5.patch"
	fi
	rsync -rc --out-format='  %n' "$repo/overlay/" "$src/"
	mkdir -p "$work/toolchain"
	rsync -rc --out-format='  toolchain %n' "$repo/tools" "$repo/cmake" "$work/toolchain/"
	chmod +x "$work"/toolchain/tools/ps5-c*
	bash "$repo/helper/build.sh" "$src/ps5/PS5Helper.inc"
}
options=(-DCMAKE_BUILD_TYPE=Release -DUSE_VULKAN_DISPLAY_KHR=ON -DUSING_X11_VULKAN=OFF -DUSE_WAYLAND_WSI=OFF -DUSE_DISCORD=OFF -DUSE_MINIUPNPC=OFF \
		-DUSE_SYSTEM_LIBPNG=OFF -DUSE_CCACHE=OFF -DHEADLESS=OFF -DUNITTEST=OFF -DHTTPS_NOT_AVAILABLE=ON -DUSE_FREETYPE_TEXT=ON)
configure() { cmake -G Ninja -S "$src" -B "$out" -DCMAKE_TOOLCHAIN_FILE="$work/toolchain/cmake/ps5.cmake" "${options[@]}"; }
# The screens for this PC, for tests/shots.sh.
host() {
	cmake -G Ninja -S "$src" -B "$work/host" "${options[@]}" -DCMAKE_{C,CXX}_FLAGS_RELEASE="-O1 -DNDEBUG" -DPS5SXP_HOST=ON
	ninja -C "$work/host" -j "${JOBS:-12}" sxhost
	# PPSSPP's build copies the assets once. The ones in the tree are newer.
	rm -rf "$work/host/assets"
	ln -s "$src/assets" "$work/host/assets"
}
compile() { ninja -C "$out" -j "${JOBS:-12}" ${KEEP_GOING:+-k 0} ppsspp_ui ps5main; }

case $step in
	sync) sync_tree ;;
	configure) sync_tree; configure ;;
	compile) sync_tree; [[ -f $out/build.ninja ]] || configure; compile ;;
	host) sync_tree; host ;;
	link) bash "$repo/link.sh" "$work" ;;
	package) bash "$repo/package.sh" "$work" ;;
	all) sync_tree; [[ -f $out/build.ninja ]] || configure; compile; bash "$repo/link.sh" "$work"; bash "$repo/package.sh" "$work" ;;
	*) echo "unknown step: $step" >&2; exit 2 ;;
esac

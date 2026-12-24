#!/usr/bin/env bash
# Runs the title's screens on this PC (build.sh host first) and saves pictures of them:  tests/shots.sh <folder> [step ...]
# The steps are HostMain.cpp's. 189/190/191/188 are cross/circle/square/triangle, 19-22 the d-pad.
set -euo pipefail
repo=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)
work=${PS5SXP_WORK:-$HOME/ps5sxp}
out=$(mkdir -p "$1" && cd "$1" && pwd); shift
home=${SX_HOME:-$work/shots-home}
if [[ ! -d $home/ppsspp/games ]]; then
	python3 "$repo/tests/make_test_games.py" "$work/ppsspp/pspautotests/demos/${SX_DEMO:-lines.pbp}" "$home/ppsspp/games" "$work/ppsspp/assets/Roboto_Condensed-Bold.ttf"
fi
cd "$out"
XDG_CONFIG_HOME=$home VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json timeout "${SX_TIMEOUT:-55}" \
	"$work/host/sxhost" "$work/ppsspp/assets" "${SX_W:-1920}" "${SX_H:-1080}" "$@" > "$out/host.log" 2>&1 || echo "sxhost: exit $?"
grep "^\[host\]" "$out/host.log"

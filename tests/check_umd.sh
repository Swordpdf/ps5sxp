#!/usr/bin/env bash
# Puts a made-up UMD in and takes it out while the shelf runs, copies it and plays it, and saves pictures:  tests/check_umd.sh <folder>
set -uo pipefail
R=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd); W=${PS5SXP_WORK:-$HOME/ps5sxp}; O=$1; H=$W/umd-homes
rm -rf $H; mkdir -p $H $O
X=189 C=190 SQ=191 DN=20 UP=19 RT=22 PAUSE=4 R3=107
python3 $R/tests/make_test_games.py $W/ppsspp/pspautotests/demos/lines.pbp $H/g $W/ppsspp/assets/Roboto_Condensed-Bold.ttf
P="$H/g/Crystal Hollow.pbp"
mk() { mkdir -p $H/$1/drives/out0 $H/$1/ppsspp; cp -r $H/g $H/$1/ppsspp/games; python3 $R/tests/make_test_umd.py "$P" ${2:-ULUS90042} "${3:-Glass Harbor}" $H/$1/drives/out0/UMD9660.ISO ${4:-24}; }
run() { local n=$1; shift; SX_DRIVES=$H/$n/drives SX_HOME=$H/$n bash $R/tests/shots.sh $O/$n "$@" | sed "s/^/$n: /"; grep "^\[umd\]" $O/$n/host.log | sed "s/^/$n: /"; }
D() { echo $H/$1/drives; }
mk plug; mk copy; mk stop; mk pull; mk play; mk high; mk art UCUS98633 "Ratchet & Clank: Size Matters" 
plugin() { echo "move:$(D $1)/out0:$(D $1)/usb0"; }
plugout() { echo "move:$(D $1)/usb0:$(D $1)/out0"; }
run plug wait:150 $(plugin plug) wait:75 shot:1arrive.png wait:25 shot:2.png wait:80 shot:3.png wait:8 shot:4.png key:$R3 wait:90 shot:5back.png key:$R3 wait:90 key:$RT wait:80 shot:6next.png $(plugout plug) wait:120 shot:7gone.png &
SX_UMD_KBPS=3000 run copy wait:150 $(plugin copy) wait:150 key:$X wait:40 shot:1menu.png key:$DN wait:20 shot:2row.png key:$X wait:150 shot:3copying.png key:$X wait:40 shot:4menu.png key:$C wait:420 shot:5done.png key:$X wait:40 shot:6menu.png key:$X wait:220 shot:7played.png &
SX_UMD_KBPS=2000 run stop wait:150 $(plugin stop) wait:150 key:$X wait:30 key:$DN key:$X wait:100 key:$X wait:30 key:$DN key:$X wait:60 shot:1stopped.png &
SX_UMD_KBPS=2000 run pull wait:150 $(plugin pull) wait:150 key:$X wait:30 key:$DN key:$X wait:100 $(plugout pull) wait:300 shot:1.png &
run play wait:150 $(plugin play) wait:150 key:$X wait:30 key:$X wait:250 shot:1game.png $(plugout play) wait:120 key:$PAUSE wait:60 shot:2pause.png &
mkdir -p $H/high/ppsspp/PSP/SYSTEM; printf "[Graphics]\nInternalResolution = 10\n" > $H/high/ppsspp/PSP/SYSTEM/ppsspp.ini
run high wait:150 $(plugin high) wait:150 key:$X wait:30 key:$X wait:250 shot:1game.png &
run art wait:150 $(plugin art) wait:300 shot:1.png wait:10 shot:2.png &
wait
for n in copy stop pull; do echo "== $n"; ls -la $H/$n/ppsspp/games | grep -i "iso\|part"; done; cmp "$H"/copy/drives/usb0/UMD9660.ISO "$H/copy/ppsspp/games/Glass Harbor [ULUS90042].iso" && echo "copy: identical" || echo "copy: FAILED"
ls "$H"/{stop,pull}/ppsspp/games | grep -q "umdpart\|\.iso" && echo "left over: FAILED" || echo "nothing left over: ok"

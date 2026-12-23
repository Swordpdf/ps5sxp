#!/usr/bin/env bash
# Walks through the title's screens on this PC and saves pictures of them:  tests/check_shots.sh <folder>
set -euo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
work=${PS5SXP_WORK:-$HOME/ps5sxp}
out=$1
homes=$work/shots-homes
rm -rf "$homes"
# ONLY="pages pause" runs just those.
run() { local name=$1; shift; [[ -z ${ONLY:-} || " $ONLY " == *" $name "* ]] || return 0; SX_HOME=$homes/$name bash "$here/shots.sh" "$out/$name" "$@" | sed "s/^/$name: /"; }
UP=19 DOWN=20 LEFT=21 RIGHT=22 X=189 O=190 SQUARE=191 TRIANGLE=188 OPTIONS=197 PAUSE=4 L1=193 R1=192 R3=107
r2="axis:18:1 wait:3 axis:18:0"
L2="axis:17:1 wait:3 axis:17:0" R2=$r2
downs() { for ((i = 0; i < $1; i++)); do printf 'key:%s ' $DOWN; done; }

run shelf wait:200 key:$RIGHT key:$RIGHT wait:80 shot:shelf.png hold:$RIGHT:120 wait:60 shot:end.png hold:$LEFT:120 wait:60 shot:start.png &
run sheet wait:200 key:$SQUARE key:$L1 key:$RIGHT key:$RIGHT key:$RIGHT wait:40 shot:own.png $r2 wait:20 shot:controls.png $r2 wait:20 shot:achievements.png \
	key:$O wait:40 shot:closed.png key:$RIGHT key:$SQUARE wait:40 shot:other-game.png key:$O key:$LEFT wait:40 key:$SQUARE wait:40 shot:own-again.png $(downs 14) wait:40 shot:last-row.png &
run pause wait:200 key:$X wait:200 key:$PAUSE wait:60 shot:pause.png key:$DOWN key:$RIGHT key:$X wait:90 key:$PAUSE wait:40 key:$DOWN key:$X wait:20 shot:replace.png \
	key:$DOWN key:$X wait:90 shot:loaded.png key:$PAUSE wait:40 $(downs 5) key:$X wait:60 shot:more.png key:$PAUSE wait:40 key:$DOWN wait:10 key:$X wait:60 shot:restart.png &
run exit wait:200 key:$RIGHT key:$X wait:200 key:$PAUSE wait:60 $(downs 7) key:$X wait:120 shot:shelf.png key:$TRIANGLE wait:60 shot:files.png key:$PAUSE wait:90 shot:back.png &
# Turning the case: its click to the back and again to the front, the stick to the spine and to the other side, and a move takes it back.
run turn wait:200 key:$RIGHT wait:80 key:$R3 wait:90 shot:back.png key:$R3 wait:90 shot:front.png axis:11:0.8 wait:70 shot:spine.png axis:11:-0.8 wait:70 shot:edge.png \
	axis:11:0 wait:80 key:$R3 wait:60 key:$RIGHT wait:80 shot:moved.png key:$X wait:20 shot:starting.png &
# Triangle puts a row back: for one game to what all games have (4x here), for all games to PPSSPP's default. Square closes the sheet, Options plays.
run reset wait:200 key:$SQUARE key:$R1 $(printf 'key:%s ' $RIGHT $RIGHT $RIGHT $RIGHT) wait:20 key:$L1 key:$RIGHT key:$RIGHT wait:30 shot:changed.png key:$TRIANGLE wait:30 shot:follows.png \
	key:$R1 wait:20 key:$TRIANGLE wait:30 shot:default.png key:$SQUARE wait:40 shot:closed.png key:$OPTIONS wait:200 shot:game.png &
# The five themes, and the file browser in the last one.
run themes wait:200 key:$SQUARE wait:20 $(downs 2) $(for t in purple red green orange; do echo "key:$RIGHT wait:60 shot:$t.png"; done) key:$O wait:60 shot:shelf.png key:$TRIANGLE wait:60 shot:files.png &
# In two groups, so that each run has a few cores.
wait
# The categories, each with its end, and Circle back to the tile it was opened from.
page() { local name=$1; echo "key:$X wait:30 shot:$name.png hold:$DOWN:120 wait:25 shot:$name-end.png key:$O wait:20"; }
run pages wait:200 key:$SQUARE wait:20 shot:home.png $(downs 5) $(page picture) key:$RIGHT $(page textures) key:$DOWN $(page sound) &
run pages2 wait:200 key:$SQUARE wait:20 $(downs 6) $(page speed) key:$DOWN $(page saves) key:$RIGHT $(page console) &
run pages3 wait:200 key:$SQUARE wait:20 $(downs 8) $(page network) key:$RIGHT $(page app) $r2 hold:$DOWN:150 wait:40 shot:controls-end.png &
run onegame wait:200 key:$SQUARE key:$L1 wait:40 shot:home.png $(downs 4) key:$X wait:40 shot:picture.png key:$R1 wait:40 shot:picture-all.png &
run pausepages wait:200 key:$X wait:200 key:$PAUSE wait:60 $r2 $(downs 4) key:$DOWN key:$X wait:40 shot:speed.png key:$DOWN key:$RIGHT wait:20 shot:changed.png key:$O wait:40 shot:up.png &
# R2 searches, Circle shows all again. L2 looks for an update: the release is the test's.
echo '{"tag_name": "sxp-9-0", "assets": [{"name": "PS5SXP-sxp-9-0.zip"}]}' > "$work/release.json"
SX_TEXT=dr run search wait:200 $R2 wait:120 shot:found.png key:$SQUARE wait:40 shot:sheet.png key:$O wait:40 key:$O wait:80 shot:all.png &
SX_TEXT=zzz run nothing wait:200 $R2 wait:120 shot:none.png &
SX_RELEASE=$work/release.json run update wait:200 shot:hint.png $L2 wait:60 shot:row.png key:$X wait:20 shot:armed.png key:$X wait:60 shot:refused.png &
# The highest resolution, one step back from Auto, and a game drawn with it.
run res12 wait:200 key:$SQUARE wait:20 key:$LEFT wait:30 shot:row.png key:$O wait:40 key:$X wait:260 shot:game.png key:$PAUSE wait:60 shot:pause.png &
# The intro (the other runs start without it), and skipped with a button.
SX_INTRO=1 run intro wait:12 $(for ((i = 10; i < 25; i++)); do echo "wait:10 shot:$i.png"; done) &
SX_INTRO=1 run skip wait:50 key:$X $(for ((i = 10; i < 16; i++)); do echo "wait:8 shot:$i.png"; done) &
# The shelf with UMDs: chosen, moved along, turned over, and a game started.
run umd wait:200 key:$SQUARE wait:20 $(downs 3) key:$RIGHT wait:60 shot:sheet.png key:$O wait:80 shot:first.png key:$RIGHT key:$RIGHT wait:90 shot:shelf.png key:$RIGHT wait:12 shot:moving.png wait:60 key:$R3 wait:10 shot:turning.png wait:90 shot:back.png key:$R3 wait:90 key:$X wait:20 shot:starting.png &
mkdir -p "$homes/empty/ppsspp/games"
run empty wait:200 shot:empty.png key:$SQUARE wait:60 shot:settings.png &
SX_W=3840 SX_H=2160 run uhd wait:220 shot:shelf.png key:$SQUARE wait:40 shot:sheet.png &
wait
[[ -z ${ONLY:-} ]] || exit 0
# What was changed for one game is in its file and not in the others'.
grep -q "^InternalResolution = 3" "$homes"/sheet/ppsspp/PSP/SYSTEM/ULUS90002_ppsspp.ini && grep -q "^InternalResolution = 0" "$homes"/sheet/ppsspp/PSP/SYSTEM/ppsspp.ini && echo "per-game settings: ok" || echo "per-game settings: FAILED"

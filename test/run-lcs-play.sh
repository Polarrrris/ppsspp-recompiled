#!/usr/bin/env bash
# Plays LCS through the menus on a private X server by sending keys (Space = Start, Z = Cross), takes screenshots,
# keeps run.log. SECS=200 SHOTS="90 150 195" GE=1|0 ./run-lcs-play.sh
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$here/..
export PPSSPP_RECOMP_PLUGINS=$HOME/r36s/lcs/lcs-recomp/out/x86-plugin/lcs
export RECOMP_GE_ASYNC=${GE:-1}
D=:78
Xvfb $D -screen 0 960x544x24 >/dev/null 2>&1 &
xpid=$!
sleep 1
rm -f "$here"/play-*.png
( DISPLAY=$D timeout "${SECS:-200}" "$root/ppsspp/build-x86-sdl/PPSSPPSDL" --memstick "$here/memstick" --loglevel=${LOGLEVEL:-4} "$HOME/r36s/lcs/iso" > "$here/play.log" 2>&1; echo "exit=$?" >> "$here/play.log" ) &
app=$!
( sleep 40; while kill -0 $app 2>/dev/null; do DISPLAY=$D xdotool key space; sleep 2; DISPLAY=$D xdotool key z; sleep 2; done ) &
keys=$!
( sleep ${ESC_AT:-9999}; DISPLAY=$D xdotool key Escape ) &
t=0
for s in ${SHOTS:-90 150}; do
  sleep $((s - t)); t=$s
  ffmpeg -loglevel error -y -f x11grab -video_size 960x544 -i $D -frames:v 1 "$here/play-$s.png"
done
wait $app 2>/dev/null
kill $keys $xpid 2>/dev/null
tail -2 "$here/play.log"

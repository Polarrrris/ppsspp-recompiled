#!/usr/bin/env bash
# Smoke test on a private X server: runs LCS through PPSSPPSDL + the plugin, takes screenshots, keeps run.log.
#   SHOTS="20 40 60" SECS=70 ./run-lcs-shots.sh
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$here/..
export PPSSPP_RECOMP_PLUGINS=$HOME/r36s/lcs/lcs-recomp/out/x86-plugin/lcs
D=:77
Xvfb $D -screen 0 960x544x24 >/dev/null 2>&1 &
xpid=$!
sleep 1
rm -f "$here"/shot-*.png
( DISPLAY=$D timeout "${SECS:-70}" "$root/ppsspp/build-x86-sdl/PPSSPPSDL" --memstick "$here/memstick" --loglevel=${LOGLEVEL:-4} "$HOME/r36s/lcs/iso" > "$here/run.log" 2>&1; echo "exit=$?" >> "$here/run.log" ) &
t=0
for s in ${SHOTS:-30 60}; do
  sleep $((s - t)); t=$s
  ffmpeg -loglevel error -y -f x11grab -video_size 960x544 -i $D -frames:v 1 "$here/shot-$s.png"
done
wait %2 2>/dev/null; wait $(jobs -p | tail -1) 2>/dev/null
kill $xpid 2>/dev/null
tail -2 "$here/run.log"

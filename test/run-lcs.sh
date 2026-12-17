#!/usr/bin/env bash
# Runs PPSSPPSDL with the LCS recompiled plugin on a virtual display (no window on the real desktop).
#   ./run-lcs.sh            headless Xvfb, log to run.log, stops after SECS (default 60)
#   DISPLAY_REAL=1 ./run-lcs.sh   on the current display
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$here/..
export PPSSPP_RECOMP_PLUGINS=$HOME/r36s/lcs/lcs-recomp/out/x86-plugin/lcs
secs=${SECS:-60}
cmd=("$root/ppsspp/build-x86-sdl/PPSSPPSDL" --memstick "$here/memstick" --loglevel=${LOGLEVEL:-3} "$HOME/r36s/lcs/iso")
if [ -z "${DISPLAY_REAL:-}" ]; then
  exec xvfb-run -a -s "-screen 0 960x544x24" timeout "$secs" "${cmd[@]}" > "$here/run.log" 2>&1
else
  exec timeout "$secs" "${cmd[@]}"
fi

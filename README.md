# recomp-ppsspp-bridge

Statically recompiled PSP games that run **inside PPSSPP**: the app looks and behaves like PPSSPP, with one added
option, *Settings → Recompiled*. Turn it on and a game that has a recompiled version runs it instead of the JIT, and
gets its own settings page (aspect ratio, view distance, …) next to PPSSPP's Graphics/Audio/Controls pages.

```
PPSSPP (fork, branch recomp-frontend)            plugin (one shared library per game)
 UI, kernel, HLE, GPU, audio, input, saves  <──  recompiled game code + PSPRecomp runtime
 CPUCore::RECOMPILED  ── RecompJit ──────────>   recomp_plugin_run()
 Recompiled settings tab  <── settings schema ── recomp_plugin_info()
```

| Where | What |
| --- | --- |
| `ppsspp/` (submodule, `Polarrrris/ppsspp` branch `recomp-frontend`) | The fork: `Core/Recomp/` (plugin ABI, loader, `RecompJit`, per-game settings), `UI/Settings/RecompPage.cpp` |
| `plugins/lcs/` | GTA: Liberty City Stories plugin glue (builds inside the lcs-recomp tree) |
| `patches/psprecomp-hooks.patch` | PSPRecomp framework hooks (storage provider, unknown-PC, missing-import, `runtime_yield`) — applies to lcs-recomp `2d58632` |
| `patches/lcs-plugin-*.patch` | lcs-recomp CMake target `lcs_ppsspp_plugin` and the widescreen setter |
| `docs/recomp-plugins.md` | Plugin ABI, settings schema, how a new game becomes a plugin |
| `test/` | `run-lcs-shots.sh`: smoke test on a private X server |
| `ppgpu/` | **Legacy** host modes (the recomp host owns the loop; PPSSPP as GPU only / as system layer). Superseded by the plugin path; kept until it reaches parity (GE worker thread, R36S) |

## How it works

* `Core/Recomp/RecompJit` is a `MIPSComp::JitInterface` like the IR and native JITs. `MIPSState::RunLoopUntil` calls it,
  so PPSSPP's own loop (CoreTiming, GE, frame end, pause, UI) is untouched. `RunLoopUntil` = `CoreTiming::Advance`, then
  `recomp_plugin_run()` until the plugin hands control back.
* The plugin runs the recompiled code natively. Every kernel call goes back through the host API to PPSSPP's HLE
  (`syscall`), code with no recompiled version (kernel stubs, helper threads) runs on PPSSPP's interpreter
  (`interpret`), and CoreTiming is charged per dispatch (`charge_cycles`). Whenever PPSSPP needs the CPU back
  (downcount, GE list, frame, thread switch) the host call returns `RECOMP_FLAG_YIELD`, the plugin calls
  `psprecomp::runtime_yield()`, the nested native frames unwind and `run()` returns.
* The CPU core is chosen at boot (`System.cpp`, once the DISC_ID is known): global switch on, a plugin lists the ID,
  and the game's own "Use the recompiled version" switch on. Otherwise nothing changes.
* Settings live in `<memstick>/PSP/SYSTEM/recomp/<DISC_ID>.ini`; the plugin reads them through `get_int/get_float/get_bool`
  and is told when they change.

## Build and run (PC)

```sh
git clone --recurse-submodules https://github.com/Polarrrris/recomp-ppsspp-bridge.git
cd recomp-ppsspp-bridge/ppsspp
git checkout recomp-frontend
cmake -S . -B build-x86-sdl -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DUSE_DISCORD=OFF -DUSE_MINIUPNPC=OFF \
  -DUSE_FFMPEG=ON -DUSE_SYSTEM_FFMPEG=ON -DUNITTEST=OFF -DCMAKE_CXX_FLAGS="-isystem $PWD/ext"
ninja -C build-x86-sdl PPSSPPSDL
```

LCS plugin (in an lcs-recomp checkout at `2d58632`):

```sh
git apply recomp-ppsspp-bridge/patches/psprecomp-hooks.patch recomp-ppsspp-bridge/patches/lcs-plugin-*.patch
mkdir -p lcs/plugin && cp recomp-ppsspp-bridge/plugins/lcs/src/*.cpp lcs/plugin/
cmake -S . -B out/x86-plugin -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DPSPRECOMP_BUILD_TESTS=OFF -DLCS_PPSSPP_PLUGIN=ON -DPPSSPP_PLUGIN_ABI_DIR=<recomp-ppsspp-bridge>/ppsspp
ninja -C out/x86-plugin lcs_ppsspp_plugin
```

Drop `liblcs_ppsspp_plugin.so` into `<memstick>/PSP/SYSTEM/recomp/plugins/` (or next to PPSSPP in `recomp-plugins/`, or
point `PPSSPP_RECOMP_PLUGINS` at a directory), turn on *Settings → Recompiled*, start `ULUS10041`.

## Status

Works on PC (Linux x86_64, GL/Vulkan): boots LCS to the intro through the full PPSSPP UI; Recompiled tab, per-game page
and plugin-declared settings render. **Not yet verified:** gameplay/HUD correctness with the aspect and HUD hooks, live
application of changed settings, save states, R36S/aarch64 and Android builds, performance vs the legacy host (the GE
worker thread of `pphle` is not ported). No game data is in this repository.

License: GPL-2.0-or-later (PPSSPP is GPL; PSPRecomp is MIT).

---
## Legacy host modes (`ppgpu/`)

`ppgpu` (PPSSPP as GPU only) and `pphle` (PPSSPP Core as system layer under a recomp-owned loop) are described in
`ppgpu/ppgpu.h` and `ppgpu/pphle.h`. Their build instructions are in git history (README before the plugin path).

# Recompiled plugins

A plugin is a shared library (`.so`/`.dll`) holding one recompiled PSP game. ABI: `ppsspp/Core/Recomp/RecompPluginAbi.h`
(plain C, version `RECOMP_ABI_VERSION` = 1).

## Exports

| Symbol | When |
| --- | --- |
| `const RecompPluginInfo *recomp_plugin_info(void)` | At scan time. Name, DISC_IDs, `map_extra_ram`, `cycles_per_dispatch`, settings schema (JSON) |
| `int recomp_plugin_init(const RecompHostApi *)` | First `RunLoopUntil`: the game is loaded in PPSSPP's memory. Non-zero → PPSSPP falls back to the interpreter |
| `void recomp_plugin_run(void)` | Run guest code from PPSSPP's registers until a host call returns `RECOMP_FLAG_YIELD`/`STOPPED`; store registers (`set_regs`) before returning |
| `void recomp_plugin_settings_changed(void)` | The user changed this game's settings while it runs |
| `void recomp_plugin_shutdown(void)` | Game ends |

Host API highlights: `ram`/`vram` (PPSSPP's memory), `get_regs/set_regs`, `syscall(op, resume_pc)`, `interpret(has_code, …)`,
`charge_cycles`, `get_int/float/bool`, `set_display_aspect`, `set_through_draw_hook` (2D draw remap, e.g. HUD at 4:3).

## Settings schema

```json
{"settings":[
 {"type":"header","label":"Picture"},
 {"key":"aspect","type":"choice","label":"Aspect ratio","default":0,"choices":["16:9","4:3"],"hint":"…"},
 {"key":"hud_fix","type":"bool","label":"Keep HUD shapes","default":true},
 {"key":"view_distance","type":"float","label":"View distance","default":1.0,"min":1.0,"max":4.0,"step":0.25},
 {"key":"steps","type":"int","label":"…","default":1,"min":0,"max":8,"step":1,"units":"x"}
]}
```

`choice` values are indices. PPSSPP builds the controls, saves values per DISC_ID and passes them via `get_*`.

## New game checklist

1. Recompile with PSPRecomp (generated units, same load base as the EBOOT PPSSPP loads); build them `-fPIC`.
2. Glue like `plugins/lcs/src/plugin_ppsspp.cpp`: storage provider = `host->ram/vram`; hooks `missing_import`
   (→ `host->syscall`), `unknown_pc` (→ `host->interpret`), starvation hook (→ `charge_cycles`); yield on flags.
3. Provide whatever the generated code asks its host for (stubs where PPSSPP owns the feature: input, window, menu).
4. Declare the game's options in `settings_json`; read them in `settings_changed`.
5. Calibrate `cycles_per_dispatch`.

## GPU on its own core (set_ge_async)

PPSSPP normally runs display lists on the emulator thread, which on a slow handheld can be half of the
frame time. A plugin may call host->set_ge_async(policy) from init (check struct_size covers it first):
the GE then runs on a worker thread next to the game code, like the real PSP. The host waits for the
worker before any call or event that touches GPU/GE state and whenever the CPU loop is left (frame end,
pause, exit). A game that rewrites a display list right after enqueueing it must pass a policy
(list start address -> nonzero = run that list synchronously); LCS: lists in RAM, and a VRAM list
repeating the previous one. RECOMP_GE_ASYNC=0 turns it off. Measured on an R36S: the game thread was
~50% GPU command processing before; the user found LCS clearly smoother with the worker on.

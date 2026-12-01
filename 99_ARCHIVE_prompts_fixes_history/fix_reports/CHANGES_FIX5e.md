# CHANGES in this zip (Fix 5e: PL heartbeat)

On top of Fix 5d. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `modules/`, `hal/` were NOT changed (the HAL already had `wd_pl_attach` / `wd_pl_toggle`).

## Edited
- `main/hal_glue.c`, `main/hal_glue.h`: new optional channel `pl_heartbeat` (config key `channels.pl_heartbeat`). `glue_open_watchdog` attaches it AFTER `wd_open` (`wd_open` clears the `wd_t`) and also in sim without a watchdog device. It must be an output, otherwise startup is refused. New `glue_pl_toggle`, `glue_pl_present`, `glue_pl_toggles`, `glue_pl_errors`.
- `main/daemon.c`: `if (healthy) { glue_wd_kick(); glue_pl_toggle(); }` at the end of the tick (same place, same rule). Health JSON: `pl_heartbeat`, `pl_heartbeat_toggles`, `pl_heartbeat_errors`. Status fields filled.
- `main/status.h`: `pl_enabled`, `pl_toggles`, `pl_errors`.
- `main/sim/io_map.json`: + `pl_heartbeat` output.
- `main/tests/test_main.c`: +13 checks (`t_heartbeat`), 185 total.
- `main/run_sim.md`, `http/API.md` (health example), `FIX_PROGRESS.md`, `README_START_HERE.md`.

## Rules
- Toggle once per healthy tick, never on an unhealthy tick (any failed read or write), never at shutdown, never by itself.
- A stalled loop (no ticks) leaves the output frozen: the PL failsafe times out, as intended (D-A11).
- A failed toggle write is counted in `pl_errors` only; it does not make the tick unhealthy (it does not matter for the kick, and the PL already reacts to a missing edge).

Run: `cd code/3_DEVICE_board/daemon && make test-all`

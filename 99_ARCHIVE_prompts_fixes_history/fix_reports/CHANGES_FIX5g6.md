# CHANGES in this zip (Fix 5g-6: the rest of the contract-D state shape)

On top of Fix 5g-5. Paths under `code/3_DEVICE_board/daemon/`. **`core/`, `storage/`, `hal/` and `modules/` were NOT changed.** `GET /api/state` now has every key of contract D section D.

## What `/api/state` has now (new in this fix)
- `phase` = `NORMAL|CRITICAL|FALLBACK` (**BREAKING**, see below), `stage`, `cmd_source`, `ts_ist`.
- `fans[16]{id,installed,role,mode,desired,commanded,next_change_s,manual_until}`.
- `pad{on,reason}`, `heater{on}`, `lights{on,mode}`.
- `sensor{temp,rh,valid,age_s,sensors[{name,temp,rh,valid}]}`.
- `net{eth0,ip,gw,dhcp,internet,cloud_ok}` (all null: no network layer in the daemon).
- `buzzer.muted_until`.
All older keys stay (`outputs`, `sensors`, `control`, `masks`, `alarm_summary`, `eff_target_dC`, ...). Full meaning of every field: `http/API.md`, section GET /api/state. State size now about 3.5 kB.

## Files edited
- `main/status.h`, `main/status.c`: new fields and the JSON writer; `phase` names; `ts_ist` via the HAL's `clock_utc_to_ist()`.
- `main/daemon.c`: `fill_status` fills the new fields. New `cycle_next_change_s()` (repeats the arithmetic of `cyc_eval()` in `core.c`: every CYCLE fan starts ON, staggered by its rank among the installed CYCLE fans) and `pad_reason()`. The core's wish is copied before `cmdq_resolve` (`des_fan[]`) so `desired` and `commanded` can differ.
- `main/cmdq.h`, `main/cmdq.c`: `last_src` = source of the last applied command (for `cmd_source`).
- `main/tests/test_main.c`: new `t_state_shape` (35 checks) -> main loop 357. Old tests' JSON buffers 2000/2400 -> 8192 (the state is bigger now). `http/tests/test_http.sh`: +11 -> HTTP 269.
- `http/API.md`, `README_START_HERE.md`, `FIX_PROGRESS.md`, this file.

## BREAKING change
`phase` was `normal|critical|sensor_lost`, now `NORMAL|CRITICAL|FALLBACK` as the contract says (core "sensor lost" = FALLBACK). I found no reader of the old strings outside the daemon's own tests.

## Decisions I took (owner: confirm or change)
1. **`fans[].next_change_s` is only given for installed CYCLE fans in AUTO, phase NORMAL, without the hot override**; else `null`. A TEMP fan changes with the temperature (no honest number), a held fan has no timer, FALLBACK and CRITICAL have no cycle. The number is the arithmetic of the core's cycle code repeated in the daemon (I may not change `core/`). If someone changes `cyc_eval()` in the core, `cycle_next_change_s()` must change with it; the test `shape B/C` runs 650 s + 400 s against the real ticks and will fail if they drift apart. A cleaner way would be for the core to export the next edge: that is a core change, so I did not do it.
2. **`mode` of a fan** = `MANUAL_ON/OFF` when an operator hold (command, with expiry) exists on that fan in MANUAL mode (then `manual_until` = expiry), or when the settings say so (`manual_until` = null: the settings hold has no expiry); else `AUTO`.
3. **`desired` = what the controller wanted before operator holds and safety masks; `commanded` = what was written.** Not installed fans: both false.
4. **`pad.reason` ids** are mine (list in `API.md`). They come from the core's pad state of the last tick plus the safety masks.
5. **`ts_ist` format `YYYY-MM-DD HH:MM:SS`**, IST = UTC+5:30 fixed, `null` while the clock is not trusted. The contract gives no format.
6. **`cmd_source`** = `cloud` / `local` (the engine knows only these two) of the last applied command; `auto` = none since boot. Not saved over a reboot.
7. **`sensor.age_s`** = age of the control sensor (`daemon.json` `control_sensor`); `null` if that sensor is not valid. `sensor.temp/rh` = the control value, `null` when invalid.
8. **`net{}` is an object of nulls**, not `null`, so a reader that does `state.net.ip` does not crash. The cloud agent has to fill it.
9. **`buzzer.muted_until`** is `null` when muted "until the next new alarm" (mute_min 0).

## Tests (all run)
core 92, HAL 11, modules 46 (alarms 13, power 17, feed 16), storage 44, main loop **357** (322 + 35), HTTP **269** (258 + 11), `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, main loop under ASan+UBSan 357/357 no report.
Break tests, all caught, code restored: (1) `next_change_s` 1 s too late -> 2 checks fail; (2) stagger rank ignored -> 2; (3) `desired` = `commanded` -> 1; (4) FALLBACK name lost -> 1; (5) `ts_ist` without +5:30 -> 1; (6) `muted_until` wrong unit -> 1.

Run: `cd code/3_DEVICE_board/daemon && make test-all`

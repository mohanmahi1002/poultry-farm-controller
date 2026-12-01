# FIX PROGRESS — Fix 10 active update

Fix 10 work was performed in a copy of the Fix 9 source. Historical Fix 1–9 records below are retained. `daemon/` is the active daemon tree; `C_daemon/` is archived/read-only.

| Fix 10 phase | Current result | Tests / qualification |
|---|---|---|
| P1 contract-E settings | PARTLY | Supported mapping + stale version, reject/atomic, clamp, applied_version/clamped[] and read-back verified in real agent + daemon sim (57/57); GAS harness 146/146. Unsupported fields remain rejected. |
| P2 HTTP token/source binding | DONE | HTTP 273/273; cloud/HMI/ETH token-derived source, spoof ignored. |
| P3 UART/HMI and ETH_CTRL | PARTLY | UART mock 55/55, real daemon sim 51/51; ETH_CTRL 9/9. Modbus TCP unimplemented; hardware not tested. |
| P4 audit hardening | PARTLY | Deploy safety 5/5; HTTP 273/273; source hardening. ARM cross compile not run (no target compiler/sysroot). |
| P5 FPGA failsafe | PARTLY | Stable heartbeat, hold parameter, estop_ok/alarm_force RTL + BD wiring and testbench. Icarus/Verilator/Vivado/xsim unavailable; physical polarity and pin constraints remain owner tasks. |
| P6 partial review items | PARTLY | See AUDIT_FIX10.md, all 119 IDs retained. |
| P7 browser test | NOT RUN | jsdom test/package supplied; not installed. Static website checks 12/12. |
| P8 runner | DONE | Final `daemon/tests/e2e/run.sh`: 9 suite groups PASS, 0 FAIL, 0 TIMEOUT. |
| P9 single live tree | DONE | Archived C_daemon README retained; build/test docs point to daemon/. |
| P10 documentation | DONE | README, mapping, review matrix, missing features, commissioning/owner list and audit updated. |

# FIX PROGRESS (update this file after every fix)

Rule: one small fix at a time. After each fix: tests re-run, this file updated, new zip made.
Originals are NOT changed: `code/3_DEVICE_board/C_daemon/...` stays as delivered. All fixes are made in the new tree `code/3_DEVICE_board/daemon/`.

| Fix | What | Status |
|---|---|---|
| 1a | One `daemon/` tree + fix `main.mk` lazy-variable bug (D-C5.2) + one command to run all tests | **DONE** |
| 1b | Rewrite `daemon/main/hal_glue.c` for the REAL HAL (D-C5.1) | **DONE** |
| 1c | Real STORAGE is the only build; 3 test inputs moved to the real settings schema; obsolete stubs deleted | **DONE** |
| 2 | Core: 16 fans, per-fan installed/role/mode, stage groups, lead-fan setter, lights by flock day | **DONE** |
| 3 | Settings schema v2 + storage (per-fan block, light program, PUT = merge + required `base_version`) | **DONE** |
| 4 | HTTP server linked to the real engine, contract API | **DONE** |
| 5a | Restore the saved lead fan after reboot | **DONE** |
| 5b | Alarm module wired into the tick: buzzer, alarm relay, ack, events | **DONE** |
| 5c | Power / ATS module wired into the tick: contactors + gen_start (hold outputs), boot sync, staggered restart, 3 alarms, events, status `power` | **DONE** |
| 5d | Feed module wired into the tick: M1/M4 outputs, hopper/pan/overload inputs, blocked on generator / heat / sensor fault, 2 alarms, events, status `feed` | **DONE** |
| 5e | PL heartbeat: toggled once per healthy tick, never otherwise | **DONE** |
| 5f | 27 contract channels in `sim/io_map.json`; 16 fans through the daemon; unused fan channels driven OFF | **DONE** |
| 5g-1 | `mute_alarm` + `mute_min` on `/api/ack` | **DONE** |
| 5g-2 | `sync_clock` | **DONE** |
| 5g-3 | `feed_start` `feed_stop` `reset_feed` | **DONE** |
| 5g-4 | `gen_start` (timed generator TEST RUN, no transfer) + `reset_power` | **DONE** |
| 5g-4b | `gen_stop` | **BLOCKED**: owner question 7 (does the board stop the engine, or has the generator its own AMF controller?). Stays 501 |
| 5g-5 | per-alarm `ack_alarm` + contract-D state keys `alarms[]`, `feed.next_ts`, `board`, `clock` | **DONE** |
| 5g-6 | rest of the contract-D `/api/state` shape: `fans[16]`, `pad`, `heater`, `lights`, `sensor{}`, `stage`, `phase` (upper case), `cmd_source`, `ts_ist`, `net{}`, `buzzer.muted_until` | **DONE** |
| 6a | gap table agent vs contract + open questions (`CHANGES_FIX6b.md`) | **DONE** |
| 6b | agent <-> daemon: `X-Auth-Token`, `?since=&max=`, `seq/oldest_seq/last_seq`, `seq` sent to cloud as `id`; test against the REAL daemon | **DONE** |
| 6c | commands: flat body, 202 + poll `GET /api/command/<id>`, `rejected/expired`, `id` to daemon, kill -9 safe | **DONE** |
| 6d | settings: `GET` version + `PUT` + `base_version`, 409 retry once, 422, `clamped[]` (owner question Q1: default used) | **DONE** |
| 6e1 | agent reads `/api/state`, fills `net{}` + `board.agent` + `board.device_id`, `agent -S` | **DONE** |
| 6e2 | enriched `/api/state` + real sensor telemetry sample in sync; Apps Script persists latest snapshot and exposes it to viewer status | **DONE** |
| 6f | `board` upload | **TODO** |
| 6g | fast `pull` while a command is pending | todo |
| 7 | implement 6e2 state + telemetry sync; persist latest state in Apps Script; second audit and regression repairs | **DONE (software/simulator scope)**; HTTP suite and hardware/live-cloud validation remain open |
| 8 | second handoff audit: remove generated host daemon binary; fix active HAL test warnings; correct HTTP test-count documentation; update current integration/open-item summary | **DONE**; website/backend API, HMI/LAN integration, HTTP full rerun, real-agent full rerun, FPGA/PetaLinux and hardware validation remain open |
| 6-12 | See `review/16_FIX_PLAN.md` | todo |

---
## Fix 1a: DONE

### New folder layout
```
code/3_DEVICE_board/daemon/
  Makefile      <- NEW: `make test-all` runs every suite
  core/         <- from task4_core   (Makefile paths fixed: core.c is now in the same folder)
  hal/          <- from task5_hal    (unchanged files)
  storage/      <- from task6_1_1    (storage.mk: STORAGE_DIR now immediate ":=")
  modules/      <- from TASK7        (Makefile paths fixed; alarms, power, feed)
  main/         <- from task6_1_2    (main.mk fixed, see below)
  http/         <- from 6.2          (copied only; NOT built yet, that is Fix 4)
```

### What was changed (only build files, no C source)
1. `main/main.mk`: `MAIN_DIR`, `CORE_DIR`, `HAL_DIR`, `STUB_DIR`, `STORAGE_MK` are now immediate (`:=`). Before, they were lazy and pointed to the wrong folder after `-include storage.mk` (error I-2 in `review/10_TEST_RESULTS.md`).
2. `main/main.mk`: new switch `USE_REAL`. Default `0` = stub storage + stub HAL (the 64 tests need this). `USE_REAL=1` = real storage + real HAL.
3. `storage/storage.mk`: `STORAGE_DIR` made immediate (same bug type).
4. `core/Makefile` and `modules/Makefile`: paths adjusted to the new folder layout.
5. `daemon/Makefile`: new, one command runs all suites.

### Tests run (all in the new tree)
| Suite | Result |
|---|---|
| core | 50/50 PASS |
| HAL | 10/10 PASS |
| modules (alarms 12, power 14, feed 14) | 40/40 PASS |
| storage (CSV backend) | 25/25 PASS (SQLite scenarios skipped: no `sqlite3.h`) |
| main loop (stubs) | 64/64 PASS, `--sim --selftest` PASS |

Command: `cd code/3_DEVICE_board/daemon` then `make test-all`

### Proof that real storage now resolves
`make -f daemon/main/main.mk USE_REAL=1 sim` (run from `code/3_DEVICE_board`) no longer says "No rule to make target". It now stops only at errors inside `hal_glue.c` (unknown type `hj_t`, `hj_has`, `hj_str`, `io_has_channel`, `vsensor_open`, `mb_poll` arguments, `clock_open`, `wd_open`). That is exactly Fix 1b.

### NOT tested
Real board, ARM cross build, SQLite backend, Vivado, PetaLinux, real Google.

---
## Fix 1b: DONE

### What was changed
1. **`daemon/main/hal_glue.c` rewritten** for the real HAL (only file that includes HAL headers). It now uses:
   `json_load/jget/cfg_*` (config), `io_open/io_find/io_set/io_get/io_all_safe/io_close`, `vsensor_load/vsensor_get/vsensor_free`,
   `mb_load_config/mb_open/mb_poll/mb_sensor_count/mb_sensor_name/mb_close`, `clock_init/clock_update` (+ `clock_ok` field), `wd_open/wd_kick/wd_close`.
2. **Bugs of the old glue fixed on the way:**
   - `mb_open()` was never called (the RS-485 port would never open). Now called, with the RS-485 direction pin (`mb_de_channel`) driven through `io_set`; startup fails with a clear message if that channel is missing or not an output.
   - Real `mb_poll` reads ONE sensor per call; now looped over all configured sensors (max 4).
   - `glue_check_channels` now also checks direction: pad/heater/light/fans must be outputs, sump and heater_hw must be inputs (an `io_set` on an input would fail silently before).
   - Real mode: `io_open(..., NULL)` so every channel uses the backend written in `io_map.json`. Only `io.backend = "sim"` forces simulation.
   - `cfg_check_real` also rejects `TODO...` in the new `clock.i2c_dev`.
3. **New config keys (optional):** `clock.i2c_dev` (default `""` = no RTC, system time only) and `clock.addr` (default `0x68`). Nothing was invented: no RTC path is set for the real board.
4. **`main.mk`:** the HAL is ALWAYS the real one now; `-lm` added; test build defines `GLUE_TEST_HOOKS`. `USE_REAL` now only chooses real or stub STORAGE.
5. **Sim files converted to the real formats:** `daemon/main/sim/` (`io_map.json` with `channels` as an array, `vsensor_ramp.json`, `daemon.json`). In sim, `"init"` on input channels is applied by the glue (real `io.c` ignores it).
6. **Deleted:** `tests/stubs/hal/` (stubs of an imagined HAL) and the old `tests/stubs/sim/`. Part-1 storage stubs remain.
7. **`tests/test_main.c`:** same 64 checks. Fixtures use the real io map format; CSV scripts are converted to the real JSON vsensor format; old stub hooks replaced by `io_find/io_get/io_set`, a `min_epoch` change for the bad-clock test, and `glue_test_fail_writes()` for the write-failure test. The fixture sets `min_epoch = 0` so tests do not depend on the host clock.
8. Docs: `run_sim.md`, `contract_assumptions.md` updated.

### Tests run
| Build | Result |
|---|---|
| `make test-all` (real HAL + stub storage) | core 50, HAL 10, modules 40, storage 25, **main loop 64/64 PASS**, `--sim --selftest` PASS |
| `-Wall -Wextra -Werror` | clean (`hal_glue.c`, main loop) |
| `make -f daemon/main/main.mk USE_REAL=1 sim` (real HAL + real storage) | **builds**, `--sim --selftest` PASS |
| `make -f daemon/main/main.mk USE_REAL=1 test-main` | **61/64**: 3 FAIL, see below |

### The 3 failures with real storage (NOT a HAL problem)
`api: err text lists clamped fields`, `api: invalid settings rejected`, `api: rejected put leaves revision alone`.
Reason: the test sends settings in the OLD stub schema (`{"core":{"target_dC":...}}`), but the real `storage/settings.c` uses its own schema (`target_c`, `critical_c`, in degrees). This is the settings-schema mismatch listed in the review (D-C4.x). It will be solved together with the settings schema v2 (Fix 3). Fix 1c will only adapt these 3 test inputs to the real schema so the real-storage build is fully green.

### NOT tested
Real board, ARM build, real RS-485/Modbus bus (`mb_open` was compiled but not run: no serial device), real GPIO/AXI, real `/dev/watchdog`, real RTC, SQLite, Vivado, PetaLinux, real Google.
Still open (Fix 5): PL heartbeat toggle (`wd_pl_attach/wd_pl_toggle` exist in the HAL but are not used yet), alarms/power/feed not called.

---
## Fix 1c: DONE

### What was changed
1. **3 test inputs in `daemon/main/tests/test_main.c` moved to the real settings schema** (`{"core":{"target_dC":260}}` became `{"target_c":26.0}`, etc.). The meaning of every check is the same:
   - clamp test: `manual_max_s` 99999999 (max 86400) and `sample_interval_s` now `0` (real minimum is 1; the stub minimum was higher), both must be listed as clamped;
   - invalid test: `target_c 30` with `critical_c 25` must be rejected;
   - SIGHUP and good-PUT tests: `target_c` 26.0 / 27.0.
2. **`main.mk`: real storage is always used.** The `USE_REAL` switch is gone. `.DEFAULT_GOAL := sim` added (because `storage.mk` has its own first target).
3. **Deleted `daemon/main/tests/stubs/`** (the old Part-1 stub storage, minijson, stub headers). They used the old settings schema and would no longer pass; the real code and its own 25 storage tests replace them. The untouched originals are still in `code/3_DEVICE_board/C_daemon/task6_1_2_main` if ever needed.
4. Docs: `run_sim.md`, `contract_assumptions.md`; `daemon/Makefile` comment.

### Tests run (everything real: core + real HAL sim backends + real storage)
| Suite | Result |
|---|---|
| core | 50/50 PASS |
| HAL | 10/10 PASS |
| modules (alarms 12, power 14, feed 14) | 40/40 PASS |
| storage (CSV backend) | 25/25 PASS |
| main loop (`test_main`, real HAL + real storage) | **64/64 PASS** |
| `./poultryd --sim --selftest` | PASS |
| compiler flags | `-Wall -Wextra -Werror` clean |

Command: `cd code/3_DEVICE_board/daemon` then `make test-all`

### NOT tested
Real board, ARM build, real RS-485 bus, real GPIO/AXI, real `/dev/watchdog`, real RTC, SQLite backend, Vivado, PetaLinux, real Google.

### Known limits that remain (planned fixes)
- Core handles 8 fans (Fix 2 -> 16, per-fan roles).
- Settings schema v1 has `fan_count` max 8 and no per-fan block (Fix 3).
- HTTP is still `http_stub.c`; `http_server.c` is not linked (Fix 4).
- alarms/power/feed not called; no PL heartbeat (Fix 5).

---
## Fix 2: DONE

### What was changed (core first, then 3 small adapters outside it)
**`daemon/core/core.h`**
1. `CORE_MAX_FANS` 8 -> **16**. New limits: `CORE_MAX_LIGHT_PROG` 24, `CORE_MAX_STAGE_GROUP` 8.
2. New types: `core_fan_ctl_t` (AUTO / MANUAL_ON / MANUAL_OFF), `core_fan_cfg_t {installed, role, ctl, group}`, `core_light_prog_t {from_day, on_min, off_min}`, alias `core_fan_role_t`
   (the old `core_fan_mode_t` is really the ROLE CYCLE/TEMP; name kept so nothing else breaks).
3. `core_settings_t` got three fields **appended at the end**: `use_fan_cfg`, `fan_cfg[16]`, `light_prog_count` + `light_prog[24]`. Old field offsets did not move
   (the storage clamp table uses `offsetof`).
4. `core_state_t`: `mode_applied` removed (nothing else used it), added `plan_sig` and `lead_req`. `core_outputs_t`: added `fans_installed`, `fans_temp`, `fans_cycle`.
5. New functions: `core_settings_expand_fans()`, `core_set_lead_fan()`, `core_get_lead_fan()`.
6. The "FAN MODEL" comment block at the top explains all rules.

**`daemon/core/core.c`** (fan logic rewritten around a per-tick "plan"; pad, heater, sensor, critical, fan-failure code is the same as before)
- Not installed fans are ignored (OFF always, even in CRITICAL). MANUAL fans are held and sit outside all timers and stages. CRITICAL overrides MANUAL.
- CYCLE and TEMP fans run in the same tick (any mix). CYCLE stagger = rank among installed CYCLE fans. TEMP stages only among TEMP + AUTO fans.
- Hot override only on CYCLE + AUTO fans. RH target shift only when at least one TEMP fan is installed.
- Stage groups: fans with the same `group` start and stop together; rotation moves by one stage.
- Lead fan is stored as a SLOT number; the setter works before the first tick and survives a bad-settings episode.
- Lights: flock-day program (`light_prog`), several windows per day allowed; replaces `light[]` when set.
- Validation: zero installed fans, bad role/ctl, group > 8, unsorted or bad light program, `fan_count` > 16 -> `CORE_ERR_SETTINGS`.
- Fail-safe on bad settings: installed fans ON (not a fixed 8).
- **Legacy behaviour is untouched** when `use_fan_cfg` is false (the default): the 50 old scenarios pass with zero edits.

**`daemon/core/tests/test_core.c`**: 42 new scenarios (names listed under "Fix 2" in the table at the bottom of the file). Old 50 not edited.
**`daemon/core/README.md`**: new section "Fix 2".

**Three changes OUTSIDE core (each forced by the new limit of 16, nothing else touched):**
| File | Change | Why |
|---|---|---|
| `daemon/storage/tests/test_storage.c` line 145 | `fan_count == 8` -> `fan_count == CORE_MAX_FANS` | the test sends `fan_count:20` and expects "clamped to the maximum"; the maximum is now 16 |
| `daemon/main/daemon.c` `out_mask()` | pad / heater / light bits moved from 8 / 9 / 10 to **18 / 19 / 20** (bits 0-15 = F01..F16) | old bits 8-10 would collide with fans 9-11 in the log column `outputs_mask`. New bits match contract section B. **Old log rows use the old layout.** |
| `daemon/storage/settings_schema.md` | max 8 -> 16 for `fan_count`, `cycle_hot_fans`, `pad_min_fans`, `heater_max_fans` | doc only; the code reads the limit from `CORE_MAX_FANS` |

### Decisions I took (owner: please confirm or change)
1. **Sensor lost:** every installed AUTO fan, CYCLE and TEMP, follows the fixed fallback pattern (`fb_on` / `fb_off`). MANUAL fans keep their hold. (Master 4.2 only names TEMP fans; master 3 says "fixed safe ventilation pattern". I kept the old, safer behaviour for all.)
2. **No fan installed at all** = invalid settings (alarm + fail-safe), not silence.
3. **Light program before its first row:** the first row applies (chicks keep their light). If `light_prog` is set it replaces the simple windows.
4. **MANUAL beats the CYCLE/TEMP logic but never beats CRITICAL heat** (all installed fans ON). MANUAL fans count as running for the pad airflow rule and the heater fan limit.
5. **`fan_count` = number of slots (channels) the daemon drives.** Installed flags decide which of them take part. Slots above `fan_count` are never driven.

### Tests run (everything real: core + real HAL + real storage)
| Suite | Result |
|---|---|
| core | **92/92 PASS** (50 old + 42 new) |
| core under `-fsanitize=address,undefined` | 92/92 PASS, no report |
| core with `-Wall -Wextra -Wpedantic -Werror` | clean |
| HAL | 10/10 PASS |
| modules (alarms 12, power 14, feed 14) | 40/40 PASS |
| storage (CSV backend) | 25/25 PASS |
| main loop (`test_main`) | 64/64 PASS, `./poultryd --sim --selftest` PASS, `-Werror` clean |
| mutation check | 3 deliberate bugs in `core.c` (MANUAL_OFF treated as ON, stage groups ignored, uninstalled fans forced ON in CRITICAL) were each caught by the new tests; code restored |

Command: `cd code/3_DEVICE_board/daemon` then `make test-all`

### NOT tested
Real board, ARM build, real RS-485 / GPIO / watchdog / RTC, SQLite backend, Vivado, PetaLinux, real Google.
**Not run with 16 fans through the daemon:** the sim `io_map.json` still has 4 fans (the 27 real channels come in Fix 5), so the 16-fan core is tested in the core suite only.

### Known limits that remain (planned fixes)
- **The settings file does not store `fan_cfg` or `light_prog` yet.** Loaded settings have `use_fan_cfg = false`, so the daemon runs in legacy mode (up to 16 fans, one role for all, all AUTO). Per-fan settings arrive with **Fix 3**.
- The daemon does not call `core_set_lead_fan()` after a reboot yet (it saves `lead_fan`, but never restores it). Wire it in Fix 3 or 5 (one line after `state_load`).
- Per-fan `offset_c` and global `start_offset_c` (contract E) are not in the core. Add them with Fix 3 if the owner wants them.
- Fan-failure heuristic unchanged (D-C1.6 is LOW).
- Per-fan manual EXPIRY is still the daemon's job (`cmdq`), which works per output already. HTTP is still `http_stub.c` (Fix 4). alarms/power/feed not called, no PL heartbeat (Fix 5).

---
## Fix 3: DONE

### What was changed
Files changed: `daemon/storage/settings.c`, `settings.h`, `settings_schema.md`, `storage/contract_assumptions.md`, `storage/tests/test_storage.c`. **Outside `storage/` (minimal adapters, listed one by one):**
1. `main/daemon.c`, function `daemon_put_settings`: calls `settings_put(&d->set, ...)` instead of `settings_parse(...)`. A stale base maps to the new `DAEMON_ERR_STALE`; other errors stay `DAEMON_ERR_SETTINGS`. Nothing else in `daemon.c` changed.
2. `main/daemon_api.h`: new `#define DAEMON_ERR_STALE (-6)` (the HTTP layer will answer 409 in Fix 4).
3. `main/tests/test_main.c`: the 4 existing PUT calls now send `base_version` (they would be refused otherwise, by design); 4 new checks added (partial PUT keeps others, stale -> `DAEMON_ERR_STALE`, no base refused, nothing reset).
4. `main/contract_assumptions.md`: one note updated.
`core/` was NOT changed.

### The 5 requested points
1. **Per-fan block + light program stored.** `fans[]{id,installed,role,mode,group,offset_c}` fills `core.fan_cfg[]` and `use_fan_cfg` is always true. `light_prog[]{from_day,on_min,off_min}` (max 24 rows, sorted) fills `core.light_prog[]`. `settings_defaults()` now already has the fan block (4 fans installed, TEMP).
2. **Migration v1 -> v2.** An old file (`fan_count`, `fan_mode`) becomes the fan block with `core_settings_expand_fans()`. v0 -> v1 -> v2 in one load. Counter is kept.
3. **PUT = merge into current settings AND `base_version` required** (both). New function `settings_put()`. Without base: `SET_PUT_NO_BASE`; stale: `SET_PUT_STALE` (-> 409); invalid: `SET_PUT_INVALID` (-> 422). `settings_parse()` stays the FILE reader (defaults + file).
4. **`revision` / `version`: both names work in and out.** New key `schema_version` carries the format number; `version` and `revision` are written with the same counter value and both are accepted (`base_version` too). Legacy files without `schema_version` still use `version` as the schema number. Details in `settings_schema.md` ("Version names").
5. **`clamped` report kept, new rules:** group 0..8 CLAMPED (reported), offset_c -5..5 CLAMPED, light rows clamped; REJECTED: bad role/mode string, wrong type, bad/duplicate/too big id, more than 16 fans, rows not sorted, more than 24 rows, no installed fan. Zero TEMP fans is accepted.

### Decisions I made (owner may change them, see `review/17`, question 4)
- **MANUAL_* fan `mode` is applied on a live change but never restored from the file.** Reason: the file has no expiry; a fan stuck MANUAL_OFF after a reboot would be a "forever manual" (the state store already refuses that). On boot / SIGHUP every fan returns to AUTO and the key is listed in `clamped` as `fans[N].mode`.
- **New fans via `fan_count` growth:** installed when the document has no `fans[]`, NOT installed when it lists its own `fans[]`.
- **`fan_mode` alone** (no `fans[]`) sets the role of every installed fan.
- **`offset_c` is stored and round-trips but the core ignores it** (needs a core change, see below).

### Bug found and fixed on the way
A document with a `fans` ARRAY and no version key was treated as v0 and the v0 migration renamed `fans` to `fan_count` (then failed with "wrong type"). Now only a numeric `fans` is renamed. Covered by the group/offset test.

### Tests run
| Suite | Result |
|---|---|
| core | 92/92 PASS (unchanged) |
| HAL | 10/10 PASS |
| modules (alarms 12, power 14, feed 14) | 40/40 PASS |
| **storage (CSV)** | **44/44 PASS** (25 old + 19 new scenarios) |
| **main loop (`test_main`)** | **68/68 PASS** (64 old + 4 new), `./poultryd --sim --selftest` PASS |
| storage under `-fsanitize=address,undefined` + `-Wpedantic -Werror` | 44/44 PASS, no report |
| mutation check | 10 deliberate bugs in `settings.c` were each caught: PUT ignores stale, PUT merges onto defaults (the old reset bug), no-base accepted, MANUAL restored from file, group not clamped, zero installed allowed, v0 renames `fans` array, legacy not expanded (+2 re-run properly). Code restored. |

One old test input was changed: `settings: newer version refused` used `{"version":2}` as "newer"; schema 2 is current now, so it uses `3` (legacy key and `schema_version`).
New storage scenarios: defaults fan block; 16 fans round trip (memory + disk); 10 of 16 installed (core really drives only 10); zero TEMP fans; zero installed rejected; bad role/mode/id/type rejected; group + offset clamp; light program round trip + rules (core uses it); migration v1 -> v2 and v0 -> v2; version/revision names; MANUAL not restored; file without `fans[]` + `fan_mode` shortcut; partial PUT keeps all fields; no base refused; stale -> STALE; aliases; fans merge by id; fan_count grow/shrink; invalid PUT leaves everything untouched.
Command: `cd code/3_DEVICE_board/daemon` then `make test-all`

### NOT tested
Real board, ARM build, SQLite backend, Vivado, PetaLinux, real Google. **16 fans through the daemon:** the sim `io_map.json` still has 4 fans, so a PUT with `fan_count` above 4 is refused by `glue_check_channels` in `--sim`; 16 fans are tested in storage + core only (the 27 channels come in Fix 5). HTTP is still `http_stub.c`: the real `PUT /api/settings` path (409/422 mapping) is Fix 4.

### Known limits that remain
- **Settings JSON is bigger now** (fans + light_prog). With 16 fans and 24 light rows it is about 5 KB; `SET_MAX_FILE` is 16 KB, fine. Callers that use small buffers must size for it: HTTP (Fix 4) needs a buffer of at least 8 KB for `GET /api/settings`. (`test_main` still uses 1200-byte buffers for a before/after text compare; that is only a compare of the first bytes.)
- `daemon_put_settings` returns the first error text only. `err` carries the clamped / unknown lists after a success (unchanged).
- `core_set_lead_fan()` is still not called after boot (one line after `state_load`; do it in Fix 5).
- Core still has no per-fan `offset_c` and no global `start_offset_c` (contract E). If the owner wants them: core change in a separate fix.
- `cmdq` manual expiry works on outputs; it does not write `fan_cfg[].ctl`. How a per-fan MANUAL hold from the website reaches the core (command queue vs settings `mode`) must be decided in Fix 4/5 (the settings `mode` path exists now but has no expiry and is not restored at boot).
- `http/API.md` still shows the old PUT example (`{"setpoint_c":26.5}` without base). It must be rewritten in Fix 4 (`base_version` required).

---
## Fix 4: DONE

Full list of changes (file by file): `CHANGES_FIX4.md`.

### What was done
1. **One engine header.** `daemon/main/daemon_api.h` only. Deleted: `http/tests/stub/daemon_api.h`, `http/tests/test_http_main.c` (the mock engine), `http/main/http_server.h`, `main/http_stub.c`.
2. **`http_server.c` runs on the real engine** through the ENGINE ADAPTER macros (`daemon_status_json`, `daemon_settings_json`, `daemon_events_json`, `daemon_health_json`, `daemon_put_settings`, `daemon_submit_command`, new `daemon_command_result`). `main.mk` links `http/main/http_server.c` + `http_util.c`.
3. **PUT /api/settings:** OK -> 200 `{ok,version,applied_at,clamped,unknown}`; stale -> **409** `stale_version` (with current `version`); invalid -> **422** `invalid_settings`; no `base_version` -> **422** `base_version_required`.
4. **New endpoints:** `GET /api/state` (alias of status), `GET /api/command/<id>`, `POST /api/ack`. POST /api/command now answers **202** with the contract body.
5. **Tokens -> sources:** `http.token_cloud` -> ONLINE_WEB, `http.token_hmi` -> UART_HMI, `http.token_eth` -> ETH_CTRL, trusted loopback -> LOCAL_AUTO. Duplicate tokens: HTTP does not start (fail closed), control loop runs.
6. **Events:** `ok, epoch, oldest_seq, last_seq`, per event `ts` and `kind`. Cap 200, default 100.
7. **Health:** added `tick_age_ms, boot_count, clock_ok, settings_version`. **State:** added `ts, settings_version, target_c`.
8. **Errors** are `{ok:false,error:<snake_case>,msg}` everywhere (contract A).
9. **Command tracking.** Commands get a numeric tag; the engine remembers the result of the last 32 (`daemon_command_result`), so `GET /api/command/<id>` says queued / applied (+`applied_at`) / rejected / expired. Same `id` twice is never run twice.
10. **Per-fan AUTO:** new engine command `CMD_CLEAR_OUTPUT` (release one output; last one back to AUTO mode). Needed for `set_fan_mode ... AUTO`.

### Bug found on the way (real)
`daemon_run` only called `http_service()` when the LISTENING socket was readable. A connection whose bytes arrived a moment after `accept()` was never read and was dropped after 5 s (curl got an empty reply). Fixed: the loop now wakes every 10 ms (`DAEMON_HTTP_POLL_MS`) and always calls `http_service()`. The old mock harness hid this because it had its own 10 ms loop.

### Changes OUTSIDE `http/` and `main.mk` (minimal adapters, one by one)
| File | Change |
|---|---|
| `main/daemon_api.h` | `CMD_CLEAR_OUTPUT`; `daemon_cmd_t.tag`; `daemon_command_result()` + `DAEMON_CMD_*`; `http_auth_t`, `http_set_auth()` |
| `main/cmdq.c/.h` | result ring (32), `CMD_CLEAR_OUTPUT` (validate / precedence / apply), `apply_one` returns applied/dropped |
| `main/daemon.c` | events JSON, health JSON, `daemon_command_result`, `<data_dir>/log_epoch`, event `kind` map, `daemon_run` polling (bug above) |
| `main/daemon.h` | `DAEMON_HTTP_POLL_MS` |
| `main/status.c` | 3 added keys |
| `main/hal_glue.c/.h` | read `http.token*`, `http.trust_loopback` into `daemon_cfg_t.http_auth` |
| `main/main.c` | `http_set_auth()` after `http_start()`; on failure HTTP is closed |
| `main/tests/test_main.c` | 18 new checks (`t_fix4`) |
| `main/main.mk`, `Makefile` | link real HTTP; `make test-all` now includes `test-http` |
| `http/deploy/daemon.json.template` | `http` block (only that block) |
`core/` and `storage/` were NOT changed.

### Tests run
| Suite | Result |
|---|---|
| core | 92/92 |
| HAL | 10/10 |
| modules | 40/40 (12+14+14) |
| storage (CSV) | 44/44 |
| main loop `test_main` | **86/86** (68 old + 18 new), `--sim --selftest` PASS |
| **HTTP vs real `poultryd --sim`** (`http/tests/test_http.sh`) | **170/170** |
| HTTP suite with ASan+UBSan build | 170/170 (an ASan abort would fail a test; UBSan messages go to the daemon's stderr, which the test does not keep) |
| flags | `-Wall -Wextra -Werror` clean |
| API.md examples | replayed by hand on port 8080: work |
The HTTP suite covers: auth (3 tokens, trusted loopback, wrong token, duplicate tokens), source names, precedence 409, per-fan AUTO, duplicate ids, 501 list, all 400 cases, 503 queue full (40 quick commands), settings (no base / stale / clamp / invalid / merge keeps fields / legacy `version`), events fields and caps, epoch (restart keeps it, wiped log changes it), size limits, 20 rapid + 20 concurrent, stalled clients, and that the engine loop had 0 late ticks afterwards.

### NOT tested / not done
- Real board, ARM build (`make -f daemon/main/main.mk CC=arm-linux-gnueabihf-gcc` should work, never run), real sockets on the board, SQLite backend, Vivado, PetaLinux, real Google.
- `DAEMON_CMD_DROPPED` (command refused at apply time) is not reachable through the public API; the code path is untested.
- **`http/Makefile` (6.2 cross build / dist tarball) is NOT adapted** to this tree; header comment says so. `update.sh` expects `"version"` in health to equal the installed release; `DAEMON_VERSION` is a fixed string `0.1.0` (deploy fix).
- `deploy/daemon.json.template`: only the `http` block matches what `poultryd` reads; the other blocks are still the 6.2 guess (the real keys are in `main/sim/daemon.json` / `hal_glue.c cfg_load`).
- `/api/state` is **not** the full contract-D shape (no power, feed, net, board, per-fan role/next_change_s).
- Command ids are remembered **in memory** (64); lost on daemon restart.

### Decisions I took (owner: confirm or change)
1. HMI and ETH tokens share the engine rank LOCAL (engine has 4 ranks, adding more would change `storage/daemon_types.h`). Trusted loopback = LOCAL rank, named `LOCAL_AUTO` as in the contract (existing rule kept; the contract text "loopback without token is read-only" is NOT what 6.2 does).
2. A token that is sent must match, even when no token is configured (wrong token is always 401; before, it fell through to loopback trust).
3. `hold:true` is refused: manual never lasts forever (rule kept from the engine and state store).
4. `ack_alarm` with a single alarm id is refused (400); acking "all" for one would hide other alarms. Per-alarm ack comes with the alarm engine (Fix 5).
5. `epoch` is kept by the engine in `<data_dir>/log_epoch` (the logstore has none): epoch +1 when the log's last seq is lower than the last seq seen before. A storage-level epoch would be cleaner (storage change, listed, not done).
6. Duplicate `id` returns 202 with `"duplicate":true` and the current state (also when the first one was rejected: read `state`).

---
## Fix 5a: DONE (one line + test)
- `main/daemon.c`: after `core_state_init`, `core_set_lead_fan(&d->cs, d->st.lead_fan)`; `persist()` now saves with `core_get_lead_fan()` instead of reading `cs.rot` directly. Before, the lead fan was saved but every reboot restarted at slot 0.
- `main/tests/test_main.c`: new `t_lead_fan` (2 checks): state with lead fan 2, reboot, tick, shutdown, state still says 2. Checked that it FAILS when the fix line is removed.
- Tests: core 92, HAL 10, modules 40, storage 44, main loop **88** (86 + 2), HTTP 170, all PASS, `-Werror` clean.
- Not tested: real board.

---
## Fix 5b: DONE (alarm module wired)

### What was done
- New `main/alarm_wire.c/.h`: maps core alarm bits 0..5 to `modules/alarms.c` channels and holds the alarm config. `main.mk` now builds `modules/alarms.c` and `alarm_wire.c` into `poultryd`.
- `daemon.c` tick: after the core, `aw_tick()` runs with the tick's alarm flags and the ack request; then `glue_write_alarm()` drives the buzzer and alarm relay. A failed write marks the tick unhealthy (like every other output). `ALARM_ON / ALARM_OFF / ALARM_ACK` events now come from the module (one RAISED per activation) instead of raw flag changes. The old `acked` mask is gone; `alarms.unacked` in the status comes from the module.
- `hal_glue.c/.h`: new channels `buzzer` and `alarm_relay` (config `channels.buzzer`, `channels.alarm_relay`), `glue_write_alarm()`. **Sim: optional** (driven only if the io map has them). **Real mode: required**, startup refuses if missing (no silent alarm). Logical true = alarm asserted; polarity belongs to `active_low` in `io_map.json`.
- `status`: new `buzzer{on,muted}` and `alarm_relay` (also in `/api/state`). `sim/io_map.json` got both channels.
- `CMD_ACK_ALARMS` (HTTP `ack_alarm` / `/api/ack`) now acknowledges through the module.

### Decisions I took (owner: confirm or change)
1. CRITICAL: critical_heat, sensor_lost, bad_settings. WARNING: fan_fail_suspect, sump_low, heater_hw_fault.
2. No extra delay (the core already debounces), auto-clear (not latching).
3. Buzzer 1 s on / 1 s off (critical), 1 s on / 5 s off (warning). The engine ticks once per second, so a faster pattern could not be shown.
4. Alarm relay follows CRITICAL alarms only; ack does not change it. Mute is not wired yet (5g).

### Tests run
core 92, HAL 10, modules 40, storage 44, **main loop 101** (88 + 13 new `t_alarm_wire`), HTTP 170, all PASS, `-Werror` clean. Two mutations (ack not passed to the module; relay never driven) were each caught.
New checks: quiet while healthy; sensor lost -> active + unacked; CRITICAL drives the relay (status and the real io channel); buzzer beeps 1 s on / 1 s off; exactly one ALARM_ON; ack accepted, buzzer silent, nothing unacked, relay unchanged, one ALARM_ACK; WARNING beeps but does not drive the relay; alarm clears by itself with ALARM_OFF.

### NOT tested / open
Real board and real buzzer/relay wiring (pins are `TODO_USER`); mute (needs 5g); per-alarm ack (module acks all); `alarms[]` list of contract D (id, level, since, text) not in the state yet; alarm ack state is not saved over a reboot.

---
## Fix 5c: DONE (power / ATS wired)

### What was done
- **HAL `hold` option** (`hal/io.c`): an output with `"hold":true` in `io_map.json` is never driven to a "safe" level on open, `io_all_safe` or `io_close`. Reason: the shared contract says EB / GEN contactor are **HOLD, never force OFF**. Without this, every daemon restart (and every `glue_safe` after a failed write, and shutdown) would have opened a contactor.
- New `main/power_wire.c/.h` around `modules/power.c`. Channels (names in `daemon.json` `channels.*`): outputs `eb_contactor gen_contactor gen_start` (all must be `hold:true`), inputs `eb_sense gen_sense`. **All 5 present = power control ON; none = OFF (status says `power.enabled:false`, nothing changes); 1-4 present = startup refused.**
- `daemon.c` tick order: read -> **power tick (before and independent of the core)** -> core -> manual/safety resolve -> staggered-restart gate on the fan/pad/heater/light outputs -> write outputs -> write contactors + gen_start -> power alarm bits -> alarm module (5b) -> events -> status.
- **Boot sync:** on the first tick the held contactor outputs are read back. EB closed -> GRID, already confirmed; GEN closed -> resume **ON_GEN** (the GEN contactor is not touched, EB is not closed); both closed -> both opened + FAULT; both open -> normal cold start (dead time, then close EB). The module would otherwise have started in GRID and closed EB onto a closed GEN.
- **Staggered restart ("gate")**: starts when a source change begins (OPEN_EB / OPEN_GEN / BREAK / CLOSE_* / FAULT), ends when every allowed load is back. While on: fans only if their load is enabled (load k = fans k and k+8), pad / heater / light OFF. Fans are dropped in the same tick the ATS enters a switching state, so they are off before a contactor moves. **A normal daemon restart or a grid blip never gates anything.**
- Alarms: bits 6..8 -> `gen_start_fail` (CRITICAL, = GEN_LOCKOUT), `ats_fault` (CRITICAL, = FAULT), `grid_fail` (WARNING, grid bad longer than the debounce). Go through the 5b alarm module (buzzer, relay, ack, events).
- Events: `POWER_STATE "A -> B"`, `POWER_FAULT`, `POWER_INTERLOCK`, `POWER_GEN_START` / `POWER_GEN_STOP`, `POWER_BOOT_SYNC` (kind `power` in the events feed). Log sample `outputs_mask` now also carries contract bits 16 ALARM_RELAY, 17 BUZZER, 23 GEN_START, 25 EB, 26 GEN_CONTACTOR.
- Status / `/api/state`: `power{enabled,source(EB|GEN|NONE),state,fault,grid_ok,gen_ok,eb_closed,gen_closed,gen_start,load_mask,restart_gate,last_transfer_ts}`.

### Decisions I took (owner: confirm or change). None came from the owner.
1. **No contactor aux feedback** (contract B has only `EB_SENSE`/`GEN_SENSE`): `use_feedback=false`, a contactor counts as moved after 1 s travel. If real aux contacts exist, add 2 inputs and set `use_feedback`.
2. `EB_SENSE` = grid voltage OK **upstream of the EB contactor** (otherwise opening EB would make the grid look dead). `GEN_SENSE` = generator voltage OK. Polarity via `active_low`.
3. Times: grid bad 10 s -> start generator; start timeout 30 s, 3 attempts, 10 s pause; generator stable 30 s; generator lost 5 s; dead time 3 s; grid back 60 s; cooldown 120 s; **lockout retries by itself every 5 min** (no reset command until 5g).
4. All 8 loads may run on the generator (`gen_load_mask=0xFF`); stagger 5 s settle + 3 s per load. Pad / heater / light are only held off during the restart, not on the generator.
5. Load k = fans k and k+8 (F01+F09, F02+F10 ...).
6. A failed input read keeps the last good value and makes the tick unhealthy (no transfer on one bad read).
7. `gen_stop` (separate output in contract B) is not driven: `gen_start` is a level run request. Depends on open question 7 (AMF or board starts the engine).
8. If `gen_start` was ON at a restart while on grid, the request drops (generator stops, restarts after the debounce if the grid is still bad).

### Tests run
core 92, HAL 11 (+1 `io_hold`), modules 40, storage 49 as printed, **main loop 131** (101 + 30 new `t_power`), HTTP 170, selftest PASS, all `-Wall -Wextra -Werror` clean.
New scenarios (all in `--sim` style on a fake clock): A normal start, EB never glitches; B grid fail -> generator -> stabilise -> OPEN_EB -> BREAK -> CLOSE_GEN -> ON_GEN in order, **GRID and GEN never closed together** (checked every second), fans all OFF while contactors move, staggered return one fan per second, grid_fail alarm, events, JSON block; C grid back -> EB -> cooldown -> generator off, alarm cleared; D generator never starts -> 3 attempts -> LOCKOUT + CRITICAL alarm + relay, EB never opened, fans never gated, self-recovers when grid returns; E restart while on generator -> resumes ON_GEN, GEN stays closed, EB stays open, shutdown does not move contactors; F both closed at boot -> both opened + FAULT; G cold start waits the dead time; H startup refused for 1-of-5 channels and for a contactor without `hold`; I no power channels = disabled.
Six deliberate breaks, each caught: no gate (3 checks), boot dead-time not waived (1), no boot sync (4), contactors never written (13), `io_all_safe` ignoring hold (1), gate not applied in the switching tick (1).
A real bug was found by the tests while writing this: after a restart the module's own interlock would have **opened the closed contactor for 3 s** ("boot counts as just opened"). Fixed in `pw_boot_sync`.

### NOT tested / open
Real board, real contactors, real sense wiring (pins are `TODO_USER`); the `hold` option on real sysfs / AXI hardware (only the fake sysfs tree and sim were tested; AXI path is by reading the code); contactor aux feedback; `reset_power`, `gen_start` / `gen_stop` commands (5g, still 501); power counters / `last_transfer_ts` are not saved over a reboot (storage is frozen); `power` events are not yet sent to the website; **hardware EB/GEN interlock is still mandatory and is not replaced by this** (review D-C3.4); the FPGA failsafe must HOLD EB/GEN/gen_start (D-A9, Fix 10); heartbeat (5e).

---
## Fix 5d: DONE (feed wired)

Full list of files: `CHANGES_FIX5d.md`.

### What was done
- New `main/feed_wire.c/.h` around `modules/feed.c`. Channels (names in `daemon.json` `channels.*`): outputs `feed_m1 feed_m4`, inputs `hopper_high hopper_low eol_pan feed_overload` (names from contract B). **All 6 present = feed control ON; none = OFF (status `feed.enabled:false`); 1-5 present = startup refused.** M1/M4 must NOT be `hold` (startup refused if they are): a stop, a crash, a failed write or `io_all_safe` turns them OFF.
- Tick: feed runs right after the power step and before the core, independent of the core (a core error does not start or stop it). Motors are written only if the fan/pad/heater/light write worked; after a failed write `glue_safe` leaves them OFF.
- Blocked (motors stop at once, no new start) while: the ATS is not in plain GRID (grid lost, generator, source change) or the staggered restart runs (`pw_feed_blocked`); the control temperature is at or above the core critical temperature (+2.0 C hysteresis); hopper/pan sensor fault (invalid read, or HIGH and LOW both active).
- Alarms (through the 5b alarm module: buzzer, ack, events): bit 9 `feed_fail` (WARNING, = module ALARM after 2 failed cycles), bit 10 `feed_sensor` (WARNING, only after 10 s). Neither drives the alarm relay.
- Events (kind `feed`): `FEED_START` (attempt n), `FEED_STOP` (reason, or "stopped at once: blocked"), `FEED_END`, `FEED_RETRY`, `FEED_ALARM`, `FEED_RESET`, `FEED_BLOCKED`, `FEED_SENSOR`.
- Status / `/api/state`: `feed{enabled,state,last_start_ts,last_stop_reason,m1,m4,hopper_high,hopper_low,pan_full,overload,blocked_by,sensor_fault,in_window,starts_last_hour,failed_cycles}`. Log `outputs_mask` bits 21 FEED_M1, 22 FEED_M4.

### Decisions I took (owner: confirm or change). None came from the owner (open question 8: feed chain, motors 2/3, sensors).
1. **All timings are invented defaults:** M4 first, M1 after 5 s; M1 stops first, M4 runs on 10 s (3 s when the end pan is full); a cycle may run 10 min, then it counts as failed; retry once after 60 s; each motor OFF 10 s before a start; max 12 starts per hour; no start in the first 10 s after boot.
2. **No schedule window:** it feeds whenever the hopper is LOW (the settings file has no feed block and storage is frozen), so the clock is not needed.
3. **Heat block = core critical temperature**, no new setting. A lost control temperature does NOT block feeding (the birds still have to eat).
4. **One overload input for both motors** (contract B has only FEED_OVERLOAD). An unreadable overload input counts as TRIPPED (fail safe). No run-feedback input exists, so `use_run_fb=false`.
5. **The feed ALARM is latched** (module rule). The `reset_feed` command is Fix 5g (still 501), so until then only a daemon restart clears it (feed state is not saved).
6. **Blocked while the ATS is in any state but GRID**, also during the short grid-fail debounce: without grid there is no power for the motors anyway.
7. A failed input read of the feed sensors makes the tick unhealthy (same rule as sump and heater_hw): the watchdog is not kicked. This is consistent with the existing code but strict: a loose hopper-sensor wire on real hardware would stop the kick if the read itself errors (a plain open wire is a wrong LEVEL, not a read error).

### Tests run
core 92, HAL 11, modules 40, storage 44, **main loop 172** (131 + 41 new `t_feed`), HTTP 170, selftest PASS, `-Wall -Wextra -Werror` clean, main loop also under `-fsanitize=address,undefined`: 172/172, no report.
New scenarios (fake clock, `--sim` style): A idle + JSON block; B full cycle (no start in the first 10 s after boot, M4 first / M1 +5 s, M1 never without M4, hopper HIGH: M1 off first, M4 runs on ~10 s, events once each, last stop reason, second cycle, **failed output write -> motors OFF**, resumes, shutdown -> OFF); C end pan full (short run-on, no new start while full); D overload (both motors off at once, retry pause, second failure -> ALARM, `feed_fail` alarm, buzzer yes / relay no, latched); D2 hopper never HIGH (10 min limit, retry once, then ALARM); E critical heat mid-cycle (stop at once, blocked, no start); F **grid fails mid-cycle -> motors off within 3 s, never on during GEN_START / OPEN_EB / BREAK / ON_GEN / restart, resumes on grid**; G hopper sensor fault (blocked, alarm only after 10 s, clears); H startup refused (1 of 6 channels, `hold` on a motor, sensor as output); I no feed channels = disabled.
Seven deliberate breaks, each caught: M1 and M4 start together; no generator/ATS block; feed alarms not passed on; heat block never triggers; overload ignored; motors never written; feed block ignores the restart gate. Code restored byte for byte.

### NOT tested / open
Real board, real motors, real sensor wiring (pins are `TODO_USER`); feed on real sysfs / AXI hardware; a failed `io_get` on a feed input (the sim backend never fails a read, so that path is by reading the code); `next_ts` of contract D (not in the state); feed counters (starts per hour, last start) are **not saved over a reboot** (storage is frozen; the boot rule "no start in the first 10 s" and the empty start list apply after every restart); `reset_feed`, `feed_start`, `feed_stop` commands (5g, still 501); feed schedule / meals in the settings (owner question 10); motors 2 and 3 of the chain; `feed` events are not yet sent to the website.

## Fix 5e: DONE (PL heartbeat)

Full list of files: `CHANGES_FIX5e.md`.

### What was done
- Optional output channel `pl_heartbeat` (`channels.pl_heartbeat`). Present: `wd_pl_attach` after `wd_open`, and `wd_pl_toggle` once per healthy tick, in the same line as `glue_wd_kick`. Absent: no heartbeat. Configured as an input: startup refused.
- `/api/health`: `pl_heartbeat`, `pl_heartbeat_toggles`, `pl_heartbeat_errors` (the snapshot is taken before the kick/toggle of its own tick, so it lags one tick, same as `watchdog_kicks`).
- Sim io map has the channel. Nothing else changed in behaviour.

### Decisions I took (owner: confirm or change)
1. **Optional, also in real mode.** The review (D-C5.5) wants it mandatory when the Task 2 failsafe is installed. A missing channel in real mode is NOT refused (boards without the PL failsafe exist). With the failsafe in the PL, the channel MUST be in the real `io_map.json`, otherwise the failsafe trips every 10 s. Say if you want it mandatory in real mode (3 lines, like buzzer).
2. A late tick (over `DAEMON_LATE_MS`) still toggles once when healthy: the loop is alive, no catch-up burst.
3. A failed toggle write is counted, not treated as an unhealthy tick.
4. Not `hold`: a stop or `io_all_safe` puts it at its safe level and it stops toggling (failsafe then engages after the PL timeout, which is the wanted result of a stopped daemon).

### Tests run
core 92, HAL 11, modules 40, storage 44, **main loop 185** (172 + 13 new `t_heartbeat`), HTTP 170, `--sim --selftest --config daemon/main/sim/daemon.json` PASS, `-Wall -Wextra -Werror` clean, main loop also under ASan+UBSan: 185/185.
New checks: A no channel = off; B one toggle per tick and the level really alternates, toggles == ticks == kicks, health JSON; C write failure -> no toggle and no kick, resumes; D stalled loop -> output frozen, one late tick toggles once; E shutdown toggles nothing; F channel as input -> refused.
Two deliberate breaks, each caught: toggle on every tick (2 checks fail); never toggle (7 fail). Code restored.

### NOT tested / open
Real board, real AXI GPIO bit and its address (`TODO_USER`), the real PL failsafe reacting to the edges (hardware, Fix 10), toggle rate on real timing (>= 1 Hz, contract needs <= 2 s).

---
## Fix 5f: DONE (27 channels, 16 fans)

Full list of files: `CHANGES_FIX5f.md`.

### What was done
- `main/sim/io_map.json` carries the 27 output signals and 8 inputs of contract B (names as the daemon reads them), plus `pl_heartbeat` and `heater_hw_ok`. A PUT with `fan_count` up to 16 now works in `--sim` (state `outputs.fans` has 16 entries, 17 is clamped to 16, `fan17` is a 400).
- **Bug found by the new test and fixed** in `glue_write`: fan channels above `fan_count` were never written, so `fan5..fan8` (failsafe ON) stayed ON with 4 fans configured. They are now driven OFF each tick.
- `glue_check_channels` unchanged. No change in `core/`, `storage/`, `modules/`, `hal/`.

### Decisions I took (owner: confirm or change)
1. Kept the daemon's names (`pad_pump`, not contract A's `pad`). See `CHANGES_FIX5f.md` for the one-line config to use `pad`.
2. Sim failsafe levels: fans 1-8 ON, 9-16 OFF (contract default pattern). `buzzer`/`alarm_relay` kept OFF in the sim although contract B says ON: owner decision still open (`review/17` item 3).
3. `gen_stop` and `estop_ok` are in the map but **not used by any code yet**.

### Tests run
core 92, HAL 11, modules 40, storage 44, **main loop 201** (185 + 16 `t_channels27`), **HTTP 185** (170 + 15), `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, main loop under ASan+UBSan 201/201. Break test: without the `glue_write` fix, `27ch B` fails.

### NOT tested / open
Real board, real pins and AXI addresses (`TODO_USER`), whether the real relay board has 16 fan channels (owner item 9), `gen_stop` / `estop_ok` behaviour (not implemented), real failsafe levels on the PL.

---
## Fix 5g-1: DONE (mute_alarm + mute_min)

Full list of files: `CHANGES_FIX5g1.md`.

### What was done
- `mute_alarm` command (`value` = minutes 0..1440, optional) works. `POST /api/ack` with `mute_min` now mutes too (before: answered `"mute":"not_implemented"`).
- The alarm module already had mute; the daemon tick passed a fixed `false`. Now it passes the queued request. No change in `modules/`, `core/`, `storage/`, `hal/`.

### Decisions I took (owner: confirm or change)
1. Mute = silent until a NEW alarm; with minutes N also re-sounds after N min while a CRITICAL is unacked. Relay never changed.
2. Limit 1440 min (my choice). 3. Not saved over a reboot. 4. One global timeout (last request wins).

### Tests run
core 92, HAL 11, modules 40, storage 44, **main 213** (201 + 12), **HTTP 197**, `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, ASan+UBSan 213/213. Two deliberate breaks, both caught; code restored.

### NOT tested / open
Real buzzer on a real board; mute from the website (the website does not send `mute_alarm` yet, Fix 7+); a new alarm un-muting through the HTTP path (covered by the alarm module's own tests only).

---
## Fix 5g-2: DONE (sync_clock)

Full list of files: `CHANGES_FIX5g2.md`.

### What was done
- `sync_clock` command works: `value` = UTC epoch seconds (2025..2099). Sets the system time and, if an RTC is configured, the RTC. Runs in the next tick; events `CLOCK_SYNC`, `CLOCK_SYNC_SIM`, `CLOCK_SYNC_FAIL`.
- **In `--sim` the host clock is never changed.** The command is accepted and then reported `rejected` with a message (so nobody thinks the time was set).
- A failed set (for example the daemon is not root) is reported `rejected` and logged. No change in `modules/`, `core/`, `storage/`, `hal/`.

### Decisions I took (owner: confirm or change)
1. Any authenticated source may sync. 2. No step limit (only 2025..2099). 3. Durations use the monotonic clock, so a jump does not disturb alarms / power / feed timers; flock age, light program, override expiry and log times follow the new time. 4. Failure is visible by polling the command id, not as an error at submit time.

### Tests run
core 92, HAL 11, modules 40, storage 44, **main 232** (213 + 19), **HTTP 210** (197 + 13), `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, ASan+UBSan 232/232. Two deliberate breaks, both caught; code restored.

### NOT tested / open
Real `clock_settime` as root on the board; the real DS3231 write over I2C (`rtc_write` is covered by the HAL tests only, not through the daemon); what the flock age does after a large backward jump on a running batch (the existing held-age rule applies; not tested here); the website / agent does not send `sync_clock` yet (Fix 6+); the `clock{synced,source,offset_s}` status keys.

---
## Fix 5g-3: DONE (feed_start, feed_stop, reset_feed)

Full list of files: `CHANGES_FIX5g3.md`.

### What was done
- `feed_start`: one operator start attempt; **every safety block and gate still applies**. A refused start is reported (`rejected` + reason, event `FEED_START_REFUSED`) and is never kept waiting.
- `feed_stop`: both motors OFF in the next tick, no automatic feeding for `duration_s` (default / cap = manual-command limits). `feed_start` ends the hold early. Stop wins over start.
- `reset_feed`: clears the feed ALARM.
- **`modules/feed.c` was changed (2 lines + 2 input fields + 1 block bit)**, listed in `CHANGES_FIX5g3.md`; its tests were extended. `core/`, `storage/`, `hal/` unchanged.

### Decisions I took (owner: confirm or change)
1. feed_stop is a hard stop (M1 and M4 together) + timed hold, not the gentle "M4 runs on" sequence. 2. Hold limits = manual-command limits. 3. Any source may start / stop / reset. 4. One attempt per start, no waiting. 5. Hold not saved over a reboot.

### Tests run
core 92, HAL 11, modules 42, storage 44, **main 261** (232 + 29), **HTTP 226** (210 + 16), `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, ASan+UBSan 261/261. Three deliberate breaks, all caught; code restored.

### NOT tested / open
Real motors and real hopper / pan sensors (pins are `TODO_USER`); the hold is not visible as a remaining time in the status (only `blocked_by:"manual"`); a start that is blocked only by the feeding schedule window (no window is configured by default, covered by the module test); feed counters and the hold are not saved over a reboot; the website does not send these commands yet; owner question 10 (feed schedule / meals) is still open.

---
## Fix 5g-4: DONE (gen_start, reset_power; gen_stop stays 501)

Full list of files: `CHANGES_FIX5g4.md`.

### What was done
- `gen_start` = **generator TEST RUN**. The run request (`gen_start` output) goes ON for `duration_s` seconds (0 = 600 s, capped at `manual_max_s`) and drops by itself. Only accepted while the ATS is in `GRID` / `GRID_FAIL_DEBOUNCE`. **No contactor moves, no transfer.** Refused (reported `rejected` + reason, event `POWER_REQUEST_REFUSED`) in every other state, and in `GEN_LOCKOUT` / `FAULT` (reset first).
- `reset_power` clears `FAULT` / `GEN_LOCKOUT` through the module's own reset edge (the module then goes through BREAK / a new start attempt, break-before-make and interlock unchanged). Refused when there is nothing to reset.
- `gen_stop` is **not wired** (still 501, with the reason in the message). Open owner question 7 was not answered, so nothing was guessed: `gen_start` stops by itself, so no stop command is needed for it.
- `modules/power.c`: **3 lines** (new input `manual_start`, used only in the `GRID` and `GRID_FAIL_DEBOUNCE` cases). `core/`, `storage/`, `hal/` unchanged.
- Status `power.gen_test_left_s` (seconds left of a test run, 0 = none). Events `POWER_GEN_TEST`, `POWER_RESET_CMD`, `POWER_REQUEST_REFUSED`.

### Decisions I took (owner: confirm or change)
1. **gen_start is a test run, not a forced transfer.** A command that moves the shed onto the generator from the website would be a much bigger risk. If you want a forced transfer, say so: it is a separate, deliberate step.
2. Default 600 s, cap = manual limit (default 14400 s = 4 h). Runs on the monotonic clock (a `sync_clock` jump does not change it). Not saved over a reboot (after a restart the run request drops, existing rule from 5c).
3. A real grid failure during the test: the ATS takes over the normal way and **the test ends** (it does not come back when the grid returns).
4. Any authenticated source may call both (the contract only says the UI must ask for confirmation for `gen_start` / `gen_stop`; that is a website job, Fix 8).
5. `gen_start` and `reset_power` in the same tick: the reset runs first, but `gen_start` still sees the old state (LOCKOUT / FAULT) and is refused. Send them one after the other.

### Tests run
core 92, HAL 11, modules **45** (alarms 12, power 17, feed 16), storage 44, **main loop 291** (261 + 30 new `t_power_cmd`), **HTTP 243** (226 + 17), `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, main loop under ASan+UBSan 291/291 with no report.
New main-loop scenarios: A no ATS channels = refused; B test run on grid (run request ON, EB closed / GEN open all the time, fans untouched, status time left, stops by itself, GEN_START + GEN_STOP events once, default 600 s, cap 14400 s, reset on a healthy ATS refused); C real grid failure in a long test (normal transfer, never paralleled, test over, gen_start in ON_GEN refused, after the grid returns the generator stops and the old test does not come back); D generator dead -> LOCKOUT, EB never opened, gen_start refused, reset_power starts new attempts, repaired generator takes the load; E FAULT at boot -> gen_start refused, reset_power passes through BREAK with both contactors open, EB closes, alarm clears, 120 s cooldown, GRID. New module scenarios: test run on grid, grid failure during a test run, manual_start ignored in LOCKOUT.
Five deliberate breaks, each caught: test not cleared when the ATS leaves grid (2 checks); gen_start accepted in any state (3); reset never reaches the module (6); default duration 6 s (1); module honours `manual_start` in LOCKOUT (1 module scenario). Code restored byte for byte.

### NOT tested / open
Real generator, real contactors, real sense wiring (pins are `TODO_USER`); a real generator controller reacting to the run request; **`gen_stop`** (blocked, owner question 7); **after a FAULT reset the module always runs its normal 120 s COOLDOWN with the run request ON** (existing power.c rule: BREAK / CLOSE_EB / COOLDOWN always ask for the generator because it cannot know the generator was idle; the run is unloaded and EB is closed, so it is safe, but it is a 2-minute start request you did not ask for: tell me if you want it removed, that is a `modules/` change); `reset_power` cannot prove a stuck contactor is free (no aux feedback, check it physically); a test run is not saved over a reboot; the website does not send these commands yet (Fix 8) and the confirm dialog is a website job.

---
## Fix 5g-5: DONE (per-alarm ack + contract-D state keys)

Full list of files: `CHANGES_FIX5g5.md`.

### What was done
- `ack_alarm {value:"<id>"}` and `POST /api/ack {alarm:"<id>"}` acknowledge ONE alarm (id = a name of the state's `alarms[]`). `"all"` / no value still acks all. Unknown id = 400 `invalid_command`. A known id that is not active or already acked is accepted, then **refused** (`rejected` + event `ALARM_ACK_REFUSED` with the reason); never kept waiting. The buzzer keeps sounding while another CRITICAL is unacked; the relay is never changed by ack.
- `modules/alarms.c`: **1 new input field `ack_mask` + 2 lines** (per-channel ack in the tick it is set). Everything else in the module is unchanged. `core/`, `storage/`, `hal/` unchanged.
- State keys (contract D): `alarms[]{id,level,state,since,acked,text}`, `feed.next_ts`, `board{device_id,firmware,daemon,agent,uptime_s,free_mem_kb,boot_count}`, `clock{ok,synced,source,offset_s}`.
- **BREAKING:** the key `alarms` is now the list; the old object `{active,unacked,mask}` is `alarm_summary`. Nothing outside the daemon's own tests read the old object.

### Decisions I took (owner: confirm or change)
1. `alarms[]` = what the alarm module has active (an alarm still in its delay is not listed). `since` = last ALARM_ON epoch (not saved over a reboot).
2. Single-alarm ack of something not ackable is refused, not "applied".
3. `clock.synced` = HAL `clock_ok`; `source` = `rtc|system|unsynced` (no NTP knowledge in the daemon); `offset_s` = system minus RTC, `null` without RTC.
4. `board.device_id` / `board.firmware` come from optional `daemon.json` `board.*` (`null` if empty, nothing invented); `board.agent` is `null` (the agent adds its own).
5. `feed.next_ts` only during the retry pause, else `null` (no feed schedule, owner question 10).

### Tests run
core 92, HAL 11, modules **46** (alarms 13, power 17, feed 16), storage 44, **main loop 322** (291 + 31 new `t_alarm_ack`), **HTTP 258** (243 - 2 replaced + 17), `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, main loop under ASan+UBSan 322/322 no report. Five deliberate breaks, each caught; code restored.
New main-loop scenarios: two alarms active (CRITICAL + WARNING), `alarms[]` fields; ack one (WARNING): CRITICAL stays unacked and the buzzer keeps going, one ALARM_ACK; ack again / ack an inactive alarm: DROPPED + ALARM_ACK_REFUSED; two bits in one mask: BADARG; ack the CRITICAL + mute: silent, relay unchanged; cleared alarm leaves `alarms[]`; ack-all + one id in the same tick: one ALARM_ACK each; `clock`, `board` (with and without config), `feed.next_ts` (null idle, number in RETRY_WAIT).

### NOT tested / open
Real board (`/proc/meminfo`, real RTC read, real buzzer); `clock.source` with a real DS3231 (only the "no RTC" branch is in a test; the RTC branch is by reading the code and the HAL tests); `alarms[].since` after a reboot (not saved); the website / agent / HMI do not send per-alarm ack yet (Step 6+); alarm texts are English only; `net`, per-fan `role/installed/next_change_s`, `pad{}`, `lights{}`, `sensor{}`, `stage`, `cmd_source`, `ts_ist` of contract D are still missing (Fix 5g-6); `gen_stop` still 501 (owner question 7).

---
## Fix 5g-6: DONE (rest of the contract-D state shape)

Full list of files: `CHANGES_FIX5g6.md`. `core/`, `storage/`, `hal/`, `modules/` unchanged.

### What was done
`GET /api/state` has every key of contract D now: `fans[16]{id,installed,role,mode,desired,commanded,next_change_s,manual_until}`, `pad{on,reason}`, `heater{on}`, `lights{on,mode}`, `sensor{temp,rh,valid,age_s,sensors[]}`, `stage`, `phase`, `cmd_source`, `ts_ist`, `net{}`, `buzzer.muted_until` (on top of the 5g-5 keys). Older keys stay. Meaning of each field: `http/API.md`.
**BREAKING:** `phase` is `NORMAL|CRITICAL|FALLBACK` now (was `normal|critical|sensor_lost`); nothing outside the daemon's tests read it.

### Decisions I took (owner: confirm or change)
1. `fans[].next_change_s` only for installed CYCLE fans in AUTO, phase NORMAL, no hot override; else `null`. The number repeats the core's cycle arithmetic inside the daemon (I may not change `core/`); the tests check it against real ticks. If `cyc_eval()` in the core ever changes, `cycle_next_change_s()` in `daemon.c` must change too. Cleaner: let the core export the next edge (a core change: owner decision).
2. `mode` MANUAL_ON/OFF from an operator hold (with `manual_until`) or from the settings (`manual_until` null).
3. `desired` = core wish, `commanded` = written after holds and safety masks.
4. `pad.reason` ids are mine (list in `API.md`).
5. `ts_ist` = `YYYY-MM-DD HH:MM:SS` in IST (UTC+5:30), null while the clock is not trusted.
6. `cmd_source` = `cloud|local|auto` (auto = none since boot, not saved).
7. `net{}` = object of nulls (the agent fills it). `board.agent` is also null (agent fills it).

### Tests run
core 92, HAL 11, modules 46, storage 44, **main loop 357** (322 + 35 new `t_state_shape`), **HTTP 269** (258 + 11), `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, main loop under ASan+UBSan 357/357 no report. Six deliberate breaks, each caught; code restored.
New scenarios: 16 fans with ids/roles/modes; TEMP fans null timer and `stage` = fans on; settings-made roles and MANUAL_ON; `next_change_s` verified against real ticks for 650 s + 400 s (CYCLE fans, stagger, TEMP fan and held fan changing the ranks); operator hold gives MANUAL_OFF + `manual_until` + `desired` true / `commanded` false; pad `no_demand`, `manual_on`, `sump_low`, `hot` (reason always agrees with the output); lights hold; sensor dropout gives FALLBACK + nulls; mute with `muted_until` (10 min and until-next-alarm); `ts_ist` +5:30; `net` all null; same keys over HTTP.

### NOT tested / open
Real board; `pad.reason` values `dry`, `pulse_on`, `pulse_off`, `waiting_for_airflow` (code written, no scenario drives them); `sensor.age_s` with a real Modbus sensor (only the sim sensor); `ts_ist` when the clock is not trusted (null, by reading the code); the website / agent / HMI do not read the new keys yet (Step 6+); `net` and `board.agent` are filled by nobody yet; `gen_stop` still 501 (owner question 7).

---
## Fix 6a + 6b: DONE (agent to the contract, first group)

Full list + the gap table (G1..G16) + open questions: `CHANGES_FIX6b.md`. Only `D_cloud_agent/` changed; `daemon/` NOT changed.

### What was done
- **6a**: the real agent is `D_cloud_agent/agent/agent.c` (plain C). Table of 16 differences to the contract written; open questions Q1-Q3 asked (defaults used, nothing blocked).
- **6b**: the agent talks to the daemon with `X-Auth-Token`, `GET /api/events?since=&max=` (batch cap 200), reads `epoch / oldest_seq / last_seq / events[].seq`, and uploads each event to the cloud with `seq` renamed to `id` (what `code.gs` expects). `agent_it.py` mock daemon moved to contract C; new `agent_real_it.py` runs the agent against the REAL `poultryd --sim`.

### Decisions I took (owner: confirm or change)
1. Cloud `id` = daemon `seq` (no change in `code.gs`).
2. `batch_max` above 200 in `agent.conf` is cut to 200 (the daemon cap).
3. Commands and settings still use the OLD shapes until 6c / 6d (the agent is only half-contract now: events yes, commands no).

### Tests run
agent_it 33/33, **agent_real_it 12/12 (real daemon)**, `daemon make test-all` PASS (269 HTTP, 357 main, ...), `-Werror` clean. Two deliberate breaks caught; code restored.

### NOT tested / open
Real board / BusyBox wget (D-D4); real Google; commands, settings, state, board, fast pull (6c-6g); `kill -9` against the real daemon (6c); `telemetry` still decimation-only (real telemetry comes with 6e).

---
## Fix 6c: DONE (agent commands to the contract)

Full list: `CHANGES_FIX6c.md`. Only `D_cloud_agent/` changed; `daemon/` NOT changed.

### What was done
Flat command body (cloud names mapped: `args.alarm`/`args.minutes` -> `value`, `feed_request` -> `feed_start`), `202 queued` then poll `GET /api/command/<id>` up to 10 s, `applied / rejected / expired / unknown` reported with `applied_at` and `msg`; a still-queued command is picked up by polling in later cycles; state ring `done=2` saved right after the 202 so a kill -9 never causes a second execution.

### Decisions I took (owner: confirm or change)
1. Poll window 10 s; slower results are reported on a later sync (fast pull = 6g).
2. Daemon unreachable at POST = reported failed.
3. `expired` goes to the cloud as `ok:false, state:"expired"` (code.gs shows `rejected` until Step 7).
4. `by` / `ttl_s` are not sent to the daemon.

### Tests run
agent_it **46/46**, **agent_real_it 22/22 (real daemon, 3 runs)**, `daemon make test-all` PASS, `-Werror` clean. Two deliberate breaks caught; code restored.

### NOT tested / open
Real board, BusyBox wget, real Google; settings / state / board / fast pull (6d-6g); the exact kill -9 instant between sending the POST and reading the 202 against the real daemon; `gen_start` / `feed_*` through the agent.

---
## Fix 6d: DONE (agent settings to the contract)

Full list: `CHANGES_FIX6d.md`. Only `D_cloud_agent/` changed; `daemon/` NOT changed.

### What was done
Cloud setting `{id:"S<n>", name, value}` -> `GET /api/settings` (read `version`) -> `PUT {"base_version":V, key:value}` (daemon merges). `200` applied (+ `applied_at`, `clamped` in the message), `422` rejected with the daemon text, `409` read again and retry ONCE. Accepted names: flat schema keys that exist in the daemon document (same JSON type), `fans.<1..16>.<field>`, 10 contract-E aliases with identical units. Counters, arrays, unknown names, wrong types are refused by the agent (no PUT). Id saved before the first request; a lost PUT is reported `unknown` and never replayed.

### Decisions I took (owner: confirm or change). Q1 unanswered, default used
1. One `{name,value}` = one PUT. 2. Strict value types. 3. Only 10 aliases with identical units (no unit conversion invented). 4. One retry after a 409. 5. `fans.N.mode MANUAL_*` follows the daemon's rule (live, no expiry, not restored at boot).

### Tests run
agent_it **64/64** (46 + 18), **agent_real_it 35/35 (real daemon, 5 runs)** including a real 409 forced through a proxy, `daemon make test-all` PASS (core 92, HAL 11, modules 46, storage 44, main 357, HTTP 269), `-Werror` clean. Three deliberate breaks caught; code restored.
Also fixed (test only): the 6c check `C9 has one applied_at` was flaky (3 of 4 runs failed on the untouched 6c zip): both legal kill -9 outcomes (applied or `unknown`) are accepted now.

### NOT tested / open
Real board, BusyBox wget, real Google; the website / `code.gs` do not send settings in this form yet (Steps 7-8); names needing unit conversion (`cycle.x_on_min`, hours-based lights) are refused; whole-document `settings_put` is Step 7; state / board / fast pull (6e-6g).

---
## Fix 6e1: DONE (agent fills net{} and board.agent)

Full list: `CHANGES_FIX6e1.md`. Only `D_cloud_agent/` changed; `daemon/` and `code.gs` NOT changed. The sync body is NOT changed yet (that is 6e2).

### What was done
`agent -S` reads the daemon state and prints it with `net{eth0,ip,gw,dhcp,internet,cloud_ok}` read from `/sys`, `/proc/net/route`, the kernel address, `/etc/network/interfaces` or a running DHCP client, and an optional TCP probe; `board.agent` and `board.device_id` filled. Unknown = `null`. Everything else passes through unchanged. Over 20 KB or not a JSON object = nothing is produced.

### Decisions I took (owner: confirm or change)
1. `eth0` = `"UP"`/`"DOWN"`. 2. **`net.internet` stays `null` until `internet_probe=ip:port` is set in `agent.conf`** (no invented address). 3. `board.device_id` filled as well. 4. `cloud_ok` describes the previous sync. 5. A state over 20 KB is dropped, not cut.

### Tests run
agent_it **111/111** (64 + 47), **agent_real_it 42/42** (real daemon), `daemon make test-all` PASS, `-Werror` clean, 5 deliberate breaks caught. `agent_it.py` now builds the agent itself (a stale binary hid the first round of break tests).

### NOT tested / open
Real board, BusyBox, `systemd-networkd` (dhcp null there), real internet probe, real Google. Upload = 6e2.

---
## Historical prompt for Fix 6e (completed in Fix 7; retained for traceability)

> Read `FIX_PROGRESS.md` (Fix 6a-6d, "NOT tested / open"), `CHANGES_FIX6b.md` (G9, G12), `docs/02_CANONICAL_SHARED_CONTRACT.md` sections D and F (`status`, `sync`), `daemon/http/API.md` (`GET /api/state`, `/api/health`), `D_cloud_agent/agent/agent.c` (`cycle`), `code.gs` (`hSync_`, what it stores as the last state and its size limits).
> This historical prompt was completed by Fix 7. `code.gs` was extended with a validated latest-state persistence contract and the telemetry sample cursor was separated from event IDs.
> Tests: extend `agent_it.py` (mock daemon `GET /api/state`, mock cloud checks the state key and size) and `agent_real_it.py` (real daemon: the uploaded state has all contract-D keys, `net` and `board.agent` filled by the agent). PASS/FAIL printed; `cd daemon && make test-all` must still PASS. Do not change `daemon/`.

---
## Fix 6f: Full handoff audit and verification repairs

Full change report: `CHANGES_FIX6f.md`. Base archive: `POULTRY_AI_HANDOFF_fix6e1.zip`. Existing project files and features were preserved.

### What changed
- `daemon/http/main/http_server.c`: replaced the `snprintf` copy of the HTTP method with a bounds-checked `memcpy`; this fixes GCC `-Wrestrict` under the project's `-Werror` build.
- `daemon/http/tests/test_http.sh`: cleanup now kills each `setsid` process group, not just the launcher PID, preventing orphan daemons from contaminating later runs. The eight-stalled-client test now waits 1.0 s for the accept loop before asserting table saturation.
- `E_hmi_lan/tools/selftest.py`: HMI/LAN tests allocate free loopback ports and pass them to all child programs, instead of assuming 8080/8081/1502 are available.
- `README_START_HERE.md`: corrected the top-level handoff status and clearly lists remaining work.

### Tests
- Core 92/92; HAL 11/11; modules 46/46; storage 44/44; daemon main loop 357/357; simulator self-test PASS.
- Cloud harness 65/65; agent mock integration 111/111; agent against real simulator daemon 42/42.
- UART HMI 50/50; LAN HTTP/Modbus 74/74.
- Website and Apps Script JavaScript syntax checks PASS; Python `compileall` PASS.
- HTTP integration: first full run reached 267/269 due to a timing-sensitive accept-loop race; after increasing the wait to 1.0 s, repeat run passed 269/269. A later aggregate `make test-all` attempt exceeded the 300-second execution window while running the long HTTP suite; each component suite was therefore verified individually, and aggregate completion is not claimed.

### Still open (not hidden or guessed)
- Fix 6e2: state is enriched by `agent -S`, but periodic sync does not yet upload it and `code.gs` does not persist a `req.state` snapshot. This requires a defined cloud state retention/read contract and integration tests.
- `gen_stop` remains 501 pending the owner's physical generator-stop semantics and safety decision.
- Real board, FPGA, PetaLinux, and live Google deployment tests are outside this container. Simulator tests are not hardware safety certification.


---
## Fix 7: Cloud state upload, telemetry samples, and second audit pass

Full change report: `CHANGES_FIX7.md`. Base: `POULTRY_AI_HANDOFF_FIXED_COMPLETE.zip` (Fix 6f delivery). All original files and prior reports are retained.

### Implemented
- `D_cloud_agent/agent/agent.c`: every sync now makes a best-effort `GET /api/state`, enriches the daemon document with `net{}` and `board.agent` / `board.device_id`, and includes the resulting JSON object as `state` in the cloud request. It extracts `sensor.temp`, `sensor.rh`, `sensor.valid` into a real telemetry sample. A failed or invalid state read does not block event store-and-forward.
- `code.gs`: `hSync_` accepts and validates the state object (20 KiB maximum, device identity must match), writes the latest snapshot to a singleton `device_state` sheet, and viewer `status` returns the latest stored snapshot. The snapshot tab is created by `setup()` and is intentionally excluded from monthly archival.
- `code.gs`: telemetry samples have a separate `last_sample_id` cursor so timestamp-based sample IDs do not collide with daemon event sequence IDs. Event acknowledgements remain independent.
- `agent_it.py` and `agent_real_it.py`: added mock and real daemon simulator coverage for state upload, sensor sample extraction, timestamp-ID deduplication, and graceful operation when `/api/state` returns HTTP 500.
- `agent_it.py` / `agent_real_it.py`: test listeners now choose free ports dynamically.
- `daemon/http/tests/test_http.sh`: fills in the missing fifth test port, allocates five loopback ports dynamically by default, and cleans up both process IDs and process groups on exit.
- Updated cloud README and top-level handoff status. No hardware pin, relay behavior, generator stop behavior, or safety interlock was changed.

### Verification (this pass)
| Suite | Result |
|---|---:|
| Apps Script mock (`gas_harness.js`) | **71 passed, 0 failed** |
| Cloud agent vs mock daemon/cloud (`agent_it.py`) | **115 passed, 0 failed** |
| Cloud agent vs real `poultryd --sim` (`agent_real_it.py`) | **44 passed, 0 failed** |
| Core | **92 passed, 0 failed** |
| HAL | **11 passed, 0 failed** |
| Modules (alarms + power + feed) | **46 passed, 0 failed** |
| Storage (CSV build) | **44 passed, 0 failed**; SQLite-specific scenarios skipped because this suite build did not enable `HAVE_SQLITE3` |
| Daemon main loop | **357 passed, 0 failed**; simulator self-test PASS |
| UART HMI | **50 passed, 0 failed** |
| LAN HTTP/Modbus | **74 passed, 0 failed** |
| Daemon HTTP API integration | **269 passed, 0 failed** on the pre-dynamic-port version of the same test harness. Dynamic-port and cleanup changes passed shell syntax and port-allocation checks; full repeat is being run separately. |
| Python compileall / C agent `-Werror` build / Apps Script JS syntax | **PASS** |

The top-level daemon `make test-all` was attempted and exceeded the 300-second command window during its long HTTP suite. This is a runtime limit, not a recorded test assertion failure. All non-HTTP daemon suites passed in that run; the HTTP suite passed independently as noted above. Do not represent the aggregate command as completed.

### Still open / not claimed
- `gen_stop` remains HTTP 501 pending the owner's physical generator-stop semantics and safety decision.
- `6f` board upload, `6g` fast pull, and later review-plan items remain in the progress table.
- Real MYIR hardware, GPIO/AXI, relay polarity, watchdog/RTC, physical failsafe, Vivado timing/bitstream, PetaLinux target image, BusyBox wget, and live Google Apps Script / Sheets / MailApp deployment remain unverified.
- The `device_state` sheet stores only the latest snapshot; historical telemetry samples are in the telemetry tab. Apps Script viewer `status` includes the latest parsed snapshot.
- These tests establish software/simulator behavior only, not livestock life-safety certification.


## Fix 8 audit (2026-11-22)

- Removed only the generated host `daemon/poultryd` x86-64 executable from the handoff package; source, tests, fixtures, and historical source trees were retained.
- Fixed two `-Wmisleading-indentation` warnings in the active consolidated `daemon/hal/hal_test.c`. The active HAL test harness now compiles with `-std=c11 -Wall -Wextra -Wpedantic -Werror` and passes 11/11. The historical `C_daemon/task5_hal/hal_test.c` snapshot was intentionally left unchanged.
- Updated `daemon/http/API.md`: 269 is the earlier complete fixed-port HTTP run; the latest dynamic-port run is still incomplete and is not marked passed.
- Re-ran: core 92, HAL 11, modules 46, storage 44 (CSV; SQLite-specific tests skipped), daemon main 357, simulator self-test, Apps Script mock 71, cloud-agent mock 117, HMI UART 50, LAN/Modbus 74.
- The real cloud-agent + real daemon simulator integration did not complete within the execution window in this audit. Its earlier 44/44 Fix 7 result remains historical, not a fresh pass.
- Verified source mismatch remains: Apps Script does not expose the website's settings/command-status/alarms/logs/board actions; website code remains unmodified and defaults to mock mode; HMI/LAN tests are against a mock, not the active daemon.


---
## Fix 9 master-prompt implementation (2026-11-22)

See `AUDIT_FIX9.md` for the complete 119-item review ledger, 26 connection rows, exact test results and owner blockers. Fix 9 advances W1–W9 source work but is not a full end-to-end or hardware completion. W1 mock harness: 146/146; W2 agent mock: 119/119; daemon core/HAL/modules/storage/main: 92/92, 11/11, 46/46, 50/50, 357/357; website static: 12/12; ETH_CTRL loopback: 9/9. The latest agent-real and full HTTP integration reruns did not complete in the current execution session. Full cloud-to-daemon settings translation remains explicitly rejected by the agent until implemented. FPGA/PetaLinux/ARM/live Google/browser/hardware tests remain unverified.

---
## Fix 11 — close Fix 10 re-check findings (2026-11-22)

### P1 — Contract-E Setpoints settings path

- Added persistent native settings for flock start date, pad absolute temperature threshold, RH low threshold and pad RH inhibit, heater ON/OFF offsets, daily feed schedule, generator stop policy (`amf` only), and safe temperature min/max.
- Added strict parsing, range checks, nested unknown-key rejection, feed-row unknown-key rejection, strict `HH:MM` parsing, valid calendar-date checks, and partial-merge semantics.
- Wired flock date into flock-day age, temperature age curve and light program; wired feed schedule into the daemon feed controller with normal M1-off/M4 run-on stop behavior; added sensor temperature safety envelope and pad absolute temp / humidity inhibit controls.
- Added reverse settings JSON and Apps Script conversion back to Contract-E values; Setpoints form now saves these fields. `board` generator stop policy remains deliberately rejected pending physically confirmed GEN_STOP wiring/sequence.
- Regression: core 94/94; storage 51/51; main integration 364/364; agent + real daemon simulation 62/62.

### P2 — HTTP source assertions

- Re-ran the current HTTP API suite: 273/273. It checks source ownership for cloud, UART HMI and ETH_CTRL tokens and ignores caller-supplied source.

### P3 — HMI / UART test path

- Existing HMI mock and real daemon-simulation suites remain at 55/55 and 51/51 from the Fix 10 host suite. Physical UART panel remains untested.

### P4 — real-agent path correctness

- Fixed `agent_real_it.py` path resolution after the active C agent moved into `D_cloud_agent/agent/`; added a compatibility wrapper at the historical top-level path used by existing docs and runner.
- Shortened AMF-only GEN_STOP diagnostic so the safety reason survives the bounded daemon command-result message field.
- Real agent + real daemon sim: 62/62.

### P5 — clean-unpack runner

- `daemon/tests/e2e/run.sh` builds `E_hmi_lan/eth` with `make clean all` before invoking the ETH_CTRL loopback test. A clean ETH_CTRL build and loopback test pass; see `AUDIT_FIX11.md`.

### P6 — browser/FPGA tests and honest blockers

- Added `A_vivado_fpga/task1_build_and_pins/rtl/run_failsafe_tb.sh` (Icarus/Verilator auto-detect) and `run_xsim.sh` plus testing instructions. Testbench was not run because neither open-source simulator nor Vivado/XSim is installed.
- Production contactor `HOLD_RESET_VALUE` remains an X sentinel. Vivado build requires an explicit 8-hex owner-confirmed value; no contactor polarity has been guessed.
- jsdom browser test remains NOT RUN because jsdom is not installed and npm registry DNS resolution failed (`EAI_AGAIN`). The static website contract test passes 12/12.
- Modbus TCP remains NOT IMPLEMENTED. ARM runtime, live Google, real UART, Vivado, PetaLinux and physical hardware remain unverified.

See `CHANGES_FIX11.md` and `AUDIT_FIX11.md`.

### Fix 11 final regression counts (after the last test additions)

- Core 94/94; HAL 11/11; alarms/power/feed 46/46; host SQLite-enabled storage 51/51; main daemon 364/364; simulator self-test PASS.
- HTTP 273/273; Apps Script harness 147/147; website static Setpoints-contract check 13/13.
- Agent mock 123/123; real agent + real daemon simulator 62/62; HMI mock 55/55 and HMI + real daemon simulator 51/51; ETH_CTRL loopback 9/9; deploy safety 5/5.
- Combined E2E runner: 10 PASS, 0 FAIL, 1 NOT RUN (jsdom only), exit 0. jsdom and FPGA RTL simulation were not run because the required tools/dependencies are unavailable.

# Contract assumptions (Part 2)

**UPDATE (Fix 1c): the Part-1 storage stubs were also deleted; the daemon builds only with the real `daemon/storage` and `daemon/hal`.**

**UPDATE (Fix 1b): `hal_glue.c` now uses the REAL HAL in `daemon/hal`; the HAL stubs were deleted. The text below is the original history; the "Assumed HAL API" section is OBSOLETE.**

**Original note: not uploaded: all of daemon/hal and all of Part 1.** Only `core.h`/`core.c` were provided. Everything below that touches them is an ASSUMPTION; stubs live in `tests/stubs/` (Part 1 stubs) and `tests/stubs/hal/` (HAL stubs). HAL names are used only in `hal_glue.c`, so adapting to the real headers is a one-file change.

## Assumed HAL API (see tests/stubs/hal/*.h)
io_open(map,"sim",err,en), io_has_channel, io_read/io_write(name,bool), io_all_safe, io_backend, io_close; clock_open/update/ok/close (validity only); mb_load_config(path,allow_todo,err,en), mb_poll -> hal_sensor_t{name,valid,temp_c,rh_pct,age_s}; vsensor_open/poll(t_s)/close; wd_open(dev,timeout,..)/wd_kick/wd_close(disarm); hal_json: hj_open_file/hj_str/hj_int/hj_has with dotted keys.
Stub-only test hooks: io_sim_set/get/fail_writes, clock_stub_set_ok.

## Assumed Part 1 behaviour
- settings file is `<data_dir>/settings.json` (only the test uses the name, macro SETTINGS_FILE).
- **UPDATE (Fix 3): `daemon_put_settings` now calls `settings_put`: merge into the current settings, `base_version` required, stale -> `DAEMON_ERR_STALE` (-6).** The old note below is history: "settings_parse starts from defaults (a PUT is a full document), clamps and lists clamped keys in rep.clamped" is still true for the FILE reader only.
- engine_utc_now is the single UTC source (also for the clock check: HAL clock gives validity only). minute_of_day = IST from UTC + tz_offset_min.
- INT16_MIN in log samples means "invalid".

## Design decisions
- Precedence: SET only rejected if source rank is STRICTLY lower than the active command; equal rank may replace.
- SET_OUTPUT implies MANUAL (same source, expiry); a lower source than the active manual mode is rejected for any output. MANUAL only overrides the named outputs; others stay automatic.
- Submit validates against active state and pending queue; commands apply at the next tick (<= 1 s).
- Safety pass always runs: critical heat -> fans ON, heater OFF; raw sump float low -> pad OFF; heater hw fault -> heater OFF. Mask reasons are reported only when a manual command was overridden. Fail-safe settings path ignores overrides.
- Healthy tick = io channels read, core OK or fail-safe path ran, all outputs written. A sensor dropout is healthy (fallback is the intended behaviour).
- Unreadable sump/heater_hw channel => treated as not ok (pad/heater off) and tick unhealthy.
- Control sensor: `sensors.control` by name, else mean of valid sensors. Startup fails if the named sensor is not among the polled ones.
- Late tick: lag > 2000 ms logs one TICK_LATE and re-bases the deadline (no burst). Lag 1-2 s allows one immediate catch-up tick.
- SIGHUP uses settings_load(): anything but origin FILE (or failing validation / missing channels) keeps the old settings.
- Hourly logstore_housekeeping runs inside the tick (may block as long as Part 1 takes).
- core_state_t is opaque; lead_fan is exported from it (st.rot) but not restored at boot.

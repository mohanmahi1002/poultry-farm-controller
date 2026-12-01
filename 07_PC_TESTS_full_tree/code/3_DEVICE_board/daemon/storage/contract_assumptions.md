# contract_assumptions.md (Task 6.1.1, storage layer)

No Shared Contract was available. Everything below is an assumption; change it here and in the code if a contract says otherwise.

## Assumptions
1. **Settings file units**: °C / %RH / seconds in the file, 0.1 °C / 0.1 %RH / ms in core (table in `settings_schema.md`). Field names are my own readable names (core field names with the unit moved into the name).
2. **Ranges** (clamp table in `settings.c`) are my engineering guesses for a poultry house, not hardware limits. Core's own `core_settings_validate()` always has the last word.
3. **Daemon-level defaults**: `sample_interval_s` 60, `manual_default_s` 14400 (4 h), `manual_max_s` 14400 (4 h), `retention_days` 30.
4. **File names** in the data directory: `settings.json(.bak/.tmp)`, `state.json(.bak/.tmp)`, `events.csv[.N]`, `samples.csv[.N]`, `poultry.db` (+ WAL files).
5. **Partial settings JSON** = defaults for everything not sent (not "merge into current"). The caller who wants merge semantics must send the full document (GET, edit, PUT).
6. **Schema v0** (used to exercise migration) is an invented prototype format: see `settings_schema.md`. A file without `version` is treated as v0.
7. **Age**: `compute_age_days` = floor((now - batch_start) / 86400), 0 when no batch start is set or the start is in the future, capped at 65535. With `clock_ok == false` it returns `last_age_days` and sets `*held` (never jumps). With `clock_ok == true` it follows the clock, so setting a new batch start legitimately lowers the age.
8. **State pruning**: MANUAL ends (-> AUTO) when its own expiry passed, or when every saved override expired during the downtime. A MANUAL stored without an expiry is loaded as AUTO ("never forever"). Overrides stored without expiry are dropped.
9. **Out-of-range persistent state is treated as corrupt** (whole file ignored, `.bak` tried, then defaults), never clamped.
10. **CSV event text** is limited to 119 chars; tabs and newlines become spaces; event codes keep only `[A-Za-z0-9_.:-]` (others become `_`). Both backends apply the same code cleaning.
11. **Retention**: CSV deletes rotated files whose mtime is older than `retention_days` (the current file is never deleted); SQLite deletes old rows but always keeps the newest event, so `seq` never restarts.
12. **CSV is the baseline backend.** If SQLite was requested but cannot open, the store falls back to CSV and logs one `LOG_FALLBACK` warning event. When SQLite opens later, `seq` continues from the highest value found in either backend.

## Changes to the interface headers (all harmless)
- Added include guards and the standard includes the pasted headers were missing (`settings.h`, `state_store.h`, `logstore.h`, `json_out.h`, `engine_time.h`). No names, types, values or signatures changed.
- `daemon_types.h` is exactly as given.

## Additions that are not in the interface (Part 2 may ignore them)
- `atomic_file.c/.h`: shared atomic-write helper used by settings and state.
- `tests/test_storage.h`: prototype for `run_storage_tests()`.
- Test hooks: `state_test_crash_after_tmp` (like `settings_test_crash_after_tmp`), `settings_selfcheck()`.

## What Part 2 must do (caller duties)
- **UPDATE (Fix 3):** settings changes from API / cloud / HMI go through `settings_put(&current, json, len, &new, &rep)` (merge + `base_version` required, `SET_PUT_STALE` -> 409). It already sets `new.revision = current.revision + 1`. `settings_parse` is the FILE reader only. See `settings_schema.md` (schema v2).
- Increment `revision` by 1 on every accepted settings change before `settings_save` (done inside `settings_put`).
- At startup: `state_load`, then `state_prune_expired(now)`, then set `clean_shutdown = false`, `boot_count++`, `state_save`. On clean shutdown save with `clean_shutdown = true`.
- Call `logstore_housekeeping(now)` often; it does its work at most once per hour.
- Call `logstore_open` once at startup; `log_event` and `logstore_sample` never block the loop for long (SQLite busy timeout 500 ms worst case, CSV: one open/write/close).
- `settings_parse` and `settings_load` use malloc (JSON reader); call them from the PUT / SIGHUP / startup path, not on every tick.
- Static buffers are used inside `atomic_file.c`, `settings.c`, `state_store.c`: single thread only.

## Not verified here
- The SQLite backend was built and tested against the system `libsqlite3.so.0` using a minimal local header, because `sqlite3.h` is not installed in this sandbox. With the real `sqlite3.h` and `-lsqlite3` it should compile unchanged; please run `make -f storage.mk SQLITE=yes test-storage` on a machine that has it.
- Nothing was run on the ARM board.

# CHANGES in this zip (Fix 6d: agent settings to the contract)

On top of Fix 6c. Only `code/3_DEVICE_board/D_cloud_agent/` changed (plus docs). **`daemon/` was NOT changed** (sources identical to 6c; `make test-all` re-run to prove it).

## What now works (gap table G8 closed)
1. **Settings use `GET` then `PUT`, never `POST`.** The cloud setting `{id:"S<n>", name, value}` becomes: `GET /api/settings` (read `version`) -> `PUT /api/settings {"base_version":<version>, "<key>":<value>}`. The daemon merges the one key, so no other setting is touched.
2. **Result known at once** (PUT is synchronous, no polling): `200` -> applied, with `applied_at` from the daemon; if the daemon clamped the value the report says `applied; clamped: <keys>`. `422` -> rejected with the daemon text, nothing retried. `409` -> the agent reads the settings again and retries **once**; a second 409 -> not applied, reported (`not applied: settings kept changing (...)`).
3. **Names the agent accepts** (nothing invented, each checked against the document the daemon just returned):
   - a flat key of `storage/settings_schema.md` (`target_c`, `cycle_on_s`, `pad_enable`, ...). It must exist in `GET /api/settings`, be a single value there (not `curve`, `lights`, `light_prog`, `fans`), and the value must have the same JSON type as the current one;
   - `fans.<1..16>.<installed|role|mode|group|offset_c>` -> `{"fans":[{"id":N,"<field>":v}]}` (the daemon merges fans by id);
   - 10 contract-E names whose unit is the same as a flat key: `temp.target_c temp.step_c temp.hysteresis_c temp.min_on_s temp.min_off_s temp.start_delay_s temp.rotate cycle.stagger_s limits.critical_temp_c limits.sensor_lost_s`.
   - Refused by the agent (daemon never sees a PUT): unknown name, the counters `version revision schema_version base_version`, wrong value type, `null`, objects/arrays, any other dotted name (for example `cycle.x_on_min`: minutes in the contract, seconds in the daemon; no unit conversion was invented).
4. **At-most-once kept.** The id is saved (fsync) before the first request. A connection lost during the PUT is reported `unknown` (outcome not known) and **never replayed**; a failed GET (nothing was sent) is reported "not sent". A crash between "mark" and "result" is reported `unknown`, as for commands. The cloud re-offering an applied setting does not send anything.

## Files edited
`agent/agent.c`: new `SET_ALIAS` table, `map_setting()`, `forward_setting()` and helpers; `forward_one()` calls it for settings and now handles only commands in the rest of the function; header comment. `agent_it.py`: mock daemon has a settings document, version counter and scripted failures (409 once / always, 422, clamp, connection drop on GET or PUT), old test 9 replaced by 18 checks. `agent_real_it.py`: fake cloud offers settings, new proxy for a real 409, 13 new checks, 2 test fixes (below). `FIX_PROGRESS.md`, `README_START_HERE.md`, `CHANGES_FIX6b.md` (G8 row), this file.

## Decisions I took (owner: confirm or change). Q1 is still unanswered; I used my default
1. One cloud `{name,value}` = one PUT (the contract's whole-document `settings_put` is Step 7).
2. Strict value types: a string for a number setting is refused (no guessing "26.5" means 26.5).
3. Only 10 contract-E aliases, only where the unit is identical. More aliases need a decision (units, or a schema change).
4. Retry once after a 409, then give up and report.
5. `MANUAL_ON/OFF` through `fans.N.mode` goes through as the daemon allows (applied live, never restored at boot, no expiry). Operator holds with expiry belong to `set_fan_mode` commands.

## Tests (all run)
- `agent_it.py` (mock daemon + cloud, real wget/curl): **64/64** (46 + 18 new).
- `agent_real_it.py` (REAL `poultryd --sim`): **35/35**, run 5 times, stable. New: valid change, partial PUT keeps other keys, `config` event, clamp to 604800, invalid target 40 above critical 38 (real 422), alias, `fans.3.role` visible in `/api/state`, bad role refused, agent-side refusals leave the daemon version unchanged, **real 409** (a proxy changes the settings behind the agent's back before its PUT; agent makes 2 GET + 2 PUT and both changes are in the daemon), applied settings not sent twice.
- `cd daemon && make test-all`: PASS (core 92, HAL 11, modules 46, storage 44, main 357, HTTP 269, selftest).
- `-std=c11 -Wall -Wextra -Wpedantic -Werror`: clean.
- Break tests, each caught, code restored byte for byte: (1) PUT without `base_version` -> 10+ FAIL; (2) no retry after 409 -> 3 FAIL; (3) a lost PUT is retried instead of reported unknown -> 2 FAIL.

## Two test problems found and fixed (not agent bugs)
1. **Existing 6c check flaky** (`C9 has one applied_at ...` in `agent_real_it.py`): failed 3 of 4 runs on the untouched 6c zip. Cause: if the kill -9 lands before the agent saved "waiting", the agent reports `unknown` with `applied_at` 0 (the documented at-most-once rule), but the check demanded the applied number in both cases. Now both legal outcomes are accepted; in both the daemon's `applied_at` must be unchanged (executed once). Agent code untouched for this.
2. My own new check read `/api/state` right after the PUT. The settings document changes at once, `/api/state` only on the next engine tick (up to 1 s). The check now waits for the tick.

## NOT tested
Real board / BusyBox wget (D-D4); real Google (`code.gs` queues one name/value; the website does not send settings in this form yet, Steps 7 and 8); settings whose value is a string with escapes; names that need unit conversion (`cycle.x_on_min`, hours-based lights); whole-document `settings_put` (Step 7); a 409 on the retry caused by a second concurrent writer is covered by the mock only; `state`, `board`, fast pull (6e, 6f, 6g).

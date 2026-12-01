# settings.json schema (version 2)

Generated from the clamp table in `settings.c` (one table: min / max / default per field). The self-check test
`settings: table defaults == core defaults` fails if a default here ever differs from `core_settings_default()`.

## What changed in v2 (Fix 3)
- **Per-fan block** `fans[]` (contract E): `{id, installed, role, mode, group, offset_c}`, stored in `core.fan_cfg[]`; `use_fan_cfg` is always true after a load.
- **Flock-day light program** `light_prog[]`: rows `{from_day, on_min, off_min}`, stored in `core.light_prog[]`.
- **Names of the counter:** the contract calls the change counter `version`, the old code called it `revision`. **Both names work, in JSON in and out** (see "Version names").
- **The schema number moved to `schema_version`.** Files without it are old (v0/v1), where `version` still means the schema number.
- **Settings change through `settings_put()`** (merge into the current settings, `base_version` required). `settings_parse()` stays the FILE reader (defaults + what the file says).
- Migration v1 -> v2 (see the end).

## Rules
- Format: one JSON object. `"schema_version"` is the schema (integer, 2). `"version"` / `"revision"` count accepted changes (same number).
- **Units in the file are human units**: temperatures in °C (float), humidity in %RH, times in seconds. They are converted to core units (0.1 °C, 0.1 %RH, ms) on load and back on save. Resolution: 0.1 °C, 0.1 %RH, 1 ms.
- **Missing fields, FILE path (`settings_parse` / `settings_load`):** take defaults. A file is a complete document.
- **Missing fields, CHANGE path (`settings_put`, used by the daemon API, cloud, HMI, LAN):** keep the CURRENT value. Result = "current settings + what was sent". A partial document can never reset other settings (this fixes D-C4.1).
- **Unknown fields are ignored** and listed in `report.unknown`.
- **Out of range numbers are clamped** and listed in `report.clamped`. Also clamped (and listed) when a related value is smaller: `cycle_hot_fans` and `pad_min_fans` are limited to `fan_count`; `manual_default_s` is limited to `manual_max_s`.
- **Rejected as a whole** (nothing applied, reason in `report.err`): invalid JSON, root not an object, wrong type, `critical_c <= target_c`, `heater_off_below_c >= heater_on_below_c`, `pad_dry_rh_off_pct <= pad_dry_rh_on_pct` while `pad_dry_enable`, curve with more than 8 points / non-ascending ages / missing keys, lights with more than 4 windows / missing keys, bad `fan_mode`, a `version` newer than this program knows. After clamping `core_settings_validate()` always runs; a failure there rejects too.
- **Counter**: `settings_parse` takes it from the file (`revision`, or `version` when `schema_version` is present; 0 if absent). `settings_put` sets it to current + 1. `daemon_put_settings` then saves.
- **Atomic save**: `settings.json.tmp` → fsync → previous good file kept as `settings.json.bak` (hard link, a corrupt main never replaces a good .bak) → rename → fsync of the directory. Load order: `settings.json`, `settings.json.bak`, defaults.

## Version names (D-C4.3)
| key | meaning |
|---|---|
| `schema_version` | format of the file (integer, now 2). Missing = old file: then `version` is the schema number (0 or 1). A number above 2 is refused ("newer"). |
| `version` | change counter (uint32), the contract name. Written on every GET and in the file. |
| `revision` | the same counter, the old name. Also written. |
| `base_version` | only in a change request: the counter value the client read. Aliases: `version`, `revision`. |
If more than one of them is sent and the numbers differ, the document is rejected ("differ").

## Change request (`settings_put`) rules
1. The document MUST carry `base_version` (or `version` / `revision`). Missing: refused, code `SET_PUT_NO_BASE`, nothing applied. **This is the choice made: merge into current settings AND require the version.**
2. `base_version` different from the current counter: code `SET_PUT_STALE` (the HTTP layer turns it into **409**), nothing applied. Sent a newer number than current is stale too.
3. Anything else wrong (bad JSON, wrong type, structural error, `schema_version` below 2 or above 2): `SET_PUT_INVALID` (HTTP **422**), nothing applied, reason in `report.err`.
4. Success: the counter becomes current + 1. `report.clamped` and `report.unknown` are filled as for a file.
5. `curve`, `lights`, `light_prog`: if present, the whole array is replaced (an empty array clears it). `fans`: merged per `id` (see below).
6. A complete document from GET can be sent back unchanged after editing (it carries `schema_version`, `version`, `revision`).

## Per-fan block `fans[]`
Each entry: `id` (1..16, required, integer, not above `fan_count`, no duplicates), `installed` (bool), `role` (`"CYCLE"` or `"TEMP"`, any case), `mode` (`"AUTO"`, `"MANUAL_ON"`, `"MANUAL_OFF"`, any case), `group` (0..8), `offset_c` (-5..5 degC).
- At most 16 entries. Keys missing in an entry keep the current value of that fan (defaults for a file: installed = slot < `fan_count`, role = `fan_mode`, AUTO, group 0, offset 0).
- **`group` out of range is CLAMPED and reported** (`fans[N].group`), not rejected. `offset_c` the same. A wrong TYPE, a bad `role` / `mode` string, a bad / duplicate / too big `id` is REJECTED.
- **At least one installed fan is required** (rejected: `fans: at least one fan must be installed`). **Zero TEMP fans is accepted** (all CYCLE is legal); the core reports `fans_temp = 0` and the website must warn.
- `fan_count` = number of slots the daemon drives. When it changes: slots above it are cleared (not installed, defaults). New slots start installed if the document has no `fans[]`; with an explicit `fans[]` new slots start NOT installed (nothing installed by accident).
- `fan_mode` (legacy key, `"cycle"`/`"temp"`): if the document has no `fans[]` it sets the role of every installed fan (shortcut). It is always written out as the default role for new fans.
- **`mode` MANUAL_* is applied on a live change but is NEVER restored from the file.** A manual hold needs an expiry (the daemon queue has it), the file has none. `settings_load` (boot, SIGHUP) and `settings_parse` set every fan back to AUTO and list it in `report.clamped` as `fans[N].mode`.
- **`offset_c` is stored and round-trips, but the core does not use it yet** (core change needed, listed in `FIX_PROGRESS.md`).
- Output of `settings_to_json`: one entry per slot below `fan_count`.

## Light program `light_prog[]`
Rows `{from_day 0..120, on_min 0..1439, off_min 0..1439}`, at most 24 rows. Rows must be sorted by `from_day` (equal days allowed = several windows that day), a decreasing `from_day` is REJECTED. Numbers out of range are clamped and reported (`light_prog[i].from_day` ...). If at least one row exists it replaces the simple `lights[]` windows (core rule: the set with the highest `from_day` not above the flock age is used; before the first row the first row applies). The contract writes hours (`on_h`/`off_h`); this layer uses minutes, to match the core.

## Special keys
| key | meaning |
|---|---|
| `fan_mode` | `"cycle"` or `"temp"` (default `"temp"`). Default role of fans, see above. |
| `curve` | array of up to 8 points `{"age_days": 0..120, "target_c": 10..45}`, ages strictly ascending. Only used when `use_age_curve` is true. |
| `fans` | per-fan block, see above. |
| `light_prog` | flock-day light program, see above. |
| `lights` | array of up to 4 windows `{"on_min": 0..1439, "off_min": 0..1439}` (minutes after midnight IST; `on > off` wraps midnight; `on == off` is ignored by core). |

## Fields
| file key | unit | stored in | min | max | default | file→core |
|---|---|---|---|---|---|---|
| `fan_count` | count | `core.fan_count` | 1 | 16 | 4 | 1 |
| `target_c` | °C | `core.target_dC` | 10 | 45 | 25 | x10 (0.1 unit) |
| `use_age_curve` | bool | `core.use_age_curve` | false | true | false | 1 |
| `critical_c` | °C | `core.critical_dC` | 15 | 60 | 38 | x10 (0.1 unit) |
| `critical_hyst_c` | °C | `core.critical_hyst_dC` | 0 | 10 | 2 | x10 (0.1 unit) |
| `cycle_on_s` | s | `core.cycle_on_ms` | 1 | 604800 | 60 | x1000 (ms) |
| `cycle_off_s` | s | `core.cycle_off_ms` | 0 | 604800 | 240 | x1000 (ms) |
| `cycle_stagger_s` | s | `core.cycle_stagger_ms` | 0 | 600 | 5 | x1000 (ms) |
| `cycle_hot_above_c` | °C | `core.cycle_hot_above_dC` | 0.1 | 20 | 3 | x10 (0.1 unit) |
| `cycle_hot_hyst_c` | °C | `core.cycle_hot_hyst_dC` | 0 | 10 | 1 | x10 (0.1 unit) |
| `cycle_hot_fans` | count | `core.cycle_hot_fans` | 0 | 16 | 0 | 1 |
| `temp_step_c` | °C | `core.temp_step_dC` | 0.1 | 10 | 1 | x10 (0.1 unit) |
| `temp_hyst_c` | °C | `core.temp_hyst_dC` | 0 | 10 | 0.5 | x10 (0.1 unit) |
| `temp_min_on_s` | s | `core.temp_min_on_ms` | 0 | 3600 | 30 | x1000 (ms) |
| `temp_min_off_s` | s | `core.temp_min_off_ms` | 0 | 3600 | 30 | x1000 (ms) |
| `temp_start_delay_s` | s | `core.temp_start_delay_ms` | 0 | 3600 | 10 | x1000 (ms) |
| `temp_rotate` | bool | `core.temp_rotate` | false | true | true | 1 |
| `temp_rotate_s` | s | `core.temp_rotate_ms` | 0 | 604800 | 0 | x1000 (ms) |
| `rh_enable` | bool | `core.rh_enable` | false | true | false | 1 |
| `rh_high_pct` | %RH | `core.rh_high_dPct` | 0 | 100 | 70 | x10 (0.1 unit) |
| `rh_hyst_pct` | %RH | `core.rh_hyst_dPct` | 0 | 50 | 5 | x10 (0.1 unit) |
| `rh_target_shift_c` | °C | `core.rh_target_shift_dC` | 0 | 10 | 2 | x10 (0.1 unit) |
| `sensor_lost_s` | s | `core.sensor_lost_ms` | 1 | 3600 | 60 | x1000 (ms) |
| `sensor_recover_s` | s | `core.sensor_recover_ms` | 0 | 3600 | 10 | x1000 (ms) |
| `fb_on_s` | s | `core.fb_on_ms` | 1 | 86400 | 180 | x1000 (ms) |
| `fb_off_s` | s | `core.fb_off_ms` | 0 | 86400 | 120 | x1000 (ms) |
| `ff_enable` | bool | `core.ff_enable` | false | true | true | 1 |
| `ff_window_s` | s | `core.ff_window_ms` | 1 | 7200 | 600 | x1000 (ms) |
| `ff_rise_c` | °C | `core.ff_rise_dC` | 0.1 | 10 | 0.5 | x10 (0.1 unit) |
| `pad_enable` | bool | `core.pad_enable` | false | true | false | 1 |
| `pad_hot_above_c` | °C | `core.pad_hot_above_dC` | 0 | 20 | 3 | x10 (0.1 unit) |
| `pad_hot_hyst_c` | °C | `core.pad_hot_hyst_dC` | 0 | 10 | 1 | x10 (0.1 unit) |
| `pad_dry_enable` | bool | `core.pad_dry_enable` | false | true | false | 1 |
| `pad_dry_rh_on_pct` | %RH | `core.pad_dry_rh_on_dPct` | 0 | 100 | 40 | x10 (0.1 unit) |
| `pad_dry_rh_off_pct` | %RH | `core.pad_dry_rh_off_dPct` | 0 | 100 | 50 | x10 (0.1 unit) |
| `pad_dry_min_temp_c` | °C | `core.pad_dry_min_temp_dC` | 0 | 50 | 20 | x10 (0.1 unit) |
| `pad_min_fans` | count | `core.pad_min_fans` | 0 | 16 | 1 | 1 |
| `pad_airflow_delay_s` | s | `core.pad_airflow_delay_ms` | 0 | 600 | 5 | x1000 (ms) |
| `pad_pulse_on_s` | s | `core.pad_pulse_on_ms` | 0 | 3600 | 0 | x1000 (ms) |
| `pad_pulse_off_s` | s | `core.pad_pulse_off_ms` | 0 | 3600 | 0 | x1000 (ms) |
| `sump_debounce_s` | s | `core.sump_debounce_ms` | 0 | 600 | 3 | x1000 (ms) |
| `heater_enable` | bool | `core.heater_enable` | false | true | false | 1 |
| `heater_on_below_c` | °C | `core.heater_on_below_dC` | 0.1 | 20 | 5 | x10 (0.1 unit) |
| `heater_off_below_c` | °C | `core.heater_off_below_dC` | -5 | 20 | 2 | x10 (0.1 unit) |
| `heater_min_on_s` | s | `core.heater_min_on_ms` | 0 | 3600 | 10 | x1000 (ms) |
| `heater_min_off_s` | s | `core.heater_min_off_ms` | 0 | 3600 | 10 | x1000 (ms) |
| `heater_max_on_s` | s | `core.heater_max_on_ms` | 0 | 86400 | 0 | x1000 (ms) |
| `heater_max_fans` | count | `core.heater_max_fans` | 0 | 16 | 1 | 1 |
| `sample_interval_s` | s | `app_settings_t.sample_interval_s` | 1 | 86400 | 60 | 1 |
| `manual_default_s` | s | `app_settings_t.manual_default_s` | 10 | 86400 | 14400 | 1 |
| `manual_max_s` | s | `app_settings_t.manual_max_s` | 60 | 86400 | 14400 | 1 |
| `retention_days` | days | `app_settings_t.retention_days` | 1 | 3650 | 30 | 1 |

## Migration
One function per schema step in `settings.c` (`migrators[]`, index = version migrated from).
- **v0 → v1** (first prototype format): `target_dC` (0.1 °C integer) → `target_c`; `critical_dC` → `critical_c`; `fans` → `fan_count`; `manual_minutes` → `manual_default_s` (×60). A file with no `version` key is treated as v0.
- **v1 -> v2** (Fix 3): a v0/v1 file has no `fans[]`. `fan_count` + `fan_mode` become the fan block with `core_settings_expand_fans()` (slots below `fan_count` installed, role = `fan_mode`, mode AUTO, group 0, offset 0). `light_prog` stays empty, `lights[]` unchanged. The counter (`revision`) is kept. The next save writes a v2 file. A v0 file goes v0 -> v1 -> v2 in one load. Note: in v0 `fans` was a NUMBER and is renamed to `fan_count`; a `fans` ARRAY is never renamed (bug found and fixed in Fix 3).
- A file with a schema number greater than `SETTINGS_SCHEMA_VERSION` (`schema_version`, or legacy `version`) is refused; the running settings are kept (on startup: `.bak`, then defaults).

## Fix 11 application settings added

The active JSON-v2 store now also persists the following application-level settings:

- `flock_start_date` (empty or real `YYYY-MM-DD`, years 1970..9999).
- `pad_abs_temp_enable`, `pad_temp_limit_c`, `pad_rh_block_enable`, `pad_rh_block_pct`.
- `pad_dry_enable`, `pad_dry_rh_on_pct`, `pad_dry_rh_off_pct`.
- `heater_on_below_c` and `heater_off_below_c` (native thresholds; Contract-E offsets are negated on import).
- `safe_min_c`, `safe_max_c` and `engine_stop_mode` (`amf` only until the board GEN_STOP path is commissioned).
- `feed_schedule[]` with at most six rows `{time:"HH:MM",secs:1..3600}` in ascending local time; empty list clears the schedule.

Contract-E is translated by `settings_put_contract_e()` in `settings.c`. That adapter validates the complete submitted document, rejects unknown root/nested/schedule-row fields, merges onto current settings and requires a matching `base_version`. See `docs/SETTINGS_MAPPING.md` for units, ranges, default assumptions and unsupported fields. Native persisted names above are not themselves the public contract.

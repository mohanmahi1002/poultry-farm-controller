# settings.json schema (version 1)

Generated from the clamp table in `settings.c` (one table: min / max / default per field). The self-check test
`settings: table defaults == core defaults` fails if a default here ever differs from `core_settings_default()`.

## Rules
- Format: one JSON object. `"version"` is the schema (integer). `"revision"` counts accepted changes.
- **Units in the file are human units**: temperatures in °C (float), humidity in %RH, times in seconds. They are converted to core units (0.1 °C, 0.1 %RH, ms) on load and back on save. Resolution: 0.1 °C, 0.1 %RH, 1 ms.
- **Missing fields take defaults** (also on a partial PUT: the result is "defaults + what was sent", not "old settings + what was sent").
- **Unknown fields are ignored** and listed in `report.unknown`.
- **Out of range numbers are clamped** and listed in `report.clamped`. Also clamped (and listed) when a related value is smaller: `cycle_hot_fans` and `pad_min_fans` are limited to `fan_count`; `manual_default_s` is limited to `manual_max_s`.
- **Rejected as a whole** (nothing applied, reason in `report.err`): invalid JSON, root not an object, wrong type, `critical_c <= target_c`, `heater_off_below_c >= heater_on_below_c`, `pad_dry_rh_off_pct <= pad_dry_rh_on_pct` while `pad_dry_enable`, curve with more than 8 points / non-ascending ages / missing keys, lights with more than 4 windows / missing keys, bad `fan_mode`, a `version` newer than this program knows. After clamping `core_settings_validate()` always runs; a failure there rejects too.
- **Revision**: `settings_parse` takes `revision` from the file (0 if absent). The caller adds 1 on every accepted change and then calls `settings_save`.
- **Atomic save**: `settings.json.tmp` → fsync → previous good file kept as `settings.json.bak` (hard link, a corrupt main never replaces a good .bak) → rename → fsync of the directory. Load order: `settings.json`, `settings.json.bak`, defaults.

## Special keys
| key | meaning |
|---|---|
| `version` | schema version (integer). Missing = 0 (old format, migrated). |
| `revision` | change counter (uint32). |
| `fan_mode` | `"cycle"` or `"temp"` (default `"temp"`). |
| `curve` | array of up to 8 points `{"age_days": 0..120, "target_c": 10..45}`, ages strictly ascending. Only used when `use_age_curve` is true. |
| `lights` | array of up to 4 windows `{"on_min": 0..1439, "off_min": 0..1439}` (minutes after midnight IST; `on > off` wraps midnight; `on == off` is ignored by core). |

## Fields
| file key | unit | stored in | min | max | default | file→core |
|---|---|---|---|---|---|---|
| `fan_count` | count | `core.fan_count` | 1 | 8 | 4 | 1 |
| `target_c` | °C | `core.target_dC` | 10 | 45 | 25 | x10 (0.1 unit) |
| `use_age_curve` | bool | `core.use_age_curve` | false | true | false | 1 |
| `critical_c` | °C | `core.critical_dC` | 15 | 60 | 38 | x10 (0.1 unit) |
| `critical_hyst_c` | °C | `core.critical_hyst_dC` | 0 | 10 | 2 | x10 (0.1 unit) |
| `cycle_on_s` | s | `core.cycle_on_ms` | 1 | 604800 | 60 | x1000 (ms) |
| `cycle_off_s` | s | `core.cycle_off_ms` | 0 | 604800 | 240 | x1000 (ms) |
| `cycle_stagger_s` | s | `core.cycle_stagger_ms` | 0 | 600 | 5 | x1000 (ms) |
| `cycle_hot_above_c` | °C | `core.cycle_hot_above_dC` | 0.1 | 20 | 3 | x10 (0.1 unit) |
| `cycle_hot_hyst_c` | °C | `core.cycle_hot_hyst_dC` | 0 | 10 | 1 | x10 (0.1 unit) |
| `cycle_hot_fans` | count | `core.cycle_hot_fans` | 0 | 8 | 0 | 1 |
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
| `pad_min_fans` | count | `core.pad_min_fans` | 0 | 8 | 1 | 1 |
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
| `heater_max_fans` | count | `core.heater_max_fans` | 0 | 8 | 1 | 1 |
| `sample_interval_s` | s | `app_settings_t.sample_interval_s` | 1 | 86400 | 60 | 1 |
| `manual_default_s` | s | `app_settings_t.manual_default_s` | 10 | 86400 | 1800 | 1 |
| `manual_max_s` | s | `app_settings_t.manual_max_s` | 60 | 86400 | 14400 | 1 |
| `retention_days` | days | `app_settings_t.retention_days` | 1 | 3650 | 30 | 1 |

## Migration
One function per schema step in `settings.c` (`migrators[]`, index = version migrated from).
- **v0 → v1** (first prototype format): `target_dC` (0.1 °C integer) → `target_c`; `critical_dC` → `critical_c`; `fans` → `fan_count`; `manual_minutes` → `manual_default_s` (×60). A file with no `version` key is treated as v0.
- A file with `version` greater than `SETTINGS_SCHEMA_VERSION` is refused; the running settings are kept (on startup: `.bak`, then defaults).

# Contract-E to daemon settings mapping (Fix 11)

This document describes the active mapping between section E of `docs/02_CANONICAL_SHARED_CONTRACT.md`, the website Setpoints form, Apps Script `nativeSettingsToContract_()`, and the live daemon adapter in `code/3_DEVICE_board/daemon/storage/settings.c`.

The website stores a versioned Contract-E document. The board agent forwards the complete document and original `base_version`. The daemon translates Contract-E to daemon settings schema v2, merges it into current settings, validates it, persists it, and reports the new applied version. A partial update keeps unrelated settings unchanged.

## Fields added or completed in Fix 11

| Contract-E field | Native persisted field(s) | Conversion and validation | Runtime behaviour |
|---|---|---|---|
| `flock_start_date` | `flock_start_date`; `state.batch_start_utc` | Empty string clears the date; otherwise real `YYYY-MM-DD`, year 1970..9999. Converted using configured `tz_offset_min`. | Daemon computes flock `age_days`; age curves and flock-day light programs use that age. Date and state are persisted. |
| `humidity.rh_low_limit` | `pad_dry_enable`, `pad_dry_rh_on_pct`, `pad_dry_rh_off_pct` | %RH 0..95. Release threshold is low threshold + 5 percentage points. | Enables dry-pad demand below the low RH limit, with 5-point release hysteresis. |
| `humidity.pad_rh_block` | `pad_rh_block_enable`, `pad_rh_block_pct` | %RH 0..100. | Pad pump is inhibited at or above this RH threshold; invalid RH also inhibits pad operation. |
| `pad.temp_limit_c` | `pad_enable`, `pad_hot_enable`, `pad_abs_temp_enable`, `pad_temp_limit_c` | 0..60 °C. | Absolute temperature threshold starts hot-pad demand; existing hysteresis, airflow delay, sump and safety interlocks remain active. |
| `heater.on_offset_c` | `heater_enable`, `heater_on_below_c` | Contract offset -20..0 °C; native threshold is the negated offset. | Existing heater control uses the mapped threshold subject to its interlocks and timers. |
| `heater.off_offset_c` | `heater_enable`, `heater_off_below_c` | Contract offset -20..5 °C; native threshold is the negated offset. Native validation requires OFF threshold below ON threshold. | Existing hysteresis, timers, max-on and hardware checks remain active. |
| `feed.schedule[{time,secs}]` | Legacy `feed_schedule[]` storage field only | May remain in older settings documents for backward-compatible round-trip; the current daemon does not execute it | Ignored. No automatic feeder schedule, sensor sequence, cycle or timed stop exists. Use five independent `set_feeder` ON/OFF commands. |
| `power.engine_stop_mode` | `engine_stop_mode` | `amf` is accepted and persisted. `board` is rejected until GEN_STOP wiring, polarity and safe stop sequence are owner/engineer-confirmed. | The supported AMF mode treats generator stop as not applicable to this controller. No board-driven GEN_STOP is enabled. |
| `limits.safe_min_c` / `limits.safe_max_c` | `safe_min_c` / `safe_max_c` | Safe minimum -20..50 °C; safe maximum 0..80 °C; min must be strictly below max. Defaults: 5 °C and 45 °C. | An otherwise-valid control temperature outside this envelope is treated as invalid; RH is invalidated too and existing sensor-loss fan/alarm behaviour runs. |

## Existing Contract-E mappings still supported

- `cycle.x_on_min`, `cycle.y_off_min` -> `cycle_on_s`, `cycle_off_s` (minutes converted to seconds); `stagger_s` remains seconds; hot override is °C.
- `temp.target_c`, `step_c`, `hysteresis_c`, `min_on_s`, `min_off_s`, `start_delay_s`, `rotate` -> matching native fields; `temp.age_curve[{day,target_c}]` -> native `curve[{age_days,target_c}]` and enables the age curve (maximum 8 ascending points).
- `temp.rh_influence.{on,above_pct,shift_c}` -> native RH target-shift fields.
- `pad.delay_min`, `min_temp_c`, `pulse_on_min`, `pulse_off_min` -> seconds/°C native pad fields.
- `heater.max_fans_on` -> native heater fan limit.
- `lights.program[{from_day,on_h,off_h}]` -> `light_prog[{from_day,on_min,off_min}]` (hours converted to minutes; maximum 24 rows).
- `limits.critical_temp_c`, `limits.sensor_lost_s` -> native critical temperature and sensor-loss timeout.
- `manual.default_expiry_min` -> native manual override default in seconds.
- `fans[16]` -> the mandatory native per-fan block (`id`, `installed`, `role`, `mode`, `group`, `offset_c`).

## Versioning, validation and rejection behaviour

1. `base_version` (or supported legacy `version`) is required and must match the current daemon settings version. Stale requests return HTTP 409; no settings are applied.
2. Successful settings requests merge with the current settings. Unrelated fields are preserved. The daemon persists the native document and returns the new version and `clamped[]` paths.
3. Unknown root, nested object, and schedule-row fields are rejected with the offending key/path; they are not silently dropped.
4. Legacy feed schedule data may still be parsed/persisted for backward compatibility, but it is inert and never drives an output. The live feeder controller exposes only five independent manual ON/OFF outputs.
5. Invalid flock dates (including impossible calendar dates) are rejected. Empty `flock_start_date` clears the start date and leaves age-based operation without a configured flock date until set again.
6. `humidity.rh_low_limit` is capped at 95 to preserve 5 percentage points of release hysteresis. `humidity.pad_rh_block` is 0..100.
7. Contract `power.engine_stop_mode=board` is deliberately rejected. Only `amf` is supported until the board-driven generator stop circuit is designed and commissioned.
8. Oversized documents are rejected by the HTTP/document size guards. A failed request never increments the settings version.

## Known Contract-E fields not implemented by the board

These remain rejected or metadata-only and must not be displayed as applied: `clock_policy`, `updated_at`, `updated_by`, `temp.start_offset_c`, `temp.stage_groups`, `pad.min_on_s`, `pad.min_off_s`, `pad.sump_float_enabled`, `lights.manual_expiry_min`, and `manual.hold_allowed`. `power.engine_stop_mode=board` remains blocked as described above. Modbus TCP is not part of this settings adapter and remains unimplemented.

## Reverse path and evidence

`settings_to_json()` emits the persisted flock date, safety limits, pad controls, heater controls, power policy and feed schedule. Apps Script `nativeSettingsToContract_()` maps those native fields back to their Contract-E names so `settings_get` can show the board-applied values after the pending request is resolved.

Fix 11 regression evidence: `daemon/storage/tests/test_storage.c` checks full Contract-E translation, 16 fans, date validity/clear, limits, pad/RH/heater/power/feed persistence and rejection of unknown schedule-row keys and malformed time strings. `daemon/main/tests/test_main.c` submits the full settings document through the real daemon API, checks persisted values and flock age, then verifies manual feeder output latching and per-channel ON/OFF commands; legacy automatic feed module tests are not part of the live daemon behavior. See `AUDIT_FIX11.md` for current session results and external test blockers.

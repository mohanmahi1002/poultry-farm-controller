# Running poultryd --sim on a PC

From the repo root (the folder that contains `daemon/`):

```sh
make -f daemon/main/main.mk sim          # builds ./poultryd  (gcc -std=c11 -Wall -Wextra -Werror)
make -f daemon/main/main.mk test-main    # builds and runs ./test_main (exit 0 = all pass)

mkdir -p sim_data
./poultryd --sim --selftest --config daemon/main/sim/daemon.json   # PASS/FAIL
./poultryd --sim --foreground --config daemon/main/sim/daemon.json
```
Signals: `kill -HUP <pid>` reload settings, `kill -USR1 <pid>` dump status to the log, `kill -TERM <pid>` clean shutdown.
The sample ramps 22 -> 40 degC over 120 s (`vsensor_ramp.json`); watch alarms and fans change in the log.

## daemon.json fields needed for --sim
| field | meaning (default) |
|---|---|
| `data_dir` | settings/state/log dir (`./data`, must exist) |
| `io.map` | path to io_map.json (`io_map.json`) |
| `sim.script` | vsensor script path (required in --sim) |
| `sensors.control` | control sensor name; empty or `avg` = mean of valid sensors |
| `sensors.max_age_s` | sensor older than this is invalid (30, assumption) |
| `http.bind`, `http.port` | passed to http_start (127.0.0.1:8080) |
| `channels.fan_fmt`, `.pad`, `.heater`, `.light`, `.sump`, `.heater_hw` | channel names (fan%d, pad_pump, heater, light, sump_float, heater_hw_ok) |
| `channels.eb_contactor`, `.gen_contactor`, `.gen_start`, `.eb_sense`, `.gen_sense` | Fix 5c ATS channels (eb_contactor, gen_contactor, gen_start, eb_sense, gen_sense). All five in `io_map.json` = power control on, none = off, 1-4 = startup error. The 3 outputs need `"hold":true`. Sim: `"init"` sets their start level (e.g. `eb_contactor` init 1 = closed) |
| `channels.feed_m1`, `.feed_m4`, `.hopper_high`, `.hopper_low`, `.eol_pan`, `.feed_overload` | Fix 5d feed channels (names as in shared contract B, lowercase). All six in `io_map.json` = feed control on, none = off, 1-5 = startup error. `feed_m1`/`feed_m4` are outputs and must NOT have `"hold":true` (a stop or crash turns them OFF); the other four are inputs, logical true = active (use `active_low` in `io_map.json` for the polarity). Sim: `"init"` sets an input's level |
| `tz_offset_min` | local offset for lights (330 = IST) |

Real mode additionally needs `io.backend`, `modbus.config`, `watchdog.device`, `watchdog.timeout_s`; while any is `TODO_USER` (or missing) the daemon refuses to start and names the field.

## What is real and what is not
The build always uses the REAL storage (`daemon/storage`) and the REAL HAL (`daemon/hal`, sim backends in `--sim`). The tests use one test-only hook, `glue_test_fail_writes`, compiled with `-DGLUE_TEST_HOOKS` in the test build only. Optional real-mode fields: `clock.i2c_dev` (default empty = no RTC) and `clock.addr` (0x68).

## PL heartbeat (Fix 5e)
Optional channel `pl_heartbeat` (output) in `io_map.json`; config key `channels.pl_heartbeat` renames it. Present = the daemon toggles it once per HEALTHY tick (same place and same rule as the watchdog kick). Absent = no heartbeat (`/api/health` says `"pl_heartbeat":false`). Configured as an input = startup refused.
In real mode the channel must map to the heartbeat AXI GPIO bit 0 (contract: toggle at least every 2 s, PL timeout 10 s). The address is `TODO_USER` and is not invented here.

## The 27 channels (Fix 5f)
`daemon/main/sim/io_map.json` has the 27 output signals of contract B (`fan1`..`fan16`, `alarm_relay`, `buzzer`, `pad_pump`, `heater`, `light`, `feed_m1`, `feed_m4`, `gen_start`, `gen_stop`, `eb_contactor`, `gen_contactor`) and the inputs `eb_sense gen_sense hopper_high hopper_low eol_pan sump_float feed_overload estop_ok` (+ `pl_heartbeat`, `heater_hw_ok`). Sim only, no pins. `fan_count` up to 16 can be set with a PUT; `fan_count` above the number of `fanN` channels in the map is refused (error names the first missing one). Fan channels above `fan_count` are driven OFF every tick. `gen_stop` and `estop_ok` are in the map but not used by the daemon yet.


The revised simulation map has five independent manual feeder outputs only. No feeder inputs or automatic feed schedule/sequence are used. Logical relay bits are 21, 22, 27, 28 and 29.

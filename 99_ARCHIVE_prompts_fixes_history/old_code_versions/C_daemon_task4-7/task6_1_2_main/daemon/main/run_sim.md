# Running poultryd --sim on a PC

From the repo root (the folder that contains `daemon/`):

```sh
make -f daemon/main/main.mk sim          # builds ./poultryd  (gcc -std=c11 -Wall -Wextra -Werror)
make -f daemon/main/main.mk test-main    # builds and runs ./test_main (exit 0 = all pass)

mkdir -p sim_data
./poultryd --sim --selftest --config daemon/main/tests/stubs/sim/daemon.json   # PASS/FAIL
./poultryd --sim --foreground --config daemon/main/tests/stubs/sim/daemon.json
```
Signals: `kill -HUP <pid>` reload settings, `kill -USR1 <pid>` dump status to the log, `kill -TERM <pid>` clean shutdown.
The sample ramps 22 -> 40 degC over 120 s (`vsensor_ramp.csv`); watch alarms and fans change in the log.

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
| `tz_offset_min` | local offset for lights (330 = IST) |

Real mode additionally needs `io.backend`, `modbus.config`, `watchdog.device`, `watchdog.timeout_s`; while any is `TODO_USER` (or missing) the daemon refuses to start and names the field.

## Using real Part 1 / HAL instead of the stubs
`make -f daemon/main/main.mk sim STORAGE_MK=path/to/storage.mk HAL_SRCS="..." HAL_INC="-I..."`
(the tests need the stub HAL hooks `io_sim_*` and `clock_stub_set_ok`; with a real HAL build only `sim`.)

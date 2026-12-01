# CHANGES in this zip (Fix 5f: 27 channels in the sim map, 16 fans)

On top of Fix 5e. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `modules/`, `hal/`, `http/main/` were NOT changed.

## Edited
- `main/sim/io_map.json`: now carries the **27 output signals of contract B** (bits 0-26: `fan1`..`fan16`, `alarm_relay`, `buzzer`, `pad_pump`, `heater`, `light`, `feed_m1`, `feed_m4`, `gen_start`, `gen_stop`, `eb_contactor`, `gen_contactor`) + the **8 contract inputs** (`eb_sense`, `gen_sense`, `hopper_high`, `hopper_low`, `eol_pan`, `sump_float`, `feed_overload`, `estop_ok`) + the 2 existing extras `pl_heartbeat` (out) and `heater_hw_ok` (in). No pins, no addresses. (Before: 4 fans only.)
- `main/hal_glue.c` (`glue_write`): **one real bug found by the new test and fixed.** Fan channels ABOVE `fan_count` that exist in `io_map.json` are now driven OFF every tick. Before, only `fan1..fan_count` were written, so with 4 fans configured `fan5..fan8` stayed at their failsafe level ON (contract: F01..F08 ON) for ever. `glue_check_channels` was NOT changed (it already checks `fan1..fan_count`, so `fan_count` 16 on a 4-fan map is refused and names the missing channel).
- `main/tests/test_main.c`: +16 checks (`t_channels27`), 201 total. It reads the REAL `daemon/main/sim/io_map.json`.
- `http/tests/test_http.sh`: +15 checks (new instance on port 18084), 185 total.
- `main/run_sim.md`, `FIX_PROGRESS.md`, `README_START_HERE.md`, this file.

## Rules / decisions (owner: confirm or change)
1. **Names:** the map uses the names the daemon already reads (`pad_pump`, `light`, `sump_float`). Contract A writes `pad`. Not renamed: it would change glue defaults and many tests for no behaviour. A real `io_map.json` can use `pad` with `"channels":{"pad":"pad"}` in `daemon.json`.
2. **Failsafe levels in the sim map follow the contract default pattern:** `fan1..fan8` ON, `fan9..fan16` OFF, `gen_stop` OFF, `feed_m1/m4` OFF, ATS outputs `hold`. **Not followed:** contract B says `buzzer` and `alarm_relay` failsafe ON; the sim map keeps them OFF (as in 5e) because the owner has not decided (`review/17`, item 3). One-word change per channel when decided.
3. **`gen_stop` and `estop_ok` exist in the map but nothing in the daemon reads or drives them yet** (generator stop and e-stop input are not wired). They are listed so the map is complete; wiring is a later fix. `gen_stop` is not part of the "all 5 or none" power set.
4. Spare output bits 27-31 are not named channels (nothing invented).
5. `heater_hw_ok` is NOT in contract B (the daemon needs it); kept.

## Tests (all run)
core 92, HAL 11, modules 40, storage 44, main loop **201**, HTTP **185**, `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, main loop under ASan+UBSan 201/201.
Break test: with the `glue_write` change removed, check `27ch B` fails (fan5..fan8 ON); restored.

Run: `cd code/3_DEVICE_board/daemon && make test-all`

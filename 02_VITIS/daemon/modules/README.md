# Task 7 -- Alarms, power (ATS) and legacy feed state machine

> **Manual-feeder revision note (2026-11):** The `feed.c` / `feed_wire.c` state machine and its sensor-driven tests are retained as legacy reference material only. The active `poultryd` control path does not invoke that sequencer. The current five motors (`main_feeder`, `feed_line1` … `feed_line4`) are independent output-only manual ON/OFF channels; no hopper, pan, overload input, feed schedule, cycle timer, or automatic restart controls them. Do not use the legacy section below as the live feeder wiring or behavior specification. See `08_DOCS_current/MANUAL_FEEDER_CHANGE.md` (or the integrated project handoff) for the current design.

C11 modules in the pure `tick` style: no globals, no I/O, no malloc, time passed in as `now_ms`.

    cd daemon && make test        # builds with -Wall -Wextra -Wpedantic -Werror, prints PASS/FAIL per scenario

    daemon/
      include/contract_assumed.h   <-- STAND-IN for the Shared Contract (see below)
      modules/alarms.{h,c}
      modules/power.{h,c}
      modules/feed.{h,c}
      tests/test_{alarms,power,feed}.c, t.h
      Makefile

Result at hand-over: alarms 12/12, power 14/14, feed 14/14 scenarios PASS.

## IMPORTANT: the Shared Contract was not available

Task 7 says "Read the Shared Contract", but no contract file was provided. I did NOT
invent the real one; everything I assumed is isolated in `include/contract_assumed.h`
plus the `*_cfg_t / *_state_t / *_in_t / *_out_t` structs in each module header.
Assumptions made:

* signature `void X_tick(const X_cfg_t*, X_state_t*, const X_in_t*, X_out_t*)`
* `now_ms` is a wrapping `uint32_t` ms counter, all comparisons wrap-safe
* ack / mute / reset are levels, edge-detected inside the module
* sensors arrive as plain values/booleans plus a `valid` flag
* alarm levels `LEVEL_WARNING` / `LEVEL_CRITICAL`

When the real contract is known, expect to adapt names/types in the headers and the
glue between modules; the state-machine logic and tests should carry over.

## (a) alarms.c
CRITICAL/WARNING, delay-on/off, hysteresis (HIGH/LOW/DIGITAL kinds), latch or auto-clear,
acknowledge, mute (ends on new alarm or optional timeout for unacked CRITICAL), de-duplication
(one RAISED per activation + `dedup_group`), buzzer patterns (critical fast / warning slow,
silent when acked or muted), alarm relay (critical, optionally warning; unaffected by ack/mute;
wire fail-safe), invalid-sensor handling (`fault_on_invalid` or hold-last).

## (b) power.c  -- ATS
GRID -> GRID_FAIL_DEBOUNCE -> GEN_START (attempt timeout, retry pause, max attempts) ->
GEN_STABILISE -> OPEN_EB -> BREAK (break-before-make) -> CLOSE_GEN -> ON_GEN ->
GRID_RETURN_DEBOUNCE -> OPEN_GEN -> BREAK -> CLOSE_EB -> COOLDOWN -> GRID.
Also: GEN_LOCKOUT (all starts failed; EB never opened so grid side stays up; reset or auto-retry),
FAULT (contactor failed to open/close, or interlock violation; latched until reset),
abort when grid returns mid-start, recovery when the generator trips under load,
staggered load restart (`load_settle_ms + i*load_stagger_ms`, `gen_load_mask` on generator).
Since Fix 5g-4: input `manual_start` keeps the generator run request ON while the ATS is in GRID / GRID_FAIL_DEBOUNCE (operator test run). It never moves a contactor and is ignored in every other state (LOCKOUT / FAULT need `reset_cmd`).

### Interlock
**Software interlock** (`power_interlock_filter`, applied to the final outputs regardless of what
the state machine asks): EB and GEN are never granted together; a close is granted only after the
other output has been OFF for `bbm_ms` and (if wired) its aux contact reads open; after boot both are
treated as "just opened". Both aux contacts reading closed => outputs OFF + FAULT.

**Hardware interlock is ALSO MANDATORY.** Use mechanically interlocked contactors / a changeover
switch and/or wire each coil through the other's NC auxiliary contact. Software can hang or be
mis-flashed; this module is a diagnostic/convenience layer, NOT a safety function. Closing grid and
generator together can destroy equipment and kill people.

Mutation note: skipping the BBM wait inside the state machine alone does not change the *outputs*,
because the filter independently enforces it (defence in depth); breaking the filter is caught by
the dedicated filter unit test and the plant-level monitor.

## (c) Legacy `feed.c` reference only — not used by the live manual feeder controller
Interpretation (stated because the contract was missing): M1 = silo auger fills line hopper;
M4 = distribution line to pans. `hopper_low` requests a cycle, `hopper_high` / end-of-line `pan_full`
end it.
* start: M4 (downstream) first, M1 after `downstream_lead_ms`
* stop: M1 (upstream) first, M4 runs on `run_on_ms` (pan-full uses `pan_full_run_on_ms`)
* blocks (generator running, extreme heat w/ hysteresis, sensor fault, no clock, operator hold "manual" since Fix 5g-3) stop both motors
  immediately and are not counted as failures
* failure = motor fault input, missing run feedback, or `max_run_ms` without reaching a stop
  condition -> retry once after `retry_pause_ms`, second failure => latched ALARM until reset
* min OFF per motor, max starts per rolling hour, schedule windows (incl. wrap past midnight)
* self-checks: hopper HIGH+LOW both active, invalid sensors, invalid temp/time, pan stuck "full"

## Known limits / decisions to confirm
* After a boot the first motor start / contactor close is deliberately delayed (min-off / bbm).
* `grid_ok` / `gen_ok` are assumed already filtered by the caller; a 1-tick `grid_ok` drop sheds loads.
* Feed start uses `hopper_low` as the trigger; if your site triggers on pan-empty instead, change `FEED_IDLE`.

## Fix 5g-5: per-channel acknowledge
`alarm_in_t.ack_mask` (bit i = channel i): acknowledges exactly those channels in the tick it is set (ACTIVE-unacked becomes acked, RTN is cleared). It is a per-tick request, not an edge: the caller sets it for one tick only. `ack_cmd` (acknowledge all, edge) is unchanged. A channel that is idle, pending or already acked is left alone and emits nothing. Test: `ack_mask` scenario in `tests/test_alarms.c`.

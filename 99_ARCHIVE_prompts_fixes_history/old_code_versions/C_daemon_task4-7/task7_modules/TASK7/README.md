# Task 7 -- Alarms, power (ATS) and feed state machines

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

## (c) feed.c
Interpretation (stated because the contract was missing): M1 = silo auger fills line hopper;
M4 = distribution line to pans. `hopper_low` requests a cycle, `hopper_high` / end-of-line `pan_full`
end it.
* start: M4 (downstream) first, M1 after `downstream_lead_ms`
* stop: M1 (upstream) first, M4 runs on `run_on_ms` (pan-full uses `pan_full_run_on_ms`)
* blocks (generator running, extreme heat w/ hysteresis, sensor fault, no clock) stop both motors
  immediately and are not counted as failures
* failure = motor fault input, missing run feedback, or `max_run_ms` without reaching a stop
  condition -> retry once after `retry_pause_ms`, second failure => latched ALARM until reset
* min OFF per motor, max starts per rolling hour, schedule windows (incl. wrap past midnight)
* self-checks: hopper HIGH+LOW both active, invalid sensors, invalid temp/time, pan stuck "full"

## Known limits / decisions to confirm
* After a boot the first motor start / contactor close is deliberately delayed (min-off / bbm).
* `grid_ok` / `gen_ok` are assumed already filtered by the caller; a 1-tick `grid_ok` drop sheds loads.
* Feed start uses `hopper_low` as the trigger; if your site triggers on pan-empty instead, change `FEED_IDLE`.

# Task 6.1.2 report
See contract_assumptions.md (assumptions), run_sim.md (how to run). daemon_api.h is exactly as specified (unchanged).
Changes wanted in core/hal (not applied): core could expose a lead-fan setter for restoring `lead_fan`; core `sump` debounce vs. raw float: daemon masks on the raw float immediately.
Tests: 64 checks (cmdq matrix/expiry/overflow/masks, loop in sim: ramp, dropout, watchdog, late tick, SIGHUP/SIGTERM, API: put_settings, precedence, events paging, JSON validity, clock-bad age hold) all pass against the stubs.

#ifndef POWER_WIRE_H
#define POWER_WIRE_H
/* Fix 5c: connects modules/power.c (grid / generator ATS state machine) to the engine.
 * - inputs: grid_ok / gen_ok (EB_SENSE / GEN_SENSE, already filtered voltage-OK flags); no contactor aux feedback exists in the
 *   shared contract B, so use_feedback = false (the module then confirms a contactor by its own command + travel time).
 * - outputs: EB contactor, GEN contactor, gen_start (run request). They are "hold" channels in io_map.json (see hal/io.h).
 * - staggered load restart: while a source change is in progress ("gate") the fans are released load by load and pad / heater /
 *   light only after all loads are back. Outside a source change nothing is gated: a normal daemon restart never stops a fan.
 * Pure tick style like the module: no I/O in here. */
#include <stdbool.h>
#include <stdint.h>
#include "power.h"
#include "core.h"

#define PW_LOADS 8                               /* load k = fans k and k+8 (F01+F09, F02+F10, ...) */
#define PW_ALM_GEN_START_FAIL (1u << 6)           /* alarm bits above the 6 core bits (CORE_ALM_*) */
#define PW_ALM_ATS_FAULT      (1u << 7)
#define PW_ALM_GRID_FAIL      (1u << 8)

typedef struct {
	bool enabled;                                /* all 5 power channels exist in io_map.json */
	power_cfg_t cfg; power_state_t st; power_out_t out;
	bool grid_ok, gen_ok;                        /* last GOOD input values (a failed read keeps the old value) */
	bool gate;                                   /* staggered restart in progress */
	bool changed; ats_state_t prev_state;        /* state changed in the last pw_tick */
	bool prev_gen_start;
	int64_t last_transfer_utc;                   /* 0 = none since boot (not persisted: storage layer is frozen) */
	bool manual_run; uint32_t manual_since_ms, manual_dur_ms;   /* Fix 5g-4: operator generator test run (monotonic clock) */
	bool reset_pending;                          /* Fix 5g-4: one-shot reset_power request, consumed by the next pw_tick */
	char why[96];                                /* reason of the last refused request */
} power_wire_t;

void pw_init(power_wire_t *w, bool enabled);
/* Call once before the first pw_tick with the LEVELS READ BACK from the held outputs.
 * Returns 0 nothing closed (normal start), 1 EB closed, 2 GEN closed (resume ON_GEN), 3 both closed (FAULT, both are opened). */
int  pw_boot_sync(power_wire_t *w, uint32_t now_ms, bool grid_ok, bool gen_ok, bool eb, bool gen, bool gen_start);
void pw_tick(power_wire_t *w, uint32_t now_ms, int64_t utc, bool reset);   /* uses w->grid_ok / w->gen_ok */
void pw_gate(const power_wire_t *w, core_outputs_t *o, uint8_t fan_count); /* apply the staggered restart to the outputs */
uint32_t pw_alarm_bits(const power_wire_t *w);
/* Fix 5d: true while the feed must not run: ATS not in plain GRID (grid lost, generator, source change) or the staggered restart is in progress. */
bool pw_feed_blocked(const power_wire_t *w);
/* Fix 5g-4: operator requests. 0 = accepted, 1 = refused (reason in w->why). Both only change a REQUEST to the ATS state machine: the
 * contactors, the interlock and the break-before-make gap stay entirely under power.c.
 * pw_request_start: generator TEST RUN = run request ON for dur_s seconds while the ATS is on grid (GRID / GRID_FAIL_DEBOUNCE). No transfer.
 * pw_request_reset: clears FAULT or GEN_LOCKOUT (the module then goes through BREAK / a new start attempt). Refused when there is nothing to reset. */
int  pw_request_start(power_wire_t *w, uint32_t now_ms, uint32_t dur_s);
int  pw_request_reset(power_wire_t *w);
uint32_t pw_manual_left_s(const power_wire_t *w, uint32_t now_ms);   /* seconds left of the test run, 0 = none */
const char *pw_state_name(ats_state_t s);
const char *pw_fault_name(ats_fault_t f);
const char *pw_source_name(const power_wire_t *w);   /* "EB" | "GEN" | "NONE" (nothing confirmed supplying) */
#endif

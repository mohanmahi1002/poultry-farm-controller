/*
 * contract_assumed.h -- STAND-IN for the Shared Contract.
 *
 * The real Shared Contract was not available when Task 7 was written.
 * Everything the three modules need from the contract is concentrated here,
 * so swapping in the real header means editing this one file.
 *
 * Assumed conventions (match the "pure tick" style):
 *   - void X_tick(const X_cfg_t *cfg, X_state_t *st, const X_in_t *in, X_out_t *out);
 *   - No globals, no I/O, no malloc, no clock reads. Time arrives as in->now_ms.
 *   - now_ms is a free-running uint32_t millisecond counter. It wraps after
 *     ~49.7 days; ALL comparisons use wrap-safe unsigned subtraction.
 *   - Booleans are levels. Commands that act on an edge (ack, mute, reset)
 *     are edge-detected inside the module, so the caller may hold them.
 *   - Tick period is not assumed; modules work for any period well below
 *     the shortest configured time.
 */
#ifndef CONTRACT_ASSUMED_H
#define CONTRACT_ASSUMED_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef uint32_t ms_t;

static inline uint32_t ms_elapsed(ms_t now, ms_t since)
{
    return (uint32_t)(now - since);
}

/* True when at least dur ms have passed since 'since' (wrap-safe). */
static inline bool ms_reached(ms_t now, ms_t since, uint32_t dur)
{
    return ms_elapsed(now, since) >= dur;
}

typedef enum {
    LEVEL_WARNING  = 0,
    LEVEL_CRITICAL = 1
} alarm_level_t;

#endif /* CONTRACT_ASSUMED_H */

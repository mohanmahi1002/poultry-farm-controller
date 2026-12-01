#ifndef POULTRY_CLOCK_POLICY_H
#define POULTRY_CLOCK_POLICY_H
#include <stdint.h>
#include <stdlib.h>

/* 2024-01-01 cutoff; accept a previous board clock from 2017 through 2100.
 * A maximum 10-year correction allows the documented 2018 boot clock to be
 * corrected to the Google server time while rejecting arbitrary epoch values. */
#define POULTRY_SERVER_TIME_MIN ((int64_t)1704067200)
#define POULTRY_CLOCK_PREVIOUS_MIN ((int64_t)1483228800)
#define POULTRY_CLOCK_TIME_MAX ((int64_t)4102444799)
#define POULTRY_CLOCK_MAX_SKEW ((int64_t)315576000)
#define POULTRY_CLOCK_ADJUST_THRESHOLD 5

static inline int poultry_clock_should_adjust(int64_t server_time, int64_t previous_time)
{
    if (server_time <= POULTRY_SERVER_TIME_MIN || server_time > POULTRY_CLOCK_TIME_MAX) return 0;
    if (previous_time < POULTRY_CLOCK_PREVIOUS_MIN || previous_time > POULTRY_CLOCK_TIME_MAX) return 0;
    int64_t skew = server_time >= previous_time ? server_time - previous_time : previous_time - server_time;
    if (skew <= POULTRY_CLOCK_ADJUST_THRESHOLD || skew > POULTRY_CLOCK_MAX_SKEW) return 0;
    return 1;
}
#endif

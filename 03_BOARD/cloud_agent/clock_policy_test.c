#include "clock_policy.h"
#include <stdio.h>
static int pass, fail;
static void check(int condition, const char *name) { if (condition) { pass++; printf("PASS %s\n", name); } else { fail++; printf("FAIL %s\n", name); } }
int main(void)
{
    const int64_t t2026 = 1795300000;
    check(poultry_clock_should_adjust(t2026, 1514764800), "2018 boot clock can sync to 2026 server_time");
    check(!poultry_clock_should_adjust(1704067200, 1704067200), "server_time must be after 2024-01-01");
    check(!poultry_clock_should_adjust(t2026, t2026 - 5), "five-second difference is ignored");
    check(poultry_clock_should_adjust(t2026, t2026 - 6), "difference above five seconds is adjusted");
    check(!poultry_clock_should_adjust(0, t2026), "zero server time is rejected");
    check(!poultry_clock_should_adjust(4102444800LL, t2026), "server time beyond 2100 is rejected");
    check(!poultry_clock_should_adjust(t2026, 0), "uninitialized previous clock is rejected");
    check(!poultry_clock_should_adjust(t2026, 1104537600), "implausibly old previous clock is rejected");
    check(!poultry_clock_should_adjust(t2026, t2026 - POULTRY_CLOCK_MAX_SKEW - 1), "correction beyond ten years is rejected");
    printf("RESULT: %d passed, %d failed\n", pass, fail);
    return fail ? 1 : 0;
}

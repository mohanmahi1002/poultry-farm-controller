/* t.h -- minimal scenario test harness: prints PASS/FAIL per scenario. */
#ifndef T_H
#define T_H
#include <stdio.h>
#include <string.h>

static int  t_scen_total, t_scen_fail, t_cur_fail;
static const char *t_cur_name;

static void t_begin(const char *name) { t_cur_name = name; t_cur_fail = 0; }

#define T_CHECK(cond, msg) do { \
    if (!(cond)) { t_cur_fail++; printf("        check failed: %s  (%s:%d)\n", (msg), __FILE__, __LINE__); } \
} while (0)

static void t_end(void)
{
    t_scen_total++;
    if (t_cur_fail) { t_scen_fail++; printf("[FAIL] %s\n", t_cur_name); }
    else            { printf("[PASS] %s\n", t_cur_name); }
}

static int t_summary(const char *suite)
{
    printf("== %s: %d scenarios, %d passed, %d failed\n", suite,
           t_scen_total, t_scen_total - t_scen_fail, t_scen_fail);
    return t_scen_fail ? 1 : 0;
}
#endif

#include "power.h"
#include "t.h"

#define DT 100u

typedef struct {
    power_cfg_t cfg; power_state_t st; power_in_t in; power_out_t out;
    ms_t t;
    /* plant */
    bool grid;                 /* grid physically healthy        */
    int  gen_fail_attempts;    /* number of start attempts that will NOT produce gen_ok */
    bool gen_dead;             /* generator never starts         */
    bool gen_trip;             /* force gen_ok false while running */
    uint32_t spinup_ms;
    bool eb_stuck_closed, gen_stuck_closed;
    uint32_t travel_ms;
    /* plant internals */
    bool gs_prev, attempt_ok; ms_t gs_rise;
    bool eb_phys, gen_phys; ms_t eb_chg, gen_chg;
    int  start_edges;
    /* monitor */
    int  both_on_ticks, bbm_violations, both_fb_ticks;
    bool gen_close_ever;
    ms_t t_eb_off, t_gen_on, t_gen_off, t_eb_on, t_gen_start_rise, t_gen_start_fall;
    bool eb_prev, gen_prev;
    bool gen_start_prev;
    ms_t eb_off_at, gen_off_at;      /* last falling edges */
    ms_t min_gap_eb_to_gen, min_gap_gen_to_eb;
} sim_t;

static void cfg_default(power_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->grid_fail_debounce_ms = 3000;
    c->gen_start_timeout_ms  = 5000;
    c->gen_retry_pause_ms    = 2000;
    c->gen_max_attempts      = 3;
    c->gen_stabilise_ms      = 4000;
    c->gen_loss_debounce_ms  = 1000;
    c->bbm_ms                = 1000;
    c->contactor_timeout_ms  = 3000;
    c->contactor_travel_ms   = 300;
    c->grid_return_debounce_ms = 5000;
    c->gen_cooldown_ms       = 6000;
    c->use_feedback          = true;
    c->n_loads               = 4;
    c->load_settle_ms        = 1000;
    c->load_stagger_ms       = 2000;
    c->gen_load_mask         = 0x05;      /* loads 0 and 2 only */
}

static void sim_init(sim_t *s)
{
    memset(s, 0, sizeof *s);
    cfg_default(&s->cfg);
    s->grid = true;
    s->spinup_ms = 3000;
    s->travel_ms = 300;
    s->t = 10000;
    s->min_gap_eb_to_gen = s->min_gap_gen_to_eb = 0xFFFFFFFFu;
    s->eb_off_at = s->gen_off_at = 0;
    s->eb_prev = s->gen_prev = false;
}

static void tick(sim_t *s)
{
    /* ---- plant -> inputs ---- */
    s->in.now_ms = s->t;
    s->in.grid_ok = s->grid;
    bool gen_running = s->gs_prev && s->attempt_ok && !s->gen_dead &&
                       ms_reached(s->t, s->gs_rise, s->spinup_ms) && !s->gen_trip;
    s->in.gen_ok = gen_running;
    s->in.eb_fb_closed  = s->eb_phys;
    s->in.gen_fb_closed = s->gen_phys;

    power_tick(&s->cfg, &s->st, &s->in, &s->out);

    /* ---- monitor invariants ---- */
    if (s->out.eb_close && s->out.gen_close) s->both_on_ticks++;
    if (s->eb_phys && s->gen_phys)           s->both_fb_ticks++;
    if (s->out.gen_close) s->gen_close_ever = true;
    if (s->eb_prev && !s->out.eb_close)   s->eb_off_at  = s->t;
    if (s->gen_prev && !s->out.gen_close) s->gen_off_at = s->t;
    if (!s->eb_prev && s->out.eb_close) {
        s->t_eb_on = s->t;
        if (s->gen_off_at) {
            uint32_t g = ms_elapsed(s->t, s->gen_off_at);
            if (g < s->min_gap_gen_to_eb) s->min_gap_gen_to_eb = g;
            if (g < s->cfg.bbm_ms) s->bbm_violations++;
        }
    }
    if (!s->gen_prev && s->out.gen_close) {
        s->t_gen_on = s->t;
        if (s->eb_off_at) {
            uint32_t g = ms_elapsed(s->t, s->eb_off_at);
            if (g < s->min_gap_eb_to_gen) s->min_gap_eb_to_gen = g;
            if (g < s->cfg.bbm_ms) s->bbm_violations++;
        }
    }
    if (s->eb_prev && !s->out.eb_close) s->t_eb_off = s->t;
    if (s->gen_prev && !s->out.gen_close) s->t_gen_off = s->t;
    if (!s->gen_start_prev && s->out.gen_start) { s->t_gen_start_rise = s->t; s->start_edges++; }
    if (s->gen_start_prev && !s->out.gen_start)   s->t_gen_start_fall = s->t;
    s->eb_prev = s->out.eb_close; s->gen_prev = s->out.gen_close; s->gen_start_prev = s->out.gen_start;

    /* ---- outputs -> plant ---- */
    if (s->out.gen_start && !s->gs_prev) {
        s->gs_rise = s->t;
        if (s->gen_fail_attempts > 0) { s->gen_fail_attempts--; s->attempt_ok = false; }
        else s->attempt_ok = true;
    }
    s->gs_prev = s->out.gen_start;

    bool want_eb = s->out.eb_close, want_gen = s->out.gen_close;
    if (s->eb_stuck_closed && s->eb_phys) want_eb = true;
    if (s->gen_stuck_closed && s->gen_phys) want_gen = true;
    if (want_eb != s->eb_phys && ms_reached(s->t, s->eb_chg, s->travel_ms)) { s->eb_phys = want_eb; }
    if (want_gen != s->gen_phys && ms_reached(s->t, s->gen_chg, s->travel_ms)) { s->gen_phys = want_gen; }

    s->t += DT;
}
/* Wrapper: records when each coil command last changed (drives contactor travel time). */
static bool last_eb_cmd, last_gen_cmd;
static void step(sim_t *s)
{
    /* record command change times for travel model */
    if (s->out.eb_close  != last_eb_cmd)  { s->eb_chg  = s->t; last_eb_cmd  = s->out.eb_close; }
    if (s->out.gen_close != last_gen_cmd) { s->gen_chg = s->t; last_gen_cmd = s->out.gen_close; }
    tick(s);
}
static void run(sim_t *s, uint32_t ms) { for (uint32_t e = 0; e < ms; e += DT) step(s); }

static void run_until_state(sim_t *s, ats_state_t st, uint32_t max_ms)
{
    for (uint32_t e = 0; e < max_ms && s->out.state != st; e += DT) step(s);
}

static void common_checks(sim_t *s)
{
    T_CHECK(s->both_on_ticks == 0, "EB and GEN outputs never ON together");
    T_CHECK(s->both_fb_ticks == 0, "contactors never both physically closed");
    T_CHECK(s->bbm_violations == 0, "break-before-make gap always >= bbm_ms");
}

static void sim_start_on_grid(sim_t *s)
{
    sim_init(s);
    last_eb_cmd = last_gen_cmd = false;
    run(s, 4000);                  /* boot: waits bbm, closes EB */
}

/* ------------------------------------------------------------------------ */

static void sc_boot(void)
{
    t_begin("boot on healthy grid: EB closes only after bbm, GEN never");
    sim_t s; sim_init(&s); last_eb_cmd = last_gen_cmd = false;
    run(&s, 500);
    T_CHECK(!s.out.eb_close, "EB held off during boot bbm window");
    run(&s, 2000);
    T_CHECK(s.out.eb_close && s.out.state == ATS_GRID && s.out.on_grid, "EB closed, on grid");
    T_CHECK(!s.out.gen_start && !s.out.gen_close, "gen idle");
    common_checks(&s);
    t_end();
}

static void sc_flicker(void)
{
    t_begin("grid flicker shorter than debounce: no generator start");
    sim_t s; sim_start_on_grid(&s);
    s.grid = false; run(&s, 2000); s.grid = true; run(&s, 10000);
    T_CHECK(s.start_edges == 0, "generator never requested");
    T_CHECK(s.out.state == ATS_GRID && s.out.eb_close, "still on grid with EB closed");
    common_checks(&s);
    t_end();
}

static void sc_full_transfer(void)
{
    t_begin("full sequence: fail -> start -> stabilise -> open EB -> BBM -> close GEN -> return -> cooldown");
    sim_t s; sim_start_on_grid(&s);
    ms_t t_fail = s.t;
    s.grid = false;
    run_until_state(&s, ATS_ON_GEN, 40000);
    T_CHECK(s.out.state == ATS_ON_GEN && s.out.gen_close && s.out.on_gen, "ends ON_GEN");
    T_CHECK(ms_elapsed(s.t_gen_start_rise, t_fail) >= 3000, "gen start not before grid-fail debounce (3 s)");
    T_CHECK(ms_elapsed(s.t_eb_off, s.t_gen_start_rise) >= 3000 + 4000, "EB opened only after gen ok (spinup 3 s) + stabilise 4 s");
    T_CHECK(ms_elapsed(s.t_gen_on, s.t_eb_off) >= s.cfg.bbm_ms, "GEN closed >= bbm after EB opened");
    T_CHECK(s.min_gap_eb_to_gen >= 1000, "measured EB->GEN dead time >= 1 s");
    T_CHECK(s.out.gen_start, "generator still requested");

    /* return */
    run(&s, 3000);
    ms_t t_ret = s.t;
    s.grid = true;
    run(&s, 4000);
    T_CHECK(s.out.gen_close && !s.out.eb_close, "stays on GEN during return debounce (4 s < 5 s)");
    run_until_state(&s, ATS_COOLDOWN, 20000);
    T_CHECK(s.out.state == ATS_COOLDOWN && s.out.eb_close && !s.out.gen_close, "back on EB, GEN open");
    T_CHECK(ms_elapsed(s.t_gen_off, t_ret) >= 5000, "GEN opened only after grid-return debounce");
    T_CHECK(ms_elapsed(s.t_eb_on, s.t_gen_off) >= s.cfg.bbm_ms, "EB closed >= bbm after GEN opened");
    T_CHECK(s.out.gen_start, "gen still running during cooldown");
    run(&s, 5000);
    T_CHECK(s.out.gen_start, "still running before cooldown (6 s) ends");
    run(&s, 2500);
    T_CHECK(!s.out.gen_start && s.out.state == ATS_GRID, "gen stopped after cooldown, state GRID");
    common_checks(&s);
    t_end();
}

static void sc_retry_success(void)
{
    t_begin("start retries: 2 failed attempts then success");
    sim_t s; sim_start_on_grid(&s);
    s.gen_fail_attempts = 2;
    s.grid = false;
    run_until_state(&s, ATS_ON_GEN, 80000);
    T_CHECK(s.out.state == ATS_ON_GEN, "reaches ON_GEN");
    T_CHECK(s.start_edges == 3, "exactly 3 start attempts");
    T_CHECK(!s.out.alarm_gen_start_fail, "no lockout alarm");
    common_checks(&s);
    t_end();
}

static void sc_lockout(void)
{
    t_begin("all attempts fail: LOCKOUT alarm, EB stays closed, recovers on grid return");
    sim_t s; sim_start_on_grid(&s);
    s.gen_dead = true;
    bool eb_dropped = false;
    s.grid = false;
    for (int i = 0; i < 400; i++) { step(&s); if (!s.out.eb_close) eb_dropped = true; }
    T_CHECK(s.out.state == ATS_GEN_LOCKOUT && s.out.alarm_gen_start_fail, "in LOCKOUT with alarm");
    T_CHECK(s.start_edges == 3, "exactly max_attempts (3) tries");
    T_CHECK(!s.out.gen_start, "start request released in lockout");
    T_CHECK(!eb_dropped, "EB never opened (grid side kept)");
    s.grid = true; run(&s, 6000);
    T_CHECK(s.out.state == ATS_GRID && !s.out.alarm_gen_start_fail, "grid return clears lockout");
    common_checks(&s);
    t_end();
}

static void sc_lockout_reset(void)
{
    t_begin("lockout manual reset starts a new round of attempts");
    sim_t s; sim_start_on_grid(&s);
    s.gen_dead = true; s.grid = false;
    run(&s, 40000);
    T_CHECK(s.out.state == ATS_GEN_LOCKOUT, "locked out");
    s.gen_dead = false;
    s.in.reset_cmd = true; run(&s, 200); s.in.reset_cmd = false;
    run_until_state(&s, ATS_ON_GEN, 40000);
    T_CHECK(s.out.state == ATS_ON_GEN, "recovers onto generator after reset");
    common_checks(&s);
    t_end();
}

static void sc_abort_start(void)
{
    t_begin("grid returns while generator is starting: abort, EB never opened");
    sim_t s; sim_start_on_grid(&s);
    s.grid = false; run(&s, 4500);
    T_CHECK(s.out.gen_start, "generator requested");
    bool dropped = false;
    s.grid = true;
    for (int i = 0; i < 200; i++) { step(&s); if (!s.out.eb_close) dropped = true; }
    T_CHECK(s.out.state == ATS_GRID && !s.out.gen_start, "back in GRID, gen request off");
    T_CHECK(!dropped && !s.gen_close_ever, "EB stayed closed, GEN never closed");
    common_checks(&s);
    t_end();
}

static void sc_eb_stuck(void)
{
    t_begin("EB welded closed: FAULT, GEN never closes, reset retries safely");
    sim_t s; sim_start_on_grid(&s);
    s.eb_stuck_closed = true;
    s.grid = false;
    run(&s, 30000);
    T_CHECK(s.out.state == ATS_FAULT && s.out.fault == ATS_FAULT_EB_OPEN && s.out.alarm_fault, "FAULT EB_OPEN");
    T_CHECK(!s.gen_close_ever, "GEN output never turned on");
    T_CHECK(!s.out.eb_close && !s.out.gen_close, "both outputs off in FAULT");
    s.in.reset_cmd = true; run(&s, 200); s.in.reset_cmd = false;
    run(&s, 30000);
    T_CHECK(!s.gen_close_ever, "still never closes GEN while EB reads closed");
    T_CHECK(s.out.state == ATS_FAULT, "faults again");
    common_checks(&s);
    t_end();
}

static void sc_both_fb(void)
{
    t_begin("both feedbacks closed: INTERLOCK fault, outputs off");
    sim_t s; sim_start_on_grid(&s);
    s.gen_phys = true;                      /* external fault: gen contactor closed by hand */
    run(&s, 500);
    T_CHECK(s.out.state == ATS_FAULT && s.out.fault == ATS_FAULT_INTERLOCK, "INTERLOCK fault");
    T_CHECK(!s.out.eb_close && !s.out.gen_close, "both outputs off");
    t_end();
}

static void sc_filter(void)
{
    t_begin("interlock filter: unit tests of grants");
    power_cfg_t c; cfg_default(&c);
    power_state_t st; memset(&st, 0, sizeof st);
    power_in_t in; memset(&in, 0, sizeof in);
    bool ge, gg;
    in.now_ms = 100000;
    T_CHECK(power_interlock_filter(&c, &st, &in, true, true, &ge, &gg) && !ge && !gg, "both wanted -> none, conflict");
    st.eb_cmd = true; st.eb_cmd_since = 99500;
    power_interlock_filter(&c, &st, &in, false, true, &ge, &gg);
    T_CHECK(!gg, "GEN denied while EB is still ON");
    st.eb_cmd = false; st.eb_cmd_since = 99500;             /* off only 500 ms */
    power_interlock_filter(&c, &st, &in, false, true, &ge, &gg);
    T_CHECK(!gg, "GEN denied before bbm elapsed");
    st.eb_cmd_since = 98900;                                 /* off 1100 ms */
    power_interlock_filter(&c, &st, &in, false, true, &ge, &gg);
    T_CHECK(gg, "GEN granted after bbm");
    in.eb_fb_closed = true;
    power_interlock_filter(&c, &st, &in, false, true, &ge, &gg);
    T_CHECK(!gg, "GEN denied while EB aux still reads closed");
    t_end();
}

static void sc_loads(void)
{
    t_begin("staggered load restart (grid: all loads in order; gen: only allowed loads)");
    sim_t s; sim_init(&s); last_eb_cmd = last_gen_cmd = false;
    uint8_t prev = 0; bool mono = true, one_at_a_time = true; ms_t t_first = 0;
    for (int i = 0; i < 200; i++) {
        step(&s);
        uint8_t m = s.out.load_mask;
        if ((prev & ~m) != 0) mono = false;
        uint8_t added = (uint8_t)(m & ~prev);
        if (added && (added & (added - 1))) one_at_a_time = false;
        if (m && !t_first) t_first = s.t;
        prev = m;
    }
    T_CHECK(mono, "mask only grows while supply is steady");
    T_CHECK(one_at_a_time, "one load added per step");
    T_CHECK(s.out.load_mask == 0x0F, "all 4 loads on after 1 s + 3*2 s");

    /* on generator */
    s.grid = false;
    run_until_state(&s, ATS_ON_GEN, 40000);
    T_CHECK(s.out.load_mask == 0, "loads dropped at once through the transfer");
    run(&s, 10000);
    T_CHECK(s.out.load_mask == 0x05, "only gen_load_mask loads (0 and 2) on generator");
    /* back to grid */
    s.grid = true;
    run_until_state(&s, ATS_COOLDOWN, 30000);
    T_CHECK(s.out.load_mask == 0, "loads off during retransfer");
    run(&s, 1500);
    T_CHECK(s.out.load_mask == 0x01, "after settle only load 0");
    run(&s, 2000);
    T_CHECK(s.out.load_mask == 0x03, "then load 1");
    common_checks(&s);
    t_end();
}

static void sc_gen_lost(void)
{
    t_begin("generator trips while on GEN (grid still down): recovers via new start");
    sim_t s; sim_start_on_grid(&s);
    s.grid = false;
    run_until_state(&s, ATS_ON_GEN, 40000);
    s.gen_trip = true; run(&s, 3000);
    T_CHECK(!s.out.gen_close && s.out.load_mask == 0, "GEN opened, loads off");
    s.gen_trip = false; s.gen_fail_attempts = 1;
    run_until_state(&s, ATS_ON_GEN, 80000);
    T_CHECK(s.out.state == ATS_ON_GEN, "back on generator after restart");
    common_checks(&s);
    t_end();
}

static void sc_cooldown_fail(void)
{
    t_begin("grid fails again during cooldown: re-transfers to running generator");
    sim_t s; sim_start_on_grid(&s);
    s.grid = false; run_until_state(&s, ATS_ON_GEN, 40000);
    s.grid = true; run_until_state(&s, ATS_COOLDOWN, 30000);
    run(&s, 1000);
    s.grid = false;
    run_until_state(&s, ATS_ON_GEN, 40000);
    T_CHECK(s.out.state == ATS_ON_GEN && s.out.gen_start, "on gen again, gen kept running");
    common_checks(&s);
    t_end();
}

static void sc_nofb(void)
{
    t_begin("no-feedback mode: timed confirmation still sequences safely");
    sim_t s; sim_init(&s); last_eb_cmd = last_gen_cmd = false;
    s.cfg.use_feedback = false;
    run(&s, 4000);
    s.grid = false;
    run_until_state(&s, ATS_ON_GEN, 60000);
    T_CHECK(s.out.state == ATS_ON_GEN, "reaches ON_GEN using travel timers");
    common_checks(&s);
    t_end();
}

/* ---- Fix 5g-4: operator test run (manual_start input) ---- */
static void sc_manual_run(void)
{
    t_begin("manual test run on grid: run request ON, contactors untouched, drops with the request");
    sim_t s; sim_start_on_grid(&s);
    s.in.manual_start = true;
    run(&s, 6000);
    T_CHECK(s.out.gen_start, "gen_start ON while the test run is requested");
    T_CHECK(s.out.state == ATS_GRID && s.out.eb_close && !s.out.gen_close, "still on grid: EB closed, GEN never closed");
    T_CHECK(s.in.gen_ok, "the (simulated) generator really ran");
    s.in.manual_start = false;
    run(&s, 500);
    T_CHECK(!s.out.gen_start, "request drops when the test run ends");
    T_CHECK(s.out.state == ATS_GRID && s.out.eb_close, "EB never moved");
    T_CHECK(!s.gen_close_ever, "GEN contactor was never commanded");
    common_checks(&s);
    t_end();
}

static void sc_manual_then_grid_fail(void)
{
    t_begin("grid fails during a test run: normal transfer, no glitch, no parallel");
    sim_t s; sim_start_on_grid(&s);
    s.in.manual_start = true;
    run(&s, 6000);
    s.grid = false;
    run(&s, 2000);
    T_CHECK(s.out.gen_start, "run request stays ON through the grid-fail debounce");
    run_until_state(&s, ATS_ON_GEN, 40000);
    T_CHECK(s.out.state == ATS_ON_GEN && s.out.gen_close && !s.out.eb_close, "transferred to the generator the normal way");
    common_checks(&s);
    t_end();
}

static void sc_manual_ignored_in_lockout(void)
{
    t_begin("manual_start does not restart a locked-out ATS (reset_cmd is the only way)");
    sim_t s; sim_start_on_grid(&s);
    s.gen_dead = true; s.grid = false;
    run(&s, 40000);
    T_CHECK(s.out.state == ATS_GEN_LOCKOUT, "locked out");
    s.in.manual_start = true;
    run(&s, 2000);
    T_CHECK(s.out.state == ATS_GEN_LOCKOUT && !s.out.gen_start, "still locked out, no run request");
    common_checks(&s);
    t_end();
}

int main(void)
{
    printf("== power (ATS) scenarios\n");
    sc_boot(); sc_flicker(); sc_full_transfer(); sc_retry_success(); sc_lockout();
    sc_lockout_reset(); sc_abort_start(); sc_eb_stuck(); sc_both_fb(); sc_filter();
    sc_loads(); sc_gen_lost(); sc_cooldown_fail(); sc_nofb();
    sc_manual_run(); sc_manual_then_grid_fail(); sc_manual_ignored_in_lockout();
    return t_summary("power");
}

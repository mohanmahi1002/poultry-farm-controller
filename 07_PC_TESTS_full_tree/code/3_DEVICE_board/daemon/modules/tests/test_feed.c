#include "feed.h"
#include "t.h"

#define DT 100u

typedef struct {
    feed_cfg_t cfg; feed_node_state_t st; feed_in_t in; feed_out_t out;
    ms_t t;
    ms_t m1_on, m1_off, m4_on, m4_off;     /* last edge times */
    bool m1p, m4p;
    int  m1_starts, m4_starts;
    bool alarm_seen;
    int  m1_on_without_m4;                 /* ticks where M1 ON while M4 OFF */
    ms_t first_m4_on_after;                /* helper */
} sim_t;

static void sim_init(sim_t *s)
{
    memset(s, 0, sizeof *s);
    s->cfg = (feed_cfg_t){
        .downstream_lead_ms = 2000, .run_on_ms = 5000, .pan_full_run_on_ms = 1000,
        .max_run_ms = 60000, .retry_pause_ms = 3000, .min_off_ms = 10000,
        .max_starts_per_hour = 3, .n_windows = 1, .win = {{ 360, 1080 }},
        .allow_without_time = false,
        .heat_enabled = true, .heat_block_c = 38, .heat_hyst_c = 2, .temp_invalid_blocks = false,
        .use_run_fb = false, .run_fb_confirm_ms = 1000, .pan_stuck_ms = 0
    };
    s->in.hopper_valid = true; s->in.pan_valid = true;
    s->in.temp_valid = true;   s->in.temp_c = 25;
    s->in.time_valid = true;   s->in.minute_of_day = 720;
    s->in.m1_run_fb = s->in.m4_run_fb = true;
    s->t = 5000;
}

static void tick(sim_t *s)
{
    s->in.now_ms = s->t;
    feed_tick(&s->cfg, &s->st, &s->in, &s->out);
    if (s->out.m1 && !s->m1p) { s->m1_on = s->t; s->m1_starts++; }
    if (!s->out.m1 && s->m1p) s->m1_off = s->t;
    if (s->out.m4 && !s->m4p) { s->m4_on = s->t; s->m4_starts++; }
    if (!s->out.m4 && s->m4p) s->m4_off = s->t;
    if (s->out.m1 && !s->out.m4) s->m1_on_without_m4++;
    if (s->out.alarm_feed_fail) s->alarm_seen = true;
    s->m1p = s->out.m1; s->m4p = s->out.m4;
    s->t += DT;
}
static void run(sim_t *s, uint32_t ms) { for (uint32_t e = 0; e < ms; e += DT) tick(s); }

static void sc_cycle(void)
{
    t_begin("normal cycle: M4 first, M1 after lead; M1 stops first, M4 runs on");
    sim_t s; sim_init(&s);
    s.in.hopper_low = true;
    run(&s, 5000);
    T_CHECK(!s.out.m4 && !s.out.m1, "no start inside min-off after boot (10 s)");
    run(&s, 6000);
    T_CHECK(s.out.m4 && !s.out.m1 && s.out.state == FEED_START_M4, "M4 ON, M1 still OFF");
    run(&s, 2100);
    T_CHECK(s.out.m4 && s.out.m1, "M1 ON after downstream lead");
    T_CHECK(ms_elapsed(s.m1_on, s.m4_on) >= 2000, "lead >= 2 s");
    s.in.hopper_low = false; run(&s, 5000);
    T_CHECK(s.out.m1 && s.out.m4, "keeps running between LOW and HIGH");
    s.in.hopper_high = true; run(&s, 100);
    T_CHECK(!s.out.m1 && s.out.m4, "hopper HIGH: M1 stops first, M4 runs on");
    run(&s, 4500);
    T_CHECK(s.out.m4, "M4 still running before run-on ends");
    run(&s, 800);
    T_CHECK(!s.out.m4 && s.out.state == FEED_IDLE, "M4 stopped after run-on");
    T_CHECK(ms_elapsed(s.m4_off, s.m1_off) >= 5000, "M4 off >= run_on after M1 off");
    T_CHECK(s.m1_on_without_m4 == 0, "M1 never ran without M4");
    T_CHECK(!s.alarm_seen, "no alarm");
    t_end();
}

static void sc_min_off(void)
{
    t_begin("min OFF: restart request waits min_off after both motors stopped");
    sim_t s; sim_init(&s);
    s.in.hopper_low = true; run(&s, 11000);
    s.in.hopper_low = false; s.in.hopper_high = true; run(&s, 8000);
    T_CHECK(s.out.state == FEED_IDLE, "cycle complete");
    ms_t off = s.m4_off;
    s.in.hopper_high = false; s.in.hopper_low = true; run(&s, 5000);
    T_CHECK(!s.out.m4, "no restart 5 s after stop");
    run(&s, 6000);
    T_CHECK(s.out.m4 && ms_elapsed(s.m4_on, off) >= 10000, "restart only after >= 10 s OFF");
    t_end();
}

static void sc_max_starts(void)
{
    t_begin("max starts per hour: 4th start blocked until oldest ages out");
    sim_t s; sim_init(&s);
    s.cfg.max_starts_per_hour = 3;
    ms_t t0 = 0; int n = 0;
    for (int i = 0; i < 6; i++) {
        s.in.hopper_high = false; s.in.hopper_low = true;
        run(&s, 15000);
        if (i == 0) t0 = s.m4_on;
        n = s.m4_starts;
        s.in.hopper_low = false; s.in.hopper_high = true; run(&s, 8000);
        if (i < 2) T_CHECK(n == i + 1, "first three cycles start normally");
        if (i == 3) T_CHECK(s.m4_starts == 3, "4th request blocked");
    }
    T_CHECK(s.m4_starts == 3 && s.out.starts_last_hour == 3, "still 3 starts, none extra");
    s.in.hopper_high = false; s.in.hopper_low = true;
    while (ms_elapsed(s.t, t0) < 3600000u + 20000u) tick(&s);
    T_CHECK(s.m4_starts == 4, "4th start allowed after 1 h window slides");
    T_CHECK(ms_elapsed(s.m4_on, t0) >= 3600000u, "4th start not before first start + 1 h");
    t_end();
}

static void sc_maxrun_retry(void)
{
    t_begin("max run: one retry then ALARM; reset clears");
    sim_t s; sim_init(&s);
    s.cfg.max_run_ms = 30000; s.cfg.max_starts_per_hour = 0;
    s.in.hopper_low = true;
    run(&s, 12000);
    T_CHECK(s.out.m4, "attempt 1 running");
    run(&s, 30000);
    T_CHECK(!s.out.m1 && !s.out.m4 && s.out.state == FEED_RETRY_WAIT, "attempt 1 failed at max run, motors off");
    run(&s, 14000);
    T_CHECK(s.m4_starts == 2, "retry started");
    run(&s, 31000);
    T_CHECK(s.out.alarm_feed_fail && s.out.state == FEED_ALARM && !s.out.m1 && !s.out.m4, "second failure: ALARM");
    run(&s, 60000);
    T_CHECK(s.m4_starts == 2, "no further attempts while in ALARM");
    s.in.reset_cmd = true; run(&s, 200); s.in.reset_cmd = false;
    T_CHECK(!s.out.alarm_feed_fail && s.st.fails == 0, "reset clears alarm and fail counter");
    T_CHECK(s.m4_starts == 3, "hopper still LOW: a fresh cycle starts after reset");
    t_end();
}

static void sc_retry_ok(void)
{
    t_begin("first attempt fails, retry succeeds: no alarm");
    sim_t s; sim_init(&s);
    s.cfg.max_run_ms = 30000; s.cfg.max_starts_per_hour = 0;
    s.in.hopper_low = true; run(&s, 12000 + 30500 + 14000);
    T_CHECK(s.m4_starts == 2, "retry running");
    s.in.hopper_high = true; s.in.hopper_low = false; run(&s, 8000);
    T_CHECK(!s.alarm_seen && s.out.state == FEED_IDLE, "completed without alarm");
    T_CHECK(s.st.fails == 0, "fail counter reset on success");
    t_end();
}

static void sc_motor_fault(void)
{
    t_begin("motor overload: stop at once, retry once, then alarm");
    sim_t s; sim_init(&s); s.cfg.max_starts_per_hour = 0;
    s.in.hopper_low = true; run(&s, 12000);
    s.in.m4_fault = true; run(&s, 200);
    T_CHECK(!s.out.m1 && !s.out.m4, "motors off immediately on fault");
    run(&s, 20000);
    T_CHECK(s.out.alarm_feed_fail, "fault persists across retry -> ALARM");
    T_CHECK(s.m4_starts == 1, "motor not restarted while fault present");
    t_end();
}

static void sc_runfb(void)
{
    t_begin("run feedback missing -> failure");
    sim_t s; sim_init(&s); s.cfg.use_run_fb = true; s.cfg.max_starts_per_hour = 0;
    s.in.m4_run_fb = false;
    s.in.hopper_low = true; run(&s, 12500);
    T_CHECK(!s.out.m4 && s.out.state == FEED_RETRY_WAIT, "M4 stopped: no run feedback");
    t_end();
}

static void sc_window(void)
{
    t_begin("schedule windows incl. midnight wrap; stop at window end is sequenced");
    sim_t s; sim_init(&s);
    T_CHECK(!feed_in_window(&s.cfg, 359) && feed_in_window(&s.cfg, 360) &&
            feed_in_window(&s.cfg, 1079) && !feed_in_window(&s.cfg, 1080), "06:00-18:00 edges");
    feed_cfg_t w = s.cfg; w.n_windows = 2; w.win[0] = (feed_window_t){1320, 120}; w.win[1] = (feed_window_t){600, 660};
    T_CHECK(feed_in_window(&w, 1400) && feed_in_window(&w, 0) && feed_in_window(&w, 119) &&
            !feed_in_window(&w, 120) && !feed_in_window(&w, 1319) && feed_in_window(&w, 630), "wrap + 2nd window");
    w.n_windows = 0;
    T_CHECK(feed_in_window(&w, 5), "no windows = always");

    s.in.hopper_low = true; s.in.minute_of_day = 300;
    run(&s, 20000);
    T_CHECK(!s.out.m4 && !s.out.in_window, "outside window: no start");
    s.in.minute_of_day = 400; run(&s, 500);
    T_CHECK(s.out.m4, "inside window: starts");
    run(&s, 4000);
    s.in.minute_of_day = 1080; run(&s, 100);
    T_CHECK(!s.out.m1 && s.out.m4, "window end: M1 off first");
    run(&s, 5200);
    T_CHECK(!s.out.m4, "then M4 after run-on");
    t_end();
}

static void sc_gen_block(void)
{
    t_begin("generator block: no start; running cycle stops immediately without alarm");
    sim_t s; sim_init(&s); s.cfg.max_starts_per_hour = 0;
    s.in.gen_active = true; s.in.hopper_low = true;
    run(&s, 20000);
    T_CHECK(!s.out.m4 && (s.out.blocks & FEED_BLK_GEN), "blocked while on generator");
    s.in.gen_active = false; run(&s, 4000);
    T_CHECK(s.out.m4, "starts when generator stops");
    run(&s, 3000);
    s.in.gen_active = true; run(&s, 100);
    T_CHECK(!s.out.m1 && !s.out.m4, "both OFF at once when generator starts");
    T_CHECK(!s.out.alarm_feed_fail && s.st.fails == 0, "block is not a failure");
    t_end();
}

static void sc_heat(void)
{
    t_begin("extreme heat block with hysteresis");
    sim_t s; sim_init(&s); s.cfg.max_starts_per_hour = 0;
    s.in.hopper_low = true; s.in.temp_c = 39; run(&s, 15000);
    T_CHECK(!s.out.m4 && (s.out.blocks & FEED_BLK_HEAT), "blocked at 39 C");
    s.in.temp_c = 37; run(&s, 3000);
    T_CHECK(!s.out.m4 && (s.out.blocks & FEED_BLK_HEAT), "still blocked at 37 C (hyst 2 C)");
    s.in.temp_c = 36; run(&s, 1000);
    T_CHECK(s.out.m4 && !(s.out.blocks & FEED_BLK_HEAT), "released at 36 C");
    s.in.temp_c = 40; run(&s, 100);
    T_CHECK(!s.out.m4 && !s.out.m1, "running cycle stopped when heat hits");
    t_end();
}

static void sc_sensors(void)
{
    t_begin("sensor self-checks");
    sim_t s; sim_init(&s); s.cfg.max_starts_per_hour = 0;
    s.in.hopper_low = true; s.in.hopper_high = true; run(&s, 15000);
    T_CHECK((s.out.sensor_fault & FEED_SF_HOPPER) && !s.out.m4, "HIGH and LOW both active -> hopper fault, no feed");
    s.in.hopper_high = false; run(&s, 500);
    T_CHECK(!(s.out.sensor_fault & FEED_SF_HOPPER) && s.out.m4, "recovers when consistent");
    s.in.hopper_valid = false; run(&s, 100);
    T_CHECK(!s.out.m4 && (s.out.sensor_fault & FEED_SF_HOPPER), "invalid hopper stops feed");
    s.in.hopper_valid = true; s.in.pan_valid = false; run(&s, 15000);
    T_CHECK((s.out.sensor_fault & FEED_SF_PAN) && !s.out.m4, "invalid pan sensor blocks");
    s.in.pan_valid = true; run(&s, 11000);
    s.in.temp_valid = false; run(&s, 500);
    T_CHECK((s.out.sensor_fault & FEED_SF_TEMP), "invalid temp flagged");
    T_CHECK(s.out.m4, "temp invalid does not block when temp_invalid_blocks=false");
    s.cfg.temp_invalid_blocks = true; run(&s, 200);
    T_CHECK(!s.out.m4, "blocks when temp_invalid_blocks=true");
    s.cfg.temp_invalid_blocks = false; s.in.temp_valid = true;
    s.in.time_valid = false; run(&s, 11000);
    T_CHECK((s.out.sensor_fault & FEED_SF_TIME) && !s.out.m4, "invalid clock blocks by default");
    s.cfg.allow_without_time = true; run(&s, 500);
    T_CHECK(s.out.m4, "allow_without_time lets it feed");
    t_end();
}

static void sc_pan_stuck(void)
{
    t_begin("pan sensor stuck FULL flagged after pan_stuck_ms (alarm flag only)");
    sim_t s; sim_init(&s); s.cfg.pan_stuck_ms = 20000;
    s.in.pan_full = true; s.in.hopper_low = true; run(&s, 19000);
    T_CHECK(!(s.out.sensor_fault & FEED_SF_PAN_STUCK), "not yet");
    run(&s, 2000);
    T_CHECK(s.out.sensor_fault & FEED_SF_PAN_STUCK, "flagged");
    T_CHECK(!s.out.m4, "no feed while pan reads full");
    t_end();
}

static void sc_pan_full(void)
{
    t_begin("end-of-line pan full: M1 stops first, M4 short run-on");
    sim_t s; sim_init(&s); s.cfg.max_starts_per_hour = 0;
    s.in.hopper_low = true; run(&s, 16000);
    T_CHECK(s.out.m1 && s.out.m4, "running");
    s.in.pan_full = true; run(&s, 100);
    T_CHECK(!s.out.m1 && s.out.m4, "M1 off first");
    run(&s, 1100);
    T_CHECK(!s.out.m4, "M4 off after pan_full_run_on (1 s)");
    T_CHECK(s.st.fails == 0 && !s.alarm_seen, "counts as success");
    t_end();
}

static void sc_wrap(void)
{
    t_begin("32-bit ms wrap: cycle and min-off work across rollover");
    sim_t s; sim_init(&s); s.t = 0xFFFFFFFFu - 15000u;
    s.in.hopper_low = true; run(&s, 11000);
    T_CHECK(s.out.m4, "starts");
    run(&s, 6000);
    T_CHECK(s.out.m1 && s.t < 20000, "M1 on after wrap");
    t_end();
}

static void sc_manual(void)
{
    t_begin("Fix 5g-3: operator start / hold (feed_start, feed_stop)");
    sim_t s; sim_init(&s);
    run(&s, 11000);                                   /* past the min-off after boot, hopper not LOW */
    T_CHECK(s.out.state == FEED_IDLE && !s.out.m4, "idle, hopper not low: nothing runs");
    s.in.start_req = true; run(&s, DT); s.in.start_req = false;
    T_CHECK(s.out.state == FEED_START_M4 && s.out.m4 && !s.out.m1, "start_req starts a cycle (M4 first) without hopper LOW");
    run(&s, 2100);
    T_CHECK(s.out.m1 && s.out.m4, "M1 follows after the lead, request not needed any more");
    s.in.hold = true; run(&s, DT);
    T_CHECK(!s.out.m1 && !s.out.m4 && s.out.state == FEED_IDLE && (s.out.blocks & FEED_BLK_MANUAL), "hold: both motors OFF in the same tick, block bit manual");
    s.in.hopper_low = true; run(&s, 30000);
    T_CHECK(!s.out.m1 && !s.out.m4, "hold: hopper LOW does not restart the feed");
    s.in.hold = false; run(&s, 11000);
    T_CHECK(s.out.m4 && !(s.out.blocks & FEED_BLK_MANUAL), "hold released: automatic feeding resumes");
    t_end();

    t_begin("Fix 5g-3: start_req never bypasses a block or gate");
    sim_init(&s); run(&s, 11000);
    s.in.gen_active = true; s.in.start_req = true; run(&s, DT); s.in.start_req = false;
    T_CHECK(s.out.state == FEED_IDLE && !s.out.m4 && (s.out.blocks & FEED_BLK_GEN), "generator: no start");
    s.in.gen_active = false; s.in.temp_c = 39; s.in.start_req = true; run(&s, DT); s.in.start_req = false;
    T_CHECK(s.out.state == FEED_IDLE && !s.out.m4 && (s.out.blocks & FEED_BLK_HEAT), "heat: no start");
    s.in.temp_c = 25; run(&s, 3000);
    s.in.m1_fault = true; s.in.start_req = true; run(&s, DT); s.in.start_req = false;
    T_CHECK(!s.out.m4 && !s.out.m1 && s.out.state == FEED_RETRY_WAIT, "overload: the start fails like any other (retry wait), motors OFF");
    s.in.m1_fault = false;
    sim_init(&s); run(&s, 3000);
    s.in.start_req = true; run(&s, DT); s.in.start_req = false;
    T_CHECK(s.out.state == FEED_IDLE && !s.out.m4, "inside the min-off after boot: no start");
    sim_init(&s); run(&s, 11000); s.in.pan_full = true; s.in.start_req = true; run(&s, DT); s.in.start_req = false;
    T_CHECK(s.out.state == FEED_IDLE && !s.out.m4, "end pan full: no start");
    sim_init(&s); run(&s, 11000); s.in.minute_of_day = 100; s.in.start_req = true; run(&s, DT); s.in.start_req = false;
    T_CHECK(s.out.state == FEED_IDLE && !s.out.m4 && !s.out.in_window, "outside the schedule window: no start");
    t_end();
}

int main(void)
{
    printf("== feed scenarios\n");
    sc_cycle(); sc_min_off(); sc_max_starts(); sc_maxrun_retry(); sc_retry_ok();
    sc_motor_fault(); sc_runfb(); sc_window(); sc_gen_block(); sc_heat();
    sc_sensors(); sc_pan_stuck(); sc_pan_full(); sc_wrap();
    sc_manual();
    return t_summary("feed");
}

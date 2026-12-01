#include "alarms.h"
#include "t.h"

typedef struct {
    alarm_cfg_t cfg; alarm_state_t st; alarm_in_t in; alarm_out_t out;
    ms_t t;
    int raised, acked, cleared, returned;     /* event counters */
    uint32_t buz_on_ticks, buz_ticks;
} sim_t;

static void sim_init(sim_t *s, ms_t t0)
{
    memset(s, 0, sizeof *s);
    s->t = t0;
    for (int i = 0; i < ALARM_MAX_CHANNELS; i++) s->in.s[i].valid = true;
    s->cfg.crit_on_ms = 250; s->cfg.crit_off_ms = 250;
    s->cfg.warn_on_ms = 500; s->cfg.warn_off_ms = 2000;
    alarms_init(&s->st);
}

static void tick(sim_t *s)
{
    s->in.now_ms = s->t;
    alarms_tick(&s->cfg, &s->st, &s->in, &s->out);
    for (int i = 0; i < s->out.n_events; i++) {
        switch (s->out.ev[i].type) {
        case ALARM_EV_RAISED:   s->raised++;   break;
        case ALARM_EV_ACKED:    s->acked++;    break;
        case ALARM_EV_CLEARED:  s->cleared++;  break;
        case ALARM_EV_RETURNED: s->returned++; break;
        }
    }
    s->buz_ticks++;
    if (s->out.buzzer) s->buz_on_ticks++;
    s->t += 50;
}
static void run(sim_t *s, uint32_t ms) { for (uint32_t e = 0; e < ms; e += 50) tick(s); }

/* ch0: CRITICAL high temp 30/28, 2 s on, 1 s off, auto-clear */
static void cfg_basic(sim_t *s)
{
    s->cfg.n = 3;
    s->cfg.ch[0] = (alarm_chan_cfg_t){ .enabled = true, .level = LEVEL_CRITICAL, .kind = ALARM_KIND_HIGH,
        .trip = 30, .clear = 28, .delay_on_ms = 2000, .delay_off_ms = 1000 };
    s->cfg.ch[1] = (alarm_chan_cfg_t){ .enabled = true, .level = LEVEL_WARNING, .kind = ALARM_KIND_DIGITAL,
        .delay_on_ms = 500, .delay_off_ms = 500, .latching = true };
    s->cfg.ch[2] = (alarm_chan_cfg_t){ .enabled = true, .level = LEVEL_CRITICAL, .kind = ALARM_KIND_LOW,
        .trip = 10, .clear = 12, .delay_on_ms = 1000, .delay_off_ms = 1000, .fault_on_invalid = true };
    s->in.s[0].value = 20; s->in.s[2].value = 20;
}

static void sc_delay_on(void)
{
    t_begin("delay-on: no raise before delay, raise after");
    sim_t s; sim_init(&s, 1000); cfg_basic(&s);
    run(&s, 500);
    s.in.s[0].value = 31;
    run(&s, 1900);
    T_CHECK(!(s.out.active_mask & 1) && s.raised == 0, "must not be active before 2 s");
    run(&s, 200);
    T_CHECK((s.out.active_mask & 1) && s.raised == 1, "active after 2 s with exactly 1 RAISED");
    T_CHECK(s.out.relay, "critical raises relay");
    t_end();
}

static void sc_glitch(void)
{
    t_begin("glitch shorter than delay-on is ignored");
    sim_t s; sim_init(&s, 0); cfg_basic(&s);
    run(&s, 200);
    s.in.s[0].value = 35; run(&s, 1500);
    s.in.s[0].value = 20; run(&s, 3000);
    T_CHECK(s.raised == 0 && s.out.n_active == 0 && !s.out.relay, "no alarm");
    t_end();
}

static void sc_hysteresis(void)
{
    t_begin("hysteresis: stays active in band (28..30), clears <= 28 after delay-off");
    sim_t s; sim_init(&s, 0); cfg_basic(&s);
    s.in.s[0].value = 31; run(&s, 2500);
    T_CHECK(s.out.active_mask & 1, "active");
    s.in.s[0].value = 29; run(&s, 5000);
    T_CHECK(s.out.active_mask & 1, "still active at 29 (inside band)");
    s.in.s[0].value = 28; run(&s, 900);
    T_CHECK(s.out.active_mask & 1, "still active during delay-off");
    run(&s, 300);
    T_CHECK(!(s.out.active_mask & 1) && s.cleared == 1, "auto-cleared after delay-off");
    T_CHECK(!s.out.relay, "relay released when auto-cleared");
    /* does not re-trip at 29.9 (needs >= 30) */
    s.in.s[0].value = 29.9f; run(&s, 5000);
    T_CHECK(s.raised == 1, "29.9 does not re-raise");
    t_end();
}

static void sc_flap_dedup(void)
{
    t_begin("de-dup: chattering around trip raises once");
    sim_t s; sim_init(&s, 0); cfg_basic(&s);
    s.in.s[0].value = 31; run(&s, 2500);
    for (int k = 0; k < 20; k++) {                 /* dip to 29.5 (inside band) and back */
        s.in.s[0].value = 29.5f; run(&s, 300);
        s.in.s[0].value = 31;    run(&s, 300);
    }
    T_CHECK(s.raised == 1 && s.cleared == 0, "one RAISED, no clears");
    t_end();
}

static void sc_latch_ack(void)
{
    t_begin("latching: RTN holds until ack; ack clears");
    sim_t s; sim_init(&s, 0); cfg_basic(&s);
    s.in.s[1].value = 1; run(&s, 700);
    T_CHECK(s.out.active_mask & 2, "warning active");
    s.in.s[1].value = 0; run(&s, 1000);
    T_CHECK(!(s.out.active_mask & 2) && (s.out.rtn_mask & 2) && s.returned == 1, "latched in RTN");
    T_CHECK(s.out.any_unacked, "RTN counts as unacked");
    s.in.ack_cmd = true; run(&s, 100);
    T_CHECK(!(s.out.rtn_mask & 2) && s.cleared == 1, "ack clears RTN");
    s.in.ack_cmd = false; run(&s, 100);
    t_end();
}

static void sc_ack_then_clear(void)
{
    t_begin("acked while active: latching alarm clears itself when condition ends");
    sim_t s; sim_init(&s, 0); cfg_basic(&s);
    s.in.s[1].value = 1; run(&s, 700);
    s.in.ack_cmd = true; run(&s, 100); s.in.ack_cmd = false; run(&s, 100);
    T_CHECK(s.out.active_mask & 2 && !(s.out.unacked_mask & 2), "active and acked");
    s.in.s[1].value = 0; run(&s, 1000);
    T_CHECK(s.out.rtn_mask == 0 && !(s.out.active_mask & 2), "gone without needing second ack");
    t_end();
}

static void sc_buzzer(void)
{
    t_begin("buzzer: critical fast beep, warning slow, ack silences, relay independent");
    sim_t s; sim_init(&s, 0); cfg_basic(&s);
    s.in.s[0].value = 31; run(&s, 2000);          /* raised right about here */
    run(&s, 100);
    s.buz_on_ticks = s.buz_ticks = 0;
    run(&s, 5000);
    int pct = (int)(100u * s.buz_on_ticks / s.buz_ticks);
    T_CHECK(pct >= 45 && pct <= 55, "critical pattern ~50% duty (250/250)");
    s.in.ack_cmd = true; run(&s, 100); s.in.ack_cmd = false;
    run(&s, 100);
    T_CHECK(!s.out.buzzer, "ack silences buzzer");
    T_CHECK(s.out.relay, "relay still on after ack (condition persists)");

    sim_t w; sim_init(&w, 0); cfg_basic(&w);
    w.in.s[1].value = 1; run(&w, 0);
    for (int i = 0; i < 20; i++) tick(&w);        /* 1 s: raised at 0.5 s */
    w.buz_on_ticks = w.buz_ticks = 0;
    run(&w, 10000);
    pct = (int)(100u * w.buz_on_ticks / w.buz_ticks);
    T_CHECK(pct >= 15 && pct <= 25, "warning pattern ~20% duty (500/2000)");
    T_CHECK(!w.out.relay, "warning alone does not raise relay (relay_on_warning=false)");
    t_end();
}

static void sc_mute(void)
{
    t_begin("mute: silences until new alarm; critical re-sounds after timeout");
    sim_t s; sim_init(&s, 0); cfg_basic(&s);
    s.cfg.mute_timeout_ms = 10000;
    s.in.s[1].value = 1; run(&s, 700);            /* warning active, unacked */
    s.in.mute_cmd = true; run(&s, 100); s.in.mute_cmd = false;
    s.buz_on_ticks = 0; run(&s, 5000);
    T_CHECK(s.buz_on_ticks == 0 && s.out.muted, "muted: buzzer silent");
    s.in.s[0].value = 31; run(&s, 2200);          /* NEW critical raised */
    T_CHECK(!s.out.muted, "new alarm un-mutes");
    s.buz_on_ticks = 0; run(&s, 1000);
    T_CHECK(s.buz_on_ticks > 0, "buzzer sounds for new critical");
    s.in.mute_cmd = true; run(&s, 100); s.in.mute_cmd = false;
    s.buz_on_ticks = 0; run(&s, 9000);
    T_CHECK(s.buz_on_ticks == 0, "silent during mute window");
    run(&s, 2500);
    T_CHECK(!s.out.muted, "mute timeout expired -> re-sound");
    t_end();
}

static void sc_group_dedup(void)
{
    t_begin("de-dup group: second member joins silently, no new RAISED/un-mute");
    sim_t s; sim_init(&s, 0);
    s.cfg.n = 2;
    for (int i = 0; i < 2; i++)
        s.cfg.ch[i] = (alarm_chan_cfg_t){ .enabled = true, .level = LEVEL_CRITICAL, .kind = ALARM_KIND_DIGITAL,
            .delay_on_ms = 200, .delay_off_ms = 200, .dedup_group = 7 };
    s.in.s[0].value = 1; run(&s, 500);
    s.in.mute_cmd = true; run(&s, 100); s.in.mute_cmd = false;
    T_CHECK(s.raised == 1 && s.out.muted, "first raised and muted");
    s.in.s[1].value = 1; run(&s, 500);
    T_CHECK(s.raised == 1, "member 2 raised no second event");
    T_CHECK(s.out.muted && !s.out.buzzer, "still muted");
    T_CHECK(s.out.n_active == 2, "both counted active");
    t_end();
}

static void sc_invalid(void)
{
    t_begin("invalid sensor: fault_on_invalid raises; hold-last otherwise");
    sim_t s; sim_init(&s, 0); cfg_basic(&s);
    s.in.s[2].valid = false; run(&s, 1200);        /* ch2 fault_on_invalid */
    T_CHECK(s.out.active_mask & 4, "ch2 active on invalid");
    s.in.s[2].valid = true; s.in.s[2].value = 20; run(&s, 1200);
    T_CHECK(!(s.out.active_mask & 4), "ch2 clears when valid and healthy");
    s.in.s[0].value = 31; run(&s, 2500);
    s.in.s[0].valid = false; run(&s, 5000);
    T_CHECK(s.out.active_mask & 1, "ch0 holds active while invalid (no fault_on_invalid)");
    t_end();
}

static void sc_wrap(void)
{
    t_begin("32-bit ms wrap does not break delays");
    sim_t s; sim_init(&s, 0xFFFFFF00u - 1000u); cfg_basic(&s);
    s.in.s[0].value = 31;
    run(&s, 1900);
    T_CHECK(s.raised == 0, "not yet");
    run(&s, 400);
    T_CHECK(s.raised == 1 && s.t < 5000, "raised across wrap");
    t_end();
}

static void sc_cfg(void)
{
    t_begin("cfg validation rejects bad hysteresis");
    sim_t s; sim_init(&s, 0); cfg_basic(&s);
    T_CHECK(alarms_cfg_valid(&s.cfg), "good config valid");
    s.cfg.ch[0].clear = 35;
    T_CHECK(!alarms_cfg_valid(&s.cfg), "HIGH with clear>trip invalid");
    t_end();
}


/* Fix 5g-5: acknowledge ONE channel, the others stay unacked */
static void sc_ack_mask(void)
{
    t_begin("ack_mask: acks only the named channel, buzzer stays while another is unacked");
    sim_t s; sim_init(&s, 1000); cfg_basic(&s);
    s.cfg.ch[0].delay_on_ms = 0; s.cfg.ch[1].delay_on_ms = 0; s.cfg.ch[1].latching = false;
    s.in.s[0].value = 31; s.in.s[1].value = 1;
    run(&s, 500);
    T_CHECK((s.out.unacked_mask & 3) == 3 && s.raised == 2, "both raised and unacked");
    s.in.ack_mask = 1u << 1; tick(&s); s.in.ack_mask = 0;
    T_CHECK(s.acked == 1 && (s.out.unacked_mask & 3) == 1, "only ch1 acked");
    run(&s, 1000);
    T_CHECK(s.acked == 1 && (s.out.unacked_mask & 3) == 1, "ack_mask is not sticky: ch0 stays unacked");
    int on = 0; for (int i = 0; i < 40; i++) { tick(&s); on += s.out.buzzer ? 1 : 0; }
    T_CHECK(on > 0, "buzzer still sounds for the unacked CRITICAL ch0");
    s.in.ack_mask = 1u << 1; tick(&s); s.in.ack_mask = 0;
    T_CHECK(s.acked == 1, "acking an already acked channel emits nothing");
    s.in.ack_mask = 1u << 2; tick(&s); s.in.ack_mask = 0;
    T_CHECK(s.acked == 1, "acking an idle channel emits nothing");
    s.in.ack_mask = 1u << 0; tick(&s); s.in.ack_mask = 0;
    T_CHECK(s.acked == 2 && s.out.unacked_mask == 0 && !s.out.buzzer, "ch0 acked: nothing unacked, buzzer silent");
    t_end();
}

int main(void)
{
    printf("== alarms scenarios\n");
    sc_delay_on(); sc_glitch(); sc_hysteresis(); sc_flap_dedup(); sc_latch_ack();
    sc_ack_then_clear(); sc_buzzer(); sc_mute(); sc_group_dedup(); sc_invalid();
    sc_wrap(); sc_cfg(); sc_ack_mask();
    return t_summary("alarms");
}

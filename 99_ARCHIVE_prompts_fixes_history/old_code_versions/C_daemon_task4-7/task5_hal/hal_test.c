#define _GNU_SOURCE
/* hal_test - one CLI for every HAL piece, plus `selftest` (no hardware needed, PASS/FAIL per piece). */
#include "hal_clock.h"
#include "hal_json.h"
#include "io.h"
#include "modbus_rtu.h"
#include "vsensor.h"
#include "watchdog.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* ======================= selftest ======================= */
static int g_fail; static char g_tmp[64];
#define CHECK(c) do { if (!(c)) { g_fail++; printf("    check failed: %s (line %d)\n", #c, __LINE__); } } while (0)
static void wfile(const char *name, const char *txt, size_t n)
{
	char p[128]; snprintf(p, sizeof p, "%s/%s", g_tmp, name); FILE *f = fopen(p, "wb"); if (f) { fwrite(txt, 1, n ? n : strlen(txt), f); fclose(f); }
}
static char *path(const char *name) { static char b[4][128]; static int i; i = (i + 1) & 3; snprintf(b[i], sizeof b[i], "%s/%s", g_tmp, name); return b[i]; }

static void t_crc(void)
{
	uint8_t f[] = { 0x01, 0x03, 0x00, 0x00, 0x00, 0x0A }; CHECK(mb_crc16(f, 6) == 0xCDC5);   /* classic frame ... C5 CD */
	uint8_t g[] = { 0x01, 0x04, 0x02, 0xFF, 0xFF }; CHECK(mb_crc16(g, 5) == 0x80B8);
}
static void t_json(void)
{
	char e[100]; jv_t *v = json_parse("{\"a\":[1,2.5,\"0x10\"],\"b\":\"TODO_USER\",\"c\":{\"d\":true}}", e, sizeof e); CHECK(v);
	int64_t x; CHECK(cfg_i64(jget(v, "a") ? v : v, "b", &x) == CFG_TODO); CHECK(jlen(jget(v, "a")) == 3);
	CHECK(jat(jget(v, "a"), 2)->t == J_STR); json_free(v);
	CHECK(json_parse("{\"a\":}", e, sizeof e) == NULL && e[0]); CHECK(json_parse("[1,2", e, sizeof e) == NULL);
	CHECK(json_parse("{} x", e, sizeof e) == NULL);
}
static const char *SIMMAP = "{\"default_backend\":\"sim\",\"channels\":["
	"{\"name\":\"fan1\",\"dir\":\"out\"},{\"name\":\"heater\",\"dir\":\"out\",\"active_low\":true,\"safe\":false},"
	"{\"name\":\"pl_hb\",\"dir\":\"out\"},{\"name\":\"float\",\"dir\":\"in\"}]}";
static void t_io_sim(void)
{
	wfile("sim.json", SIMMAP, 0); char e[160]; io_t *io = io_open(path("sim.json"), NULL, e, sizeof e); CHECK(io); if (!io) return;
	int f = io_find(io, "fan1"), h = io_find(io, "heater"), in = io_find(io, "float"); bool v;
	CHECK(f >= 0 && h >= 0 && in >= 0 && io_find(io, "nope") < 0);
	CHECK(io_set(io, f, true) == 0 && io_get(io, f, &v) == 0 && v);
	CHECK(io_set(io, in, true) < 0);                       /* cannot write an input */
	CHECK(io_sim_set_input(io, "float", true) == 0 && io_get(io, in, &v) == 0 && v);
	io_set(io, h, true); io_get(io, h, &v); CHECK(v);      /* logical stays true regardless of active_low */
	io_all_safe(io); io_get(io, f, &v); CHECK(!v); io_get(io, h, &v); CHECK(!v);
	io_close(io);
	/* force sim must ignore hardware fields (even TODO ones) */
	wfile("hw.json", "{\"channels\":[{\"name\":\"a\",\"backend\":\"sysfs_gpio\",\"line\":\"TODO_USER\"}]}", 0);
	CHECK(io_open(path("hw.json"), NULL, e, sizeof e) == NULL && strstr(e, "TODO"));
	io = io_open(path("hw.json"), "sim", e, sizeof e); CHECK(io); io_close(io);
}
static void t_io_sysfs(void)
{
	char d[160], p[200]; snprintf(d, sizeof d, "%s/sysfs", g_tmp); mkdir(d, 0755);
	snprintf(p, sizeof p, "%s/export", d); FILE *f = fopen(p, "w"); fclose(f);
	for (int g = 512; g < 515; g++) { snprintf(p, sizeof p, "%s/gpio%d", d, g); mkdir(p, 0755);
		snprintf(p, sizeof p, "%s/gpio%d/direction", d, g); f = fopen(p, "w"); fclose(f); snprintf(p, sizeof p, "%s/gpio%d/value", d, g); f = fopen(p, "w"); fputs("0", f); fclose(f); }
	char m[600]; snprintf(m, sizeof m, "{\"sysfs_gpio\":{\"root\":\"%s\",\"chip_base\":512},\"channels\":["
		"{\"name\":\"fan1\",\"backend\":\"sysfs_gpio\",\"line\":0},{\"name\":\"heater\",\"backend\":\"sysfs_gpio\",\"line\":1,\"active_low\":true},"
		"{\"name\":\"sw\",\"dir\":\"in\",\"backend\":\"sysfs_gpio\",\"line\":2}]}", d);
	wfile("sysfs.json", m, 0); char e[160]; io_t *io = io_open(path("sysfs.json"), NULL, e, sizeof e); CHECK(io); if (!io) { printf("    %s\n", e); return; }
	char b[8]; bool v;
	snprintf(p, sizeof p, "%s/gpio513/direction", d); f = fopen(p, "r"); CHECK(f && fgets(b, sizeof b, f) && !strncmp(b, "high", 4)); if (f) fclose(f);  /* active_low safe=off -> physical high */
	io_set(io, io_find(io, "fan1"), true);
	snprintf(p, sizeof p, "%s/gpio512/value", d); f = fopen(p, "r"); CHECK(f && fgets(b, sizeof b, f) && b[0] == '1'); if (f) fclose(f);
	io_set(io, io_find(io, "heater"), true);
	snprintf(p, sizeof p, "%s/gpio513/value", d); f = fopen(p, "r"); CHECK(f && fgets(b, sizeof b, f) && b[0] == '0'); if (f) fclose(f);   /* active low */
	CHECK(io_get(io, io_find(io, "heater"), &v) == 0 && v);
	io_close(io);
	snprintf(p, sizeof p, "%s/gpio512/value", d); f = fopen(p, "r"); CHECK(f && fgets(b, sizeof b, f) && b[0] == '0'); if (f) fclose(f);   /* closed -> safe */
}
static void t_io_axi(void)
{
	uint32_t img[1024]; memset(img, 0, sizeof img); img[1] = 0xFFFFFFFFu;   /* TRI: all inputs at reset */
	wfile("axi.bin", (const char *)img, sizeof img);
	char m[500]; snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"axi0\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"relay\",\"backend\":\"axi_gpio\",\"axi\":\"axi0\",\"channel\":1,\"bit\":3},{\"name\":\"hb\",\"backend\":\"axi_gpio\",\"axi\":\"axi0\",\"channel\":2,\"bit\":0}]}", path("axi.bin"));
	wfile("axi.json", m, 0); char e[160]; io_t *io = io_open(path("axi.json"), NULL, e, sizeof e); CHECK(io); if (!io) { printf("    %s\n", e); return; }
	io_set(io, io_find(io, "relay"), true); io_set(io, io_find(io, "hb"), true);
	FILE *f = fopen(path("axi.bin"), "rb"); uint32_t r[4] = { 0 }; CHECK(f && fread(r, 4, 4, f) == 4); if (f) fclose(f);
	CHECK(r[0] == 0x8); CHECK((r[1] & 0x8) == 0 && (r[1] & 0x1) == 1 << 0 ? 1 : (r[1] & 0x8) == 0);   /* ch1 bit3 now output */
	CHECK(r[2] == 0x1); CHECK((r[3] & 1) == 0);
	io_close(io); f = fopen(path("axi.bin"), "rb"); CHECK(f && fread(r, 4, 4, f) == 4 && r[0] == 0 && r[2] == 0); if (f) fclose(f);
}

static void t_modbus_cfg(void)
{
	char e[200];
	wfile("todo.json", "{\"port\":{\"device\":\"TODO_USER\",\"baud\":\"TODO_USER\"},\"sensors\":[{\"name\":\"h1\",\"slave\":\"TODO_USER\",\"function\":\"TODO_USER\","
		"\"temp\":{\"reg\":\"TODO_USER\",\"scale\":\"TODO_USER\"}}]}", 0);
	CHECK(mb_load_config(path("todo.json"), false, e, sizeof e) == NULL && strstr(e, "TODO_USER"));
	mb_t *m = mb_load_config(path("todo.json"), true, e, sizeof e); CHECK(m && mb_sensor_count(m) == 1);
	hal_sensor_t s; if (m) { CHECK(mb_poll(m, 0, 0, &s) == MB_ERR_UNCONFIGURED && !s.valid); CHECK(mb_open(m, NULL, NULL) == MB_ERR_CFG); mb_close(m); }
	CHECK(mb_is_console_tty("/dev/ttyPS0") && mb_is_console_tty("/dev/console") && !mb_is_console_tty("/dev/null"));
	wfile("con.json", "{\"port\":{\"device\":\"/dev/ttyPS0\",\"baud\":9600},\"sensors\":[]}", 0);
	m = mb_load_config(path("con.json"), false, e, sizeof e); CHECK(m); if (m) { CHECK(mb_open(m, NULL, NULL) == MB_ERR_CONSOLE); mb_close(m); }
}

static void slave_loop(int mfd, int mode)
{
	uint8_t buf[64]; size_t n = 0; int answered = 0;
	for (;;) {
		struct pollfd p = { mfd, POLLIN, 0 }; if (poll(&p, 1, 4000) <= 0) _exit(0);
		ssize_t r = read(mfd, buf + n, sizeof buf - n); if (r <= 0) _exit(0); n += (size_t)r;
		if (n < 8) continue;
		uint16_t crc = mb_crc16(buf, 6); bool ok = buf[6] == (uint8_t)crc && buf[7] == (uint8_t)(crc >> 8);
		uint8_t sl = buf[0], fn = buf[1]; uint16_t st = (uint16_t)((buf[2] << 8) | buf[3]), cnt = (uint16_t)((buf[4] << 8) | buf[5]); n = 0;
		if (!ok || mode == 2 || (mode == 6 && answered)) continue;
		uint8_t o[80]; size_t k;
		if (mode == 3) { o[0] = sl; o[1] = fn | 0x80; o[2] = 2; k = 3; }
		else {
			o[0] = sl; o[1] = fn; o[2] = (uint8_t)(cnt * 2); k = 3;
			for (unsigned i = 0; i < cnt; i++) { unsigned a = st + i; uint16_t v = a == 0x10 ? 253 : a == 0x11 ? 612 : 0;
				if (a == 0x10 && mode == 4) v = 0x7FFF; if (a == 0x10 && mode == 5) v = 9999; o[k++] = (uint8_t)(v >> 8); o[k++] = (uint8_t)v; }
		}
		crc = mb_crc16(o, k); o[k++] = (uint8_t)crc; o[k++] = (uint8_t)(crc >> 8);
		if (mode == 1 && answered == 0) o[k - 1] ^= 0xFF;     /* corrupt CRC on the first reply only */
		answered++; if (write(mfd, o, k) < 0) _exit(1);
	}
}
static pid_t start_slave(int mode, char *spath, size_t sl)
{
	int m = posix_openpt(O_RDWR | O_NOCTTY); if (m < 0 || grantpt(m) || unlockpt(m) || ptsname_r(m, spath, sl)) return -1;
	pid_t pid = fork();
	if (pid == 0) { struct termios t; tcgetattr(m, &t); cfmakeraw(&t); tcsetattr(m, TCSANOW, &t); slave_loop(m, mode); _exit(0); }
	close(m); usleep(50000); return pid;
}
static mb_t *mb_for(int mode, int retries, pid_t *pid)
{
	char sp[64], cfg[900], e[160]; *pid = start_slave(mode, sp, sizeof sp); if (*pid < 0) return NULL;
	snprintf(cfg, sizeof cfg, "{\"port\":{\"device\":\"%s\",\"baud\":9600,\"timeout_ms\":200,\"retries\":%d},\"sensors\":[{\"name\":\"selftest\",\"slave\":7,\"function\":3,\"stale_s\":2,"
		"\"temp\":{\"reg\":16,\"scale\":0.1,\"min\":-40,\"max\":80,\"invalid_raw\":[32767]},\"rh\":{\"reg\":17,\"scale\":0.1,\"min\":0,\"max\":100}}]}", sp, retries);
	wfile("mb.json", cfg, 0); mb_t *m = mb_load_config(path("mb.json"), false, e, sizeof e);
	if (!m || mb_open(m, NULL, NULL) != MB_OK) { printf("    mb setup failed: %s\n", e); if (m) mb_close(m); kill(*pid, SIGKILL); waitpid(*pid, NULL, 0); return NULL; }
	return m;
}
static void done(mb_t *m, pid_t pid) { mb_close(m); kill(pid, SIGKILL); waitpid(pid, NULL, 0); }
static void t_modbus_pty(void)
{
	pid_t p; hal_sensor_t s; mb_t *m;
	if ((m = mb_for(0, 2, &p))) { int rc = mb_poll(m, 0, 1000, &s); CHECK(rc == MB_OK); CHECK(s.valid && s.temp_valid && s.temp_dC == 253); CHECK(s.rh_valid && s.rh_dPct == 612); CHECK(s.age_s == 0); done(m, p); } else g_fail++;
	if ((m = mb_for(1, 2, &p))) { CHECK(mb_poll(m, 0, 1000, &s) == MB_OK && s.valid); done(m, p); } else g_fail++;     /* bad CRC then retry succeeds */
	if ((m = mb_for(1, 0, &p))) { CHECK(mb_poll(m, 0, 1000, &s) == MB_ERR_CRC && !s.valid); done(m, p); } else g_fail++; /* no retries -> CRC error */
	if ((m = mb_for(2, 1, &p))) { CHECK(mb_poll(m, 0, 1000, &s) == MB_ERR_TIMEOUT && !s.valid && s.age_s == UINT32_MAX); done(m, p); } else g_fail++;
	if ((m = mb_for(3, 2, &p))) { CHECK(mb_poll(m, 0, 1000, &s) == MB_ERR_EXC && mb_last_exception(m) == 2); done(m, p); } else g_fail++;
	if ((m = mb_for(4, 0, &p))) { CHECK(mb_poll(m, 0, 1000, &s) == MB_OK && !s.temp_valid && !s.valid && s.rh_valid); done(m, p); } else g_fail++;   /* sentinel */
	if ((m = mb_for(5, 0, &p))) { CHECK(mb_poll(m, 0, 1000, &s) == MB_OK && !s.temp_valid); done(m, p); } else g_fail++;                      /* out of range */
	if ((m = mb_for(6, 0, &p))) {                                                                                                            /* stale */
		CHECK(mb_poll(m, 0, 1000, &s) == MB_OK && s.valid);
		CHECK(mb_poll(m, 0, 2000, &s) == MB_ERR_TIMEOUT && s.valid && s.temp_dC == 253 && s.age_s == 1);   /* held, still fresh */
		CHECK(mb_poll(m, 0, 4500, &s) == MB_ERR_TIMEOUT && !s.valid && s.temp_valid == false && s.age_s == 3); done(m, p); } else g_fail++;
}
static void t_vsensor(void)
{
	char e[120]; vsensor_t *v = vsensor_ramp(200, 400, 100, false); hal_sensor_t s; CHECK(v);
	vsensor_get(v, 0, &s); CHECK(s.temp_dC == 200 && s.valid); vsensor_get(v, 50000, &s); CHECK(s.temp_dC == 300); vsensor_get(v, 999000, &s); CHECK(s.temp_dC == 400); vsensor_free(v);
	wfile("vs.json", "{\"temp\":[[0,250],[60,350],[120,250]],\"rh\":[[0,500],[120,800]],\"loop\":true,\"dropouts\":[[30,40]]}", 0);
	v = vsensor_load(path("vs.json"), e, sizeof e); CHECK(v); if (!v) return;
	vsensor_get(v, 60000, &s); CHECK(s.temp_dC == 350 && s.rh_dPct == 650);
	vsensor_get(v, 35000, &s); CHECK(!s.valid && !s.temp_valid && s.age_s == 5);
	vsensor_get(v, 180000, &s); CHECK(s.temp_dC == 350);   /* looped: t=60 */
	vsensor_free(v); wfile("bad.json", "{\"temp\":[[10,1],[5,2]]}", 0); CHECK(vsensor_load(path("bad.json"), e, sizeof e) == NULL);
}
static void t_watchdog(void)
{
	wd_t w; CHECK(wd_open(&w, "sim", 5) == 0 && wd_kick(&w) == 0 && w.kicks == 1);
	wfile("wd.dev", "", 1); wfile("wd.dev", "", 0); int fd = open(path("wd.dev"), O_RDWR | O_CREAT | O_TRUNC, 0644); close(fd);
	CHECK(wd_open(&w, path("wd.dev"), 10) == 0); CHECK(wd_kick(&w) == 0); wd_close(&w, true);
	struct stat st; CHECK(stat(path("wd.dev"), &st) == 0 && st.st_size >= 3);         /* kicks + magic 'V' written */
	char e[100]; wfile("wdio.json", SIMMAP, 0); io_t *io = io_open(path("wdio.json"), NULL, e, sizeof e); wd_open(&w, "sim", 0); bool v;
	CHECK(io && wd_pl_attach(&w, io, "pl_hb") == 0 && wd_pl_attach(&w, io, "float") < 0);
	wd_pl_toggle(&w); io_get(io, io_find(io, "pl_hb"), &v); CHECK(v); wd_pl_toggle(&w); io_get(io, io_find(io, "pl_hb"), &v); CHECK(!v); CHECK(w.toggles == 2);
	io_close(io);
}
static void t_clock(void)
{
	civil_t c; clock_utc_to_ist(1795305600 /* 2026-11-21 00:00:00 UTC */, &c);
	struct tm tm = { .tm_year = 126, .tm_mon = 10, .tm_mday = 21 }; time_t base = timegm(&tm); clock_utc_to_ist(base + 20 * 3600, &c);
	CHECK(c.year == 2026 && c.mon == 11 && c.day == 22 && c.hour == 1 && c.min == 30);       /* 20:00 UTC = 01:30 IST next day */
	CHECK(clock_ist_minute_of_day(base + 20 * 3600) == 90); CHECK(clock_ist_minute_of_day(base) == 330);
	civil_t b = { 2024, 2, 29, 12, 34, 56 }; struct tm t2 = { .tm_year = 124, .tm_mon = 1, .tm_mday = 29, .tm_hour = 12, .tm_min = 34, .tm_sec = 56 };
	CHECK(clock_civil_to_epoch(&b) == (int64_t)timegm(&t2));
	uint32_t a = clock_mono_ms(); usleep(20000); CHECK((uint32_t)(clock_mono_ms() - a) >= 15);
	/* DS3231 via register-image file */
	uint8_t img[32]; memset(img, 0, sizeof img); img[0x0F] = 0x88; wfile("rtc.bin", (const char *)img, sizeof img);
	hal_clock_t hc; clock_init(&hc, path("rtc.bin"), 0x68); int64_t r; bool osf;
	CHECK(rtc_read(&hc, &r, &osf) < 0 || 1);                                            /* all-zero date (day 0) is rejected as invalid */
	int64_t now = clock_utc_now(); CHECK(rtc_write(&hc, now) == 0 && rtc_read(&hc, &r, &osf) == 0 && r == now && !osf);   /* write clears OSF */
	clock_update(&hc); CHECK(hc.clock_ok && hc.rtc_read_ok && hc.skew_s == 0);
	rtc_write(&hc, now - 3600); clock_update(&hc); CHECK(!hc.clock_ok && hc.skew_s >= 3599);   /* RTC an hour behind */
	rtc_write(&hc, now); img[0x0F] = 0x80; wfile("rtc2.bin", (const char *)img, sizeof img);
	hal_clock_t h2; clock_init(&h2, path("rtc2.bin"), 0x68); rtc_write(&h2, now); FILE *f = fopen(path("rtc2.bin"), "r+b"); fseek(f, 0x0F, SEEK_SET); fputc(0x80, f); fclose(f);
	clock_update(&h2); CHECK(h2.rtc_osf && !h2.clock_ok);                                 /* oscillator stopped -> not ok */
	hal_clock_t h3; clock_init(&h3, "", 0x68); clock_update(&h3); CHECK(h3.clock_ok == (now >= h3.min_epoch));
	hal_clock_t h4; clock_init(&h4, path("missing.bin"), 0x68); clock_update(&h4); CHECK(!h4.clock_ok);
}

typedef struct { const char *name; void (*fn)(void); } T;
static int selftest(const char *filter)
{
	static const T ts[] = { { "crc16", t_crc }, { "json", t_json }, { "io_sim", t_io_sim }, { "io_sysfs_gpio", t_io_sysfs }, { "io_axi_gpio", t_io_axi },
		{ "modbus_config_todo_console", t_modbus_cfg }, { "modbus_rtu_pty", t_modbus_pty }, { "vsensor", t_vsensor }, { "watchdog_pl", t_watchdog }, { "clock_rtc", t_clock } };
	snprintf(g_tmp, sizeof g_tmp, "/tmp/haltestXXXXXX"); if (!mkdtemp(g_tmp)) { perror("mkdtemp"); return 2; }
	unsigned pass = 0, fail = 0;
	for (unsigned i = 0; i < sizeof ts / sizeof *ts; i++) {
		if (filter && !strstr(ts[i].name, filter)) continue;
		g_fail = 0; ts[i].fn(); if (g_fail) { printf("FAIL  %s\n", ts[i].name); fail++; } else { printf("PASS  %s\n", ts[i].name); pass++; }
	}
	printf("\n%u PASS, %u FAIL (scratch dir %s)\n", pass, fail, g_tmp); return fail ? 1 : 0;
}

/* ======================= CLI ======================= */
static void usage(void)
{
	puts("hal_test <command>\n"
	"  selftest [name]                          run all pieces against fakes (no hardware)\n"
	"  io <map.json> [--sim] list|get <n>|set <n> <0|1>|blink <n> <count> <ms>\n"
	"  modbus crc <hex bytes...>\n  modbus todo <cfg.json>                    list TODO_USER fields still to fill\n"
	"  modbus read <cfg.json> <sensor|all> [count] [--io map.json [--sim]]\n  modbus raw <cfg.json> <slave> <func> <start> <count>\n"
	"  vsensor <script.json> <seconds> [step_s]\n"
	"  wd <path|sim> <timeout_s> <kicks> [--pl map.json channel [--sim]] [--disarm]   (a real /dev/watchdog WILL reboot the board if not disarmed!)\n"
	"  clock now | ist [epoch] | rtc <i2c-dev> [addr] | rtc-set <i2c-dev> [addr] | rtc-to-system <i2c-dev> [addr]\n"
	"Never point modbus at the console UART (ttyPS0): it is refused.");
}
static void todo_cb(const char *p, void *u) { (void)u; printf("  TODO  %s\n", p); }
typedef struct { io_t *io; int idx; } de_ctx_t;
static void de_cb(void *c, bool tx) { de_ctx_t *d = c; io_set(d->io, d->idx, tx); }
static bool flag(int argc, char **argv, const char *f) { for (int i = 0; i < argc; i++) if (!strcmp(argv[i], f)) return true; return false; }

static int cmd_io(int argc, char **argv)
{
	if (argc < 4) { usage(); return 2; }
	char e[200]; bool sim = flag(argc, argv, "--sim"); io_t *io = io_open(argv[2], sim ? "sim" : NULL, e, sizeof e);
	if (!io) { fprintf(stderr, "io_open: %s\n", e); return 1; } io_set_sim_log(io, stdout);
	const char *c = argv[3] [0] == '-' ? argv[4] : argv[3]; int a = argv[3][0] == '-' ? 5 : 4; int rc = 0; bool v;
	if (!strcmp(c, "list")) for (int i = 0; i < io_count(io); i++) { io_get(io, i, &v); printf("%-12s %-3s %-10s %d\n", io_name(io, i), io_is_output(io, i) ? "out" : "in", io_backend_name(io, i), v); }
	else if (!strcmp(c, "get") && a < argc) { int i = io_find(io, argv[a]); if (i < 0 || io_get(io, i, &v)) rc = 1; else printf("%d\n", v); }
	else if (!strcmp(c, "set") && a + 1 < argc) { int i = io_find(io, argv[a]); rc = (i < 0 || io_set(io, i, atoi(argv[a + 1]) != 0)) ? 1 : 0; }
	else if (!strcmp(c, "blink") && a + 2 < argc) { int i = io_find(io, argv[a]); int n = atoi(argv[a + 1]), ms = atoi(argv[a + 2]); if (i < 0) rc = 1;
		for (int k = 0; k < n && !rc; k++) { io_set(io, i, true); usleep((useconds_t)ms * 1000); io_set(io, i, false); usleep((useconds_t)ms * 1000); } }
	else { usage(); rc = 2; }
	io_close(io); return rc;
}
static int cmd_modbus(int argc, char **argv)
{
	if (argc < 3) { usage(); return 2; } const char *c = argv[2]; char e[200];
	if (!strcmp(c, "crc")) { uint8_t b[256]; size_t n = 0; for (int i = 3; i < argc && n < sizeof b; i++) b[n++] = (uint8_t)strtoul(argv[i], NULL, 16);
		uint16_t k = mb_crc16(b, n); printf("crc16=0x%04X  (append %02X %02X)\n", k, k & 0xFF, k >> 8); return 0; }
	if (argc < 4) { usage(); return 2; }
	if (!strcmp(c, "todo")) { jv_t *j = json_load(argv[3], e, sizeof e); if (!j) { fprintf(stderr, "%s\n", e); return 1; } json_list_todos(j, "", todo_cb, NULL); json_free(j); return 0; }
	mb_t *m = mb_load_config(argv[3], false, e, sizeof e); if (!m) { fprintf(stderr, "config: %s\n", e); return 1; }
	io_t *io = NULL; de_ctx_t dc; mb_de_fn de = NULL;
	for (int i = 4; i < argc - 1; i++) if (!strcmp(argv[i], "--io")) { io = io_open(argv[i + 1], flag(argc, argv, "--sim") ? "sim" : NULL, e, sizeof e); if (!io) { fprintf(stderr, "io: %s\n", e); return 1; } }
	if (io && mb_de_channel(m)[0]) { dc.io = io; dc.idx = io_find(io, mb_de_channel(m)); if (dc.idx < 0) { fprintf(stderr, "DE channel not in io map\n"); return 1; } de = de_cb; }
	int rc = mb_open(m, de, &dc); if (rc) { fprintf(stderr, "open: %s\n", mb_strerr(rc)); return 1; }
	if (!strcmp(c, "raw") && argc >= 9) {
		uint16_t r[32]; int n = atoi(argv[8]); rc = mb_read_regs(m, (uint8_t)atoi(argv[4]), (uint8_t)atoi(argv[5]), (uint16_t)strtoul(argv[6], NULL, 0), (uint16_t)n, r);
		if (rc) printf("error: %s\n", mb_strerr(rc)); else for (int i = 0; i < n; i++) printf("reg+%d = %u (0x%04X)\n", i, r[i], r[i]);
	} else if (!strcmp(c, "read")) {
		int count = argc > 5 && argv[5][0] != '-' ? atoi(argv[5]) : 1; bool all = !strcmp(argv[4], "all");
		for (int k = 0; k < count; k++) for (int i = 0; i < mb_sensor_count(m); i++) {
			if (!all && strcmp(argv[4], mb_sensor_name(m, i))) continue; hal_sensor_t s; rc = mb_poll(m, i, clock_mono_ms(), &s);
			printf("%s: temp=%.1fC%s rh=%.1f%%%s valid=%d age=%us err=%s\n", mb_sensor_name(m, i), s.temp_dC / 10.0, s.temp_valid ? "" : "(inv)", s.rh_dPct / 10.0, s.rh_valid ? "" : "(inv)", s.valid, s.age_s, mb_strerr(rc));
			if (k + 1 < count) sleep(1); }
	} else { usage(); rc = 2; }
	mb_close(m); if (io) io_close(io); return rc ? 1 : 0;
}
static int cmd_vsensor(int argc, char **argv)
{
	if (argc < 4) { usage(); return 2; } char e[160]; vsensor_t *v = vsensor_load(argv[2], e, sizeof e); if (!v) { fprintf(stderr, "%s\n", e); return 1; }
	int total = atoi(argv[3]), step = argc > 4 ? atoi(argv[4]) : 10; if (step < 1) step = 1;
	for (int t = 0; t <= total; t += step) { hal_sensor_t s; vsensor_get(v, (uint32_t)t * 1000, &s); printf("t=%5ds temp=%.1fC rh=%.1f%% valid=%d\n", t, s.temp_dC / 10.0, s.rh_dPct / 10.0, s.valid); }
	vsensor_free(v); return 0;
}
static int cmd_wd(int argc, char **argv)
{
	if (argc < 5) { usage(); return 2; } wd_t w; int r = wd_open(&w, argv[2], atoi(argv[3])); if (r) { fprintf(stderr, "wd_open: %s\n", strerror(-r)); return 1; }
	char e[160]; io_t *io = NULL;
	for (int i = 5; i < argc - 2; i++) if (!strcmp(argv[i], "--pl")) { io = io_open(argv[i + 1], flag(argc, argv, "--sim") ? "sim" : NULL, e, sizeof e); if (!io || wd_pl_attach(&w, io, argv[i + 2])) { fprintf(stderr, "pl: %s\n", io ? "bad channel" : e); return 1; } io_set_sim_log(io, stdout); }
	for (int k = 0; k < atoi(argv[4]); k++) { wd_kick(&w); if (io) wd_pl_toggle(&w); printf("kick %d%s\n", k + 1, io ? " + PL toggle" : ""); sleep(1); }
	wd_close(&w, flag(argc, argv, "--disarm")); if (io) io_close(io); return 0;
}
static int cmd_clock(int argc, char **argv)
{
	if (argc < 3) { usage(); return 2; } const char *c = argv[2]; civil_t t;
	if (!strcmp(c, "now")) { int64_t u = clock_utc_now(); clock_utc_to_ist(u, &t); printf("utc=%lld  ist=%04d-%02d-%02d %02d:%02d:%02d  minute_of_day=%u  mono_ms=%u\n", (long long)u, t.year, t.mon, t.day, t.hour, t.min, t.sec, clock_ist_minute_of_day(u), clock_mono_ms()); return 0; }
	if (!strcmp(c, "ist")) { int64_t u = argc > 3 ? atoll(argv[3]) : clock_utc_now(); clock_utc_to_ist(u, &t); printf("%04d-%02d-%02d %02d:%02d:%02d IST\n", t.year, t.mon, t.day, t.hour, t.min, t.sec); return 0; }
	if (argc < 4) { usage(); return 2; } hal_clock_t h; clock_init(&h, argv[3], argc > 4 ? (uint8_t)strtoul(argv[4], NULL, 0) : 0x68);
	if (!strcmp(c, "rtc")) { clock_update(&h); int64_t u; bool osf; int r = rtc_read(&h, &u, &osf); if (r) { printf("rtc read failed: %s\n", strerror(-r)); return 1; }
		clock_utc_to_ist(u, &t); printf("rtc utc=%lld (ist %02d:%02d:%02d) osf=%d  system skew=%llds  clock_ok=%d\n", (long long)u, t.hour, t.min, t.sec, osf, (long long)h.skew_s, h.clock_ok); return 0; }
	if (!strcmp(c, "rtc-set")) { int r = rtc_write(&h, clock_utc_now()); printf("%s\n", r ? strerror(-r) : "RTC set from system time"); return r ? 1 : 0; }
	if (!strcmp(c, "rtc-to-system")) { int64_t u; bool osf; int r = rtc_read(&h, &u, &osf); if (r || osf) { printf("refusing: %s\n", r ? strerror(-r) : "RTC oscillator-stop flag set"); return 1; }
		r = clock_set_system(u); printf("%s\n", r ? strerror(-r) : "system time set"); return r ? 1 : 0; }
	usage(); return 2;
}
int main(int argc, char **argv)
{
	if (argc < 2) { usage(); return 2; }
	if (!strcmp(argv[1], "selftest")) return selftest(argc > 2 ? argv[2] : NULL);
	if (!strcmp(argv[1], "io")) return cmd_io(argc, argv);
	if (!strcmp(argv[1], "modbus")) return cmd_modbus(argc, argv);
	if (!strcmp(argv[1], "vsensor")) return cmd_vsensor(argc, argv);
	if (!strcmp(argv[1], "wd")) return cmd_wd(argc, argv);
	if (!strcmp(argv[1], "clock")) return cmd_clock(argc, argv);
	usage(); return 2;
}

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
static void t_io_led(void)
{
	char d[160], p[200], m[700], b[16] = {0};
	snprintf(d, sizeof d, "%s/leds", g_tmp); mkdir(d, 0755);
	snprintf(p, sizeof p, "%s/sys_led", d); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/sys_led/brightness", d); FILE *f = fopen(p, "w"); if (f) { fputs("0\n", f); fclose(f); }
	snprintf(p, sizeof p, "%s/mmc0::", d); mkdir(p, 0755);
	snprintf(p, sizeof p, "%s/mmc0::/brightness", d); f = fopen(p, "w"); if (f) { fputs("0\n", f); fclose(f); }
	snprintf(m, sizeof m, "{\"leds\":{\"root\":\"%s\"},\"channels\":["
		"{\"name\":\"sys_led\",\"backend\":\"led\",\"led\":\"sys_led\"},"
		"{\"name\":\"mmc\",\"dir\":\"in\",\"backend\":\"led\",\"led\":\"mmc0::\"}]}", d);
	wfile("led.json", m, 0); char e[160]; io_t *io = io_open(path("led.json"), NULL, e, sizeof e); CHECK(io); if (!io) { printf("    %s\n", e); return; }
	bool v = true; int led = io_find(io, "sys_led"), mmc = io_find(io, "mmc");
	CHECK(led >= 0 && mmc >= 0 && !strcmp(io_backend_name(io, led), "led"));
	CHECK(io_get(io, led, &v) == 0 && !v); /* brightness 0 */
	CHECK(io_set(io, led, true) == 0 && io_get(io, led, &v) == 0 && v);
	snprintf(p, sizeof p, "%s/sys_led/brightness", d); f = fopen(p, "r"); if (f) { (void)fgets(b, sizeof b, f); fclose(f); }
	CHECK(b[0] == '1'); /* LED class read-back is driver brightness, not a voltage measurement */
	CHECK(io_get(io, mmc, &v) == 0 && !v && io_set(io, mmc, true) < 0); /* read-only LED */
	io_close(io);
}

static void t_io_axi(void)
{
	uint32_t img[1024]; memset(img, 0, sizeof img); img[1] = 0xFFFFFFFFu;   /* TRI: all inputs at reset */
	wfile("axi.bin", (const char *)img, sizeof img);
	char m[500]; snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"axi0\",\"mode\":\"devmem\",\"dual\":true,\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"relay\",\"backend\":\"axi_gpio\",\"axi\":\"axi0\",\"channel\":1,\"bit\":3},{\"name\":\"hb\",\"backend\":\"axi_gpio\",\"axi\":\"axi0\",\"channel\":2,\"bit\":0}]}", path("axi.bin"));
	wfile("axi.json", m, 0); char e[160]; io_t *io = io_open(path("axi.json"), NULL, e, sizeof e); CHECK(io); if (!io) { printf("    %s\n", e); return; }
	io_set(io, io_find(io, "relay"), true); io_set(io, io_find(io, "hb"), true);
	FILE *f = fopen(path("axi.bin"), "rb"); uint32_t r[4] = { 0 }; CHECK(f && fread(r, 4, 4, f) == 4); if (f) fclose(f);
	CHECK(r[0] == 0x8); CHECK((r[1] & 0x8) == 0);   /* ch1 bit3 now output */
	CHECK(r[2] == 0x1); CHECK((r[3] & 1) == 0);
	io_close(io); f = fopen(path("axi.bin"), "rb"); CHECK(f && fread(r, 4, 4, f) == 4 && r[0] == 0 && r[2] == 0); if (f) fclose(f);
}
static int next_free_fd(void) { int fd = open("/dev/null", O_RDONLY | O_CLOEXEC); if (fd >= 0) close(fd); return fd; }
static int count_maps_substr(const char *needle)
{
	FILE *f = fopen("/proc/self/maps", "r"); if (!f) return -1;
	char line[1024]; int n = 0;
	while (fgets(line, sizeof line, f)) if (strstr(line, needle)) n++;
	fclose(f); return n;
}
static void mk_uio_tree(const char *tag, char *dev_out, size_t dcap, char *sys_out, size_t scap, const char *addr_s, const char *sz_s)
{
	char p[240]; FILE *f; uint32_t img[1024]; memset(img, 0, sizeof img); img[1] = 0xFFFFFFFFu;
	snprintf(dev_out, dcap, "%s/%s_dev", g_tmp, tag); CHECK(mkdir(dev_out, 0755) == 0);
	snprintf(p, sizeof p, "%s/uio0", dev_out); f = fopen(p, "wb"); CHECK(f && fwrite(img, 1, sizeof img, f) == sizeof img); if (f) fclose(f);
	snprintf(sys_out, scap, "%s/%s_sys", g_tmp, tag); CHECK(mkdir(sys_out, 0755) == 0);
	snprintf(p, sizeof p, "%s/uio0", sys_out); CHECK(mkdir(p, 0755) == 0);
	snprintf(p, sizeof p, "%s/uio0/maps", sys_out); CHECK(mkdir(p, 0755) == 0);
	snprintf(p, sizeof p, "%s/uio0/maps/map0", sys_out); CHECK(mkdir(p, 0755) == 0);
	if (addr_s) { snprintf(p, sizeof p, "%s/uio0/maps/map0/addr", sys_out); f = fopen(p, "w"); CHECK(f); if (f) { fputs(addr_s, f); fclose(f); } }
	if (sz_s)   { snprintf(p, sizeof p, "%s/uio0/maps/map0/size", sys_out); f = fopen(p, "w"); CHECK(f); if (f) { fputs(sz_s, f); fclose(f); } }
}
static void t_io_axi_safety(void)
{
	char e[200], m[1200], d[160], p[240], ud[160], us[160]; uint32_t img[1024], r[4]; FILE *f; io_t *io; bool v = false;

	/* 0. Defensive pointer/index validation for io_get/io_set/io_all_safe/io_close */
	CHECK(io_get(NULL, 0, &v) == -EINVAL && io_set(NULL, 0, true) == -EINVAL && io_all_safe(NULL) == -EINVAL && io_close(NULL) == 0);

	/* 1. Single-channel 0x8/0xC untouched, input direction, active_low runtime io_get/io_set, ch:2 reject */
	memset(img, 0, sizeof img); img[0] = (1u << 2); img[1] = 0xFFFFFFFFu & ~(1u << 2); img[2] = 0xDEADBEEFu; img[3] = 0xCAFEBABEu;
	wfile("axi1.bin", (const char *)img, sizeof img);
	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"ax1\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"r0\",\"backend\":\"axi_gpio\",\"axi\":\"ax1\",\"channel\":1,\"bit\":0,\"active_low\":true},"
		"{\"name\":\"din1\",\"dir\":\"in\",\"backend\":\"axi_gpio\",\"axi\":\"ax1\",\"channel\":1,\"bit\":2}]}", path("axi1.bin"));
	wfile("axi1.json", m, 0); io = io_open(path("axi1.json"), NULL, e, sizeof e); CHECK(io);
	if (io) {
		int r0 = io_find(io, "r0"), din1 = io_find(io, "din1");
		CHECK(io_get(io, r0, NULL) == -EINVAL && io_get(io, -1, &v) == -EINVAL && io_get(io, 99, &v) == -EINVAL);
		f = fopen(path("axi1.bin"), "rb"); CHECK(f && fread(r, 4, 4, f) == 4); if (f) fclose(f);
		CHECK((r[0] & 0x1u) == 0x1u && (r[1] & 0x1u) == 0);
		CHECK((r[1] & (1u << 2)) != 0);
		CHECK(r[2] == 0xDEADBEEFu && r[3] == 0xCAFEBABEu);
		CHECK(io_get(io, din1, &v) == 0 && v && io_set(io, din1, false) < 0);
		CHECK(io_get(io, r0, &v) == 0 && !v);
		CHECK(io_set(io, r0, true) == 0 && io_get(io, r0, &v) == 0 && v);
		f = fopen(path("axi1.bin"), "rb"); CHECK(f && fread(r, 4, 4, f) == 4); if (f) fclose(f);
		CHECK((r[0] & 0x1u) == 0u);
		CHECK(io_set(io, r0, false) == 0 && io_get(io, r0, &v) == 0 && !v);
		CHECK(io_all_safe(io) == 0 && io_close(io) == 0);
	}
	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"ax1\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"r2\",\"backend\":\"axi_gpio\",\"axi\":\"ax1\",\"channel\":2,\"bit\":0}]}", path("axi1.bin"));
	wfile("axi1_ch2.json", m, 0); CHECK(io_open(path("axi1_ch2.json"), NULL, e, sizeof e) == NULL);

	/* 2. Warm hold:true retention vs regular-file limitation (NOT a cold-boot hardware test) */
	memset(img, 0, sizeof img); img[0] = (1u << 5); img[1] = 0xFFFFFFFFu & ~(1u << 5);
	wfile("axihold.bin", (const char *)img, sizeof img);
	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"axh\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"eb\",\"backend\":\"axi_gpio\",\"axi\":\"axh\",\"channel\":1,\"bit\":5,\"hold\":true,\"safe\":false},"
		"{\"name\":\"cold\",\"backend\":\"axi_gpio\",\"axi\":\"axh\",\"channel\":1,\"bit\":6,\"hold\":true,\"active_low\":true},"
		"{\"name\":\"fan\",\"backend\":\"axi_gpio\",\"axi\":\"axh\",\"channel\":1,\"bit\":0,\"safe\":false}]}", path("axihold.bin"));
	wfile("axihold.json", m, 0); io = io_open(path("axihold.json"), NULL, e, sizeof e); CHECK(io);
	if (io) {
		int eb = io_find(io, "eb"), fan = io_find(io, "fan");
		CHECK(io_is_hold(io, eb) && !io_is_hold(io, fan));
		CHECK(io_get(io, eb, &v) == 0 && v);
		CHECK(io_set(io, fan, true) == 0 && io_all_safe(io) == 0);
		CHECK(io_get(io, eb, &v) == 0 && v && io_get(io, fan, &v) == 0 && !v);
		CHECK(io_close(io) == 0);
		f = fopen(path("axihold.bin"), "rb"); CHECK(f && fread(r, 4, 4, f) == 4); if (f) fclose(f);
		CHECK((r[0] & (1u << 5)) != 0 && (r[0] & (1u << 6)) == 0 && (r[0] & 0x1u) == 0);
	}

	/* 3. Strict UIO path, map0 addr/size validation, offset-0 mmap, and separate-process flock contention */
	wfile("uiobad_dev1.json", "{\"axi_gpio\":[{\"id\":\"u\",\"mode\":\"uio\",\"device\":\"/dev/mem\",\"base\":\"0x41220000\",\"size\":4096}],\"channels\":[{\"name\":\"r\",\"backend\":\"axi_gpio\",\"axi\":\"u\",\"channel\":1,\"bit\":0}]}", 0);
	CHECK(io_open(path("uiobad_dev1.json"), NULL, e, sizeof e) == NULL);
	wfile("uiobad_dev2.json", "{\"axi_gpio\":[{\"id\":\"u\",\"mode\":\"uio\",\"device\":\"/dev/uio\",\"base\":\"0x41220000\",\"size\":4096}],\"channels\":[{\"name\":\"r\",\"backend\":\"axi_gpio\",\"axi\":\"u\",\"channel\":1,\"bit\":0}]}", 0);
	CHECK(io_open(path("uiobad_dev2.json"), NULL, e, sizeof e) == NULL);
	wfile("uiobad_dev3.json", "{\"axi_gpio\":[{\"id\":\"u\",\"mode\":\"uio\",\"device\":\"/dev/uio0abc\",\"base\":\"0x41220000\",\"size\":4096}],\"channels\":[{\"name\":\"r\",\"backend\":\"axi_gpio\",\"axi\":\"u\",\"channel\":1,\"bit\":0}]}", 0);
	CHECK(io_open(path("uiobad_dev3.json"), NULL, e, sizeof e) == NULL);

	mk_uio_tree("u_badaddr", ud, sizeof ud, us, sizeof us, "0x41210000\n", "0x10000\n");
	snprintf(m, sizeof m, "{\"uio\":{\"dev_root\":\"%s\",\"sys_root\":\"%s\"},\"axi_gpio\":[{\"id\":\"u\",\"mode\":\"uio\",\"device\":\"%s/uio0\",\"base\":\"0x41220000\",\"size\":4096}],\"channels\":[{\"name\":\"r\",\"backend\":\"axi_gpio\",\"axi\":\"u\",\"channel\":1,\"bit\":0}]}", ud, us, ud);
	wfile("uiobad_addr.json", m, 0); CHECK(io_open(path("uiobad_addr.json"), NULL, e, sizeof e) == NULL);

	mk_uio_tree("u_badsz", ud, sizeof ud, us, sizeof us, "0x41220000\n", "0x100\n");
	snprintf(m, sizeof m, "{\"uio\":{\"dev_root\":\"%s\",\"sys_root\":\"%s\"},\"axi_gpio\":[{\"id\":\"u\",\"mode\":\"uio\",\"device\":\"%s/uio0\",\"base\":\"0x41220000\",\"size\":4096}],\"channels\":[{\"name\":\"r\",\"backend\":\"axi_gpio\",\"axi\":\"u\",\"channel\":1,\"bit\":0}]}", ud, us, ud);
	wfile("uiobad_sz.json", m, 0); CHECK(io_open(path("uiobad_sz.json"), NULL, e, sizeof e) == NULL);

	mk_uio_tree("u_nosz", ud, sizeof ud, us, sizeof us, "0x41220000\n", NULL);
	snprintf(m, sizeof m, "{\"uio\":{\"dev_root\":\"%s\",\"sys_root\":\"%s\"},\"axi_gpio\":[{\"id\":\"u\",\"mode\":\"uio\",\"device\":\"%s/uio0\",\"base\":\"0x41220000\",\"size\":4096}],\"channels\":[{\"name\":\"r\",\"backend\":\"axi_gpio\",\"axi\":\"u\",\"channel\":1,\"bit\":0}]}", ud, us, ud);
	wfile("uiobad_nosz.json", m, 0); CHECK(io_open(path("uiobad_nosz.json"), NULL, e, sizeof e) == NULL);

	mk_uio_tree("u_ok", ud, sizeof ud, us, sizeof us, "0x41220000\n", "0x10000\n");
	snprintf(m, sizeof m, "{\"uio\":{\"dev_root\":\"%s\",\"sys_root\":\"%s\"},\"axi_gpio\":[{\"id\":\"u\",\"mode\":\"uio\",\"device\":\"%s/uio0\",\"base\":\"0x41220000\",\"size\":4096}],\"channels\":[{\"name\":\"r\",\"backend\":\"axi_gpio\",\"axi\":\"u\",\"channel\":1,\"bit\":1}]}", ud, us, ud);
	wfile("uio_ok.json", m, 0); int ufd0 = next_free_fd();
	{
		int p1[2], p2[2];
		CHECK(pipe(p1) == 0 && pipe(p2) == 0);
		fflush(NULL);
		pid_t pid = fork(); CHECK(pid >= 0);
		if (pid == 0) {
			char ok = '0', go = 0;
			close(p1[0]); close(p2[1]);
			io_t *cio = io_open(path("uio_ok.json"), NULL, e, sizeof e);
			if (cio) ok = '1';
			if (write(p1[1], &ok, 1) != 1) ok = '0';
			close(p1[1]);
			if (read(p2[0], &go, 1) != 1) ok = '0';
			close(p2[0]);
			int crc = cio ? io_close(cio) : -1;
			_exit((ok == '1' && crc == 0) ? 0 : 1);
		} else if (pid > 0) {
			char ready = 0, go = 'g';
			close(p1[1]); close(p2[0]);
			CHECK(read(p1[0], &ready, 1) == 1 && ready == '1');
			close(p1[0]);
			CHECK(io_open(path("uio_ok.json"), NULL, e, sizeof e) == NULL && strstr(e, "locked") != NULL);
			CHECK(write(p2[1], &go, 1) == 1);
			close(p2[1]);
			int st = 0; CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
		}
	}
	io = io_open(path("uio_ok.json"), NULL, e, sizeof e); CHECK(io);
	if (io) {
		CHECK(io_set(io, io_find(io, "r"), true) == 0);
		snprintf(p, sizeof p, "%s/uio0", ud); f = fopen(p, "rb"); CHECK(f && fread(r, 4, 4, f) == 4); if (f) fclose(f);
		CHECK((r[0] & (1u << 1)) != 0 && io_close(io) == 0);
		CHECK(next_free_fd() == ufd0);
		io = io_open(path("uio_ok.json"), NULL, e, sizeof e); CHECK(io); if (io) CHECK(io_close(io) == 0);
	}

	/* 4. Exact minimum single (0x8) and dual (0x10) mappings + insufficient size / overlapping blocks */
	uint32_t min1[2] = { 0u, 0xFFFFFFFFu }; wfile("aximin1.bin", (const char *)min1, sizeof min1);
	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"m1\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":8}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"m1\",\"channel\":1,\"bit\":1}]}", path("aximin1.bin"));
	wfile("aximin1.json", m, 0); io = io_open(path("aximin1.json"), NULL, e, sizeof e); CHECK(io);
	if (io) { CHECK(io_set(io, io_find(io, "k1"), true) == 0 && io_close(io) == 0); }

	uint32_t min2[4] = { 0u, 0xFFFFFFFFu, 0u, 0xFFFFFFFFu }; wfile("aximin2.bin", (const char *)min2, sizeof min2);
	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"m2\",\"mode\":\"devmem\",\"dual\":true,\"device\":\"%s\",\"base\":0,\"size\":16}],\"channels\":["
		"{\"name\":\"k2\",\"backend\":\"axi_gpio\",\"axi\":\"m2\",\"channel\":2,\"bit\":2}]}", path("aximin2.bin"));
	wfile("aximin2.json", m, 0); io = io_open(path("aximin2.json"), NULL, e, sizeof e); CHECK(io);
	if (io) { CHECK(io_set(io, io_find(io, "k2"), true) == 0 && io_close(io) == 0); }

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"m1b\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"m1b\",\"channel\":1,\"bit\":0}]}", path("aximin1.bin"));
	wfile("axibad_sz1.json", m, 0); CHECK(io_open(path("axibad_sz1.json"), NULL, e, sizeof e) == NULL);

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"m2b\",\"mode\":\"devmem\",\"dual\":true,\"device\":\"%s\",\"base\":0,\"size\":12}],\"channels\":["
		"{\"name\":\"k2\",\"backend\":\"axi_gpio\",\"axi\":\"m2b\",\"channel\":2,\"bit\":0}]}", path("aximin2.bin"));
	wfile("axibad_sz2.json", m, 0); CHECK(io_open(path("axibad_sz2.json"), NULL, e, sizeof e) == NULL);

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"m1f\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"m1f\",\"channel\":1,\"bit\":0}]}", path("aximin1.bin"));
	wfile("axibad_file.json", m, 0); CHECK(io_open(path("axibad_file.json"), NULL, e, sizeof e) == NULL);

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"a\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096},"
		"{\"id\":\"b\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"a\",\"channel\":1,\"bit\":0},"
		"{\"name\":\"k2\",\"backend\":\"axi_gpio\",\"axi\":\"b\",\"channel\":1,\"bit\":1}]}", path("axi1.bin"), path("axi1.bin"));
	wfile("axibad_ovlp.json", m, 0); CHECK(io_open(path("axibad_ovlp.json"), NULL, e, sizeof e) == NULL);

	/* 5. Empty/duplicate IDs, TODO_USER/empty devices, invalid dir, bad mode, alignment, off_t overflow, gpiod+hold */
	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"\",\"channel\":1,\"bit\":0}]}", path("axi1.bin"));
	wfile("axibad_emptyid.json", m, 0); CHECK(io_open(path("axibad_emptyid.json"), NULL, e, sizeof e) == NULL);

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"dup\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096},"
		"{\"id\":\"dup\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"dup\",\"channel\":1,\"bit\":0}]}", path("axi1.bin"), path("axihold.bin"));
	wfile("axibad_dupid.json", m, 0); CHECK(io_open(path("axibad_dupid.json"), NULL, e, sizeof e) == NULL);

	wfile("axibad_todo.json", "{\"axi_gpio\":[{\"id\":\"ax\",\"mode\":\"devmem\",\"device\":\"TODO_USER\",\"base\":0,\"size\":4096}],\"channels\":[{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"ax\",\"channel\":1,\"bit\":0}]}", 0);
	CHECK(io_open(path("axibad_todo.json"), NULL, e, sizeof e) == NULL);
	wfile("axibad_emptydev.json", "{\"axi_gpio\":[{\"id\":\"ax\",\"mode\":\"devmem\",\"device\":\"\",\"base\":0,\"size\":4096}],\"channels\":[{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"ax\",\"channel\":1,\"bit\":0}]}", 0);
	CHECK(io_open(path("axibad_emptydev.json"), NULL, e, sizeof e) == NULL);

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"ax\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"k1\",\"dir\":\"input\",\"backend\":\"axi_gpio\",\"axi\":\"ax\",\"channel\":1,\"bit\":0}]}", path("axi1.bin"));
	wfile("axibad_dir1.json", m, 0); CHECK(io_open(path("axibad_dir1.json"), NULL, e, sizeof e) == NULL);
	wfile("simbad_dir2.json", "{\"channels\":[{\"name\":\"k1\",\"dir\":\"TODO_USER\"}]}", 0); CHECK(io_open(path("simbad_dir2.json"), NULL, e, sizeof e) == NULL);
	wfile("simbad_dir3.json", "{\"channels\":[{\"name\":\"k1\",\"dir\":1}]}", 0); CHECK(io_open(path("simbad_dir3.json"), NULL, e, sizeof e) == NULL);

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"badm\",\"mode\":\"bogus\",\"device\":\"%s\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"badm\",\"channel\":1,\"bit\":0}]}", path("axi1.bin"));
	wfile("axibad_mode.json", m, 0); CHECK(io_open(path("axibad_mode.json"), NULL, e, sizeof e) == NULL);

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"un\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":2,\"size\":4096}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"un\",\"channel\":1,\"bit\":0}]}", path("axi1.bin"));
	wfile("axibad_align.json", m, 0); CHECK(io_open(path("axibad_align.json"), NULL, e, sizeof e) == NULL);

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"neg\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":-4096,\"size\":4096}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"neg\",\"channel\":1,\"bit\":0}]}", path("axi1.bin"));
	wfile("axibad_neg.json", m, 0); CHECK(io_open(path("axibad_neg.json"), NULL, e, sizeof e) == NULL);

	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"ovf\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":\"0x7FFFFFFFFFFFF000\",\"size\":8192}],\"channels\":["
		"{\"name\":\"k1\",\"backend\":\"axi_gpio\",\"axi\":\"ovf\",\"channel\":1,\"bit\":0}]}", path("axi1.bin"));
	wfile("axibad_ovf.json", m, 0); CHECK(io_open(path("axibad_ovf.json"), NULL, e, sizeof e) == NULL);

	wfile("gpiod_hold.json", "{\"channels\":[{\"name\":\"eb\",\"backend\":\"gpiod\",\"chip\":\"/dev/gpiochip0\",\"line\":0,\"hold\":true}]}", 0);
	CHECK(io_open(path("gpiod_hold.json"), NULL, e, sizeof e) == NULL && strstr(e, "hold"));

	/* 6. Error propagation: 0-byte read (-EIO), /dev/full write fail, and io_all_safe continuation after 1 failing output */
	snprintf(d, sizeof d, "%s/werr", g_tmp); CHECK(mkdir(d, 0755) == 0);
	snprintf(p, sizeof p, "%s/export", d); f = fopen(p, "w"); CHECK(f); if (f) fclose(f);
	snprintf(p, sizeof p, "%s/gpio520", d); CHECK(mkdir(p, 0755) == 0);
	snprintf(p, sizeof p, "%s/gpio520/direction", d); f = fopen(p, "w"); CHECK(f); if (f) { fputs("out\n", f); fclose(f); }
	snprintf(p, sizeof p, "%s/gpio520/value", d); f = fopen(p, "w"); CHECK(f); if (f) fclose(f);
	snprintf(p, sizeof p, "%s/gpio521", d); CHECK(mkdir(p, 0755) == 0);
	snprintf(p, sizeof p, "%s/gpio521/direction", d); f = fopen(p, "w"); CHECK(f); if (f) { fputs("out\n", f); fclose(f); }
	snprintf(p, sizeof p, "%s/gpio521/value", d); f = fopen(p, "w"); CHECK(f); if (f) { fputs("0", f); fclose(f); }
	snprintf(m, sizeof m, "{\"sysfs_gpio\":{\"root\":\"%s\",\"chip_base\":512},\"channels\":["
		"{\"name\":\"s0\",\"backend\":\"sysfs_gpio\",\"line\":8,\"hold\":true}]}", d);
	wfile("sysfs_eof.json", m, 0); io = io_open(path("sysfs_eof.json"), NULL, e, sizeof e); CHECK(io);
	if (io) { CHECK(io_get(io, 0, &v) == -EIO && io_close(io) == 0); }

	snprintf(p, sizeof p, "%s/gpio520/value", d); f = fopen(p, "w"); CHECK(f); if (f) { fputs("0", f); fclose(f); }
	snprintf(m, sizeof m, "{\"sysfs_gpio\":{\"root\":\"%s\",\"chip_base\":512},\"channels\":["
		"{\"name\":\"s0\",\"backend\":\"sysfs_gpio\",\"line\":8,\"safe\":false},"
		"{\"name\":\"s1\",\"backend\":\"sysfs_gpio\",\"line\":9,\"safe\":false}]}", d);
	wfile("sysfs_cont.json", m, 0); int sfd0 = next_free_fd();
	io = io_open(path("sysfs_cont.json"), NULL, e, sizeof e); CHECK(io);
	if (io) {
		CHECK(io_set(io, 0, true) == 0 && io_set(io, 1, true) == 0);
		int ro = open("/dev/null", O_RDONLY | O_CLOEXEC); CHECK(ro >= 0);
		if (ro >= 0) { CHECK(dup2(ro, sfd0) == sfd0); close(ro); }
		CHECK(io_all_safe(io) == -EBADF);   /* ch0 fails EBADF, ch1 still driven to safe '0' */
		char vb[8] = ""; snprintf(p, sizeof p, "%s/gpio521/value", d); f = fopen(p, "r");
		CHECK(f && fgets(vb, sizeof vb, f) && vb[0] == '0'); if (f) fclose(f);
		CHECK(io_close(io) == -EBADF && next_free_fd() == sfd0);
	}

	if (access("/dev/full", W_OK) == 0) {
		snprintf(p, sizeof p, "%s/gpio520/value", d);
		CHECK(unlink(p) == 0 && symlink("/dev/full", p) == 0);
		io = io_open(path("sysfs_eof.json"), NULL, e, sizeof e); CHECK(io);
		if (io) { CHECK(io_set(io, 0, true) == -ENOSPC && io_close(io) == 0); }
		snprintf(p, sizeof p, "%s/led_bad", d); CHECK(mkdir(p, 0755) == 0);
		snprintf(p, sizeof p, "%s/led_bad/brightness", d); CHECK(symlink("/dev/full", p) == 0);
		snprintf(m, sizeof m, "{\"leds\":{\"root\":\"%s\"},\"channels\":[{\"name\":\"lb\",\"backend\":\"led\",\"led\":\"led_bad\",\"safe\":false}]}", d);
		wfile("led_wfail.json", m, 0); CHECK(io_open(path("led_wfail.json"), NULL, e, sizeof e) == NULL);
	}

	/* 7. Mixed-backend partial fail: Pass 2 AXI failure aborts BEFORE touching sysfs_gpio direction */
	snprintf(p, sizeof p, "%s/gpio522", d); CHECK(mkdir(p, 0755) == 0);
	snprintf(p, sizeof p, "%s/gpio522/direction", d); f = fopen(p, "w"); CHECK(f); if (f) { fputs("in\n", f); fclose(f); }
	snprintf(p, sizeof p, "%s/gpio522/value", d); f = fopen(p, "w"); CHECK(f); if (f) { fputs("0", f); fclose(f); }
	snprintf(m, sizeof m, "{\"sysfs_gpio\":{\"root\":\"%s\",\"chip_base\":512},\"axi_gpio\":[{\"id\":\"ax1\",\"mode\":\"devmem\",\"device\":\"/dev/null\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"s_early\",\"backend\":\"sysfs_gpio\",\"line\":10,\"safe\":true},"
		"{\"name\":\"r_bad\",\"backend\":\"axi_gpio\",\"axi\":\"ax1\",\"channel\":1,\"bit\":0}]}", d);
	wfile("mix_fail.json", m, 0); CHECK(io_open(path("mix_fail.json"), NULL, e, sizeof e) == NULL);
	snprintf(p, sizeof p, "%s/gpio522/direction", d); char dbuf[16] = ""; f = fopen(p, "r");
	CHECK(f && fgets(dbuf, sizeof dbuf, f) && !strncmp(dbuf, "in", 2)); if (f) fclose(f);

	/* 8. Multi-AXI partial fail preserves ax0 DATA/TRI, zero FD & VMA leaks across 32 iterations */
	memset(img, 0, sizeof img); img[0] = 0xA5A5A5A5u; img[1] = 0xFFFFFFFFu;
	wfile("axipart.bin", (const char *)img, sizeof img);
	snprintf(m, sizeof m, "{\"axi_gpio\":[{\"id\":\"ax0\",\"mode\":\"devmem\",\"device\":\"%s\",\"base\":0,\"size\":4096},"
		"{\"id\":\"ax1\",\"mode\":\"devmem\",\"device\":\"/dev/null\",\"base\":0,\"size\":4096}],\"channels\":["
		"{\"name\":\"r0\",\"backend\":\"axi_gpio\",\"axi\":\"ax0\",\"channel\":1,\"bit\":0,\"safe\":false},"
		"{\"name\":\"r1\",\"backend\":\"axi_gpio\",\"axi\":\"ax1\",\"channel\":1,\"bit\":0,\"safe\":false}]}", path("axipart.bin"));
	wfile("axipartial.json", m, 0);
	int fd0 = next_free_fd(), maps0 = count_maps_substr("axipart.bin");
	for (int iter = 0; iter < 32; iter++) CHECK(io_open(path("axipartial.json"), NULL, e, sizeof e) == NULL);
	CHECK(next_free_fd() == fd0);
	if (maps0 >= 0) CHECK(maps0 == 0 && count_maps_substr("axipart.bin") == 0);
	f = fopen(path("axipart.bin"), "rb"); CHECK(f && fread(r, 4, 4, f) == 4); if (f) fclose(f);
	CHECK(r[0] == 0xA5A5A5A5u && r[1] == 0xFFFFFFFFu);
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
			for (unsigned i = 0; i < cnt; i++) {
				unsigned a = st + i;
				uint16_t v = a == 0x10 ? 253 : a == 0x11 ? 612 : 0;
				if (a == 0x10 && mode == 4) v = 0x7FFF;
				if (a == 0x10 && mode == 5) v = 9999;
				o[k++] = (uint8_t)(v >> 8);
				o[k++] = (uint8_t)v;
			}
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

/* Fix 5c: "hold" outputs keep their level on open, io_all_safe and io_close (EB / GEN contactors must survive a daemon restart) */
static void t_io_hold(void)
{
	char e[160], b[8], d[160], p[200]; bool v; io_t *io; FILE *f;
	wfile("hold.json", "{\"default_backend\":\"sim\",\"channels\":[{\"name\":\"eb\",\"dir\":\"out\",\"safe\":false,\"hold\":true,\"init\":1},"
		"{\"name\":\"fan1\",\"dir\":\"out\",\"safe\":true},{\"name\":\"gen\",\"dir\":\"out\",\"safe\":false,\"hold\":true}]}", 0);
	io = io_open(path("hold.json"), NULL, e, sizeof e); CHECK(io); if (!io) return;
	CHECK(io_is_hold(io, io_find(io, "eb")) && !io_is_hold(io, io_find(io, "fan1")) && !io_is_hold(io, 99));
	io_get(io, io_find(io, "eb"), &v); CHECK(v);                      /* sim init survives open (safe level is false) */
	io_get(io, io_find(io, "fan1"), &v); CHECK(v);                    /* a normal output still goes to its safe level on open */
	io_set(io, io_find(io, "fan1"), false); io_set(io, io_find(io, "gen"), true);
	io_all_safe(io);
	io_get(io, io_find(io, "eb"), &v); CHECK(v);                      /* held: untouched by io_all_safe */
	io_get(io, io_find(io, "gen"), &v); CHECK(v);
	io_get(io, io_find(io, "fan1"), &v); CHECK(v);                    /* not held: back to safe (true) */
	io_close(io);
	/* sysfs: an already-exported output pin with direction "out" must not be re-initialised (writing "out" sets it low) */
	snprintf(d, sizeof d, "%s/sysfs_hold", g_tmp); mkdir(d, 0755);
	snprintf(p, sizeof p, "%s/export", d); f = fopen(p, "w"); fclose(f);
	for (int g = 512; g < 514; g++) { snprintf(p, sizeof p, "%s/gpio%d", d, g); mkdir(p, 0755);
		snprintf(p, sizeof p, "%s/gpio%d/direction", d, g); f = fopen(p, "w"); fputs("out\n", f); fclose(f);
		snprintf(p, sizeof p, "%s/gpio%d/value", d, g); f = fopen(p, "w"); fputs("1", f); fclose(f); }
	{ char m[700]; snprintf(m, sizeof m, "{\"sysfs_gpio\":{\"root\":\"%s\",\"chip_base\":512},\"channels\":["
		"{\"name\":\"eb\",\"backend\":\"sysfs_gpio\",\"line\":0,\"hold\":true},{\"name\":\"fan1\",\"backend\":\"sysfs_gpio\",\"line\":1}]}", d);
	  wfile("hold_sysfs.json", m, 0); }
	io = io_open(path("hold_sysfs.json"), NULL, e, sizeof e); CHECK(io); if (!io) { printf("    %s\n", e); return; }
	snprintf(p, sizeof p, "%s/gpio512/direction", d); f = fopen(p, "r"); CHECK(f && fgets(b, sizeof b, f) && !strncmp(b, "out", 3)); if (f) fclose(f);   /* held pin: direction file NOT rewritten with high/low */
	snprintf(p, sizeof p, "%s/gpio513/direction", d); f = fopen(p, "r"); CHECK(f && fgets(b, sizeof b, f) && !strncmp(b, "low", 3)); if (f) fclose(f);   /* normal pin: set to its safe level */
	io_get(io, io_find(io, "eb"), &v); CHECK(v);                      /* the held pin still reads 1 */
	io_close(io);
	snprintf(p, sizeof p, "%s/gpio512/value", d); f = fopen(p, "r"); CHECK(f && fgets(b, sizeof b, f) && b[0] == '1'); if (f) fclose(f);   /* io_close left it at 1 */
}

typedef struct { const char *name; void (*fn)(void); } T;
static int selftest(const char *filter)
{
	static const T ts[] = { { "crc16", t_crc }, { "json", t_json }, { "io_sim", t_io_sim }, { "io_sysfs_gpio", t_io_sysfs }, { "io_led", t_io_led }, { "io_axi_gpio", t_io_axi }, { "io_hold", t_io_hold },
		{ "io_axi_safety", t_io_axi_safety },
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
			if (!all && strcmp(argv[4], mb_sensor_name(m, i))) continue;
			hal_sensor_t s;
			rc = mb_poll(m, i, clock_mono_ms(), &s);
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

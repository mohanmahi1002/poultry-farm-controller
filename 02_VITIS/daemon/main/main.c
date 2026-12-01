#define _POSIX_C_SOURCE 200809L
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include "daemon.h"
#include "logstore.h"

static void on_term(int s) { (void)s; daemon_sig_term = 1; }
static void on_hup(int s) { (void)s; daemon_sig_hup = 1; }
static void on_usr1(int s) { (void)s; daemon_sig_usr1 = 1; }
static void install(int sig, void (*fn)(int))
{
	struct sigaction sa;
	memset(&sa, 0, sizeof sa); sa.sa_handler = fn; sigemptyset(&sa.sa_mask);
	sigaction(sig, &sa, NULL);                         /* no SA_RESTART: poll() wakes up */
}
static void background(void)
{
	pid_t p = fork();
	if (p < 0) { perror("fork"); exit(1); }
	if (p > 0) _exit(0);
	setsid();
	int fd = open("/dev/null", O_RDWR);
	if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
}
static void usage(void)
{
	fputs("usage: poultryd [--sim] [--config daemon.json] [--data-dir DIR] [--foreground] [--selftest]\n", stderr);
}
int main(int argc, char **argv)
{
	static const struct option lo[] = { { "sim", 0, 0, 's' }, { "config", 1, 0, 'c' }, { "data-dir", 1, 0, 'd' },
		{ "foreground", 0, 0, 'f' }, { "selftest", 0, 0, 't' }, { "help", 0, 0, 'h' }, { 0, 0, 0, 0 } };
	bool sim = false, fg = false, selftest = false; const char *conf = NULL, *ddir = NULL;
	daemon_cfg_t cfg; char err[200]; daemon_t *d; http_server_t *h; int c;
	while ((c = getopt_long(argc, argv, "", lo, NULL)) != -1) {
		if (c == 's') sim = true; else if (c == 'c') conf = optarg; else if (c == 'd') ddir = optarg;
		else if (c == 'f') fg = true; else if (c == 't') selftest = true; else { usage(); return c == 'h' ? 0 : 2; }
	}
	err[0] = 0;
	if (cfg_load(conf, sim, &cfg, err, sizeof err) < 0) { fprintf(stderr, "config error: %s\n", err); return 1; }
	if (ddir) { snprintf(cfg.data_dir, sizeof cfg.data_dir, "%s", ddir); snprintf(cfg.log_dir, sizeof cfg.log_dir, "%s", ddir); }
	if (!sim && cfg_check_real(&cfg, err, sizeof err) < 0) { fprintf(stderr, "refusing to run: %s\n", err); return 1; }
	if (selftest) return daemon_selftest(&cfg, stdout) ? 1 : 0;
	if (!fg) background();
	install(SIGTERM, on_term); install(SIGINT, on_term); install(SIGHUP, on_hup); install(SIGUSR1, on_usr1);
	signal(SIGPIPE, SIG_IGN);
	if (!(d = daemon_create(&cfg, err, sizeof err))) { fprintf(stderr, "startup failed: %s\n", err); return 1; }
	h = http_start(d, cfg.http_bind, cfg.http_port, err, sizeof err);
	if (h && http_set_auth(h, &cfg.http_auth, err, sizeof err) < 0) { log_event(3, "HTTP_AUTH_FAIL", err); http_stop(h); h = NULL; }   /* fail closed */
	if (!h) log_event(3, "HTTP_START_FAIL", err);          /* control loop matters more than the API */
	daemon_run(d, h);
	if (h) http_stop(h);
	daemon_shutdown(d);
	daemon_destroy(d);
	return 0;
}

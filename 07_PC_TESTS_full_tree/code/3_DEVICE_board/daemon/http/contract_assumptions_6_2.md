> **Historical (Task 6.2).** Since Fix 4 the server runs on the real engine; the mock engine and `tests/stub/daemon_api.h` are gone. Current facts: `http/API.md` and `FIX_PROGRESS.md` (Fix 4).

# contract_assumptions.md (Task 6.2)

The **Shared Contract was not provided**, and neither were the Task 6.1 results
(`daemon/main/`, `daemon_api.h`, `main.mk`) nor the Task 4/5 sources. Everything
below is an assumption; each one is isolated so it can be changed in one place.

| # | Assumption | Where to change |
|---|---|---|
| A1 | Endpoints exactly as in the task text; all JSON | `http_server.c` `dispatch()` |
| A2 | Engine interface = `tests/stub/daemon_api.h` (getters return JSON text, `daemon_submit_cmd`, `daemon_put_settings_json`, result codes `DAEMON_ERR_*`) | "ENGINE ADAPTER" macros at the top of `http_server.c` |
| A3 | `daemon_cmd_t` fields: `src, cmd, channel, value, has_value, reason`; `daemon_src_t` = `SRC_LOCAL/SRC_CLOUD/SRC_SIM` | `h_command()` |
| A4 | Required command field is only `cmd`; the engine validates the rest (400 on its INVALID) | `h_command()` |
| A5 | Auth as in the task: valid `X-Auth-Token` = `SRC_CLOUD`; loopback without token = `SRC_LOCAL` only if `trust_loopback`; `/api/health` open | `authorize()` |
| A6 | Loop poll API: `http_start(cfg)`, `http_service()`, `http_stop()`, `http_cfg_load(path)`; who calls them is 6.1's main loop | `http_server.h` |
| A7 | `daemon.json` has flat top level keys `bind, port, token, trust_loopback` (other keys, nested sections, `_comment` ignored). Default port 8080 | `http_cfg_load()` |
| A8 | `hal_json` API unknown, so a small private top level JSON reader is in `http_util.c` | `http_util.c` |
| A9 | Daemon CLI: `--config <file>`, `--selftest`, `--sim`; foreground process (the init script backgrounds it); no `--version` needed | `poultryd.init` `DAEMON_ARGS`, `update.sh` |
| A10 | Health JSON contains `"version":"<VERSION>"` (updater compares it) | `update.sh` `wait_health` |
| A11 | `main.mk` may define `MAIN_SRCS`; otherwise `main/*.c` minus `http_stub.c` | `Makefile` |
| A12 | Names of test sources: `hal/hal_test.c`, `core/test_core.c` (or `core/tests/`, `tests/`); skipped with a message if absent | `Makefile` |
| A13 | `POULTRYD_VERSION` is passed as `-D`; use it for the health JSON | `Makefile` |
| A14 | Install paths `/usr/local/bin`, `/etc/poultryd`, `/var/lib/poultryd` | top of `install.sh` |
| A15 | Update flow = GitHub Releases, assets `poultryd-<tag>.tar.gz` + `.sha256`, latest via `api.github.com/.../releases/latest`; the agent triggers it by running `poultryd-update.sh [tag]` | `update.sh` |
| A16 | Extra status codes beyond the task list: 431 (header too large), 401 (auth) | `API.md` |
| A17 | The daemon runs as root (needs `/dev/watchdog`, UART, GPIO) | `poultryd.init` |

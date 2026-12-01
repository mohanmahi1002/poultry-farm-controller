> **Historical (Task 6.2).** Since Fix 4 the server runs on the real engine; the mock engine and `tests/stub/daemon_api.h` are gone. Current facts: `http/API.md` and `FIX_PROGRESS.md` (Fix 4).

# Task 6.2 report

## Contract assumptions
The Shared Contract, the 6.1 output and Tasks 4/5 were **not provided**. See `contract_assumptions.md` (A1-A17). The most important: engine interface (`tests/stub/daemon_api.h`), daemon CLI flags, `"version"` in `/api/health`, GitHub release asset names for the updater, default port 8080.

## TODO_USER list (nothing was guessed)
* `deploy/install.sh`: `CLOUD_AGENT_SCRIPT`, `CLOUD_AGENT_START_NN` (until set, poultryd starts at S20 with a warning)
* `/etc/poultryd/update.conf`: `UPDATE_REPO`
* `/etc/poultryd/daemon.json` (from `daemon.json.template`): `token`, `modbus.{device,baud,parity,slave_ids}`, every channel `name/type/address/safe_state`. `install.sh` and the init script refuse to continue while any remain.
* Confirm: Vitis version (VITIS.md is for the Unified IDE 2023.2+; **which version do you use?**), whether the sysroot has sqlite, real daemon CLI flags.

## Tested on the PC (all passing)
* `tests/test_http.sh`: 53 checks against a mock engine: every endpoint, 400/401/404/405/409/413/422/431/503, source taken from the token and not from the body, bad and non-object JSON, oversize body and header, chunked rejected, 20 rapid and 20 concurrent requests, 4 stalled clients (10 requests still served, stalled ones dropped at ~5 s), 8 stalled clients (9th gets 503, recovers), loop lag (max service time 14 ms, limit 50).
* Code builds with `-std=c11 -Wall -Wextra -Werror -O2`.
* Makefile: sqlite probe (header + link), `make dist` produces tarball, SHA256SUMS and `.sha256` (checked with a host compiler in a scratch tree).
* `install.sh` (staging root): `--dry-run` writes nothing; exit 3 with TODO_USER; links and exit 0 after editing; third run idempotent; config untouched.
* `update.sh` (staging root + live mock): already current (0), forced update (0), bad SHA256 (2), wrong version in health -> automatic rollback (4), manual `--rollback` (0), lock released, config untouched.
* Init script: start/stop/restart/status, with `start-stop-daemon` and the plain fallback, TODO_USER refusal (6), SIGKILL after SIGTERM timeout.
* Shell syntax checked with dash; busybox itself and shellcheck were **not** available.

## Can only be tested on the board
* ARM cross build against the real sysroot; `file` ABI check; GLIBC match; `make static`
* Integration with the real 6.1 engine (`daemon_api.h` names, `http_service()` call from the tick loop, `--config/--selftest/--sim` flags)
* busybox `start-stop-daemon -b -m`, busybox `wget`/`curl` behaviour (HTTPS), `date`/`sort` in `update.sh`
* Boot order at runlevel 5 relative to the cloud agent; `/dev/watchdog` behaviour after SIGKILL
* Loop timing with the real engine on the Cortex-A9 (PC max loop gap was 41 ms with a 10 ms tick on a loaded sandbox; service time itself was at most 14 ms)

## Known limits
* 8 stalled clients can occupy all slots for up to 5 s (new clients get 503, never a hang).
* After a failed `start` health wait the process stays up so you can inspect it.
* IPv4 only; no TLS (loopback by design).

## First-boot checklist
Use the pre-flight list in `daemon/deploy/README.md` section 6. Short version: `--selftest`, `--sim`, fill TODO_USER, token + 401/200 check, unloaded outputs safe on stop and on `kill -9`, cold boot comes up before the agent, one harmless cloud command, update + rollback rehearsal, then loads one channel at a time.

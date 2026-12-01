# poultryd deployment

Layout of a release tarball `poultryd-<version>.tar.gz` (built by `make dist`):
`bin/` (poultryd, hal_test, test_core, poultryd.unstripped), `init/poultryd`,
`config/*.template`, `install.sh`, `update.sh`, `VERSION`, `SHA256SUMS`.
A separate `poultryd-<version>.tar.gz.sha256` checks the tarball itself.

## 1. First install on a fresh board

1. Copy the tarball and its `.sha256` to the board: `scp build/poultryd-*.tar.gz* root@<ip>:/tmp/`
2. `cd /tmp && sha256sum -c poultryd-<version>.tar.gz.sha256 && tar xzf poultryd-<version>.tar.gz && cd poultryd-<version>`
3. At the top of `install.sh` set `CLOUD_AGENT_SCRIPT` and `CLOUD_AGENT_START_NN` (TODO_USER until you do; poultryd then starts at `S20`, which may be **after** the agent).
4. `./install.sh --dry-run` shows everything it would do. Then `./install.sh`.
5. The first run installs the files and **stops with exit 3**, listing every `TODO_USER` in `/etc/poultryd/daemon.json` (line and text). Edit them, then run `./install.sh` again: it creates the runlevel links and starts the service.

`install.sh` is idempotent: it never overwrites `/etc/poultryd/daemon.json`, never touches `/var/lib/poultryd`, keeps the previous binary as `poultryd.prev`, and checks root and ARM.
Options: `--dry-run`, `--no-start`.

Runlevel 5 links: `/etc/rc5.d/S<NN>poultryd` (agent number minus one), stop links `K<100-NN>poultryd` in rc0/rc1/rc6 (so poultryd stops after the agent).

## 2. Service control

```
/etc/init.d/poultryd start | stop | restart | status | reload
```
* `start` waits up to 10 s for `GET /api/health` and reports FAILED otherwise (the process is left running for inspection; `stop` it).
* `stop` sends SIGTERM (the daemon drives outputs safe and disarms), waits 15 s, and only then SIGKILL. **A SIGKILL deliberately leaves the hardware watchdog armed: the board resets and the outputs fall to their hardware default state.** That is the fail-safe, not a bug.
* `reload` = SIGHUP. Overrides (timeouts, args): `/etc/default/poultryd`.
* The init script refuses to start while `daemon.json` still has `TODO_USER`.

## 3. Update

`/usr/local/sbin/poultryd-update.sh [<tag>] [--force] [--tarball F --sha256 F] [--rollback [dir]]`

ASSUMPTION (contract flow not provided): GitHub Releases with assets
`poultryd-<tag>.tar.gz` and `poultryd-<tag>.tar.gz.sha256`; set `UPDATE_REPO=owner/repo`
in `/etc/poultryd/update.conf`. Without a tag, the latest release is used.
Flow: download, verify SHA256, `--selftest` of the new binary, back up binaries + init script + a copy of `daemon.json` to `/var/backups/poultryd/<time>-<version>/` (last 3 kept), stop, install, start, wait for `/api/health` to report the new `"version"`, **roll back automatically** if it does not.
It never touches `/var/lib/poultryd` or settings.

| Exit | Meaning |
|---|---|
| 0 | updated, or already current |
| 1 | preflight failure, nothing changed |
| 2 | download or SHA256 failure, nothing changed |
| 3 | install failed, rolled back |
| 4 | health check failed, rolled back |
| 5 | **rollback failed: manual action needed** |

Log: `/var/log/poultryd-update.log`. Busybox `wget` often has **no HTTPS**: install curl, or fetch the files on a PC and use `--tarball/--sha256` (offline update).

### Rollback by hand
```
/usr/local/sbin/poultryd-update.sh --rollback          # newest backup
ls /var/backups/poultryd/                              # or pick one
/usr/local/sbin/poultryd-update.sh --rollback /var/backups/poultryd/<dir>
# fully manual:
/etc/init.d/poultryd stop
cp /var/backups/poultryd/<dir>/bin/* /usr/local/bin/ && cp /var/backups/poultryd/<dir>/init/poultryd /etc/init.d/
cp /var/backups/poultryd/<dir>/VERSION /usr/local/share/poultryd/VERSION
/etc/init.d/poultryd start
```

## 4. Where things live

| What | Where |
|---|---|
| binaries | `/usr/local/bin/{poultryd,hal_test,test_core}` (+ `.prev`) |
| config (token inside, mode 0600) | `/etc/poultryd/daemon.json`, `update.conf`; fresh templates `daemon.json.template` |
| data, settings, event log | `/var/lib/poultryd/` |
| console output of the fallback start path | `/var/log/poultryd.out` |
| update log / backups | `/var/log/poultryd-update.log`, `/var/backups/poultryd/` |
| installed version | `/usr/local/share/poultryd/VERSION` |
| pid file | `/var/run/poultryd.pid` |

## 5. Run in simulation on the board
```
/etc/init.d/poultryd stop
poultryd --sim --config /etc/poultryd/daemon.json     # no hardware is touched
curl http://127.0.0.1:8080/api/status
```
(`--sim` is the Task 6.1 flag; the script path comes from `sim_script` in the config.) The service must be stopped first: two daemons would fight for the same port and for the hardware.

## 6. Pre-flight checklist before connecting real loads

- [ ] `poultryd --selftest` passes on this board; `--sim` ran a full script with sensible status
- [ ] Every `TODO_USER` replaced; values checked against the wiring list, not guessed
- [ ] Modbus device is **not** `ttyPS0` (console); baud/parity match the slaves
- [ ] `token` set, `bind` is `127.0.0.1`; `curl` without token -> 401, with token -> 200
- [ ] Outputs' `safe_state` verified with the relay side **unloaded** (meter or lamp)
- [ ] `/etc/init.d/poultryd stop` leaves every output in its safe state
- [ ] Watchdog test: `kill -9` the daemon on the unloaded bench, the board resets within the watchdog timeout and outputs go safe
- [ ] Cold boot: service comes up by itself at runlevel 5, before the cloud agent, `status` shows health OK
- [ ] Cloud agent sends one harmless command; it shows source `cloud` in `/api/events`
- [ ] Update + rollback rehearsed once with a test release
- [ ] Only then connect real loads, one channel at a time

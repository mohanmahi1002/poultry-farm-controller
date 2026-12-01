# CHANGES in this zip (Fix 6e1: the agent reads the daemon state and fills net{} and board.agent)

On top of Fix 6d. Only `code/3_DEVICE_board/D_cloud_agent/` changed (plus docs). **`daemon/` and `code.gs` were NOT changed.**
6e is split in two: **6e1 (this zip)** = read + fill + merge, checked with a new `-S` switch; the sync body to the cloud is **not changed yet**. **6e2** = upload it.

## What now works
1. **`agent -S`** (new): reads `GET /api/state` from the daemon, fills the keys below, prints the document, exits. Exit 3 (nothing printed) when the daemon is down, answers an error, sends text that is not one JSON object, or the state is over 20 KB. For the installer ("is the network block right?") and for the tests.
2. **`net{eth0,ip,gw,dhcp,internet,cloud_ok}` is read from the board, never invented:**
   | key | where it comes from | when unknown |
   |---|---|---|
   | `eth0` | `"UP"` / `"DOWN"` from `/sys/class/net/<if>/operstate` (`unknown` -> `carrier` 1/0) | `null` |
   | `ip` | the kernel address of the interface (`SIOCGIFADDR`), IPv4 | `null` |
   | `gw` | default route of that interface in `/proc/net/route` (flags UP+GATEWAY, lowest metric) | `null` |
   | `dhcp` | `iface <if> inet dhcp|static` in `/etc/network/interfaces`; else a running `udhcpc`/`dhclient`/`dhcpcd` that names the interface | `null` (also for `manual`) |
   | `internet` | a TCP connect (3 s, nothing sent) to `internet_probe=a.b.c.d:port` from `agent.conf`; no address on the interface = `false` | `null` when `internet_probe` is not set |
   | `cloud_ok` | result of the last sync attempt: `true` ok, `false` failed | `null` until the first attempt (always `null` in `-S`) |
3. **`board.agent`** = agent version, **`board.device_id`** = `device_id` of `agent.conf` (both were `null` from the daemon). `board.firmware` stays `null` (the agent cannot read it).
4. **Everything else in the daemon state is passed through byte for byte** (same keys, same order). A state without `net` or `board`, an empty `{}`, `"board":null`, or a key named `net` inside a string or a nested object are all handled.
5. The slow facts (DHCP process scan, TCP probe) are re-read at most every `net_check_s` (60 s, minimum 10); link, address and gateway are read every time.

## Files edited
`agent/agent.c` (new section "Fix 6e1": `net_*`, `js_obj_set`, `build_state`, `print_state_once`, `-S`, `MAX_STATE`, new conf keys, `rt_t` fields; the sync cycle itself is untouched), `agent/agent.conf.example`, `agent_it.py` (mock daemon `/api/state`; it now **builds the agent itself**: before, a stale binary could be tested), `agent_real_it.py`, new `fixtures/state_sim.json` (a state captured from the real `poultryd --sim`), `FIX_PROGRESS.md`, `README_START_HERE.md`, this file.

## Decisions I took (owner: confirm or change)
1. `net.eth0` is `"UP"`/`"DOWN"` (the dashboard text in the master prompt: "eth0 UP/DOWN"). The contract gives no type.
2. `net.internet` needs an address in `agent.conf`; I did not build one in (rule 1: no invented addresses). **Until you set `internet_probe`, `net.internet` is `null`.**
3. `board.device_id` is filled too (the agent knows it from `agent.conf`; the task text named only `board.agent`).
4. `net.cloud_ok` in a state describes the PREVIOUS sync (the one in progress has not happened yet).
5. A state larger than 20 KB is dropped, not cut (a cut JSON would be worse than none). Today's state is about 4 KB.

## Tests (all run)
- `agent_it.py` (mock daemon + cloud, real wget/curl): **111/111** (64 old + 47 new): link states, 3 route cases + missing file, DHCP (static, manual, other interface, running client, a shell that only mentions udhcpc), internet (reachable, refused, 4 bad targets, no address), 6 bad interface names, 5 daemon failures, 5 odd state shapes, escaping of `device_id`, pass-through of every other key and the key order.
- `agent_real_it.py` (REAL `poultryd --sim`): **42/42** (35 + 7): all 20 contract-D keys present, 16 fans, same key set as the daemon, 4 KB, `net` from this machine (`lo`: 127.0.0.1), `board` filled, `fans`/`power`/`settings_version` identical to the daemon's.
- `cd daemon && make test-all`: PASS (unchanged: core 92, HAL 11, modules 46, storage 44, main 357, HTTP 269, selftest).
- `-std=c11 -Wall -Wextra -Wpedantic -Werror`: clean.
- Break tests, each caught, code restored byte for byte: gateway byte order swapped (2 FAIL); `unknown` link ignores carrier (2); DHCP client of ANY interface accepted (1); interface name not checked (6); existing keys not replaced (several).
- A first round of break tests caught nothing: `agent_it.py` ran a stale binary. Fixed (it builds now) and the round was repeated.

## NOT tested
Real board (a real `eth0`, BusyBox, `systemd-networkd` DHCP is not detected: `dhcp` is `null` there), real DHCP client names, `internet_probe` on a real internet, real Google. The upload itself is 6e2.

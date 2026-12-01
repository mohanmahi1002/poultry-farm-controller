# CHANGES in this zip (Fix 6a + 6b: cloud agent to the contract, first group)

On top of Fix 5g-6. Only `code/3_DEVICE_board/D_cloud_agent/` changed (plus docs). **`daemon/` (core, storage, hal, modules, main, http) was NOT changed.**

## 6a: every difference between the agent and the contract (the agent is `D_cloud_agent/agent/agent.c`, plain C; `agent_it.py` is only its test)

| # | Contract says | Agent did (before) | Status |
|---|---|---|---|
| G1 | Auth header `X-Auth-Token` (C) | `Authorization: Bearer` | **FIXED in 6b** |
| G2 | `GET /api/events?since=<seq>&max=<n>`, max 200 | `?since=&limit=`, batch_max up to 500 | **FIXED in 6b** (batch_max capped at 200) |
| G3 | Reply `{ok,epoch,oldest_seq,last_seq,events[{seq,...}]}` | read `oldest_id`, `last_id`, `id` | **FIXED in 6b** |
| G4 | Cloud (`code.gs sync`) numbers events by `id` | (same name as the old daemon) | **FIXED in 6b**: the agent sends the daemon `seq` as `id` |
| G5 | Command body is FLAT `{id,cmd,channel,value,duration_s,reason}` | forwards the cloud object as is (`args:{...}`, `by`, `ttl_s`): the daemon would lose `args` | **6c** |
| G6 | `POST /api/command` answers **202 `queued`**; then poll `GET /api/command/<id>` for `applied/rejected/expired` + `applied_at` | expects `applied_at` in the POST answer; treats 202 queued as "applied" | **6c** |
| G7 | Cloud request ids `C<n>` must be the daemon `id` (so a repeat is never run twice: daemon answers `duplicate:true`) | agent has its own at-most-once ring (kept); id is not sent to the daemon as a flat field | **6c** (keep ring + also send `id`) |
| G8 | Settings: `PUT /api/settings` with `base_version` (merge, 409 stale, 422 invalid, `clamped[]`) | `POST /api/settings` with `{id,name,value}` (daemon answers 405) | **6d: FIXED** (`CHANGES_FIX6d.md`; Q1 unanswered, default used) |
| G9 | `state` upload every sync (from `GET /api/state`, <= 20 KB), agent fills `net{}` and `board.agent` | no state upload at all | **6e** |
| G10 | `board` details every ~10 min | not sent | **6f** |
| G11 | Fast `pull` (every ~10 s) while a command is pending, 60 s otherwise | one sync per 60 s | **6g** |
| G12 | Event `kind` set: `alarm power feed config command boot health` (no `telemetry` events) | decimates `kind:"telemetry"` events | the code is harmless; real telemetry must come from `/api/state` (6e) |
| G13 | Command result states for the cloud: `queued delivered applied rejected expired failed` | reports `ok` true/false (+ `unknown`) | **6c**: map `rejected`/`expired` |
| G14 | Reply `msg` | reads `msg` / `error` | already OK |
| G15 | Layout: test next to the agent (D-D6) | `agent_it.py` used `../agent/poultry-agent` | **FIXED in 6b** (path now `agent/poultry-agent` next to the test) |
| G16 | `kill -9` mid-forward must not execute twice | ring written before forwarding (tested) | OK; a real-daemon kill test comes with 6c |

### Open questions for the owner (I did NOT wait for the answers; the default I used is written)
- **Q1 (settings, 6d):** `code.gs` today queues ONE key at a time (`name`, `value`); the contract wants a whole `settings` document with `base_version` (cloud `settings_put`, Step 7). Until Step 7 exists I plan: the agent turns one `{name,value}` into `PUT {"base_version":<read from GET /api/settings>, "<name>":<value>}` (the daemon merges). Say if you prefer to wait for Step 7.
- **Q2:** `daemon_token` in `agent.conf` must equal `token_cloud` in `daemon.json` (source `ONLINE_WEB`). OK?
- **Q3:** the agent sends the daemon `seq` as the cloud `id` (G4). `code.gs` is not changed. OK until Step 7?

## 6b: what was done
`agent/agent.c`: G1, G2, G3, G4, header comment updated. `agent_it.py`: mock daemon now speaks contract C (rejects a missing/wrong token with 401, rejects `limit`, answers `seq / oldest_seq / last_seq`), `daemon_token` in the test config, 4 new checks, path fix. **NEW** `agent_real_it.py`: builds `poultryd` and the agent, starts the REAL daemon in `--sim`, runs the agent against it with a small fake of `code.gs`: 12 checks.

## Tests (all run)
- `agent_it.py` (mock daemon + mock cloud, real wget and curl): **33/33 PASS** (29 old + 4 new).
- `agent_real_it.py` (REAL daemon `--sim`): **12/12 PASS**.
- `cd daemon && make test-all`: **PASS** (core 92, HAL 11, modules 46, storage 44, main 357, HTTP 269) (daemon not changed, re-run to prove it).
- Agent built with `-std=c11 -Wall -Wextra -Wpedantic -Werror`: clean.
- Break tests (both caught, code restored): (1) agent sends `Authorization` again -> 6 FAIL in `agent_real_it.py`; (2) agent reads `oldest_id` again -> `agent_it.py` fails.

## NOT tested
Real board (BusyBox wget on the target, D-D4 owner checks still open); real Google; commands, settings, state, board, fast pull (6c-6g, not done); `kill -9` of the agent against the real daemon (6c).

Run: `cd code/3_DEVICE_board/D_cloud_agent && python3 agent_it.py && python3 agent_real_it.py`

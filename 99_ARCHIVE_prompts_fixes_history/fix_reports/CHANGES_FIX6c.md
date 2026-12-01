# CHANGES in this zip (Fix 6c: agent commands to the contract)

On top of Fix 6b. Only `code/3_DEVICE_board/D_cloud_agent/` changed (plus docs). **`daemon/` was NOT changed.**

## What now works (gap table G5, G6, G7, G13, G16 closed)
1. **Flat command.** The cloud command `{id, cmd, args{...}, by, ttl_s}` is sent to the daemon as `{"id","cmd"[,"channel"][,"value"][,"duration_s"]}`. No `args`, `by`, `ttl_s`. The cloud still uses its OLD names, mapped inside the agent (`flatten_command()`): `args.channel->channel`, `args.value->value`, `args.duration_s->duration_s`, `args.alarm->value` (ack_alarm), `args.minutes->value` (mute_alarm), `cmd feed_request->feed_start`. Only scalar values (no objects/arrays, max 64 chars) are copied.
2. **202 + poll.** The agent accepts `202 queued`, saves "forwarded, waiting" (state ring `done=2`), then polls `GET /api/command/<id>` every 0.2 s for up to ~10 s. `applied` -> ok, `applied_at` and `msg` from the poll. `rejected` -> ok=false + msg. `expired` -> ok=false, `state:"expired"`. An immediate 400/409 (not 202) is reported as refused with the daemon's `msg`/`error`.
3. **Still queued after 10 s** is not lost: it stays `done=2`, and at the start of every later cycle the agent asks the daemon once more; the result goes up with the next sync.
4. **Daemon forgot the id (404, e.g. daemon restarted):** reported `state:"unknown"`, never sent again.
5. **kill -9 safe.** The id is saved BEFORE the POST (`done=0`) and again right AFTER the 202 (`done=2`). After a restart `done=2` is resumed by polling (not replayed); `done=0` (died before the answer) is reported `unknown` (as before). The cloud id `C<n>` is also the daemon `id`, so even a replay would be answered `duplicate:true` by the daemon.
6. **Settings still use the OLD shape** (`POST /api/settings`): Fix 6d (owner question Q1 open).

## Files edited
`agent/agent.c` (`add_scalar`, `flatten_command`, `poll_command`, `forward_one`, state step 1b in `cycle`, `build_applied` only for finished entries, `expired` state). `agent_it.py` (mock daemon: 202 + poll, rejects `args/by/ttl_s`; +13 checks; test 10 made relative). `agent_real_it.py` (fake cloud offers commands; +10 checks against the real daemon). `FIX_PROGRESS.md`, `README_START_HERE.md`, this file.

## Decisions I took (owner: confirm or change)
1. Poll window is 10 s (engine tick 1 s, daemon expires after 30 s). A slower result is reported on a later sync (up to `sync_interval`, 60 s) until Fix 6g adds the fast pull.
2. Daemon unreachable at POST time = reported failed `agent: daemon unreachable` (as before). If the daemon had already queued it, the result is not known to the agent; the daemon runs it once and the id stays in its memory.
3. `expired` is sent as `ok:false` + `state:"expired"`; the current `code.gs` stores unknown states as `rejected` (Step 7 can show `expired`).
4. `by` / `ttl_s` / role are NOT passed to the daemon (source is decided by the token only: contract C).

## Tests (all run)
- `agent_it.py` (mock daemon + cloud, real wget/curl): **46/46** (33 + 13: flatten, set_fan_mode, mute minutes, feed alias, applied_at from poll, still-queued, expired, 404 unknown, kill -9 once-only).
- `agent_real_it.py` (REAL `poultryd --sim`): **22/22** (12 + 10: set_fan_mode applied and visible in `/api/state`, ack_alarm, refused fan99 with the daemon message, mute_alarm, duplicate id after agent state loss, kill -9 right after POST), run 3 times, stable.
- `cd daemon && make test-all`: PASS (core 92, HAL 11, modules 46, storage 44, main 357, HTTP 269).
- `-std=c11 -Wall -Wextra -Wpedantic -Werror`: clean.
- Break tests, caught, code restored: (1) `done=2` not saved before polling -> 2 FAIL (kill -9 case); (2) agent sends the raw cloud object -> 4 FAIL.

## NOT tested
Real board / BusyBox wget (D-D4); real Google; settings (6d), state (6e), board (6f), fast pull (6g); the kill -9 window "after POST sent, before 202 read" against the real daemon (timing cannot be forced; the mock proves the saved-id logic); commands `gen_start`, `feed_*` through the agent (same code path, not run).

Run: `cd code/3_DEVICE_board/D_cloud_agent/agent && make && cd .. && python3 agent_it.py && python3 agent_real_it.py`

# Task 8 -- Cloud layer (Apps Script + board-side agent)

Google is the **window**, not the brain. The daemon controls; the agent relays JSON; Google stores,
shows and e-mails. A command or setting from Google is only a *request*: the local daemon accepts or refuses it.

    daemon (C, local control)  <-- loopback -->  agent (C)  --HTTPS (wget|curl) 1 POST/min-->  Apps Script  -->  Sheets + MailApp

    cloud/
      code.gs                 Apps Script web app (paste into the Sheet's script editor)
      agent/agent.c           board agent, plain C11/POSIX, no libraries     (make -> poultry-agent)
      agent/agent.conf.example  config template; the real one lives in /etc/poultry/agent.conf (0600)
      agent/S99poultry-agent  BusyBox init script
      test/gas_harness.js     Apps Script mock regression suite   (node gas_harness.js)
      test/agent_it.py        real agent + real wget/curl vs mock daemon + mock Google  (python3 agent_it.py)
      test/agent_real_it.py   real agent + real poultryd simulator integration suite
      .gitignore              keeps agent.conf / state out of GitHub

## IMPORTANT: what was assumed (the Shared Contract was not available again)

Nothing was invented silently; all of it is in one place each:

| Interface / contract | Current implementation |
|---|---|
| Daemon `GET /api/events?since=<seq>&max=<n>` -> `{"epoch","oldest_seq","last_seq","events":[{"seq","ts","kind",...}]}`; agent maps `seq` to cloud `id` | `agent.c:cycle()` and `daemon/http/API.md` |
| Daemon `GET /api/state` -> contract-D JSON object (maximum 20 KiB); agent enriches `net{}` and `board.agent` / `board.device_id`, uploads as `state` on each sync | `agent.c:build_state()` / `cycle()`; Apps Script `saveDeviceState_()` |
| Sync telemetry `samples[]` uses its own timestamp ID cursor, separate from daemon event IDs | `agent.c:cycle()` and `code.gs:ingest_()` |
| Daemon command API uses flat command bodies, `202 queued`, and `GET /api/command/<id>` polling; settings use `GET` + `PUT` with `base_version` and `409` stale handling | `agent.c:forward_one()` |
| Command names / role limits | `COMMANDS` table in `code.gs`; the daemon remains authoritative |
| Which events send e-mail (critical alarm raised, grid fail/generator start, lockout/fault, feed latched alarm ...) | `classify_()` in `code.gs` |
| Telemetry columns | Dynamic columns are derived from telemetry sample fields; latest full state is retained in singleton `device_state` sheet |

The alarm/power/feed event vocabulary is aligned to the daemon event codes and status contract in the current source tree. Live Google deployment behavior remains unverified.

## What was and was not tested

* `code.gs`: mock regression suite covers roles, deduplication, timestamps, queues, expiry, mail grouping,
  quota budget, offline watchdog, monthly archive, state snapshot persistence, and telemetry samples. **Not run on real Google**: behaviour of
  `MailApp`, trigger timing, `LockService` and live Sheets quotas are not observed here.
* `agent.c`: mock integration suite with the real binary and GNU wget/curl; separate real-agent + real `poultryd --sim`
  integration covers state upload and live sensor sample extraction. **Not run on the board, not against real Google, not with BusyBox wget.**
  Please do the 3 checks below on the real hardware.

### Check on the board once (BusyBox wget)
1. `wget -S -O- --header 'Content-Type: application/json' --post-data='{"key":"x","action":"status"}' "<cloud_url>"`
   You should see `302` with a `Location:` header (and the harmless TLS note). The agent works either way:
   if your wget follows the redirect correctly it uses the reply directly; if it re-POSTs (-> 405) or stops,
   the agent takes the `Location:` URL from the `-S` output and fetches the reply with a plain GET.
   If `-S` prints nothing on your build, set `https_client=curl` or use a wget that supports it.
2. `wget --help 2>&1 | grep -e post-file -e header` must list both (needs `FEATURE_WGET_LONG_OPTIONS`).
3. `ls -l /etc/poultry/agent.conf` must be `-rw------- root`.

## Deploy (about 10 minutes)

1. Create a Google Sheet. Extensions > Apps Script. Paste `code.gs`.
2. Run `setup()` once (authorise). It creates the 8 tabs (including the singleton `device_state` snapshot tab), **4 random keys** (viewer, operator, admin, device), and the two triggers
   (`watchdog` every minute, `dailyMaintenance` at ~03:00). The keys are printed **once** in the execution log:
   copy them to your password manager, then clear the log. Only SHA-256 hashes are stored in Script Properties.
3. Run `setRecipients('you@gmail.com, partner@gmail.com')`. Every mail costs *recipients* of your 100/day, so keep this list short (2-3).
4. Deploy > New deployment > Web app > Execute as **Me**, access **Anyone** (the keys are the protection). Copy the `/exec` URL.
   After editing code later you must create a *new version* of the deployment.
5. On the board: build (`cd agent && make CC=<cross-gcc> LDFLAGS=-static && make strip`), install the binary to
   `/usr/sbin/poultry-agent`, copy `agent.conf.example` to `/etc/poultry/agent.conf` (0600), fill URL and **device** key,
   install `S99poultry-agent`. Smoke test: `poultry-agent -v -1`.
6. Test from anywhere (POST only, JSON body):

        curl -L -d '{"key":"<viewer key>","action":"status"}' <exec URL>
        curl -L -d '{"key":"<operator key>","action":"command","cmd":"ack_alarm","who":"Maria"}' <exec URL>
        curl -L -d '{"key":"<admin key>","action":"setting","name":"temp.setpoint","value":22.5}' <exec URL>

## Design decisions (and why)

**Roles.** `viewer` (status/recent), `operator` (+commands), `admin` (+settings), `device` (the agent only).
Four separate keys, so a leaked device key cannot queue commands and a viewer key cannot do anything. Keys go in the
POST body (Apps Script cannot read headers, and URLs end up in logs). Wrong key: 700 ms delay, no detail.

**Store-and-forward.** The agent uploads events with their original `ts` and daemon event `seq` (renamed to `id`). The event cursor advances only after
Google acknowledges (`acked_id`); the server drops duplicates by `(epoch,id)`, so a lost reply just causes a harmless
re-send. Sensor telemetry samples use their own timestamp ID cursor, separate from event IDs. The agent also sends the
current enriched `/api/state` snapshot on every sync; Apps Script stores the latest snapshot in the singleton `device_state`
sheet and exposes it through viewer `status`. After an outage the event backlog drains in batches of 100 back-to-back.
Telemetry is sampled at the configured period (default 60 seconds) on the board. If the daemon's buffer overruns during a very long outage the agent
counts the missing events (`lost` in `board_health`) instead of hiding the gap.

**Commands can never fire late and never twice.**
* Server TTL: 5 min for commands (24 h for settings, which the daemon range-checks). An undelivered command expires.
* Agent: writes the request id to its state file (fsync) *before* forwarding. After a crash in between it reports
  `unknown` and does **not** replay. A re-offered id is never forwarded again.
* The agent validates names (`[a-z0-9_]`), id format and size again, so even a compromised cloud cannot push arbitrary text to the daemon.
* "Applied at" is the daemon's own timestamp, stored next to the server receive time; refusals are recorded as `rejected` with the daemon's message.

**E-mail (100 recipients/day, consumer).** Rolling 24 h recipient budget: normal mail stops at 60, urgent/offline mail at 90,
`getRemainingDailyQuota()` is a hard guard. Items are grouped into digests: critical items go out within about a minute (min 2 min
between mails), warnings wait up to 15 min to be grouped (min 30 min between mails). Events that arrive late (older than 10 min,
i.e. uploaded after a gap) are listed as "reported late" instead of being mailed as fresh criticals, and are folded into the
"back online" mail. Dropped mails are counted and mentioned in the next one.

**Offline.** `watchdog` runs every minute: no report for 5 min -> one "BOARD OFFLINE" mail (+1 reminder after 6 h), one "back ONLINE" mail.
The text says the board keeps controlling locally if only the internet is down. The agent also reports `daemon_ok`;
if the board is online but the *daemon* is unreachable for 3 min you get a critical mail ("online but not controlling").

**Limits.** All requests are POST (no 2 KB URL problem; the only GET is the reply URL Google itself hands out, well under 2 KB).
Script Properties hold only hashes, counters and a capped mail queue (< 10 KB of 500 KB, 8.5 KB max per value, enforced).
Live tabs hold the current month; `dailyMaintenance` moves older rows to `<tab>_YYYY-MM` (late rows are filed straight into
their month; commands/settings move only when finished). 1 sample/min is ~43 k rows/month; the 10 M-cell workbook limit
is reached after roughly a year of dense columns: you get a mail at 8 M cells, start a new workbook then.
Triggers: ~1500 short runs/day, far below the 90 min/day trigger budget.

**Secrets.** `/etc/poultry/agent.conf` (0600, the agent refuses a readable file). The key reaches `wget` only inside a 0600
temp file (`--post-file`), never in `argv` (visible in `ps`), never in logs. `.gitignore` excludes `*.conf` except the example.
Sheet cells starting with `= + - @` are neutralised to prevent formula injection from event text.

## Known limits / things to decide
* **Anyone-with-the-link web app**: anybody can *reach* the endpoint; only a valid key gets past it. Treat keys like passwords; `rotateKey('device')` replaces one.
* Mail goes through the owner's Google account quota; if Google throttles it, mail is silently late, the Sheet is still correct.
* The cloud never sends "start generator"-type commands; keep it that way. The hardware interlock and the daemon stay the authority.
* Telemetry-rate and `classify_()` choices (e.g. generator start = critical) are my defaults; adjust to the site.
* Command/setting results arrive on the *next* sync (the agent syncs again immediately after forwarding, so typically ~3-6 s).

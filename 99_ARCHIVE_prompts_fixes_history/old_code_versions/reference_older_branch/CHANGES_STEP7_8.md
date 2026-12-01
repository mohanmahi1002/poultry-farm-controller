# Steps 7 + 8: website <-> Apps Script (2026-11-22)

Backup of the files before this change: none in the package (the project folder is not a git repo). Diff against the previous zip if needed.

## code/2_BACKEND_google_apps_script/code.gs (8.0.0 -> 9.0.0)
| # | Change | Why (review ID) |
|---|---|---|
| 1 | `fail_()`: errors are `{ok:false,error,msg}` + `err` alias; bad JSON body = `bad_request` | C-2, B-3 |
| 2 | `role` added to every OK reply in `doPost` | C-2, B-3, F-J2 |
| 3 | `COMMANDS` = canonical names (contract C), arg types `num` (integers) / `enum` / `str`+regex, required args (`need`) | C-3, B-4 |
| 4 | `sync_clock` value = cloud clock at delivery (`pullPending_`) | contract C |
| 5 | `sync` stores optional `state` and `settings_doc` (<= 40 KB) in hidden tab `_store`; trend of 60 points (>= 50 s apart) | C-4, B-2, B-8 |
| 6 | `status` returns `state`, `state_received_ts`, `trend`, `last_report_ts` (s), `daemon_ok` | C-4, B-2 |
| 7 | New `settings_get`, `settings_put` (diff -> one `S<n>` per changed value; version / pending / type / list checks) | C-1, B-5, F-J4 |
| 8 | New `command_status` (C and S ids), `alarms`, `logs` (n <= 200, `skip`, `total`), `board` | C-1, B-1, B-10, F-J13 |
| 9 | `source` column `ONLINE_WEB` in `commands`; `config_changes.source` `cloud` -> `ONLINE_WEB` | B-9 |
| 10 | `setup()` sets the Sheet time zone to `Asia/Kolkata` and creates `_store` | B-12 |
| 11 | `classify_` / `describe_` understand the daemon's `{code, level, text}` events | B-14 (real alarms sent no mail before) |

## code/2_BACKEND_google_apps_script/test
`gas_env.js` (new): the Apps Script mock, moved out of `gas_harness.js` so the website test can load the real `code.gs`.
`gas_harness.js`: old checks adapted (`error`, canonical args) + 77 new checks -> **145**.

## code/1_WEBSITE_github_pages
`web/app.js` rewritten on contract D/E/F (see its README). `index.html`: CSP, `noscript`, nav names "Fan settings" / "Board details".
`config.js`: `MOCK:false`, `CMD_POLL_MS:5000`, `CMD_TIMEOUT_S:240`. `style.css`: banner colours, small layout classes.
`test/web_test.js` rewritten: **70 checks**, including end to end through the real `code.gs`.
Review items fixed: F-H1..H3, F-C3, F-J0, F-J00, F-J1..F-J18, F-J20. Partly: F-J8/F-J9 (lists read-only), F-J12 (no GPIO table: board does not send one).

## Not changed
`daemon/`, `D_cloud_agent/` (the agent already maps `args.channel/value/duration_s` and forwards `{name,value}` settings).

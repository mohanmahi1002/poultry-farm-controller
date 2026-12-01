# 12. FRONTEND review: `code/1_WEBSITE_github_pages/` (index.html 12 lines, style.css 22, config.js 9, app.js 178)

Checked file by file. **Only syntax (`node --check app.js`) was tested; the page was never loaded in a browser and never run against a real backend.** Everything below comes from reading the code and comparing it with `code.gs` and the master prompt (section 10).

## 1. `index.html`
Good: semantic header/nav/main, `color-scheme` meta, hash routing links to 6 pages, loads `config.js` then `app.js`.
| ID | Sev | Finding | Fix |
|---|---|---|---|
| F-H1 | LOW | No `<noscript>` message, no favicon, no `viewport-fit=cover` | add them |
| F-H2 | MED | No Content-Security-Policy; the page talks to one Apps Script URL only | add `<meta http-equiv="Content-Security-Policy" content="default-src 'self'; connect-src https://script.google.com https://script.googleusercontent.com; style-src 'self' 'unsafe-inline'">` (inline styles are used in templates) |
| F-H3 | LOW | Master prompt page list says "Fan settings", "Setpoints", "Board details" | rename nav labels to match (Fans -> Fan settings, Board -> Board details) |

## 2. `style.css`
Good: CSS variables, light + dark (`prefers-color-scheme` and manual toggle), sticky header, responsive grid.
| ID | Sev | Finding | Fix |
|---|---|---|---|
| F-C1 | LOW | 22 very long lines, hard to maintain | reformat, keep variables |
| F-C2 | LOW | Fan grid with 16 tiles and wide tables: confirm horizontal scroll works at 360 px (class `sc` exists) | test on a phone |
| F-C3 | LOW | Safe-area insets for phones with notches | add `padding-top: env(safe-area-inset-top)` |

## 3. `config.js`
`APPS_SCRIPT_URL:""`, `MOCK:true`, `POLL_MS:15000`, `CMD_POLL_MS:3000`, `CMD_TIMEOUT_S:180`. Fine and secret-free.
| ID | Sev | Finding | Fix |
|---|---|---|---|
| F-J0 | MED | `MOCK:true` is the default, so a deployed site silently shows fake data | default `MOCK:false`; keep `?mock=1`; show a red "MOCK DATA" banner whenever mock is on |
| F-J00 | LOW | `CMD_TIMEOUT_S:180` but backend command TTL is 300 s | keep UI timeout shorter, but then show "still pending on the board" rather than "Failed" |

## 4. `app.js`: how it talks to the backend and what breaks
Request: `POST <APPS_SCRIPT_URL>`, body JSON `{key, action, ...}` as `text/plain`, key from `localStorage` (never in URL). Good.

| ID | Sev | Finding (evidence) | Fix |
|---|---|---|---|
| F-J1 | **BLOCKER** | Calls `settings_get`, `command_status`, `alarms`, `logs`: **not in `code.gs`** (see B-1). `refresh()` stops with `if(!SNAP)return`, so a failed `status` shows an empty page. | Backend must add them (B-1); frontend must show an explicit error message instead of a blank page when `status` fails or lacks fields. |
| F-J2 | **BLOCKER** | `ROLE` starts as `'viewer'` and is set only from `r.role`; the real backend does not return `role`, so **every control stays locked for every user** (`lock()` disables when `ROLE==='viewer'`). | Backend returns `role` (B-3). Frontend: unknown role must lock, but show "role unknown, check key". |
| F-J3 | **BLOCKER** | `run()` sends `api('command',{type,params})`; backend wants `{cmd,args}` and a different command list (B-4). | Change to `{cmd, args}` and canonical names (contract C). Map: Feed now -> `feed_start`; Generator start/stop -> `gen_start`/`gen_stop`; Light -> `set_light_mode`; Acknowledge alarms -> `ack_alarm` `{value:"all"}`; Sync clock -> `sync_clock`. |
| F-J4 | **BLOCKER** | Settings are saved as *commands* `settings_fans` and `settings_setpoints` with the whole object; the backend has no such commands and no settings store (B-5). | Use `settings_put {settings, base_version}` and show "Pending on board / Applied at ..." from `settings_get` (`applied_version`). Handle 409 `version_conflict` by reloading. |
| F-J5 | **BLOCKER** | Error key is `r.error` (backend sends `err`, B-3). `r.error==='auth'` re-prompt never fires. | Standardise on `error` (contract A). |
| F-J6 | HIGH | **Timestamps are epoch milliseconds** (`fmt(ts)` does `new Date(ts)`); backend and daemon use epoch **seconds**. Every time would show as January 1970. | Contract uses seconds: change `fmt` to `ts*1000`, `ist(new Date(ts*1000))`. |
| F-J7 | HIGH | Fan `role` options `TEMP/CYCLE/ALWAYS/OFF` and `mode` `AUTO/ON/OFF` do not match the spec (`role` CYCLE or TEMP; `mode` AUTO / MANUAL_ON / MANUAL_OFF). `installed=false` already means "ignored". | Use exactly the spec values; remove `ALWAYS`/`OFF` roles. |
| F-J8 | HIGH | Fan settings page misses: MANUAL expiry and "hold", stagger/start delay, min ON/OFF, stage grouping (Stage 1/2/3), rotation of lead fan, RH influence, per-fan `start_offset`. TEMP staging only has `step` and `hysteresis`. | Add fields per contract E. Show "MANUAL until HH:MM" per fan and a "Hold" checkbox. |
| F-J9 | HIGH | Setpoints page: pad thresholds are absolute degrees (`on_above_c`, `off_below_c`); spec uses `pad_temp_limit`, `pad_delay` (minutes), `pad_rh_block`, `rh_low_limit` (DRY mode), `pad_min_temp` (cold guard), pulse on/off, sump float. Heater uses absolute degrees; spec uses offsets from target. Light program is one on/off pair; spec needs hours ON/OFF **per flock day**. Feed schedule is only (time, seconds); spec needs age-based meals, windows, max run, retry, generator/heat block. No power/ATS settings. No critical-heat limit, no safe min/max. | Rebuild this page from the settings schema (contract E). Group into cards: Temperature, Humidity/Pad, Heater, Lights (age table), Feed, Power, Limits. |
| F-J10 | HIGH | Dashboard misses `eth0` UP/DOWN, IPv4, gateway, DHCP, internet vs Apps Script reachability (it shows only `network.type`, `rssi`, `cloud_ok`), per-fan commanded vs actual, power details (last transfer), feed state, buzzer/alarm-relay state, sensor age, number of sensors. | Add tiles from `state.net`, `state.power`, `state.feed`, `state.sensor` (contract D). |
| F-J11 | HIGH | Alarms page only has "Acknowledge all"; no per-alarm acknowledge, no **mute**, no latch indication. | Buttons per alarm (`ack_alarm {value:id}`) + mute 15/60/240 min (`mute_alarm`). |
| F-J12 | MED | "Board" page shows `SNAP.board` only (mock). The old `details.html` (clocks, memory, 118 GPIO lines) is missing. | Use the `board` action (B-10) and render clocks, memory, network, GPIO table. |
| F-J13 | MED | Logs page lists 6 tabs (no `board_health`), no paging, no filter, no export; column detection uses `rows[0]` keys (backend returns `header` + array rows). | Use `{header, rows}`; add `board_health`, "Load more", CSV download of the visible rows. |
| F-J14 | MED | Dashboard polls `status` every 15 s but only when `cur==='dashboard'`; other pages never refresh and a long-open page shows stale data without notice. | Show "data age" and refresh on focus. |
| F-J15 | MED | Command progress polls `command_status` every 3 s for up to 180 s: each call is a ~3 s Apps Script execution. | Poll every 5 s and cache on the server (B-17). |
| F-J16 | MED | Activity log is kept only in memory (`ACT`), lost on reload. | Keep the last 50 in `sessionStorage` or read from the `commands` tab. |
| F-J17 | MED | Source of the active command is displayed as free text. | Show one of `ONLINE_WEB / ETH_CTRL / UART_HMI / LOCAL_AUTO`. |
| F-J18 | LOW | `esc()` does not escape `'` (all attributes use `"`, so it is safe today). | add `'` -> `&#39;` |
| F-J19 | LOW | Mock backend (about 60 lines) is useful but must not drift: add a banner and keep the mock shapes identical to the contract. | after fixes, regenerate the mock from contract D/E |
| F-J20 | LOW | The 16-fan dashboard grid works in mock; with real data `s.fans` may have `installed:false` fans which should be hidden or greyed (`na` class exists). | ok |

## 5. Features required by master prompt section 10 that the frontend lacks
age-based light program, feed schedule with age/windows, stage grouping UI, MANUAL expiry/hold UI, mute alarm, per-alarm ack, `eth0`/IP/gateway/DHCP tiles, internet/Apps Script reachability separate from cloud_ok, per-command source in activity log, board details with GPIO lines, flock age display from the start date, settings versioning ("pending / applied at"), role-based controls (viewer/operator/admin with hidden admin-only settings), Gemini suggestion approval page (later).

## 6. Step-by-step fix order for the frontend
1. Freeze contract. 2. Switch to `error`, seconds, `{cmd,args}`. 3. Make `status` render from the contract `state` (write `render` against a fixture JSON). 4. Replace settings-as-command with `settings_get/put`. 5. Fix fan roles/modes. 6. Rebuild Setpoints. 7. Add dashboard tiles. 8. Alarms (ack/mute). 9. Logs paging + board page. 10. Set `MOCK:false`, add CSP. 11. Test with a recorded real `status` JSON, then against the real backend.

## 7. Acceptance tests for the frontend
- Open with `?mock=1`: every page renders, 16 fans visible, no console errors (use browser dev tools or a headless runner).
- Against a stub server returning contract fixtures: viewer cannot press controls, operator can, admin sees Setpoints "Save".
- Wrong key -> re-prompt; offline -> banner; board offline -> banner "queued".
- A command shows the stages Sending -> Sent -> Waiting -> Done in N s, controls locked meanwhile, then unlocked.
- Times display as `DD-MM-YYYY HH:MM:SS IST` and ISO `+05:30`, correct for a known epoch (e.g. `1795000000` -> check by hand).

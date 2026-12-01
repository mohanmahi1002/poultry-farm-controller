# Task 9 – Dashboard website (GitHub Pages)

Plain HTML/CSS/JS, no build step. Pages (hash routes): Dashboard, Fans, Setpoints, Alarms, Logs, Board.

## Run
- **Mock mode (no backend):** open `web/index.html` (or serve the folder). `CONFIG.MOCK=true` or `?mock=1`.
- **Live:** set `APPS_SCRIPT_URL` in `web/config.js`, `MOCK:false`. Click 🔑 and enter your viewer/operator/admin key.
  The key is stored only in the browser's localStorage, never in the repo. Viewer role = controls locked.
- **GitHub Pages:** publish the `web/` folder (Settings → Pages → branch, `/web` or copy to `/docs`).

## Contract assumptions (the Shared Contract was not available — adjust `call()` / mock if yours differs)
Every request: `POST <APPS_SCRIPT_URL>`, body is JSON sent as `text/plain` (avoids CORS preflight; key never in URL):
`{key, action, ...fields}` → JSON `{ok, role, ...}` or `{ok:false, error}` (`error:"auth"` re-prompts for the key).

| action | request fields | response |
|---|---|---|
| `status` | – | `ts,last_report_ts,online,temp,rh,target,stage,power(GRID/GEN),command_source,clock{synced,source,offset_s},fans[16]{id,installed,role,mode,on},pad,heater,light,feed{last_ts,next},network{type,rssi,cloud_ok},trend[{temp,rh}],alarms[{active,name,level,ts}],board{…}` |
| `settings_get` | – | `settings{fans{list[{id,installed,role TEMP/CYCLE/ALWAYS/OFF,mode AUTO/ON/OFF,offset}],cycle{on_min,off_min,anchor_ts},temp{step_c,hyst_c}}, sp{mode target/curve,target_c,flock_start,curve[{age,temp}],rh_min,rh_max,pad{on_above_c,off_below_c,block_rh},heater{on_below_c,off_above_c},light{on,off},feed[{time,secs}]}}` |
| `command` | `type, params` (`feed_now, generator{state}, light{mode}, ack_alarms, sync_clock{epoch_ms}, settings_fans{fans}, settings_setpoints{sp}`) | `id` |
| `command_status` | `id` | `state: queued / forwarded / applied / failed`, `applied_at`, `error` |
| `alarms` | – | `alarms[{ts,name,level,active,cleared_ts}]` |
| `logs` | `tab` (telemetry, commands, alarms, power_events, feed_events, config_changes) | `rows[]` (keys ending `_ts` / `ts` shown as IST) |

Timestamps are epoch milliseconds; shown as `DD-MM-YYYY HH:MM:SS IST` and ISO-8601 `+05:30` in the header.
Command stages: Sending → Sent → Waiting for board → Done in N s / Failed; all `data-ctl` controls are disabled while a command runs.
Generator and feed actions ask for confirmation. Each Google call takes ~3 s, so polling defaults are 15 s (status) and 3 s (command).

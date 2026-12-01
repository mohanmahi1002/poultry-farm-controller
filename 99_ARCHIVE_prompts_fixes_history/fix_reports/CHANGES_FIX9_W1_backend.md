# Fix 9 W1 — Apps Script backend

Files: `code/2_BACKEND_google_apps_script/code.gs`, `test/gas_harness.js`.

Added/expanded contract actions for status, settings_get/settings_put, command_status, alarms, logs and board; role propagation; structured `error`; canonical command validation; settings version queue; latest state/board snapshots; telemetry/per-fan fields; IST columns and status cache. Added malformed-JSON handling so invalid bodies return `bad_request`; `mute_alarm` 0 clears mute and >1440 is rejected.

Verification: `node code/2_BACKEND_google_apps_script/test/gas_harness.js` — 144/144. No live Apps Script deployment was performed. Settings are queued to the board, but full document mapping into daemon schema is not complete.

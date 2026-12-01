# 05_GOOGLE_APPS_SCRIPT: cloud backend (Google Sheet + Apps Script)

**Needs:** a Google account (Gmail is fine). **File:** `code.gs`. The original notes are in `README_ORIGINAL.md`.

## Steps (about 10 minutes)
1. Create a new **Google Sheet**. Menu **Extensions > Apps Script**.
2. Delete the sample code and paste all of `code.gs`. Save.
3. Select function `setup` and click **Run**; approve the permissions. It creates the tabs, **4 random keys** (viewer, operator, admin, device) and two timers. The keys are shown **once** in the execution log. Copy them into a password manager, then clear the log.
4. Run `setRecipients('you@gmail.com, other@gmail.com')` for alert emails (keep the list short; Gmail allows about 100 mails/day).
5. **Deploy > New deployment > Web app**: Execute as **Me**, access **Anyone** (the keys protect it). Copy the **/exec URL**.
6. Test from any PC (PowerShell users: use `curl.exe`):
   ```
   curl -L -d '{"key":"<viewer key>","action":"status"}' <exec URL>
   ```
7. Give the **/exec URL** to the website (`../04_GITHUB_UPLOAD/config.js`) and the **device key** + URL to the board agent (`/etc/poultry/agent.conf`).

## Important
- After editing `code.gs` later, create a **new version** of the deployment, or the old code keeps running.
- Never commit keys or `agent.conf` to GitHub (`.gitignore` is included for that).
- Not tested against live Google yet (mail, triggers, quotas). Check these first.
- Timezone used in the Sheet: Asia/Kolkata (IST).

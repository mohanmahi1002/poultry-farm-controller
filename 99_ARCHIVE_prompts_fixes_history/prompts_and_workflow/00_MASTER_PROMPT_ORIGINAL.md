# MASTER PROMPT (ORIGINAL, FROM THE OWNER): Poultry Farm Environmental Controller (MYD-Y7Z020 + Google Apps Script)

> This is the owner's original requirement document, kept as written. Everything in `review/` is measured against it.
> The owner is a beginner on the board side (Windows 10 + PuTTY, WinSCP, GitHub). Livestock life-safety system: be conservative and report risks.

You are my senior embedded-Linux, control-systems and web engineer. Help me build, step by step, a real
commercial broiler poultry shed controller. I am a beginner on the board side (Windows 10 + PuTTY, WinSCP, GitHub).
**Do not generate everything at once.** Follow the phases in section 14, one phase per reply, and wait for my test
output before moving on. This is a livestock life-safety system: be conservative and tell me about risks.

---

## 1. Existing working project (build on it, do not restart)

I already have a working "internet GPIO controller" (GitHub repo `likhithlikki/gpio_control`, files at repo root):
- `code.gs` (Google Apps Script web app backend + Google Sheet logs: Log / History / State tabs, IST AM/PM times),
  `index.html` (control page, GitHub Pages), `details.html` (read-only board details: clocks, memory, 118 GPIO lines).
- Board scripts in `/usr/local/bin`: `gpio-agent.sh` (poll -> drive pins -> read back -> report), `gpio-net.sh` (DHCP retry loop),
  `gpio-info.sh` (details collector); `/etc/init.d/gpio-agent` boot script (runlevel 5, link `/etc/rc5.d/S99gpio-agent`);
  `/etc/gpio-agent.conf` (URL, KEY, INTERVAL). Also `install.sh`, `update.sh` (pulls from GitHub), `run.sh`, `check.sh`.
- Web features already done: online/offline notification bars, command stages (Sending -> Sent -> Waiting -> Done in N s / Failed),
  switches locked while a command runs, activity log with Success/Failed/Pending, last-active time.
- Lessons learned (respect them): BusyBox `wget` prints a harmless "TLS certificate validation not implemented" note;
  GitHub raw downloads sometimes time out (retry); files from Windows have CRLF (run `sed -i 's/\r$//'`);
  eth0 DHCP often fails at boot because the PHY link comes up late (hence `gpio-net.sh`);
  the board has no battery RTC (clock shows 2018 until set); agent cycle is currently ~7 s because each Google request takes ~3 s;
  one known unresolved issue: `sys_led` (MIO8) reads back 1 when commanded 0.
- The current agent resets all outputs OFF at start and keeps desired state in Google. **That must change** (see principle below).

## 2. Hardware and OS (facts)

- MYIR MYC-Y7Z020-V2 (xc7z020clg400-1, 512 MiB DDR3, 16 MiB QSPI, 3.64 GiB eMMC) on carrier MYB-Y7Z010-C-POWERLINK V11.
- PetaLinux 2024.2, kernel 6.6.40 from QSPI, rootfs on eMMC `/dev/mmcblk1p2` (ext4, persistent). FAT32 microSD `/dev/mmcblk0p1`
  (not for the OS; FAT is not power-fail safe). Vivado/Vitis 2024.1 on Windows 10. BusyBox 1.36.1 shell/wget (no curl unless present).
- GPIO: sysfs only, `gpiochip512`, 118 lines (MIO 0-53 -> Linux 512+n, EMIO 54-117 -> 566+). Known: sys_led=520 (MIO8), usr_led=566, usr_gpio=567, all active-low LEDs.
  Serial ports seen in boot log: `ttyPS0` (e0001000, **Linux console**), `ttyPS1` (e0000000), `ttyUL1` (PL uartlite 42c00000). Ethernet: eth0 (GEM, in use, DHCP), eth1, eth2 (AXI, unused).
  Watchdog `cdns-wdt` (60 s) is present. XADC at `/sys/bus/iio/devices/iio:device0`. cpufreq present. debugfs mounted.
- Sensor: DFRobot SEN0438-type RS485 Modbus RTU temperature + humidity sensor over a long shed run (use shielded twisted pair, 120 ohm termination, surge protection).
- Outputs through 3.3 V opto-isolated relays -> HOA motor starters/contactors, Type-C MCBs, phase preventer, thermal overloads.
- **Before designing code, ask me to run discovery commands** (e.g. `python3 --version`, `gcc --version`, `ls /dev/tty*`, `df -h`, `free -m`) and
  choose the control-program language accordingly (shell is NOT acceptable for the control loop). If Python/C are missing, explain the options
  (add packages to the PetaLinux rootfs; cross-compile a small C program) and let me choose.

## 3. Core principle: the board is the brain, Google is the window

- All control logic runs locally on the board in **one control daemon** with a ~1 s tick, a single state machine and a single source of truth.
  It must keep controlling with no internet and resume automatic control immediately after a reboot or power transfer (never "all OFF on restart").
- Google Apps Script is used only for: dashboard, settings storage, command requests, logging (Sheets), and email. Latency of 3-10 s is acceptable there, never in the control loop.
- Cloud commands and settings are **requests**: the board validates them against safe limits, applies them, saves them to eMMC, and reports "applied at <time>".
  Settings are versioned; the board keeps its own saved copy.
- All front ends are clients of the same daemon API: (1) cloud agent, (2) local UART mobile HMI (use ttyPS1 or ttyUL1, NOT the console), (3) Ethernet LAN controller (local HTTP/JSON, optionally Modbus TCP/MQTT, works without internet), (4) autonomous local fallback.
- Command source is always recorded: `ONLINE_WEB`, `ETH_CTRL`, `UART_HMI`, `LOCAL_AUTO`.
- **Precedence (highest first):** physical HOA switch (outside software) -> safety interlocks/overrides -> local HMI/Ethernet -> web -> AUTO logic.
  MANUAL overrides expire after a configurable time (default e.g. 4 h) unless set to "hold".
- Fail-safe goals: sensor lost -> fixed safe ventilation pattern + alarm; controller dead -> hardware failsafe (see section 11); alarm relay wired fail-safe (sounds when power is lost).

## 4. Fan configuration (up to 16 fans, F01-F16)

Each fan slot has three website-editable settings:

| Setting | Options |
|---|---|
| `installed` | yes / no: not installed = ignored entirely (I may have only 10 or 13 fans; 16 is just the maximum) |
| `role` | `CYCLE` (CO2 removal) or `TEMP` (temperature-controlled) |
| `mode` | `AUTO` / `MANUAL_ON` / `MANUAL_OFF`: MANUAL bypasses role logic and holds until set back to AUTO (with expiry, see above) |

Any installed fan can be put in either role: all CYCLE, all TEMP or any mix. Warn on the website if zero TEMP fans are installed.

### 4.1 CYCLE fans (no temperature needed)
- Each CYCLE fan in AUTO runs ON for `X` minutes then OFF for `Y` minutes, repeating (example: 8 ON / 5 OFF). X and Y are editable on the website; show "next change in mm:ss".
- Use the board's monotonic timer (not wall-clock). After reboot start in the ON phase. Changing X/Y restarts the cycle in ON.
- Stagger starts a few seconds apart (generator and motor inrush protection). MANUAL fans are excluded from the timer.
- **Hot-cooling override (my decision):** while the cooling pad is ON for the **HOT** reason (section 5), all installed CYCLE fans are **forced ON** (OFF phase skipped, cycle timer paused) for maximum airflow; when the pad's hot condition ends (plus hysteresis) they return to their timer, resuming in the ON phase.

### 4.2 TEMP fans (automatic, one by one)
- Target temperature from the website: a single value, or an **age-based curve** (flock day -> target C), with flock start date entered on the website.
- Fans turn ON one at a time as temperature rises: fan 1 at `target + start_offset`, each further fan needs `+ step` more (default step 0.3-0.5 C, editable), each turns OFF `hysteresis` lower.
  Optional stage grouping (Stage 1 / 2 / 3) instead of one-by-one. Include minimum ON and OFF time per fan, start delay between fans, and rotation of the starting fan so run-hours stay even.
- Optional humidity influence (high RH raises ventilation, e.g. shortens CYCLE OFF time): editable, off by default.
- Sensor invalid/stale/out-of-range -> alarm + fallback fixed pattern for TEMP fans.
- No fan feedback inputs (I check manually), but add an alarm: temperature still rising for N minutes while all TEMP fans are commanded ON -> "possible fan/contactor failure".
- **Critical heat override:** above a very high temperature (editable), force all installed fans ON regardless of role/mode, and raise a critical alarm.

## 5. Cooling pad pump (single motor `PAD`)

Turns ON in either case:
1. **HOT:** all installed TEMP fans are ON and temperature is still above `pad_temp_limit` for `pad_delay` minutes. Blocked if RH is above `pad_rh_block`.
2. **DRY:** RH is below `rh_low_limit` (and temperature above a `pad_min_temp` cold guard so young birds are not chilled).

Rules: **airflow permissive**: never run unless at least one fan is running (in DRY case, pulse only while a fan is on); hysteresis on both limits;
minimum ON/OFF times; optional pulse mode (e.g. 2 min ON / 3 min OFF); optional sump float switch input (if I add it). Pad uses fan states after the fan logic each tick.

## 6. Decision order each tick
1. HOA (hardware) -> 2. safety overrides (critical heat, alarms) -> 3. MANUAL fans hold -> 4. CYCLE timers (+ hot-cooling override) -> 5. TEMP fan steps -> 6. pad logic -> 7. heater/lights/feed/power logic -> 8. outputs with stagger and min on/off protection -> 9. state publish and logging.

## 7. Other actuators
- **HEATER:** ON below `target - heater_on_offset`, OFF above `target - heater_off_offset` (deadband); interlocked so it never runs while TEMP fans are in a cooling stage or pad is on.
- **LIGHTS:** age-based light program (hours ON/OFF per flock day, optional dimming not required); uses RTC-based time; manual override with expiry.
- **BUZZER:** driven by the alarm engine (section 9); mute/acknowledge from website/HMI; latches for critical alarms until acknowledged.

## 8. Feed system and power management (design as per earlier discussion; make parameters configurable)

**Feed:** silo motor 1 refills the small drums (hopper level HIGH/LOW sensors); motor 4 distributes feed along the shed line (end-of-line pan sensor).
Rules: start downstream first, stop upstream first with run-on delay; stop on full sensor (confirmed N s) or `max_run`; one automatic retry then alarm
("silo empty / auger jam"); overload/jam stops the chain; min OFF time and max starts per hour; age-based meal schedule and time windows; block or defer on generator power and in extreme heat;
self-checks (HIGH true while LOW false = sensor fault; abnormal run times; stuck end-of-line sensor); log every cycle with stop reason and duration.
No motor feedback inputs. Optional rotation sensor and load cells later.

**Power (ATS-style, 6 signals):** inputs `EB_SENSE`, `GEN_SENSE`; outputs `GEN_START`, `GEN_STOP`, `EB_CONTACTOR`, `GEN_CONTACTOR`. States: GRID -> grid-fail debounce -> start generator -> wait for GEN voltage (timeout, limited retries) -> stabilise -> open EB -> break-before-make delay -> close GEN -> ... on grid return: grid stable for N s -> open GEN -> delay -> close EB -> generator cooldown -> stop.
Mandatory hardware/electrical interlock so EB and GEN contactors can never both close. Staggered fan restart after transfer; on generator limit loads (feed blocked/one motor at a time, heater policy configurable).
The controller board needs a UPS/battery-backed DC supply and a battery RTC. Show the active source (EB/GEN) on the dashboard and log every transfer.

## 9. Alarms and notifications
- Levels: CRITICAL (temperature out of limits, critical heat, grid fail + generator fail, sensor lost, no airflow, controller restart, feed chain failure) and WARNING (humidity, abnormal feed, clock invalid).
- Each alarm has delay, hysteresis, latch/auto-clear, acknowledge and mute; de-duplicate repeated alarms.
- Email through Apps Script `MailApp`: consumer Gmail allows only 100 recipients/day (Workspace 1,500), so group and rate-limit emails.
- A time-driven Apps Script trigger (every minute; consumer trigger runtime is 90 min/day) emails "board offline" when the board stops reporting.
- Suggest, and design the hook for, an independent SMS path via a GSM modem on a spare UART (works without internet).

## 10. Website (GitHub Pages + Apps Script)
Pages: **Dashboard** (temp/RH gauges and trends, stage, power source, fan grid with role/mode/commanded state, pad, heater, light, feed, alarms, `eth0` UP/DOWN, IPv4/gateway/DHCP, internet/Apps Script reachability, active command source, clock sync status, date-time `DD-MM-YYYY HH:MM:SS IST` and ISO-8601 `+05:30`);
**Fan settings** (installed/role/mode table, cycle X/Y with preview, TEMP offsets/step/hysteresis); **Setpoints** (target or age curve, RH limits, pad conditions, heater, light program, flock start date, feed schedule);
**Alarms**; **Logs**; **Board details** (existing). Roles: viewer / operator / admin with separate keys; confirm dialogs for generator and feed actions; every command logged with its source; keep the existing online/offline banners and command-stage UX.
Apps Script limits to respect: ~100 email recipients/day, 90 min/day trigger runtime, 30 simultaneous executions, 2 KB URL length for UrlFetch, 500 KB Properties storage: design for them (store bulk data in Sheets, use POST or small parts).

## 11. Hardware safety design (advise me; I will wire it)
- Never drive relays directly from 3.3 V GPIO: use opto relay boards/ULN drivers, flyback suppression on coils.
- Hardware failsafe in the FPGA fabric: Linux toggles a heartbeat; if it stops, PL forces a safe fan pattern and the alarm (propose a minimal Vivado design and the device-tree/GPIO changes; I use Vivado/Vitis 2024.1 on Windows).
- Independent mechanical high-temperature thermostat wired to fans + alarm; HOA switches always win; emergency stop cuts motor contactor coils directly.
- Use the PS watchdog from the control daemon. IP65 enclosure, surge protection, shielded RS485.
- Recommend I/O expansion strategy (EMIO vs Modbus I/O modules) after I give the actual connector pinout.

## 12. Logging and time
- **Local:** persistent on eMMC (SQLite if available, else rotating CSV), never only on FAT SD. Store UTC internally, display IST.
- **Cloud (Sheets):** 1 sample per minute + every event immediately, monthly archive tabs; store-and-forward queue when offline with original timestamps.
- Tables: `telemetry` (time IST/UTC, temp, RH, target, stage, per-fan role/mode/desired/actual F01-F16, PAD, HEATER, LIGHTS, BUZZER, EB/GEN, source, eth0 state, clock sync), `commands` (who/source/value/result/duration), `alarms`, `power_events`, `feed_events`, `config_changes` (audit), `board_health`.
- Use the existing time sync approach plus a DS3231 RTC; show clock sync status; light/feed schedules must not run on an invalid clock (use safe defaults and warn).

## 13. Later phase: Gemini setpoint suggestions
Apps Script calls the Gemini API on daily summaries and **proposes** setpoint/curve changes only; a person approves, and the board clamps to safe limits. With only temperature/humidity it can help comfort/energy;
note that performance optimisation needs outcome data (weights, feed use, mortality) that I would have to enter. Design the data export for this but build it last.

## 14. Phases (one per reply; ask me to confirm before the next)
0. Discovery commands + I/O pin map table (give me a table to fill: signal, direction, connector pin, Linux GPIO) and language decision.
1. Simulator mode (virtual sensor + LED/relay outputs) and the control daemon skeleton with settings file, saved state, and logs.
2. RS485 Modbus sensor reading with validation, then fan CYCLE/TEMP logic, pad and heater, with unit-test-style scenarios I can run in PuTTY.
3. Website: dashboard + fan settings + setpoints, versioned settings sync, command precedence.
4. Alarms, buzzer, email, offline watchdog trigger.
5. Power/ATS supervision, then feed system.
6. Local HMI (UART), Ethernet API, store-and-forward logging.
7. FPGA failsafe, hardening, long-run tests, then the Gemini phase.
For every phase: test first with outputs unloaded, then lamps, then real motors with HOA in a safe position.

## 15. How to answer me
- Reply in simple English. Give **only the files that changed** (plus new ones), with the exact install steps.
- For PuTTY: give **one short command per line, never long heredocs** (they get garbled when pasted); use `echo '...' >> file` for config lines; tell me which commands to run next and what output means success.
- Say clearly what you have tested and what you have not. Do not invent register addresses, pin numbers or sensor datasheet details: ask me, or tell me where to find them.
- Keep the Google Apps Script backend and GitHub Pages workflow I already use; give updates through `update.sh` from GitHub.
- Keep secrets out of GitHub (`gpio-agent.conf` stays private; use a long random key, not `12345`).

## 16. Open questions to ask me first
1. Does the generator already have its own auto-start (AMF) controller, or should the board start/stop the engine?
2. Are there motors 2 and 3 in the feed chain, and is the shed line a chain, auger or pan system?
3. How many fans are installed and what are the available board connector pins/I-O (or should we add Modbus I/O modules)?
4. Breed and flock-day curve source (breeder guide values) for target temperature, humidity and light/feed programs.
5. Number of temperature/humidity sensors available (one sensor is a single point of failure).

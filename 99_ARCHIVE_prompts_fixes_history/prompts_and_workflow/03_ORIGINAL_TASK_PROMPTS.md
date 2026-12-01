# 03. The original 10 task prompts (as designed for the first round of agents)

> Historical record. Round 1 failed to connect because the "Shared Contract" below was never actually pasted to the agents.
> For round 2 use `02_CANONICAL_SHARED_CONTRACT.md` instead of the contract in this file.

## Decisions B (from round 1)
- D1 Linux stays; control = C daemon built in Vitis as a Linux app. D2 Vivado 2024.1 vs PetaLinux 2024.2 mismatch. D3 pins are `TODO_USER`. D4 MYIR preset needed. D5 livestock safety. D6 order: 1,2 independent; 3 needs XSA; 4,5,9 independent; 6 needs 4,5; 7,8,10 parallel.

## Round-1 Shared Contract (summary)
Project: MYIR MYC-Y7Z020-V2, PetaLinux 6.x, rootfs `/dev/mmcblk1p2`. One control daemon `poultryd` (C11, 1 s tick), works without internet, resumes AUTO after reboot.
Repo layout: `vivado/ petalinux/ daemon/ cloud/ web/ hmi/ docs/`.
Signals: outputs `F01..F16, PAD, HEATER, LIGHTS, BUZZER, ALARM_RELAY, FEED_M1, FEED_M4, GEN_START, GEN_STOP, EB_CONTACTOR, GEN_CONTACTOR`; inputs `EB_SENSE, GEN_SENSE, HOPPER_HIGH, HOPPER_LOW, EOL_PAN, SUMP_FLOAT, FEED_OVERLOAD, ESTOP_OK`; `HEARTBEAT`, `FAILSAFE_ACTIVE`. `io_map.json` `{name,dir,backend,index,active_low}`.
Daemon API: `GET /api/state`, `GET/PUT /api/settings`, `POST /api/command {id,source,type,target,value,ts}`, `POST /api/ack`, `GET /api/events?since=`.
Sources: `ONLINE_WEB, ETH_CTRL, UART_HMI, LOCAL_AUTO`. Fans: `installed`, `role CYCLE|TEMP`, `mode AUTO|MANUAL_ON|MANUAL_OFF`. state.json and settings.json key lists as in the master prompt.

## Task 1: Vivado TCL, base architecture
`vivado/build.tcl`: project, block design (Zynq PS with MYIR preset or TODO hook; UART0/1, GEM0 Ethernet, eMMC/SD, QSPI, I2C for DS3231, PS watchdog), AXI GPIO for 24 outputs + 16 inputs, AXI UART16550/UartLite for RS485 with DE/RE, failsafe module reference, address editor, wrapper, synth, impl, bitstream, XSA. `vivado/pins.xdc` with only `TODO_USER`. Output AXI address table + README + untested list.

## Task 2: Vivado RTL, hardware failsafe
`vivado/rtl/failsafe.v` + `failsafe_tb.v`. Inputs `clk, rst_n, heartbeat, relay_in, estop_ok`; outputs `relay_out, failsafe_active, alarm_force`. Heartbeat missing for configurable timeout (default 10 s) -> failsafe: fans follow a safe pattern, alarm ON, heater/feed/generator/contactors OFF. Return only after stable heartbeat. Synchronizers, no latches. Document parameters, timing text, xsim commands. Owner must confirm defaults.

## Task 3: PetaLinux device tree and boot image
`system-user.dtsi` (AXI GPIO, UART, DS3231 I2C, UIO, keep `ttyPS0` console), kernel + rootfs fragments (UIO, sysfs GPIO, cdns watchdog, SQLite, libmodbus optional, ntp/time, dropbear/openssh), `build.md` (create, config with XSA, build, package `BOOT.BIN`), flashing for QSPI and eMMC. Preserve eth0 DHCP, `gpio-agent` boot script, rootfs `/dev/mmcblk1p2`. Rollback plan. Addresses `TODO_FROM_XSA`.

## Task 4: Control core library (pure C)
`core_tick(settings*,inputs*,state*,outputs*,now_ms)`: CYCLE fans (X/Y, stagger, start ON, restart on change, hot-cooling override), TEMP fans one by one (target/age curve, step, hysteresis, min on/off, start delay, rotation, optional RH influence), critical heat, sensor-lost fallback, fan-failure suspicion, pad (HOT/DRY, airflow permissive, pulse, sump float), heater with interlocks, lights program, decision order. 25+ PASS/FAIL scenarios runnable in PuTTY.

## Task 5: Hardware abstraction and drivers
`daemon/hal/`: `io.c` (sysfs_gpio, axi_gpio via /dev/mem or UIO, sim; `io_map.json`), `modbus_rtu.c` (CRC16, timeouts, retries, DE/RE, validation; registers `TODO_USER`), virtual sensor, `watchdog.c` (/dev/watchdog + PL heartbeat), `clock.c` (monotonic, UTC->IST, `clock_ok`, DS3231). `hal_test` CLI. Never use the console UART.

## Task 6: Daemon `poultryd`
`daemon/main/`: 1 s tick, settings load/validate/clamp/save atomically (versioned), state persistence (reboot resumes AUTO), command queue with source precedence and MANUAL expiry, HTTP/JSON server, local logging (SQLite if present else rotating CSV with `seq`), signal handling; Vitis Linux-app instructions, cross `Makefile`, `/etc/init.d/poultryd`, `install.sh`/`update.sh` compatible with the GitHub flow.
(Delivered as three parts: 6.1.1 storage, 6.1.2 main loop, 6.2 HTTP + deploy.)

## Task 7: Alarms, power (ATS), feed state machines
`daemon/modules/`: `alarms.c` (levels, delay, hysteresis, latch, ack, mute, dedupe, buzzer, alarm relay), `power.c` (ATS sequence, software interlock EB/GEN never both ON, staggered restart), `feed.c` (M4 first, M1 stops first, hopper sensors, max run, one retry then alarm, min OFF, max starts/hour, schedule, generator/heat block, self-checks). PASS/FAIL scenarios.

## Task 8: Cloud layer (Apps Script + board agent)
`cloud/code.gs`: roles viewer/operator/admin keys, receive telemetry/events, queue commands + settings, Sheets tabs `telemetry, commands, alarms, power_events, feed_events, config_changes, board_health` + monthly archive, `MailApp` grouped and rate-limited (100/day), 1-minute offline trigger, Apps Script limits respected. Board `cloud/agent/` (C): polls daemon `/api/events`, uploads with original timestamps, retries offline, fetches commands/settings, forwards to daemon, reports "applied at"; key in private `/etc/poultry/agent.conf`.

## Task 9: Dashboard website (GitHub Pages)
Plain HTML/CSS/JS: Dashboard, Fan settings, Setpoints, Alarms, Logs, Board details; keep online/offline banners, command stages (Sending, Sent, Waiting, Done in N s, Failed), controls locked while a command runs, confirm dialogs for generator and feed, activity log; Apps Script URL in a config file; mock-data mode.

## Task 10: Local HMI (UART) and Ethernet LAN controller
`hmi/protocol.md` (framed UART protocol, ttyPS1/ttyUL1, CRC16), `hmi/hmi_bridge.c` (maps to daemon API, source `UART_HMI`), `docs/lan_api.md` (`ETH_CTRL` HTTP/JSON with key + optional Modbus TCP register table), Python PC test client, screen list, rate limiting + validation.

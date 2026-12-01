# 01. Workflow, architecture, decisions and folder map

## 1. How this project was produced (so you understand the history)

The owner split the work into 10 tasks and gave each task to a *different* AI agent. The agents did not know about each other and
**none of them received the Shared Contract** (every README says so). A coordinator (Claude) then merged the 14 uploaded zips
into one tree **without changing any file** and tested everything. Result: each piece passes its own tests, but the pieces
do not fit together. Your job is in `review/16_FIX_PLAN.md`.

Owner's intended workflow:
1. **Vivado**: generate the hardware architecture (block design) with a Tcl script, export the XSA.
2. **PetaLinux**: device tree, kernel/rootfs config, boot image (`BOOT.BIN`, `image.ub`).
3. **Vitis**: all control logic as a C program (Linux application, see decision D1).
4. **Dashboard**: GitHub Pages website + Google Apps Script backend.
5. The coordinator merges, tests, and reports. Agents must not skip the contract.

## 2. System architecture (text diagram)

```
 Browser (GitHub Pages: HTML/CSS/JS)                 [folder 1_WEBSITE_github_pages]
        |  HTTPS POST (text/plain JSON, key in body)
        v
 Google Apps Script web app + Google Sheet + MailApp [folder 2_BACKEND_google_apps_script]
        ^  HTTPS POST 1/min  (sync: events up, commands/settings down)
        |
 Board: cloud agent (C, poultry-agent)               [3_DEVICE_board/D_cloud_agent]
        |  loopback HTTP/JSON  127.0.0.1:8080
        v
 Board: control daemon poultryd (C11)  <----  HMI bridge (UART, ttyPS1/ttyUL1)  [E_hmi_lan]
   core (pure logic) + modules (alarms/power/feed) + storage (settings/state/log) + HTTP server + HAL
        |  HAL: sysfs GPIO / AXI GPIO (/dev/mem|UIO) / Modbus RTU / watchdog / RTC
        v
 PL (FPGA): AXI GPIO out(24) in(16), failsafe module (heartbeat), AXI UART16550 RS485  [A_vivado_fpga]
        |
 Opto relays -> HOA starters -> fans, pad, heater, lights, feed motors, ATS contactors
```
LAN controller (`ETH_CTRL`, Ethernet, works without internet) is a second client of the same daemon API (documented in E_hmi_lan, not implemented).

## 3. Decisions already made (do not reopen without the owner)

- **D1** Linux stays: control logic is a **C11 daemon `poultryd`** built in Vitis as a *Linux application* (cross-compiled with the PetaLinux sysroot), not bare-metal. Shell is not allowed for control logic.
- **D2** Version mismatch to resolve: owner has Vivado/Vitis **2024.1** and PetaLinux **2024.2**; Task 1 targets Vivado 2023.2, Task 3 targets PetaLinux 2023.2. The XSA and PetaLinux must be the same version. Recommended: install Vivado 2024.2 (or use PetaLinux 2024.1) and re-target all scripts.
- **D3** No invented pins/addresses/registers. Unknown values stay `TODO_USER` until the owner supplies them (see `review/17_INFO_NEEDED_FROM_OWNER.md`).
- **D4** Board is the brain, Google the window. Cloud = requests; daemon validates, clamps, saves to eMMC, reports "applied at".
- **D5** Fail-safe first: sensor lost -> fixed safe ventilation pattern + alarm; controller dead -> PL failsafe forces **fans ON** + alarm (never "all OFF").
- **D6** Command sources: `ONLINE_WEB`, `ETH_CTRL`, `UART_HMI`, `LOCAL_AUTO`. Precedence: HOA > safety > local HMI/Ethernet > web > AUTO.

## 4. Folder map (where every uploaded zip ended up)

| Folder in `code/` | Origin zip | What it is |
|---|---|---|
| `1_WEBSITE_github_pages/web/` | task9-dashboard.zip | Task 9 dashboard: `index.html`, `style.css`, `app.js`, `config.js` |
| `2_BACKEND_google_apps_script/` | TASK8.zip | Task 8 `code.gs` + README + `test/gas_harness.js` (65 checks) |
| `3_DEVICE_board/A_vivado_fpga/task1_build_and_pins` | TASK_1.zip | `build.tcl`, `pins.xdc`, placeholder failsafe |
| `3_DEVICE_board/A_vivado_fpga/task2_failsafe_rtl` | TASK_2.zip | real `failsafe.v`, testbench, docs |
| `3_DEVICE_board/B_petalinux/task3_version_A` / `_B` | TASK_3.zip / petalinux-task3.zip | two different PetaLinux deliveries (device tree, configs, build.md) |
| `3_DEVICE_board/C_daemon/task4_core` | daemon-task4.zip | pure control logic + 50 scenarios |
| `.../C_daemon/task5_hal` | TASK_5.zip (= files__2_.zip, identical) | hardware abstraction layer + `hal_test` |
| `.../C_daemon/task7_modules` | TASK7.zip | alarms, power (ATS), feed + tests |
| `.../C_daemon/task6_1_1_storage` | daemon_6_1_1_storage.zip | settings, state, log storage + tests |
| `.../C_daemon/task6_1_2_main` | task_6_1_2.zip | daemon main loop, command queue, status (with stubs) |
| `.../C_daemon/task6_2_http_deploy` | 6_2__1_.zip | HTTP/1.1 API server, install/update scripts, init script, Makefile, API.md |
| `3_DEVICE_board/D_cloud_agent/agent` | TASK8.zip (agent part) | board-side cloud agent in C + `agent_it.py` test (needs original sibling layout) |
| `3_DEVICE_board/E_hmi_lan` | task10.zip | UART HMI bridge, protocol, LAN API doc, test clients, mock daemon |

Not included (owner has them on GitHub `likhithlikki/gpio_control`): the OLD working project (`code.gs` old, `index.html`, `details.html`, `gpio-agent.sh`, `gpio-net.sh`, `gpio-info.sh`, `install.sh`, `update.sh`). The new Task 8/9 code **replaces** the old backend/web but **does not yet preserve** several old features (see `review/15_MISSING_FEATURES.md`).

## 5. Layout caveat for builds

The daemon tasks were each written against paths `daemon/core`, `daemon/hal`, `daemon/main`, `daemon/storage`, `daemon/modules`. In the merged tree they are in separate folders. Tests were run by assembling a scratch tree
`daemon/{core,hal,storage,main,modules}` (see `review/10_TEST_RESULTS.md`). The final repo should use that single `daemon/` layout.

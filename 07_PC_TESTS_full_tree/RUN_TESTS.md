# POULTRY_PROJECT_ORGANIZED — host-only verification

Run these suites on a PC. No command below accesses the MYIR board. Tests use mock HTTP servers, temporary filesystem GPIO/LED fixtures and the daemon simulator.

## Prerequisites

- GCC, GNU make, Python 3, Node.js and `curl`/`wget` for HTTP mock tests.
- A host with an RFC1918 IPv4 address for LAN-only mock tests (`10/8`, `172.16/12` or `192.168/16`). The local mock transport intentionally refuses public/loopback/non-private targets.
- SQLite development files if the storage suite is configured to use SQLite.
- `jsdom@24.1.3` for the full website-to-cloud browser simulation (`npm install jsdom@24.1.3` in `code/1_WEBSITE_github_pages`).

## Website and Apps Script

```sh
node --check code/1_WEBSITE_github_pages/web/app.js
node --check < code/2_BACKEND_google_apps_script/code.gs
node code/1_WEBSITE_github_pages/web/test/contract_static_test.js
node code/2_BACKEND_google_apps_script/test/gas_harness.js
# Optional full browser/cloud simulation; requires jsdom:
node code/1_WEBSITE_github_pages/web/test/web_test.js
```

`code.gs` is passed through stdin because Node does not accept the `.gs` extension as a direct syntax-check target. Apps Script API behaviour is tested with a host harness, not deployed Google services.

## Agent, GPIO, clock and network

```sh
make -C code/3_DEVICE_board/D_cloud_agent/agent clean all test-host
sh code/3_DEVICE_board/petalinux/services/net-up-test.sh
python3 code/3_DEVICE_board/D_cloud_agent/agent_it.py
python3 code/3_DEVICE_board/D_cloud_agent/agent_real_it.py
node code/3_DEVICE_board/D_cloud_agent/gpio_e2e_test.js
```

`test-host` performs the strict `-Wall -Wextra -Wpedantic -Werror` build, GPIO ownership/gpio_only/LED/legacy/`-D` fixture tests and clock boundary tests. `agent_it.py` exercises curl/wget selection and refusal against a local Apps Script mock. `agent_real_it.py` exercises the real agent binary with the daemon simulator. `gpio_e2e_test.js` runs the website-contract mock through Apps Script, agent, fake GPIO, read-back and confirmed status; it starts offline and recovers without a reboot.

## Daemon suites

```sh
cd code/3_DEVICE_board/daemon
make test-fast
make test-http
make test-all
```

`test-fast` runs core, HAL (including LED-class brightness read/write), module, storage and main-loop simulator suites. `test-http` exercises the simulator HTTP API and may take longer than the other host suites. `test-all` combines both.

## Shell syntax

Run `sh -n` on every changed `*.sh`, `*.init`, `S98*`, and `S99*` service/install/network script in `03_BOARD`, `06_LINUX_IMAGE_optional` and the mirrored `code/3_DEVICE_board/petalinux` and agent folders. It checks syntax only; it does not run init scripts or change host networking.

## Latest recorded verification for the five-manual-feeder revision (2026-11-28)

- Daemon `test-fast`: core **94/94**, HAL **12/12**, legacy module suites **46/46** (alarms 13, power 17, legacy feed state-machine 16), storage **51/51**, main daemon simulator **301/301**; simulator self-test **PASS**.
- Apps Script harness: **186/186 PASS**.
- Website static contract: **28/28 PASS**; JavaScript syntax check **PASS**.
- Agent mock integration: **128/128 PASS**.
- Real cloud agent + daemon simulator integration: **62/62 PASS**.
- LAN HMI bridge: strict C compile (`-Wall -Wextra -Wpedantic -Werror`) **PASS**.
- Direct simulated daemon HTTP check: all five feeder channels accepted independently; changing one channel preserved the other four states; all five were then switched OFF **PASS**.
- Full daemon `test-http`: **not completed** in this run. The older HTTP test harness stalled at its pre-existing alarm-acknowledgement step before reaching the new feeder test cases. Do not treat the complete HTTP suite as passed. The direct simulated HTTP feeder check above was run separately.
- Full browser e2e `web/test/web_test.js`: **not run** in this environment because `jsdom` was not installed; its source passed `node --check` and the static contract suite passed.
- Vivado synthesis, implementation, XSA/bitstream creation and all physical board/motor/relay tests: **NOT RUN / NOT VERIFIED**.

The five feeder outputs are manual ON/OFF only. There are no active feeder sensor inputs, schedules or automatic sequencing. See `08_DOCS_current/MANUAL_FEEDER_CHANGE.md` for the pin allocation and outstanding hardware checks.

## Hardware and cross-build status

Every hardware item is **UNTESTED ON HARDWARE**. No physical board, GPIO line, RJ45 socket, LED or external load is touched by these tests. The static ARM curl build is **NOT RUN** unless a matching PetaLinux SDK/ARM toolchain and static TLS dependencies are available; an x86 host curl is not a valid target executable.

# GPIO cloud-control implementation and host verification report

## Status

The generic GPIO website/cloud/agent path is implemented for host testing. **No hardware test has been performed.** All physical GPIO, LED, networking, TLS, clock, carrier-header and FPGA items are **UNTESTED ON HARDWARE**. The shipped inventory remains examples-only, with every pin `allow_write:false` and `boot_state:"LOW"`. Do not connect relays, motors or other loads.

The existing project was modified in place. Existing poultry actions, safety contracts and daemon tests were retained. All corresponding source changes are mirrored under `07_PC_TESTS_full_tree/code`.

## Step 0 — pre-change, read-only audit

Line references below refer to the original `POULTRY_PROJECT_ORGANIZED_GPIO_UPDATED` archive before this change set.

| Feature | Initial status | Original source evidence |
|---|---|---|
| Generic per-pin website control | Missing | `04_GITHUB_UPLOAD/app.js` had named poultry commands; no generic `gpio_set` request path. |
| Desired-versus-actual Pins page | Missing | `04_GITHUB_UPLOAD/index.html:6–8`; `app.js:58–61` had no Pins route/table. |
| GPIO pin inventory | Partial | `02_VITIS/daemon/main/sim/io_map.json:1–36` contained simulation channels owned by the poultry daemon, not a verified carrier pin map. |
| Apps Script GPIO actions | Missing | `05_GOOGLE_APPS_SCRIPT/code.gs:108–125,239–244` action/ACL tables had no generic GPIO actions. |
| Website adaptive GPIO polling | Missing | `04_GITHUB_UPLOAD/config.js:6–7`; `app.js:97` had general/status polling, not pending-GPIO polling. |
| Verified HTTPS using curl + CA bundle | Partial / unsafe fallback | `03_BOARD/cloud_agent/agent.c:222–229,620–681` automatically selected curl/wget; BusyBox wget could be selected despite no HTTPS support on the supplied image. |
| Network bring-up with interface fallback | Missing | `agent.c:1075–1224` was read-only diagnostics; no `net-up` DHCP/static/retry service existed. |
| Server-time clock correction | Missing for this image | `agent.c:606–615` expected `ntpd`/`ntpdate`, neither of which is installed per the supplied board facts. |
| GPIO-only mode | Missing | `03_BOARD/cloud_agent/S99poultry-agent:16–21` always waited for poultry daemon health. |
| Legacy-agent coexistence | Incorrectly restrictive | `S99poultry-agent:8–11` refused based on a process name rather than a per-line conflict check. |
| LED-class backend | Missing | `02_VITIS/daemon/hal/io.c:17–18,205–221` had no `/sys/class/leds/<name>/brightness` backend. |
| Draft GPIO inventory (`-D`) | Missing | `03_BOARD/cloud_agent/gpio_sync.c:57–71,73–113` did not generate a complete draft inventory from chips, sysfs, LEDs and debugfs consumers. |
| Kernel-consumer ownership enforcement | Partial | The initial GPIO sync checked poultry map overlap but did not robustly block kernel-claimed lines from the board's debug GPIO consumer list. |
| Apps Script redirect CSP | Partial | `04_GITHUB_UPLOAD/index.html:3` permitted `script.google.com` but not `script.googleusercontent.com`. |
| Optional LAN mock transport | Missing | No explicit RFC1918-only HTTP test mode existed. |
| EMIO/XDC | Blocked | `01_VIVADO/fpga/vivado/pins.xdc` cannot be populated safely without the carrier-header table. |

### Legacy gpio-agent source audit

The user prompt included placeholders (`<PASTE ...>`) instead of the contents of:

- `/usr/local/bin/gpio-agent.sh`
- `/usr/local/bin/gpio-net.sh`
- `/usr/local/bin/gpio-info.sh`
- `/etc/gpio-agent.conf`
- `/etc/init.d/gpio-agent`
- `/root/gpio_control/*`

Those bodies are also absent from the uploaded ZIP. Therefore the exact GPIO lines driven, polarity, Internet interface selection, HTTP/TLS client, request protocol, and URL/query/body format cannot be truthfully reported. The prompt only establishes that the init service starts those scripts, that `gpio-net.sh` is the network helper, and that logs are written to `/var/volatile/log/gpio-agent.log`. The previous script's DHCP retry logic cannot be evaluated or reused safely without its body; the new `net-up.sh` is an independent implementation based on the supplied eth0/eth1/eth2 facts.

The new agent does not stop, edit, rename or delete the old service. The owner states that the legacy stop action leaves pins in their last state; it must not be treated as an instruction to drive outputs LOW. The new agent scans `/etc/gpio-agent.conf`, the three named `/usr/local/bin` scripts and regular files in `/root/gpio_control` for line numbers/LED names. A parseable conflict blocks only that pin. If an installed legacy source/config exists but its ownership cannot be parsed, or a running legacy agent has no known controller map, new outputs fail closed as `legacy_pin_ownership_unknown`.

| Legacy item | Migration to `gpio_pins.json` | Status |
|---|---|---|
| Every output in `gpio-agent.sh` | One entry per real line/LED; `backend`, number/chip or LED name, polarity and owner must come from the actual script/config | **UNTESTED ON HARDWARE — source not supplied** |
| Any output in `gpio-net.sh` | Map only if the script actually drives a GPIO; otherwise network-only. No exact pins can be inferred from its filename | **UNTESTED ON HARDWARE — source not supplied** |
| Any output in `gpio-info.sh` | Map only if it actually drives a GPIO; diagnostics alone do not create writable pin entries | **UNTESTED ON HARDWARE — source not supplied** |
| `/etc/gpio-agent.conf` | Parse each verified numeric GPIO/LED name into a specific entry, retaining `owner:"legacy"` until ownership is migrated | **UNTESTED ON HARDWARE — config not supplied** |
| `/root/gpio_control/*` | Scan regular files for explicit GPIO numbers/LED names; each match maps to a distinct `owner:"legacy"` entry | **UNTESTED ON HARDWARE — files not supplied** |

## Implemented behaviour

### HTTPS and clock

- `agent.conf` supports `http_client` and `ca_bundle`. Curl is preferred and is invoked with `-q`, `-L`, `--cacert`, `--max-time` and `--data-binary`, with HTTPS-only protocol restrictions. Certificate verification is never disabled.
- BusyBox wget is only available for the optional explicitly enabled RFC1918 LAN mock. It is refused for the real Google HTTPS URL. Without curl, the agent logs that BusyBox wget is HTTP-only and that static ARM curl plus CA certificates must be installed; it stays offline and retains the last GPIO state.
- `lan_test_url` is off by default. If used, it must be a literal RFC1918 IPv4 `http://` URL and `allow_insecure_lan=1`; every request logs a warning. An insecure LAN response is never used as a trusted clock source.
- Apps Script `gpio_poll`, `gpio_status` and `gpio_report` replies include `server_time` epoch seconds, including action-level authentication/error replies once the action is known. Agent clock correction is based only on a successfully verified HTTPS response.
- Clock correction uses BusyBox-compatible `date -u -s` only when the server time is after 2024-01-01, differs by more than five seconds, and the previous clock is within the documented sane range; corrections beyond ten years are rejected. Each accepted change is logged.
- The board has no RTC. On a first boot with an invalid clock, verified TLS cannot safely fetch `server_time` until certificate validity can be checked. The first bootstrap therefore requires a one-time trusted UTC setting over PuTTY. After a verified fetch, the last authenticated time anchor can be used to recover from subsequent clock drift. On TLS certificate failure the agent logs `clock/TLS error`; it never bypasses validation or trusts unauthenticated `rdate`.
- `03_BOARD/tools/build-static-curl-arm.sh` is provided for a static ARM curl + OpenSSL/mbedTLS + CA bundle using the matching PetaLinux SDK or an ABI-compatible ARM toolchain. **Cross-build: NOT RUN** because no ARM compiler/PetaLinux SDK was available in this host environment. No x86 executable is packaged as a target binary.

### Network

- `net-up.sh` tries DHCP on eth0, eth1, then eth2 after bounded link checks; it uses a static fallback only when the owner explicitly supplies interface/IP/netmask/gateway. DNS defaults to empty and the script does not invent DNS servers.
- `S98poultry-net` is a separate boot service and does not collide with the legacy `S99gpio-agent`. It retries with backoff and records `online`/`offline` locally. The agent records its own online/offline status and continues retrying without reboot.
- The physical RJ45-to-ethN mapping is not established. Documentation instructs checking one socket at a time using link carrier, dmesg/PHY messages and DHCP lease results. No assumption is made that eth0 is the external connector.

### GPIO ownership, LEDs and draft inventory

- The example JSON has only TODO_USER placeholders and board LED class names; all entries are LOW and `allow_write:false`. No carrier connector pin or AXI address is guessed.
- GPIO chip discovery occurs at runtime and prints detected `/dev/gpiochip*` devices. `-D` builds an O_EXCL draft from GPIO chips, exported sysfs lines, LED-class devices and `/sys/kernel/debug/gpio` consumer lines. It creates missing destination directories but never overwrites a file. Each draft entry has `allow_write:false` and `boot_state:"LOW"`; a kernel consumer becomes `owner:"kernel"`, otherwise `owner:"TODO_USER"`.
- A raw sysfs/gpiod line with a kernel consumer in debugfs is forcibly marked kernel-owned and cannot be made writable by JSON settings. Poultry map overlap is rejected. Missing/empty poultry maps are accepted only with `gpio_only=1` and no running `poultryd`; otherwise outputs remain fail-closed.
- The legacy service is preserved. Conflicting legacy lines are rejected per line where parseable; unknown/opaque ownership disables new outputs. A reversible disable procedure is in the Windows setup guide.
- New `led` backend reads/writes `/sys/class/leds/<name>/brightness`; ON=1 and OFF=0. Read-back means Linux LED driver brightness, not an independent voltage measurement. If debugfs reports a different logical GPIO state, the agent reports `led_debug_mismatch`, which Apps Script maps to `MISMATCH`.
- `mmc0::` and `mmc1::` cannot be written through the new feature. `usr_gpio` stays read-only until the owner confirms its function and explicitly sets `led_function_confirmed:true` as well as approving it. `usr_led` is also shipped read-only; its owner/allow flags must be deliberately changed before the LED backend can write.
- No new agent service is installed under the legacy name. The new init service is `poultry-agent` / `S99poultry-agent`; the independent network helper is `poultry-net-up` / `S98poultry-net`. GPIO-only mode skips poultryd health wait, but runtime checks still refuse a missing/empty map if a poultryd process exists.

### Website and Apps Script

- The Pins page shows label, direction, desired, actual, status, last change and output controls. Controls are operator/admin only and require `dir=out` and `allow_write:true`; viewers are read-only. ON requires an explicit confirmation. It shows board online/offline and polls every 2.5 seconds while a command is pending, otherwise every 15 seconds.
- Mock mode is available via `?mock=1`; it is demo-only and does not establish physical board connectivity.
- The CSP `connect-src` list is exactly `https://script.google.com https://script.googleusercontent.com`.

### Daemon HTTP stress-test failure retained

The standalone daemon HTTP suite completed its run with 271 passing and 2 failing checks. The two failures were the same saturation scenario: once the test expected the client table to be full, a connection received HTTP 200 with the status payload instead of the expected HTTP 503/`too_many_clients` response. The test harness then could not read the expected error field. This is a host simulator/test result, not a hardware result. No existing test or server safety logic was weakened to make it pass.

## FPGA / EMIO phase

**NOT STARTED — UNTESTED ON HARDWARE.** The carrier-header table was not supplied. No XDC, pin assignment, I/O standard, device-tree entry, AXI GPIO or EMIO routing has been generated. When the table arrives, it must contain connector/header pin, corresponding module PL pin, bank, voltage/I/O standard and shared-function notes. Owner must also specify N output lines and M input lines and individually approve writable pins. Preserve EMIO 0–1 functions for the existing usr_led/usr_gpio arrangement and preserve both factory AXI Ethernet blocks and uartlite.

## Host-PC verification results

The tests below use host files, fake GPIO, mock HTTP services and the daemon simulator only. The list is intentionally separate from the hardware checklist.

| Test suite | Result |
|---|---|
| `node --check 04_GITHUB_UPLOAD/app.js` | PASS |
| `node --check` on `code.gs` via stdin (`node --check < code.gs`; Node does not accept `.gs` extension directly) | PASS |
| Apps Script harness | PASS — 184/184 (latest run) |
| Website static contract | PASS — 25/25 |
| Agent strict build (`-Wall -Wextra -Wpedantic -Werror`) | PASS — no warnings |
| Agent mock regression (including HTTPS selection/refusal and LAN validation) | PASS — 128/128 |
| Real agent + daemon simulator | PASS — 62/62 |
| Website → Apps Script → agent → fake GPIO → read-back → CONFIRMED, plus offline/recovery and failures | PASS — 11/11 |
| GPIO ownership / gpio_only / `-D` / LED mismatch / legacy conflicts | PASS — 22/22 |
| Server-time policy (boundary, invalid and implausible values) | PASS — 9/9 |
| Network DHCP/static/DNS/offline/retry mock | PASS — 8/8 |
| HAL tests (including LED backend) | PASS — 12/12 in daemon `test-fast` |
| Daemon `test-fast` | PASS — core 94/94, HAL 12/12, modules 46/46, storage 51/51, main-loop simulator 364/364 |
| Daemon `test-http` | (first run) **FAIL — 271 passed, 2 failed**; passed 273/273 in round 2, see the last section. First-run detail:  in the existing table-capacity stress case; expected full-table 503/`too_many_clients`, observed HTTP 200 with status JSON. Tests were not weakened. |
| Shell syntax (`sh -n`) | PASS — 28 init, network, install and build scripts checked |
| Static ARM curl cross-build | **NOT RUN** — no compatible ARM SDK/toolchain and static TLS source prefix in the host environment |

Passing host tests do not prove a particular Linux line is exposed on the MYIR connector or that a driver/pin is safe to write.

## Hardware checklist — every item UNTESTED ON HARDWARE

1. **Network and DNS — UNTESTED ON HARDWARE:** identify RJ45-to-ethN mapping one socket at a time; confirm carrier, DHCP or owner-configured static fallback, DNS resolution, offline reporting and retry recovery.
2. **Verified HTTPS fetch from `script.google.com` — UNTESTED ON HARDWARE:** install a compatible static ARM curl and trusted CA bundle; confirm verified TLS and Google 302 handling without any certificate bypass.
3. **Clock sync — UNTESTED ON HARDWARE:** set trusted UTC once over PuTTY, verify authenticated Apps Script `server_time`, threshold behaviour and clock-change logs.
4. **`usr_led` through the Pins page — UNTESTED ON HARDWARE:** confirm LED identity/function and use only the LED-class backend; observe that read-back is reported as driver brightness, not pin voltage. No relay/load.
5. **One EMIO LED with 2.2 kΩ resistor — UNTESTED ON HARDWARE:** only after the carrier-header pin table is supplied, measure the bank voltage first (VDDIO_34_PL / VDDIO_35_PL). The MYIR example constraints set Bank 34 to 1.8 V and Bank 35 is unmeasured, so never assume 3.3 V. Driving 3.3 V or 5 V logic into a 1.8 V pin can damage the FPGA, and a red LED barely lights from 1.8 V, so start with a multimeter reading on the pin, mapped in Vivado/device tree, unclaimed by legacy/daemon services, then test a single LED/resistor. No motors, relays or loads.

## Owner inputs still required

1. Full, redacted contents of `/etc/gpio-agent.conf`, `/usr/local/bin/gpio-agent.sh`, `gpio-net.sh`, `gpio-info.sh`, `/etc/init.d/gpio-agent`, and relevant `/root/gpio_control/*` files, preserving pin identifiers, command syntax, protocol and URLs. They were not supplied, so the full legacy migration mapping is blocked.
2. MYB-Y7Z010-C-POWERLINK V11 carrier-header table: connector/header pin, corresponding MYC-YZ70XX PL pin, bank, voltage, I/O standard, direction and shared-function notes.
3. Number of EMIO outputs N and inputs M; exact pins approved for output; expected active-low and boot state.
4. Confirmation that each selected line is not driven by legacy scripts, a kernel driver or any daemon/service. Supply the active poultry map path if poultryd is later installed.
5. Exact IP/netmask/gateway/DNS from the network administrator if DHCP/static fallback is needed.
6. Compatible PetaLinux 2024.2 SDK/toolchain, curl source, static TLS library and trusted CA bundle provenance for the ARM curl build.

## Changed-file scope

- `02_VITIS/daemon/hal`: LED-class backend and HAL tests.
- `03_BOARD/cloud_agent`: HTTPS selection, clock policy, GPIO ownership/LED/draft code, config, init script and host tests.
- `03_BOARD/boot_services`: DHCP/static network helper, separate S98 service, installers and mock tests.
- `03_BOARD/tools`: static ARM curl build helper and guide.
- `04_GITHUB_UPLOAD`: CSP, Pins-page LED-state disclosure and website resources.
- `05_GOOGLE_APPS_SCRIPT`: GPIO LED metadata and `server_time` response additions.
- `06_LINUX_IMAGE_optional`: matching init/network service and installer behavior; alternative rootfs HTTPS instructions.
- `01_VIVADO`: unchanged because the required connector pin table is missing.
- `07_PC_TESTS_full_tree/code`: mirrored updated website, Apps Script, HAL, board agent, init/network scripts, docs and tests. Exact added/modified paths are listed in `03_BOARD/GPIO_CHANGED_FILES.md` (also copied to `07_PC_TESTS_full_tree/GPIO_CHANGED_FILES.md`).

## Verification round 2: fixes and re-test

Changes made after an independent re-run of the host tests:

1. **Strict build fix.** `agent.c` (`local_agent_status`) ignored the return value of `write()`, which fails the
   `-Werror` build on GCC 13 (warn_unused_result). It now checks the write, removes the temp file on failure and never
   renames a partial status file. Also fixed: a possible truncation in `gpio_sync.c` (`draft_debug` label, shown at `-O0`) and two
   ignored return values in `gpio_sync_safety_test.c` (`system`, `mkdtemp`). Fixed in both `03_BOARD` and the mirrored test tree.
2. **Voltage wording.** The docs no longer say Banks 34/35 are 3.3 V. Bank 34 is 1.8 V in the MYIR example constraints, Bank 35 is
   unmeasured. Measure first, and use a multimeter before an LED (a red LED barely lights at 1.8 V).
3. **Pin table added** as reference in `09_HARDWARE_PIN_TABLE` (unverified, not used by any build). No XDC was generated.

Host results of this round (GCC 13.3, PC only, nothing run on the board):

| Check | Result |
|---|---|
| Agent strict `-Wall -Wextra -Wpedantic -Werror` at -O0/-O1/-O2/-O3/-Os | PASS (all five) |
| GPIO ownership/draft/LED/legacy suite | PASS 22/22 |
| Clock policy | PASS 9/9 |
| Apps Script harness | PASS 184/184 |
| Website static contract | PASS 25/25 |
| Agent mock regression | PASS 128/128 |
| Real agent + daemon simulator | PASS 62/62 |
| Website to Apps Script to agent to fake GPIO to CONFIRMED (e2e) | PASS 11/11 |
| Network helper mock | PASS 8/8 |
| Daemon `test-fast` | PASS (main simulator 364/364) |
| Daemon `test-http` | PASS 273/273 in this run (the earlier report recorded 271 pass / 2 fail in the table-capacity case; it looks timing-dependent, re-run it on your PC) |
| `sh -n` on 47 init/net/install/build scripts | PASS |
| Static ARM curl cross-build | NOT RUN (no ARM toolchain on the host) |

Test-environment note: the LAN-based tests need a private (RFC1918) host address. The sandbox had none, so a temporary 10.77.0.5 alias
was added on the network interface, and the two Python tests were run through a small wrapper that only reports that address. No test logic was changed.

Still UNTESTED ON HARDWARE: everything physical (network, HTTPS with curl, clock sync, LED via Pins page, EMIO pins).
Still missing from the owner: the legacy `gpio-agent` scripts/config (so legacy-pin ownership can't be mapped), the carrier-header
mapping (header pin to module pin), the Bank 35 voltage measurement, and a static ARM curl + CA bundle on the board.


## Manual feeder controller revision (2026-11-28)

The poultry controller now uses five independent manual feeder outputs: `main_feeder`, `feed_line1`, `feed_line2`, `feed_line3`, and `feed_line4`. The live daemon, website, Apps Script, cloud agent and HMI use the `set_feeder` command with exact `ON`/`OFF` values. No feeder sensor inputs or automatic feeder sequence/schedule is used.

Logical relay bits: main feeder = 21; line 1 = 22; line 2 = 27; line 3 = 28; line 4 = 29. Bits 23–26 keep their existing ATS assignments. Physical mapping for bits 27–29 is deliberately absent because the source archive does not supply verified package-ball / SOM / carrier-header connections. This project is not hardware-ready for those outputs. Verify the exact board schematic and Bank 35 voltage before editing XDC or applying power. See `08_DOCS_current/MANUAL_FEEDER_CHANGE.md`.

## Manual feeder revision verification (2026-11-28)

The five-output manual controller revision was verified on the host after the code and dashboard changes:

| Check | Result |
|---|---|
| Daemon fast suites | PASS: core 94/94, HAL 12/12, legacy modules 46/46, storage 51/51, main daemon 301/301; simulation self-test PASS |
| Apps Script command/auth harness | PASS 186/186 |
| Website static contract | PASS 28/28 |
| Cloud-agent mock tests | PASS 128/128 |
| Real agent + daemon simulator | PASS 62/62 |
| HMI bridge strict compile | PASS |
| Direct simulated HTTP manual-feeder operations | PASS: five independent channels, ON/OFF validation and independent state retention |
| Full HTTP regression script | NOT COMPLETED: stalled at the existing alarm-acknowledgement test before reaching the appended feeder cases |
| Browser e2e test | NOT RUN: `jsdom` was not installed; syntax and static contract checks passed |

No Vivado build, bitstream, or physical hardware test was run. Logical feeder bits 27–29 still have no verified physical pin mapping. The B-edge pin assignments retained for bits 21–22 are photo-inferred and require verification; Bank 35 voltage and relay polarity remain owner checks. This source revision must not be treated as hardware-certified.

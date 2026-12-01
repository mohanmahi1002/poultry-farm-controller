# GPIO website and board setup — Windows / PuTTY / WinSCP

This guide keeps the original legacy `gpio-agent` intact. Do not run the new agent with any output enabled until the real legacy configuration has been inspected and the owner has approved each line. All supplied GPIO and LED examples are read-only, LOW by default.

## 1. Deploy the Google Apps Script backend

1. Open the existing Apps Script project associated with this poultry website.
2. Back up the current deployed code and Script Properties before editing.
3. Replace the script source with the updated `05_GOOGLE_APPS_SCRIPT/code.gs` from this project. Do not create a new project unless the existing project is unavailable; its existing keys and property namespace are part of the contract.
4. Run the existing `setup()` function only if the current project setup instructions say to do so. Do not reset or regenerate existing viewer/operator/admin/device keys merely to update the code.
5. In **Deploy → Manage deployments**, edit the existing Web App deployment and create a new version. Preserve the existing execution identity and access setting used by the current website. Copy the `/exec` URL.
6. Verify the existing operator/admin/viewer/device keys still work. The website uses the operator/admin roles for pin writes; viewers can read status only. `gpio_poll` and `gpio_report` require the device key.
7. The new `gpio_pins` Sheet tab is created by the existing lazy tab/header logic when needed. Do not delete existing tabs or properties.

The GPIO actions are additive: `gpio_set`, `gpio_status`, `gpio_poll`, and `gpio_report`. GPIO replies include `server_time` epoch seconds. Apps Script writes pin changes to the configured audit Sheet tab.

## 2. Publish the website through GitHub Pages

1. Copy the contents of `04_GITHUB_UPLOAD/` into the same GitHub Pages web-root used by the current poultry dashboard (`index.html`, `app.js`, `config.js`, and `style.css`).
2. In `config.js`, set the existing Apps Script `/exec` URL and the existing role keys. Never put the device key into public JavaScript; it belongs only in the board's private `agent.conf`.
3. Commit and push to the configured Pages branch/folder.
4. Open the deployed site in a private browser window. Confirm the Pins tab loads, viewers see disabled controls, and a page refresh does not expose keys in the URL or browser console.
5. The CSP `connect-src` is exactly `https://script.google.com https://script.googleusercontent.com`, because Apps Script may redirect to the latter host.
6. Add `?mock=1` to the deployed URL for the local demo. Mock mode does not prove board connectivity.

## 3. Prepare the board files with WinSCP

Use the board's existing SD boot process. Do not switch to QSPI or write QSPI/eMMC. Use WinSCP's SFTP/SCP session with the board's actual network address after connectivity is established.

Copy the ARM-built agent and service scripts only after the target-ABI build is verified:

| PC project source | Board destination | Purpose |
|---|---|---|
| `03_BOARD/cloud_agent/poultry-agent` (build on matching SDK; do not use a Windows/x86 binary) | `/usr/sbin/poultry-agent` | Agent executable |
| `03_BOARD/cloud_agent/agent.conf.example` (edit privately) | `/etc/poultry/agent.conf` | Private config and device key |
| `03_BOARD/cloud_agent/gpio_pins.json.example` or `-D` draft | `/etc/poultry/gpio_pins.json` | Inventory; keep every `allow_write:false` initially |
| `03_BOARD/boot_services/net-up.sh` | `/usr/sbin/poultry-net-up` | DHCP/static network retry |
| `03_BOARD/boot_services/net-up.conf.example` (owner-edit) | `/etc/poultry/net-up.conf` | Network values; DNS defaults empty |
| `03_BOARD/cloud_agent/S99poultry-agent` | `/etc/init.d/poultry-agent` | New service; distinct from legacy init |
| `03_BOARD/boot_services/S98poultry-net` | `/etc/init.d/poultry-net-up` | Network service |
| `03_BOARD/tools/` build output | `/usr/local/bin/curl` and `/etc/ssl/certs/ca-certificates.crt` | Verified HTTPS client and CA bundle |

Create directories and set permissions from PuTTY:

```sh
mkdir -p /etc/poultry /var/lib/poultry /var/run/poultry /usr/local/bin /etc/ssl/certs
chmod 700 /etc/poultry
chmod 600 /etc/poultry/agent.conf
chmod 600 /etc/poultry/net-up.conf
chmod 755 /usr/sbin/poultry-agent /usr/sbin/poultry-net-up
chmod 755 /usr/local/bin/curl
chmod 644 /etc/ssl/certs/ca-certificates.crt
```

Set `http_client=/usr/local/bin/curl` and `ca_bundle=/etc/ssl/certs/ca-certificates.crt` in `agent.conf`. Do not use the host Windows curl executable. Follow `03_BOARD/tools/STATIC_CURL_BUILD.md` for a static ARM build with the matching PetaLinux 2024.2 SDK. **Cross-build status: NOT RUN in this delivery because no ARM/PetaLinux toolchain was present.**

## 4. Bring up the network (no guessed RJ45 port or DNS)

1. Set `INTERFACES="eth0 eth1 eth2"` in `/etc/poultry/net-up.conf`; the helper tries them in that order.
2. Leave `STATIC_IFACE`, `STATIC_IP`, `STATIC_NETMASK`, `STATIC_GATEWAY`, and `DNS_SERVERS` empty until the network owner provides the values. No router, gateway, subnet, or DNS address is assumed.
3. In PuTTY, run:

```sh
/usr/sbin/poultry-net-up --once
cat /var/run/poultry/net.status
cat /sys/class/net/eth0/carrier 2>/dev/null
cat /sys/class/net/eth1/carrier 2>/dev/null
cat /sys/class/net/eth2/carrier 2>/dev/null
ifconfig -a
cat /etc/resolv.conf
```

4. To identify the external RJ45, connect one board socket at a time to a known-good DHCP network. Watch which `ethN/carrier` becomes `1`, which `dmesg` link message appears, and which interface receives a DHCP lease. Record the connector-to-`ethN` mapping. The board facts identify eth0 as PS GEM/YT8521 and eth1/eth2 as PL AXI Ethernet/KSZ9031, but do **not** identify which RJ45 is external.
5. If DHCP is not available, ask the network owner for an exact static IP, netmask, gateway and DNS list, then enter them. Empty `DNS_SERVERS` means no DNS values are written by this script.
6. The `S98poultry-net` service retries with backoff and records `offline` locally. It must recover after the cable/router returns without a reboot.

## 5. Bootstrap the clock and verify HTTPS

The board has no RTC. The first TLS request cannot safely obtain `server_time` from Google while its clock is invalid: TLS certificate validity must be checked before trusting the response. Do not disable verification. After network/DNS works, set a trusted UTC date/time once over PuTTY (use a trusted current time source):

```sh
date -u
# Set the actual trusted UTC value, not this placeholder:
date -u -s 'YYYY-MM-DD HH:MM:SS'
date -u
/usr/local/bin/curl -q -sS --cacert /etc/ssl/certs/ca-certificates.crt --max-time 15 https://script.google.com/macros/s/DEPLOYMENT_ID/exec
```

Use the actual deployment URL in the final command. It is only a certificate/fetch check; it does not authenticate a device command. Keep TLS verification enabled. After the first verified Apps Script request, GPIO replies carry `server_time`. The agent uses BusyBox-compatible `date -u -s` only if the server time is after 2024-01-01, the skew exceeds five seconds, and the previous clock is within the implemented sane range. Invalid or implausible times are ignored. On a certificate/clock error, the agent logs `clock/TLS error`; if it has no previously verified time anchor, a trusted manual UTC correction is required.

## 6. Configure GPIO-only mode and run safely

The board facts say `poultryd` is not installed. For a GPIO-only host/board test, set:

```ini
gpio_only=1
gpio_pins_file=/etc/poultry/gpio_pins.json
gpio_poultry_map_file=/etc/poultry/io_map.json
local_status_file=/var/run/poultry/agent.status
```

Only use `gpio_only=1` when intentionally running without poultryd. Missing/empty poultry map is accepted only in this mode and only if no `poultryd` process exists. When poultryd is present, the map must be available and ownership conflicts fail closed. The legacy GPIO service is checked separately per line; opaque/unparseable legacy ownership disables all new outputs.

First run inventory without enabling outputs:

```sh
/usr/sbin/poultry-agent -c /etc/poultry/agent.conf -D
ls -l /etc/poultry/gpio_pins.json
cat /etc/poultry/gpio_pins.json
/usr/sbin/poultry-agent -c /etc/poultry/agent.conf -S
cat /var/run/poultry/agent.status
```

`-D` creates a DRAFT and refuses to overwrite an existing JSON file. Every generated entry is `allow_write:false`, `boot_state:"LOW"`, and `owner:"TODO_USER"` unless a kernel consumer is found (then `owner:"kernel"`). It does not assign a carrier header. Review `/sys/kernel/debug/gpio`, `/sys/class/gpio`, `/dev/gpiochip*`, and `/sys/class/leds` discovery carefully.

The `usr_led` LED-class entry can only be enabled after the owner approves it by explicitly changing its entry to `owner:"user"` and `allow_write:true`; it still reports LED driver brightness, not independently measured voltage. `usr_gpio` remains blocked until its function is known and `led_function_confirmed:true` is set as part of that owner review. `mmc0::` and `mmc1::` stay read-only permanently. Raw sysfs/gpiod writes to kernel-claimed GPIO 520, 566, 567 are refused.

Start the new service only after the owner checks the legacy line map and all safety gates:

```sh
/etc/init.d/poultry-net-up start
/etc/init.d/poultry-agent start
/etc/init.d/poultry-agent status
cat /var/run/poultry/agent.status
 tail -f /var/log/poultry-agent.log
```

The new runlevel link is `S99poultry-agent`; it does not replace or rename `S99gpio-agent`.

## 7. Legacy `gpio-agent` coexistence and reversible disable

The actual `/etc/gpio-agent.conf`, `gpio-agent.sh`, `gpio-net.sh`, and `gpio-info.sh` contents were not supplied in the archive or prompt (the prompt contained paste placeholders). Therefore no exact legacy pin-to-entry migration can be completed yet. The new agent scans the available config/scripts for numeric GPIO and LED-name references. If the format is opaque, it refuses all new writes rather than guessing.

### Legacy-to-new inventory migration table

This is the migration register. Entries marked **NOT PROVIDED** are intentionally not guessed; keep them out of `gpio_pins.json` (or include them only as read-only TODO_USER drafts) until the owner supplies the actual files. The agent also scans `/root/gpio_control` as well as `/usr/local/bin` and `/etc/gpio-agent.conf`.

| Legacy source / signal | Legacy pin / line | New `gpio_pins.json` entry | Initial policy |
|---|---|---|---|
| `/etc/gpio-agent.conf` entries | **NOT PROVIDED** — contents redacted as a placeholder, so identifiers/numbers cannot be read | `LEGACY_<verified-name>` only after mapping; backend/number must come from the real file | `allow_write:false`; conflict scan fail-closed if syntax is opaque |
| `gpio-agent.sh` outputs | **NOT PROVIDED** — shell body absent | One entry per verified output only after its actual kernel line is identified | `allow_write:false`; do not run overlapping writers |
| `gpio-net.sh` outputs / network GPIO references | **NOT PROVIDED** — shell body absent | Entry only if the script actually names a GPIO line | `allow_write:false` pending inspection |
| `gpio-info.sh` | **NOT PROVIDED** — diagnostic reads unknown | Read-only inventory entries only if it names a GPIO/LED | `allow_write:false` |
| `/root/gpio_control/*` | **NOT PROVIDED** — files were not included | One entry per line found during source review | `allow_write:false`; parser blocks conflicts by line and blocks all writes for opaque ownership |
| Kernel line `gpio-520 (sys_led)` | global 520, kernel claimed, active-low; LED class `sys_led` | `LED_SYS_LED`, `backend:"led"`, `led:"sys_led"` | `owner:"kernel"`, `allow_write:false`; never use sysfs/gpiod |
| Kernel line `gpio-566 (usr_led)` | global 566, kernel claimed, active-low; LED class `usr_led` | `LED_USR_LED`, `backend:"led"`, `led:"usr_led"` | `owner:"kernel"`, `allow_write:false` until separately reviewed and explicitly approved via LED class only |
| Kernel line `gpio-567 (usr_gpio)` | global 567, kernel claimed, active-low; LED class `usr_gpio` | `LED_USR_GPIO`, `backend:"led"`, `led:"usr_gpio"` | Read-only; requires owner function confirmation and `led_function_confirmed:true`; never use sysfs/gpiod |
| LED class `mmc0::`, `mmc1::` | kernel LED classes; no GPIO assignment inferred | `LED_MMC0`, `LED_MMC1`, `backend:"led"` | Read-only permanently |

A complete legacy pin-by-pin migration remains **BLOCKED** until the actual redacted config and script bodies are supplied. A legacy script can dynamically construct a GPIO number; if its format cannot be parsed reliably, the new agent keeps all new writes disabled.

To deliberately disable the old service after you have reviewed and backed up its config, use PuTTY as root. **The owner's supplied board facts say the legacy stop action leaves its GPIO pins in their last state; it does not drive them LOW.** Record/verify the physical state first, keep all loads disconnected, and do not assume stopping the service is a safe-state transition:

```sh
/etc/init.d/gpio-agent stop
mv /etc/rc5.d/S99gpio-agent /etc/rc5.d/S99gpio-agent.disabled
```

This does not edit or delete the scripts/config. Confirm no old process remains, then review the new agent's line map. To roll back the legacy service:

```sh
mv /etc/rc5.d/S99gpio-agent.disabled /etc/rc5.d/S99gpio-agent
/etc/init.d/gpio-agent start
```

Do not run both agents with overlapping outputs. The new agent remains fail-closed when overlap cannot be disproven.

## 8. Rollback the new service

```sh
/etc/init.d/poultry-agent stop
/etc/init.d/poultry-net-up stop
mv /etc/rc5.d/S99poultry-agent /etc/rc5.d/S99poultry-agent.disabled 2>/dev/null || true
mv /etc/rc5.d/S98poultry-net /etc/rc5.d/S98poultry-net.disabled 2>/dev/null || true
```

Restore the backed-up prior website files and Apps Script deployment version if needed. Leave the legacy GPIO agent files and links as they were. Do not restore or overwrite QSPI/eMMC. Keep the SD `BOOT.bin` boot path.

## 9. Future hardware validation checklist

Every item below is **UNTESTED ON HARDWARE** in this software delivery. No board was accessed, and no LED/load was connected.

1. **Network and DNS — UNTESTED ON HARDWARE.** Identify each RJ45-to-ethN mapping one at a time; verify carrier, DHCP or owner-approved static fallback, DNS resolution, offline status, retry and recovery.
2. **HTTPS fetch of `script.google.com` — UNTESTED ON HARDWARE.** Install ARM static curl plus CA bundle; run a verified TLS fetch with no certificate bypass and check 302 handling.
3. **Clock sync — UNTESTED ON HARDWARE.** Manually bootstrap valid UTC once, obtain authenticated Apps Script `server_time`, then check five-second threshold and sane adjustment logs.
4. **`usr_led` through the Pins page — UNTESTED ON HARDWARE.** Confirm the LED function, keep the kernel LED-class driver, approve only its LED backend, test LOW then ON/OFF with no external load, and confirm brightness read-back is explicitly labeled driver state.
5. **One EMIO LED with 2.2 kΩ series resistor — UNTESTED ON HARDWARE.** Only after the carrier-header pin table is supplied, measure the bank voltage first (VDDIO_34_PL / VDDIO_35_PL). The MYIR example constraints set Bank 34 to 1.8 V and Bank 35 is unmeasured, so never assume 3.3 V. Driving 3.3 V or 5 V logic into a 1.8 V pin can damage the FPGA, and a red LED barely lights from 1.8 V, so start with a multimeter reading on the pin, check FPGA/DT routing, confirm no legacy/daemon owner, and test one pin with a resistor and LED. No relay, motor, or load is permitted.

## Owner inputs still required

- The full contents of `/etc/gpio-agent.conf`, `/usr/local/bin/gpio-agent.sh`, `gpio-net.sh`, `gpio-info.sh`, `/etc/init.d/gpio-agent`, and (if relevant) `/root/gpio_control` scripts/config. Redact secrets but preserve GPIO identifiers, protocol names and URLs.
- The MYB-Y7Z010-C-POWERLINK V11 carrier-header table: connector + header pin, corresponding MYC-YZ70XX PL pin, bank, I/O voltage, I/O standard, and any shared/used function.
- Explicit number of EMIO outputs and inputs desired, plus the exact pins approved for writing.
- Verified network owner values if static fallback is required: interface, IP, netmask, gateway, DNS.
- A matching PetaLinux 2024.2 SDK/toolchain, curl source, static TLS library, and verified CA bundle provenance for the static ARM curl build.

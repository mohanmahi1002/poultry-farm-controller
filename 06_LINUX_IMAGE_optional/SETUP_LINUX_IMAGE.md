# 06_LINUX_IMAGE_optional: only if you need to rebuild the board's Linux

**You can skip this folder** if the Linux already on your board has: a network, `wget`/`curl` with HTTPS, a hardware watchdog, DS3231 RTC support, and shows your FPGA outputs as `/dev/uio*`.

You need it only if the FPGA design (folder 01) adds GPIO blocks that your current Linux image does not know about, because Linux needs a device-tree entry for them.

## What is here
`petalinux/`: config fragments, device-tree starter (`system-user.dtsi`), service scripts, `tools/check-todo.sh`, `README.md` (full notes).

## Facts
- Needs **PetaLinux with the same version as Vivado** (`../toolchain.env`) on a Linux host (Ubuntu, WSL2 or a VM).
- All hardware values here are placeholders (`TODO_FROM_XSA`, `TODO_USER`) and must come from your XSA and the MYIR schematic. Nothing here has been built or booted.
- `tools/check-todo.sh` looks at files in other folders and is meant to run from the full tree in `../07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/tools`.
- AMD has been replacing PetaLinux with the Yocto-based EDF flow from 2025.1 onward. For 2024.x this folder is still the right starter.
- Do not flash QSPI/eMMC until a JTAG/SD boot has passed. Keep backups.

## HTTPS client options for the supplied BusyBox image (2026-11 facts)

The current board facts say only BusyBox `wget` exists, it has no HTTPS support, and `ssl_client`, `curl`, and NTP tools are absent. The agent will therefore remain offline for Google until it has a TLS client. **Do not use `--no-check-certificate`, `-k`, `--insecure`, or any certificate-verification bypass.**

Preferred option, without rebuilding the image: use `03_BOARD/tools/build-static-curl-arm.sh` and `STATIC_CURL_BUILD.md` to build static ARM curl using the matching PetaLinux 2024.2 SDK and a static OpenSSL/mbedTLS library. Copy `curl` to `/usr/local/bin/curl` and a verified CA bundle to `/etc/ssl/certs/ca-certificates.crt` with WinSCP. Set `http_client` and `ca_bundle` in `/etc/poultry/agent.conf`. Cross-build status for the supplied host environment: **NOT RUN — no ARM toolchain/SDK was detected**.

Alternative rootfs rebuild only if the owner prefers it: in PetaLinux rootfs configuration, enable BusyBox `ssl_client` and verify BusyBox `wget` was built with HTTPS support, or add the full `curl` package and CA certificates package. Exact Kconfig symbols vary with the selected BusyBox/Yocto recipe; select through `petalinux-config -c rootfs` rather than copying unverified symbols. Confirm on the target with `busybox --list | grep ssl_client`, `wget --help`, `command -v curl`, `curl --version`, and a verified fetch of the deployed Apps Script URL. This route requires rebuilding and booting a new SD image; it is not needed for the preferred standalone curl copy.

## Clock bootstrap limitation

The board has no RTC. The first HTTPS request cannot obtain trusted Google `server_time` when the OS clock is outside certificate validity, because the HTTPS certificate check must succeed before the response is trusted. This is a bootstrap dependency, not something safely solved by bypassing TLS. Set a trusted UTC date once over PuTTY using `date -u -s 'YYYY-MM-DD HH:MM:SS'`, then start the agent. After a successful verified Apps Script reply, the agent uses its `server_time` epoch to correct the clock when it is more than five seconds away and within policy bounds. A TLS/certificate failure is logged as `clock/TLS error`; the agent may retry from a previously verified in-memory time anchor, otherwise it asks for manual bootstrap. No unauthenticated `rdate` result is trusted for clock setting.

## Network service

`03_BOARD/boot_services/net-up.sh` tries DHCP on eth0, eth1, then eth2, with bounded link waits and retry backoff. It falls back only to a static configuration explicitly supplied in `/etc/poultry/net-up.conf`. `DNS_SERVERS` defaults empty: it does not invent DNS addresses. DHCP-provided resolver data is retained; static networking needs owner-provided DNS values if name resolution is required. The service writes `/var/run/poultry/net.status` as `online iface=... mode=...` or `offline` and recovers without reboot.

To identify the external RJ45, test only one physical socket at a time with a known-good cable and upstream DHCP. Check link LEDs, `/sys/class/net/eth0/{carrier,operstate}` (and eth1/eth2), `dmesg` for YT8521/KSZ9031 link messages, and `ethtool -i ethN` if ethtool is installed. Record which connector changes `carrier` to 1 and obtains a DHCP lease. Do not assume eth0 is the external jack merely because it is the PS GEM; eth1/eth2 are PL Ethernet and the port-to-interface mapping must be observed.

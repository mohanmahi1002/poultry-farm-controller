# Poultry controller PetaLinux integration (Fix 9 consolidated entry point)

**Status: NOT BUILT / NOT BOOTED.** This folder collects the two historical Task 3 variants without deleting either one. It targets the shared `TOOL_VERSION=2024.2` in `../toolchain.env`.

## Safety rules

- Do not flash QSPI or eMMC until a JTAG/SD boot has passed every preflight check and backups have been verified.
- Do not invent AXI addresses, UIO names, PHY address/delays, QSPI/eMMC partitions, pin locations, PS preset values, UART routing, or RS485 baud/register facts.
- `system-user.dtsi`, `pins.xdc`, daemon real-mode config, and `io_map.json` intentionally retain TODO markers. `tools/check-todo.sh` must fail while any remain.
- The legacy `/etc/init.d/gpio-agent` must be stopped and disabled before the new controller starts. It must never run alongside `poultryd`.
- `poultryd` starts at S20. The cloud agent starts at S99 after daemon health is available.

## Version source

On the build host:

```sh
. ../toolchain.env
printf '%s\n' "$TOOL_VERSION"
source /opt/petalinux/settings.sh
petalinux --version
```

The Vivado build reads the same file. Change the value only after a coordinated build and regression retest.

## Expected target packages and kernel options

Required rootfs capabilities: BusyBox `wget` with `--header` and `--post-file`, OpenSSH or Dropbear, UIO, watchdog, DS3231 RTC support, I2C tools, `iproute2`, `ethtool`, `procps` (or BusyBox process tools), and SQLite only if the selected target sysroot includes its header/library. Keep serial console on `ttyPS0`. The HMI UART must be a separately confirmed port (never console).

New service artifacts to package after target cross-compilation: `poultryd`, `poultry-agent`, `hmi_bridge`, and `eth_ctrl`. The controlled runtime staging layout and BusyBox init scripts are in `recipes/` and `services/`; `tools/install-runtime.sh` refuses non-ARM targets and checks the old `gpio-agent` is stopped/disabled before installing. Do not copy host x86 binaries to the board. All secrets/configs in `/etc/poultryd` and `/etc/poultry` must be root-owned and mode 0600. `poultryd` starts at S20, ETH_CTRL S80, HMI S85, and agent S99 after daemon health is available.

## Required integration sequence

1. Generate XSA with Vivado 2024.2 only after the MYIR part, PS preset and full XDC are verified.
2. Create a PetaLinux project from that XSA. Copy the generated hardware description and fill `TODO_FROM_XSA` from the output of `petalinux-config --get-hw-description` and the XSA device-tree output.
3. Enable UIO/AXI GPIO, watchdog, DS3231/RTC and required user-space packages. Stage ARM binaries and use the documented `tools/install-runtime.sh` path; production BitBake recipes must be generated from the final 2024.2 PetaLinux project.
4. Run `tools/check-todo.sh`. It must pass before build/boot; it is expected to fail against this starter package today.
5. Build the image, boot from JTAG/SD only, inspect `/dev/uio*`, `/dev/watchdog*`, `/dev/rtc*`, GPIO readback, network and storage.
6. `tools/install-runtime.sh` stops/disables `gpio-agent`, installs the daemon and local services, checks daemon health through its init script, then starts `S99poultry-agent`. Review this script against the actual BusyBox init configuration before use.
7. Test with relay outputs disconnected first. Follow `docs/COMMISSIONING_GUIDE.md` before any actuator load is attached.

## Not provided because values are unknown

No concrete `system-user.dtsi` nodes, AXI addresses, PHY node, MTD/QSPI partitions, eMMC partition map, PS preset XML or RS485 baud/register definitions are supplied. They must come from the exact XSA and MYIR baseboard schematic. This package intentionally does not fabricate them.

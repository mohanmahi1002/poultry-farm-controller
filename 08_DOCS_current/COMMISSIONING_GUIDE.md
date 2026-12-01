# Poultry controller commissioning guide (owner copy)

**Status: preparation guide only. Do not connect live motors, contactors or heaters until a qualified electrical engineer has checked the wiring and the owner checklist is complete.** The software has simulator evidence; it is not a certified life-safety system.

## 1. First collect the board facts

Open PuTTY, connect to the board, and run these commands one at a time. Copy the output into `OWNER_REQUEST_LIST.md` or send it to the engineer. Missing commands are acceptable; do not install random packages to make them work.

```sh
python3 --version
```

```sh
gcc --version
```

```sh
ls /dev/tty*
```

```sh
df -h
```

```sh
free -m
```

```sh
uname -a
```

```sh
cat /etc/os-release
```

```sh
ls /dev/uio* /sys/class/gpio
```

```sh
busybox | head -3
```

```sh
wget --help 2>&1 | head -20
```

```sh
which curl sqlite3
```

```sh
ls -l /etc/poultry/agent.conf
```

The agent configuration must be owned by root and mode `600`. Do not paste real API keys or tokens into GitHub, email or public chat. Redact them from any output you share.

## 2. Hardware pin map — owner/electrical engineer must fill from schematic and XSA

No PL pin numbers, AXI addresses, UART routes, PHY address, register offsets or polarity are guessed in this package. Keep `TODO_USER` / `TODO_FROM_XSA` until a trusted source is attached.

| Signal | Contract bit / logical name | FPGA package pin | Carrier connector pin | Voltage / polarity | Source document + page | Verified by |
|---|---:|---|---|---|---|---|
| F01..F08 | bits 0..7 | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| ALARM_RELAY | bit 8 | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| BUZZER | bit 9 | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| PAD / HEATER / FEED | bits 10.. | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| EB / GEN contactors / GEN_START | see contract B | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| E-stop safety loop (`estop_ok`) | input port; normally-closed loop logical state | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| Independent failsafe indication (`alarm_force`) | output port | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| RS485 UART | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| HMI UART (not console) | device path from config | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| DS3231 I2C | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |
| Ethernet PHY | address from board/XSA | TODO_USER | TODO_USER | TODO_USER | TODO_USER | TODO_USER |

The exact bit assignments are defined in `docs/02_CANONICAL_SHARED_CONTRACT.md` and `code/3_DEVICE_board/A_vivado_fpga/task1_build_and_pins/rtl/poultry_failsafe.v`. A bit number is not a physical pin number.

## 3. Build / install outline

1. On the Windows PC, keep an untouched copy of this ZIP. Extract a working copy.
2. Fill hardware values only from the exact MYIR schematic, board revision and generated XSA.
3. Install matching Vivado, Vitis and PetaLinux **2024.1** tool versions, or deliberately change the shared `TOOL_VERSION` and rebuild all layers together.
4. Build the FPGA design only after the `pins.xdc`, PS preset and XSA checks are complete.
5. Build the PetaLinux image from that verified XSA. This repository does not contain a verified XSA or a completed boot image.
6. Cross-compile `poultryd`, `poultry-agent`, `hmi_bridge` and `eth_ctrl` for the actual board sysroot. Never copy PC/x86 binaries to the board.
7. On the board, copy the package into `/opt/poultry-package` using WinSCP. Keep secrets in separate files under `/etc/poultryd` with mode `600`.
8. Review `/etc/poultryd/daemon.json` and replace each hardware `TODO_USER`. Do not reuse example tokens.
9. Run the installer dry-run first:

```sh
cd /opt/poultry-package
```

```sh
./install.sh --dry-run --no-start
```

10. Run the preflight check from the extracted project directory:

```sh
./code/3_DEVICE_board/petalinux/tools/check-todo.sh
```

11. Install only after the preflight has no unresolved hardware TODO and the GPIO pin map has been independently reviewed. The installer must disable the old `gpio-agent`; never run two processes that write the same outputs.
12. Confirm `poultryd` health before starting the cloud agent. Boot order is daemon S20, local client services after the daemon, cloud agent S99.

## 4. Bench test ladder — outputs disconnected first

Do not skip a step. Use a qualified electrical engineer and an independent emergency stop. Do not connect a fan, motor, heater or contactor until all unloaded tests pass.

1. **Unloaded outputs:** disconnect every field relay/load. Power the board from a protected bench supply. Verify supply, console, storage and network only.
2. **Indicator lamps:** use isolated low-voltage lamps on each verified output, never a motor. Confirm output read-back matches commanded state.
3. **Sensor link:** connect one RS485 sensor through an isolated USB-RS485/approved transceiver. Use the vendor's register map, baud, parity and scaling. Check invalid/lost-sensor alarms.
4. **Fail-safe test:** after the FPGA bitstream and pin polarity have been independently verified, stop `poultryd` and measure that the approved fan/alarm pattern is active within 10 seconds. Verify EB/GEN outputs hold their last safe command; never infer that a software simulation proves this.
5. **Power interruption:** only after an electrical safety review, repeat controlled power-loss/restart checks (owner target: 50 cycles) and verify settings, counters and state recover. Keep an independent fan/thermostat safeguard in operation.
6. **Motors:** connect motors one by one with HOA switches in a safe position, guards fitted, overcurrent protection set, and a second person at the emergency stop.
7. **Generator dry run:** keep EB/GEN contactors physically disconnected. Verify sensing/transfer logic without energising the generator contactor. Do not test a board-driven engine stop until the wiring and OEM sequence are approved.

Record board revision, XSA hash, Vivado/PetaLinux version, relay polarity, sensor datasheet, test date, measured value and witness for each step.

## 5. Wiring and safety checklist

- Use appropriately rated opto-isolated relay/driver stages and verify active-high/active-low polarity with a meter.
- Fit flyback suppression on inductive DC coils and appropriately rated suppression on AC loads.
- Retain an independent mechanical thermostat and independent ventilation/fan path.
- Provide a hardwired, latching emergency stop that does not depend on Linux, the network or cloud.
- Provide a hardwired EB/GEN contactor interlock so both contactors cannot close together.
- Keep contactor fail-safe/hold behaviour aligned with the approved electrical schematic; software cannot prove contactor coil state.
- Use a suitably rated UPS and verify controlled shutdown and restart; keep a working RTC battery.
- Earth the enclosure, separate mains and signal wiring, use fuses/breakers and cable glands, and label every terminal.
- Keep guards and lock-out/tag-out procedures for fans, augers, pumps and other moving equipment.
- Never test safety logic with livestock depending on the controller as the only ventilation protection.

## 6. Current limits

The project is a research / engineering prototype until bench and farm acceptance testing is signed off. Vivado, PetaLinux, ARM, BusyBox, live Google Apps Script, physical I/O, generator interlocks and real SQLite target builds have not been verified in this environment. Read `AUDIT_FIX9.md` and `OWNER_REQUEST_LIST.md` before proceeding.

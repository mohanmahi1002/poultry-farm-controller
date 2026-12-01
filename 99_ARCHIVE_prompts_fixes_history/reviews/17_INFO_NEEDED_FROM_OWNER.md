# 17. Information only the owner can provide (nobody may guess these)

## Decisions
1. **Tool versions:** install Vivado/Vitis 2024.2 (matches PetaLinux 2024.2) or use PetaLinux 2024.1 with Vivado 2024.1? (D2)
2. **Contract approval:** accept `docs/02` as written, or list changes.
3. **Failsafe pattern:** how many fans (and which) must run if the controller dies? Should the PL alarm output also drive the buzzer? Which contactor state is the safe default (EB closed)?
4. **Settings on partial update:** merge (change one field) or full document with version? (recommended: full document + `base_version`)
5. **MANUAL defaults:** expiry 4 h (master) or 30 min (current storage default)? Is "hold" allowed for all roles?
6. **Old project features to keep:** Log/History/State tabs, IST AM/PM columns, `details.html` with 118 GPIO lines, read-back of outputs, `sys_led` issue.

## Facts to fill in (from the master prompt, section 16, and the hardware)
7. Generator: has its own AMF controller, or must the board start/stop the engine?
8. Feed chain: motors 2 and 3? Is the shed line chain, auger or pan? Which sensors exist (hopper HIGH/LOW, end-of-line pan, overload)?
9. Number of fans installed now (10? 13? 16?) and the relay boards (how many channels in total?). Need >= 27 outputs; do you want Modbus I/O modules?
10. Breed and **flock-day curves** (target temperature, humidity, light hours, feed meals) from the breeder guide.
11. Number of temperature/humidity sensors (one is a single point of failure).
12. Sump float switch: installed or not? Heater: installed or not? Phase preventer, e-stop wiring, mechanical thermostat?

## Files and data to provide
13. **Carrier-board connector pinout** (MYB-Y7Z010-C-POWERLINK V11 schematic / MYIR docs): which FPGA pins go to which connector pins; voltage levels; which PL UART is wired to the RS485 transceiver; I2C pins for DS3231.
14. **MYIR board files / reference design (preset)** for MYC-Y7Z020-V2 (DDR, MIO, clocks).
15. **Sensor datasheet** (SEN0438 type): slave id, baud, parity, function code, registers for temperature and humidity, scaling.
16. The **current working XSA / device tree** (or run `dtc -I fs /proc/device-tree` on the board) to copy PHY address, QSPI partitions, existing PL UartLite at `0x42C00000`.
17. **Discovery output** (phase 0), pasted from PuTTY, one per line: `python3 --version`, `gcc --version`, `ls /dev/tty*`, `df -h`, `free -m`, `uname -a`, `cat /etc/os-release`, `ls /dev/uio* /sys/class/gpio`, `busybox | head -3`, `wget --help 2>&1 | head -20`, `which curl sqlite3`.
18. From the board for the agent: `wget -S` redirect behaviour test, `ls -l /etc/poultry/agent.conf` (must be 0600).

## Google side
19. Apps Script project and Sheet (new, to avoid the old `code.gs` clash), the deployed web-app URL, which e-mail addresses receive alerts, consumer Gmail or Workspace (100 vs 1,500 recipients/day).
20. GitHub repo for the website (GitHub Pages) and for the board updater (`update.sh` source URL).

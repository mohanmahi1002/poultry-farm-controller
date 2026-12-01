# Task 3 – PetaLinux 2023.2 build, boot image, flashing and rollback

Board: MYIR MYC/MYD-Y7Z010/20-V2 (Zynq-7000, 512 MB DDR3, 16 MB QSPI, 4 GB eMMC, TF slot).

## What I could not do

- **I cannot run `petalinux-build`** (or any PetaLinux/Vivado command) here. Nothing in this folder has been built, booted or flashed. The device tree, config symbols and recipes are written from knowledge of PetaLinux 2023.2 and the supplied MYIR documents. Expect to fix small things (a renamed Kconfig symbol, a missing label) from the build log.
- The Shared Contract, the current board image and the `gpio-agent` script were not available. The signal names, `gpio-agent` contents, existing QSPI/eMMC layout and U-Boot environment are therefore **not known**; step 0 collects them.
- Every hardware address is left as `TODO_FROM_XSA` (the device tree refers to nodes by label and hard-codes none). Flash/partition offsets are `TODO_FROM_EXISTING_SETUP` because they come from the current board, not the XSA.

## Files

| File | Install to (inside the PetaLinux project) |
|---|---|
| `system-user.dtsi` | `project-spec/meta-user/recipes-bsp/device-tree/files/system-user.dtsi` |
| `kernel/user_failsafe.cfg` | `project-spec/meta-user/recipes-kernel/linux/linux-xlnx/user_failsafe.cfg` |
| `recipes-kernel/linux/linux-xlnx_%.bbappend` | `project-spec/meta-user/recipes-kernel/linux/linux-xlnx_%.bbappend` |
| `rootfs/user-rootfsconfig` | append to `project-spec/meta-user/conf/user-rootfsconfig` |
| `rootfs/rootfs_config.fragment` | append to `project-spec/configs/rootfs_config` |
| `recipes-apps/gpio-agent/` | `project-spec/meta-user/recipes-apps/gpio-agent/` (add the real script to `files/`) |

## Things that will bite (read before building)

1. **Console.** Task 1 enables UART1 on MIO48/49 (the board's debug UART per the pin map) **and** UART0 on EMIO. By default `serial0`/`ttyPS0` would be UART0, which is not wired to the debug connector. `system-user.dtsi` forces `serial0 = &uart1`. Also set the primary stdin/stdout to `ps7_uart_1` in `petalinux-config` (step 3). Check `cat /proc/cmdline` and the first boot messages.
2. **Kernel jump 4.14 → 6.1.** The current image runs MYIR's Linux 4.14. Drivers MYIR patched in (HDMI, touch, ADC, CAN, LCD) are not part of this image; only what the fragments enable exists.
3. **GPIO numbers change.** sysfs GPIO numbers are not stable across kernels or designs, and the relay/input GPIOs are now the AXI GPIO blocks from Task 1. A hard-coded number in `gpio-agent` will point at the wrong pin. Find the base by controller address (`TODO_FROM_XSA` = the base address from Task 1's `axi_address_map.csv`):
   ```sh
   # prints e.g. "gpiochip<N>" for the controller whose label contains the address
   grep -l "TODO_FROM_XSA" /sys/class/gpio/gpiochip*/label
   cat /sys/class/gpio/gpiochip<N>/base /sys/class/gpio/gpiochip<N>/ngpio
   ```
   and compute `base + line`. Line names are in the device tree (`relay_00`…, `din_00`…, `heartbeat`, `failsafe_active`); `gpioinfo` (libgpiod) shows them. `gpio-agent` must be reviewed against the contract's signal list.
4. **Ethernet PHY.** The module uses a YT8521SH. The `MOTORCOMM_PHY` driver exists only in newer kernels; check it is present in your 6.1 tree (`petalinux-config -c kernel`, search `MOTORCOMM`). If not, eth0 may still link with the generic PHY driver, but RGMII delays then depend on the PHY straps. The PHY address (guessed `0`), `phy-mode`, and MIO7 reset handling in the dtsi are unverified.
5. **Heartbeat.** The PL failsafe (Task 2) puts the board in failsafe (alarm ON, fans F01–F08 ON, everything else OFF) until Linux toggles the `heartbeat` GPIO line at least every 2 s. Something must do this after boot; if `gpio-agent` does not, add a service. Until then every boot sits in failsafe. Test with loads disconnected.
6. **Watchdog interplay.** With `watchdog-init` enabled, a Linux hang resets the PS; the PL then also sees a reset and starts in failsafe. Confirm that is the behaviour you want.
7. **Linux host.** PetaLinux runs on Linux (Ubuntu 22.04 or a supported WSL2 distro for 2023.2). With WSL2 keep the project in the Linux filesystem (`~`), not under `/mnt/c`. The Vivado steps from Tasks 1/2 stay on Windows; copy the `.xsa` over.

## 0. Inventory of the existing board (do this first, keep the output)

On the **current, working** board (serial console or ssh):

```sh
mkdir -p /tmp/inv && cd /tmp/inv
uname -a                        > uname.txt
cat /proc/cmdline               > cmdline.txt
cat /proc/mtd                   > mtd.txt            # QSPI partition table (names, sizes)
fdisk -l /dev/mmcblk1           > emmc-partitions.txt
mount                           > mounts.txt
cat /etc/network/interfaces     > interfaces.txt     # eth0 DHCP config (or the systemd-networkd/udhcpc equivalent)
cat /etc/fstab                  > fstab.txt
ls -la /etc/init.d /etc/rc*.d   > init.txt 2>&1
find / -name '*gpio-agent*' 2>/dev/null > gpio-agent-paths.txt
cp <path from gpio-agent-paths.txt> .       # the script itself
ls /sys/class/gpio              > gpio-sysfs.txt
```
At the U-Boot prompt (interrupt autoboot over the debug UART at 115200):
```
printenv > uboot-env.txt     # copy from the terminal log
mmc list ; mmc part
```
Copy `/tmp/inv` off the board (`scp -r`). You need: the kernel/DTB location (QSPI or the FAT partition `/dev/mmcblk1p1`), the QSPI layout, and `gpio-agent`.

Mapping assumed by this guide (**confirm with the inventory**): QSPI holds `BOOT.BIN` (FSBL + bitstream + U-Boot) and optionally the U-Boot environment; the kernel and DTB are on the first eMMC partition (FAT); rootfs is `ext4` on `/dev/mmcblk1p2`. `mmcblk1` for the eMMC is consistent with Task 1 (TF on SD0 = `mmcblk0`, eMMC on SD1 = `mmcblk1`).

## 1. Create the project

```sh
source /opt/petalinux/2023.2/settings.sh        # TODO_USER: your install path
cd ~
petalinux-create -t project --template zynq -n fsctrl
cd fsctrl
```

## 2. Import the hardware (XSA from Tasks 1 + 2)

Task 2's failsafe is inside the Task 1 design, so one XSA covers both.

```sh
mkdir -p ~/xsa && cp /path/to/failsafe_ctrl.xsa ~/xsa/      # build/out/failsafe_ctrl.xsa from Task 1
petalinux-config --get-hw-description=~/xsa
```

## 3. Menuconfig settings (the config UI opens after step 2)

Menu paths in 2023.2; symbol names may differ slightly.

- **Subsystem AUTO Hardware Settings → Serial Settings → Primary stdin/stdout** = `ps7_uart_1`.
- **Subsystem AUTO Hardware Settings → Ethernet Settings → Primary Ethernet** = `ps7_ethernet_0`; leave "Obtain IP address automatically" **enabled** (DHCP on eth0).
- **Subsystem AUTO Hardware Settings → SD/SDIO Settings → Primary SD/SDIO** = `ps7_sd_1` (eMMC).
- **Subsystem AUTO Hardware Settings → Flash Settings**: make the partition table match `mtd.txt` from step 0 (names, sizes: `TODO_FROM_EXISTING_SETUP`). Do not change the layout.
- **Image Packaging Configuration → Root filesystem type** = `EXT4 (SD/eMMC/QSPI/SATA/USB)`; **Device node of SD device** = `/dev/mmcblk1p2`; keep bootargs auto-generated (the result should contain `console=ttyPS0,115200 ... root=/dev/mmcblk1p2 rw rootwait`).
- **Image Packaging Configuration → Image storage media**: choose the same medium as the existing setup (from step 0: eMMC FAT partition, `ps7_sd_1`, or QSPI).
- **Firmware Version Configuration → Host name**: `TODO_USER`.

Then install the files from the table above and register the kernel fragment:

```sh
cp ~/delivery/petalinux/system-user.dtsi \
   project-spec/meta-user/recipes-bsp/device-tree/files/system-user.dtsi
mkdir -p project-spec/meta-user/recipes-kernel/linux/linux-xlnx
cp ~/delivery/petalinux/kernel/user_failsafe.cfg project-spec/meta-user/recipes-kernel/linux/linux-xlnx/
cp ~/delivery/petalinux/recipes-kernel/linux/linux-xlnx_%.bbappend project-spec/meta-user/recipes-kernel/linux/
cat ~/delivery/petalinux/rootfs/user-rootfsconfig   >> project-spec/meta-user/conf/user-rootfsconfig
cat ~/delivery/petalinux/rootfs/rootfs_config.fragment >> project-spec/configs/rootfs_config
cp -r ~/delivery/petalinux/recipes-apps project-spec/meta-user/
cp /tmp/inv/gpio-agent project-spec/meta-user/recipes-apps/gpio-agent/files/gpio-agent   # from step 0
```
(the `device-tree.bbappend` that loads `system-user.dtsi` is created by `petalinux-create`).

Check what the menus actually contain, and fix absent symbols:

```sh
petalinux-config -c kernel     # confirm UIO, GPIO_SYSFS, CADENCE_WATCHDOG, RTC_DRV_DS1307, MOTORCOMM_PHY ...
petalinux-config -c rootfs     # confirm dropbear, sqlite3, ntp, mtd-utils, gpio-agent (libmodbus optional)
```

## 4. Build

```sh
petalinux-build
```

Look for `images/linux/`: `zynq_fsbl.elf`, `u-boot.elf`, `system.bit`, `image.ub`, `boot.scr`, `system.dtb`, `rootfs.tar.gz`, `rootfs.ext4`. Check the generated device tree for the real addresses and labels: `components/plnx_workspace/device-tree/device-tree/pl.dtsi` (all `TODO_FROM_XSA` values live there) and confirm the labels used by `system-user.dtsi` exist (`axi_gpio_out`, `axi_gpio_in`, `axi_gpio_hb`, `uart_rs485`, `uart0`, `uart1`, `i2c0`, `gem0`, `sdhci0/1`, `qspi`, `watchdog0`, `gpio0`). A missing label shows as a `dtc` error ("Label or path ... not found").

## 5. Package BOOT.BIN

```sh
petalinux-package --boot --format BIN \
    --fsbl images/linux/zynq_fsbl.elf \
    --fpga images/linux/system.bit \
    --u-boot --force
ls -l images/linux/BOOT.BIN
```

## 6. Phase A – test from a TF card (nothing on the board is changed)

Boot mode jumpers select SD; QSPI and eMMC stay untouched, so this is risk-free for the current system. Per Note 1 in the MYIR pin map (low-resolution image, confirm on the board's "Boot setting switch"): JP1/JP2 logic levels select QSPI (default), JTAG, SD card. Boot-mode levels: `TODO_USER` (read from the baseboard silkscreen/schematic).

```sh
lsblk                                  # identify the card, e.g. /dev/sdX - DOUBLE CHECK
sudo parted /dev/sdX --script mklabel msdos \
     mkpart primary fat32 1MiB 513MiB mkpart primary ext4 513MiB 100% set 1 boot on
sudo mkfs.vfat -F32 -n BOOT /dev/sdX1
sudo mkfs.ext4 -L rootfs /dev/sdX2
sudo mount /dev/sdX1 /mnt && sudo cp images/linux/{BOOT.BIN,image.ub,boot.scr} /mnt && sudo umount /mnt
sudo mount /dev/sdX2 /mnt && sudo tar xzf images/linux/rootfs.tar.gz -C /mnt && sudo umount /mnt
```
For this test the card root is `mmcblk0p2`, not `mmcblk1p2`: stop at the U-Boot prompt and `setenv bootargs ... root=/dev/mmcblk0p2 rw rootwait` (or boot once and pass `root=` via U-Boot env), then `boot`. Verify:

- console on the debug UART; `ip a` shows eth0 with a DHCP address
- `dmesg | grep -iE "gpio|uart|rtc|watchdog|mdio|phy"`; `cat /proc/mtd`; `ls /dev/rtc0 /dev/watchdog /dev/ttyS2`
- `hwclock -r` (DS3231), `i2cdetect -y 0` shows `68`
- `gpioinfo` shows the named lines; toggle `heartbeat` and watch `failsafe_active` (line 1 of the `axi_gpio_hb` chip) follow the 10 s timeout (loads disconnected)
- RS485: `stty -F /dev/ttyS2 ...`; loopback with a second adapter
- `gpio-agent` starts at boot and drives the right lines after remapping (see "Things that will bite" #3)

Do not continue until all of these pass.

## 7. Phase B – back up everything (mandatory)

Boot the **old** system (QSPI mode, old image), or the SD-booted test system with eMMC unmounted, and make backups, then store them off the board with checksums.

```sh
# QSPI: dump every partition from the running system
for m in /dev/mtd[0-9]; do cat $m > /tmp/qspi_$(basename $m).bin; done
# eMMC: boot partition (FAT) and rootfs
dd if=/dev/mmcblk1p1 bs=4M | gzip > /tmp/emmc_p1.img.gz
dd if=/dev/mmcblk1p2 bs=4M | gzip > /tmp/emmc_p2.img.gz
# partition table
sfdisk -d /dev/mmcblk1 > /tmp/emmc_ptable.txt
sha256sum /tmp/qspi_*.bin /tmp/emmc_* > /tmp/SHA256SUMS
# copy off the board
scp /tmp/qspi_*.bin /tmp/emmc_* /tmp/SHA256SUMS user@pc:/backup/board-$(date +%F)/
```
Also keep the whole `/tmp/inv`, the original MYIR image, and a TF card with a known-good original SD image if you have one. Verify the copy (`sha256sum -c SHA256SUMS`) before moving on.

## 8. Phase C – eMMC: boot files and rootfs (still booted from the TF card)

```sh
mkdir -p /mnt/emmc1 && mount /dev/mmcblk1p1 /mnt/emmc1
# keep the old files:
cd /mnt/emmc1 && for f in image.ub boot.scr uImage devicetree.dtb system.dtb; do [ -f $f ] && cp -a $f $f.old; done
cp /path/to/images/linux/image.ub /path/to/images/linux/boot.scr /mnt/emmc1/
sync && umount /mnt/emmc1

# rootfs: back up (step 7 done), keep config you need, then replace
mkdir -p /mnt/oldroot && mount /dev/mmcblk1p2 /mnt/oldroot
cp -a /mnt/oldroot/etc/network/interfaces /tmp/inv/        # and any app data/config you need
umount /mnt/oldroot
mkfs.ext4 -F -L rootfs /dev/mmcblk1p2
mount /dev/mmcblk1p2 /mnt/oldroot
tar xzf /path/to/rootfs.tar.gz -C /mnt/oldroot             # rootfs.tar.gz from images/linux
# re-apply anything from the old rootfs you need (app data, SQLite files, keys) here
sync && umount /mnt/oldroot
```
Names of the boot files depend on how the existing U-Boot loads the kernel (from `printenv`, step 0): `TODO_FROM_EXISTING_SETUP`.

## 9. Phase D – QSPI (BOOT.BIN)

Only after Phase A and C pass. Three ways; Linux `flashcp` is preferred (verifies after write).

```sh
# (a) from Linux on the board (partition name/number from /proc/mtd: TODO_FROM_EXISTING_SETUP)
scp user@pc:/path/BOOT.BIN /tmp/
flashcp -v /tmp/BOOT.BIN /dev/mtdN

# (b) from U-Boot
#   load BOOT.BIN into RAM (tftp/fatload), then:
#   sf probe 0 0 0
#   sf erase TODO_FROM_EXISTING_SETUP ${filesize}
#   sf write ${fileaddr} TODO_FROM_EXISTING_SETUP ${filesize}

# (c) from the PC over JTAG (Vivado/Vitis tools, hw_server running)
program_flash -f BOOT.BIN -offset 0 -flash_type qspi-x4-single \
    -fsbl images/linux/zynq_fsbl.elf -cable type xilinx_tcf url TCP:127.0.0.1:3121
```
Do not touch partitions that hold the U-Boot environment unless step 0 shows the new U-Boot uses the same location. Power-cycle with boot mode = QSPI and verify the full list from step 6 again.

## 10. Rollback plan (the board cannot be bricked if you follow this order)

The Zynq BootROM and the SD/JTAG boot modes cannot be erased, so the board is always recoverable as long as you can change the boot-mode jumpers.

| Stage | If it fails | Recovery |
|---|---|---|
| A (TF card test) | anything | Remove the card, set boot mode back to QSPI. The board is unchanged. |
| C (eMMC files) | no boot / kernel panic | Boot from the TF card (SD mode); restore `*.old` files in `mmcblk1p1`, or `zcat emmc_p1.img.gz \| dd of=/dev/mmcblk1p1 bs=4M`. |
| C (rootfs) | rootfs broken | Boot from the TF card; `zcat emmc_p2.img.gz \| dd of=/dev/mmcblk1p2 bs=4M; sync`. |
| D (QSPI) | no output at all on the debug UART | Set boot mode to SD (or JTAG), boot the TF card with the known-good BOOT.BIN, then `flashcp -v qspi_mtdN.bin /dev/mtdN` for each backed-up partition (or `program_flash` over JTAG with the saved dump). |
| Any | wrong behaviour of outputs | Power down loads first; until a stable heartbeat arrives the PL failsafe (Task 2) holds its safe pattern (alarm ON, fans F01–F08 ON, all else OFF). |

Keep these until the new image has run stably for the period you choose: the three `.old` boot files, `emmc_p1/p2.img.gz`, `qspi_mtd*.bin`, `SHA256SUMS`, the original `BOOT.BIN`, and a known-good TF card. Never flash QSPI and rewrite the eMMC in the same session.

## 11. Verification summary (what still needs your hardware)

Not verified by me: that the project builds; the label names in the generated device tree; PHY driver and PHY address; RGMII delay mode; eMMC on SD1/MIO10-15; I2C0/UART0 EMIO pin assignment; the RS485 transceiver DE/RE behaviour with `rs485-rts-delay`; `gpio-agent` compatibility; U-Boot environment and boot-file names of the existing setup; boot-jumper positions; and everything in step 6.

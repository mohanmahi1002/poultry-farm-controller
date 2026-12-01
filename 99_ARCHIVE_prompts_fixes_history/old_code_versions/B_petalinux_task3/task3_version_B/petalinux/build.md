# Task 3: PetaLinux build, boot image, flash, rollback

**Status: NOT BUILT, NOT BOOTED.** I cannot run `petalinux-build` (or any PetaLinux/Vivado/JTAG tool),
and I did not receive the Shared Contract or the XSA from Tasks 1 and 2. Everything here is
unverified. Every PL address is `TODO_FROM_XSA`. Assumed: Zynq-7000, PetaLinux 2023.x/2024.x
(`petalinux-*` syntax is stable across those; confirm against your installed version).

Variables used below:
```sh
export XSA=/path/to/system_wrapper.xsa     # TODO_FROM_XSA: output of Tasks 1+2
export PROJ=$HOME/plnx/plc-board
export BSP_OR_TEMPLATE=zynq                # zynqMP for UltraScale+
```

## 0. Rules that protect the board
1. Never write QSPI or eMMC before the image has booted from JTAG (or SD) and passed section 5.
2. Back up QSPI and eMMC p2 first (section 6). Verify the backups (checksums) before continuing.
3. The existing rootfs (`/dev/mmcblk1p2`) is not overwritten in place. The new rootfs goes to a spare partition.
4. Kernel drivers are built-in (`=y`), so the old rootfs works with the new kernel without `/lib/modules`.

## 1. Create and configure
```sh
source /opt/petalinux/settings.sh          # TODO: your install path
petalinux-create --type project --template $BSP_OR_TEMPLATE --name $(basename $PROJ) --force -p $(dirname $PROJ) 2>/dev/null \
  || petalinux-create -t project -n $(basename $PROJ) --template $BSP_OR_TEMPLATE
cd $PROJ
petalinux-config --get-hw-description=$(dirname $XSA)   # menu opens: apply config.fragment values, save, exit
```
Apply `config.fragment` in the menu (bootargs not auto, ext4 rootfs, `/dev/mmcblk1p2`, eth0 DHCP, console on the PS UART).

## 2. Install the customisations
```sh
SRC=/path/to/this/petalinux
cp $SRC/system-user.dtsi \
   project-spec/meta-user/recipes-bsp/device-tree/files/system-user.dtsi
mkdir -p project-spec/meta-user/recipes-kernel/linux/linux-xlnx
cp $SRC/project-spec/meta-user/recipes-kernel/linux/linux-xlnx/user.cfg \
   project-spec/meta-user/recipes-kernel/linux/linux-xlnx/
cp $SRC/project-spec/meta-user/recipes-kernel/linux/linux-xlnx_%.bbappend \
   project-spec/meta-user/recipes-kernel/linux/
cat $SRC/project-spec/meta-user/conf/user-rootfsconfig >> project-spec/meta-user/conf/user-rootfsconfig
# check that system-user.dtsi is listed in recipes-bsp/device-tree/device-tree.bbappend (SRC_URI)
```
Fill in every `TODO_FROM_XSA` using
`components/plnx_workspace/device-tree/device-tree/pl.dtsi` and the Vivado address editor, then:
```sh
sh $SRC/tools/check-todo.sh                       # must print OK
petalinux-config -c rootfs                        # enable the packages from rootfs.fragment (User Packages)
petalinux-config -c kernel                        # optional: spot-check UIO, GPIO_SYSFS, CADENCE_WATCHDOG, RTC_DRV_DS1307
```
`libmodbus` is optional. If `bitbake` says no recipe, remove it from `user-rootfsconfig`.

## 3. Build and package
```sh
petalinux-build
petalinux-package --boot --format BIN \
   --fsbl images/linux/zynq_fsbl.elf \
   --fpga images/linux/system.bit \
   --u-boot images/linux/u-boot.elf \
   --force -o images/linux/BOOT.BIN
ls -l images/linux/{BOOT.BIN,image.ub,boot.scr,rootfs.tar.gz,system.dtb}
sha256sum images/linux/* > images/linux/SHA256SUMS
```
For ZynqMP, use `--pmufw`, `--atf` and `--u-boot` as in `petalinux-package --boot --help`.
Expected failure points: unresolved labels in the dtsi (dtc error), missing recipe names, PL address mismatch.

## 4. Pre-flight test, writes nothing to flash (JTAG)
Board in JTAG boot mode (TODO: jumper/switch per your board):
```sh
petalinux-boot --jtag --kernel --fpga --bitstream images/linux/system.bit
```
The kernel boots with the bootargs from the dtsi, so it mounts the **existing** `/dev/mmcblk1p2` and `gpio-agent`
comes up as before. This tests everything except QSPI.

## 5. Acceptance checks (on the booted board)
```sh
dmesg | grep -iE 'ttyPS0|uio|xilinx-gpio|cdns-wdt|ds3231|rtc'
ls /dev/uio* /sys/class/gpio /dev/watchdog* /dev/rtc0
hwclock -r; i2cdetect -y -r TODO_FROM_XSA_BUS    # expect 0x68 (or UU)
ip -4 addr show eth0                              # DHCP lease
ps | grep gpio-agent                              # existing service still runs
ls /dev/mmcblk1p2 && mount | grep ' / '           # root is still p2
```
Any failure: stop. Nothing has been flashed, so just power-cycle back to the old QSPI image.

## 6. Backups (do before any write)
From the running OLD system (before section 4, or after reboot to it):
```sh
cat /proc/mtd                                     # record partitions (offsets below come from here)
mkdir -p /mnt/usb/backup && cd /mnt/usb/backup    # USB/NFS, never the same eMMC
for m in /dev/mtd[0-9]; do dd if=$m of=$(basename $m).bin bs=64k; done
# full-flash image too (TODO_FROM_XSA: QSPI size, e.g. 16M):
dd if=/dev/mtdblock0 of=qspi-full.bin bs=64k 2>/dev/null || true
tar --numeric-owner -cpzf emmc-p2-rootfs.tgz --one-file-system -C / .
sfdisk -d /dev/mmcblk1 > mmcblk1-partition-table.txt
fw_printenv > uboot-env.txt 2>/dev/null || true
sha256sum * > SHA256SUMS
```
Copy the backup folder off the board. Verify `sha256sum -c SHA256SUMS` on the PC.

## 7. Flash QSPI
Offsets come from the existing `cat /proc/mtd`, not from the XSA, but are kept as the requested token:
BOOT.BIN offset `TODO_FROM_XSA`, kernel/image.ub offset `TODO_FROM_XSA`, DTB offset `TODO_FROM_XSA`.

**A. From Linux (preferred, no JTAG needed):**
```sh
flashcp -v BOOT.BIN /dev/mtdTODO_FROM_XSA        # BOOT.BIN partition
flashcp -v image.ub /dev/mtdTODO_FROM_XSA         # only if the kernel lives in QSPI
```
**B. From the PC via Vivado/XSCT (works even when the board will not boot):**
```sh
program_flash -f images/linux/BOOT.BIN -offset 0x0 \
  -flash_type qspi-x4-single -fsbl images/linux/zynq_fsbl.elf -url tcp:localhost:3121
program_flash -f images/linux/image.ub -offset TODO_FROM_XSA \
  -flash_type qspi-x4-single -fsbl images/linux/zynq_fsbl.elf -url tcp:localhost:3121 -verify
```
Boot mode must be QSPI at reset.

## 8. eMMC rootfs: staged, never in place
The new rootfs goes to a **spare partition** (assumed `/dev/mmcblk1p3`, TODO: create it; if the card has no free
space, do not shrink p2 on the production board, and use section 8B).

**8A. Spare partition (recommended)**
```sh
mkfs.ext4 -L rootfs_new /dev/mmcblk1p3
mkdir -p /mnt/new /mnt/old && mount /dev/mmcblk1p3 /mnt/new && mount /dev/mmcblk1p2 /mnt/old
tar -xpf rootfs.tar.gz -C /mnt/new
# carry over the preserved setup (paths: TODO confirm on the board)
cp -a /mnt/old/etc/init.d/gpio-agent        /mnt/new/etc/init.d/
cp -a /mnt/old/etc/rc*.d/*gpio-agent*       /mnt/new/etc/   # keep symlinks in the matching rcN.d dirs
cp -a /mnt/old/etc/network/interfaces       /mnt/new/etc/network/interfaces   # eth0 DHCP
cp -a /mnt/old/usr/local/bin/gpio-agent*    /mnt/new/usr/local/bin/ 2>/dev/null   # TODO: real binary path
sync; umount /mnt/new /mnt/old
```
Test boot with `root=/dev/mmcblk1p3` (U-Boot: `setenv bootargs ...; boot`, one-time, not saved). Once section 5 passes,
change the saved bootargs. `p2` stays untouched as the rollback target.

**8B. No spare partition.** Keep p2 and the old userland, and add only what is missing (does not overwrite existing files):
```sh
mount /dev/mmcblk1p2 /mnt/old
tar --keep-old-files -xpf rootfs.tar.gz -C /mnt/old 2>/dev/null
```
Risk: mixed library versions. Prefer 8A. The p2 tarball from section 6 is the way back.

## 9. Rollback plan (ordered, cheapest first)
| Symptom | Action |
|---|---|
| New kernel misbehaves, flash untouched | Power-cycle. Old QSPI image boots. |
| New rootfs (p3) broken | At the U-Boot prompt, `setenv bootargs ... root=/dev/mmcblk1p2 ...; boot`, then `saveenv`. p2 was never modified. |
| New BOOT.BIN/image.ub in QSPI hangs | Set boot mode to JTAG or SD (board switch, TODO), then restore:<br>`program_flash -f qspi-full.bin -offset 0x0 -flash_type qspi-x4-single -fsbl <fsbl.elf> -url tcp:localhost:3121 -verify`<br>or from a running Linux: `flash_erase /dev/mtdN 0 0 && flashcp -v mtdN.bin /dev/mtdN` |
| 8B overlay broke p2 | Boot from SD/JTAG, then `mkfs.ext4 /dev/mmcblk1p2 && tar -xpzf emmc-p2-rootfs.tgz -C /mnt/p2`, and restore the partition table with `sfdisk /dev/mmcblk1 < mmcblk1-partition-table.txt` only if it changed. |
| Everything dead | JTAG/SD boot mode is independent of QSPI contents, so the board is recoverable as long as the boot-mode switch works. **Confirm this switch exists on your board before step 7.** |
Never run step 7 without: backup verified, JTAG/SD recovery path confirmed, power not interruptible during flash.

## 10. Open items (need the Shared Contract / XSA)
- All `TODO_FROM_XSA` values; PS UART instance; PS I2C vs AXI IIC; UART Lite vs 16550.
- Existing QSPI layout and where the kernel boots from today (QSPI vs eMMC `/boot`).
- Real path of `gpio-agent` and its rc link; spare eMMC partition availability.
- The Shared Contract's names (labels, GPIO line names, UIO names): I used generic ones.

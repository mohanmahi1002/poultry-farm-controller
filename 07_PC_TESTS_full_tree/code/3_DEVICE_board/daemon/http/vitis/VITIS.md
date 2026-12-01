# Building poultryd with Vitis (Zynq-7000, Linux)

**Version note (Fix 9).** The shared `TOOL_VERSION` is **2024.2** in `code/3_DEVICE_board/toolchain.env`. These steps describe the Vitis Unified IDE, but the GUI workflow has NOT been executed here. Menu names must be checked in the installed 2024.2 release. Do not mix 2023.x Vivado/PetaLinux with this 2024.2 project.

**Reproducibility rule.** The Makefile (`daemon/Makefile`) is the reference
build. The IDE project must produce the same binary, named **`poultryd`**
(the IDE may append `.elf`; always install it as `poultryd`).

## 1. Create the platform from the XSA

Inputs you need before you start:

| File | From |
|---|---|
| `design.xsa` (exported from Vivado with the bitstream) | Vivado |
| `zynq_fsbl.elf` | PetaLinux `images/linux/` (or Vitis-generated FSBL) |
| `u-boot.elf`, `system.dtb`, `boot.scr` | PetaLinux `images/linux/` |
| `image.ub` (or `Image`/`uImage` + rootfs) | PetaLinux `images/linux/` |
| `boot.bif` | write one, or use the PetaLinux `BOOT.BIN` recipe |
| **sysroot** | PetaLinux: `petalinux-build --sdk`, then `./images/linux/sdk.sh -d ~/petalinux-sdk -y`; target sysroot = `~/petalinux-sdk/sysroots/cortexa9t2hf-neon-xilinx-linux-gnueabi` |

Steps:

1. `File > New Component > Platform`. Name it `poultry_plat`. Flow: *Hardware Design*, pick `design.xsa`.
2. Operating system: `linux`, processor `ps7_cortexa9_0` (verify name).
3. In the platform settings fill the Linux domain fields: BIF file, boot directory (FSBL/U-Boot/DTB/boot.scr), Linux image (`image.ub`), and **Sysroot** directory (the path above).
4. Build the platform. Success = no errors and a `.xpfm` under `<workspace>/poultry_plat/export/`.

## 2. Check the toolchain and sysroot

```
arm-linux-gnueabihf-gcc -v
echo '#include <stdio.h>
int main(void){puts("hello");return 0;}' > hello.c
arm-linux-gnueabihf-gcc --sysroot=$SYSROOT -o hello hello.c
file hello
```
Expected: `ELF 32-bit LSB ... ARM, EABI5 ... interpreter /lib/ld-linux-armhf.so.3`.
If it says `soft-float` or another interpreter, the ABI does not match the
board (see errors below). On the board: `ls /lib/ld-linux-armhf.so.3`.

Where the compiler lives (verify on your install): Vitis ships
`<Vitis>/gnu/aarch32/lin/gcc-arm-linux-gnueabi/bin/arm-linux-gnueabihf-gcc`;
the PetaLinux SDK ships `.../sysroots/x86_64-petalinux-linux/usr/bin/arm-xilinx-linux-gnueabi/arm-xilinx-linux-gnueabi-gcc`.
Either works: pass it to make with `CROSS=<prefix>-`.

Is sqlite available? It is only needed if the daemon was configured for it:
```
ls $SYSROOT/usr/include/sqlite3.h $SYSROOT/usr/lib/libsqlite3.so*
```
Both must exist (the Makefile probes by compiling and linking a test program).
If missing, add `sqlite` to the PetaLinux rootfs (`petalinux-config -c rootfs`) and rebuild the SDK, or build without it (`make SQLITE=no`).

## 3. Create the Linux application

1. `File > New Component > Application`, platform `poultry_plat`, domain `linux`, template *Empty Application (C)*. **Component name: `poultryd`.**
2. Add the sources as links, not copies, so the Makefile and IDE share one tree: `daemon/core/*.c`, `daemon/hal/*.c` (except `hal_test.c`), `daemon/main/*.c` (except `http_stub.c`). Add the three folders as include paths.
3. Compiler flags: `-std=c11 -Wall -Wextra -Werror -O2 -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -DPOULTRYD_VERSION="dev"`; add `-DHAVE_SQLITE3` only if sqlite was found.
4. Libraries: `-lrt -lm` (and `-lsqlite3` only with the define above).

In the Unified IDE these settings live in the component's `UserConfig.cmake`
(variables such as `USER_COMPILE_SOURCES`, `USER_INCLUDE_DIRECTORIES`,
`USER_COMPILE_DEFINITIONS`, `USER_COMPILE_OPTIONS`, `USER_LINK_LIBRARIES`;
verify the names in the file the IDE generated for you).

## 4. Build, copy, run

1. Build the component. The ELF is under the component's build folder (`<workspace>/poultryd/build/`, verify), named `poultryd` or `poultryd.elf`.
2. Copy and rename: `scp poultryd.elf root@<board-ip>:/usr/local/bin/poultryd` (or use `make` and `scp build/arm/poultryd ...`).
3. On the board: `chmod +x /usr/local/bin/poultryd && poultryd --selftest && poultryd --sim`.
   (`--selftest` and `--sim` are the flags of Task 6.1; Ctrl-C stops `--sim`.)
4. In a second shell: `curl http://127.0.0.1:8080/api/health`.

Makefile route to the same binary: `make CROSS=arm-linux-gnueabihf- SYSROOT=$SYSROOT` gives `build/arm/poultryd` (stripped) and `build/arm/poultryd.unstripped` (for gdb).

## 5. Common errors

| Symptom | Cause / fix |
|---|---|
| `cannot find -lrt`, `sqlite3.h: No such file` | Sysroot not set or incomplete. Pass `--sysroot` (IDE: platform domain sysroot; make: `SYSROOT=`). Missing sqlite: see section 2. |
| `arm-linux-gnueabihf-gcc: command not found` | Toolchain not on `PATH`; use the full path or `CROSS=`. |
| On board: `./poultryd: not found` or `No such file or directory` although the file exists | Wrong ABI / missing interpreter (soft-float vs hard-float, or an `arm-xilinx` binary for another libc). Compare `file poultryd` with the board's `/lib/ld-*`. Use `-mfloat-abi=hard` for Zynq PetaLinux. |
| `GLIBC_2.xx not found` | Built against a newer glibc than the board's. Use the PetaLinux SDK sysroot (same as the board image), or build `make static`. |
| `static` link warnings or fails (`cannot find -lc`) | The sysroot has no static libc (`libc.a`). Install `glibc-staticdev` in the PetaLinux rootfs/SDK, or fix the dynamic problem instead. |
| `-Werror` failure in a linked file | Never silence with `-Wno-`; fix the code. The IDE and Makefile use the same flags. |
| IDE ELF name differs from `poultryd` | Rename on copy. The init script and `install.sh` only know `poultryd`. |

## Classic IDE (legacy versions only — not the 2024.2 target) equivalents

| Unified IDE | Classic Vitis IDE / Xilinx SDK |
|---|---|
| New Component > Platform | New > Platform Project (from XSA) |
| Platform domain `linux`, sysroot field | Platform's Linux domain, "Sysroot Path" in domain settings |
| New Component > Application (Empty C) | New > Application Project, template "Empty Application" (Linux) |
| `UserConfig.cmake` | Project Properties > C/C++ Build > Settings (Includes, Symbols, Libraries, Miscellaneous flags) |
| Link sources | Right-click `src` > New > Folder > Advanced > Link to alternate location |
| Build output `build/` | `Debug/` or `Release/` |

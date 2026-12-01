# Fix 9 W7 — PetaLinux starter

Files: consolidated `code/3_DEVICE_board/petalinux/`, `toolchain.env`, Vitis guide.

Added one 2024.2 entry point, config fragments, TODO_FROM_XSA guarded device-tree starter, runtime service scripts, installer that checks ARM binaries and disables the legacy gpio-agent, and S20/S80/S85/S99 service ordering.

Verification: shell syntax checks PASS. `check-todo.sh` exits 1 as expected because actual XSA/pins remain TODO. No PetaLinux build, image or boot performed.

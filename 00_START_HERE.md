# Poultry AI Controller: organized by software (from Fix 11)

## Windows location requested for this project

Extract the complete ZIP into `E:\projects` using File Explorer's **Extract All**. The resulting project root is `E:\projects\POULTRY_PROJECT_ORGANIZED`. Do not open the ZIP as a folder and do not extract only `01_VIVADO`.

To open the FPGA project, double-click `OPEN_VIVADO_2024_1.bat` in this project root. On the first run it invokes the active `01_VIVADO\polutry_farm_kit\build_polutry_farm.tcl` script; after the `.xpr` is created, later runs open that existing Vivado project. The launcher locates all project files relative to itself; the Vivado Tcl script likewise resolves its root from its own location.

The batch launcher requires Vivado 2024.1. The board-specific `myir_ps_preset.xml` is not included and must be obtained/exported for the exact board before the design can be treated as hardware-ready. The current default build only creates the project/block design; it does not synthesize, implement, generate a bitstream, or program the board. See `01_VIVADO\polutry_farm_kit\README_HOW_TO_RUN.md` for the required hardware verification gates.

Each numbered folder = one tool or place. Open the folder, read its `SETUP_*.md`, do only that part.

| Folder | Tool / place | What is inside |
|---|---|---|
| `toolchain.env` | Vivado + Vitis + PetaLinux | One-line shared tool version (currently `2024.1`) |
| `01_VIVADO/` | **Vivado** (PC) | FPGA failsafe RTL, pin file, build script, simulation scripts |
| `02_VITIS/` | **Vitis / gcc** (PC) | The C daemon `poultryd` source (build for the board's ARM chip) |
| `03_BOARD/` | **The board** (PuTTY / WinSCP) | Cloud agent, HMI bridge, LAN gateway, installer, boot scripts, board commands |
| `04_GITHUB_UPLOAD/` | **GitHub Pages** | Only the 4 website files to upload |
| `05_GOOGLE_APPS_SCRIPT/` | **Google Sheets + Apps Script** | `code.gs` (paste into the script editor) |
| `06_LINUX_IMAGE_optional/` | **PetaLinux** (only if you must rebuild Linux) | Starter config for the board Linux image |
| `07_PC_TESTS_full_tree/` | **PC tests** (gcc, Node, Python) | Complete untouched `code/` tree so every test path still works |
| `08_DOCS_current/` | Reading | Contract, commissioning guide, owner list, settings mapping, manual feeder change note, audits |
| `99_ARCHIVE_prompts_fixes_history/` | Nothing to set up | Prompts, all old fix reports, audits, reviews, old test logs, old code versions |

## Recommended order
1. Read `08_DOCS_current/MANUAL_FEEDER_CHANGE.md` first for the new five-output manual feeder design, then read `COMMISSIONING_GUIDE.md` and `OWNER_REQUEST_LIST.md` (board facts you must collect).
2. **05 Google Apps Script**: create the cloud backend, get the `/exec` URL and the 4 keys.
3. **04 GitHub**: upload the website, put the `/exec` URL in `config.js`.
4. **02 Vitis**: build `poultryd` for the board's ARM chip.
5. **03 Board**: copy files to the board, install the daemon, then the cloud agent, HMI, LAN gateway.
6. **01 Vivado**: only after you have the exact board pin map. It stays blocked until then (this is by design).
7. **06 PetaLinux**: skip if the Linux already on your board is good enough (see its guide).

## Things to know
- **Tool version.** `toolchain.env` says `2024.1`. If you use `2024.1`, edit that one file (`TOOL_VERSION=2024.1`). Vivado refuses to build if the running version differs. Vivado, Vitis and PetaLinux must all be the same release.
- **Why folder 07 duplicates some files.** The C Makefiles and test runners look at neighbouring folders by relative path. Folders 01 to 06 are the clean per-tool copies; folder 07 is the original tree so that all tests still run. Edit in the numbered folders you deploy from, and copy changes back to 07 if you want to re-run tests.
- **Manual feeder revision.** The live feeder path now has exactly five independent manual ON/OFF outputs (main feeder + lines 1–4); no feeder inputs, schedule or automatic sequencing. See `08_DOCS_current/MANUAL_FEEDER_CHANGE.md`.
- **Status from `AUDIT_FIX11.md`.** Everything is tested on the PC as a simulation. Nothing has been built or run on real FPGA, PetaLinux or the board. Keep relays and motors disconnected until commissioning is done.
- **Secrets.** Never put the Apps Script keys, `agent.conf`, or `daemon.json` tokens on GitHub.

---
**Important hardware block:** logical relay bits 27–29 are reserved for feeder lines 2–4 but have no verified physical FPGA/SOM/carrier pin assignment in the supplied files. Bank 35 voltage is also unverified. Do not generate/program a board bitstream or connect motors until the exact board schematic, physical routing and I/O-bank voltage are confirmed.

Round 2 (GPIO final): strict-build fix, voltage wording corrected, pin table added in `09_HARDWARE_PIN_TABLE` (reference only).
Read the last section of `03_BOARD/GPIO_IMPLEMENTATION_REPORT.md` for results and what is still untested on hardware.
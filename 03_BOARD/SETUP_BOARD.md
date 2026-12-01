# 03_BOARD: everything that goes onto the board (via WinSCP) and the commands to run (via PuTTY)

**Needs:** the board running Linux with network, **PuTTY** (SSH/serial), **WinSCP**, and your built `poultryd` from `02_VITIS`.

## Folders here
- `daemon_install/`: `install.sh`, `update.sh`, `poultryd.init`, `daemon.json.template`, `update.conf.template`, `README.md` (full install, update, rollback details).
- `cloud_agent/`: `agent.c` + `Makefile` (build to `poultry-agent`), `agent.conf.example`, `S99poultry-agent` boot script.
- `hmi_bridge/`: serial HMI bridge (`hmi_bridge.c`, `protocol.md`, `screens.md`).
- `eth_ctrl/`: LAN HTTP gateway (`eth_ctrl.c`, `eth_ctrl.conf.example`, `lan_api.md`).
- `boot_services/`: init scripts (`eth-ctrl.init`, `hmi-bridge.init`, `poultry-agent.init`) and `install-runtime.sh`.
- `BOARD_COMMANDS.md`: copy-paste commands.

## Order
1. **Collect facts.** SSH in with PuTTY and run the discovery commands in `BOARD_COMMANDS.md` section 1. Note the architecture, libc, whether `wget`/`curl` support HTTPS, `/dev/uio*`, `/dev/watchdog*`, `/dev/rtc*`.
2. **Build the helper programs for the board's ARM chip** (same cross-compiler as the daemon):
   - agent: `cd cloud_agent && make CC=arm-linux-gnueabihf-gcc LDFLAGS=-static && make strip`
   - HMI: `make -C hmi_bridge CC=arm-linux-gnueabihf-gcc`
   - LAN gateway: `make -C eth_ctrl CC=arm-linux-gnueabihf-gcc`
   (If the Makefile gives a different variable name, read the Makefile first line.)
3. **Install the daemon first** (from the tarball made in `02_VITIS`, or copy `daemon_install/*` plus the binary). Follow `daemon_install/README.md` section 1. `install.sh` stops with a list of `TODO_USER` lines in `/etc/poultryd/daemon.json`; fill them in and run it again.
4. **Test the daemon:** `/etc/init.d/poultryd status` and `curl http://127.0.0.1:8080/api/health`.
5. **Install the cloud agent** (only after the Google setup in `../05_GOOGLE_APPS_SCRIPT` gives you the URL and *device* key):
   - Copy `poultry-agent` to `/usr/sbin/`, copy `agent.conf.example` to `/etc/poultry/agent.conf`, mode **600**, fill `cloud_url` and `device_key`.
   - Install `S99poultry-agent` into `/etc/init.d` and link it so it starts after the daemon.
   - Smoke test: `poultry-agent -v -1`.
6. **Install HMI bridge and LAN gateway** only if you use them (needs confirmed serial port and LAN address).
7. **Reboot and check** all services come up in order: `poultryd` (S20), eth_ctrl (S80), hmi (S85), agent (S99).

## Safety
- Test with relays and motors **disconnected** first. Follow `../08_DOCS_current/COMMISSIONING_GUIDE.md`.
- Keep `/etc/poultryd` and `/etc/poultry` files owned by root, mode 600. Do not reuse example tokens.
- If an old `gpio-agent` service exists, stop and disable it. It must never run alongside `poultryd`.
- Real ARM runtime on the board has not been tested yet.

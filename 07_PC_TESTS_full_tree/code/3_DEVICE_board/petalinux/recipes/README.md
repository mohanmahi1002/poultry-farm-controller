# PetaLinux runtime packaging

The PetaLinux project is **not built** in this environment. A generated BSP-specific BitBake recipe requires the verified XSA/device-tree and the exact 2024.2 PetaLinux project. Those values are not supplied, so this package does not invent a `.bb` recipe or claim an image build.

For a controlled first board installation, prepare an ARM-target package at `/opt/poultry-package`:

```text
/opt/poultry-package/
  bin/poultryd
  bin/poultry-agent
  bin/hmi_bridge
  bin/eth_ctrl
  config/daemon.json
  config/agent.conf
  config/eth_ctrl.conf
  config/hmi.conf
  services/poultryd.init
  services/poultry-agent.init
  services/hmi-bridge.init
  services/eth-ctrl.init
```

Copy the matching `services/` scripts from this folder and the `poultryd.init` script from `daemon/http/deploy/`. Fill config files from owner-approved values; use independent random tokens, root ownership and mode `0600`. Cross-compile the four binaries for the exact target sysroot. The runtime installer at `../tools/install-runtime.sh` checks ARM binary headers when `readelf` is available, disables the legacy `gpio-agent`, installs the services and starts them in order. It must be reviewed against the actual target init system before use.

For production PetaLinux integration, add proper recipes for the binaries/config/service packages once the XSA project exists. Keep this entry-point package marked NOT BUILT / NOT BOOTED until that happens.

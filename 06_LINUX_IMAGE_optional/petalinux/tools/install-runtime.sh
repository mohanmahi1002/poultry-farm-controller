#!/bin/sh
# Install pre-cross-compiled ARM services from /opt/poultry-package.
# Run as root only after commissioning preflight has passed.
set -eu
PKG=${PKG:-/opt/poultry-package}
[ "$(id -u)" = 0 ] || { echo "run as root" >&2; exit 1; }
case "$(uname -m)" in armv7*|armv6*|aarch64) ;; *) echo "refusing non-ARM target: $(uname -m)" >&2; exit 1;; esac
for f in poultryd poultry-agent hmi_bridge eth_ctrl; do
  [ -f "$PKG/bin/$f" ] || { echo "missing target binary: $PKG/bin/$f" >&2; exit 1; }
  if command -v readelf >/dev/null 2>&1; then readelf -h "$PKG/bin/$f" | grep -Eq 'Machine:.*(ARM|AArch64)' || { echo "$f is not an ARM target binary" >&2; exit 1; }; fi
done
[ -f "$PKG/config/daemon.json" ] || { echo "missing reviewed daemon.json" >&2; exit 1; }
[ -f "$PKG/config/agent.conf" ] || { echo "missing agent.conf" >&2; exit 1; }
[ -f "$PKG/config/eth_ctrl.conf" ] || { echo "missing eth_ctrl.conf" >&2; exit 1; }
[ -f "$PKG/config/hmi.conf" ] || { echo "missing hmi.conf" >&2; exit 1; }
[ -f "$PKG/config/token_hmi" ] || { echo "missing owner-created HMI token file" >&2; exit 1; }
# Preserve the existing legacy /etc/init.d/gpio-agent service and all runlevel links.
# The GPIO agent uses a per-line legacy conflict scan and stays fail-closed when
# ownership is unknown. This installer never stops, renames, edits, or deletes it.
install -d -m 0750 /usr/sbin /etc/poultryd /etc/poultry /var/lib/poultryd /var/lib/poultry
install -m 0755 "$PKG/bin/poultryd" /usr/local/bin/poultryd
install -m 0755 "$PKG/bin/poultry-agent" /usr/sbin/poultry-agent
install -m 0755 "$PKG/bin/hmi_bridge" /usr/sbin/hmi_bridge
install -m 0755 "$PKG/bin/eth_ctrl" /usr/sbin/eth_ctrl
[ -f /etc/poultryd/daemon.json ] || install -m 0600 "$PKG/config/daemon.json" /etc/poultryd/daemon.json
install -m 0600 "$PKG/config/agent.conf" /etc/poultry/agent.conf
install -m 0600 "$PKG/config/eth_ctrl.conf" /etc/poultryd/eth_ctrl.conf
install -m 0600 "$PKG/config/hmi.conf" /etc/poultryd/hmi.conf
install -m 0600 "$PKG/config/token_hmi" /etc/poultryd/token_hmi
install -m 0755 "$PKG/services/poultryd.init" /etc/init.d/poultryd
install -m 0755 "$PKG/services/poultry-agent.init" /etc/init.d/poultry-agent
install -m 0755 "$PKG/services/net-up.sh" /usr/sbin/poultry-net-up
install -m 0755 "$PKG/services/S98poultry-net" /etc/init.d/poultry-net-up
[ -f /etc/poultry/net-up.conf ] || install -m 0600 "$PKG/services/net-up.conf.example" /etc/poultry/net-up.conf
install -m 0755 "$PKG/services/hmi-bridge.init" /etc/init.d/hmi-bridge
install -m 0755 "$PKG/services/eth-ctrl.init" /etc/init.d/eth-ctrl
for pair in '5:S20poultryd:poultryd' '5:S80eth-ctrl:eth-ctrl' '5:S85hmi-bridge:hmi-bridge' '5:S98poultry-net:poultry-net-up' '5:S99poultry-agent:poultry-agent'; do
  rl=${pair%%:*}; rest=${pair#*:}; name=${rest%%:*}; svc=${rest#*:}
  mkdir -p "/etc/rc${rl}.d"; ln -sf "../init.d/$svc" "/etc/rc${rl}.d/$name"
done
for pair in '0:K01poultry-agent:poultry-agent' '0:K05hmi-bridge:hmi-bridge' '0:K10eth-ctrl:eth-ctrl' '0:K80poultryd:poultryd' '1:K01poultry-agent:poultry-agent' '1:K05hmi-bridge:hmi-bridge' '1:K10eth-ctrl:eth-ctrl' '1:K80poultryd:poultryd' '6:K01poultry-agent:poultry-agent' '6:K05hmi-bridge:hmi-bridge' '6:K10eth-ctrl:eth-ctrl' '6:K80poultryd:poultryd'; do
  rl=${pair%%:*}; rest=${pair#*:}; name=${rest%%:*}; svc=${rest#*:}
  mkdir -p "/etc/rc${rl}.d"; ln -sf "../init.d/$svc" "/etc/rc${rl}.d/$name"
done
# Start in dependency order; the network helper retries independently while offline.
/etc/init.d/poultry-net-up start
/etc/init.d/poultryd start
/etc/init.d/eth-ctrl start
/etc/init.d/hmi-bridge start
/etc/init.d/poultry-agent start
echo "Installed. Confirm each service status and complete the unloaded-output bench ladder."

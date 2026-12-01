#!/bin/sh
# Install only the GPIO cloud agent and network helper; does not install/start poultryd.
set -eu
PKG=${PKG:-/opt/poultry-gpio-package}
[ "$(id -u)" = 0 ] || { echo "run as root" >&2; exit 1; }
[ -f "$PKG/bin/poultry-agent" ] || { echo "missing poultry-agent" >&2; exit 1; }
[ -f "$PKG/config/agent.conf" ] || { echo "missing owner-configured agent.conf" >&2; exit 1; }
install -d -m 0750 /usr/sbin /etc/poultry /var/lib/poultry /var/run/poultry
install -m 0755 "$PKG/bin/poultry-agent" /usr/sbin/poultry-agent
install -m 0755 "$PKG/services/net-up.sh" /usr/sbin/poultry-net-up
install -m 0600 "$PKG/config/agent.conf" /etc/poultry/agent.conf
[ -f "$PKG/config/net-up.conf" ] && install -m 0600 "$PKG/config/net-up.conf" /etc/poultry/net-up.conf
[ -f /etc/poultry/net-up.conf ] || [ ! -f "$PKG/services/net-up.conf.example" ] || install -m 0600 "$PKG/services/net-up.conf.example" /etc/poultry/net-up.conf
install -m 0755 "$PKG/services/poultry-agent.init" /etc/init.d/poultry-agent
install -m 0755 "$PKG/services/S98poultry-net" /etc/init.d/poultry-net-up
ln -sf ../init.d/poultry-net-up /etc/rc5.d/S98poultry-net
ln -sf ../init.d/poultry-agent /etc/rc5.d/S99poultry-agent
# Deliberately preserve /etc/init.d/gpio-agent and /etc/rc5.d/S99gpio-agent.
echo "GPIO-only services installed. Verify gpio_only=1 and all allow_write=false before starting."

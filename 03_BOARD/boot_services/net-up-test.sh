#!/bin/sh
# Host-only network bring-up tests. No host interfaces are modified.
set -eu
SCRIPT=${SCRIPT:-"$(dirname "$0")/net-up.sh"}
TMP=$(mktemp -d "${TMPDIR:-/tmp}/poultry-net-test.XXXXXX")
PASS=0; FAIL=0; export TMP
cleanup(){ rm -rf "$TMP"; }
trap cleanup EXIT HUP INT TERM
check(){ name=$1; shift; if "$@"; then echo "PASS $name"; PASS=$((PASS+1)); else echo "FAIL $name"; FAIL=$((FAIL+1)); fi; }
mkdir -p "$TMP/bin" "$TMP/sys/eth0" "$TMP/sys/eth1" "$TMP/sys/eth2" "$TMP/run"
for n in eth0 eth1 eth2; do echo 1 >"$TMP/sys/$n/carrier"; done
cat >"$TMP/bin/ifconfig" <<'SH'
#!/bin/sh
echo "ifconfig $*" >>"$NET_LOG"; exit 0
SH
cat >"$TMP/bin/route" <<'SH'
#!/bin/sh
echo "route $*" >>"$NET_LOG"; exit 0
SH
cat >"$TMP/bin/udhcpc" <<'SH'
#!/bin/sh
iface=""
while [ "$#" -gt 0 ]; do [ "$1" = -i ] && { shift; iface=$1; }; shift; done
echo "$iface" >>"$DHCP_LOG"
[ "$iface" = "$DHCP_SUCCESS_IFACE" ]
SH
cat >"$TMP/bin/sleep" <<'SH'
#!/bin/sh
exit 0
SH
chmod +x "$TMP/bin"/*
export NET_LOG="$TMP/net.log" DHCP_LOG="$TMP/dhcp.log" DHCP_SUCCESS_IFACE=eth1
: >"$NET_LOG"; : >"$DHCP_LOG"
cat >"$TMP/config" <<'CONF'
INTERFACES="eth0 eth1 eth2"
LINK_WAIT_S=1
DHCP_TRIES=1
DHCP_TIMEOUT_S=1
STATIC_IFACE=""
STATIC_IP=""
STATIC_NETMASK=""
STATIC_GATEWAY=""
DNS_SERVERS=""
BACKOFF_START_S=1
BACKOFF_MAX_S=2
CONF
run(){ CONFIG="$TMP/config" STATUS_FILE="$TMP/status" SYS_CLASS_NET="$TMP/sys" RESOLV_CONF="$TMP/resolv.conf" UDHCPC="$TMP/bin/udhcpc" IFCONFIG="$TMP/bin/ifconfig" ROUTE="$TMP/bin/route" SLEEP="$TMP/bin/sleep" "$SCRIPT" --once; }
run >/dev/null 2>&1
check 'DHCP tries eth0 then eth1 and stops on success' sh -c '[ "$(cat "$DHCP_LOG")" = "eth0
eth1" ]'
check 'DHCP success is reported locally' grep -q 'online iface=eth1 mode=dhcp' "$TMP/status"

# No DNS configured: no resolver values are fabricated or written.
echo 'keep-existing-resolver' >"$TMP/resolv.conf"
export DHCP_SUCCESS_IFACE=none
cat >"$TMP/config" <<CONF
INTERFACES="eth0 eth1 eth2"
LINK_WAIT_S=1
DHCP_TRIES=1
DHCP_TIMEOUT_S=1
STATIC_IFACE="eth2"
STATIC_IP="192.168.50.22"
STATIC_NETMASK="255.255.255.0"
STATIC_GATEWAY="192.168.50.1"
DNS_SERVERS=""
BACKOFF_START_S=1
BACKOFF_MAX_S=2
CONF
: >"$DHCP_LOG"; : >"$NET_LOG"
run >/dev/null 2>&1
check 'static fallback is used only after all three DHCP attempts fail' sh -c '[ "$(wc -l < "$DHCP_LOG")" -eq 3 ] && grep -q "ifconfig eth2 192.168.50.22" "$NET_LOG"'
check 'empty DNS config preserves resolver file without guessing' grep -q 'keep-existing-resolver' "$TMP/resolv.conf"
check 'static success is reported locally' grep -q 'online iface=eth2 mode=static' "$TMP/status"

# Explicit DNS values are used only when supplied by the owner.
cat >>"$TMP/config" <<'CONF'
DNS_SERVERS="192.168.50.53 192.168.50.54"
CONF
run >/dev/null 2>&1
check 'configured DNS servers are written exactly as supplied' sh -c '[ "$(cat "$TMP/resolv.conf")" = "nameserver 192.168.50.53
nameserver 192.168.50.54" ]'

# No link + no static IP is offline; a later successful DHCP attempt recovers without reboot.
for n in eth0 eth1 eth2; do echo 0 >"$TMP/sys/$n/carrier"; done
cat >"$TMP/config" <<'CONF'
INTERFACES="eth0 eth1 eth2"
LINK_WAIT_S=1
DHCP_TRIES=1
DHCP_TIMEOUT_S=1
STATIC_IFACE=""
STATIC_IP=""
STATIC_NETMASK=""
STATIC_GATEWAY=""
DNS_SERVERS=""
BACKOFF_START_S=1
BACKOFF_MAX_S=2
CONF
run >/dev/null 2>&1 || :
check 'offline state is visible when no links and no static fallback exist' grep -q '^offline$' "$TMP/status"
echo 1 >"$TMP/sys/eth0/carrier"; export DHCP_SUCCESS_IFACE=eth0
run >/dev/null 2>&1
check 'network recovers on a later retry without restarting or rebooting' grep -q 'online iface=eth0 mode=dhcp' "$TMP/status"
printf 'RESULT: %d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]

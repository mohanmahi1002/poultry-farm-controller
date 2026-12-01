#!/bin/sh
# BusyBox-compatible network bring-up. Safe while offline; writes local status.
# Usage: net-up.sh [--once|daemon|status]
CONFIG=${CONFIG:-/etc/poultry/net-up.conf}
STATUS_FILE=${STATUS_FILE:-/var/run/poultry/net.status}
SYS_CLASS_NET=${SYS_CLASS_NET:-/sys/class/net}
RESOLV_CONF=${RESOLV_CONF:-/etc/resolv.conf}
UDHCPC=${UDHCPC:-udhcpc}
IFCONFIG=${IFCONFIG:-ifconfig}
ROUTE=${ROUTE:-route}
SLEEP=${SLEEP:-sleep}
LOG_TAG=net-up
log() { echo "$(date -u '+%Y-%m-%dT%H:%M:%SZ' 2>/dev/null) $LOG_TAG: $*" >&2; }
write_status() {
  mkdir -p "$(dirname "$STATUS_FILE")" 2>/dev/null || :
  printf '%s\n' "$*" >"$STATUS_FILE.tmp" 2>/dev/null && mv "$STATUS_FILE.tmp" "$STATUS_FILE" 2>/dev/null || :
}
load_config() {
  INTERFACES="eth0 eth1 eth2"; LINK_WAIT_S=5; DHCP_TRIES=3; DHCP_TIMEOUT_S=3
  STATIC_IFACE=""; STATIC_IP=""; STATIC_NETMASK=""; STATIC_GATEWAY=""; DNS_SERVERS=""
  BACKOFF_START_S=5; BACKOFF_MAX_S=300
  if [ -f "$CONFIG" ]; then
    # Config is a root-owned shell-style file; only source trusted local config.
    . "$CONFIG"
  fi
  case "$LINK_WAIT_S" in ''|*[!0-9]*) LINK_WAIT_S=5;; esac
  case "$DHCP_TRIES" in ''|*[!0-9]*) DHCP_TRIES=3;; esac
  case "$DHCP_TIMEOUT_S" in ''|*[!0-9]*) DHCP_TIMEOUT_S=3;; esac
}
valid_iface() { case "$1" in ''|*[!A-Za-z0-9_.-]*) return 1;; esac; [ "${#1}" -le 15 ]; }
wait_link() {
  iface=$1; i=0
  while [ "$i" -lt "$LINK_WAIT_S" ]; do
    [ -d "$SYS_CLASS_NET/$iface" ] || return 1
    if [ -r "$SYS_CLASS_NET/$iface/carrier" ]; then
      carrier=$(cat "$SYS_CLASS_NET/$iface/carrier" 2>/dev/null)
      [ "$carrier" = 1 ] && return 0
      [ "$carrier" = 0 ] || :
    elif [ -r "$SYS_CLASS_NET/$iface/operstate" ]; then
      state=$(cat "$SYS_CLASS_NET/$iface/operstate" 2>/dev/null)
      [ "$state" = up ] && return 0
    else
      # Some kernels expose neither file; allow a bounded DHCP attempt.
      return 0
    fi
    i=$((i+1)); $SLEEP 1
  done
  return 1
}
write_dns() {
  [ -n "$DNS_SERVERS" ] || return 0
  dir=$(dirname "$RESOLV_CONF"); mkdir -p "$dir" 2>/dev/null || return 1
  tmp="$RESOLV_CONF.tmp.$$"
  : >"$tmp" || return 1
  for dns in $DNS_SERVERS; do
    case "$dns" in *[!0-9.]*|'') rm -f "$tmp"; log "invalid DNS server '$dns'; refusing to write resolver config"; return 1;; esac
    printf 'nameserver %s\n' "$dns" >>"$tmp"
  done
  chmod 644 "$tmp" 2>/dev/null || :
  mv "$tmp" "$RESOLV_CONF"
}
set_static() {
  iface=$STATIC_IFACE
  [ -n "$iface" ] && valid_iface "$iface" && [ -n "$STATIC_IP" ] && [ -n "$STATIC_NETMASK" ] || return 1
  "$IFCONFIG" "$iface" up >/dev/null 2>&1 || return 1
  "$IFCONFIG" "$iface" "$STATIC_IP" netmask "$STATIC_NETMASK" up >/dev/null 2>&1 || return 1
  if [ -n "$STATIC_GATEWAY" ]; then
    "$ROUTE" add default gw "$STATIC_GATEWAY" "$iface" >/dev/null 2>&1 || "$ROUTE" del default >/dev/null 2>&1 || :
    "$ROUTE" add default gw "$STATIC_GATEWAY" "$iface" >/dev/null 2>&1 || return 1
  fi
  write_dns || return 1
  write_status "online iface=$iface mode=static"
  log "configured static address on $iface"
  return 0
}
run_once() {
  load_config
  for iface in $INTERFACES; do
    valid_iface "$iface" || { log "ignoring invalid interface name '$iface'"; continue; }
    [ -d "$SYS_CLASS_NET/$iface" ] || { log "$iface not present"; continue; }
    "$IFCONFIG" "$iface" up >/dev/null 2>&1 || :
    if ! wait_link "$iface"; then log "$iface has no carrier after ${LINK_WAIT_S}s; trying next interface"; continue; fi
    log "trying DHCP on $iface"
    if "$UDHCPC" -q -n -t "$DHCP_TRIES" -T "$DHCP_TIMEOUT_S" -i "$iface" >/dev/null 2>&1; then
      write_dns || :
      write_status "online iface=$iface mode=dhcp"
      log "DHCP succeeded on $iface"
      return 0
    fi
    log "DHCP failed on $iface"
  done
  if set_static; then return 0; fi
  write_status "offline"
  log "offline: DHCP failed on eth0/eth1/eth2 and no valid static fallback was configured"
  return 1
}
case "${1:---once}" in
  --once) run_once; exit $? ;;
  status) [ -r "$STATUS_FILE" ] && cat "$STATUS_FILE" || echo offline; exit 0 ;;
  daemon)
    load_config
    backoff=$BACKOFF_START_S
    while :; do
      if run_once; then backoff=$BACKOFF_START_S; $SLEEP 30
      else $SLEEP "$backoff"; [ "$backoff" -lt "$BACKOFF_MAX_S" ] && backoff=$((backoff*2)); [ "$backoff" -gt "$BACKOFF_MAX_S" ] && backoff=$BACKOFF_MAX_S
      fi
    done ;;
  *) echo "usage: $0 {--once|daemon|status}" >&2; exit 2 ;;
esac

#!/bin/sh
# install.sh - install poultryd on the board (Task 6.2)
# Run from the unpacked poultryd-<version>/ directory, as root:
#     ./install.sh [--dry-run] [--no-start]
# Idempotent. Never overwrites /etc/poultryd/daemon.json or anything in
# /var/lib/poultryd. busybox sh compatible.
#
# Exit codes: 0 ok | 1 error | 2 bad usage | 3 config still has TODO_USER
#             (files installed, service NOT enabled/started)

# ---- edit here -------------------------------------------------------------
BIN_DIR=/usr/local/bin           # contract path unknown: ASSUMPTION
CLOUD_AGENT_SCRIPT=TODO_USER     # name of the cloud agent's /etc/init.d script
CLOUD_AGENT_START_NN=TODO_USER   # its S<NN> number in /etc/rc5.d (e.g. 30)
DEFAULT_START_NN=20              # used when the agent number is unknown
# ----------------------------------------------------------------------------

ROOT=${ROOT:-}                   # staging root for tests; empty on the board
DRY=0
NOSTART=0
SRC=$(cd "$(dirname "$0")" && pwd)

for a in "$@"; do
    case "$a" in
        --dry-run)  DRY=1 ;;
        --no-start) NOSTART=1 ;;
        -h|--help)  sed -n '2,9p' "$0"; exit 0 ;;
        *) echo "unknown option: $a" >&2; exit 2 ;;
    esac
done

say()  { echo "install: $*"; }
die()  { echo "install: ERROR: $*" >&2; exit 1; }
run()  { if [ $DRY -eq 1 ]; then echo "[dry-run] $*"; else "$@"; fi; }

# ---- checks ----------------------------------------------------------------
if [ -z "$ROOT" ] && [ "$(id -u)" != 0 ]; then die "must run as root"; fi
arch=$(uname -m)
case "$arch" in
    arm*) : ;;
    *) [ "${POULTRYD_ALLOW_ARCH:-0}" = 1 ] || die "architecture '$arch' is not ARM (set POULTRYD_ALLOW_ARCH=1 to override)" ;;
esac
[ -f "$SRC/bin/poultryd" ]  || die "$SRC/bin/poultryd missing (run from the unpacked package)"
[ -f "$SRC/init/poultryd" ] || die "$SRC/init/poultryd missing"
[ -f "$SRC/config/daemon.json.template" ] || die "config template missing"
VERSION=$(cat "$SRC/VERSION" 2>/dev/null || echo unknown)
# A MISMATCH stops the install (a damaged or changed package must never be installed as root).
# install.sh itself is not checked: its "edit here" block is meant to be edited by the owner.
# Override only if you know why: POULTRYD_SKIP_SHA=1 ./install.sh
if [ "${POULTRYD_SKIP_SHA:-0}" = 1 ]; then
    say "WARNING: POULTRYD_SKIP_SHA=1: package checksums NOT verified"
elif [ -f "$SRC/SHA256SUMS" ] && command -v sha256sum >/dev/null 2>&1; then
    sums=/tmp/poultryd-install-sums.$$
    grep -vE '[[:space:]]\*?(\./)?install\.sh$' "$SRC/SHA256SUMS" > "$sums"   # "  ./x" (text) or " *./x" (binary mode)
    if (cd "$SRC" && sha256sum -c "$sums" >/dev/null 2>&1); then rm -f "$sums"; say "package checksums OK"
    else rm -f "$sums"; die "SHA256SUMS mismatch: the package is damaged or was changed. Download it again (or set POULTRYD_SKIP_SHA=1)"; fi
else
    say "note: SHA256SUMS not verified (file missing or no sha256sum command)"
fi

case "$CLOUD_AGENT_START_NN" in
    ''|*[!0-9]*)
        S_NN=$DEFAULT_START_NN
        say "WARNING: CLOUD_AGENT_START_NN is TODO_USER; using S$S_NN. Edit the top of install.sh so poultryd starts before the cloud agent."
        ;;
    *)  S_NN=$((CLOUD_AGENT_START_NN - 1)); [ $S_NN -lt 1 ] && S_NN=1 ;;
esac
K_NN=$((100 - S_NN))
S_NN=$(printf '%02d' $S_NN); K_NN=$(printf '%02d' $K_NN)

# ---- helpers ---------------------------------------------------------------
backup_if_differs() {   # backup_if_differs <installed> <new>
    if [ -f "$1" ] && ! cmp -s "$1" "$2"; then run cp -p "$1" "$1.prev"; fi
}
put_exec() {            # put_exec <new> <dest>   atomic replace, mode 0755
    backup_if_differs "$2" "$1"
    run cp "$1" "$2.new" && run chmod 0755 "$2.new" && run mv "$2.new" "$2"
}
put_if_missing() {      # put_if_missing <src> <dest> <mode>
    if [ -f "$2" ]; then say "keeping existing $2"; else run cp "$1" "$2" && run chmod "$3" "$2"; say "created $2"; fi
}

# ---- stop a running instance (outputs go safe via SIGTERM) -----------------
if [ -z "$ROOT" ] && [ -x /etc/init.d/poultryd ] && [ $DRY -eq 0 ]; then
    /etc/init.d/poultryd stop || true
fi

# ---- directories -------------------------------------------------------------
for d in "$ROOT$BIN_DIR" "$ROOT/usr/local/sbin" "$ROOT/usr/local/share/poultryd" \
         "$ROOT/etc/poultryd" "$ROOT/var/lib/poultryd" "$ROOT/etc/init.d"; do
    run mkdir -p "$d"
done
run chmod 0750 "$ROOT/etc/poultryd" "$ROOT/var/lib/poultryd"

# ---- binaries ----------------------------------------------------------------
put_exec "$SRC/bin/poultryd" "$ROOT$BIN_DIR/poultryd"
for b in hal_test test_core; do
    [ -f "$SRC/bin/$b" ] && put_exec "$SRC/bin/$b" "$ROOT$BIN_DIR/$b"
done
put_exec "$SRC/update.sh" "$ROOT/usr/local/sbin/poultryd-update.sh"
if [ $DRY -eq 0 ]; then echo "$VERSION" > "$ROOT/usr/local/share/poultryd/VERSION"; else echo "[dry-run] write VERSION $VERSION"; fi

# ---- config (never overwritten) ---------------------------------------------
run cp "$SRC/config/daemon.json.template" "$ROOT/etc/poultryd/daemon.json.template"
put_if_missing "$SRC/config/daemon.json.template" "$ROOT/etc/poultryd/daemon.json" 0600
[ -f "$SRC/config/update.conf.template" ] && \
    put_if_missing "$SRC/config/update.conf.template" "$ROOT/etc/poultryd/update.conf" 0600

# ---- init script (agent name substituted into the LSB header) ---------------
agent=$CLOUD_AGENT_SCRIPT; [ "$agent" = TODO_USER ] && agent=
if [ $DRY -eq 0 ]; then
    sed "s/@CLOUD_AGENT@/$agent/" "$SRC/init/poultryd" > "$ROOT/etc/init.d/poultryd.new"
    chmod 0755 "$ROOT/etc/init.d/poultryd.new"
    if [ -f "$ROOT/etc/init.d/poultryd" ] && ! cmp -s "$ROOT/etc/init.d/poultryd" "$ROOT/etc/init.d/poultryd.new"; then
        cp -p "$ROOT/etc/init.d/poultryd" "$ROOT/etc/init.d/poultryd.prev"
    fi
    mv "$ROOT/etc/init.d/poultryd.new" "$ROOT/etc/init.d/poultryd"
else
    echo "[dry-run] install /etc/init.d/poultryd (agent='$agent')"
fi

# ---- TODO_USER gate: stop here if the real config is not filled in ---------
CONF="$ROOT/etc/poultryd/daemon.json"
# (the "_comment" line of the template mentions the word and is ignored)
todo_lines() { grep -n TODO_USER "$CONF" | grep -v '"_comment"'; }
if [ -f "$CONF" ] && [ -n "$(todo_lines)" ]; then
    echo
    echo "install: files are installed, but the service is NOT enabled or started."
    echo "install: edit $CONF and replace every TODO_USER (line: text):"
    todo_lines | sed 's/^/    /'
    echo "install: then run ./install.sh again."
    exit 3
fi

# ---- runlevel links ----------------------------------------------------------
for rl in 5; do
    run mkdir -p "$ROOT/etc/rc$rl.d"
    run ln -sf ../init.d/poultryd "$ROOT/etc/rc$rl.d/S${S_NN}poultryd"
done
for rl in 0 1 6; do
    run mkdir -p "$ROOT/etc/rc$rl.d"
    run ln -sf ../init.d/poultryd "$ROOT/etc/rc$rl.d/K${K_NN}poultryd"
done

# ---- start -------------------------------------------------------------------
started=no
if [ $NOSTART -eq 0 ] && [ -z "$ROOT" ]; then
    if [ $DRY -eq 1 ]; then echo "[dry-run] /etc/init.d/poultryd start"; started=dry-run
    elif /etc/init.d/poultryd start; then started=yes; else started=FAILED; fi
fi

echo
echo "install: summary"
echo "  version     : $VERSION"
echo "  binaries    : $BIN_DIR/{poultryd,hal_test,test_core}"
echo "  config      : /etc/poultryd/daemon.json (kept if it existed)"
echo "  init        : /etc/init.d/poultryd, rc5 S$S_NN, rc0/1/6 K$K_NN"
echo "  updater     : /usr/local/sbin/poultryd-update.sh"
echo "  started     : $started"
[ "$started" = FAILED ] && exit 1
exit 0

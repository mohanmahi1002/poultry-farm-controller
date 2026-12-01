#!/bin/sh
# poultryd-update.sh - update poultryd from a release tarball (Task 6.2)
#
# ASSUMPTION: the contract's GitHub update flow was not provided. This
# implements the common pattern: GitHub Releases with two assets
#   poultryd-<tag>.tar.gz   and   poultryd-<tag>.tar.gz.sha256
# The tag is given as an argument or taken from the "latest" release.
#
#   poultryd-update.sh [<tag>] [--force] [--tarball FILE --sha256 FILE] [--rollback [DIR]]
#
# Exit codes: 0 updated or already current | 1 preflight failure (nothing changed)
#   2 download/verify failed (nothing changed) | 3 install failed, rolled back
#   4 health check failed, rolled back | 5 rollback FAILED (manual action needed)
# Log: /var/log/poultryd-update.log. Never touches /var/lib/poultryd or settings.

BIN_DIR=/usr/local/bin
SHARE=/usr/local/share/poultryd
BACKUP_ROOT=/var/backups/poultryd
KEEP=3
LOGFILE=/var/log/poultryd-update.log
LOCKDIR=/var/run/poultryd-update.lock
HEALTH_WAIT=15
ROOT=${ROOT:-}                  # staging root for tests only

UPDATE_REPO=
GITHUB_TOKEN=
UPDATE_BASE_URL=
[ -r "$ROOT/etc/poultryd/update.conf" ] && . "$ROOT/etc/poultryd/update.conf"
[ "$UPDATE_REPO" = TODO_USER ] && UPDATE_REPO=

TAG=; FORCE=0; TARBALL=; SHAFILE=; ROLLBACK=0; RB_DIR=
while [ $# -gt 0 ]; do
    case "$1" in
        --force) FORCE=1 ;;
        --tarball) shift; TARBALL=$1 ;;
        --sha256) shift; SHAFILE=$1 ;;
        --rollback) ROLLBACK=1; if [ -n "$2" ] && [ "${2#-}" = "$2" ]; then shift; RB_DIR=$1; fi ;;
        -h|--help) sed -n '2,15p' "$0"; exit 0 ;;
        -*) echo "unknown option $1" >&2; exit 1 ;;
        *) TAG=$1 ;;
    esac
    shift
done

mkdir -p "$(dirname "$ROOT$LOGFILE")" 2>/dev/null
log() { m="$(date '+%Y-%m-%d %H:%M:%S') update: $*"; echo "$m"; echo "$m" >> "$ROOT$LOGFILE" 2>/dev/null; }
installed_version() { cat "$ROOT$SHARE/VERSION" 2>/dev/null || echo none; }

[ -z "$ROOT" ] && [ "$(id -u)" != 0 ] && { echo "must run as root" >&2; exit 1; }
mkdir -p "$(dirname "$ROOT$LOCKDIR")" 2>/dev/null
if ! mkdir "$ROOT$LOCKDIR" 2>/dev/null; then log "another update is running ($LOCKDIR)"; exit 1; fi
WORK=$ROOT/var/tmp/poultryd-update.$$
cleanup() { rmdir "$ROOT$LOCKDIR" 2>/dev/null; rm -rf "$WORK"; }
trap cleanup EXIT INT TERM
mkdir -p "$WORK" || exit 1

svc() { if [ -n "$ROOT" ]; then log "(staging) skip: init $1"; return 0; fi; /etc/init.d/poultryd "$1"; }

port() { p=$(sed -n 's/.*"port"[[:space:]]*:[[:space:]]*\([0-9][0-9]*\).*/\1/p' "$ROOT/etc/poultryd/daemon.json" 2>/dev/null | head -n 1); echo "${p:-8080}"; }
health_body() {
    u="http://127.0.0.1:$(port)/api/health"
    if command -v curl >/dev/null 2>&1; then curl -fsS -m 3 "$u" 2>/dev/null
    elif command -v wget >/dev/null 2>&1; then wget -q -T 3 -O - "$u" 2>/dev/null
    else return 1; fi
}
wait_health() {   # wait_health <expected version or empty>
    i=0
    while [ $i -lt $HEALTH_WAIT ]; do
        b=$(health_body) && [ -n "$b" ] && {
            [ -z "$1" ] && return 0
            case "$b" in *"\"version\":\"$1\""*) return 0 ;; esac   # ASSUMPTION: health has "version"
        }
        sleep 1; i=$((i+1))
    done
    return 1
}

download() {   # download <url> <dest>
    if command -v curl >/dev/null 2>&1; then
        if [ -n "$GITHUB_TOKEN" ]; then
            # Do not put the bearer token in argv (visible in ps). Keep it in a private
            # config file inside WORK; cleanup() removes WORK on every exit path.
            case "$GITHUB_TOKEN" in *[!A-Za-z0-9_]* ) log "GITHUB_TOKEN contains unsupported characters"; return 1 ;; esac
            authcfg="$WORK/curl-auth.conf"
            (umask 077; printf 'header = "Authorization: Bearer %s"\n' "$GITHUB_TOKEN" > "$authcfg") || return 1
            chmod 0600 "$authcfg" || return 1
            curl --config "$authcfg" -fsSL -o "$2" "$1"
        else
            curl -fsSL -o "$2" "$1"
        fi
    elif command -v wget >/dev/null 2>&1; then
        if [ -n "$GITHUB_TOKEN" ]; then
            # BusyBox/GNU wget exposes --header arguments in process listings; fail
            # closed rather than leak a private token. Use curl for private releases.
            log "authenticated downloads require curl so the token is not exposed in ps"
            return 1
        else
            wget -q -O "$2" "$1"
        fi
    else log "neither curl nor wget available"; return 1; fi
}

# ---- payload install / restore ----------------------------------------------
install_payload() {   # install_payload <dir with bin/ init/ VERSION>
    d=$1
    for b in poultryd hal_test test_core; do
        [ -f "$d/bin/$b" ] || continue
        cp "$d/bin/$b" "$ROOT$BIN_DIR/$b.new" && chmod 0755 "$ROOT$BIN_DIR/$b.new" && mv "$ROOT$BIN_DIR/$b.new" "$ROOT$BIN_DIR/$b" || return 1
    done
    if [ -f "$d/init/poultryd" ]; then
        agent=$(sed -n 's/^# X-Start-Before:[[:space:]]*//p' "$ROOT/etc/init.d/poultryd" 2>/dev/null | head -n 1)
        sed "s/@CLOUD_AGENT@/$agent/" "$d/init/poultryd" > "$ROOT/etc/init.d/poultryd.new" && chmod 0755 "$ROOT/etc/init.d/poultryd.new" && mv "$ROOT/etc/init.d/poultryd.new" "$ROOT/etc/init.d/poultryd" || return 1
    fi
    [ -f "$d/update.sh" ] && { cp "$d/update.sh" "$ROOT/usr/local/sbin/poultryd-update.sh.new" && chmod 0755 "$ROOT/usr/local/sbin/poultryd-update.sh.new" && mv "$ROOT/usr/local/sbin/poultryd-update.sh.new" "$ROOT/usr/local/sbin/poultryd-update.sh"; }
    [ -f "$d/VERSION" ] && cp "$d/VERSION" "$ROOT$SHARE/VERSION"
    return 0
}

make_backup() {   # prints the backup dir
    b=$ROOT$BACKUP_ROOT/$(date '+%Y%m%d-%H%M%S')-$(installed_version)
    mkdir -p "$b/bin" "$b/init" || return 1
    for f in poultryd hal_test test_core; do [ -f "$ROOT$BIN_DIR/$f" ] && cp -p "$ROOT$BIN_DIR/$f" "$b/bin/$f"; done
    [ -f "$ROOT/etc/init.d/poultryd" ] && cp -p "$ROOT/etc/init.d/poultryd" "$b/init/poultryd"
    [ -f "$ROOT$SHARE/VERSION" ] && cp -p "$ROOT$SHARE/VERSION" "$b/VERSION"
    [ -f "$ROOT/etc/poultryd/daemon.json" ] && cp -p "$ROOT/etc/poultryd/daemon.json" "$b/daemon.json.copy"   # copy only
    echo "$b"
}

prune_backups() {
    n=0
    for d in $(ls -1d "$ROOT$BACKUP_ROOT"/*/ 2>/dev/null | sort -r); do
        n=$((n+1)); [ $n -gt $KEEP ] && rm -rf "$d"
    done
}

do_rollback() {   # do_rollback <backup dir>
    log "rolling back from $1"
    svc stop
    install_payload "$1" && svc start && wait_health "" && { log "rollback OK (version $(installed_version))"; return 0; }
    log "ROLLBACK FAILED: manual action needed, backup is in $1"
    return 1
}

# ---- manual rollback ----------------------------------------------------------
if [ $ROLLBACK -eq 1 ]; then
    [ -z "$RB_DIR" ] && RB_DIR=$(ls -1d "$ROOT$BACKUP_ROOT"/*/ 2>/dev/null | sort | tail -n 1)
    RB_DIR=${RB_DIR%/}
    [ -d "$RB_DIR/bin" ] || { log "no backup found"; exit 1; }
    do_rollback "$RB_DIR" && exit 0 || exit 5
fi

# ---- resolve release ------------------------------------------------------------
CUR=$(installed_version)
log "start; installed version: $CUR"
if [ -z "$TARBALL" ]; then
    [ -n "$UPDATE_REPO" ] || [ -n "$UPDATE_BASE_URL" ] || { log "UPDATE_REPO is TODO_USER in /etc/poultryd/update.conf"; exit 1; }
    if [ -z "$TAG" ]; then
        download "https://api.github.com/repos/$UPDATE_REPO/releases/latest" "$WORK/latest.json" || { log "cannot query latest release"; exit 2; }
        TAG=$(sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$WORK/latest.json" | head -n 1)
        [ -n "$TAG" ] || { log "no tag_name in release answer"; exit 2; }
    fi
    case "$TAG" in
        ''|.*|*[!A-Za-z0-9._-]*|*..*) log "refusing unsafe release tag (allowed: A-Z a-z 0-9 . _ -; no leading dot or ..)"; exit 2 ;;
    esac
    if [ "$TAG" = "$CUR" ] && [ $FORCE -eq 0 ]; then log "already at $CUR"; exit 0; fi
    BASE=${UPDATE_BASE_URL:-https://github.com/$UPDATE_REPO/releases/download/$TAG}
    TARBALL=$WORK/poultryd-$TAG.tar.gz; SHAFILE=$WORK/poultryd-$TAG.tar.gz.sha256
    log "downloading $TAG"
    download "$BASE/poultryd-$TAG.tar.gz" "$TARBALL"        || { log "download failed (busybox wget often lacks HTTPS: use curl or --tarball)"; exit 2; }
    download "$BASE/poultryd-$TAG.tar.gz.sha256" "$SHAFILE" || { log "sha256 download failed"; exit 2; }
fi
[ -f "$TARBALL" ] && [ -f "$SHAFILE" ] || { log "tarball or sha256 file missing"; exit 1; }

# ---- verify (the .sha256 holds "<hash>  <filename>"; filename may differ) --------
want=$(awk '{print $1; exit}' "$SHAFILE")
got=$(sha256sum "$TARBALL" | awk '{print $1}')
if [ -z "$want" ] || [ "$want" != "$got" ]; then log "SHA256 MISMATCH (want $want got $got): aborting, nothing changed"; exit 2; fi
log "sha256 OK"

mkdir "$WORK/x" && tar -xzf "$TARBALL" -C "$WORK/x" || { log "cannot extract"; exit 2; }
PKG=$(ls -1d "$WORK"/x/*/ | head -n 1); PKG=${PKG%/}
[ -f "$PKG/bin/poultryd" ] && [ -f "$PKG/VERSION" ] || { log "package layout invalid"; exit 2; }
NEW=$(cat "$PKG/VERSION")
if [ "$NEW" = "$CUR" ] && [ $FORCE -eq 0 ]; then log "package is $NEW, already installed"; exit 0; fi

# optional pre-flight: the new binary must pass its own sim self test (no hardware writes)
if [ -z "$ROOT" ] && [ "${SELFTEST_CHECK:-1}" = 1 ]; then
    chmod +x "$PKG/bin/poultryd"
    "$PKG/bin/poultryd" --sim --selftest >/dev/null 2>&1 || { log "new binary failed --sim --selftest: aborting, nothing changed"; exit 1; }
fi

# ---- backup, stop, install, start, check -----------------------------------------
BK=$(make_backup) || { log "backup failed: aborting"; exit 1; }
log "backup in $BK"
svc stop
if ! install_payload "$PKG"; then
    log "install failed"; do_rollback "$BK" && exit 3 || exit 5
fi
log "installed $NEW, starting"
if svc start && wait_health "$NEW"; then
    log "update OK: $CUR -> $NEW"; prune_backups; exit 0
fi
log "health check failed (expected version $NEW)"
do_rollback "$BK" && exit 4 || exit 5

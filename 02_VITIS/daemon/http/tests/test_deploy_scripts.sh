#!/bin/sh
# Staging-only regression checks for install/update safety. Does not touch /etc.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
PKG="$TMP/pkg"; ROOT="$TMP/root"
mkdir -p "$PKG/bin" "$PKG/init" "$PKG/config" "$ROOT/etc/poultryd"
printf 'simulated daemon payload\n' > "$PKG/bin/poultryd"
cat > "$PKG/init/poultryd" <<'EOS'
#!/bin/sh
exit 0
EOS
cat > "$PKG/config/daemon.json.template" <<'EOS'
{"http":{"bind":"127.0.0.1","port":8080},"_comment":"no TODO_USER in active config"}
EOS
printf 'fix10-test\n' > "$PKG/VERSION"
cp "$HERE/deploy/update.sh" "$PKG/update.sh"
cp "$HERE/deploy/install.sh" "$PKG/install.sh"
chmod 0755 "$PKG/install.sh" "$PKG/update.sh" "$PKG/init/poultryd"
(cd "$PKG" && sha256sum bin/poultryd init/poultryd config/daemon.json.template VERSION update.sh > SHA256SUMS)

run_install() {
    ROOT="$ROOT" POULTRYD_ALLOW_ARCH=1 "$PKG/install.sh" --dry-run --no-start > "$TMP/install.out" 2>&1
}
if run_install && grep -q 'package checksums OK' "$TMP/install.out"; then
    echo 'PASS install accepts unmodified package with matching SHA256SUMS'
else
    echo 'FAIL install accepts unmodified package'; cat "$TMP/install.out"; exit 1
fi
printf 'tampered\n' >> "$PKG/bin/poultryd"
if run_install; then
    echo 'FAIL install accepted a mismatched SHA256SUMS'; cat "$TMP/install.out"; exit 1
else
    rc=$?
    if [ "$rc" -eq 1 ] && grep -q 'SHA256SUMS mismatch' "$TMP/install.out"; then
        echo 'PASS install stops on SHA256SUMS mismatch'
    else
        echo 'FAIL wrong result for checksum mismatch'; cat "$TMP/install.out"; exit 1
    fi
fi
if ROOT="$ROOT" POULTRYD_ALLOW_ARCH=1 POULTRYD_SKIP_SHA=1 "$PKG/install.sh" --dry-run --no-start > "$TMP/install-skip.out" 2>&1 && grep -q 'checksums were not verified' "$TMP/install-skip.out"; then
    echo 'PASS explicit POULTRYD_SKIP_SHA=1 override is reported'
else
    echo 'FAIL explicit checksum override'; cat "$TMP/install-skip.out"; exit 1
fi

# Unsafe release tags must be rejected before any network download.
mkdir -p "$ROOT/etc/poultryd"
printf 'UPDATE_BASE_URL=https://example.invalid/releases\n' > "$ROOT/etc/poultryd/update.conf"
for tag in '../escape' '.hidden' 'bad/tag' 'two..dots' 'bad tag'; do
    if ROOT="$ROOT" "$HERE/deploy/update.sh" "$tag" > "$TMP/update.out" 2>&1; then
        echo "FAIL update accepted unsafe tag: $tag"; cat "$TMP/update.out"; exit 1
    fi
    if ! grep -q 'refusing unsafe release tag' "$TMP/update.out"; then
        echo "FAIL update failed for a reason other than tag validation: $tag"; cat "$TMP/update.out"; exit 1
    fi
done
echo 'PASS update rejects five unsafe tag forms before download'

# Static guard: an auth token may be written to a private curl config, but not an argv header.
if grep -Eq 'curl[^\n]*(Authorization: Bearer|GITHUB_TOKEN)' "$HERE/deploy/update.sh"; then
    echo 'FAIL update script places token on curl argv'; exit 1
fi
if grep -q 'curl --config "$authcfg"' "$HERE/deploy/update.sh" && grep -q 'chmod 0600 "$authcfg"' "$HERE/deploy/update.sh"; then
    echo 'PASS authenticated curl uses a private 0600 config file'
else
    echo 'FAIL authenticated curl config file missing'; exit 1
fi

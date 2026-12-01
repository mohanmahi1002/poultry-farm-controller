#!/bin/sh
# Build statically linked ARM curl for the MYIR Zynq-7020 target.
# This script intentionally requires an owner-supplied SDK/toolchain, curl source,
# static TLS library prefix, and CA bundle. It never downloads software itself.
set -eu
: "${CC:?Set CC to the PetaLinux 2024.2 SDK ARM C compiler (or arm-linux-gnueabihf-gcc).}"
: "${SYSROOT:?Set SYSROOT to the board-matching SDK sysroot.}"
: "${CURL_SOURCE:?Set CURL_SOURCE to a local curl source directory.}"
: "${TLS_BACKEND:?Set TLS_BACKEND to openssl or mbedtls.}"
: "${TLS_PREFIX:?Set TLS_PREFIX to the matching static TLS library prefix.}"
: "${CA_BUNDLE_SRC:?Set CA_BUNDLE_SRC to a trusted CA bundle file.}"
OUT_DIR=${OUT_DIR:-"$(pwd)/arm-curl-out"}
HOST_TRIPLET=${HOST_TRIPLET:-arm-linux-gnueabihf}
case "$TLS_BACKEND" in openssl) TLS_OPT="--with-openssl=$TLS_PREFIX";; mbedtls) TLS_OPT="--with-mbedtls=$TLS_PREFIX";; *) echo "TLS_BACKEND must be openssl or mbedtls" >&2; exit 2;; esac
[ -x "$(command -v "$CC" 2>/dev/null || printf '%s' "$CC")" ] || { echo "ARM compiler not executable: $CC" >&2; exit 1; }
[ -d "$SYSROOT" ] || { echo "SDK sysroot does not exist: $SYSROOT" >&2; exit 1; }
[ -f "$CURL_SOURCE/configure" ] || { echo "CURL_SOURCE must point to unpacked curl source (configure missing)" >&2; exit 1; }
[ -f "$CA_BUNDLE_SRC" ] || { echo "CA_BUNDLE_SRC missing: $CA_BUNDLE_SRC" >&2; exit 1; }
mkdir -p "$OUT_DIR"
BUILD_DIR="$OUT_DIR/build"
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"
CFLAGS="--sysroot=$SYSROOT -O2 -fno-ident"
CPPFLAGS="--sysroot=$SYSROOT -I$TLS_PREFIX/include"
LDFLAGS="--sysroot=$SYSROOT -static -L$TLS_PREFIX/lib"
export CC CFLAGS CPPFLAGS LDFLAGS
"$CURL_SOURCE/configure" --host="$HOST_TRIPLET" --with-sysroot="$SYSROOT" \
  --disable-shared --enable-static --disable-ldap --disable-ldaps \
  --disable-rtsp --disable-dict --disable-telnet --disable-tftp \
  --disable-pop3 --disable-imap --disable-smb --disable-gopher \
  --disable-mqtt --disable-manual --disable-libcurl-option \
  --enable-http --enable-proxy --with-ca-bundle=/etc/ssl/certs/ca-certificates.crt \
  $TLS_OPT
make -j"${JOBS:-2}"
install -m 0755 src/curl "$OUT_DIR/curl"
install -m 0644 "$CA_BUNDLE_SRC" "$OUT_DIR/ca-certificates.crt"
file "$OUT_DIR/curl" 2>/dev/null || true
printf '\nBuilt files (verify ARM architecture and static linkage before copying):\n%s\n%s\n' "$OUT_DIR/curl" "$OUT_DIR/ca-certificates.crt"
printf 'Copy with WinSCP to /usr/local/bin/curl and /etc/ssl/certs/ca-certificates.crt.\n'

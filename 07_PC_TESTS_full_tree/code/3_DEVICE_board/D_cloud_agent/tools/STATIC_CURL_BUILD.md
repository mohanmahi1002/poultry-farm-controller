# Static ARM curl for verified Apps Script HTTPS

**Cross-build status for this delivery: NOT RUN.** No ARM cross-toolchain or PetaLinux SDK was present in the host environment. There is deliberately no x86 curl binary packaged as a board executable.

The MYIR board facts supplied by the owner say BusyBox `wget` has no HTTPS, `ssl_client` is absent, and `curl` is not installed. The agent therefore refuses Google HTTPS until a verified HTTPS client and CA bundle are installed. It never turns off certificate verification.

## Build on a Linux SDK host

1. Install/source the **PetaLinux 2024.2 SDK built for this exact image**, or use a compatible `arm-linux-gnueabihf` toolchain. A typical SDK provides an `environment-setup-*` script; source the actual one supplied by your SDK, do not guess its name.
2. Obtain the curl source and either OpenSSL or mbedTLS source/build that matches the target sysroot. Build/install the TLS library as static `.a` libraries for the same ARM ABI. Do not mix a hard-float and soft-float ABI.
3. Obtain a trusted CA root bundle from your OS/vendor source and verify its provenance and currency. Set `CA_BUNDLE_SRC` to that file.
4. Run, adjusting paths and triplet to the actual toolchain:

```sh
. /path/to/petalinux-sdk/environment-setup-cortexa9t2hf-neon-xilinx-linux-gnueabi
export CC="$CC"
export SYSROOT="$SDKTARGETSYSROOT"
export CURL_SOURCE=/path/to/curl-source
export TLS_BACKEND=openssl       # or mbedtls
export TLS_PREFIX=/path/to/arm-static-tls-prefix
export CA_BUNDLE_SRC=/path/to/verified/ca-certificates.crt
export HOST_TRIPLET=arm-xilinx-linux-gnueabi
export OUT_DIR="$PWD/arm-curl-out"
./03_BOARD/tools/build-static-curl-arm.sh
```

`CC`, `SYSROOT`, `TLS_PREFIX`, and `HOST_TRIPLET` above are examples of variable locations, not guaranteed PetaLinux SDK values. Confirm the compiler's target triple and sysroot before building. The script does not fetch code or invent a certificate bundle.

5. On the build host verify `file arm-curl-out/curl`, the ELF machine/ABI with `readelf -h`, and dynamic dependencies with `readelf -d`. It must be ARM for the board and statically linked. Verify `arm-curl-out/curl --version` reports the intended TLS backend.
6. Use WinSCP to copy `curl` to `/usr/local/bin/curl` and CA bundle to `/etc/ssl/certs/ca-certificates.crt`. In PuTTY:

```sh
chmod 0755 /usr/local/bin/curl
chmod 0644 /etc/ssl/certs/ca-certificates.crt
/usr/local/bin/curl --version
/usr/local/bin/curl -q -sS --cacert /etc/ssl/certs/ca-certificates.crt --max-time 15 https://script.google.com/macros/s/DEPLOYMENT_ID/exec
```

Use the actual deployment URL. The final command is a TLS verification check only; it does not send a device key or modify cloud state.

The `agent.conf` settings are `http_client=/usr/local/bin/curl` and `ca_bundle=/etc/ssl/certs/ca-certificates.crt`. The agent invokes curl with `-q` (ignores curlrc), `-L`, `--cacert`, `--max-time`, `--data-binary`, and HTTPS-only redirect restrictions. Do not add `-k`, `--insecure`, or disable peer/host verification.

#!/bin/sh
# Run each available host suite independently and print one summary.
# Live daemon tree is daemon/; C_daemon/ remains archived/read-only.
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
BOARD_ROOT=$(CDPATH= cd -- "$HERE/.." && pwd)
PROJECT_ROOT=$(CDPATH= cd -- "$BOARD_ROOT/../.." && pwd)
LOGDIR=${LOGDIR:-"${TMPDIR:-/tmp}/poultry-e2e-$(date +%Y%m%d-%H%M%S)-$$"}
FAST_TIMEOUT=${FAST_TIMEOUT:-240}
HTTP_TIMEOUT=${HTTP_TIMEOUT:-480}
APP_TIMEOUT=${APP_TIMEOUT:-180}
WEB_DIR="$PROJECT_ROOT/code/1_WEBSITE_github_pages"
ETH_DIR="$BOARD_ROOT/E_hmi_lan/eth"
mkdir -p "$LOGDIR" || exit 2
PASS=0; FAIL=0; NOTRUN=0
cleanup() { make -C "$ETH_DIR" clean >/dev/null 2>&1 || true; }
trap cleanup EXIT HUP INT TERM
run_one() {
    name=$1; limit=$2; shift 2
    log="$LOGDIR/$name.log"
    printf '\n== %s (timeout %ss) ==\n' "$name" "$limit"
    if command -v timeout >/dev/null 2>&1; then
        timeout --foreground "$limit" "$@" >"$log" 2>&1
        rc=$?
    else
        "$@" >"$log" 2>&1
        rc=$?
    fi
    if [ "$rc" -eq 0 ]; then PASS=$((PASS+1)); printf 'PASS  %s\n' "$name"
    elif [ "$rc" -eq 124 ] || [ "$rc" -eq 77 ]; then NOTRUN=$((NOTRUN+1)); printf 'NOT RUN  %s (exit %s)\n' "$name" "$rc"
    else FAIL=$((FAIL+1)); printf 'FAIL  %s (exit %s)\n' "$name" "$rc"; fi
    tail -n 6 "$log"
}
run_one daemon-test-fast "$FAST_TIMEOUT" make -C "$HERE" test-fast
run_one daemon-test-http "$HTTP_TIMEOUT" make -C "$HERE" test-http
run_one apps-script-harness "$APP_TIMEOUT" node "$PROJECT_ROOT/code/2_BACKEND_google_apps_script/test/gas_harness.js"
if node -e "require.resolve('jsdom')" >/dev/null 2>&1; then
    run_one website-jsdom-browser "$APP_TIMEOUT" node "$WEB_DIR/web/test/web_test.js"
else
    NOTRUN=$((NOTRUN+1)); printf '\nNOT RUN  website-jsdom-browser (jsdom@24.1.3 not installed; run npm install in %s)\n' "$WEB_DIR"
fi
run_one website-static-contract "$APP_TIMEOUT" node "$WEB_DIR/web/test/contract_static_test.js"
run_one cloud-agent-mock "$APP_TIMEOUT" python3 "$BOARD_ROOT/D_cloud_agent/agent_it.py"
run_one cloud-agent-real-daemon-sim "$HTTP_TIMEOUT" python3 "$BOARD_ROOT/D_cloud_agent/agent_real_it.py"
run_one hmi-mock-and-real-daemon-sim "$HTTP_TIMEOUT" python3 "$BOARD_ROOT/E_hmi_lan/tools/selftest.py"
run_one eth-control-build "$APP_TIMEOUT" make -C "$ETH_DIR" clean all
run_one eth-control-loopback "$APP_TIMEOUT" python3 "$ETH_DIR/tests/test_eth_ctrl.py"
run_one deploy-script-safety "$APP_TIMEOUT" sh "$HERE/http/tests/test_deploy_scripts.sh"
printf '\nSUMMARY: %s PASS, %s FAIL, %s TIMEOUT/NOT RUN\n' "$PASS" "$FAIL" "$NOTRUN"
printf 'Logs: %s\n' "$LOGDIR"
[ "$FAIL" -eq 0 ]

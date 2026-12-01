#!/bin/sh
# Fails if TODO_FROM_XSA survives OUTSIDE comments in system-user.dtsi.
cd "$(dirname "$0")/.." || exit 2
LIVE=$(sed -e ':a;s:/\*[^*]*\*\+\([^/*][^*]*\*\+\)*/::g;/\/\*/{N;ba}' -e 's://.*$::' system-user.dtsi | grep -n TODO_FROM_XSA)
if [ -n "$LIVE" ]; then echo "$LIVE"; echo "FAIL: unresolved TODO_FROM_XSA"; exit 1; fi
echo "OK: no live TODO_FROM_XSA tokens"

#!/bin/sh
# Run the poultry failsafe testbench with an installed open-source simulator.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
RTL="$HERE/poultry_failsafe.v"
TB="$HERE/poultry_failsafe_tb.v"
OUT=${TMPDIR:-/tmp}/poultry-failsafe-tb-$$
cleanup() { rm -rf "$OUT"; }
trap cleanup EXIT HUP INT TERM
mkdir -p "$OUT"
if command -v iverilog >/dev/null 2>&1 && command -v vvp >/dev/null 2>&1; then
    iverilog -g2012 -Wall -s poultry_failsafe_tb -o "$OUT/failsafe.vvp" "$RTL" "$TB"
    vvp "$OUT/failsafe.vvp"
elif command -v verilator >/dev/null 2>&1; then
    verilator --binary --timing --assert -Wall -Wno-fatal --top-module poultry_failsafe_tb \
        --Mdir "$OUT/obj_dir" "$RTL" "$TB"
    "$OUT/obj_dir/Vpoultry_failsafe_tb"
else
    echo "NOT RUN: install Icarus Verilog (iverilog + vvp) or Verilator, then rerun $0" >&2
    exit 77
fi

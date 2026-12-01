#!/bin/sh
# Vivado XSim fallback when Icarus Verilog / Verilator is unavailable.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT=${TMPDIR:-/tmp}/poultry-failsafe-xsim-$$
trap 'rm -rf "$OUT"' EXIT HUP INT TERM
mkdir -p "$OUT"
cd "$OUT"
xvlog -sv "$HERE/poultry_failsafe.v" "$HERE/poultry_failsafe_tb.v"
xelab poultry_failsafe_tb -s poultry_failsafe_tb_sim
xsim poultry_failsafe_tb_sim -runall

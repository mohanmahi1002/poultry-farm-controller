#!/bin/sh
# Fail the PetaLinux preflight while hardware-specific values are unresolved.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/.." && pwd)
BOARD=$(CDPATH= cd -- "$ROOT/.." && pwd)
failed=0
check_file() {
  f=$1
  [ -f "$f" ] || { echo "BLOCKED: missing $f"; failed=1; return; }
  if grep -nE 'TODO_(USER|FROM_XSA)' "$f" >/tmp/poultry-todo.$$ 2>/dev/null; then
    echo "BLOCKED: unresolved hardware values in $f"
    sed 's/^/  /' /tmp/poultry-todo.$$
    failed=1
  fi
  rm -f /tmp/poultry-todo.$$
}
check_file "$ROOT/system-user.dtsi"
check_file "$BOARD/A_vivado_fpga/task1_build_and_pins/vivado/pins.xdc"
check_file "$BOARD/daemon/http/deploy/daemon.json.template"
if [ ! -f "$BOARD/toolchain.env" ]; then echo "BLOCKED: toolchain.env missing"; failed=1; fi
if [ "$failed" -ne 0 ]; then
  echo "PetaLinux preflight BLOCKED. Fill values from the actual MYIR schematic/XSA; do not guess."
  exit 1
fi
echo "TODO check passed. Continue only after verifying the generated XSA and board pin map."

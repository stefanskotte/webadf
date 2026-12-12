#!/bin/bash
# build.sh: rebuilds rev E's board from ../../rev-d/rev-d.kicad_pcb, step by step, in a temporary folder, and compares its copper
# and placement with the committed board. The committed board is never written; exit 0 means the two are the same.
#   build.sh [--keep DIR]   also copies the rebuilt board to DIR
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; rev="$(dirname "$here")"; hw="$(dirname "$rev")"
PY=/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
K=/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
export PYTHONDONTWRITEBYTECODE=1
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
w="$tmp/rev-e"; mkdir "$w"
cp "$rev"/*.kicad_{pro,dru,sch,sym} "$rev"/*-lib-table "$rev/reg_pattern.py" "$w/"
cp -R "$rev/rev-e-lib.pretty" "$w/"; cp -R "$hw/wifi-floppy-lib.pretty" "$hw/wifi-floppy-lib.kicad_sym" "$tmp/"
sed 's/rev-d/rev-e/g; s/ROM\\nREV D"/ROM\\nREV E"/' "$hw/rev-d/rev-d.kicad_pcb" > "$w/rev-e.kicad_pcb"
export PCB="$w/rev-e.kicad_pcb"
$K sch export netlist --format kicadsexpr -o "$tmp/net" "$w/rev-e.kicad_sch" >"$tmp/log" 2>&1
for s in e1_module e1b_clean e2_u1 e3_parts e4_radio e5_headers e6_silk e7_sync e8_corners; do
  a=(); [ $s = e7_sync ] && a=("$tmp/net")
  "$PY" "$here/$s.py" ${a[@]+"${a[@]}"} >"$tmp/log" 2>&1 || { echo "step $s failed:" >&2; cat "$tmp/log" >&2; exit 1; }
  echo "$s done"
done
[ "${1:-}" = --keep ] && cp "$PCB" "$2/rev-e.kicad_pcb"
h() { "$PY" "$here/board_hash.py" "$1" 2>/dev/null | grep '^HASH'; }
new="$(h "$PCB")"; old="$(h "$rev/rev-e.kicad_pcb")"
echo "rebuilt:   $new"; echo "committed: $old"
[ "$new" = "$old" ] && echo "same copper and placement" || { echo "DIFFERENT" >&2; exit 1; }

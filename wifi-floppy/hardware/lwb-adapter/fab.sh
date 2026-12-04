#!/bin/bash
# fab.sh: every output from the same board and schematic, in one go, so they never drift apart (operator 2026-12-03:
# "gerbers and that should always be in sync"). Run after ANY change to the board or the sheets:
#   lwb-adapter-schematic.pdf, jlc/ (gerbers, JLC BOM, CPL, report), BOM.csv, lwb-adapter-kicad-project.zip (which carries all of them),
# then checks that the zip's board and sheets are byte-identical to the ones the gerbers were made from.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; cd "$here"
K=/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
PY=/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
quiet() { grep -v "wxApp\|memory leak\|Debug" || true; }
$K sch export pdf lwb-adapter.kicad_sch -o lwb-adapter-schematic.pdf >/dev/null 2>&1
$PY gen_jlc.py . 2>&1 | quiet | grep -E "^(Gerbers|BOM|CPL):|NOT PLACED|^  [A-Z]+[0-9]+ \(" || true
$PY gen_bom.py 2>&1 | quiet
./package.sh >/dev/null
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
unzip -q lwb-adapter-kicad-project.zip -d "$tmp"
bad=0
for f in lwb-adapter.kicad_pcb lwb-adapter.kicad_sch lwb-adapter.kicad_pro lwb-adapter-schematic.pdf \
         BOM.csv jlc/lwb-adapter-gerbers.zip jlc/lwb-adapter-bom.csv jlc/lwb-adapter-cpl.csv; do
  cmp -s "$f" "$tmp/lwb-adapter/$f" || { echo "OUT OF SYNC: $f" >&2; bad=1; }
done
[ $bad = 0 ] && echo "in sync: project zip, gerbers, BOM, CPL, BOM.csv and schematic PDF from board $(shasum lwb-adapter.kicad_pcb | cut -c1-12)"
exit $bad

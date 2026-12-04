#!/bin/bash
# Builds rev-e-kicad-project.zip: the project with its libraries inside, openable anywhere with KiCad 10.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
out="$tmp/rev-e"
mkdir "$out"
cd "$here"
cp rev-e.kicad_pro rev-e.kicad_dru rev-e.kicad_sch mcu.kicad_sch support.kicad_sch rom-link.kicad_sch rev-e.kicad_pcb \
   rev-e-lib.kicad_sym rev-e-schematic.pdf README.md BOM.csv "$out/"
cp -R jlc "$out/"
cp -R rev-e-lib.pretty "$out/"
cp ../wifi-floppy-lib.kicad_sym ../NOTICE.md ../KICAD-LIBRARY-LICENSE.md ../LICENSE "$out/"
cp -R ../wifi-floppy-lib.pretty "$out/"
sed 's#${KIPRJMOD}/\.\./#${KIPRJMOD}/#' sym-lib-table > "$out/sym-lib-table"
sed 's#${KIPRJMOD}/\.\./#${KIPRJMOD}/#' fp-lib-table > "$out/fp-lib-table"
if grep -q '\.\./' "$out/sym-lib-table" "$out/fp-lib-table"; then echo "library table still points outside" >&2; exit 1; fi
rm -f "$here/rev-e-kicad-project.zip"
(cd "$tmp" && zip -qr -X "$here/rev-e-kicad-project.zip" rev-e)
echo "$here/rev-e-kicad-project.zip"

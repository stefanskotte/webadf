#!/bin/bash
# Builds rev-d-kicad-project.zip: the project with its libraries inside, openable anywhere with KiCad 10.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
out="$tmp/rev-d"
mkdir "$out"
cd "$here"
cp rev-d.kicad_pro rev-d.kicad_dru rev-d.kicad_sch mcu.kicad_sch support.kicad_sch rom-link.kicad_sch rev-d.kicad_pcb \
   rev-d-lib.kicad_sym rev-d-schematic.pdf README.md BOM.csv "$out/"
cp -R jlc "$out/"
cp -R rev-d-lib.pretty "$out/"
cp ../wifi-floppy-lib.kicad_sym ../NOTICE.md ../KICAD-LIBRARY-LICENSE.md ../LICENSE "$out/"
cp -R ../wifi-floppy-lib.pretty "$out/"
sed 's#${KIPRJMOD}/\.\./#${KIPRJMOD}/#' sym-lib-table > "$out/sym-lib-table"
sed 's#${KIPRJMOD}/\.\./#${KIPRJMOD}/#' fp-lib-table > "$out/fp-lib-table"
if grep -q '\.\./' "$out/sym-lib-table" "$out/fp-lib-table"; then echo "library table still points outside" >&2; exit 1; fi
rm -f "$here/rev-d-kicad-project.zip"
(cd "$tmp" && zip -qr -X "$here/rev-d-kicad-project.zip" rev-d)
echo "$here/rev-d-kicad-project.zip"

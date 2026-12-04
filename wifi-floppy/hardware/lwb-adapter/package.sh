#!/bin/bash
# Builds lwb-adapter-kicad-project.zip: the project with its libraries inside, openable anywhere with KiCad 10.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
out="$tmp/lwb-adapter"
mkdir "$out"
cd "$here"
cp lwb-adapter.kicad_pro lwb-adapter.kicad_sch lwb-adapter.kicad_pcb lwb-adapter-lib.kicad_sym lwb-adapter-schematic.pdf README.md BOM.csv "$out/"
cp -R jlc "$out/"
cp -R lwb-adapter-lib.pretty "$out/"
cp ../NOTICE.md ../KICAD-LIBRARY-LICENSE.md ../LICENSE "$out/"
sed 's#${KIPRJMOD}/\.\./#${KIPRJMOD}/#' sym-lib-table > "$out/sym-lib-table"
sed 's#${KIPRJMOD}/\.\./#${KIPRJMOD}/#' fp-lib-table > "$out/fp-lib-table"
if grep -q '\.\./' "$out/sym-lib-table" "$out/fp-lib-table"; then echo "library table still points outside" >&2; exit 1; fi
rm -f "$here/lwb-adapter-kicad-project.zip"
(cd "$tmp" && zip -qr -X "$here/lwb-adapter-kicad-project.zip" lwb-adapter)
echo "$here/lwb-adapter-kicad-project.zip"

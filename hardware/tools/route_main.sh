#!/bin/bash
# Places and routes the main board (Pico 2 W carrier): generate, Freerouting, pour ground on both layers, DRC.
# Usage: route_main.sh [work dir]. Copy <work dir>/final.kicad_pcb into main-board/ if the result is good.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"; P="$HERE/../main-board"; W="${1:-$P/.route}"; mkdir -p "$W"
KPY=/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
FR="${FR:-/Applications/freerouting.app/Contents/MacOS/freerouting}"
K=/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
rules() { cp "$HERE/main.kicad_pro.template" "${1%.kicad_pcb}.kicad_pro"; }
cd "$P"
[ -n "${SKIPGEN:-}" ] || $KPY "$HERE/gen_main_pcb.py" 2>/dev/null | tail -1
cp main-board.kicad_pcb "$W/b.kicad_pcb"; rules "$W/b.kicad_pcb"
$KPY "$HERE/route_board.py" dsn "$W/b.kicad_pcb" 2>/dev/null | tail -1
$FR -de "$W/b.dsn" -do "$W/r.ses" -mp 20 -mt 1 > "$W/r.log" 2>&1
[ -s "$W/r.ses" ] || { echo "Freerouting saved no session, see $W/r.log"; exit 1; }
grep -oE '[0-9]+ unrouted' "$W/r.log" | tail -1
$KPY "$HERE/route_board.py" ses "$W/b.kicad_pcb" "$W/r.ses" 2>/dev/null | tail -1
cp "$W/b.kicad_pcb" "$W/final.kicad_pcb"; rules "$W/final.kicad_pcb"
$KPY "$HERE/route_board.py" pour "$W/final.kicad_pcb" 2>/dev/null | tail -1
rules "$W/final.kicad_pcb"
$KPY "$HERE/tidy_tracks.py" "$W/final.kicad_pcb" 2>/dev/null | tail -1   # merge split pieces, one width per class
rules "$W/final.kicad_pcb"
$K pcb drc --severity-error -o "$W/final.rpt" "$W/final.kicad_pcb" 2>/dev/null | grep -i found

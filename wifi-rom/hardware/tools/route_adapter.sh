#!/bin/bash
# Places and routes the ROM adapter in repeated rounds. Freerouting occasionally saves an empty
# session on longer runs, so each round is short and an empty result is simply retried with fewer passes.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"; P="$HERE/../rom-adapter"; W="${1:-$P/.route}"; mkdir -p "$W"
KPY=/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
FR="${FR:-/Applications/freerouting.app/Contents/MacOS/freerouting}"
cd "$P"
[ -n "${SKIPGEN:-}" ] || $KPY "$HERE/gen_adapter_pcb.py" 2>/dev/null | tail -1   # SKIPGEN=1 reuses the generated board, e.g. for parallel tries
cp "${SRC:-rom-adapter.kicad_pcb}" "$W/b.kicad_pcb"   # SRC= routes another generated board
# The board's rules live in the project file, and KiCad falls back to 0.2 mm defaults without it.
rules() { cp "$HERE/adapter.kicad_pro.template" "${1%.kicad_pcb}.kicad_pro"; }
for round in 1 2 3 4 5 6; do
  rules "$W/b.kicad_pcb"
  $KPY "$HERE/route_board.py" dsn "$W/b.kicad_pcb" 2>/dev/null | tail -1
  got=0
  for mp in ${MPS:-12 9 6 4}; do   # MPS= varies Freerouting's pass schedule, for parallel tries
    rm -f "$W/r.ses"
    $FR -de "$W/b.dsn" -do "$W/r.ses" -mp $mp -mt 1 > "$W/r$round.log" 2>&1
    if [ -s "$W/r.ses" ]; then got=1; break; fi
    echo "round $round: empty session at mp=$mp"
  done
  [ $got = 1 ] || break
  n=$(grep -oE '[0-9]+ unrouted' "$W/r$round.log" | tail -1 | cut -d' ' -f1)
  echo "round $round: $n unrouted"
  rules "$W/b.kicad_pcb"
  $KPY "$HERE/route_board.py" ses "$W/b.kicad_pcb" "$W/r.ses" 2>/dev/null | tail -1
  # Later rounds can make it worse, so keep the best board seen.
  if [ "${n:-999}" -lt "${best:-999}" ]; then best=$n; cp "$W/b.kicad_pcb" "$W/best.kicad_pcb"; fi
  [ "${n:-1}" = 0 ] && break
done
cp "$W/best.kicad_pcb" "$W/final.kicad_pcb"
rules "$W/final.kicad_pcb"
$KPY "$HERE/route_board.py" pour "$W/final.kicad_pcb" 2>/dev/null | tail -1
cp "$HERE/adapter.kicad_pro.template" "$W/final.kicad_pro"
rules "$W/final.kicad_pcb"
K=/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
$K pcb drc --severity-error -o "$W/final.rpt" "$W/final.kicad_pcb" 2>/dev/null | grep -i found
$KPY "$HERE/stitch_power.py" "$W/final.kicad_pcb" "$W/final.rpt" 2>/dev/null | tail -1
$KPY "$HERE/tidy_tracks.py" "$W/final.kicad_pcb" 2>/dev/null | tail -1   # merge split pieces, one width per class
rules "$W/final.kicad_pcb"
$K pcb drc --severity-error -o "$W/final.rpt" "$W/final.kicad_pcb" 2>/dev/null | grep -i found

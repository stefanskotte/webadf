"""board_hash.py <board.kicad_pcb>: a hash of the copper and placement (tracks, vias, parts, board text; to 0.1 um), not of UUIDs or file order."""
import hashlib, sys
import pcbnew
b = pcbnew.LoadBoard(sys.argv[1]); r = lambda p: (round(p.x / 100), round(p.y / 100)); o = []
for t in b.GetTracks():
    if t.GetClass() == 'PCB_VIA': o.append(('via', t.GetNetname(), r(t.GetPosition()), t.GetWidth(pcbnew.F_Cu), t.GetDrillValue()))
    else: o.append(('track', t.GetNetname(), t.GetLayerName(), t.GetWidth(), *sorted([r(t.GetStart()), r(t.GetEnd())])))
for f in b.GetFootprints(): o.append(('part', f.GetReference(), r(f.GetPosition()), f.GetOrientationDegrees(), f.GetLayerName()))
for d in b.GetDrawings():
    if d.GetClass() in ('PCB_TEXT', 'PTEXT'): o.append(('text', d.GetText(), d.GetLayerName(), r(d.GetPosition())))
if not o: sys.exit('empty board')
print('HASH', hashlib.sha256(repr(sorted(o, key=repr)).encode()).hexdigest()[:16], len(o), 'items')

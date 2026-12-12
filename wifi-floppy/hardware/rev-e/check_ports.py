#!/usr/bin/env python3
"""check_ports.py [board.kicad_pcb] [--write]: parts within 3 mm of a connector's courtyard (pcb-routing standard, "keep parts away
from edge ports"). The operator accepted rev E's spacing on 2026-12-12; port-clearance-exceptions.json pins each case with its
gap and reason. Fails on a new part inside 3 mm, on one that has come closer than its pinned gap, and on a pinned one that is gone."""
import json, math, os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import board_sexp as S
PORTS, CLEAR, TOL = ('J6', 'J7', 'J10', 'J11', 'J12'), 3.0, 0.02
RAILS = ('GND', '+3.3V', '+5V', 'VSYS')
PIN = os.path.join(HERE, 'port-clearance-exceptions.json')

def found(pcb):
    F = {f['ref']: f for f in S.footprints(pcb) if f['box']}; out = {}
    nets = lambda f: {p['net'] for p in f['pads']} - set(RAILS) - {''}
    for port in PORTS:
        a = F[port]['box']
        for ref, f in F.items():
            c = f['box']
            if ref == port or f['layer'] != F[port]['layer']: continue
            d = math.hypot(max(a[0] - c[2], c[0] - a[2], 0), max(a[1] - c[3], c[1] - a[3], 0))
            if d < CLEAR: out[(port, ref)] = (round(d, 2), sorted(nets(f) & nets(F[port])))
    return out

if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if a[0] != '-']; got = found(args[0] if args else os.path.join(HERE, 'rev-e.kicad_pcb'))
    if '--write' in sys.argv:
        rows = [dict(port=p, part=r, gap=d, why="the port's own circuit: " + ', '.join(n) if n else 'accepted spacing (operator, 2026-12-12): moving it means re-placing a dense board')
                for (p, r), (d, n) in sorted(got.items())]
        open(PIN, 'w').write('[\n' + ',\n'.join(' ' + json.dumps(x) for x in rows) + '\n]\n')
    pin = {(x['port'], x['part']): x['gap'] for x in json.load(open(PIN))}
    bad = ['new: %s is %.2f mm from %s' % (r, d, p) for (p, r), (d, _) in sorted(got.items()) if (p, r) not in pin]
    bad += ['closer: %s is %.2f mm from %s, pinned %.2f' % (r, d, p, pin[(p, r)]) for (p, r), (d, _) in sorted(got.items()) if (p, r) in pin and d < pin[(p, r)] - TOL]
    bad += ['stale: %s is no longer within %.0f mm of %s' % (r, CLEAR, p) for (p, r) in sorted(pin) if (p, r) not in got]
    print('\n'.join(bad) if bad else 'PASS: %d accepted parts within %.0f mm of a connector, all as pinned' % (len(pin), CLEAR))
    sys.exit(1 if bad else 0)

#!/usr/bin/env python3
"""Check the adapter against RP2350 layout guidance that DRC cannot see: no other signals on the outer
layers around the crystal or the core regulator's switching loop (In1 is a solid ground plane, so In2 is
shielded from both), and short QSPI flash traces. Run with KiCad's Python.
Usage: check_rp2350.py <board.kicad_pcb>"""
import sys

sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew

POWER = {'GND', '+3V3', '+1V1'}
# (name, x0, y0, x1, y1, layers, nets allowed besides power)
AREAS = [
    ('crystal', 97.9, 100.2, 102.1, 106.4, ('F.Cu', 'B.Cu'), {'XIN', 'XOUT', 'XTAL_OUT'}),
    ('regulator', 94.3, 120.0, 98.8, 126.0, ('F.Cu',), {'VREG_LX', 'VREG_AVDD'}),
]
QSPI = ['QSPI_SS', 'QSPI_SCLK', 'QSPI_SD0', 'QSPI_SD1', 'QSPI_SD2', 'QSPI_SD3', 'PSRAM_nCS']
# mm. SD3/SCLK/SD0 run straight down on F.Cu to the flash and on to the PSRAM (about 16 mm, no vias). SD2/SD1/SS
# cannot cross them, so they loop round the flash on B.Cu with one via each way (about 30-33 mm including the
# PSRAM run). Raspberry Pi's own Minimal board has 15-25 mm with one via. Over 35 mm means a real detour.
QSPI_MAX = 35.0

b = pcbnew.LoadBoard(sys.argv[1])
M = pcbnew.ToMM
bad = 0
for name, x0, y0, x1, y1, layers, ok in AREAS:
    box = pcbnew.BOX2I(pcbnew.VECTOR2I(pcbnew.FromMM(x0), pcbnew.FromMM(y0)),
                       pcbnew.VECTOR2L(pcbnew.FromMM(x1 - x0), pcbnew.FromMM(y1 - y0)))
    hits = {}
    for t in b.GetTracks():
        net = t.GetNetname()
        if net in POWER or net in ok:
            continue
        lays = layers if t.GetClass() == 'PCB_VIA' else (b.GetLayerName(t.GetLayer()),)
        if not any(l in layers for l in lays):
            continue
        if t.HitTest(box, False):
            hits.setdefault(net, set()).add('via' if t.GetClass() == 'PCB_VIA' else b.GetLayerName(t.GetLayer()))
    for net, where in sorted(hits.items()):
        print(f'{name}: {net} on {", ".join(sorted(where))}')
    bad += len(hits)
for n in QSPI:
    ts = [t for t in b.GetTracks() if t.GetNetname() == n]
    L = sum(M(t.GetLength()) for t in ts if t.GetClass() != 'PCB_VIA')
    v = sum(t.GetClass() == 'PCB_VIA' for t in ts)
    flag = '  TOO LONG' if L > QSPI_MAX else ''
    bad += bool(flag)
    print(f'{n}: {L:.1f} mm, {v} vias{flag}')
print('RP2350 layout issues:', bad)

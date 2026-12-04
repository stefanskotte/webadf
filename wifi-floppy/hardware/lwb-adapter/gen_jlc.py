#!/usr/bin/env python3
"""Writes JLCPCB fabrication and assembly files for the LWB+ adapter for WiFi Floppy rev D.

Adapted from wifi-rom/hardware/tools/gen_jlc.py (same Gerber settings, same EasyEDA rotation fit). Differences: the
parts come from the board's own footprints (LCSC field; a footprint marked "exclude from BOM", "exclude from position
files" or DNP is left out, which is how the hand-fitted headers are marked), the drill is two files (PTH and NPTH),
and the EasyEDA footprints are cached in lwb-adapter/easyeda_cache/.

Usage: gen_jlc.py            (run with KiCad's Python, which has pcbnew)

Output in lwb-adapter/jlc/:
  lwb-adapter-gerbers.zip     Gerbers and Excellon drill files (PTH, NPTH), upload as the PCB
  <board>-bom.csv       Comment, Designator, Footprint, LCSC Part #
  <board>-cpl.csv       Designator, Val, Package, Mid X, Mid Y, Rotation, Layer
  report.txt            what was left out and how each rotation was worked out

JLC places a part using the EasyEDA footprint of its LCSC number, not the KiCad
footprint, so the CPL rotation and centre must be given in JLC's frame. For each
part this fetches that footprint (cached in tools/easyeda_cache/), pairs its
pads with the KiCad pads by number, and fits the rotation that carries one onto
the other (2D Kabsch). Two-pad diodes and LEDs are paired by cathode instead,
read from the EasyEDA symbol's pin names, because the two libraries number
them differently. The fit's angle error (how far the best turn is from a
multiple of 90) says whether the pads agree; a large one is reported and the
part needs checking by eye in JLC's placement preview. The residual is the RMS
pad distance after the turn, and only reflects differing land patterns.
"""
import csv
import json
import math
import os
import re
import subprocess
import sys
import zipfile

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
CACHE = os.path.join(HERE, 'easyeda_cache')
KICAD_CLI = '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'
EASYEDA_UNIT = 0.254          # EasyEDA classic canvas unit is 10 mil
ANGLE_LIMIT = 5.0             # deg; a wrong pin numbering shows up as a large angle error
CATHODE_NAMES = {'K', '-', 'C', 'CATHODE'}

board_dir = HERE
name = os.path.basename(board_dir)
pcb_path = os.path.join(board_dir, name + '.kicad_pcb')
out = os.path.join(board_dir, 'jlc')
gerb = os.path.join(os.environ.get('TMPDIR', '/tmp'), 'lwb-adapter-gerbers')
os.makedirs(out, exist_ok=True)
os.makedirs(gerb, exist_ok=True)
for f in os.listdir(gerb):
    os.remove(os.path.join(gerb, f))
report = []


def cli(*args):
    r = subprocess.run([KICAD_CLI, *args], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stdout + r.stderr)


# ---- Gerbers and drill, with the settings in JLCPCB's KiCad guide ----
board = pcbnew.LoadBoard(pcb_path)
n_cu = board.GetCopperLayerCount()
inner = [f'In{i}.Cu' for i in range(1, n_cu - 1)]
layers = ['F.Cu', *inner, 'B.Cu', 'F.Mask', 'B.Mask', 'F.Paste', 'B.Paste',
          'F.Silkscreen', 'B.Silkscreen', 'Edge.Cuts']
cli('pcb', 'export', 'gerbers', '--no-x2', '--subtract-soldermask', '--check-zones',
    '-l', ','.join(layers), '-o', gerb + os.sep, pcb_path)
cli('pcb', 'export', 'drill', '--format', 'excellon', '--excellon-units', 'mm',
    '--excellon-zeros-format', 'decimal', '--excellon-oval-format', 'alternate',
    '--drill-origin', 'absolute', '--excellon-separate-th', '--generate-map', '--map-format', 'gerberx2',
    '-o', gerb + os.sep, pcb_path)
zip_path = os.path.join(out, f'{name}-gerbers.zip')
with zipfile.ZipFile(zip_path, 'w', zipfile.ZIP_DEFLATED) as z:
    for f in sorted(os.listdir(gerb)):
        zi = zipfile.ZipInfo(f, (2026, 1, 1, 0, 0, 0)); zi.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(zi, open(os.path.join(gerb, f), 'rb').read())
report.append(f'Gerbers: {len(os.listdir(gerb))} files, {n_cu} copper layers -> {os.path.basename(zip_path)}')

# ---- BOM ----
natural = lambda r: [int(x) if x.isdigit() else x for x in re.split(r'(\d+)', r)]
lcsc_re = re.compile(r'^C\d+$')
groups, skipped, excluded, missing = {}, [], [], []
for fp in sorted(board.GetFootprints(), key=lambda f: natural(f.GetReference())):
    ref = fp.GetReference()
    lcsc = fp.GetField('LCSC').GetText().strip() if fp.HasField('LCSC') else ''
    why = [w for w, x in (('DNP', fp.IsDNP()), ('excluded from BOM', fp.IsExcludedFromBOM()),
                          ('excluded from position files', fp.IsExcludedFromPosFiles())) if x]
    if why:
        excluded.append(f'{ref} ({fp.GetValue()}): ' + ', '.join(why))
        continue
    if not lcsc_re.match(lcsc):
        missing.append(f'{ref} ({fp.GetValue()}, {fp.GetFPID().GetLibItemName().wx_str()}): ' + (f'LCSC field "{lcsc}"' if lcsc else 'no LCSC number'))
        continue
    groups.setdefault((fp.GetValue(), fp.GetFPID().GetLibItemName().wx_str(), lcsc), []).append(ref)
bom_rows = sorted(((sorted(v, key=natural), k) for k, v in groups.items()), key=lambda r: natural(r[0][0]))
placed = {r: k[2] for refs, k in bom_rows for r in refs}
with open(os.path.join(out, f'{name}-bom.csv'), 'w', newline='') as f:
    w = csv.writer(f)
    w.writerow(['Comment', 'Designator', 'Footprint', 'LCSC Part #'])
    for refs, (val, fp, lcsc) in bom_rows:
        w.writerow([val, ','.join(refs), fp, lcsc])
report.append(f'BOM: {len(placed)} parts on {len(bom_rows)} lines')
report.append(f'Left out on purpose ({len(excluded)}): ' + ('; '.join(excluded) if excluded else 'none'))
report.append(f'NOT PLACED, no usable LCSC number ({len(missing)}):')
report += ['  ' + m for m in missing]


# ---- EasyEDA footprints ----
def easyeda(lcsc):
    os.makedirs(CACHE, exist_ok=True)
    path = os.path.join(CACHE, lcsc + '.json')
    if not os.path.exists(path):
        url = f'https://easyeda.com/api/products/{lcsc}/components?version=6.4.19.5'
        data = subprocess.run(['curl', '-sf', url], capture_output=True, check=True).stdout
        if not (json.loads(data).get('result') or {}).get('packageDetail'):
            return None                     # no EasyEDA footprint for this number: not cached, reported below
        open(path, 'wb').write(data)
    pkg = json.load(open(path))['result']['packageDetail']
    ds = pkg['dataStr']
    ox, oy = float(ds['head']['x']), float(ds['head']['y'])
    pts = {}
    for s in ds['shape']:
        if s.startswith('PAD~'):
            f = s.split('~')
            if f[8]:
                pts.setdefault(f[8], []).append(((float(f[2]) - ox) * EASYEDA_UNIT, (float(f[3]) - oy) * EASYEDA_UNIT))
    pads = {k: centroid(v) for k, v in pts.items()}
    # symbol pin names, to find the cathode of a two-pad polarized part
    names = {}
    for s in json.load(open(path))['result']['dataStr']['shape']:
        if s.startswith('P~'):
            seg = s.split('^^')
            num = seg[0].split('~')[3]
            label = seg[3].split('~')[4] if len(seg) > 3 and len(seg[3].split('~')) > 4 else ''
            names[num] = label.strip().upper()
    raw = [q for v in pts.values() for q in v]
    return pkg['title'], pads, names, raw


def centroid(v):
    return (sum(p[0] for p in v) / len(v), sum(p[1] for p in v) / len(v))


def kabsch(a, b):
    """Rotation (deg, +X towards +Y) and translation carrying pad set a onto b, and the RMS residual."""
    keys = [k for k in a if k in b]
    if len(keys) < 2:
        return None
    ca = [sum(a[k][i] for k in keys) / len(keys) for i in (0, 1)]
    cb = [sum(b[k][i] for k in keys) / len(keys) for i in (0, 1)]
    sx = sy = 0.0
    for k in keys:
        x1, y1 = a[k][0] - ca[0], a[k][1] - ca[1]
        x2, y2 = b[k][0] - cb[0], b[k][1] - cb[1]
        sx += x1 * x2 + y1 * y2
        sy += x1 * y2 - y1 * x2
    th = math.atan2(sy, sx)
    raw = math.degrees(th)
    snap = round(raw / 90) * 90 % 360
    err = abs((raw - snap + 180) % 360 - 180)
    t = math.radians(snap)
    c, s = math.cos(t), math.sin(t)
    rot = lambda p: (p[0] * c - p[1] * s, p[0] * s + p[1] * c)
    rc = rot(ca)
    tx, ty = cb[0] - rc[0], cb[1] - rc[1]
    res = math.sqrt(sum((rot(a[k])[0] + tx - b[k][0]) ** 2 + (rot(a[k])[1] + ty - b[k][1]) ** 2 for k in keys) / len(keys))
    return snap, (tx, ty), res, len(keys), err


# ---- CPL ----
cpl, notes = [], []
fps = {fp.GetReference(): fp for fp in board.GetFootprints()}
for ref in sorted(placed, key=natural):
    fp = fps[ref]
    lcsc = placed[ref]
    pts = {}
    for p in fp.Pads():
        v = p.GetFPRelativePosition()
        if p.GetNumber():
            pts.setdefault(p.GetNumber(), []).append((pcbnew.ToMM(v.x), pcbnew.ToMM(v.y)))
    local = {k: centroid(v) for k, v in pts.items()}
    got = easyeda(lcsc)
    if got is None:
        cpl.append([ref, fp.GetValue(), fp.GetFPID().GetLibItemName().wx_str(), f'{pcbnew.ToMM(fp.GetPosition().x):.4f}',
                    f'{-pcbnew.ToMM(fp.GetPosition().y):.4f}', f'{fp.GetOrientationDegrees() % 360:g}', 'bottom' if fp.IsFlipped() else 'top'])
        notes.append(f'{ref:4} {lcsc:10} NO EasyEDA FOOTPRINT: KiCad centre and rotation used  <-- CHECK the LCSC number and the JLC preview')
        continue
    title, jpads, jnames, jraw = got
    pairing = 'by pad number'
    cath = [k for k, n in jnames.items() if n in CATHODE_NAMES]
    if ref[0] == 'D' and len(local) == 2 and len(cath) == 1:
        # KiCad diode and LED footprints put the cathode on pad 1
        other = next(k for k in jpads if k != cath[0])
        jpads = {'1': jpads[cath[0]], '2': jpads[other]}
        pairing = f'cathode = KiCad pad 1 = EasyEDA pad {cath[0]}'
    fit = kabsch(local, jpads)
    allk = [q for v in pts.values() for q in v]
    if any(len(v) > 1 for v in pts.values()) and len(allk) == len(jraw):
        # repeated KiCad pad numbers (a switch's joined pads 1,1,2,2; a SOT-223 tab sharing pin 2's number): the
        # numbers cannot pair the pads, so fit the shapes instead, each quarter turn against every pad, nearest pad
        # to nearest pad (2026-12-03: by number SW1 came out turned 90 degrees and U5 0.87 mm off)
        best = None
        for snap in (0, 90, 180, 270):
            r = math.radians(snap); c, s = math.cos(r), math.sin(r)
            ra = [(x * c - y * s, x * s + y * c) for x, y in allk]
            ca = centroid(ra); cb = centroid(jraw)
            tx, ty = cb[0] - ca[0], cb[1] - ca[1]
            used, sq = set(), 0.0
            for x, y in ra:
                j = min((i for i in range(len(jraw)) if i not in used),
                        key=lambda i: (x + tx - jraw[i][0]) ** 2 + (y + ty - jraw[i][1]) ** 2)
                used.add(j); sq += (x + tx - jraw[j][0]) ** 2 + (y + ty - jraw[j][1]) ** 2
            res_g = math.sqrt(sq / len(ra))
            if best is None or res_g < best[2] - 1e-6:
                best = (snap, (tx, ty), res_g, len(ra), 0.0)
        fit = best
        pairing = 'by shape (repeated pad numbers)'
    if fit is None:
        corr, origin_local, res, n, err = 0, (0.0, 0.0), float('nan'), 0, 180
    else:
        corr, (tx, ty), res, n, err = fit
        # JLC's origin (0,0 in its frame) expressed in the KiCad footprint frame
        t = math.radians(-corr)
        c, s = math.cos(t), math.sin(t)
        origin_local = ((-tx) * c - (-ty) * s, (-tx) * s + (-ty) * c)
    # footprint frame -> board (KiCad: orientation is CCW on screen, Y down)
    a = math.radians(fp.GetOrientationDegrees())
    lx, ly = origin_local
    if fp.IsFlipped():
        lx = -lx
    bx = pcbnew.ToMM(fp.GetPosition().x) + lx * math.cos(a) + ly * math.sin(a)
    by = pcbnew.ToMM(fp.GetPosition().y) - lx * math.sin(a) + ly * math.cos(a)
    side = 'bottom' if fp.IsFlipped() else 'top'
    rot = (fp.GetOrientationDegrees() + (-corr if fp.IsFlipped() else corr)) % 360
    cpl.append([ref, fp.GetValue(), fp.GetFPID().GetLibItemName().wx_str(),
                f'{bx:.4f}', f'{-by:.4f}', f'{rot:g}', side])
    shift = math.hypot(*origin_local)
    flag = '' if err <= ANGLE_LIMIT else '  <-- CHECK: pads do not line up, verify in JLC preview'
    notes.append(f'{ref:4} {lcsc:10} {title[:44]:44} pads {n:3} angle error {err:4.1f} deg  '
                 f'residual {res:.2f} mm  correction {corr:3}  centre shift {shift:.2f} mm  ({pairing}){flag}')

# self-check: the board transform must put pad 1 where pcbnew says it is
for ref in placed:
    fp = fps[ref]
    p = next(iter(fp.Pads()))
    v = p.GetFPRelativePosition()
    a = math.radians(fp.GetOrientationDegrees())
    lx = pcbnew.ToMM(v.x) * (-1 if fp.IsFlipped() else 1)
    ly = pcbnew.ToMM(v.y)
    bx = pcbnew.ToMM(fp.GetPosition().x) + lx * math.cos(a) + ly * math.sin(a)
    by = pcbnew.ToMM(fp.GetPosition().y) - lx * math.sin(a) + ly * math.cos(a)
    assert abs(bx - pcbnew.ToMM(p.GetPosition().x)) < 1e-3 and abs(by - pcbnew.ToMM(p.GetPosition().y)) < 1e-3, ref

with open(os.path.join(out, f'{name}-cpl.csv'), 'w', newline='') as f:
    w = csv.writer(f)
    w.writerow(['Designator', 'Val', 'Package', 'Mid X', 'Mid Y', 'Rotation', 'Layer'])
    w.writerows(cpl)
report.append(f'CPL: {len(cpl)} placements')
report.append('')
report.append('Rotation fit against the EasyEDA footprint of each LCSC part:')
report += notes
open(os.path.join(out, 'report.txt'), 'w').write('\n'.join(report) + '\n')
print('\n'.join(report))

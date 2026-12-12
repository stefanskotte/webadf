#!/usr/bin/env python3
"""Pre-fab check for the wifi-floppy board: `pnpm hw:verify`, `pnpm hw:verify rev-c` for rev C, `pnpm hw:verify rev-d` for rev D, `pnpm hw:verify rev-e` for rev E.

Runs KiCad's own ERC and DRC (kicad-cli) on the project in this directory, then checks the
netlist against what the firmware and the recorded design decisions require. Exits non-zero
if anything that should stop a fab order is found.

Accepted, and not reported as failures:
  - DRC: U1's own GPIO14-17 pads inside U1's RF keepout (they are part of the Pico footprint
    and unconnected; the keepout forbids tracks to them, not the pads).
  - ERC: VSYS "not driven" (fed from +5 V through D1; KiCad wants a PWR_FLAG) and the Pico
    symbol's GND/AGND both being power outputs.
"""
import json
import os
import shutil
import subprocess
import sys
import re
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REV_E = 'rev-e' in sys.argv[1:]
REV_D = 'rev-d' in sys.argv[1:] or REV_E        # rev E is rev D with the Sterling-LWB+ radio: every rev D check applies
REV_C = 'rev-c' in sys.argv[1:] or REV_D        # rev D is rev C plus the ROM link: every rev C check applies
REV = 'rev-e' if REV_E else 'rev-d' if REV_D else 'rev-c'
SCH = os.path.join(HERE, f'{REV}/{REV}.kicad_sch' if REV_C else 'wifi_floppy.kicad_sch')
PCB = os.path.join(HERE, f'{REV}/{REV}.kicad_pcb' if REV_C else 'wifi_floppy.kicad_pcb')

def kicad_cli():
    for c in (shutil.which('kicad-cli'),
              '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'):
        if c and os.path.exists(c):
            return c
    sys.exit('kicad-cli not found: install KiCad 8 or later')

def run(cli, *args):
    r = subprocess.run([cli, *args], capture_output=True, text=True)
    if r.returncode not in (0, 5):          # 5 = violations found, report written
        sys.exit(f'kicad-cli {" ".join(args[:2])} failed:\n{r.stderr or r.stdout}')

failures, notes = [], []

def fail(msg):
    failures.append(msg)

def descr(v):
    return '; '.join(i.get('description', '') for i in v.get('items', []))

# --- KiCad ERC / DRC -------------------------------------------------------------------------
cli = kicad_cli()
tmp = tempfile.mkdtemp()
erc_json, drc_json, net_file = (os.path.join(tmp, n) for n in ('erc.json', 'drc.json', 'net.sexpr'))
run(cli, 'sch', 'erc', '--severity-all', '--format', 'json', '-o', erc_json, SCH)
run(cli, 'pcb', 'drc', '--severity-all', '--schematic-parity', '--format', 'json', '-o', drc_json, PCB)
run(cli, 'sch', 'export', 'netlist', '--format', 'kicadsexpr', '-o', net_file, SCH)

erc = json.load(open(erc_json))
warnings = 0
for sheet in erc.get('sheets', []):
    for v in sheet.get('violations', []):
        d = descr(v)
        if v['severity'] != 'error':
            warnings += 1
        elif v['type'] == 'power_pin_not_driven' and 'VSYS' in d:
            pass
        elif v['type'] == 'pin_to_pin' and 'GND' in d and 'AGND' in d:
            pass
        else:
            fail(f'ERC {v["type"]}: {d}')
if warnings:
    notes.append(f'ERC: {warnings} warnings (see KiCad)')

drc = json.load(open(drc_json))
for v in drc.get('violations', []):
    d = descr(v)
    if v['severity'] != 'error':
        notes.append(f'DRC warning {v["type"]}: {d}')
    elif (v['type'] == 'items_not_allowed' and d.endswith('of U1')
          and any(f'(U1-GPIO{g}-' in d for g in (14, 15, 16, 17))):
        pass
    else:
        fail(f'DRC {v["type"]}: {v["description"]}: {d}')
for v in drc.get('unconnected_items', []):
    fail(f'DRC unconnected: {descr(v)}')
for v in drc.get('schematic_parity', []):
    notes.append(f'parity: {v["description"]}: {descr(v)}')

# --- netlist against the firmware and the design decisions --------------------------------
def parse_sexpr(text):
    """KiCad's netlist S-expression as nested lists of strings."""
    stack, cur = [], []
    for tok in re.findall(r'\(|\)|"(?:[^"\\]|\\.)*"|[^\s()]+', text):
        if tok == '(':
            stack.append(cur)
            cur = []
        elif tok == ')':
            done, cur = cur, stack.pop()
            cur.append(done)
        else:
            cur.append(tok[1:-1] if tok.startswith('"') else tok)
    return cur[0]

def field(node, key):
    for c in node:
        if isinstance(c, list) and c and c[0] == key:
            return c[1] if len(c) > 1 else ''
    return None

def children(node, key):
    for c in node:
        if isinstance(c, list) and c and c[0] == key:
            yield c

tree = parse_sexpr(open(net_file).read())
comps, nets = {}, {}
for section in tree:
    if isinstance(section, list) and section and section[0] == 'components':
        for c in children(section, 'comp'):
            comps[field(c, 'ref')] = field(c, 'value') or ''
    if isinstance(section, list) and section and section[0] == 'nets':
        for n in children(section, 'net'):
            nets[field(n, 'name').lstrip('/')] = [(field(x, 'ref'), field(x, 'pin'))
                                                  for x in children(n, 'node')]

def net_of(ref, pin):
    for name, nodes in nets.items():
        if (ref, str(pin)) in nodes:
            return name
    return None

def on_net(name):
    return nets.get(name, [])

# Pico pin (physical) -> net name the firmware expects (src/floppy_io.h).
PICO = {1: 'INDEX', 2: 'CHNG', 4: 'SEL0', 5: 'SEL1', 6: 'MTR', 7: 'DIR', 9: 'STEP',
        10: 'WDATA', 11: 'WGATE', 12: 'SIDE', 14: 'WPROT', 15: 'RDATA', 16: 'RDY',
        17: 'TRK0', 24: 'OLED_SDA', 25: 'OLED_SCL', 27: 'BUZZER', 29: 'ACT_LED'}
if REV_C:
    # U1 is the RP2350B itself. Same GPIOs as the PIM726, at the QFN-80 pins of the datasheet's table.
    DS = json.load(open(os.path.join(HERE, f'{REV}/rp2350-qfn80-pins.json')))
    def qfn(gpio):
        return DS.get(f'GPIO{gpio}') or DS[[k for k in DS if k.startswith(f'GPIO{gpio}_')][0]]
    GP = {1: 0, 2: 1, 4: 2, 5: 3, 6: 4, 7: 5, 9: 6, 10: 7, 11: 8, 12: 9, 14: 10, 15: 11, 16: 12, 17: 13, 24: 18, 25: 19, 27: 21, 29: 22}
    if REV_E:   # rev E's radio GPIOs re-ordered for the LWB+ (README "Rev E pin map"): BUZZER GP17, ACT_LED GP20
        GP.update({27: 17, 29: 20})
    PICO = {qfn(GP[pin]): want for pin, want in PICO.items()}
    if REV_E:
        PICO.update({qfn(21): 'WL_CLK', qfn(22): 'WL_CS', qfn(23): 'WL_D', qfn(24): 'WL_32K', qfn(25): 'WL_ON', qfn(47): 'PSRAM_CS'})
    else:
        PICO.update({qfn(23): 'WL_ON', qfn(24): 'WL_D', qfn(25): 'WL_CS', qfn(29): 'WL_CLK', qfn(47): 'PSRAM_CS'})
for pin, want in PICO.items():
    got = net_of('U1', pin)
    if (got or '').split('/')[-1] != want:
        fail(f'U1 pin {pin}: net {got!r}, firmware expects {want!r}')
if not REV_C:
    for pin in (19, 20, 21, 22):                   # GP14-17: antenna keepout
        got = net_of('U1', pin) or ''
        if not got.startswith('unconnected'):
            fail(f'U1 pin {pin} (GP{pin - 5}) is connected ({got}); it sits in the antenna keepout')

# The Amiga's J1 pin for each floppy line.
J1 = {'CHNG': 2, 'INDEX': 8, 'SEL0': 10, 'SEL1': 12, 'MTR': 16, 'DIR': 18, 'STEP': 20,
      'WDATA': 22, 'WGATE': 24, 'TRK0': 26, 'WPROT': 28, 'RDATA': 30, 'SIDE': 32, 'RDY': 34}
for line, pin in J1.items():
    if net_of('J1', pin) != f'{line}_B':
        fail(f'J1 pin {pin}: net {net_of("J1", pin)!r}, expected {line}_B')

def pulled_up(net):
    for ref, _ in on_net(net):
        if ref.startswith('R') and comps.get(ref) == '1k':
            other = [n for n, nodes in nets.items() if (ref, '1') in nodes or (ref, '2') in nodes]
            if '+5V' in other:
                return True
    return False

# HANDOFF §4c, decided 2026-09-20: 1 kOhm to +5 V on the host-driven inputs.
REQUIRED = ('WGATE', 'MTR')
DECIDED = ('WDATA', 'DIR', 'STEP', 'SIDE', 'SEL0')
for line in REQUIRED:
    if not pulled_up(f'{line}_B'):
        fail(f'{line}_B has no 1k pull-up to +5V (required: the line floats without it)')
missing = [l for l in DECIDED if not pulled_up(f'{l}_B')]
if missing:
    notes.append('decided 1k pull-ups not fitted (HANDOFF §4c): ' + ', '.join(missing))

# Activity LED needs a series resistor; the buzzer FET gate needs a pull-down.
if not any(r.startswith('R') for r, _ in on_net('ACT_LED')):
    fail('ACT_LED drives the LED with no series resistor')
gate = [n for n, nodes in nets.items() if any(r.startswith('Q') and p == '1' for r, p in nodes)
        and any(r.startswith('R') for r, _ in nodes) and 'BUZZER' not in n]
if not any(any(comps.get(r) == '10k' for r, _ in nets[g]) for g in gate):
    fail('buzzer FET gate has no 10k pull-down')

for ref in ('J3', 'J4'):
    if ref in comps:
        if net_of(ref, 3) != 'OLED_SCL' or net_of(ref, 4) != 'OLED_SDA' or net_of(ref, 2) != '+3.3V':
            fail(f'{ref}: expected 1 GND, 2 +3.3V, 3 SCL, 4 SDA')

def pulled(net, value, rail):
    for ref, _ in on_net(net):
        if ref.startswith('R') and comps.get(ref) == value:
            if rail in [n for n, nodes in nets.items() if (ref, '1') in nodes or (ref, '2') in nodes]:
                return True
    return False

if REV_C and 'J5' in comps:
    # The original drive's connector (2026-11-17): J5 EXT DRV, U6/Q9 select gate, U7 SEL0/SEL2 mux, U8 sense/enable.
    for pin in range(2, 35, 2):
        got = net_of('J5', pin) or ''
        if pin == 10:
            if got != 'DRV_SEL_B':
                fail(f'J5 pin 10: net {got!r}, expected DRV_SEL_B (the gated select)')
        elif pin in (4, 6, 12, 14):
            if not got.startswith('unconnected'):
                fail(f'J5 pin {pin}: net {got!r}, expected no connection (pin 12 = SEL1 must not reach the drive)')
        elif got != net_of('J1', pin):
            fail(f'J5 pin {pin}: net {got!r}, J1 pin {pin} has {net_of("J1", pin)!r}')
    for pin in range(1, 35, 2):
        want = 'DRV_DET_B' if pin in (1, 33) else 'GND'
        if net_of('J5', pin) != want:
            fail(f'J5 pin {pin}: net {net_of("J5", pin)!r}, expected {want}')
    for net in ('DRV_SEL_B', 'SEL2_B'):
        if not pulled(net, '1k', '+5V'):
            fail(f'{net} has no 1k pull-up to +5V')
    for net in ('DRV_EN_N', 'DRV_DET_B'):
        if not pulled(net, '10k', '+3.3V'):
            fail(f'{net} has no 10k pull-up to +3.3V (DRV_EN_N must default high: drive deselected)')
    want = {('U6', 1): 'SEL0_B', ('U6', 2): 'DRV_EN_N', ('U6', 4): 'DRV_GATE', ('Q9', 1): 'DRV_GATE', ('Q9', 2): 'GND', ('Q9', 3): 'DRV_SEL_B',
            ('U7', 1): 'SEL0_B', ('U7', 3): 'SEL2_B', ('U7', 6): 'DRV_EN_N', ('U7', 4): 'SEL0M_B', ('U2', 2): 'SEL0M_B',
            ('U8', 1): 'DRV_DET', ('U8', 2): 'DRV_EN_N', ('U8', 6): 'OLED_SCL', ('U8', 7): 'OLED_SDA',
            ('J8', 1): '+5V_DRV', ('J8', 2): 'GND', ('J8', 3): 'GND', ('J9', 1): 'SEL2_B', ('J9', 2): 'GND',
            # each power header behind its own resettable fuse, a TVS on +5V (a reversed plug's 12 V opens the fuse)
            ('J2', 1): '+5V_IN', ('J2', 2): 'GND', ('J2', 3): 'GND', ('F1', 1): '+5V_IN', ('F1', 2): '+5V',
            ('F2', 1): '+5V_DRV', ('F2', 2): '+5V', ('D5', 1): '+5V', ('D5', 2): 'GND'}
    for (ref, pin), net in want.items():
        if net_of(ref, pin) != net:
            fail(f'{ref} pin {pin}: net {net_of(ref, pin)!r}, expected {net}')

if REV_C:
    # The core regulator against Raspberry Pi's pattern and the datasheet's limits.
    r = subprocess.run([sys.executable, 'verify_reg.py', f'{REV}.kicad_pcb', 'mcu.kicad_sch', 'support.kicad_sch'],
                       cwd=os.path.join(HERE, REV), capture_output=True, text=True)
    if r.returncode:
        fail('core regulator differs from the pattern:\n' + r.stdout)

if REV_D:
    # The ROM-adapter host (rev D, 2026-12-02): both FFC ports pinned as the wifirom main board's J1/J2,
    # 33R at the MCU end of every link line but RUN, RUN pulled up, VSENSE halved, and the Amiga reset
    # (Q10 open drain, R60 gate pull-down, R61 sense). Power from either side (operator 2026-12-02): each port's
    # +5V reaches the logic supply VSYS only through its own diode (D6/D7), as the floppy power does through D1.
    mb = json.load(open(os.path.join(HERE, '../../wifi-rom/hardware/main-board/parts.json')))
    for theirs, ours, port in (('J1', 'J10', 'A'), ('J2', 'J11', 'B')):
        for n, net in mb[theirs]['nets'].items():
            if net_of(ours, n) != net:
                fail(f'{ours} pin {n}: net {net_of(ours, n)!r}, main board {theirs} has {net}')
        for x in ('SWDIO', 'SWCLK', 'READY', 'nCS', 'MISO', 'MOSI', 'SCK'):
            rs = [r for r, _ in on_net(f'{x}_{port}') if r.startswith('R')]
            if len(rs) != 1 or comps.get(rs[0]) != '33' or net_of(rs[0], 1) != f'{x}_{port}_MCU':
                fail(f'{x}_{port}: expected one 33R from {x}_{port}_MCU, got {rs}')
            if not any(r == 'U1' for r, _ in on_net(f'{x}_{port}_MCU')):
                fail(f'{x}_{port}_MCU does not reach U1')
        if not pulled(f'RUN_{port}', '10k', '+3.3V'):
            fail(f'RUN_{port} has no 10k pull-up to +3.3V (a blank RP2350 would hold the adapter in reset)')
        if not any(r == 'U1' for r, _ in on_net(f'RUN_{port}')):
            fail(f'RUN_{port} does not reach U1')
        refs = {r for r, _ in on_net(f'+5V_{port}')}
        diodes = [r for r in refs if r.startswith('D')]
        if len(diodes) != 1 or net_of(diodes[0], 2) != f'+5V_{port}' or net_of(diodes[0], 1) != 'VSYS':
            fail(f'+5V_{port}: expected one diode, anode on +5V_{port}, cathode on VSYS; got {sorted(refs)}')
        if any(r.startswith(('U', 'F', 'Q')) for r in refs) or {'+5V', '+5V_DRV', '+3.3V'} & {net_of(r, p) for r in refs for p in (1, 2)}:
            fail(f'+5V_{port} touches another rail ({sorted(refs)}): sockets must not feed each other or the floppy side')
        if not any(r == 'U1' for r, _ in on_net(f'VSENSE_{port}')) or not pulled(f'VSENSE_{port}', '10k', 'GND'):
            fail(f'VSENSE_{port}: expected U1 and a 10k to GND')
    # the floppy side's own diode into VSYS, and the drive's power only from the floppy power input
    for (ref, pin), net in {('D1', 2): '+5V', ('D1', 1): 'VSYS', ('F2', 1): '+5V_DRV', ('F2', 2): '+5V', ('F1', 1): '+5V_IN', ('F1', 2): '+5V'}.items():
        if net_of(ref, pin) != net:
            fail(f'{ref} pin {pin}: net {net_of(ref, pin)!r}, expected {net} (power from either side)')
    vs = sorted(r for r, p in on_net('VSYS') if r.startswith('D'))
    if vs != ['D1', 'D3', 'D6', 'D7']:
        fail(f'VSYS diodes {vs}, expected D1 (floppy), D3 (USB), D6/D7 (ROM A/B)')
    want = {('J12', 1): 'AMIGA_nRST', ('J12', 2): 'GND', ('Q10', 1): 'RST_DRV', ('Q10', 2): 'GND', ('Q10', 3): 'AMIGA_nRST'}
    for (ref, pin), net in want.items():
        if net_of(ref, pin) != net:
            fail(f'{ref} pin {pin}: net {net_of(ref, pin)!r}, expected {net}')
    # floppy-5V sense: U8 IO2 reads +5V through R62 4.7k / R63 10k (on ROM power alone the floppy bus must be ignored)
    if net_of('U8', 3) != 'FLOPPY_5V_SENSE' or not pulled('FLOPPY_5V_SENSE', '10k', 'GND') or not pulled('FLOPPY_5V_SENSE', '4.7k', '+5V'):
        fail('floppy-5V sense: expected U8 pin 3 on FLOPPY_5V_SENSE, 4.7k from +5V and 10k to GND')
    if not pulled('RST_DRV', '10k', 'GND'):
        fail('RST_DRV has no 10k pull-down (Q10 must be off while U1 is in reset)')
    if not any(comps.get(r) == '10k' and {net_of(r, 1), net_of(r, 2)} == {'AMIGA_nRST', 'RST_SENSE'} for r, _ in on_net('RST_SENSE')):
        fail('RST_SENSE does not read AMIGA_nRST through 10k')
    # U1's GPIOs for the link, from the README table (verify_pins.py checks the SPI functions and ADC pins)
    for net, g in {'MISO_A_MCU': 32, 'SCK_A_MCU': 34, 'MOSI_A_MCU': 35, 'MISO_B_MCU': 40, 'SCK_B_MCU': 42, 'MOSI_B_MCU': 43,
                   'VSENSE_A': 45, 'VSENSE_B': 46, 'RST_SENSE': 26, 'RST_DRV': 27}.items():
        if net_of('U1', qfn(g)) != net:
            fail(f'U1 GP{g} (pin {qfn(g)}): net {net_of("U1", qfn(g))!r}, expected {net}')

if REV_E:       # the pcb-routing standard (operator 2026-12-12): turns, compact 90s, staircases; pinned connector spacing
    for script in ('check45.py', 'check_ports.py'):
        r = subprocess.run([sys.executable, script, 'rev-e.kicad_pcb'], capture_output=True, text=True, cwd=os.path.join(HERE, REV))
        if r.returncode:
            fail(f'{script}:\n' + (r.stdout + r.stderr).strip())

# --- report ------------------------------------------------------------------------------
for n in notes:
    print('note:', n)
if failures:
    for f in failures:
        print('FAIL:', f)
    print(f'\n{len(failures)} problem(s): do not order this board.')
    sys.exit(1)
print('\nhw:verify passed.')

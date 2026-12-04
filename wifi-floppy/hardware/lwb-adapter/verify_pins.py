#!/usr/bin/env python3
# verify_pins.py <board>: the adapter's connections against its sources, net by net on the routed board:
# RM2 datasheet table 2 (what rev D drives on each RM2 pad), Sterling-LWB+ datasheet v2.2 table 13 (what each LWB+ pad
# is), and the oscillator's datasheet (TFOM32768K4RHKCNT2T: 1 tri-state, 2 GND, 3 output, 4 VDD).
import sys, pcbnew
b = pcbnew.LoadBoard(sys.argv[1])
def net(ref, n):
    return [p.GetNetname() for p in b.FindFootprintByReference(ref).Pads() if p.GetNumber() == str(n)][0]
ok, bad = 0, []
def same(what, a, c):
    global ok
    if net(*a) == net(*c) and net(*a) != '': ok += 1
    else: bad.append(f'{what}: {a} on {net(*a)!r}, {c} on {net(*c)!r}')
# RM2 pad (rev D's function) -> LWB+ pad (its function), the Pico W's gSPI wiring (rev D keeps R30 470R / R31 10k)
MAP = [(3, 29, 'SCLK -> SDIO_CLK'), (5, 26, 'DATA_IN -> SDIO_CMD'), (5, 25, 'DATA_IN -> SDIO_D2 (low = SPI)'),
       (6, 22, 'DATA_OUT -> SDIO_D0'), (10, 23, 'IRQ -> SDIO_D1'), (9, 27, 'CS -> SDIO_D3'), (12, 12, 'WL_ON -> WL_REG_ON'),
       (13, 21, 'BT_ON -> BT_REG_ON'), (16, 5, 'VIN -> VDD_3V3'), (14, 20, 'VDDIO -> VDD_VIO'), (8, 11, 'GPIO0 -> WL_GPIO_0'),
       (18, 10, 'GPIO1 -> WL_GPIO_1'), (17, 9, 'GPIO2 -> WL_GPIO_2')]
for r, l, what in MAP: same(f'RM2 {r} / LWB+ {l} ({what})', ('J1', r), ('M1', l))
for r in (4, 7, 11, 15):
    for l in (1, 6, 14, 18, 24, 28, 30, 41, 42, 43, 44, 45, 46, 47): same(f'GND RM2 {r} / LWB+ {l}', ('J1', r), ('M1', l))
same('X1 output -> LWB+ 32KHZ_OSC_IN (19)', ('X1', 3), ('M1', 19))
same('X1 VDD from VIN', ('X1', 4), ('J1', 16)); same('X1 tri-state held high (VIN)', ('X1', 1), ('J1', 16))
same('X1 GND', ('X1', 2), ('J1', 11))
same('C1 on X1 VDD', ('C1', 1), ('X1', 4)); same('C2 on VIN', ('C2', 1), ('J1', 16)); same('C3 on VDDIO', ('C3', 1), ('J1', 14))
for c in ('C1', 'C2', 'C3'): same(f'{c} GND', (c, 2), ('J1', 11))
for l in (2, 3, 4, 7, 8, 13, 15, 16, 17, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40):
    if net('M1', l).startswith('unconnected') or net('M1', l) == '': ok += 1
    else: bad.append(f'LWB+ {l} should be open, is on {net("M1", l)}')
for x in bad: print(' FAIL', x)
print(f'{ok} checks passed, {len(bad)} failed'); sys.exit(1 if bad else 0)

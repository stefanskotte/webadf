#!/usr/bin/env python3
"""Generates hardware/main-board/main-board.kicad_sch.

The main board is a carrier for an off-the-shelf Raspberry Pi Pico 2 W, which brings the Wi-Fi.
It has one FFC port per ROM adapter (A and B) and can reflash either adapter over SWD.

Each port gets its own SPI block and its own pins, so the ports share nothing but ground and the
Pico's VSYS. Port A uses GP0-7 and SPI0, port B uses GP8-15 and SPI1. Within each port the GPIO order
follows the connector's pin order, so the traces barely cross:

    GP+0 RUN    GP+1 SWDIO   GP+2 SWCLK   GP+3 READY
    GP+4 MISO   GP+5 nCS     GP+6 SCK     GP+7 MOSI    (SPIn RX, CSn, SCK, TX: hardware SPI pins)
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
from kicad_sch_gen import Schematic

HERE = os.path.dirname(__file__)
OUT = os.path.join(HERE, '..', 'main-board', 'main-board.kicad_sch')
PARTS = os.path.join(HERE, '..', 'main-board', 'parts.json')
FP = 'wifirom:'
CAP = FP + 'generic_capc1005x50'
RES = FP + 'generic_resc1005x35'
C10U = dict(LCSC='C15525', MPN='CL05A106MQ5NUNC')
R33 = dict(LCSC='C25105', MPN='0402WGF330JTCE')
R10K = dict(LCSC='C25744', MPN='0402WGF1002TCE')

# Pico pin number for each GPIO on the castellated edge (KiCad symbol MCU_Module:RaspberryPi_Pico_W).
PICO_PIN = {0: 1, 1: 2, 2: 4, 3: 5, 4: 6, 5: 7, 6: 9, 7: 10, 8: 11, 9: 12, 10: 14, 11: 15, 12: 16, 13: 17,
            14: 19, 15: 20, 16: 21, 17: 22, 18: 24, 19: 25, 20: 26, 21: 27, 22: 29, 26: 31, 27: 32, 28: 34}
PORT_SIGNALS = ['RUN', 'SWDIO', 'SWCLK', 'READY', 'MISO', 'nCS', 'SCK', 'MOSI']
PORT_BASE = {'A': 0, 'B': 8}
GPIO = {20: 'RST_DRV', 21: 'RST_SENSE', 26: 'VSENSE_A', 27: 'VSENSE_B'}
for port, base in PORT_BASE.items():
    for i, sig in enumerate(PORT_SIGNALS):
        # RUN is driven open-drain straight onto the cable, with a 10k pull-up to the Pico's 3V3 (R21/R22);
        # everything else goes through a 33R series resistor.
        GPIO[base + i] = f'RUN_{port}' if sig == 'RUN' else f'{sig}_{port}_P'


def ffc(port):
    """Main-board pin n meets adapter pin 15-n on a plain same-side FFC, so the list is mirrored."""
    p = port
    return {'1': 'GND', '2': f'+5V_{p}', '3': 'GND', '4': f'RUN_{p}', '5': f'SWDIO_{p}', '6': f'SWCLK_{p}',
            '7': f'READY_{p}', '8': f'nCS_{p}', '9': f'MISO_{p}', '10': f'MOSI_{p}', '11': f'SCK_{p}',
            '12': 'GND', '13': f'+5V_{p}', '14': 'GND', 'MP': 'GND'}


def build():
    s = Schematic('main-board', 'wifirom main board (Pico 2 W carrier)', 'A-draft',
                  'Carrier for a Raspberry Pi Pico 2 W with two adapter ports.')
    s.note('FFC: main-board pin n = adapter pin 15-n on a same-side cable. GND and +5V are palindromic, so a flipped cable cannot short 5 V.', (20, 15))
    s.note('Each adapter powers the Pico from its ROM socket through D1/D2. The diodes also stop the Pico USB port back-feeding the Amiga.', (20, 20))
    s.note('VSENSE_A/B read each port\'s 5 V (halved). Firmware keeps a port Hi-Z until its adapter is powered, so an absent or off adapter is never driven.', (20, 25))
    s.note('R21/R22 pull RUN_A/B up to the Pico 3V3: Pico GPIOs reset with pull-downs on, which would otherwise hold an adapter in reset.', (20, 35))
    s.note('Port A = GP0-7 on SPI0, port B = GP8-15 on SPI1. Order per port: RUN, SWDIO, SWCLK, READY, MISO, nCS, SCK, MOSI.', (20, 30))

    nets = {str(PICO_PIN[g]): n for g, n in GPIO.items()}
    # Pin 33 (AGND) is left off the net: KiCad's symbol types it as a second power output beside pin 3,
    # which ERC rejects, and the Pico joins it to ground on its own board anyway.
    for p in (3, 8, 13, 18, 23, 28, 38):
        nets[str(p)] = 'GND'
    nets['39'] = 'VSYS'
    nets['36'] = '+3V3'      # Pico's 3V3 output, only feeds the RUN pull-ups
    unused = [str(PICO_PIN[g]) for g in PICO_PIN if g not in GPIO]
    s.add('MCU_Module:RaspberryPi_Pico_W', 'A1', 'Raspberry Pi Pico 2 W', (120, 110), 'Module:RaspberryPi_Pico_W_SMD',
          nets, nc=tuple(unused) + ('30', '33', '35', '37', '40'),
          fields=dict(MPN='Raspberry Pi Pico 2 W', LCSC='buy separately, solder by castellations'))

    s.add('Connector_Generic_MountingPin:Conn_01x14_MountingPin', 'J1', 'ADAPTER_A', (40, 70), FP + 'AFC01-S14FCA-00',
          ffc('A'), fields=dict(LCSC='C262663', MPN='AFC01-S14FCA-00'))
    s.add('Connector_Generic_MountingPin:Conn_01x14_MountingPin', 'J2', 'ADAPTER_B', (40, 140), FP + 'AFC01-S14FCA-00',
          ffc('B'), fields=dict(LCSC='C262663', MPN='AFC01-S14FCA-00'))
    s.add('Connector_Generic:Conn_01x02', 'J3', 'AMIGA_RESET', (220, 140), 'Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',
          {'1': 'AMIGA_nRST', '2': 'GND'}, fields=dict(LCSC='C131337', MPN='B2B-PH-K-S'))

    s.add('Device:D_Schottky', 'D1', 'B5819W', (200, 60), 'Diode_SMD:D_SOD-123', {'1': 'VSYS', '2': '+5V_A'},
          fields=dict(LCSC='C8598', MPN='B5819W'))
    s.add('Device:D_Schottky', 'D2', 'B5819W', (225, 60), 'Diode_SMD:D_SOD-123', {'1': 'VSYS', '2': '+5V_B'},
          fields=dict(LCSC='C8598', MPN='B5819W'))
    # Open-drain reset: the Amiga's own pull-up holds /RESET high, Q1 pulls it low.
    s.add('Transistor_FET:BSS138', 'Q1', 'BSS138', (220, 110), 'Package_TO_SOT_SMD:SOT-23',
          {'1': 'RST_DRV', '2': 'GND', '3': 'AMIGA_nRST'}, fields=dict(LCSC='C78284', MPN='BSS138'))

    x, y = 280, 40
    def passive(kind, ref, val, a, b, fields):
        nonlocal x, y
        fp = CAP if kind == 'C' else RES
        s.add(f'Device:{kind}', ref, val, (x, y), fp, {'1': a, '2': b}, fields=fields)
        y += 15
        if y > 175:
            y, x = 40, x + 28

    passive('C', 'C1', '10uF', '+5V_A', 'GND', C10U)
    passive('C', 'C2', '10uF', '+5V_B', 'GND', C10U)
    passive('C', 'C3', '10uF', 'VSYS', 'GND', C10U)
    # Series resistors near the Pico damp ringing on the cable and limit current if a port is driven
    # while its adapter is unpowered.
    n = 1
    for port in PORT_BASE:
        for sig in PORT_SIGNALS[1:]:
            passive('R', f'R{n}', '33R', f'{sig}_{port}_P', f'{sig}_{port}', R33)
            n += 1
    passive('R', f'R{n}', '10k', '+5V_A', 'VSENSE_A', R10K)
    passive('R', f'R{n + 1}', '10k', 'VSENSE_A', 'GND', R10K)
    passive('R', f'R{n + 2}', '10k', '+5V_B', 'VSENSE_B', R10K)
    passive('R', f'R{n + 3}', '10k', 'VSENSE_B', 'GND', R10K)
    passive('R', f'R{n + 4}', '10k', 'RST_DRV', 'GND', R10K)          # keeps Q1 off while the Pico boots
    passive('R', f'R{n + 5}', '10k', 'AMIGA_nRST', 'RST_SENSE', R10K)  # /RESET is 5 V; limits the clamp current
    # RUN pull-ups. At reset every Pico GPIO has its pull-down on, which would fight the adapter's weak internal
    # RUN pull-up and could hold the adapter in reset whenever the Pico is blank, in BOOTSEL or crashed.
    passive('R', f'R{n + 6}', '10k', 'RUN_A', '+3V3', R10K)
    passive('R', f'R{n + 7}', '10k', 'RUN_B', '+3V3', R10K)

    s.flag('+5V_A', (330, 200))
    s.flag('+5V_B', (345, 200))
    s.flag('VSYS', (375, 200))
    s.write(OUT)
    parts = {k: v for k, v in s.parts.items() if not k.startswith('#')}
    with open(PARTS, 'w') as f:
        json.dump(parts, f, indent=1)
    print(f'{len(parts)} parts')


if __name__ == '__main__':
    build()

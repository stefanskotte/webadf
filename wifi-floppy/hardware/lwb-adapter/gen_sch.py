#!/usr/bin/env python3
"""Generates lwb-adapter.kicad_sch: a small board that puts the Ezurio Sterling-LWB+ on a rev D WiFi Floppy's RM2 footprint.

The underside of the adapter is the RM2's own footprint: 21 castellated pads at the RM2's pad positions and outline (RM2
datasheet figure 6), so it is soldered on like an RM2. Rev D's own copper stays as it is: R30 (470R) and R31 (10k) on the
main board still make the gSPI data network, and the firmware keeps the Pico W pins (GP23 ON, GP24 D, GP25 CS, GP29 CLK).
The LWB+ needs a 32.768 kHz clock on pad 19 (datasheet v2.2 section 10: it "will not boot" without it); the RM2 footprint
has no pin for one, so the adapter carries its own oscillator X1, powered and enabled from the radio supply.
"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '../../../wifi-rom/hardware/tools'))
from kicad_sch_gen import Schematic, define_symbol

LIB = 'lwb-adapter-lib:'
C100N = dict(LCSC='C1525', MPN='CL05B104KO5NNNC')
C10U = dict(LCSC='C15525', MPN='CL05A106MQ5NUNC')

# RM2 datasheet table 2 (rev D's symbol): the adapter's castellations carry these, pad for pad
RM2 = {'1': 'GND', '2': 'NC', '3': 'SCLK', '4': 'GND', '5': 'DATA_IN', '6': 'DATA_OUT', '7': 'GND', '8': 'GPIO0', '9': '~{CS}',
       '10': '~{IRQ}', '11': 'GND', '12': 'WL_ON', '13': 'BT_ON', '14': 'VDDIO', '15': 'GND', '16': 'VIN', '17': 'GPIO2',
       '18': 'GPIO1', '19': 'NC', '20': 'NC', '21': 'GND'}
# pads 1 and 21 (GND) and 2, 19, 20 (NC on rev D) are left off: the adapter's module part reaches down past them
define_symbol(LIB + 'RM2_Castellated', [(n, RM2[n]) for n in map(str, range(3, 12))], [(n, RM2[n]) for n in map(str, range(12, 19))])

# Sterling-LWB+ datasheet v2.2 table 13 (453-00084)
LWB_GND = ['1', '6', '14', '18', '24', '28', '30', '41', '42', '43', '44', '45', '46', '47']
LWB_NC = ['2', '3', '4', '7', '8', '13', '15', '16', '17', '31', '32', '33', '34', '35', '36', '37', '38', '39', '40']
define_symbol(LIB + 'Sterling-LWB+',
              [('29', 'SDIO_CLK'), ('26', 'SDIO_CMD'), ('25', 'SDIO_D2'), ('22', 'SDIO_D0'), ('23', 'SDIO_D1'), ('27', 'SDIO_D3'),
               ('12', 'WL_REG_ON'), ('21', 'BT_REG_ON'), ('19', '32KHZ_OSC_IN'), None, ('11', 'WL_GPIO_0'), ('10', 'WL_GPIO_1'),
               ('9', 'WL_GPIO_2')],
              [('5', 'VDD_3V3'), ('20', 'VDD_VIO'), None] + [(g, 'GND') for g in LWB_GND] + [None] + [(n, 'NC') for n in LWB_NC])


def build():
    s = Schematic('lwb-adapter', 'LWB+ to RM2 adapter (WiFi Floppy rev D)', 'A',
                  'Ezurio Sterling-LWB+ on rev D\'s RM2 footprint; own 32.768 kHz oscillator')
    s.note('Underside = the RM2 footprint: castellations 3-18 at the RM2 pads (datasheet figure 6); 1, 21 (GND) and 2, 19, 20 (NC) left off. Rev D\'s R30 470R / R31 10k stay on the main board.', (20, 15))
    s.note('X1: the LWB+ will not boot without 32.768 kHz on pad 19 (datasheet v2.2 section 10). Enabled from VIN, so it runs before REG_ON rises.', (20, 20))
    s.note('WL and BT REG_ON follow the RM2\'s WL_ON / BT_ON pads (rev D ties both to GP23). VDD_3V3 <- VIN, VDD_VIO <- VDDIO (both VDDBAT on rev D).', (20, 25))
    s.add(LIB + 'RM2_Castellated', 'J1', 'RM2 footprint', (60, 80), LIB + 'RM2_Castellated',
          {'3': 'SCLK', '4': 'GND', '5': 'DATA_IN', '6': 'DATA_OUT', '7': 'GND', '8': 'GPIO0', '9': 'CS', '10': 'IRQ',
           '11': 'GND', '12': 'WL_ON', '13': 'BT_ON', '14': 'VDDIO', '15': 'GND', '16': 'VIN', '17': 'GPIO2', '18': 'GPIO1'},
          fields=dict(MPN='castellated pads, no part'), in_bom=False)
    nets = {'29': 'SCLK', '26': 'DATA_IN', '25': 'DATA_IN', '22': 'DATA_OUT', '23': 'IRQ', '27': 'CS', '12': 'WL_ON', '21': 'BT_ON',
            '19': 'CLK32K', '11': 'GPIO0', '10': 'GPIO1', '9': 'GPIO2', '5': 'VIN', '20': 'VDDIO'}
    nets |= {g: 'GND' for g in LWB_GND}
    s.add(LIB + 'Sterling-LWB+', 'M1', 'Sterling-LWB+', (160, 90), LIB + 'Ezurio_LWB+_453-00084', nets, nc=tuple(LWB_NC),
          fields=dict(MPN='453-00084R'))
    s.add('Oscillator:ASE-xxxMHz', 'X1', '32.768kHz', (160, 170), 'Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm',
          {'1': 'VIN', '2': 'GND', '3': 'CLK32K', '4': 'VIN'}, fields=dict(LCSC='C454609', MPN='TFOM32768K4RHKCNT2T'))
    s.add('Device:C_Small', 'C1', '100nF', (200, 170), 'Capacitor_SMD:C_0402_1005Metric', {'1': 'VIN', '2': 'GND'}, fields=C100N)
    s.add('Device:C_Small', 'C2', '10uF', (220, 170), 'Capacitor_SMD:C_0402_1005Metric', {'1': 'VIN', '2': 'GND'}, fields=C10U)
    s.add('Device:C_Small', 'C3', '100nF', (240, 170), 'Capacitor_SMD:C_0402_1005Metric', {'1': 'VDDIO', '2': 'GND'}, fields=C100N)
    s.flag('VIN', (60, 160)); s.flag('VDDIO', (80, 160)); s.flag('GND', (100, 160))
    s.write(os.path.join(HERE, 'lwb-adapter.kicad_sch'))
    return s


def write_lib():
    """lwb-adapter-lib.kicad_sym: the two custom symbols, as embedded in the schematic"""
    s = open(os.path.join(HERE, 'lwb-adapter.kicad_sch')).read()
    out = ['(kicad_symbol_lib (version 20241209) (generator "lwb_adapter_gen") (generator_version "10.0")']
    for name in ('RM2_Castellated', 'Sterling-LWB+'):
        i = s.find('(symbol "lwb-adapter-lib:%s"' % name); d = 0; j = i
        while True:
            d += {'(': 1, ')': -1}.get(s[j], 0)
            if d == 0 and s[j] == ')': break
            j += 1
        out.append(s[i:j + 1].replace('"lwb-adapter-lib:%s"' % name, '"%s"' % name, 1))
    open(os.path.join(HERE, 'lwb-adapter-lib.kicad_sym'), 'w').write('\n'.join(out + [')']) + '\n')


if __name__ == '__main__':
    build(); write_lib(); print('lwb-adapter.kicad_sch and lwb-adapter-lib.kicad_sym written')

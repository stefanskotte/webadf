#!/usr/bin/env python3
"""Generates hardware/wifi-module/wifi-module.kicad_sch.

One module per Amiga. It keeps the floppy emulator's rev C radio pins (GP23/24/25/29) and PSRAM CS
(GP47) so the existing pico-sdk board definition and network firmware carry over. It talks to one or
two ROM adapters over FFC, can reflash them over SWD, and pulls the Amiga's reset line.
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
from kicad_sch_gen import Schematic, define_symbol
from gen_adapter_sch import GPIO_PIN

OUT = os.path.join(os.path.dirname(__file__), '..', 'wifi-module', 'wifi-module.kicad_sch')
PARTS = os.path.join(os.path.dirname(__file__), '..', 'wifi-module', 'parts.json')
FP = 'wifirom:'
CAP = FP + 'generic_capc1005x50'
CAPW = FP + 'generic_capc1005x50_wide'
RES = FP + 'generic_resc1005x35'
C100N = dict(LCSC='C1525', MPN='CL05B104KO5NNNC')
C4U7 = dict(LCSC='C368809', MPN='CL05A475KP5NRNC')
C10U = dict(LCSC='C15525', MPN='CL05A106MQ5NUNC')
C15P = dict(LCSC='C1548', MPN='0402CG150J500NT')
R1K = dict(LCSC='C11702', MPN='0402WGF1001TCE')
R10K = dict(LCSC='C25804', MPN='0603WAF1002T5E')
R33 = dict(LCSC='C25105', MPN='0402WGF330JTCE')
R27 = dict(LCSC='C25100', MPN='0402WGF270JTCE')
R5K1 = dict(LCSC='C25905', MPN='0402WGF5101TCE')
R0 = dict(LCSC='C17168', MPN='0402WGF0000TCE')

# Pin functions from the Sterling-LWB+ datasheet v2.2, table 13.
define_symbol('wifirom:Sterling-LWB+_MHF4',
              [('5', 'VDD_3V3'), ('20', 'VDD_VIO'), ('12', 'WL_REG_ON'), ('11', 'WL_HOST_WAKE'),
               ('26', 'SDIO_CMD'), ('22', 'SDIO_D0'), ('23', 'SDIO_D1'), ('25', 'SDIO_D2'), ('27', 'SDIO_D3'),
               ('29', 'SDIO_CLK'), ('19', '32KHZ_OSC_IN'), None,
               ('1', 'GND'), ('6', 'GND'), ('14', 'GND'), ('18', 'GND'), ('24', 'GND'), ('28', 'GND'), ('30', 'GND')],
              [('2', 'BT_PCM_SYNC'), ('3', 'BT_PCM_IN'), ('4', 'BT_PCM_OUT'), ('7', 'NC'), ('8', 'NC'),
               ('9', 'WL_GPIO_2'), ('10', 'WL_GPIO_1'), ('13', 'CLK_REQ'), ('15', 'NC'), ('16', 'NC'), ('17', 'NC'),
               ('21', 'BT_REG_ON'), ('31', 'BT_UART_RTS_L'), ('32', 'BT_UART_CTS_L'), ('33', 'BT_UART_TXD'),
               ('34', 'BT_UART_RXD')])

GPIO = {0: 'SWCLK_A', 1: 'SWDIO_A', 2: 'SWCLK_B', 3: 'SWDIO_B', 4: 'RUN_A', 5: 'RUN_B', 6: 'nCS_A_DRV', 7: 'nCS_B_DRV',
        8: 'READY_A', 9: 'READY_B', 10: 'RST_DRV', 11: 'RST_SENSE', 12: 'LED_DRV', 13: 'nUSER_BTN',
        16: 'LINK_MISO', 18: 'SCK_DRV', 19: 'MOSI_DRV', 21: 'WL_32K_OUT',
        23: 'WL_ON', 24: 'WL_D', 25: 'WL_CS', 29: 'WL_CLK', 41: 'VSENSE', 47: 'PSRAM_nCS'}


def ffc(port):
    """Module pin n meets adapter pin 15-n on a plain FFC, so signals are listed mirrored here."""
    p = port
    return {'1': 'GND', '2': '+5V_BUS', '3': 'GND', '4': f'RUN_{p}', '5': f'SWDIO_{p}', '6': f'SWCLK_{p}',
            '7': f'READY_{p}', '8': f'nCS_{p}', '9': 'LINK_MISO', '10': 'LINK_MOSI', '11': 'LINK_SCK',
            '12': 'GND', '13': '+5V_BUS', '14': 'GND', 'MP': 'GND'}


def build():
    s = Schematic('wifi-module', 'wifirom Wi-Fi module', 'A-draft', 'Radio per floppy rev C. Layout held until LWB+ bring-up passes.')
    s.note('FFC: module pin n = adapter pin 15-n on a same-side cable. GND and +5V are palindromic, so a flipped cable cannot short 5 V.', (20, 15))
    s.note('LWB+ gSPI wiring copied from wifi-floppy/hardware/rev-c-lwb-bringup: CMD direct, D0 470R, D1 10k, D2 direct, D3 CS, CLK.', (20, 20))
    s.note('D1/D2 stop USB power back-feeding the Amiga. VSENSE tells firmware the Amiga is powered, so links stay Hi-Z when it is off.', (20, 25))

    nets = {str(GPIO_PIN[g]): n for g, n in GPIO.items()}
    for p in (5, 15, 24, 29, 41, 50, 60, 76, 59, 64, 68, 69):
        nets[str(p)] = '+3V3'
    for p in (10, 32, 51, 65):
        nets[str(p)] = '+1V1'
    nets |= {'30': 'XIN', '31': 'XOUT', '33': 'SWCLK', '34': 'SWDIO', '35': 'RUN', '61': 'VREG_AVDD', '62': 'GND',
             '63': 'VREG_LX', '66': 'USB_DM_U', '67': 'USB_DP_U', '70': 'QSPI_SD3', '71': 'QSPI_SCLK', '72': 'QSPI_SD0',
             '73': 'QSPI_SD2', '74': 'QSPI_SD1', '75': 'QSPI_SS', '81': 'GND'}
    unused = tuple(str(GPIO_PIN[g]) for g in GPIO_PIN if g not in GPIO)
    s.add('MCU_RaspberryPi:RP2350B', 'U1', 'RP2350B', (120, 120), FP + 'rpi_rp2350b_vias', nets, nc=unused,
          fields=dict(LCSC='C42415655', MPN='RP2350B'))

    s.add('wifirom:Sterling-LWB+_MHF4', 'U4', 'Sterling-LWB+ 453-00084', (40, 90), FP + 'Ezurio_LWB+_453-00084',
          {'5': '+3V3', '20': '+3V3', '12': 'WL_ON', '11': 'WL_HOST_WAKE', '26': 'WL_D', '22': 'WL_D0', '23': 'WL_D1',
           '25': 'WL_D', '27': 'WL_CS', '29': 'WL_CLK', '19': 'WL_32K', '1': 'GND', '6': 'GND', '14': 'GND',
           '18': 'GND', '24': 'GND', '28': 'GND', '30': 'GND'},
          nc=('2', '3', '4', '7', '8', '9', '10', '13', '15', '16', '17', '21', '31', '32', '33', '34'),
          fields=dict(MPN='Ezurio 453-00084R', LCSC='Mouser 239-453-00084R'))

    s.add('Connector_Generic_MountingPin:Conn_01x14_MountingPin', 'J1', 'ADAPTER_A', (40, 150), FP + 'AFC01-S14FCA-00',
          ffc('A'), fields=dict(LCSC='C262663', MPN='AFC01-S14FCA-00'))
    s.add('Connector_Generic_MountingPin:Conn_01x14_MountingPin', 'J2', 'ADAPTER_B', (40, 200), FP + 'AFC01-S14FCA-00',
          ffc('B'), fields=dict(LCSC='C262663', MPN='AFC01-S14FCA-00'))
    s.add('Connector:USB_C_Receptacle_USB2.0_16P', 'J3', 'USB-C', (40, 250),
          'Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12',
          {'A4': 'VBUS', 'B4': 'VBUS', 'A9': 'VBUS', 'B9': 'VBUS', 'A1': 'GND', 'B1': 'GND', 'A12': 'GND', 'B12': 'GND',
           'SH': 'GND', 'A5': 'CC1', 'B5': 'CC2', 'A6': 'USB_DP', 'B6': 'USB_DP', 'A7': 'USB_DM', 'B7': 'USB_DM'},
          nc=('A8', 'B8'), fields=dict(LCSC='C165948', MPN='TYPE-C-31-M-12'))
    s.add('Connector_Generic:Conn_01x02', 'J4', 'AMIGA_RESET', (200, 200), 'Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',
          {'1': 'AMIGA_nRST', '2': 'GND'}, fields=dict(LCSC='C131337', MPN='B2B-PH-K-S'))
    s.add('Connector_Generic:Conn_01x02', 'J5', 'AUX_5V', (200, 220), 'Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical',
          {'1': '+5V_BUS', '2': 'GND'}, fields=dict(LCSC='C131337', MPN='B2B-PH-K-S'))

    s.add('Regulator_Linear:AMS1117-3.3', 'U2', 'AMS1117-3.3', (200, 40), 'Package_TO_SOT_SMD:SOT-223-3_TabPin2',
          {'1': 'GND', '2': '+3V3', '3': 'VIN'}, fields=dict(LCSC='C6186', MPN='AMS1117-3.3'))
    s.add('Memory_Flash:W25Q128JVS', 'U3', 'W25Q128JVSIQ', (200, 70), FP + 'generic_soic127p790x195-8',
          {'1': 'QSPI_SS', '2': 'QSPI_SD1', '3': 'QSPI_SD2', '4': 'GND', '5': 'QSPI_SD0', '6': 'QSPI_SCLK', '7': 'QSPI_SD3',
           '8': '+3V3'}, fields=dict(LCSC='C97521', MPN='W25Q128JVSIQ'))
    s.add('Memory_RAM:APS6404L-3SQRx-SN', 'U5', 'APS6404L-3SQR-SN', (200, 100), FP + 'generic_soic127p790x195-8',
          {'1': 'PSRAM_nCS', '2': 'QSPI_SD1', '3': 'QSPI_SD2', '4': 'GND', '5': 'QSPI_SD0', '6': 'QSPI_SCLK', '7': 'QSPI_SD3',
           '8': '+3V3'}, fields=dict(MPN='APS6404L-3SQR-SN', LCSC='check at order'))
    s.add('Device:Crystal_GND24', 'Y1', '12MHz', (200, 130), FP + 'generic_xtalcc320x250x80-4',
          {'1': 'XIN', '3': 'XTAL_OUT', '2': 'GND', '4': 'GND'}, fields=dict(LCSC='C20625731', MPN='ABM8-272-T3'))
    s.add('Device:L', 'L1', '3.3uH', (200, 155), FP + 'abracon_aota-b201610s3r3-101-t', {'1': '+1V1', '2': 'VREG_LX'},
          fields=dict(LCSC='C42411119', MPN='AOTA-B201610S3R3-101-T'))
    s.add('Device:D_Schottky', 'D1', 'SS14', (200, 175), 'Diode_SMD:D_SMA', {'1': 'VIN', '2': '+5V_BUS'},
          fields=dict(LCSC='C2480', MPN='SS14'))
    s.add('Device:D_Schottky', 'D2', 'SS14', (225, 175), 'Diode_SMD:D_SMA', {'1': 'VIN', '2': 'VBUS'},
          fields=dict(LCSC='C2480', MPN='SS14'))
    s.add('Device:LED', 'D3', 'LED', (250, 175), 'LED_SMD:LED_0603_1608Metric', {'1': 'LED_K', '2': '+3V3'},
          fields=dict(LCSC='C2286', MPN='KT-0603R'))
    s.add('Transistor_FET:BSS138', 'Q1', 'BSS138', (250, 200), 'Package_TO_SOT_SMD:SOT-23',
          {'1': 'RST_DRV', '2': 'GND', '3': 'AMIGA_nRST'}, fields=dict(LCSC='C78284', MPN='BSS138'))
    s.add('Switch:SW_Push', 'SW1', 'BOOTSEL', (250, 225), 'Button_Switch_SMD:SW_SPST_TL3342', {'1': 'BOOTSEL', '2': 'GND'},
          fields=dict(LCSC='C318884', MPN='TS-1187A-B-A-B'))
    s.add('Switch:SW_Push', 'SW2', 'RESET', (275, 225), 'Button_Switch_SMD:SW_SPST_TL3342', {'1': 'RUN', '2': 'GND'},
          fields=dict(LCSC='C318884', MPN='TS-1187A-B-A-B'))
    s.add('Switch:SW_Push', 'SW3', 'USER', (300, 225), 'Button_Switch_SMD:SW_SPST_TL3342', {'1': 'nUSER_BTN', '2': 'GND'},
          fields=dict(LCSC='C318884', MPN='TS-1187A-B-A-B'))

    x, y = 280, 40
    def passive(kind, ref, val, fp, a, b, fields, dnp=False):
        nonlocal x, y
        s.add(f'Device:{kind}', ref, val, (x, y), fp, {'1': a, '2': b}, fields=fields, dnp=dnp)
        y += 15
        if y > 175:
            y, x = 40, x + 28

    passive('C', 'C6', '4.7uF', CAPW, '+3V3', 'GND', C4U7)
    passive('C', 'C7', '4.7uF', CAPW, '+1V1', 'GND', C4U7)
    passive('C', 'C9', '4.7uF', CAP, 'VREG_AVDD', 'GND', C4U7)
    passive('R', 'R3', '33R', RES, '+3V3', 'VREG_AVDD', R33)
    for ref in ('C8', 'C10', 'C11'):
        passive('C', ref, '100nF', CAP, '+1V1', 'GND', C100N)
    for ref in ('C12', 'C13', 'C14', 'C15', 'C16', 'C17', 'C18', 'C19', 'C20', 'C21', 'C22', 'C23'):
        passive('C', ref, '100nF', CAP, '+3V3', 'GND', C100N)
    passive('C', 'C1', '10uF', CAP, 'VIN', 'GND', C10U)
    passive('C', 'C2', '10uF', CAP, '+3V3', 'GND', C10U)
    passive('C', 'C5', '10uF', CAP, '+3V3', 'GND', C10U)   # at the radio
    passive('C', 'C24', '10uF', CAP, '+5V_BUS', 'GND', C10U)
    passive('C', 'C3', '15pF', CAP, 'XIN', 'GND', C15P)
    passive('C', 'C4', '15pF', CAP, 'XTAL_OUT', 'GND', C15P)
    passive('R', 'R2', '1k', RES, 'XOUT', 'XTAL_OUT', R1K)
    passive('R', 'R4', '1k', RES, 'QSPI_SS', 'BOOTSEL', R1K)
    passive('R', 'R5', '10k', 'Resistor_SMD:R_0603_1608Metric', '+3V3', 'PSRAM_nCS', R10K)
    passive('R', 'R6', '27R', RES, 'USB_DP', 'USB_DP_U', R27)
    passive('R', 'R7', '27R', RES, 'USB_DM', 'USB_DM_U', R27)
    passive('R', 'R8', '5.1k', RES, 'CC1', 'GND', R5K1)
    passive('R', 'R9', '5.1k', RES, 'CC2', 'GND', R5K1)
    passive('R', 'R10', '1k', RES, 'LED_K', 'LED_DRV', R1K)
    passive('R', 'R11', '10k', 'Resistor_SMD:R_0603_1608Metric', 'RST_DRV', 'GND', R10K)
    passive('R', 'R12', '1k', RES, 'AMIGA_nRST', 'RST_SENSE', R1K)
    passive('R', 'R13', '10k', 'Resistor_SMD:R_0603_1608Metric', '+5V_BUS', 'VSENSE', R10K)
    passive('R', 'R14', '10k', 'Resistor_SMD:R_0603_1608Metric', 'VSENSE', 'GND', R10K)
    passive('R', 'R15', '33R', RES, 'SCK_DRV', 'LINK_SCK', R33)
    passive('R', 'R16', '33R', RES, 'MOSI_DRV', 'LINK_MOSI', R33)
    passive('R', 'R17', '33R', RES, 'nCS_A_DRV', 'nCS_A', R33)
    passive('R', 'R18', '33R', RES, 'nCS_B_DRV', 'nCS_B', R33)
    passive('R', 'R19', '470R', RES, 'WL_D', 'WL_D0', dict(LCSC='C25117', MPN='0402WGF4700TCE'))
    passive('R', 'R20', '10k', 'Resistor_SMD:R_0603_1608Metric', 'WL_D', 'WL_D1', R10K)
    passive('R', 'R21', '0R', RES, 'WL_32K_OUT', 'WL_32K', R0, dnp=True)  # only if the chip needs a sleep clock

    s.add('Connector:TestPoint', 'TP1', 'SWCLK', (380, 40), 'TestPoint:TestPoint_Pad_D1.0mm', {'1': 'SWCLK'}, fields=dict(LCSC='not assembled'), in_bom=False)
    s.add('Connector:TestPoint', 'TP2', 'SWDIO', (380, 55), 'TestPoint:TestPoint_Pad_D1.0mm', {'1': 'SWDIO'}, fields=dict(LCSC='not assembled'), in_bom=False)
    s.add('Connector:TestPoint', 'TP3', 'GND', (380, 70), 'TestPoint:TestPoint_Pad_D1.0mm', {'1': 'GND'}, fields=dict(LCSC='not assembled'), in_bom=False)
    s.add('Connector:TestPoint', 'TP4', 'WL_HOST_WAKE', (380, 85), 'TestPoint:TestPoint_Pad_D1.0mm', {'1': 'WL_HOST_WAKE'}, fields=dict(LCSC='not assembled'), in_bom=False)

    s.flag('+5V_BUS', (330, 230))
    s.flag('GND', (345, 230))
    s.flag('VBUS', (360, 230))
    s.flag('VIN', (405, 230))
    s.flag('VREG_AVDD', (375, 230))
    s.flag('+1V1', (390, 230))
    s.write(OUT)
    parts = {k: v for k, v in s.parts.items() if not k.startswith('#')}
    with open(PARTS, 'w') as f:
        json.dump(parts, f, indent=1)
    print(f'{len(parts)} parts')


if __name__ == '__main__':
    build()

#!/usr/bin/env python3
"""Generates hardware/rom-adapter/rom-adapter.kicad_sch.

One identical adapter goes in each Kickstart ROM socket: one on 16-bit Amigas, two on 32-bit.
The GPIO map keeps D0-15 on GP0-15 and /OE,/CE,A0.. contiguous from GP16, so a PIO with
gpiobase=0 can drive data and read /OE,/CE while one with gpiobase=16 reads the whole address.
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
from kicad_sch_gen import Schematic

OUT = os.path.join(os.path.dirname(__file__), '..', 'rom-adapter', 'rom-adapter.kicad_sch')
PARTS = os.path.join(os.path.dirname(__file__), '..', 'rom-adapter', 'parts.json')

# Socket pins, 42-position numbering. Source: KickSmash 1200 Rev 10.1 and KickSmash 32 Rev 10 board
# data, cross-checked against the A500+ (Raemixx500) and A2000 replicas. A 40-pin socket lines up
# with pins 2-41, and pins 1 and 42 hang off the ends.
SOCKET = {1: 'A18', 2: 'A17', 3: 'A7', 4: 'A6', 5: 'A5', 6: 'A4', 7: 'A3', 8: 'A2', 9: 'A1', 10: 'A0',
          11: 'nCE', 12: 'GND', 13: 'nOE_SOCKET', 14: 'D0', 15: 'D8', 16: 'D1', 17: 'D9', 18: 'D2',
          19: 'D10', 20: 'D3', 21: 'D11', 22: '+5V', 23: 'D4', 24: 'D12', 25: 'D5', 26: 'D13', 27: 'D6',
          28: 'D14', 29: 'D7', 30: 'D15', 31: 'GND', 32: 'nBYTE', 33: 'A16', 34: 'A15', 35: 'A14',
          36: 'A13', 37: 'A12', 38: 'A11', 39: 'A10', 40: 'A9', 41: 'A8', 42: 'A19'}

# RP2350B package pins for each GPIO, read from KiCad's symbol and the datasheet's QFN-80 table.
GPIO_PIN = {0: 77, 1: 78, 2: 79, 3: 80, 4: 1, 5: 2, 6: 3, 7: 4, 8: 6, 9: 7, 10: 8, 11: 9, 12: 11, 13: 12,
            14: 13, 15: 14, 16: 16, 17: 17, 18: 18, 19: 19, 20: 20, 21: 21, 22: 22, 23: 23, 24: 25, 25: 26,
            26: 27, 27: 28, 28: 36, 29: 37, 30: 38, 31: 39, 32: 40, 33: 42, 34: 43, 35: 44, 36: 45, 37: 46,
            38: 47, 39: 48, 40: 49, 41: 52, 42: 53, 43: 54, 44: 55, 45: 56, 46: 57, 47: 58}

GPIO = {i: f'D{i}' for i in range(16)}
GPIO |= {16: 'nOE', 17: 'nCE'}
GPIO |= {18 + i: f'A{i}' for i in range(18)}
GPIO |= {36: 'nBYTE', 37: 'A18', 38: 'A19', 39: 'SPARE_GP39',
         # GP40-47 are the ADC pins and are NOT 5 V tolerant. They only ever meet 3.3 V signals.
         40: 'LINK_MOSI', 41: 'LINK_nCS', 42: 'LINK_SCK', 43: 'LINK_MISO', 44: 'LINK_READY',
         45: 'LED_DRV',
         # GP47 is one of the QMI's second chip-select pins (XIP_CS1, also on GP0/8/19), so the PSRAM is
         # memory-mapped beside the flash. It is an ADC pin like GP40-46, which is fine at 3.3 V.
         47: 'PSRAM_nCS'}

# FFC to the Wi-Fi module, one per adapter. The ground and 5 V pins read the same from either end
# (1<->14, 2<->13, 3<->12), so a mirrored or flipped cable cannot put 5 V on a signal line.
# A plain same-side FFC between two top-mounted connectors mirrors 1->14, so the Wi-Fi module's
# connector is numbered to match. See docs/hardware-design.md.
FFC = {1: 'GND', 2: '+5V', 3: 'GND', 4: 'LINK_SCK', 5: 'LINK_MOSI', 6: 'LINK_MISO', 7: 'LINK_nCS',
       8: 'LINK_READY', 9: 'SWCLK', 10: 'SWDIO', 11: 'RUN', 12: 'GND', 13: '+5V', 14: 'GND',
       'MP': 'GND'}

FP = 'wifirom:'
CAP100N = FP + 'generic_capc1005x50'
CAP47U = FP + 'generic_capc1005x50_wide'
RES = FP + 'generic_resc1005x35'
P100N = dict(LCSC='C1525', MPN='CL05B104KO5NNNC')
P47U = dict(LCSC='C368809', MPN='CL05A475KP5NRNC')
P1U = dict(LCSC='C52923', MPN='CL05A105KA5NQNC')
P10U = dict(LCSC='C15525', MPN='CL05A106MQ5NUNC')
P15P = dict(LCSC='C1548', MPN='0402CG150J500NT')
P1K = dict(LCSC='C11702', MPN='0402WGF1001TCE')
P47K = dict(LCSC='C25900', MPN='0402WGF4701TCE')
P10K = dict(LCSC='C25744', MPN='0402WGF1002TCE')
P33 = dict(LCSC='C25105', MPN='0402WGF330JTCE')
P0 = dict(LCSC='C17168', MPN='0402WGF0000TCE')


def build():
    s = Schematic('rom-adapter', 'wifirom ROM adapter', 'A-draft',
                  'One per Kickstart socket. RP2350B serves the ROM from SRAM.')
    s.note('5 V power comes only from socket pin 22. Pin 32 is /BYTE (or A17 on A500 rev 5), never power.', (20, 15))
    s.note('Regulator parts C6, C7, C9, L1, R3 follow Raspberry Pi Minimal RP2350B exactly. Do not substitute L1.', (20, 20))
    s.note('A18 and A19 (pins 1, 42) overhang a 40-pin socket, so R5 and R6 hold them low. R5/R6/R7 are external because of RP2350-E9.', (20, 25))

    nets = {str(GPIO_PIN[g]): n for g, n in GPIO.items()}
    for p in (5, 15, 24, 29, 41, 50, 60, 76, 59, 64, 68, 69):  # IOVDD, ADC_AVDD, VREG_VIN, USB_OTP_VDD, QSPI_IOVDD
        nets[str(p)] = '+3V3'
    for p in (10, 32, 51, 65):  # DVDD and VREG_FB sit on the 1.1 V rail
        nets[str(p)] = '+1V1'
    nets |= {'30': 'XIN', '31': 'XOUT', '33': 'SWCLK', '34': 'SWDIO', '35': 'RUN', '61': 'VREG_AVDD',
             '62': 'GND', '63': 'VREG_LX', '70': 'QSPI_SD3', '71': 'QSPI_SCLK',
             '72': 'QSPI_SD0', '73': 'QSPI_SD2', '74': 'QSPI_SD1', '75': 'QSPI_SS', '81': 'GND'}
    s.add('MCU_RaspberryPi:RP2350B', 'U1', 'RP2350B', (120, 120), FP + 'rpi_rp2350b_vias', nets,
          nc=(str(GPIO_PIN[46]), '66', '67'), fields=dict(LCSC='C42415655', MPN='RP2350B'))

    s.add('Connector_Generic:Conn_02x21_Counter_Clockwise', 'J1', 'ROM_SOCKET_42', (40, 120),
          FP + 'ROM_Socket_42_W15.24mm', {str(k): v for k, v in SOCKET.items()},
          fields=dict(MPN='2x 1x21 2.54 mm male header, 11.5 mm', LCSC='not assembled'))

    s.add('Connector_Generic_MountingPin:Conn_01x14_MountingPin', 'J2', 'LINK_FFC_14P', (40, 200),
          FP + 'AFC01-S14FCA-00', {str(k): v for k, v in FFC.items()},
          fields=dict(LCSC='C262663', MPN='AFC01-S14FCA-00'))

    s.add('Regulator_Linear:AP2112K-3.3', 'U2', 'AP2112K-3.3', (200, 40),
          'Package_TO_SOT_SMD:SOT-23-5', {'1': '+5V', '2': 'GND', '3': '+5V', '5': '+3V3'}, nc=('4',),
          fields=dict(LCSC='C51118', MPN='AP2112K-3.3TRG1'))
    s.add('Memory_Flash:W25Q128JVS', 'U3', 'GD25Q128ESIGR', (200, 80), FP + 'generic_soic127p790x195-8',
          {'1': 'QSPI_SS', '2': 'QSPI_SD1', '3': 'QSPI_SD2', '4': 'GND', '5': 'QSPI_SD0', '6': 'QSPI_SCLK',
           '7': 'QSPI_SD3', '8': '+3V3'}, fields=dict(LCSC='C2928891', MPN='GD25Q128ESIGR'))   # W25Q128JVSIQ (C97521) was out of stock on 2026-11-08
    # 8 MB PSRAM on the same QSPI lines as the flash, selected by GP47. Leaves room for ROM images
    # above 512 KB per socket, which SRAM (520 KB) cannot hold.
    s.add('Memory_RAM:APS6404L-3SQRx-SN', 'U4', 'APS6404L-3SQR-SN', (200, 100), 'Package_SO:SOIC-8_3.9x4.9mm_P1.27mm',
          {'1': 'PSRAM_nCS', '2': 'QSPI_SD1', '3': 'QSPI_SD2', '4': 'GND', '5': 'QSPI_SD0', '6': 'QSPI_SCLK',
           '7': 'QSPI_SD3', '8': '+3V3'}, fields=dict(LCSC='C5333729', MPN='APS6404L-3SQR-SN'))
    s.add('Device:Crystal_GND24', 'Y1', '12MHz', (200, 120), FP + 'generic_xtalcc320x250x80-4',
          {'1': 'XIN', '3': 'XTAL_OUT', '2': 'GND', '4': 'GND'}, fields=dict(LCSC='C20625731', MPN='ABM8-272-T3'))
    s.add('Device:L', 'L1', '3.3uH', (200, 150), FP + 'abracon_aota-b201610s3r3-101-t',
          {'1': '+1V1', '2': 'VREG_LX'}, fields=dict(LCSC='C42411119', MPN='AOTA-B201610S3R3-101-T'))
    s.add('Device:LED', 'D1', 'LED', (200, 175), 'LED_SMD:LED_0603_1608Metric', {'1': 'LED_K', '2': '+3V3'},
          fields=dict(LCSC='C2286', MPN='KT-0603R'))

    x, y = 250, 40
    def passive(kind, ref, val, fp, a, b, fields, dnp=False):
        nonlocal x, y
        s.add(f'Device:{kind}', ref, val, (x, y), fp, {'1': a, '2': b}, fields=fields, dnp=dnp)
        y += 16
        if y > 260:
            y, x = 40, x + 30

    # The regulator's three capacitors and its AVDD filter keep Raspberry Pi's reference names.
    passive('C', 'C6', '4.7uF', CAP47U, '+3V3', 'GND', P47U)
    passive('C', 'C7', '4.7uF', CAP47U, '+1V1', 'GND', P47U)
    passive('C', 'C9', '4.7uF', CAP100N, 'VREG_AVDD', 'GND', P47U)
    passive('R', 'R3', '33R', RES, '+3V3', 'VREG_AVDD', P33)
    for ref in ('C8', 'C10', 'C11'):  # DVDD
        passive('C', ref, '100nF', CAP100N, '+1V1', 'GND', P100N)
    for ref in ('C12', 'C13', 'C14', 'C15', 'C16', 'C17', 'C18', 'C19'):  # IOVDD, one each; C12 also QSPI/USB
        passive('C', ref, '100nF', CAP100N, '+3V3', 'GND', P100N)
    passive('C', 'C20', '100nF', CAP100N, '+3V3', 'GND', P100N)  # flash
    passive('C', 'C21', '100nF', CAP100N, '+3V3', 'GND', P100N)  # PSRAM
    passive('C', 'C1', '10uF', CAP100N, '+5V', 'GND', P10U)     # at socket pin 22
    passive('C', 'C2', '1uF', CAP100N, '+5V', 'GND', P1U)       # LDO input
    passive('C', 'C5', '10uF', CAP100N, '+3V3', 'GND', P10U)    # LDO output and 3.3 V bulk
    passive('C', 'C3', '15pF', CAP100N, 'XIN', 'GND', P15P)
    passive('C', 'C4', '15pF', CAP100N, 'XTAL_OUT', 'GND', P15P)
    passive('R', 'R2', '1k', RES, 'XOUT', 'XTAL_OUT', P1K)
    passive('R', 'R1', '10k', RES, '+3V3', 'QSPI_SS', P10K)   # CS pull-up; Raspberry Pi only leave it off for the W25Q128
    passive('R', 'R4', '1k', RES, 'QSPI_SS', 'BOOTSEL', P1K)
    passive('R', 'R5', '4.7k', RES, 'A18', 'GND', P47K)
    passive('R', 'R6', '4.7k', RES, 'A19', 'GND', P47K)
    passive('R', 'R7', '4.7k', RES, 'nBYTE', '+3V3', P47K)
    passive('R', 'R8', '1k', RES, 'LED_K', 'LED_DRV', P1K)
    # Fitted as 0R now. Leaves a place to add a series resistor if /OE needs filtering on the A1200.
    passive('R', 'R9', '0R', RES, 'nOE_SOCKET', 'nOE', P0)
    # Holds the PSRAM deselected while the bootrom talks to the flash, before GP47 is configured.
    passive('R', 'R10', '10k', RES, '+3V3', 'PSRAM_nCS', P10K)

    # USB_DP/DM (pins 67/66) are left unconnected: the adapter is programmed over SWD from the main board,
    # and the datasheet gives both pins internal pulls, so they need nothing when unused. Their test-pad
    # traces used to cut through the core regulator's area.
    tp = {'TP1': '+3V3', 'TP2': 'GND', 'TP3': 'BOOTSEL', 'TP6': 'SPARE_GP39', 'TP7': '+1V1', 'TP8': 'nOE'}
    for ref, net in tp.items():
        s.add('Connector:TestPoint', ref, net, (x + 30, y), 'TestPoint:TestPoint_Pad_D1.0mm', {'1': net},
              fields=dict(LCSC='not assembled'), in_bom=False)
        y += 14
        if y > 260:
            y, x = 40, x + 30

    s.flag('+5V', (200, 200))
    s.flag('GND', (200, 215))
    s.flag('VREG_AVDD', (200, 230))
    s.flag('+1V1', (200, 245))
    s.write(OUT)
    parts = {k: {kk: vv for kk, vv in v.items() if kk != 'sid'} | {'sid': v['sid']}
             for k, v in s.parts.items() if not k.startswith('#')}
    with open(PARTS, 'w') as f:
        json.dump(parts, f, indent=1)
    print(f'{len(parts)} parts')


if __name__ == '__main__':
    build()

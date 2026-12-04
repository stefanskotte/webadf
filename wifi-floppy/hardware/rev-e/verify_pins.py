#!/usr/bin/env python3
# verify_pins.py <board>: checks rev E's connections (rev D's, with the Sterling-LWB+ for the RM2) against sources that did not build it: the
# RP2350 datasheet's pin table, the firmware's board.c, the pico-sdk's io_bank0 function table, the LWB+ datasheet's table 13 and rev B's own board.
# Rev E's radio GPIOs, ACT_LED and BUZZER differ from board.c / the Pico 2 W header on purpose (README "Rev E pin map"); they are checked
# against REVE below, and that table is what the firmware's rev E board entry must use.
import re, sys, json, os, pcbnew
HERE = os.path.dirname(os.path.abspath(__file__))
c = pcbnew.LoadBoard(sys.argv[1]); r = pcbnew.LoadBoard(os.path.join(HERE, '../wifi_floppy.kicad_pcb'))
bad = []; ok = 0
def check(what, got, want):
    global ok
    if got == want: ok += 1
    else: bad.append(f'{what}: board has {got!r}, source says {want!r}')
def pad(board, ref, n):
    return [p.GetNetname().split('/')[-1] for p in board.FindFootprintByReference(ref).Pads() if p.GetNumber() == str(n)]
# RP2350 datasheet tables 1427-1432, extracted from the PDF (RP-008373-DS-2)
DS = json.load(open(os.path.join(HERE, 'rp2350-qfn80-pins.json')))
gp = lambda g: DS[f'GPIO{g}'] if f'GPIO{g}' in DS else DS[[k for k in DS if k.startswith(f'GPIO{g}_')][0]]
# firmware pin map
src = open(os.path.join(HERE, '../../firmware/src/board.c')).read()
role = {m[0]: int(m[1]) for m in re.findall(r'\.(\w+) = (\d+)', src)}
want = dict(sel0='SEL0', sel1='SEL1', mtr='MTR', dir='DIR', step='STEP', wdata='WDATA', wgate='WGATE', side='SIDE', wprot='WPROT', rdata='RDATA',
            rdy='RDY', trk0='TRK0', index='INDEX', chng='CHNG', act_led='ACT_LED', i2c_sda='OLED_SDA', i2c_scl='OLED_SCL')
REVE = dict(act_led=20, buzzer=17, wl_clk=21, wl_cs=22, wl_d=23, wl_32k=24, wl_on=25)
want.pop('act_led')
check(f'rev E act_led GP20 pin {gp(20)}', pad(c, 'U1', gp(20)), ['ACT_LED']); check(f'rev E buzzer GP17 pin {gp(17)}', pad(c, 'U1', gp(17)), ['BUZZER'])
for k, net in want.items(): check(f'firmware {k} GP{role[k]} pin {gp(role[k])}', pad(c, 'U1', gp(role[k])), [net])
# SDK board header: radio and PSRAM
h = open(os.path.expanduser('~/pico-sdk/src/boards/include/boards/pimoroni_pico_plus2_w_rp2350.h')).read()
val = lambda name: int(re.search(rf'#define {name} (\d+)', h).group(1))
check('SDK PIMORONI_PICO_PLUS2_W_PSRAM_CS_PIN', pad(c, 'U1', gp(val('PIMORONI_PICO_PLUS2_W_PSRAM_CS_PIN'))), ['PSRAM_CS'])
for k, net in (('wl_on','WL_ON'),('wl_d','WL_D'),('wl_clk','WL_CLK'),('wl_cs','WL_CS'),('wl_32k','WL_32K')):
    check(f'rev E {k} GP{REVE[k]} pin {gp(REVE[k])}', pad(c, 'U1', gp(REVE[k])), [net])
# the 32.768 kHz must come from a clock output: GPOUTn per pico-sdk's io_bank0 function table (RP2350)
io = open(os.path.expanduser('~/pico-sdk/src/rp2350/hardware_regs/include/hardware/regs/io_bank0.h')).read()
check('GP%d can drive a GPOUT' % REVE['wl_32k'], bool(re.search(r'GPIO%d_CTRL_FUNCSEL_VALUE_CLOCKS_GPOUT_\d' % REVE['wl_32k'], io)), True)
# RP2350 special pins
for name, net in (('QSPI_SS','QCS'),('QSPI_SD0','QSD0'),('QSPI_SD1','QSD1'),('QSPI_SD2','QSD2'),('QSPI_SD3','QSD3'),('QSPI_SCLK','QSCLK'),
                  ('XIN','XIN'),('XOUT','XOUT_RP'),('RUN','RUN'),('SWCLK','SWCLK'),('SWDIO','SWDIO'),('USB_DP','USB_DP_RP'),('USB_DM','USB_DM_RP'),
                  ('VREG_AVDD','VREG_AVDD'),('VREG_LX','VREG_LX'),('VREG_PGND','GND'),('VREG_VIN','+3.3V'),('VREG_FB','DVDD'),('ADC_AVDD','ADC_AVDD'),
                  ('QSPI_IOVDD','+3.3V'),('USB_OTP_VDD','+3.3V')):
    check(f'RP2350 {name}', pad(c, 'U1', DS[name]), [net])
for p in (5,15,24,29,41,50,60,76): check(f'IOVDD pin {p}', pad(c, 'U1', p), ['+3.3V'])
for p in (10,32,51): check(f'DVDD pin {p}', pad(c, 'U1', p), ['DVDD'])
# Sterling-LWB+ datasheet v2.2 table 13 (453-00084): SDIO pads in gSPI use as on the Pico W (CMD and D2 on the data line, D0 via 470R,
# D1 = IRQ via 10k, D3 = CS), REG_ON (WL and BT tied), 32KHZ_OSC_IN, VDD_3V3 on VDDBAT (ferrite), VDD_VIO on +3.3V, WL_GPIO_0 / 2 as the
# RM2's GPIO0 (LED) / GPIO2 (VBUS sense), every GND pad
LWB = {29:'WL_CLK',26:'WL_D',25:'WL_D',27:'WL_CS',12:'WL_ON',21:'WL_ON',19:'WL_32K',5:'VDDBAT',20:'+3.3V',11:'LED_WL',9:'VBUS_SENSE'}
for g in (1,6,14,18,24,28,30,41,42,43,44,45,46,47): LWB[g] = 'GND'
for n, net in LWB.items(): check(f'LWB+ pad {n}', pad(c, 'M1', n), [net])
def two(ref, a, b):
    got = sorted(pad(c, ref, 1) + pad(c, ref, 2)); check(f'{ref} joins {a} and {b}', got, sorted([a, b]))
two('R30', 'WL_D', 'WL_DO'); two('R31', 'WL_D', 'WL_IRQ')
check('LWB+ pad 22 SDIO_D0 (470 ohm to WL_D)', pad(c, 'M1', 22), ['WL_DO']); check('LWB+ pad 23 SDIO_D1 (10k to WL_D)', pad(c, 'M1', 23), ['WL_IRQ'])
# memory pinouts (W25Q128 and PSRAM: CS SO SIO2 GND SI CLK SIO3 VCC)
for ref, cs in (('U3','QCS'),('U4','PSRAM_CS')):
    for n, net in zip(range(1, 9), (cs,'QSD1','QSD2','GND','QSD0','QSCLK','QSD3','+3.3V')): check(f'{ref} pin {n}', pad(c, ref, n), [net])
# every part kept from rev B has the same pads on the same nets
kept = 0
for f in r.Footprints():
    ref = f.GetReference()
    if ref == 'U1': continue
    for p in f.Pads():
        if p.GetNetname().startswith('unconnected'): continue   # names of no-connects follow the schematic
        if (ref, p.GetNumber()) == ('U2', '2'):                 # 2026-11-17: U2's A0 now comes from the SEL0/SEL2 mux U7
            check('U2.2 from the mux U7.4', pad(c, 'U2', 2), ['SEL0M_B']); check('mux U7 IN1 is rev B U2.2 net', pad(c, 'U7', 1), [p.GetNetname()])
            continue
        if (ref, p.GetNumber()) == ('J2', '1'):                 # 2026-11-18: power in now reaches +5V through the fuse F1
            check('J2.1 into fuse F1', pad(c, 'F1', 1), ['+5V_IN']); check('F1 out is rev B J2.1 net', pad(c, 'F1', 2), [p.GetNetname()])
            check('J2.1 is +5V_IN', pad(c, 'J2', 1), ['+5V_IN'])
            continue
        kept += 1; check(f'rev B {ref}.{p.GetNumber()}', pad(c, ref, p.GetNumber())[0] if pad(c, ref, p.GetNumber()) else None, p.GetNetname().replace('/VSYS', 'VSYS'))
# --- rev D: the ROM-adapter host (2026-12-02) -------------------------------------------------------------------
# GPIO map (README "ROM link pin map"; the firmware's board table for rev D is written from it)
ROMLINK = {'RUN_A': 28, 'SWDIO_A_MCU': 30, 'SWCLK_A_MCU': 31, 'READY_A_MCU': 33, 'nCS_A_MCU': 36, 'MISO_A_MCU': 32, 'MOSI_A_MCU': 35, 'SCK_A_MCU': 34,
           'RUN_B': 37, 'SWDIO_B_MCU': 38, 'SWCLK_B_MCU': 39, 'READY_B_MCU': 41, 'nCS_B_MCU': 44, 'MISO_B_MCU': 40, 'MOSI_B_MCU': 43, 'SCK_B_MCU': 42,
           'VSENSE_A': 45, 'VSENSE_B': 46, 'RST_SENSE': 26, 'RST_DRV': 27}
for net, g in ROMLINK.items(): check(f'ROM link {net} GP{g} pin {gp(g)}', pad(c, 'U1', gp(g)), [net])
# hardware SPI: RX = GPIO 4k, SCK = 4k+2, TX = 4k+3; SPI0 on GPIO 0-7/16-23/32-39, SPI1 on 8-15/24-31/40-47
spi = lambda g: (g // 8) % 2
for port in 'AB':
    rx, sck, tx = (ROMLINK[f'{x}_{port}_MCU'] for x in ('MISO', 'SCK', 'MOSI'))
    check(f'port {port} MISO GP{rx} is SPI RX', rx % 4, 0); check(f'port {port} SCK GP{sck} is SPI SCK', sck % 4, 2)
    check(f'port {port} MOSI GP{tx} is SPI TX', tx % 4, 3); check(f'port {port} on one SPI block', len({spi(rx), spi(sck), spi(tx)}), 1)
check('ports A and B on different SPI blocks', spi(ROMLINK['MISO_A_MCU']) != spi(ROMLINK['MISO_B_MCU']), True)
for port in 'AB': check(f'VSENSE_{port} on an ADC pin', 40 <= ROMLINK[f'VSENSE_{port}'] <= 47, True)
# the FFC ports against the wifirom main board's J1/J2 (its parts.json, written from its schematic)
mb = json.load(open(os.path.join(HERE, '../../../wifi-rom/hardware/main-board/parts.json')))
for theirs, ours in (('J1', 'J10'), ('J2', 'J11')):
    check(f'{ours} footprint as main board {theirs}', c.FindFootprintByReference(ours).GetFPIDAsString().split(':')[1], mb[theirs]['footprint'].split(':')[1])
    for n, net in mb[theirs]['nets'].items():
        got = sorted(set(pad(c, ours, n)))
        check(f'{ours} pin {n} as main board {theirs}', got, [net])
    # each link line but RUN through 33R from its MCU net; the main board's series resistors join X_P to X
    for x in ('SWDIO', 'SWCLK', 'READY', 'nCS', 'MISO', 'MOSI', 'SCK'):
        port = ours == 'J10' and 'A' or 'B'
        rs = [f for f in c.Footprints() if sorted(p.GetNetname() for p in f.Pads()) == sorted([f'{x}_{port}', f'{x}_{port}_MCU'])]
        check(f'{x}_{port}: one 33R between U1 and {ours}', [(f.GetValue(), f.GetFPIDAsString()) for f in rs], [('33', 'Resistor_SMD:R_0402_1005Metric')])
def joins(ref, a, b_, val):
    f = c.FindFootprintByReference(ref); check(f'{ref} {val} joins {a} and {b_}', (f.GetValue(), sorted(p.GetNetname() for p in f.Pads())), (val, sorted([a, b_])))
for port, r0, cap in (('A', 47, 'C35'), ('B', 57, 'C36')):
    joins(f'R{r0}', '+3.3V', f'RUN_{port}', '10k'); joins(f'R{r0+1}', f'+5V_{port}', f'VSENSE_{port}', '10k'); joins(f'R{r0+2}', f'VSENSE_{port}', 'GND', '10k')
    joins(cap, f'+5V_{port}', 'GND', '10uF')
    # operator 2026-12-02, power from either side: +5V_x reaches its connector, divider, cap and its own OR diode into VSYS
    d = 'D6' if port == 'A' else 'D7'
    check(f'+5V_{port} reaches J/divider/cap/{d} only', sorted({p.GetParentFootprint().GetReference() for f in c.Footprints() for p in f.Pads() if p.GetNetname() == f'+5V_{port}'}),
          sorted({'J10' if port == 'A' else 'J11', f'R{r0+1}', cap, d}))
    check(f'{d} anode +5V_{port}, cathode VSYS', (pad(c, d, 2), pad(c, d, 1)), ([f'+5V_{port}'], ['VSYS']))
check('D1 floppy +5V into VSYS', (pad(c, 'D1', 2), pad(c, 'D1', 1)), (['+5V'], ['VSYS']))
check('J8 drive power only from +5V through F2', (pad(c, 'J8', 1), pad(c, 'F2', 1), pad(c, 'F2', 2)), (['+5V_DRV'], ['+5V_DRV'], ['+5V']))
check('J12 pin 1 /RST, pin 2 GND', (pad(c, 'J12', 1), pad(c, 'J12', 2)), (['AMIGA_nRST'], ['GND']))
check('Q10 gate/source/drain', (pad(c, 'Q10', 1), pad(c, 'Q10', 2), pad(c, 'Q10', 3)), (['RST_DRV'], ['GND'], ['AMIGA_nRST']))
joins('R60', 'RST_DRV', 'GND', '10k'); joins('R61', 'AMIGA_nRST', 'RST_SENSE', '10k')
# floppy-5V sense into U8 (PCA9536) IO2, pin 3
check('U8 pin 3 (IO2) is the floppy-5V sense', pad(c, 'U8', 3), ['FLOPPY_5V_SENSE'])
joins('R62', '+5V', 'FLOPPY_5V_SENSE', '4.7k'); joins('R63', 'FLOPPY_5V_SENSE', 'GND', '10k')
print(f'{ok} checks passed ({kept} rev B pads), {len(bad)} failed')
for b in bad: print(' FAIL', b)

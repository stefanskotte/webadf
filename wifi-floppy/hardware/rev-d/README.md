# Rev D: rev C plus the wifirom ROM-adapter host (in progress: not routed to U1 yet)

Rev C with the wifirom main board's adapter host added, so one board does the floppy and the ROM: two FFC ports
(J10 ROM A, J11 ROM B) for the ROM adapters and the Amiga reset line (J12). Spec: `docs/superpowers/specs/2026-12-02-combined-board-design.md`
(combo worktree). Reference circuit: `wifi-rom/hardware/main-board`. Started 2026-12-02 as a copy of `../rev-c`; rev C's files are untouched.

**State: schematic done, parts placed, the widening routed. The 20 lines from U1 to the ROM link are NOT routed** (22 DRC
"unconnected" items): see "What is left". Not a board to order.

## Checks (2026-12-02, at commit "power from either side")

| Check | Result |
|---|---|
| KiCad DRC, with schematic parity | 0 errors, 0 parity, **22 unconnected** (the U1-side lines, below). 42 warnings: rev C's 38 (silk at edges and over M1's pads, one 0.03 mm pour neck), plus TP1's silk circle over U1 pin 35 / C15 and over C15's silk, and the board name 0.2 mm from the top edge |
| ERC | 0 errors, 0 warnings |
| `verify_sch.py` | 121 of 121 multi-pin nets match |
| `verify_pins.py rev-d.kicad_pcb` | 307 of 307: rev C's, plus the ROM-link GPIO map, the SPI functions (RX/SCK/TX on the right GPIO, ports on different SPI blocks), VSENSE on ADC pins, J10/J11 pin by pin against the main board's `parts.json`, one 33R per link line, pull-ups, dividers, the OR diodes, J8 fed only from +5V |
| `verify_reg.py` | 0 differences (regulator untouched) |
| `check45.py rev-d.kicad_pcb` | PASS (rev C's 2 accepted steps and the regulator's 10 flags) |
| ralice `trackgeom.py` on the new copper (`.bench/rev-d/geom.py`) | 105 segments, 32 vias: 0 off-45, 0 acute, 0 kinks, 0 hairpins, 0 jogs, 0 90-degree bends |
| ralice `trackgeom.py` on rev C's copper (baseline, not re-routed) | 972 segments, 210 vias: 5 off-45, 0 acute, 3 kinks, 0 hairpins, 27 jogs, 26 90-degree bends |
| `pnpm hw:verify rev-d` | fails only on the 22 unconnected items; every rev-d check passes (FFC pinout vs the main board, 33R, pull-ups, dividers, OR diodes, reset) |

## ROM link pin map (paste into the firmware's rev D board table)

As the coordinator's map; no line was swapped (the routing that would have justified a swap is not done).

| Port | Line | GPIO | QFN pin | Function |
|---|---|---|---|---|
| A | MISO | GP32 | 40 | SPI0 RX |
| A | nCS | GP33 | 42 | software chip select |
| A | SCK | GP34 | 43 | SPI0 SCK |
| A | MOSI | GP35 | 44 | SPI0 TX |
| A | READY | GP36 | 45 | input |
| A | RUN | GP37 | 46 | open drain, 10k (R47) to +3.3V |
| A | SWDIO | GP38 | 47 | |
| A | SWCLK | GP39 | 48 | |
| B | MISO | GP40 | 49 | SPI1 RX |
| B | nCS | GP41 | 52 | software chip select |
| B | SCK | GP42 | 53 | SPI1 SCK |
| B | MOSI | GP43 | 54 | SPI1 TX |
| B | READY | GP44 | 55 | input |
| B | RUN | GP30 | 38 | open drain, 10k (R57) to +3.3V |
| B | SWDIO | GP31 | 39 | |
| B | SWCLK | GP28 | 36 | |
| A | VSENSE | GP45 | 56 | ADC5, +5V_A / 2 (R48/R49) |
| B | VSENSE | GP46 | 57 | ADC6, +5V_B / 2 (R58/R59) |
| - | RST_SENSE | GP26 | 27 | reads /RESET through R61 10k |
| - | RST_DRV | GP27 | 28 | Q10 gate (R60 10k pull-down): high pulls /RESET low |

```c
// rev D ROM link (wifi-floppy/hardware/rev-d/README.md)
.link_ports = 2,
.port = {
  { .spi = 0, .run = 37, .swdio = 38, .swclk = 39, .ready = 36, .miso = 32, .ncs = 33, .sck = 34, .mosi = 35, .vsense = 45 },
  { .spi = 1, .run = 30, .swdio = 31, .swclk = 28, .ready = 44, .miso = 40, .ncs = 41, .sck = 42, .mosi = 43, .vsense = 46 },
},
.amiga_rst_out = 27, .amiga_rst_in = 26,
```

## What is on the board (sheet `rom-link.kicad_sch`)

| Ref | Part | |
|---|---|---|
| J10, J11 | Jushuo AFC01-S14FCA-00 (LCSC C262663), footprint copied from `wifi-rom/hardware/lib/wifirom.pretty` | ROM A / ROM B. Pinout as the main board's J1/J2: 1 GND, 2 +5V_x, 3 GND, 4 RUN, 5 SWDIO, 6 SWCLK, 7 READY, 8 nCS, 9 MISO, 10 MOSI, 11 SCK, 12 GND, 13 +5V_x, 14 GND, MP GND. On F.Cu at 90 degrees, cable openings facing east: the same footprint on the same side as the main board (which uses -90 facing west), so the contact side and pin order seen from the cable are the same; same-side-contact cables as now |
| R40-R46, R50-R56 | 33R 0402 (C25105) | in series on SWDIO, SWCLK, READY, nCS, MISO, MOSI, SCK, at the MCU end of the connector run (a column 3.5 mm from the connector; the U1-to-column run is the long part, see below) |
| R47, R57 | 10k (C25744) | RUN_x pull-up to +3.3V; RUN_x is direct (no 33R) |
| R48/R49, R58/R59 | 10k/10k | VSENSE_x = +5V_x halved |
| C35, C36 | 10uF 0402 (C15525, as the main board) | on +5V_x |
| D6, D7 | PMEG40T30ER, SOD-123F (as D3) | +5V_A / +5V_B into VSYS (power from either side, below) |
| J12 | JST PH B2B-PH-K vertical (C131337) | RESET: 1 AMIGA_nRST, 2 GND |
| Q10 | BSS138 (C78284) | drain /RESET, source GND, gate RST_DRV with R60 10k pull-down |
| R61 | 10k | AMIGA_nRST -> RST_SENSE |

Symbols are KiCad's own (Conn_01x14_MountingPin added to `rev-d-lib.kicad_sym`; R/C/BSS138/D_Schottky/Conn_01x02 as rev C has them). J7 gets the LCSC field C160389 (as on rev C, sheet and board).

## Power from either side (operator 2026-12-02)

The board must run from a ROM socket alone, from the floppy power header alone, or both (and from USB). Rev C already
feeds its logic through a diode-OR: +5V -> D1 (SS14) -> VSYS, VBUS -> D3 (PMEG40T30ER) -> VSYS, VSYS -> U5 (NCP1117-3.3) -> +3.3V.
Rev D adds one diode per ROM port into the same VSYS:

| Source | Path into VSYS | Can it back-feed? |
|---|---|---|
| ROM socket A (adapter's pin 22, via FFC pins 2+13) | +5V_A -> D6 -> VSYS | D6 blocks VSYS -> +5V_A: socket B, the floppy side or USB never reach socket A |
| ROM socket B | +5V_B -> D7 -> VSYS | likewise |
| Floppy power J2 | +5V_IN -> F1 -> +5V -> D1 -> VSYS | D1 blocks VSYS -> +5V: the ROM sockets never reach the floppy side |
| USB | VBUS -> D3 -> VSYS | as rev C |

Every rail, and why it is where it is:

| Load | Rail | Why |
|---|---|---|
| RP2350, flash, PSRAM, RM2 (VDDBAT), U2 74LVC541, U6/U7/U8, OLED/NFC headers J3/J4, R47/R57, link pull-ups | +3.3V (from VSYS, any source) | all of the logic must work from a ROM socket alone. Unchanged from rev C: U2/U6/U7/U8 and J3/J4 were already on +3.3V |
| Floppy bus pull-ups R1-R8 (1k), R35, R39 | +5V (floppy only) | they are the Amiga drive's 5 V terminations. On ROM power alone they sit at 0 V: nothing on the board can drive a floppy line high (Q1-Q6, Q9 are open drain to GND; U2 is an input buffer, LVC with I_off), so the board cannot back-power the Amiga through the ribbon |
| Buzzer (R12 22R -> BZ1) | +5V (floppy only) | unchanged; it is silent on ROM or USB power alone. Moving it to VSYS means re-routing rev C copper 16 mm across the board: not done, say if wanted |
| J8 DRV PWR (external drive) | +5V through F2 | only from the floppy power input, never from a ROM socket (F2's input is +5V, which only J2/F1 feed) |
| D5 TVS | +5V | protects the floppy-side power input, unchanged |
| VSENSE_x | +5V_x, anode side | still measures that socket's own 5 V; with the diodes it reads 0 V for an absent adapter even when the board is powered |

**Floppy lines on ROM power alone.** With no floppy power the bus pull-ups are unpowered, so U2's inputs read every
host line low, i.e. "asserted" (SEL0, SEL1, MTR, ...). Safe (nothing is driven), but the firmware must not take it as
a host: it has no way to see the floppy 5 V today. Suggested (not done): a divider from +5V to U8's free IO2
(PCA9536, inputs 5 V tolerant), read at power-on with DRV_DET.

**Numbers** (datasheet typicals, not measured):

- Diode drop at the board's load: PMEG40T30ER, a 3 A Schottky, about 0.3-0.35 V at 0.3 A (B5819W, the main board's part, about 0.4-0.45 V; that is why D3's part was used). Check against the Nexperia curve before ordering.
- U5 NCP1117-3.3: dropout about 1.0 V typical at a few hundred mA, 1.2 V maximum at 800 mA. From a socket at 4.75 V (the Amiga's lower limit): VSYS = 4.75 - 0.35 = 4.40 V, headroom 1.10 V: just above typical dropout at Wi-Fi peaks, inside the worst-case limit only at light load. At 5.0 V: 1.35 V headroom. Rev C's floppy path (SS14, about 0.45 V) is no better: this margin is the same one rev C already has. **Measure VSYS and +3.3V at a Wi-Fi transmit with the Amiga's 5 V at its low end.** A lower-dropout regulator for U5 (not the core regulator) would remove the question.
- Current through the FFC: the whole board's 3.3 V load (RP2350, RM2 transmit peaks, flash, PSRAM, OLED) is about 250-350 mA peak, all through one socket's pin 22 when that is the only source (the adapter's own load comes from the same pin). FFC pins 2 and 13 carry it in parallel: about 0.15-0.2 A each. 0.5 mm FFC contacts are rated about 0.5 A each in Jushuo's catalogue: **confirm AFC01's rating on the datasheet.**
- Copper: +5V_x is 0.3 mm (the width of the FFC pad) from both pins to the diode and on the back between pins 2 and 13 (about 0.9 A for 10 C rise, IPC-2221 outer 35 um); VSYS 0.5 mm, as rev C's.

## Layout

- **Outline** 88.3 x 56.1 mm (rev C 74.55 x 56.1): the east edge moves from x 162.40 to 176.20 between the top edge (y 102.2) and y 136.60, then steps back to x 162.40. Below y 136.6 the outline is rev C's, so the RM2 corner, its antenna and its keep-out are unchanged; the widening's bottom edge is 12.4 mm above the antenna's keep-out. The whole-board pours and planes cover the widening.
- **J11 ROM B** (centre y 112.2) above **J10 ROM A** (y 124.6), each in front of the band where its lines can arrive; the front of each connector at the edge (as on the main board). **J12 RESET** at the bottom right of the widening, Q10 beside it, R60/R61 just west in rev C's free corner (silk "RESET" there). D7 above J11, D6 below J10.
- **Column at x 164.4**: per port, the seven 33R top to bottom in pin order, then RUN pull-up, divider, 10uF. Fan-in: each 33R's pin 2 runs east, one 45-degree diagonal (all ending at x 166.9) and straight into its pin; 0.077 mm spare is the tightest.
- **Silkscreen**: ROM B, ROM A beside the connectors (1.6 mm, 0.25 mm stroke, as EXT DRV), RESET (1.2 mm); back: "J11 ROM B", "J10 ROM A", "J12 RESET". New parts' references hidden, as rev C's. The board name moved to the widening's top corner.

### Rev C copper changed (minimal, each to let lines out of U1)

1. **RUN / TP1.** RUN ran inside U1's pad row under pins 36-40 and east along y 127 to TP1 under C16, boxing in GPIO28-32. Its four segments are gone; TP1 moved to just below pin 35 on a straight 1.05 mm stub. TP1's 2 mm courtyard then overlaps U1's and C15's: **`rev-d.kicad_dru` allows that for TP1 only** (a bare probe pad, nothing fitted). Say if you would rather have TP1 elsewhere.
2. **BOOT_R**: the via joining SW1's pin-1 track to the back moved from (158.66, 120.79) onto the track at y 120.125; the jog and the track along y 120.79 under SW1 are gone (frees the band under SW1).
3. **VSYS**: its back-layer run down the east side moved 0.72 mm east (x 156.88 -> 157.60, same diagonal), its via straight below D3's cathode. VSYS also gains a 0.5 mm top-layer branch from that via east to the widening (D6/D7).

Nothing else of rev C's copper moved; the regulator and antenna keep-out are untouched (`verify_reg.py` 0).

## What is left: the 20 lines from U1 (not routed)

DRC's 22 unconnected items: SWDIO/SWCLK/READY/nCS/MISO/MOSI/SCK_x_MCU (U1 -> 33R), RUN_A/RUN_B (U1 -> pull-up and pin 4),
VSENSE_A/B (U1 -> divider), RST_SENSE/RST_DRV (U1 -> R61/R60).

**Why it is not done.** All 20 have to leave U1's east and south-east side and get past three things that sit right there:
the four IOVDD decoupling caps C16-C19 and their plane vias (a column at x 153.1-154.4), SW1 (BOOTSEL), and VSYS/VBUS-sense
on the back (a wall from D3 down to the regulator). Counting every gap at the decap column (centre-line spacing 0.277 mm
for 0.15 mm tracks at 0.127 mm):

| Passage at x 153.4-154.1 | Layer | Lines |
|---|---|---|
| between ADC_AVDD's back track and C18's GND via | B.Cu | 3 |
| between C18's and C17's GND vias | B.Cu | 5 |
| between C17's two vias | B.Cu | 1 |
| between C17's +3.3V pad and C16's GND pad | F.Cu | 3 |
| between C17's +3.3V via and C16's GND via | B.Cu | 4 |
| between C16's two vias | B.Cu | 1 |
| below C16, above WL_CLK (needs the RUN change) | F.Cu | 3 |

20 passages for 20 lines, with nothing to spare, and every back-layer line then needs a via up to the top layer in the
1.5-2.3 mm between the decap vias and VSYS before it can cross VSYS. Freerouting 2.5.0 (45-degree mode, existing copper fixed,
GND/+3.3V left to the planes) routes all 20 only when allowed to detour round U1 (through the QSPI area, past J6, 40-75 mm
lines, 0.075 mm necks, a clearance error at D3); kept to the corridor (keep-outs) it leaves 4-8 unrouted every time,
including with the reset lines removed; with the widening's copper in place and fixed it still leaves 8-13 of the 20. So it is not a routing job that comes out clean as things stand; one of these is needed
(my order of preference):

1. **Move C16-C18's plane vias** (or C16 itself, 0.8 mm south): each via pair removed from the column frees 2-3 passages. Costs decoupling path length on IOVDD pins 41/50 and DVDD 51.
2. **Move WL_CLK (and WL_CS) 0.43 mm south** under U1's south-east corner: frees 2 more top-layer passages and lets GPIO28-32 escape outward.
3. **Put RST_DRV/RST_SENSE on U8's spare IO2/IO3** (PCA9536 on the I2C bus): two lines fewer from U1, J12 then fed from the west strip. Changes the combo spec's GPIO /RST.
4. A person hand-routing the escape (as for rev C's re-route), with 1-2 as needed.

`.bench/rev-d/` (gitignored) holds every script used: `gen_sch.py`, `place.py`, `edits.py`, `silk.py`, `route_ext.py`,
`frprep2.py`/`sesimport.py`/`dejog.py` (Freerouting in and out, jog removal), `geom.py` (the ralice checker on new vs rev C copper).

## Owed before a fab order

- The U1 escape above, then DRC 0 unconnected, check45, trackgeom on all new copper, `hw:verify rev-d`.
- The power numbers above measured on a board (VSYS and +3.3V at Wi-Fi transmit from a socket at 4.75 V).
- AFC01's contact current rating from the datasheet.
- Firmware: the rev D board table (above), and a floppy-5V sense if the floppy side must know it is unpowered.
- No gerbers or JLC files yet (as asked). Rev C's owed list below still applies.

## Rev C (copied): on-board RP2350, schematic and routed board

Rev B with the PIM726 module replaced by its parts on our PCB: RP2350B, 16 MB flash, 16 MB PSRAM, RM2 radio, crystal, core regulator, USB-C, BOOTSEL, SWD. Every GPIO stays where the PIM726 has it, so the firmware's pin map and the pico-sdk board definition are unchanged. Same outline as rev B, widened 13.1 mm to the left on 2026-11-17 for a second floppy connector (J5 EXT DRV, an original drive as DF0) and made 2 mm taller at the top on 2026-11-18 for larger connector labels: see "Original drive connector". Rev B's files are untouched.

**The schematic and the routed board agree, and nothing else about the board differs from using a PIM726 on rev B. It is still not a board to order:** see "Owed before a fab order".

## Result (2026-11-05, copper revised 2026-11-11 and 2026-11-16, original-drive connector added 2026-11-17)

| Check | Result |
|---|---|
| Layers | 4: signals on F.Cu and B.Cu, GND on In1, +3.3 V on In2 |
| KiCad DRC, with schematic parity | 0 unconnected, 0 errors, 0 parity differences. 38 warnings: the 25 from before (21 M1's outline over its own pads, 3 silkscreen at the board edge, one 0.03 mm neck somewhere in the top ground pour, not located) and 13 new: 11 where the SOT-23 and MSOP outlines of U6, U7, U8 and Q9 reach the new left edge, and 2 where the side label SEL2 touches J5's and J9's outlines (the strip is 3.6 mm wide) |
| ERC | 0 errors, 0 warnings |
| `verify_sch.py` | all 82 multi-pin nets match, whatever they are called |
| `verify_pins.py rev-c.kicad_pcb` | 212 of 212 against the RP2350 datasheet, firmware `board.c`, the pico-sdk header, the RM2 datasheet, and rev B's connected pads (U2 pin 2 is checked as the mux's output, SEL0M_B, and the mux's SEL0 input as rev B's U2 pin 2 net; J2 pin 1 as +5V_IN into F1, and F1's output as rev B's J2 pin 1 net) |
| `verify_reg.py` | the regulator matches Raspberry Pi's pattern: 62 differences before, 0 now |
| `pnpm hw:verify rev-c` | passes: ERC, DRC, firmware pins, J1 lines, 1k pull-ups, the regulator, and the original-drive checks (J5's pins against J1's, the sense pins, the pull-ups, U6/Q9/U7/U8/J8/J9 pins), and the power protection (J2/J8 pin 1 into F1/F2, both fuses out to +5V, D5 across +5V and GND) |
| `check45.py rev-c.kicad_pcb` | passes: every track at a multiple of 45 degrees, every bend 45 or 90 degrees, no short leg between two bends. It lets through, and lists on every run, the regulator's own tracks (10 flags) and two 0.1 mm steps at U1 pins 71 and 73; see "Routing rule" |
| Gerbers | regenerated 2026-11-18 for the keyed power headers and their fuses, same 14 files and export settings; 313 holes for 210 vias and 103 drilled pads. Not analysed with kicad-happy, not through JLC's own check |
| Tracks | 0.15 mm, necked to 0.11 mm at the QFN, vias 0.45/0.2 mm, spacing 0.127 mm: within JLC's published 4-layer limits, not confirmed by JLC |

## Copper review, 2026-11-11

A read of the autorouted copper found nine things to fix. Shanshe's hand re-route had not arrived, so they were fixed on this board with scripted and hand-placed tracks. Seven were fixed with the parts where they stood; the operator then allowed placement changes for the last two, QSPI and the USB pair. Each change was kept only if DRC (with parity), `verify_reg.py`, `verify_pins.py` and `hw:verify rev-c` still passed. The regulator's pattern is untouched.

| | Before | Now |
|---|---|---|
| 1. IOVDD pins tracked to their 100 nF capacitor on the top layer | 1 of 11 (pin 64) | 7 of 11: 5, 29, 41, 50, 60, 76 added, 1.5 to 2.4 mm each; their vias under the chip are gone, so the capacitor's via is the pin's way to the plane |
| 2. C15 to DVDD pin 32 | 15.4 mm, 2 vias | 2.2 mm on the top layer |
| 3. QSPI, U1 to PSRAM (CLK, SD0, SD1, SD2, SD3) | 14.5, 27.7, 33.7, 14.3, 15.1 mm | 8.3, 8.1, 15.0, 13.8, 8.2 mm |
| 3. QSPI, U1 to flash | 13.1, 13.5, 19.4, 18.4, 15.5 mm | 12.9, 10.0, 19.1, 16.5, 15.4 mm |
| 3. QSPI, vias on those five lines | 9 | 5: none on CLK, SD0 and SD3, three on SD1, two on SD2 |
| 3. QSPI, longest branch past a junction | 16.0 mm (SD0, through the flash to the PSRAM) | 13.5 mm (SD1 to the flash); CLK, SD0 and SD3 have no branch |
| 3. Chip selects | QCS 23.0 mm, 3 vias; PSRAM_CS 20.5 mm, none | QCS **unchanged**; PSRAM_CS 21.5 mm, none |
| 4. USB D+/D-, gap between the two, median | 3.8 mm, one each side of L1 | 0.15 mm, together on the back |
| 4. USB D+/D-, resistor to pin | 15.7 and 17.5 mm, 2 vias each | 16.6 and 17.1 mm, 2 vias each |
| 5. Crystal: XIN, pin to Y1 | 9.7 mm, 2 vias, through C25's pad | 7.2 mm, no vias, between Y1's ground pads |
| 5. WL_D beside the crystal | between R22's pads, 0.65 mm from Y1 | crosses under XIN and XOUT on the back at the pins; 0.7 mm from R22 and 1.8 mm from Y1; 4 vias instead of 2 |
| 5. WL_ON below Y1 | 0.5 mm from the XIN pad | 1.0 mm |
| 5. Ground plane under Y1 | 98% | 100% |
| 6. VBUS, J6 A4/B9 to D3 | 0.2 mm wide, 9.3 mm, 0.5/0.25 vias | 0.5 mm wide, 6.9 mm, 0.7/0.35 vias; VBUS is in the Reg class (`rules.py`) |
| 7. Plane vias inside an SMD pad | 28 | 9 |
| 8. Segments under 0.05 mm | 82 (58 of zero length) | 0 |
| 8. Joints under 45 degrees | 6 | 0 |
| 9. CC1 between R26 and R28 | 0.09 mm for 0.3 mm | 0.15 mm |
| Whole board | 972 segments, 180 vias | 855 segments, 168 vias |

What was not done, and why:

- **QSPI (3), placement changed.** U4 is turned half a turn and moved 0.9 mm west; R24 moved onto the PSRAM_CS run by R20, and C28 to below U4's supply pin. U3 and C20 stay. With U4 this way round, SD0, CLK and SD3 run on the top layer from U1 into U4's pads and out of them to U3's: no vias and no branch, over unbroken ground. SD1 and SD2 are on U4's far row and U3's far column, and U1's pin order puts them on the wrong side of the other three, so each branches at a via below U4 and hops under them on the back. What is not better: SD1 is still 19 mm to the flash, now through two vias; the flash lengths are spread wider (6.3 mm before, 9.1 now) because the short lines got shorter, none longer; PSRAM_CS is 1.0 mm longer; QCS was not touched, because C20 stands over its pin and it can only leave U1 inwards.
- **USB pair (4), placement not changed.** Both lines leave pins 67 and 66 to the north-west on the top layer (the only way pin 66 can go), drop through a via each beside the regulator's keep-out, run the back 0.15 mm apart above the regulator, and come up at a via each beside R25 and R26. R25 and R26 were not swapped: at J6 the D+ pads come out west of D-, and CC2 and CC1 pass west, south and east of the two resistors, so a top-layer pair has no way out of that pocket whichever resistor stands where; with the vias the present order needs no crossing. Two vias a line is the least this layout allows. A pair with no vias would need R28 moved to J6's west side (or vias on CC2) and vias on PSRAM_CS instead; not done. The pair is on the back, so its reference is the +3.3 V plane, not ground; both planes are whole under it but for the vias' own holes. It is 12 Mbit/s.
- **IOVDD pins 15 and 24** keep their vias under the chip: TRK0 on the top layer lies between pin 15 and C12, and WL_ON's via sits below pin 24 with WPROT on the back leaving it nowhere else to go. **Pins 68 and 69** have no capacitor this side of the USB pins.
- **C23 to DVDD pins 51 and 10** (9.6 and 13.0 mm, two vias) is Raspberry Pi's back track and the ring under the chip: the pattern, so it stays.
- **Via-in-pad, 9 left:** RM2's six ground castellations (the only free copper beside them is under the module), U5's two tab vias (the regulator's output and heat go through them) and U2 pin 19 (no free spot within 2 mm).
- **VSYS and VBUS still cross under Y1 on the back**, behind both planes.
- The link between J6's two VBUS pin pairs is still 0.2 mm: the connector's locating holes leave no room for more.

XIN now runs under the crystal's body, between its two ground pads. That is short and has ground on both sides, but it is under the can: say if you would rather have it go round.

## Routing rule, 2026-11-16

The operator's rule (2026-11-15): every track runs at a multiple of 45 degrees, and each bend turns by exactly 45 or 90 degrees: no sharp corners, and no turn built from several small kinks. `check45.py` is the rule as a check; it read 203 flags on the 2026-11-11 board. The copper was fixed where it lay, not routed again, so the copper review's fixes above are kept. Each change was kept only if nothing came closer than its clearance, and the whole board was then put through DRC (with parity), `verify_reg.py`, `verify_pins.py` and `hw:verify rev-c`.

Where the 203 came from, and what was done:

- **Plane stubs.** `stitch.py` tried its vias every 15 degrees round a pad, so most stubs stood at 15, 30, 60 or 75 degrees. 19 vias moved round their pad onto a 45 degree direction (under 0.4 mm); the other stubs keep their via and bend once. The nine vias inside a pad stay inside it.
- **Joins at pads.** `centre.py` (LIV2's off-centre joins, 2026-11-08) pulled track ends onto pad centres and left the last leg at whatever angle that gave: most of the 1 to 20 degree legs at U1's pins and the 0402 pads. Each such stretch was drawn again between its fixed points as straight legs and 45 degree diagonals that end exactly on them.
- **Steps, teeth and points** the autorouter left where it changed track width: the neighbouring legs were slid until the short one was gone.

| | 2026-11-11 | Now |
|---|---|---|
| `check45.py --no-exempt` (counts everything) | 203: 91 angles, 76 odd bends, 35 short legs, 1 sharp corner | 12: the regulator's 10 and the 2 steps below |
| Segments, vias | 855, 168 | 819, 168 |
| Vias moved | | 22: 19 plane stubs' vias, and WGATE's, STEP's and SWDIO's by under 0.1 mm each |
| Vias inside an SMD pad | 9 | 9, the same ones |
| Track, both layers | 1646.1 mm | 1643.3 mm |
| Track necked to 0.11 mm | 73 segments, 50.5 mm | 39 segments, 34.2 mm |
| Segments under 0.05 mm, joints under 45 degrees | 0, 0 | 0, 0 |
| QFN pins whose track leaves through the side of the pad | 5 (pins 1, 9, 21, 61, 80) | the same 5 |
| Track ends inside a pad, off its centre | 15 | the same 15, and C23's ground track (below) |
| QSPI lengths, C15 to pin 32, XIN | | unchanged |
| USB pair, gap between the two, median | 0.15 mm | 0.15 mm |
| USB D-, J6 to R26 | 4.55 mm | 3.76 mm |
| DRC | 0 errors, 0 unconnected, 0 parity, 25 warnings | the same |

**The check itself was wrong in two ways, and is stricter now.** A step (two 45 degree bends turning opposite ways) passed or failed by the order its segments stand in the file, and a short leg cut into two collinear segments was never seen as short. By the check as first written the old board had 191 flags; by the corrected one, 203.

**Two steps are left, and `check45-exceptions.json` names them:** QSD2 at U1 pin 73 (0.10 mm sideways, a 0.14 mm leg) and QSCLK at pin 71 (0.12 mm, a 0.17 mm leg). The five QSPI lines leave pins 74 to 70, 0.4 mm apart, and run north side by side at 0.277 mm (0.15 mm track, 0.127 mm clearance). QSD1 can be no further west than x = 145.75 (C20's ground pad and its via), QSD3 no further east than x = 146.96 (the USB D+ via): 1.23 mm for four gaps of 0.277 mm, so 0.12 mm to spare. A step whose leg is 0.25 mm or longer moves a line at least 0.18 mm sideways, so each line must stand either on its pin or at least 0.18 mm off it. QSD1 must be at least 0.18 mm east of pin 74; QSD2 then cannot stand on pin 73 (0.22 mm from QSD1) and would have to be 0.18 mm east as well, then QSD0, then QSCLK, which puts QSD3 0.29 mm past its limit. Counting from QSD3 westwards fails the same way at QSD1. So at least two of the five steps are short. Moving C20, its via or the USB pair's vias would free them; those are the 2026-11-11 placement and its hand fixes, and were not touched.

**The regulator's tracks are Raspberry Pi's pattern and were not redrawn.** Five of its legs are off 45 degrees and one is a 0.17 mm step, as `reg_pattern.py` has them; they lie inside the pattern's copper zones. A sixth leg was ours, not Raspberry Pi's: `centre.py` had moved the start of C23's ground track to its via 0.05 mm onto the pad centre, which tilted it 5 degrees. On the operator's ruling it is back as `reg_pattern.TRACKS` has it, level from (150.52, 115.0) to the via at (151.1, 115.0): it starts 0.05 mm below the pad's centre, on the ground track that runs through the pad, inside the pad and the pattern's ground zone, so the copper is the same. `reg_pattern.py` already held the straight version and was not changed; `verify_reg.py` does not compare tracks, and reads 0 differences before and after.

**Operator's rulings, 2026-11-16:** the two QSPI steps are accepted as `check45-exceptions.json` records them; the regulator's exemption in `check45.py` is accepted; C23's ground track is to be straight, as above.

For whoever reads the copper next:

- Where a pad's centre does not lie on a 45 degree line from its track, the track now ends in a short diagonal inside the pad or via copper instead of a slightly tilted last leg: 27 end legs under 0.2 mm, 21 before. Nine of them reach outside the pad or via they end in, as nine did before (not all the same nine: WGATE's on the back and USB D-'s at R26 are new, STEP's and WPROT's are gone).
- WGATE's via under U1's west side moved 0.075 mm down, not up onto pin 6's line: ACT_LED and then SWDIO lie above it on the back at their clearance, with nothing over. Pin 6's track ends in it by a 0.14 mm diagonal, inside the via's ring.
- BOOT_R on the back now crosses under U4 at y = 105.2 instead of going round by the top edge: 2.2 mm shorter, 0.18 mm clear of the QSD1 and QSD2 vias below U4's pads and 0.14 mm from the QCS via where it turns, behind both planes from the QSPI lines on top.
- TRK0_B, RDATA_B, INDEX_B, the end of MTR_B, and the buzzer's and D2's tracks on the left were drawn again whole; they are slow lines with room round them.
- Several tracks keep their clearance to a neighbour and no more (0.127 mm, as the autorouter packed them): CHNG along SEL0 into pins 78 and 79, RDY at RDATA's corner near x = 126, y = 148, SWCLK between RDATA and the BUZZER via (0.01 mm over).

Freerouting has a 45 degree mode: `(snap_angle fortyfive_degree)` in the DSN file's `structure` section (its `Structure` and `AngleRestriction` classes read it). It was not used here, because routing again would have lost the hand fixes; a rebuild from `variants.sh` should set it, and will still need `check45.py`, since `stitch.py` and `centre.py` make their own off-angle legs.

## Original drive connector, 2026-11-17

The operator's request (2026-11-17): "lets build rev c with the floppy connector on it - use the odd pins as detection mechanism. We need silkscreen to clear say "FROM MB", "EXT DRV" so people don't wire it wrong". Then: "yeah just extend the board slightly"; "I would like it to be automatic, so when a physical drive is present it just 'works', by becoming df0: as default, then df1, df2 is the wififloppy"; and "we dont want an option to switch the physical drive to df1, its not needed. We just need an option to turn it off, as it wasn't there".

### What is on the board

| Ref | Part | What it does |
|---|---|---|
| J5 | 2x17 keyed IDC header, same footprint as J1, silk **EXT DRV** | The original drive's ribbon. Every even pin is J1's, straight through, except pin 10 (the drive's select, gated below), pin 12 (SEL1, **not** passed on: the board is DF1 when the drive is fitted) and pins 4, 6, 14 (unconnected, as on J1). Odd pins are ground except **1 and 33** |
| J5 pins 1, 33 | presence sense, net DRV_DET_B | A floppy drive grounds its odd pins. R37 (10k) pulls the net to 3.3 V, so: drive on the ribbon, low; nothing plugged in, or a ribbon with no drive, high. R38 (1k) in series to U8 |
| U6, Q9, R35 | 74LVC1G02 NOR + BSS138, 1k pull-up to +5 V | J5 pin 10 is pulled low (drive selected) only while the Amiga's SEL0 is low **and** DRV_EN_N is low. U6's input is 5 V tolerant and reads SEL0_B straight from J1 pin 10 |
| R36 | 10k pull-up on DRV_EN_N | A board that is unpowered, in reset, in BOOTSEL or not yet flashed leaves the drive deselected (it then releases every line) |
| U8 | PCA9536 (VSSOP-8), I2C address 0x41, on the OLED/NFC bus | IO0 reads DRV_DET, IO1 drives DRV_EN_N. IO2 and IO3 unused |
| U7 | 74LVC1G97 wired as a 2:1 mux | Feeds U2's A0 (rev B: SEL0_B): SEL0_B while DRV_EN_N is high, **SEL2_B** while it is low. So with the drive on, the GPIO the firmware reads as SEL0 (GP2) carries SEL2 |
| J9, R39 | 2-pin header, silk **SEL2**, 1k pull-up to +5 V | SEL2 by a wire from the external DB23 port (pin 9). The A500's CN11 has no SEL2 (pin 14 is not connected, schematic p.8). Unwired, the pull-up keeps it deselected |
| J8 | TE/AMP 171825-4 keyed floppy power header (2.5 mm, LCSC C210162, hand-fitted), silk **DRV PWR**, 7.95 mm below J2 (**PWR IN**, the same part) | +5 V (through F2), GND, GND, NC: the drive's power. J8 is turned round against J2, so its pin 1 sits at the right |
| C32-C34 | 100 nF | U6, U7, U8 |

### Changes from the plan, and the operator's rulings (2026-11-18)

The plan was a free RP2350 GPIO each for the sense, the enable and SEL2, with SEL0 reaching U2 as on rev B. Two parts of that changed; the operator approved both on 2026-11-18 ("APPROVED both deviations").

- **Ruling 1, the PCA9536 for the sense and the enable (no new RP2350 GPIOs).** The plan was a GPIO each for the sense, the enable and SEL2. Every free U1 pad is boxed in: GPIO14-17 have TRK0's track 0.3 mm from their pad ends with WPROT, ACT_LED, WGATE and SWCLK running north-south on the back under them; GPIO20's escape via is shut in by the same back tracks; GPIO26-28 are behind the crystal's and WL_CS's copper; GPIO30-46 on the east and south sides could only be reached by tracks under the QFN body, 3 to 5 vias and about 60 mm each, across the board. So the sense and the enable go through U8 on the existing I2C bus (two tracks from J4 along the top edge).
- **Ruling 2, the SEL0/SEL2 mux in front of U2 (net SEL0M_B).** SEL0 no longer reaches U2's A0 directly: U7 passes SEL0_B while DRV_EN_N is high and SEL2_B while it is low. With no GPIO free for SEL2, this puts SEL2 on GP2 when the original drive is DF0, and the firmware needs no new PIO input: SEL0, SEL1, MTR and DIR stay the four consecutive GPIOs GP2-5. The cost: a dead U7 takes away the board's own select; with DRV_EN_N's pull-up a board in reset still hands U2 SEL0.
- **U6 reads SEL0_B (5 V side)**, not U2's 3.3 V output: the 74LVC1G02's inputs are 5 V tolerant, and J1 pin 10 is next to J5 while U2's output is across the board.
- **J2 and J8 are keyed floppy power headers** (operator, 2026-11-18: "the keyed plugs like the original one"), TE/AMP 171825-4, the header a 3.5" drive carries, so the Amiga's and the drive's power plugs fit only one way. Footprint `wifi-floppy-lib:TE_AMP_EI_171825-4_1x04_P2.50mm_Vertical`, drawn from TE customer drawing C-171825 rev Y4 (2.5 mm pitch, 0.95 mm holes, body 10.0 x 4.9 mm, pins 2.4 mm from the locking wall, which the silkscreen draws double with its centred hole). KiCad has no model for it: the 3D view borrows JST XH B4B-XH-A, squashed to 4.9 mm deep, which is 2.8 mm longer than the real part. J9 stays a vertical header on the outer edge.
- **Wrong-way protection** (operator, 2026-11-18): each header reaches +5V through its own resettable fuse, F1 (J2) and F2 (J8). F1 carries the board and the drive, so it is the bigger one: LUTE 1206L150/16NR (1.5 A hold, 3.0 A trip, 16 V, LCSC C22379952; operator 2026-11-19, after a Chinon FZ-354 rated 0.7 A). F2 carries only the drive: RUILON SMD1206P110TF/16 (1.1 A hold, 2.2 A trip, 16 V, LCSC C46970781). and D5, an SMF5.0A TVS (5 V standoff, 9.2 V clamp, LCSC C2758488), sits across +5V and GND beside D1. Swapping the two plugs is harmless: both headers are the same 5 V. A plug forced on backwards puts the supply's pin 4 (12 V on a floppy power plug) on pin 1: D5 clamps it and the fuse in that header opens, so 12 V reaches neither the board, the drive nor the Amiga's 5 V. A long overload can leave D5 shorted; the fuses then hold the supply off until it is replaced. The fuses and D5 are fitted by JLC; the two headers are hand-fitted.
- **Layout of the power corner:** J2 (pins x 121.3 to 128.8, y 143.15, pin 1 left) and J8 (y 151.1, turned round, pin 1 right) with F1 and F2 in the row between, each in line with its header's pin 1; their +5V ends meet in the middle, go up between J2's two ground pins (0.4 mm) to the +5V track over J2 (C3, R1-R12, U2), and on along the right of the headers down to D1 and, on the back along the bottom edge, to the strip. RDY and RDATA, which crossed that row, now run on the back under the fuses and come up beside D1.
- **Refs:** J7 is the SWD connector, so the drive's power is J8 and SEL2 is J9.
- **Outline:** 74.55 x 56.1 mm (was 61.45 x 54.1), widened 13.1 mm to the left, and 2 mm taller at the top (operator, 2026-11-18: "make the board 2mm taller for bigger labels"); the antenna corner is unchanged. J5 stands 10.75 mm left of J1 (0.24 mm between the two shrouds' silk), and a 3.6 mm strip outside J5 holds the small parts, J8 and J9.
- **Off is the hardware default.** DRV_EN_N is pulled high: the drive is never selected unless the firmware asks for it.

### Layout

- **Outline** 74.55 x 56.1 mm, from 61.45 x 54.1: the left edge moved from x 101.05 to 87.9, and the top edge from y 100 to 98 (2026-11-18). The 45 degree cut by the USB connector runs on along its own line, so J6 still sits at its edge. The whole-board zones (GND on F.Cu, B.Cu and In1, +3.3 V on In2) moved with both. The antenna corner (bottom right) is unchanged.
- **J5** at x 95.25 (J1 at 106.0), rows level with J1's. Its 12 straight-through lines run on the back between the two headers, each at mid-row past J1's ground pins (0.218 mm over clearance each).
- **The strip** left of J5 (x 87.9 to 91.6) holds, top to bottom: U8, C34, R36, R37, R38 (on its side, to keep the courtyards apart), J9, R39, U7, C33, U6, C32, Q9, R35, and at the bottom a +5V via where J8 used to be. Everything is 0402 or SOT-23 and on the top.
- **Long runs:** OLED_SCL and OLED_SDA leave U8 along the top edge on F.Cu, above both headers, to J4 pins 3 and 4; SEL0_B leaves J1 pin 10 west in row 5's gap; SEL0M_B crosses both headers in row 7's gap on F.Cu and reaches U2 pin 2 over both layers (3 vias); DRV_SEL_B reaches J5 pin 10 on the back between J5's two rows; DRV_DET_B runs from J5 pin 1 diagonally into the strip, and down the back beside J5's odd row to pin 33; +5V comes from J8 pin 1 on the back along the bottom edge (0.6 mm) to a via at the strip's foot, and up the strip at 0.25 mm.
- **Copper:** 140 more segments and 35 more vias (959 and 203 on the board, from 819 and 168; 957 segments after the 2026-11-18 edge fix). The SEL0_B run from R8 to U2 pin 2 (4 segments) is the only copper of the old board taken out. The OLED tracks between J4 and J3 are untouched.
- **Close to the edge:** fixed 2026-11-18. DRV_EN_N ran 0.295 mm from the left edge beside R37. R37's +3.3 V via moved 0.15 mm east, next to its own pad, and DRV_EN_N now runs straight down with its centre 0.48 mm in from the edge (0.405 mm from copper to edge) from R36 to U7 pin 6, 0.145 mm from R38's pad; check45 still passes. U8's ground via is 0.3 mm from the edge.
- **Checks after the change:** `check45.py` passes (the same 2 accepted steps and the regulator's 10), DRC 0 errors / 0 unconnected / 0 parity, ERC 0, `verify_sch.py` 82 of 82 nets, `verify_pins.py` 210 of 210, `verify_reg.py` 0 differences, `pnpm hw:verify rev-c` passes.
- **Silkscreen:** top, in the 3.4 mm above the two shrouds: "EXT DRV" and "FROM MB", 1.6 mm high (1.4 mm wide, 0.25 mm stroke), one over each shroud. Each header is 11 mm wide, so the names alone fit at that size and the references J5/J1 moved to the back labels. J5 has the same pin-1 triangle as J1. Beside the strip: "SEL2" at J9 (0.8 mm). Under the power headers: "PWR IN" (J2) and "DRV PWR" (J8), 0.8 mm. Back: "J5 EXT DRV" and "J1 FROM MB" at 1.5 mm between the two headers, and "J9: SEL2 from EXT port". The small parts' references are hidden, like the other new parts'.
- **Buzzer is off the board (operator, 2026-11-18):** BZ1 is now a 2-pin 2.54 mm header (pin 1 +, marked "+"; pin 2 to the switching FET) in place of the 12 mm PS1240, so any buzzer can sit on Dupont wires. It stands on the old part's right-hand pads; a via joins the + track where the old part's left pad was. **Hand-fitted (operator, 2026-11-18):** every header (J1, J2, J3, J4, J5, J8, J9) and BZ1 is excluded from the BOM and the position file (not DNP, so they still show in the 3D view), so JLC does not place them; JLC fits the SMD parts, F1, F2 and D5 included.

### Firmware (operator's spec 2026-11-17; built 2026-11-19, branch feat/orig-drive, not yet on a board)

One setting, **Original drive: Auto (default) / Off**, in the web app's Board settings, shown only for a board whose U8 answers.

- **Decided once, at power-on** (operator ruling 2026-11-19: "At power-on", not live). Before `bus_out_init` and every state machine is given its select pin -- so before Kickstart's drive-ID read -- the firmware reads U8 (I2C 0x41, input register, IO0 = DRV_DET). A setting changed in the web app is stored and acts at the next power-on ("Applies the next time the Amiga is switched on"); a drive plugged or unplugged while running changes nothing until then. Kickstart reads the drive IDs only at its own reset, so a live change would not have reached a running Amiga anyway.
- **Auto, drive found (DET low):** U8's IO1 (DRV_EN_N) is made an output at 0 (output register first, then configuration), so U7 hands GP2 SEL2 and U6/Q9 pass SEL0 to the drive. The board's two units swap lines: **unit 0, its main drive, answers on GP3 (SEL1) as DF1**, and **unit 1, its second drive, on GP2 (SEL2) as DF2** -- reachable only with J9 wired; unwired, R39 holds SEL2 high and it is never selected. Unit 0 then gets DF1's drive-ID rule (the answer restarts on an ID change, since the motor line the board sees is DF0's). Nothing of the board answers SEL0: the board cannot even see it (GP2 carries SEL2).
- **Off, or no drive, or Auto with no drive:** U8 is written back to all inputs (it keeps its registers through an RP2350 reset, such as an OTA reboot), R36 holds DRV_EN_N high, and the board is DF0 + DF1 exactly as on rev B.
- **No U8** (rev A/B), a NAK, a timeout or a held bus: "no drive", U8 left alone, DF0 + DF1. Such a board sends nothing new to the server.
- **Code:** `orig_drive.c/.h` (the decision, U8's register values, the unit-to-line map `PIN_SEL_OF(d)`; host-tested in `test_orig_drive.c`), every select-pin use in `bus_out.c`, `bus_gate.c` (`bus_step_decode` maps lines to units) and `main.c` goes through `PIN_SEL_OF`; the setting is a second block (`'ORG1'`) after DF1's on the drive store's page, so older firmware still reads its own record; `device_client.c` sends `&origAck=` and `"origDrive":{"mode","version","present","active"}`, and takes the poll's `origDrive {seq, mode}`.
- **Web app:** while the board reports the drive in use, Drive numbers is DF1 + DF2 and locked; when it reports it not in use (Off, or unplugged) after being in use, DF0 + DF1.
- **Not handled:** the motor line the board sees on J1 is DF0's (MTR0D on the A500's internal connector), so with the drive as DF0 the board's main drive's "motor on" (disk-swap holds, the store's idle test, the activity LED) follows the real DF0's motor. That only makes the board wait longer before a swap or a settings write; it is the same situation the board's DF1 has always had.

### Owed on the bench

- That the operator's drives ground pins 1 and 33 (continuity from each to the drive's ground), and that a bare ribbon reads high.
- SEL2 from the DB23 port on a real A500, with the board as DF2.
- The firmware mode on a rev C board: power on with a drive on EXT DRV and the setting Auto (the drive boots as DF0, the board's disk is DF1), then Off (the board is DF0 again at the next power-on), and with no drive.
- VOL on the shared lines with the board and a drive both on the bus (the study's measurement 2).

## Parts

From Pimoroni's Pico Plus 2 W schematic unless noted.

| Ref | Part | Note |
|---|---|---|
| U1 | RP2350B, QFN-80 | |
| U3 | W25Q128JVSIQ, SOIC-8 208 mil | Pimoroni's schematic names W25Q128JVPIQ: same family and capacity, check the package suffix when buying |
| U4 | IS66WVS16M8FBLL-104NLI, SOIC-8 150 mil | **16 MB, not Pimoroni's 8 MB.** APS6404L-3SQR is pin-compatible and fits the same pads |
| M1 | Raspberry Pi RM2 | Own antenna. Hand-made footprint from RM2 datasheet figure 6 |
| U5 | NCP1117ST33T3G, SOT-223 | **Not Pimoroni's AP7366** (the 2026-10-20 rev C note's part, easier to solder and cool) |
| L1 | Abracon AOTA-B201610S3R3-101-T | Raspberry Pi's polarity-marked inductor, LCSC C42411119. **Not Pimoroni's MLZ2012M3R3HT000**: see "Core regulator" |
| Y1 | Abracon ABM8-272-T3, 15 pF load caps | Raspberry Pi's crystal, LCSC C20625731; JLC's RP2350B page names the same one |

Left out as nothing here uses them: the VSYS sense divider and its MOSFET, the 1k links from GP26-28 to GP40-42, the user switch, the Qw/ST connector (its GP4/GP5 are MTR and DIR here; operator confirmed 2026-11-05), the 40-pin header.

The reset button is out (operator, 2026-11-05: BOOTSEL is needed, PIM726's RESET is not). Test pad TP1 on RUN replaces it; RUN keeps its internal pull-up (RP2350 pin table), as on Pimoroni's sheet.

**Scope (operator, 2026-11-05): everything stays as it is with a PIM726.** So the Amiga RESET line and keyed I2C connectors from the earlier rev C plan are not on this board. The original-drive connector came back on 2026-11-17 (operator's request), as J5 EXT DRV with its own select gate: see "Original drive connector". Firmware does not use what is left out: GP26-28, GP43 and GP45 appear in comments only.

## Schematic

`rev-c.kicad_sch` is rev B's sheet with the module out. `mcu.kicad_sch` (RP2350B, supplies, crystal, RM2) and `support.kicad_sch` (USB-C, 3.3 V, flash, PSRAM, BOOTSEL, debug) hold the module's parts, after Pimoroni's sheets. `rev-c-schematic.pdf` is the print. All new symbols are in `rev-c-lib.kicad_sym`; apart from RM2 (drawn from RM2 table 2) and the PSRAM (KiCad's APS6404L with ISSI's value) they are KiCad's own.

The sheets are the source: edit them in KiCad. `build_board.py` reads their netlist for names, values, footprints and links, which is why parity is clean. Swapping MTR and DIR, or removing a PWR_FLAG and a no-connect, in a copy made `verify_sch.py` fail, as it should.

Differences from Pimoroni: the core regulator and crystal (below), NCP1117 with 10 uF either side (AP7366, 2.2 uF; the 2026-10-20 note's part), 16 MB PSRAM, 10 uF added at RM2's VDDBAT, BOOTSEL as 1k and switch without their diode and user-switch network. Pull-ups (flash CS 3k3, PSRAM CS 100k) and the USB series resistors (27.4 ohm) are Pimoroni's.

## Core regulator

Operator's decision, 2026-11-05: Raspberry Pi's pattern, an exception to "same as a PIM726". `reg_pattern.py` holds it, taken from Raspberry Pi's RP2350 minimal design R4 (MIT, see `../NOTICE.md`) and datasheet section 6.3.8; `verify_reg.py` checks the board and sheets against it. The VREG pins have the same order and pitch on our QFN-80 as on the QFN-60 it was drawn for.

| | Pimoroni's sheet, and rev C before | Now | Datasheet |
|---|---|---|---|
| L1 | MLZ2012M3R3HT000, about 350 mA, 260 mOhm max, unmarked | AOTA-B201610S3R3-101-T, 2.4 A, 140 mOhm max, marked | at least 1.5 A, at most 250 mOhm, polarity-marked |
| COUT, C23 | 10 uF | 4.7 uF | 4.7 uF +/-20% |
| CIN, C21 | 10 uF | 4.7 uF | at least 4.7 uF |
| RFILT, CFILT (R20, C22) | 27.4 ohm, 2.2 uF | 33 ohm, 4.7 uF | Raspberry Pi's design |
| Second COUT, C15 at DVDD pin 32 | 100 nF | 4.7 uF | recommended |

LX is 4.0 mm on the top layer with no vias. In1 is cut away under L1 and LX (figure 24). The top pour stays out, so the regulator's high-current ground meets the rest at two vias, and CFILT has its own via. VREG_FB comes from COUT, and COUT reaches the DVDD ring by a 0.6 mm track on the back, as Raspberry Pi route it. Moving one of these parts means moving them all.

**L1 has a right way round.** Pad 1, the dot, goes to DVDD: the symbol was flipped so its pin 1 is DVDD. RPROM's README warns that JLC's placement file needed L1's orientation fixing by hand: check it on the assembly preview.

The pattern is copied, not proven here: Raspberry Pi test it on their board, and no rev C board has been built. CIN and COUT need low ESR (50 and 250 mOhm); Raspberry Pi use GRM155R60J475ME47D for all three 4.7 uF parts.

## RM2 antenna

The module sits in the bottom right corner with its antenna on the board edge. Of Raspberry Pi's 35.5 x 18.5 mm keep-out, only 26 x 5 mm is on the board; the rest is air. It is a rule area on all layers, about where rev B's was. In a case, what is beyond the edge also counts.

## 16 MB PSRAM: what is and is not known

The operator confirms the RP2350B supports 16 MB of PSRAM (2026-11-05). What follows is what was checked here.

From the ISSI datasheet and `hardware_psram/psram.c`: same pinout and commands as the APS6404 (35h, EBh with 6 wait cycles, 38h), 2.7-3.6 V, 1024-byte pages. The pico-sdk's size detection names ISSI's 16 MiB ID, and it breaks bursts at 1024 bytes, so a burst cannot cross the part's two stacked dies (its datasheet forbids that). **None of it has run on hardware.** Firmware needs `PICO_PSRAM_SIZE_BYTES` and `SLOT_COUNT` raised to use more than 8 MB.

## Owed before a fab order

0. **The original-drive connector** (2026-11-17): its firmware mode and bench checks, listed in "Original drive connector". The strip's parts and copper are generated and hand-placed like the rest; nobody has read them.
1. **A person reading the schematic.** Nobody has yet.
2. **A person checking the core regulator against datasheet figures 23 and 24**, and the crystal: Y1's placement and tracks are still autorouted, its part and caps are now Raspberry Pi's.
3. **A person reading the autorouted copper:** QSPI lengths, the USB pair (12 Mbit/s, so no impedance control needed, but keep it short), the floppy lines. It has too many vias. The 2026-11-11 review fixed its nine findings as far as the table above says (QCS and SD1's length to the flash are the leftovers); the copper it did not touch is still autorouted.
   LIV2 read it on 2026-11-08: tracks joined pads off-centre (the mask opening is 0.05 mm larger than the pad, so the copper beside it lies bare and invites bridges), U5 is in the way of U1's left-side signals, and the autorouter's copper is untidy generally. `centre.py` fixed 106 of the joins on this board, with DRC unchanged and the regulator untouched; 22 signal joins would come too close to other copper and need a person (it lists them), and 28 power stubs end on a via inside an SMD pad (via-in-pad, a solder-wicking risk). Moving U5, C29 and C30 4 mm down took 22% of the bottom-layer copper out of that corner (309 to 241 mm) and 6 vias, but Freerouting then leaves 5 connections unrouted, and this pipeline also leaves 4 unrouted without the move, so the move is not on this board yet.
4. **Footprints against samples:** RM2, USB-C, buttons.
5. **Board-edge clearances:** SW1 moved in 0.3 mm, now about 0.55 mm. M1 at the edge is intended.
6. **Sourcing:** not checked. The JLC search was down; JLCONE not used.
7. **Heat:** 5 V to 3.3 V at Wi-Fi peaks is about 0.7 W in U5. Measure it.

## Rebuild

In order, with KiCad's Python and Freerouting 2.5.0: `variants.sh` runs `build_board.py` (places), `regulator.py` (the regulator's copper), `stitch.py` (joins power pins to the planes), Freerouting on the outer layers, and `route.py` (adds the planes and pours), into `v1/`. Then by hand: `clean.py v1/rev-c.kicad_pcb v1/drc1.json` removes the router's stray vias and widens any neck below 0.09 mm, `finish.py` adds fiducials and sets the silkscreen, `centre.py v1/rev-c.kicad_pcb` brings tracks onto their pads' centres, `verify_pins.py` checks. The fiducials landed at free spots, not in the corners: place them properly in KiCad. Part references on the new parts are hidden until someone places them.

**Since 2026-11-11 the board file is the source for the copper.** The review's fixes and the 2026-11-16 routing-rule pass were made on `rev-c.kicad_pcb` itself; the steps above would rebuild the board without them, and with `stitch.py`'s and `centre.py`'s off-angle legs. `rules.py` still holds the net classes. `check45.py rev-c.kicad_pcb` belongs with DRC after any change to the copper.

`package.sh` builds `rev-c-kicad-project.zip`: the project with `wifi-floppy-lib` copied in and the library tables pointed at the copies, so it opens anywhere with KiCad 10. Rebuild it after any change.

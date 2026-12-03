# WiFi Floppy rev D: floppy emulator + wifirom ROM-adapter host on one RP2350B

One RP2350B (chip-down, 16 MB flash, 16 MB PSRAM, Raspberry Pi RM2 radio) that is the Amiga floppy emulator (DF0/DF1,
original drive pass-through) **and** the host for the wifirom ROM adapters: two FFC ports (J10 ROM A, J11 ROM B) and the
Amiga reset line (J12). It runs from either ROM socket, the floppy power header, or USB. Rev D supersedes rev C
(`../rev-c`, kept for history only; rev D started 2026-12-02 as its copy).

**Status (2026-12-02, night): fully routed and every check passes; the whole-board hand re-route is done to the
operator's standard** (2 jogs and 5 off-45 segments left, all Raspberry Pi's fixed regulator pattern; 0 90-degree bends) (operator: "rev c is dead and surpassed by rev d", no Freerouting, "handroute to same standard"). Done:
the power group (C16's own plane via, C29 at U5, the DVDD ring, power widths), a re-draw of every flawed chain that
could be fixed on its own pads, vias and layer, group (a), QSPI + USB (the two check45 exceptions and five jogs gone), and
group (b), the floppy bus west of U1 with everything that crossed it (bus, FET lines, BUZZER, OLED, SWD, J7 to the top
edge, C11, the +5V/VBUS width ruling), group (c), the crystal, group (d), the radio, and group (e), the misc lines; track widths per class are DRC-enforced. See "Whole-board hand re-route". Silkscreen tidied and JLCPCB files made (2026-12-03, see "Silkscreen tidy" and "Fab files (JLCPCB)"). Not yet ordered: see "Owed before a fab order" (75 parts still have no LCSC number, R12's is wrong).

**How the board reads, end to end (west to east):** the floppy side at the west end (J5 EXT DRV and J1 FROM MB, the
strip of select-gate parts outside J5, the 1k pull-ups and the open-drain FETs Q1-Q6, the power headers J2/J8 at the
bottom), then U2 and the regulator U5 in the middle, then U1 with its flash, PSRAM, USB-C and crystal, then the ROM link
at the east end (the 33R column, J11/J10, J12 RESET, SW1), with the RM2 radio in the south-east corner and its antenna on
the board edge there. Operator preference (2026-12-02): keep it that way, floppy at one end and Wi-Fi at the other; no
move made in the re-route works against it, and nothing new is closer to the antenna.

## Checks (2026-12-02, after re-route groups 1-2, (a) QSPI + USB, (b) floppy bus, (c) crystal, (d) radio and (e) misc)

| Check | Result |
|---|---|
| KiCad DRC, with schematic parity | 0 errors, 0 unconnected, 0 parity, with every class's track-width minimum enforced by `rev-d.kicad_dru` (Default 0.15, Power 0.2, Reg 0.5 mm; named exceptions below). 0 silkscreen warnings (was 43: 23 silk over copper, 16 silk to board edge, 4 silk overlaps; see "Silkscreen tidy"). 8 warnings, all `lib_footprint_mismatch`: the 8 footprints whose silkscreen was clipped on the board (M1, J6, J7, Q9, TP1, U6, U7, U8) differ from their library copies in silk only |
| ERC | 0 errors, 0 warnings |
| `verify_sch.py` | 122 of 122 nets match (board 122, schematic 122, differing 0) |
| `verify_pins.py rev-d.kicad_pcb` | 310 of 310: firmware/SDK/datasheet pins, the ROM-link GPIO map, SPI functions, ADC pins, J10/J11 pin by pin against the wifirom main board's `parts.json`, 33R per link line, pull-ups, dividers, OR diodes, J8 fed only from +5V |
| `verify_reg.py` | 0 differences (Raspberry Pi's core-regulator pattern untouched) |
| `check45.py` | PASS, no accepted exception; the regulator's own 10 flags |
| ralice `trackgeom.py`, whole board (`.bench/rev-d/geom.py`) | 1119 segments, 265 vias (was 1225 / 283 before group (b)): 0 acute, 0 hairpins; 5 off-45 and 3 kinks, all inside the core regulator's pattern (fixed); 2 jogs (was 14; both the regulator's own) and 0 90-degree bends (was 9), each listed with its reason under "45-degree rules" |
| ralice `trackgeom.py`, copper new since rev C | 560 segments, 106 vias: 0 off-45, 0 acute, 0 kinks, 0 hairpins, 0 jogs, 0 90-degree bends |
| `.bench/rev-d/widths.py` (class widths) | below class: only the regulator pattern's own 0.15 mm tracks and the named 0.25 mm +5V/VBUS branches; above class: +5V_A/+5V_B 0.3 mm (the FFC pad width), the DVDD ring 0.4 mm (recorded exception) and the regulator's 0.6 mm feed |
| `pnpm hw:verify rev-d` | passes |
| `.bench/rev-d/build.sh` | rebuilds this board from rev C's file with every step in order, `fields.py` (values and fields from the sheets' netlist: F2's 1.5 A LUTE) and `silk_tidy.py` last: 0 of 4081 items differ from the committed board (tracks, vias, zones, footprints, pads, every silkscreen shape and text, every field) |

## ROM link pin map (paste into the firmware's rev D board table)

Port B's lines and both VSENSE are on U1's east pads above pins 50/51, port A's, RUN_B and the reset lines below and on the
south corner, so each group heads for its own connector (slow lines re-assigned 2026-12-02; the SPI pins are as specified).

| Port | Line | GPIO | QFN pin | Function |
|---|---|---|---|---|
| A | MISO | GP32 | 40 | SPI0 RX |
| A | SCK | GP34 | 43 | SPI0 SCK |
| A | MOSI | GP35 | 44 | SPI0 TX |
| A | nCS | GP36 | 45 | software chip select |
| A | READY | GP33 | 42 | input |
| A | RUN | GP28 | 36 | open drain, 10k (R47) to +3.3V |
| A | SWDIO | GP30 | 38 | |
| A | SWCLK | GP31 | 39 | |
| B | MISO | GP40 | 49 | SPI1 RX |
| B | SCK | GP42 | 53 | SPI1 SCK |
| B | MOSI | GP43 | 54 | SPI1 TX |
| B | nCS | GP44 | 55 | software chip select |
| B | READY | GP41 | 52 | input |
| B | RUN | GP37 | 46 | open drain, 10k (R57) to +3.3V |
| B | SWDIO | GP38 | 47 | |
| B | SWCLK | GP39 | 48 | |
| A | VSENSE | GP45 | 56 | ADC5, +5V_A / 2 (R48/R49) |
| B | VSENSE | GP46 | 57 | ADC6, +5V_B / 2 (R58/R59) |
| - | RST_SENSE | GP26 | 27 | reads /RESET through R61 10k |
| - | RST_DRV | GP27 | 28 | Q10 gate (R60 10k pull-down): high pulls /RESET low |
| - | FLOPPY_5V_SENSE | U8 (PCA9536, I2C 0x41) IO2 | - | floppy +5V present (below) |

```c
// rev D ROM link (wifi-floppy/hardware/rev-d/README.md)
.link_ports = 2,
.port = {
  { .spi = 0, .run = 28, .swdio = 30, .swclk = 31, .ready = 33, .miso = 32, .ncs = 36, .sck = 34, .mosi = 35, .vsense = 45 },
  { .spi = 1, .run = 37, .swdio = 38, .swclk = 39, .ready = 41, .miso = 40, .ncs = 44, .sck = 42, .mosi = 43, .vsense = 46 },
},
.amiga_rst_out = 27, .amiga_rst_in = 26,
// floppy 5 V present: PCA9536 (0x41) input register bit 2 (IO2)
```

## ROM link (sheet `rom-link.kicad_sch`)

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

**FFC current (Jushuo AFC01-S14FCA-00 datasheet, LCSC C262663, section 3 "Ratings"):** rated current 0.5 A (max),
50 V, contact resistance 20 mOhm max (60 mOhm after 20 matings), temperature rise 30 C max at rated current (UL 498).
The board's worst case from one socket is about 0.35 A through pins 2 and 13 together, 0.175 A per contact: 35% of the
rating (the datasheet gives the rating per position, as is usual for these connectors).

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

### Floppy-5V sense (U8 IO2)

On ROM or USB power alone the floppy bus pull-ups are unpowered, so U2 reads every Amiga line low, i.e. "asserted".
R62 (4.7k) from the floppy +5V to U8's spare IO2, R63 (10k) to GND: 4.75 V gives 3.23 V (5.25 V gives 3.57 V); PCA9536 I/O
are 5 V tolerant (VI/O max 5.5 V), VIH 2.0 V, VIL 0.8 V. With the floppy side unpowered R63 holds IO2 at about 0.1 V against
the PCA9536's 100k internal pull-up. Net FLOPPY_5V_SENSE; the divider sits beside the floppy pull-ups (R7) and the line runs
up the back and along the top margin to U8 pin 3.

**Firmware rule (for the firmware agent):** read U8's input register at power-on, with DRV_DET, and whenever the board is
idle (it is on the OLED/NFC I2C bus anyway). **While IO2 reads low, the floppy side is absent: ignore the floppy bus
entirely** (no drive emulation, no selects or motor acted on, no writes accepted, the original-drive logic off). When it
goes high, start the floppy side as at power-on.

## Layout

- **Outline** 88.3 x 56.1 mm: x 87.9-176.2, y 98-154. The east widening (x 162.4-176.2) runs from y 98 (the top edge's height; the top edge west of it is unchanged, so J6's USB-C keeps its notch-free edge at y 102.2) down to y 137.3, where the edge steps back to x 162.4: the RM2 corner, its antenna and its keep-out are unchanged.
- **East edge**: J11 ROM B (centre y 118.0) above J10 ROM A (y 130.4), fronts at the edge, cable openings out, the main board's contact side. **SW1 BOOTSEL** in the widening's top right corner at the edge (silk "BOOTSEL"), clear of everything around it.
- **Resistor column at x 164.4**: port B's divider and 10uF (R58/R59/C36) above its seven 33R; between the two groups the RUN pull-ups (R57, R47) and port A's divider and 10uF (R48/R49/C35); port A's seven 33R below. Fan-in from each 33R by one 45-degree diagonal into its pin.
- **Power**: D7 (port B) above J11 and D6 (port A) between the groups, their cathodes joined on the back and to VSYS at D3 by a 0.5 mm run north of every ROM-link line (top layer at y 113.95 from D3's cathode, back layer east of x 162). +5V_x 0.3 mm from pins 2 and 13 to each diode's anode.
- **Reset**: J12 in the free corner east of the RM2's lines (x 156.6-162.1, y 127-134.4), Q10, R60, R61 at the bottom of the widening.
- **Silkscreen**: ROM B, ROM A, BOOTSEL, RESET on the front; "J11 ROM B", "J10 ROM A", "J12 RESET" on the back; the board name in the widening's top left corner.
### Around U1's east side (redone 2026-12-02; rev C superseded)

| Change | Why |
|---|---|
| C18 (DVDD pin 51) and C17 (IOVDD pin 50) level and stacked at y 121.6 / 122.6, their GND pads sharing one plane via (154.8, 122.1); C17's +3.3V plane via on pin 50's inner side under U1 | the back is clear of decap vias from y 119.3 to 125.1 but for that one via. **Pin to cap: C18 1.62 -> 1.22 mm, C17 2.24 -> 1.31 mm.** C19 unchanged; C16 turned level later the same day (see "The U1 escape") |
| SW1 (BOOTSEL) to the widening's top right corner; BOOT_R to it on the back (18 mm, 1 via) from where it used to turn south; its run down the east side, via and the top-layer track under SW1 gone | out of the corridor east of U1 |
| RUN's track (under pins 36-40, east to TP1) removed; TP1 directly below pin 35 on a 1.05 mm stub | it boxed in GPIO28-32. TP1's courtyard overlaps U1's and C15's: `rev-d.kicad_dru` allows that for TP1 only (bare probe pad, nothing fitted); no clean spot has freed up |
| VSYS's back-layer run 0.72 mm east (x 157.6), its via below D3's cathode; the branch to D6/D7 north of the corridor | room for the up-vias west of it |

## 45-degree rules (operator; ralice trackgeom)

Copper added for rev D: 0 off-45, 0 acute, 0 kinks, 0 hairpins, 0 jogs, 0 90-degree bends. The whole board after the
2026-12-02 clean-up (jogs taken out by sliding a straight run onto its neighbour's line, 90-degree corners mitred wherever
the chamfer keeps its clearance, `.bench/rev-d/dejog.py ALL=1`): see the checks table; what is left:

- the 5 off-45 segments and 3 kinks are Raspberry Pi's core-regulator copper (`reg_pattern.py`), which must not change;
- the remaining jogs and 90-degree corners are all rev C copper, where `dejog.py`'s slide or mitre would come closer than
  0.127 mm (0.15 mm for VSYS/VBUS) to the copper named below, or must not change. `dejog.py ALL=1` was run again on the
  finished board (2026-12-02, after the U1 escape) and changes nothing, so none of them can be fixed by a slide or a
  mitre alone: each needs its neighbour moved first. The lists are `geom.py --list` with `.bench/rev-d/why.py`'s nearest copper;
- `check45-exceptions.json` is empty: the two QSPI steps at U1 pins 71/73 went with group (a).

Jogs (2 after group (d), both in the regulator's pattern; the leg between the two 45-degree turns, and why it stays). The GND and the first DVDD row are Raspberry Pi's regulator pattern (fixed); the rest wait for their group's rip-up:

| Net, layer | At | Leg mm | Why it stays |
|---|---|---|---|
| GND, top | (150.46, 116.39) | 0.17 | C22's ground stub between U1 pin 61 (VREG_AVDD, 0.34 mm) and VREG_LX (0.36 mm), in the regulator's pattern |
| DVDD, top | (149.03, 116.38) | 0.50 | USB_DM_RP on both sides (0.28 mm); DVDD is the regulator's net |

90-degree bends: none (9 before group (b); the floppy bus's, RDATA's, the radio's, ADC_AVDD's and OLED_SDA's are gone).

## The U1 escape: the 20 lines from U1 to the ROM link (routed 2026-12-02)

Routed by hand (operator 2026-12-02: no Freerouting): every track and via is placed by `.bench/rev-d/route_u1.py` and
clearance-checked as it is placed; `build.sh` runs it last. The plan in the earlier README (nine back-layer lanes up to
one column of vias, then the top east) could not work as written: the back cannot change the order of the lines, and
U1's pad order is the wrong way round for both connectors (pads nCS, MOSI, SCK, READY, MISO, SWCLK, SWDIO against the
33R column's SCK, MOSI, MISO, nCS, READY, SWCLK, SWDIO, for each port), so some lines must swap layers twice. What was
built:

**The fence.** VSYS's 0.5 mm back run (x 157.6 down to y 124, then south-west) and VBUS's (x 159.65, then south-west)
close the back layer off round U1's east and south-east sides. Every line crosses them on the top. West of them a line
is on the top through a gap between U1's decaps, or on the back from a via under U1; east of them both layers are free.

| Group | Lines (U1 pad) | Path |
|---|---|---|
| G1, top | MOSI_B (54), SCK_B (53) | straight east between PSRAM_CS and C18, then north-east beside PSRAM_CS (0.3 mm off it) and across the fence at y 116.65 / 117.1 |
| G2, top | SWDIO_B (47), RUN_B (46), nCS_A (45), MOSI_A (44), READY_A (42) | straight east between C17 and C16 at their own pad heights (C16 turned level for this, below) |
| G3, top | MISO_A (40), SWCLK_A (39), SWDIO_A (38) | under C16: pad 40 east from its side, 39 and 38 down past pad 40's tip and east, then up 0.4 mm once past the pads (to clear WL_CLK's via) |
| under U1, back | VSENSE_B (57), VSENSE_A (56), nCS_B (55), READY_B (52), MISO_B (49), SWCLK_B (48), SCK_A (43), RUN_A (36), RST_DRV (28), RST_SENSE (27) | a via at the pad's inner end (one 45-degree stub at most), then back-layer lanes under C18/C17 (north of C17/C18's GND via) and, for 43/36/28/27, under U1's south pads (between the DVDD ring and SWDIO's via) and north-east under G2; up again in two staggered columns at x 156.25 / 156.85, y 118.1-122.83, 0.45-0.6 mm apart, just west of VSYS |
| east of the fence, top | MOSI_B, nCS_B, READY_B, SWCLK_B, SWDIO_B (port B); nCS_A, READY_A, SWCLK_A, SWDIO_A (port A) | the top layer into each 33R's pad: port B fans up north-east to its rows, port A turns south into the pocket between J12 and the column, westmost line lowest |
| east of the fence, back | SCK_B, MISO_B; MOSI_A, MISO_A, SCK_A | the lines whose order is the wrong way round: a via after the fence, the back under the others, up again at a via 0.94 mm west of their pad (x 162.95) |
| back-delivered | VSENSE_B, VSENSE_A, RUN_B, RUN_A, RST_DRV, RST_SENSE | their pads are boxed in on the top (dividers, pull-ups, Q10/R60/R61), so they reach them on the back: VSENSE_B and VSENSE_A to a via just east of R58 / R48, RUN_B to a via east of R57, RUN_A to the back run from R47 to J10 pin 4, RST_DRV/RST_SENSE down the back west of the pocket and east under it to a via by Q10's track and by R61 |

Per line (U1 pad to its 33R or anchor; the RUN_x totals include the pull-up-to-FFC link):

| Line | Top / back mm | Vias | Line | Top / back mm | Vias |
|---|---|---|---|---|---|
| MOSI_B | 13.95 / 0 | 0 | nCS_A | 17.48 / 0 | 0 |
| SCK_B | 11.01 / 4.40 | 2 | MOSI_A | 14.21 / 1.05 | 2 |
| nCS_B | 8.48 / 6.24 | 2 | SCK_A | 6.85 / 14.09 | 4 |
| READY_B | 8.83 / 5.80 | 2 | READY_A | 17.28 / 0 | 0 |
| MISO_B | 7.60 / 10.24 | 4 | MISO_A | 13.67 / 1.95 | 2 |
| SWCLK_B | 9.27 / 6.65 | 2 | SWCLK_A | 18.74 / 0 | 0 |
| SWDIO_B | 13.04 / 0 | 0 | SWDIO_A | 20.00 / 0 | 0 |
| VSENSE_B | 9.94 / 12.70 | 4 | RUN_A | 9.64 / 38.09 (14 of it R47 to J10) | 5 (2 of them the link's) |
| VSENSE_A | 9.69 / 14.43 | 4 | RST_DRV | 10.94 / 30.23 (5.2 of it R60 to Q10) | 4 |
| RUN_B | 19.02 / 3.04 (6 of it R57 to J11) | 2 | RST_SENSE | 5.39 / 33.89 | 4 |

All 14 SPI/SWD/READY lines are 13-21 mm. RUN_A, RST_DRV and RST_SENSE are the long ones (35-48 mm): they leave U1's
south side, must cross the fence where everything else does, and their parts sit at the far south-east corner. They are
slow lines (open-drain reset, reset sense, RUN); nothing runs round the chip or over the USB/QSPI area.

**Copper and parts changed for it** (operator-approved: C16 turned level or moved, WL_CLK 0.43 mm south; the rest is copper):

| Change | Numbers |
|---|---|
| C16 (pin 41's decap) turned level like C17/C18, at (153.57, 125.98), below pin 42's straight run | pin 41 to cap 1.65 -> 1.21 mm. Its GND via east of the cap (154.75, 125.88), limited by VSYS's back diagonal. Its own +3.3V plane via came back in the re-route (0.65 mm straight below its pad, see "Whole-board hand re-route"); the 5.2 mm track to pin 50's via is gone |
| pin 50's +3.3V plane via 0.2 mm west/north, (150.75, 122.55) -> (150.55, 122.4) | pin to via 1.35 -> 1.48 mm; room for pins 49/48's vias. C17 and C18 are not touched (pin to cap 1.31 / 1.22 mm, unchanged) |
| WL_CLK's top run 0.43 mm south (y 127.72 -> 128.15), its via onto that line (154.96, 128.15) | +0.35 mm on the top, -0.10 mm on the back: +0.25 mm in all. 0.30 mm from WL_CS's run (y 128.6), 0.15 mm from WL_CS's via at (150.15, 128.6), 0.57 mm from SWDIO_A above it, the via 0.30 mm from WL_CS's diagonal |
| R57's pull-up shares R47's +3.3V plane via (a 1 mm link between the two pads; R57's own via removed) | its via sat beside SWDIO_B's row |
## Whole-board hand re-route (operator 2026-12-02; done)

Rule set: every segment at a multiple of 45 degrees, 45-degree bends, 90s only where a mitre does not fit (listed), no
acute corner, spur, hairpin or jog (a +45/-45 pair round a leg under 0.5 mm); widths from `rules.py`'s classes (signals
0.15, Power 0.2, Reg 0.5); 0.127 mm clearance. Every track and via is placed by a script in `.bench/rev-d/` through
`hand.T`/`hand.V` (exact 45-degree legs, clearance-checked as placed) and `build.sh` runs them in order. No Freerouting.
Where a path's geometry was proposed by the bench's 45-degree path search (`hr.A45`), the pads, vias, layers and order
are the ones chosen here; it only finds the legs, with a minimum run of 0.5 mm so it cannot make a jog.

**Group 1, power and ground stitching (done; `route_power.py`, `route_se.py`):**

| Change | Before | After |
|---|---|---|
| C16 (U1 pin 41, IOVDD) +3.3V plane via | via shared with pin 50 under U1: cap to plane via 6.44 mm | its own via 0.65 mm straight below the pad; the under-U1 detour removed. For the room, MISO_A (pin 40) runs flat at y 127.07 from inside its pad and SWCLK_A / SWDIO_A flat at 127.56 / 127.84 (the heights they had under pads 39/40; their 0.41 mm step-up after the pads is gone, two 45-degree bends fewer each), all three turning south with a mitre; WL_CLK's via 0.15 mm south (y 128.15 -> 128.3) |
| C29 (U5's 10 uF input) | 8.8 mm from U5 pin 3 at (136.0, 127.3), fed by a 0.375 mm branch round RDATA with a 90-degree corner: U5 pin 3 to cap 11.41 mm | moved to (139.8, 139.0), turned -90, right under U5 pin 3 (courtyards touching): 2.08 mm at 0.5 mm, GND via 0.82 mm; the branch, its corner and its old GND via are gone |
| DVDD ring under U1 (back) | a square with four 90-degree corners | each corner mitred with 0.6 mm legs; still 0.4 mm, fed by the regulator pattern's 0.6 mm run (unchanged, verify_reg 0) |
| Power stubs off their class | +3.3V 0.3 mm (U4 pin 8 to C28), GND 0.3 mm at J10/J11's four mounting pins, GND 0.5 mm at D5 | all 0.2 mm (Power class); D5's ground pad is also in the top pour |

Every decoupling cap, pin to cap / cap to its plane via / GND pad to its via (mm, along the copper; `.bench/rev-d/capm.py`):
unchanged for every cap but these two, so none got worse:

| Cap | Before | After |
|---|---|---|
| C16 | pin 41 1.21 / plane via 6.44 / GND 0.60 | 1.21 / **0.65** / 0.60 |
| C29 | U5 pin 3 11.41 / - / GND 0.75 | **2.08** / - / 0.82 |

The others (C1, C3, C10-C15, C17-C28, C30-C36): C10 2.30/0.75/0.70, C11 2.53/-/0.70, C14 2.50/0.70/0.70, C15 2.18/-/0.45,
C17 1.31/2.79/0.96, C18 1.22/-/0.96, C19 1.53/0.75/0.75, C20 1.55/0.70/0.70, C28 2.21/-/1.09, C31 2.44/-/0.75, the rest via
the planes with 0.65-0.80 mm stubs; C21-C23 are the regulator's.

**Chain re-draw (done; `redraw.py`):** every chain (a run of track between two pads, vias or junctions) that had a jog, a
90-degree bend or a track off its class width was re-drawn between the same two ends, on the same layer, at its class
width, and kept only when it was strictly better (no more rule breaks, no more jogs + 90s together) and at most 15%
(or 1 mm) longer, with no acute angle against another branch. Eleven chains changed: seven necks (0.112 mm into U2/U3
pins) now 0.15 mm (DIR_B, STEP_B, WDATA_B, SIDE_B, WGATE, SEL1, QCS), the jogs on BUZZER (at J7), INDEX_B (at Q1) and SIDE
(top) out, WGATE's back 90-degree corner out. A wider pass that would have taken more jogs out by adding 90-degree bends
(SWCLK: one jog for four 90s) and one acute junction was thrown away.

**Group (a), QSPI + USB (done; `route_qspi.py`).** The five QSPI lines (U1 pins 70-74, 0.4 mm pitch) had to pass
between C20's GND pad and the USB D+ via in 1.23 mm, so each stepped sideways 0.10-0.24 mm (two check45 exceptions, four
jogs, and a fifth jog on QSD0 at U4 pin 5). The USB pair cannot pass on the west of the regulator's DVDD vias with the
QSPI lines shifted (it needs 0.28 mm more than there is), so C20 moved instead:

| Change | Numbers |
|---|---|
| C20 (pin 76's decap) turned round (180 degrees) and 0.23 mm west, at (144.57, 115.7): +3.3V pad over pin 76, GND pad over pins 77/78 | pin 76 to cap 1.55 -> **1.45** mm; plane via 0.70 / GND via 0.70 (unchanged, both 0.70 mm north of their pads). Nothing of C20 east of x 145.33 |
| QSD1, QSD2, QSD0, QSCLK, QSD3 straight north from their pins at 0.4 mm pitch; each ends on its old junction (QSD1/QSD2 vias, same back hops to U4's far row) or by one 45-degree leg into U4's pad | no sideways step: 0 jogs, check45 with no accepted exception |
| USB D+/D- leave pins 67/66 north-west at once (parallel 45-degree legs, 0.13 mm apart), north on the top at 0.30 mm pitch (0.15 mm gap) between QSD3 and the DVDD vias (0.19 mm from DVDD's copper), to the back north of the regulator (D+ on its column, D- by one 45-degree leg past the regulator's corner), east on the back to the same R25/R26 vias, stepping once (45-degree legs 0.52 / 0.71 mm) to 0.30 mm pitch | vias 2 each, as before. Back gap 0.28 mm from x 148.3 to 152 (D+ must pass D-'s via; the regulator's back keep-out holds D- up to x 151.3), 0.15 mm from there on |

D-'s 45-degree leg and column run along the regulator's top keep-out outline (`reg_pattern.CLEAR_TOP`, our own fence;
verify_reg checks that no foreign track ends inside it): they are placed with the bench's fence margin at 0 instead of
0.1 mm (`lib45.Field.REGM`), none inside it; DRC holds them 0.13 mm or more from DVDD's copper. QCS keeps its 3 vias: C20's
+3.3V pad is still over pin 75 (a C20 placement freeing QCS north found no room for its +3.3V plane via beside CHNG).

**Measurements, QSPI and USB** (pad to pad along the copper, `.bench/rev-d/netlen.py`), before group (a) -> after:

| Line | U1 to flash U3 | U1 to PSRAM U4 |
|---|---|---|
| QSCLK | 12.57 -> 12.48 mm | 8.31 -> 8.21 mm |
| QSD0 | 10.09 -> 10.09 | 8.10 -> 8.10 |
| QSD1 | 18.89 -> 18.73 (2 vias) | 15.01 -> 14.84 (2 vias) |
| QSD2 | 16.45 -> 16.37 | 13.57 -> 13.49 (2 vias) |
| QSD3 | 15.92 -> 15.38 | 9.12 -> 8.57 |
| QCS / PSRAM_CS | 22.80 -> 22.80 (3 vias) | 21.73 -> 21.73 |

Skew to U3 8.80 -> 8.64 mm (QSD0 to QSD1), to U4 6.91 -> 6.74 mm: every line the same or shorter. USB: U1 to the 27.4R
series resistors D+ 16.39 -> 16.74, D- 16.74 -> 16.93 mm, skew 0.35 -> **0.19** mm (2 vias each, as before); resistors to J6
4.45 / 7.04 mm (unchanged). Decaps touched: only C20 (above); C14, C19, C21, C23, C28 measured unchanged.

**Group (b), the floppy bus and everything that crossed it (done; `route_floppy.py`).** Rev C's copper west of U1 was
autorouted: the bus to U2 took 12 vias (STEP 4), 23 necks of 0.112 mm, and the lines leaving U1's south-west corner for
the north (OLED, BUZZER, ACT_LED, SWD) crossed it on hops (BUZZER 6 vias). Ripped: SEL0, SEL1, MTR, DIR, STEP, WDATA,
WGATE, SIDE, WPROT, RDATA, RDY, TRK0, BUZZER, SWCLK, SWDIO entirely; OLED_SDA/SCL from U1 to J3; ACT_LED's corridor part; 4
GND stitching vias in the way. The topology now:

| Group | Layer | Path |
|---|---|---|
| The bus, U2's order (SEL0, SEL1, MTR, DIR, STEP, WDATA, WGATE, SIDE) | top, 0 vias | 0.281 mm pitch (0.131 mm gaps). SEL0/SEL1 off the top row north then west under CHNG (SEL0 mitred over pin 80), pins 1-4 by parallel north-west legs to y 117.0-117.9, pins 6/7 straight west under C10; one band south-west (all corners on the bisector), a southbound column at x 133.41-135.38 between U2's pads and U5's tab (0.135 / 0.148 mm spare at the edges), each line peeling into its pad by one 45-degree leg |
| WPROT, RDATA, RDY, TRK0 (U1 pins 8, 9, 11, 12) | top, then back | across the corridor on the top to vias in the pocket between the band, C12, C30 and U5: WPROT (135.85, 126.39), RDATA (136.5, 126.35), RDY (137.2, 126.26), TRK0 (139.1, 123.15). TRK0 is the one out of order (south-east-most on the top, north-west-most at the FETs), so its via is first and its back run passes north of the others' vias; then TRK0 and WPROT on one straight south-west diagonal each to their old FET-side vias, RDATA and RDY south-west, south at x 130.3 / 130.58 and west under F1/F2 south of J2 to new vias beside Q5 / Q6 (RDY's 0.112 mm snake round Q5 gone) |
| The corridor north (ACT_LED, BUZZER, OLED_SDA, OLED_SCL, SWDIO, SWCLK, west to east) | back | from U1's south-west corner north under U1's west pads, north-west parallel to INDEX's back run (0.28 mm off it), then: BUZZER to a via beside R11 (2 vias, was 6); OLED_SDA north-west to J3.4, OLED_SCL beside it and round the north of J3.4 to J3.3; SWDIO/SWCLK on north past INDEX's via to J7. OLED vias moved west of pins 18/19; SWCLK reaches its via (west of the DVDD ring) on the top under U1, as rev C ran it (no room for a via at pin 33: DVDD's pin-32 stub and the RST/RUN back lanes) |
| C11 (pin 10, DVDD) | top | turned level right beside pin 10, between RDATA and RDY |
| J7 (SWD) | top | to the top edge north of U3, turned 180 (contacts north, pin 1 east), vias for SWCLK/SWDIO and GND under it |

Also: the +3.3V back run from C10's plane via to C27's (both have their own In2 via) lay across the OLED path and was
removed; MTR_B (U2 pin 4 to J1 pin 16) re-drawn on rev C's path at 0.15 mm (11 necks), two legs nudged 0.007 / 0.117 mm
off R8 and R7; Y1 pad 2's GND via 0.4 mm south (the straight VBUS run below).

**J7: a deviation from the approved spot, for the operator.** "The top edge north of U3" has no spot where J7's courtyard
(6.9 x 5.3 mm, BM03B vertical) clears J3's: the board's 45-degree corner cut starts at x 139.25, so the strip north of U3
is too short once J3's courtyard (to x 135.88) and U3's (from y 104.06) are kept clear. J7 sits at (138.9, 101.4), rotation
180: every pad clears by DRC (pin 1 0.26 mm from the cut), its body (F.Fab) is 0.96 mm from J3's, and its courtyard
overlaps J3's by 0.43 mm, allowed by a rule for that pair only in `rev-d.kicad_dru` (as TP1's). It is the vertical part
(cable straight up, over the edge); a horizontal SM03B would need a schematic and BOM change. SWCLK/SWDIO are 34.8 / 35.9
mm (were 20.8 / 19.8 to J7's old place).

**+5V and VBUS widths (operator ruling 2026-12-02), implemented and DRC-enforced.** `rev-d.kicad_dru`: every Reg-class
track (VSYS, +5V, VBUS, +5V_IN, +5V_DRV) at least 0.5 mm; four named 0.25 mm exceptions, each scoped by net and a rule
area of the same name drawn round that branch's own copper (inflated 0.2 mm, so no main-path track can lie wholly inside
one; a test narrowing a main-path +5V track to 0.4 / 0.3 mm and a branch to 0.2 mm was flagged three times). `rules.py`
puts VBUS_SENSE and FLOPPY_5V_SENSE explicitly in the signal class. Every +5V/VBUS run:

| Run | Width |
|---|---|
| J2 - F1 (+5V_IN), F1 - F2, F2 - J8 (+5V_DRV): the drive's power path | 0.5 mm |
| F1/F2 junction up to the +5V run over J2 | 0.5 mm (was 0.4) |
| +5V over J2 to C3, D1's feed (to D1.2) and on to D5 (TVS) | 0.5 mm |
| +5V along R1-R8 and R12 (the floppy bus's pull-ups and the buzzer's 22R) | 0.5 mm (as before) |
| +5V back run along the bottom edge to the strip | 0.5 mm (was 0.6, off class) |
| branch: the strip's pull-ups R35, R39 | 0.25 mm (rule "+5V branch to the strip's pull-ups R35, R39") |
| branch: floppy-5V sense divider R62/R63 (from R8) | 0.25 mm (was 0.15; via 0.06 mm east to keep 0.15 mm from SEL1_B's back run) |
| VBUS, J6 to D3 | 0.5 mm; one 45-degree leg into D3's anode via (its jog gone; J6's via cannot move onto the run's line: CC1) |
| branch: VBUS to the sense divider R33/R34 (the ROM link's back fence) | 0.25 mm (was 0.2), one straight 45-degree run between L2's +3.3V via and Y1's GND via (its jog gone) |
| VBUS link between USB-C's pin pairs A4/B9 and A9/B4, over the connector | 0.25 mm (was 0.2): the most that fits between the mounting holes; it carries the share of the input arriving on A9/B4; **accepted by the operator 2026-12-02** |
| VBUS_SENSE (signal) | 0.15 mm (its two 0.112 mm necks into RM2 pad 17 fixed) |

DVDD's ring stays 0.4 mm (recorded exception, operator 2026-12-02); +5V_A/+5V_B stay 0.3 mm (the FFC pad width).

**Measurements, group (b)** (pad to pad along the copper, `netlen.py`), before -> after:

| Line | mm, vias | Line | mm, vias |
|---|---|---|---|
| SEL0 U1.79-U2.18 | 20.26, 2 -> 19.04, 0 | WPROT U1.8-Q4.1 | 46.57, 2 -> 38.78, 2 |
| SEL1 U1.80-U2.17 | 25.63, 2 -> 19.37, 0 | RDATA U1.9-Q5.1 | 55.13, 2 -> 49.57, 2 |
| MTR U1.1-U2.16 | 21.68, 0 -> 19.31, 0 | RDY U1.11-Q6.1 | 53.59, 2 -> 50.03, 2 |
| DIR U1.2-U2.15 | 23.57, 0 -> 20.28, 0 | TRK0 U1.12-Q3.1 | 35.29, 2 -> 34.40, 2 |
| STEP U1.3-U2.14 | 30.07, 4 -> 21.25, 0 | BUZZER U1.21-R11.2 | 34.01, 6 -> 17.95, 2 |
| WDATA U1.4-U2.13 | 28.60, 0 -> 22.22, 0 | OLED_SDA U1.18-J3.4 | 26.05, 1 -> 25.68, 1 |
| WGATE U1.6-U2.12 | 20.05, 2 -> 21.64, 0 | OLED_SCL U1.19-J3.3 | 31.62, 1 -> 30.64, 1 |
| SIDE U1.7-U2.11 | 22.83, 2 -> 22.52, 0 | ACT_LED U1.22-R9.2 | 36.22, 2 -> 34.49, 2 |
| MTR_B U2.4-J1.16 | 17.85, 0 -> 17.93, 0 | SWCLK / SWDIO to J7 | 20.78 / 19.81, 2 -> 34.76 / 35.92, 2 (J7 moved) |

The bus now spans 19.0-22.5 mm (was 20.1-30.1); vias on the board 283 -> 265. QSPI and USB: 0 tracks or vias differ.
Decoupling caps (`capm.py`), only two changed: C11 pin 10 to cap 2.53 -> **1.29** mm, GND pad to via 0.70 -> **0.65** mm;
C27 loses a 13.17 mm back path to U1 pin 5 through the removed +3.3V run (its own plane via stays at 0.75 mm, which is its
path); every other cap unchanged (C10 2.30/0.75/0.70, C12 -/0.70/0.70, C30 -/0.75/0.75, C1 -/0.75/0.70, C3 14.85/-/1.05). Signals
stay over the unbroken In1 ground (no plane touched).

**Group (c), the crystal (done; `route_crystal.py`).** XIN stepped 0.2 mm sideways (a jog) because U1 pin 30 is 0.2 mm
west of the centre of the gap between Y1's pads (0.125 mm too close to pad 4 without the step). Y1 moved 0.2 mm west (away
from the antenna): XIN now runs straight south from pin 30 through the gap, one 45-degree leg into pad 1. XOUT, C25's link
and pad 4's GND via moved with Y1; pad 2's GND via stays where group (b) put it (the VBUS run). DVDD's pin-32 link to C15
stepped sideways (a jog): it now ends inside C15's pad on its one 45-degree leg. Before -> after: XIN U1.30-Y1.1 7.15 ->
7.07 mm, C25.1-Y1.1 2.28 -> 2.08, XOUT Y1.3-R22.1 2.34 -> 2.54 and Y1.3-C26.1 4.12 -> 4.32 (+0.20, the move), XOUT_RP
5.98 unchanged; caps: C15 pin 32 to cap 2.18 -> **2.17** mm, GND 0.45; C25 9.14 (was 9.43) / GND 0.70; C26 GND 0.70.

**Group (d), the radio (done; `route_radio.py`).** WL_D's lower back via moved onto RM2 pad 5's centre line (y 142.3):
its top stub runs straight into the pad at 0.15 mm (was a 0.24 mm step, a jog, and three 0.112 mm necks). WL_DO and WL_IRQ
each end on one 45-degree leg inside RM2 pad 6 / 10 instead of a 90-degree corner in front of it (WL_DO's run 0.01 mm west,
off pad 7; WL_IRQ keeps rev C's diagonal from R31, 0.129 mm from WL_CS). WL_ON no longer drops between C31's two pads with
a 90-degree corner: it runs on 0.03 mm higher, east past C31 and south into pad 13 by a mitred corner. VDDBAT's two 0.15 mm
tracks into pad 16 now 0.2 mm (Power class). Before -> after: WL_D U1.25-M1.5 28.65 -> 28.79 mm, WL_DO 7.07 -> 6.73, WL_IRQ
4.96 -> 4.53, WL_ON U1.23-M1.13 17.06 -> 17.59 (round C31), VDDBAT 4.44; C31 2.44 / GND 0.75 unchanged. **WL_CS and WL_D keep
4 vias each:** both must cross the ROM link's back fence (VSYS/VBUS) on the top and WL_CLK's back run, and WL_D's last hop
passes under WL_DO, which runs down beside RM2's pads on the top; fewer vias means moving those runs (not in this group).

**Group (e), the misc lines (done; `route_misc.py`).** The U1 ends of OLED, BUZZER, ACT_LED and SWD went with group (b);
what was left: ADC_AVDD's back run from R21's via to U1 pin 59 now runs its south-west leg straight on to the westward run
(one 45-degree bend; was a 90-degree corner beside VSENSE_B's lane), 0.137 mm off C19's via; C24 turned round (as planned)
so R21 to C24 is one straight 0.2 mm track (was two 0.15 mm tracks with a bend), its GND via moved west with its pad (GND
path 0.70 mm, unchanged; the +3.3V back run from R21's via keeps it off x 153.825). OLED_SDA's top-edge run from J4 to U8
made a 90-degree turn round a 0.27 mm north-west stub at J5; its westward run now goes 0.36 mm further and the south-west
leg starts from its end (J5 pin 1 and OLED_SCL still clear). Before -> after: ADC_AVDD U1.59-C24.1 8.46 -> 7.64 mm, R21.2-C24.1
2.26 -> 1.63 mm; OLED_SDA J4.4-U8.7 34.30 -> 34.14 mm.

**Class widths in DRC.** `rev-d.kicad_dru` now has the Default (0.15 mm) and Power (0.2 mm) class minimums too; the only
tracks below them are Raspberry Pi's core-regulator stubs (0.15 mm, +3.3V/DVDD/VREG_AVDD/GND, guarded by `verify_reg.py`),
excepted by a rule area drawn on the pattern's outline (`reg_pattern.CLEAR_TOP`, "Core regulator pattern (Raspberry Pi)").
A test narrowing a signal to 0.12 mm and a +3.3V stub outside the pattern to 0.15 mm was flagged by both rules.

**What stays as it is, with the reason:**

- the regulator pattern's 2 jogs, 5 off-45 segments and 3 kinks (fixed, `verify_reg.py` 0 differences);
- WL_CS and WL_D keep 4 vias each (they cross the ROM link's back fence and WL_CLK's back run, see group (d));
- J7's courtyard overlaps J3's by 0.43 mm (rule in `rev-d.kicad_dru`; see group (b)). **Operator ruling 2026-12-02: keep J7 as placed** (vertical JST SH BM03B-SRSS-TB, pin 1 SWCLK, 2 GND, 3 SWDIO: the Raspberry Pi 3-pin debug standard, so the Debug Probe's JST cable plugs straight in); the horizontal SM03B is not used;
- +5V_A/+5V_B 0.3 mm (the FFC pad width) and the DVDD ring 0.4 mm (operator ruling), above their class.

## Silkscreen tidy (2026-12-03, `.bench/rev-d/silk_tidy.py`)

Silkscreen only: no track, via, zone, pad or part moved (`build.sh`'s comparison: copper identical to before). Every
footprint outline that ran over a pad or past the board edge is clipped, so each stroke keeps 0.1 mm off every front pad,
0.2 mm inside the board outline and 0.1 mm off other silkscreen. Text sizes are unchanged.

- **M1 (RM2):** the outline crossed all 21 castellated pads and its south side lay on the antenna edge. Now 6 corner
  pieces between the pad rows; the south side is gone.
- **TP1:** its ring ran over U1 pin 35 and C15; now two arcs, east and west of the pad.
- **J7:** its outline is pulled in from the 45-degree corner cut (two corner stubs shortened by 0.3-0.8 mm), and its south
  line stops short of U3's pin-1 "1". The part is where it was (operator ruling).
- **J6 (USB-C):** the receptacle overhangs the top edge; the outline lines past the edge are cut at it.
- **U6, U7, U8, Q9 (the west strip):** their west sides lay on the board edge and are gone. U6's and U7's pin-1 triangles
  were west of the edge (they would never have printed): each is now just south of its own pin 1 pad, pointing at it.
- **"SEL2"** (still 0.8 mm) moved 1.7 mm up, beside J9 pin 1, centred in the gap between J9 and J5's shroud line (it
  overlapped both).

DRC: 43 silkscreen warnings -> 0. The 8 footprints edited (M1, J6, J7, Q9, TP1, U6, U7, U8) now differ from their library
copies in silkscreen only, which DRC reports as 8 `lib_footprint_mismatch` warnings; DRC exclusions were tried for them,
but KiCad 10's CLI honoured only 3 of the 8, so they are left as visible warnings.

## Owed before a fab order

- VSYS and +3.3V measured at Wi-Fi transmit from a socket at 4.75 V (U5 headroom, see "Power from either side").
- A person reading the schematic and the copper (as for rev C).
- Footprints against samples: RM2, USB-C, buttons, AFC01.
- **M1 (RM2) and U4 (16 MB PSRAM) have no JLC source** (2026-12-03): JLC lists the RM2 only as an unstocked
  customer part, and the ISSI IS66WVS16M8FBLL-104NLI at 0 (it never had stock). Both stay unplaced in `jlc/` until the
  operator decides: send them to JLC, order them through JLC's global sourcing, or fit them by hand. The 8 MB
  APS6404L-3SQR-SN (C5333729, 976 at JLC) fits U4's pads, but the combo firmware's ROM buffer counts on 16 MB.

## Sourcing (2026-12-03)

The operator: JLC fits every SMD part, as on the wifirom order. Every part JLC places now has its LCSC number and its
manufacturer part in their own fields on the sheet (LCSC, MPN), and `BOM.csv` lists them in the wifirom layout
(Designator, Qty, Value, Footprint, MPN, LCSC, Fit). The numbers were taken, in order of preference, from the wifirom
boards' BOMs (`wifi-rom/hardware/*/BOM.csv`: RP2350B C42415655, W25Q128JVSIQ C97521, ABM8-272-T3 C20625731, the 0402
passives, AFC01, the inductor, the BOOTSEL switch, USB-C), from rev B's `SOURCING.md` (C1, C3, D1, Q1-Q9, U2
SN74LVC541ADWR C2652110, and R12's 22 ohm, now C2933647 in place of rev B's wrong C2925020, a 10 A fuse), and from
JLC's own parts search for the rest. Stock is JLC's assembly stock on 2026-12-03, all at least 30 times what one board
needs; the thinnest: L2 BLM18EG471SN1D C337880 999, D3/D6/D7 PMEG40T30ERX C552920 1,564 (Nexperia's SOD-123W; the
board's SOD-123F pads fit it, residual 0.30 mm), U6 74LVC1G02GV C41348122 2,372, L1 2,726, U2 3,176. Choices made
where the sheet named no maker: D4 green KT-0603G C12624 (same family as the red D2; JLC's basic green C72043 is at 0),
R25/R26 27.4 ohm C31439, U7 SN74LVC1G97DBVR C128411, U8 PCA9536DGKR C2649389, 0603 10 uF C19702 and 2.2 uF C23630
(both basic).

J12 (JST PH RESET, C131337) stays on JLC's BOM: JLC fitted the same header on the wifirom main board.

**Placement fix in `gen_jlc.py`:** footprints that repeat a pad number (SW1's switch pads 1,1,2,2; U5's SOT-223 tab
sharing pin 2's number; J7's, J10's and J11's mounting pads) are now fitted by shape, every pad against every pad for
each quarter turn, not by pad number. By number SW1 came out turned 90 degrees and 1.85 mm off (its EasyEDA pads are
numbered 1-4), and U5 0.87 mm off; now SW1 0 degrees residual 0.03 mm, U5 residual 0.16 mm. Every part's angle error
is 0.0.

**Board title (operator 2026-12-03):** "WIFI / FLOPPY/ROM / REV D" in place of "WIFI / FLOPPY / REV D". The longer
line fits the tab between its west edge (x 162.4) and SW1 (x 168.6) only with narrower letters: 0.8 mm high as before,
0.56 mm wide (was 0.7), centre moved 0.65 mm east to x 165.55. DRC unchanged (8 `lib_footprint_mismatch` warnings).

**Vias at 0.3 mm (operator 2026-12-03, "just go with 0.3mm vias"):** JLC charges extra for via holes under 0.3 mm, and
252 vias had 0.2 or 0.25 mm. Every hole is now 0.3 mm or more, with no re-route: the drills grew inside the existing copper.
195 vias have 0.5 mm pads (0.1 mm ring); 57 keep 0.45 mm (0.075 mm ring, inside JLC's 0.3 / 0.45 mm standard tier) where a
0.5 mm pad would break clearance (listed in `.bench/rev-d/vias03-045.json`); 8 are 0.35 / 0.7 and 5 0.3 / 0.6 as before.
U1's nine exposed-pad holes are 0.3 mm (were 0.2). One via moved: C35's ground via, 0.22 mm east along its straight leg to
(165.75, 125.75), because at 0.3 mm its hole came 0.18 mm from R49's ground via's (rule 0.25). Board rules now: minimum
through hole 0.3 mm, via ring 0.075 mm, net-class vias 0.3 mm drill. `vias03.py` is the last step of `build.sh`.
On the JLC order choose the standard via option (0.3 mm hole); no small-via surcharge applies.

## Fab files (JLCPCB, 2026-12-03)

**Always run `./fab.sh` after any change to the board or the sheets** (operator 2026-12-03: the fab files and the KiCad
project must always be in sync). It writes the schematic PDF, `jlc/` (`gen_jlc.py`), `BOM.csv` (`gen_bom.py`) and
`rev-d-kicad-project.zip` (`package.sh`, which now carries `jlc/` and `BOM.csv` too) from the same files, then checks
that the zip's board, sheets, PDF and fab files are byte-identical to the ones on disk, and fails if not.

`gen_jlc.py` (run with KiCad's Python; adapted from `wifi-rom/hardware/tools/gen_jlc.py`) writes `jlc/`:

- **`rev-d-gerbers.zip`:** upload as the PCB. 4 copper layers (F.Cu, In1.Cu, In2.Cu, B.Cu), both masks, pastes and
  silkscreens, Edge.Cuts, Excellon drill in two files (PTH, NPTH) with drill maps, and the job file; exported with the
  settings in JLCPCB's KiCad guide (Protel extensions, no X2, soldermask subtracted from silkscreen). Checked: every
  layer file present and non-empty; the Edge.Cuts outline is 88.3 x 56.0 mm (centre line; 56.1 with the edge line's
  width); 370 drill hits = 265 vias + 103 plated pad holes + 2 unplated (USB-C pegs).
- **`rev-d-bom.csv`** (Comment, Designator, Footprint, LCSC Part #) and **`rev-d-cpl.csv`** (Designator, Val, Package,
  Mid X, Mid Y, Rotation, Layer): every footprint with an LCSC number in its sheet field, less those marked "exclude
  from BOM", "exclude from position files" or DNP. Left out that way: the hand-fitted headers J1, J2, J3, J4, J5, J8,
  J9 and BZ1, the test pad TP1 and the fiducials FID1-FID3. 120 parts on 46 lines; M1 and U4 not placed (no number).
- **`report.txt`:** what was left out, and for each placed part the rotation fitted against the EasyEDA footprint of its
  LCSC number (`easyeda_cache/`): all 0.0 degrees of angle error; the CPL carries each correction (SOIC/SOT-23-5/MSOP
  270, SOT-23/SOT-23-6/SOT-223/J7/J12 180).
- **`BOM.csv`** (`gen_bom.py`, KiCad's Python): every part with MPN, LCSC and who fits it (JLC, hand, test pad, no LCSC).

Check the placement preview on JLC's site before paying, as for wifirom: especially the diodes and LEDs (polarity), L1,
SW1 and U5 (fitted by shape, above), J6 and J12.

## Original drive connector (since rev C, 2026-11-17)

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
- **Wrong-way protection** (operator, 2026-11-18): each header reaches +5V through its own resettable fuse, F1 (J2) and F2 (J8). F1 carries the board and the drive, so it is the bigger one: LUTE 1206L150/16NR (1.5 A hold, 3.0 A trip, 16 V, LCSC C22379952; operator 2026-11-19, after a Chinon FZ-354 rated 0.7 A). F2 carries the drive, and the board too when the plugs are swapped: the same LUTE 1206L150/16NR as F1 (1.5 A hold, 3.0 A trip; operator 2026-12-02, was a 1.1 A RUILON SMD1206P110TF/16, which a swapped plug left near its hold at about 1.0 A). and D5, an SMF5.0A TVS (5 V standoff, 9.2 V clamp, LCSC C2758488), sits across +5V and GND beside D1. Swapping the two plugs is harmless: both headers are the same 5 V. A plug forced on backwards puts the supply's pin 4 (12 V on a floppy power plug) on pin 1: D5 clamps it and the fuse in that header opens, so 12 V reaches neither the board, the drive nor the Amiga's 5 V. A long overload can leave D5 shorted; the fuses then hold the supply off until it is replaced. The fuses and D5 are fitted by JLC; the two headers are hand-fitted.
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

## History

Rev C (`../rev-c`) was rev B with the PIM726 module's parts on the board, the original-drive connector and keyed power
headers; its README records the 2026-11-11 copper review and the 2026-11-16 routing-rule pass. Rev D's scripts are in
`.bench/rev-d/` (gitignored): `gen_sch.py` (ROM-link sheet, pin map from `pinmap.json`), and `build.sh`, which rebuilds the board from rev C's in order:
`place.py`, `edits.py` / `edits2.py` (around U1), `ne.py` (SW1, BOOT_R, VSYS branch), `silk.py`, `route_ext.py` (the widening),
`route_sense.py`, `dejog.py`, `route_u1.py` (the U1 escape, with `u1_prep.py` and `u1_anchor.py`), then the whole-board hand re-route: `route_power.py`, `route_se.py`, `redraw.py` (twice; helpers in `hr.py`), `route_qspi.py` (group (a)), `route_floppy.py` (group (b)), `route_crystal.py` (group (c)), `route_radio.py` (group (d)), `route_misc.py` (group (e)); `capm.py` and `netlen.py` measure decaps and line lengths; `geom.py` is the trackgeom report,
`widths.py` the class-width report, `why.py` the nearest copper at each jog and 90-degree bend; last, `fields.py` (values and fields from the sheets' netlist) and `silk_tidy.py` (the silkscreen tidy).

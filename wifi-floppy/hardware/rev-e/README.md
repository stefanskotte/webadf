# WiFi Floppy rev E: rev D with the Sterling-LWB+ radio and the floppy headers swapped

Rev E is rev D (`../rev-d`, ordered 2026-12-03) with two changes the operator asked for on 2026-12-04:

1. **The radio is the Ezurio Sterling-LWB+ 453-00084** (CYW43439, 15.5 x 21 mm, MHF4 antenna connector), not the
   Raspberry Pi RM2. The bring-up test on a plain Pico 2 is `../rev-c-lwb-bringup` (wiring, breadboard and solder-map
   sheets there).
2. **J1 (FROM MB) and J5 (EXT DRV) swap places** (kavanoz, 2026-12-04): the motherboard cable goes on the outer header at
   the west edge, so it no longer lies over the internal drive's header.

Everything not listed here is rev D's: outline, the ROM link, power, the regulator pattern, sourcing and the JLC order
settings. See `../rev-d/README.md`.

**Status (2026-12-12): fully routed, every check passes, and the turns meet the pcb-routing standard.** Not ordered. Not built.

## The LWB+ (M1)

- **Placement:** south-east corner, where the RM2 and its antenna keep-out were: x 141.4-162.4, y 138.0-153.5, rotated -90
  degrees. The keep-out end of the module is on the east board edge.
  - Pads 1-14 are the north row, pad 1 at the east end.
  - Pads 15-27 run down the west side.
  - Pads 28-41 are the south row.
  - Footprint `rev-e-lib:Ezurio_LWB+_453-00084`, drawn from datasheet v2.2 figure 19 (47 pads, 0.76 mm). It carries the
    module's keep-out as a rule area. The RM2's 26 x 5 mm RF keep-out on the board edge is gone, because the antenna is on
    a cable.
- **The 32.768 kHz clock:** datasheet section 10 says "A 32.768 KHz crystal is required for the module to be functional. The
  module will not boot without this crystal." The RM2 needed no clock pin. On rev E, pad 19 (32KHZ_OSC_IN) is fed from
  GP24 on clock output GPOUT2, net WL_32K.
  - The firmware must start that clock (12 MHz XOSC / 366.21, about 30 ppm, jitter well inside the 10,000 ppm limit)
    **before** it raises WL_REG_ON.
- **Pad to net** (datasheet table 13; `verify_pins.py` checks every row):

  | Pad | Signal | Net |
  |---|---|---|
  | 29 | SDIO_CLK | WL_CLK |
  | 26, 25 | SDIO_CMD, SDIO_D2 | WL_D (gSPI data; D2 low selects SPI) |
  | 22 | SDIO_D0 | WL_DO, through R30 470R to WL_D |
  | 23 | SDIO_D1 | WL_IRQ, through R31 10k to WL_D |
  | 27 | SDIO_D3 | WL_CS |
  | 12, 21 | WL_REG_ON, BT_REG_ON | WL_ON, tied as the RM2's were (the datasheet says a low BT_REG_ON holds WLAN in reset too) |
  | 19 | 32KHZ_OSC_IN | WL_32K |
  | 5 | VDD_3V3 | VDDBAT (L2 ferrite from +3.3V, C31 10 uF) |
  | 20 | VDD_VIO | +3.3V directly |
  | 11 | WL_GPIO_0 | LED_WL (the RM2's GPIO0) |
  | 9 | WL_GPIO_2 | VBUS_SENSE (the RM2's GPIO2) |
  | 1, 6, 14, 18, 24, 28, 30, 41, 42-47 | GND | GND |
  | the rest | BT PCM/UART, CLK_REQ, NC | open |

- **Why pad 20 is on +3.3V:** the module's two supply pads (5, 20) and its two REG_ON pads (12, 21) alternate round the
  module's edge, so both pairs cannot cross under it on one layer.
  - Pad 20 is the I/O supply, which carries little current, so it takes +3.3V from the inner plane by a via.
  - The radio's main supply, pad 5, keeps the ferrite and the 10 uF.
  - REG_ON reaches pad 21 by a back-layer jumper under the module.
- **Vias under the module:** only GND, +3.3V (pad 20) and the REG_ON jumper. No data line.

## Hand soldering the LWB+ (operator 2026-12-21)

The datasheet footprint puts every pad under the module: the edge pads stop 0.37 mm inside its outline and six GND pads
sit in the middle, so no soldering iron reaches them. The operator has modules to fit by hand, so the footprint was
changed by `board-build/fp_handsolder.py` (a second run changes nothing). [`lwb-handsolder.png`](lwb-handsolder.png)
shows the front before and after, and the back after.

- **Long pads, soldered from the edge:** the connected pads with room run further out, so an iron reaches them.
  - North row (1, 5, 6, 12, 14) and west side (19, 20, 21, 24, 25, 26, 27): 0.9 mm longer, 0.53 mm past the module.
  - South row (29, 30, 41): 0.67 mm longer, 0.30 mm past the module; the board edge (0.2 mm copper clearance) stops them.
- **Plated 0.4 mm holes, soldered from the back:** the six centre GND pads (42-47), and the connected edge pads with no room:
  - 9 and 11 (VBUS_SENSE, LED_WL): R34 and R32 sit at the module edge, on the same nets;
  - 22 and 23 (WL_DO, WL_IRQ): R30 and R31 sit at the module edge, and WL_D runs through their other ends, so they cannot move.
    Lengthening these pads into the resistors' pads would leave each 0402 on lopsided pads, which tombstones in reflow;
  - 18 and 28 (GND): the 32 kHz clock track and the CS/CLK tracks run at the module edge.
- **Unconnected (NC) pads keep the datasheet's 0.76 mm.** They need no joint.
- **Courtyard:** the datasheet footprint's own rectangle, plus 0.1 mm round each long pad. A plain rectangle round the long
  pads overlapped R30-R34, U5 and FID3.
- **Silkscreen:** corner marks at the keep-out end and the far corners, clear of the long pads; the pad-1 mark moved out past them.
- **The copper follows:** the build steps route the GND stubs from the pads' centres, so four of them start at the long
  pads' new centres, and e8_corners chamfers one WL_32K corner differently. `build.sh` still rebuilds this board exactly.
- **On the bench:** tin the long pads' tips, place the module, then heat each tip and feed solder so it runs under. Solder the
  twelve holes from the back last, iron on the hole and solder fed in until it shows. GND pads join the pour and need more heat.
  If JLC fits the board's other parts, its stencil still prints paste on M1's pads; flatten those bumps (wick) before the
  module goes on, or it will not sit flat.
- **For a JLC-fitted module** these pads still work in reflow; the holes then hold solder from the front.

## Rev E pin map (the firmware's rev E board entry must use this)

The LWB+'s pads run the opposite way round from the RM2's, so with rev D's pins every radio line would have crossed the
others. Rev E re-orders the radio GPIOs along U1's south side so they route flat: west to east, CLK, CS, D, 32K, ON. That
moves two other lines as well.

| Line | Rev D | Rev E | U1 pin |
|---|---|---|---|
| WL_CLK | GP29 | **GP21** | 21 |
| WL_CS | GP25 | **GP22** | 22 |
| WL_D (data in/out) | GP24 | **GP23** | 23 |
| WL_32K (GPOUT2, 32.768 kHz) | - | **GP24** | 25 |
| WL_ON (REG_ON) | GP23 | **GP25** | 26 |
| BUZZER | GP21 | **GP17** | 17 |
| ACT_LED | GP22 | **GP20** | 20 |
| GP29 | WL_CLK | free | 37 |

- **Firmware consequence:** rev E cannot use the Pico 2 W's CYW43 default pins. It needs its own `CYW43_PIN_WL_*` values,
  or pico-sdk's dynamic pin configuration.
- **Unchanged:** floppy, OLED, PSRAM CS and the ROM link are as in rev D.

## Placement changes round the module

| Part | Rev E | Why |
|---|---|---|
| R32 + D4 (Wi-Fi LED) | above pad 11 | beside the pad they serve |
| R34 / R33 (VBUS sense divider) | above pad 9 | VBUS's back-layer branch re-run to R33; its 0.25 mm rule area redrawn round the new copper |
| C31 + L2 (VDDBAT) | above pad 5 | the radio supply's own decoupling and ferrite |
| R30, R31 | beside pads 22 / 23 | D -> D0 / D1, as on the Pico W |
| C29 | 1.4 mm west | out of the channel down the module's west side |
| D5 (TVS on +5V) | the bottom edge | out of the channel down the module's west side |
| FID3 | (159.5, 136.4) | out from under the module |
| VSYS back run (D1 to the ROM ports) | up beside U5 and along y 133 | no longer diagonal across the radio corner |

## The header swap

- **What moved:** J1 and J5 traded positions; the footprints are the same.
- **What stayed:** 30 of their 34 pins carry the same net on both headers, so the pass-through copper is unchanged.
- **The four pins that differ:**
  - SEL0_B (J1.10) and DRV_SEL_B (J5.10) re-link along the row gap at y 118.4.
  - SEL1_B (J1.12) crosses to R7/U2 along the row gap at y 120.96 and through one via.
  - DRV_DET_B reaches J5.1 along y 113.34, and J5.33 along y 146.36 from a via.
  - Pins 1 and 33 of J1 are GND, as before.
- **Silkscreen:** FROM MB / EXT DRV swapped with the headers.

## Corners and connector spacing (2026-12-12)

The board was measured against the pcb-routing standard (operator 2026-12-12), which is stricter than the rules it was routed to.

- **Compact 90s: 41 found, 0 left.** A compact 90 is two 45-degree turns the same way with less than 0.5 mm between them.
  Most were the 0.424 mm chamfer of a 0.3 mm grid.
  - 32 were fixed by lengthening the chamfer to 0.502 mm, the tracks on both sides kept on their own lines.
  - 9 were drawn again by hand, at U1's pins, the USB-C pins, U7 and Q9, and on the motor and buzzer lines.
- **Staircases: 4 found, 0 left:** SWCLK, DRV_GATE, MTR_B and the buzzer.
- **Moved to make room:** R28 0.1 mm east, the +5V via by U7 0.03 mm, and DRV_SEL_B's way out of Q9 0.4 mm down. No net changed.
- **Connector spacing: accepted as it is (operator 2026-12-12).** The standard keeps parts 3 mm clear of a connector's courtyard.
  34 parts are closer, and `port-clearance-exceptions.json` lists each with its gap. `check_ports.py` fails on a new one, on one
  that comes closer and on a listed one that is gone. It covers J6, J7, J10, J11 and J12, not the headers J1-J5, J8 and J9.

## Checks (2026-12-12)

| Check | Result |
|---|---|
| KiCad DRC, with schematic parity | 0 errors, 0 unconnected, 0 parity; 8 warnings, all `lib_footprint_mismatch` (J6, J7, Q9, TP1, U1, U6, U7, U8: silkscreen clips and U1's 0.3 mm thermal holes, as on rev D) |
| ERC | 0 errors, 0 warnings |
| `verify_sch.py` | 123 of 123 nets match |
| `verify_pins.py rev-e.kicad_pcb` | 325 of 325, including the LWB+ table 13 map, the rev E GPIO map and GP24's GPOUT function from pico-sdk's io_bank0 table |
| `verify_reg.py` | 0 differences |
| `check45.py` | PASS: 0 compact 90s, single 90s, jogs or staircases; the regulator's own 13 flags |
| `check_ports.py` | PASS: the 34 accepted parts, all as pinned |
| trackgeom, whole board | 0 acute, 0 hairpins, 0 90-degree bends; the 5 off-45, 3 kinks and 2 jogs are all inside Raspberry Pi's fixed regulator pattern, as on rev D |
| `pnpm hw:verify rev-e` | passes, and now runs `check45.py` and `check_ports.py` (rev D and rev C still pass) |
| `board-build/build.sh` | the rebuilt board is the same as this one: tracks, vias, parts and board text |
| `fab.sh` | gerbers, JLC BOM/CPL, BOM.csv, schematic PDF and project zip made together and in sync |

## Owed before an order

- **The 32 kHz question on the bench.** The breadboard test in `../rev-c-lwb-bringup` leaves pad 19 open. The datasheet
  says the module will not boot like that. Feed pad 19 from the Pico 2's GP21, GPOUT0 (physical pin 27), with a firmware
  line that starts the clock, before concluding anything.
- **M1 and U4 have no JLC source.** They are fitted by hand or consigned, as on rev D. Sourcing is the operator's.
- **The firmware's rev E board entry:** the pin map above, the 32 kHz clock before REG_ON, BUZZER and ACT_LED moved.
- **A person has not read the sheets or the board.** Show LIV2 / Shanshe.

## JLC order settings (2026-12-21)

Fixed by the board files:

| Setting | Choose | Why |
|---|---|---|
| Base material | FR-4 | |
| Layers | 4 | F.Cu, In1.Cu, In2.Cu, B.Cu |
| Size | 88.3 x 56.0 mm | the Edge.Cuts outline |
| Thickness | 1.6 mm | the board file's setting |
| Min via hole / diameter | 0.3 mm / 0.4-0.45 mm, JLC's standard option | every hole is 0.3 mm or more, so no small-via surcharge (as rev D) |
| Min track / spacing | the standard option | rule 0.09 mm, smallest track used 0.15 mm |
| Castellated holes | no | M1's 12 holes are ordinary plated holes |
| PCB file | `jlc/rev-e-gerbers.zip` | |
| Assembly | top side; `jlc/rev-e-bom.csv` + `jlc/rev-e-cpl.csv` | 120 placements on 46 lines; M1 and U4 are not in them (no LCSC number), see above |

Not fixed by the files; recommended:

- **Surface finish: ENIG.** Flat pads; HASL leaves domed pads, and M1 must sit flat.
- **Copper weight:** JLC's 4-layer default (1 oz outer, 0.5 oz inner).
- **Stackup:** JLC's default; no line on the board needs controlled impedance.
- **Via covering:** tented (the default). M1's 12 holes are pads with open mask, so they stay open.
- **Colour and the order-number position:** the operator's choice.

Before paying, check JLC's placement preview: the diodes and LEDs (polarity), L1, SW1, U5, J6 and J12.

## Build

- **Scripts:** `board-build/`. `board-build/build.sh` rebuilds this board from `../rev-d/rev-d.kicad_pcb` in a temporary folder and compares
  copper, placement and board text with the committed board. It never writes to the committed board. It needs KiCad, so CI does
  not run it. The steps, in order:
  - `e1_module.py` (module, nets, rips, header swap)
  - `e1b_clean.py`
  - `e2_u1.py` (U1's re-ordered pads, BUZZER and ACT_LED)
  - `e3_parts.py` (parts and power runs)
  - `e4_radio.py` (the radio lines)
  - `e5_headers.py`
  - `e6_silk.py`
  - `e7_sync.py` (pad nets from the sheets)
  - `e8_corners.py` (compact 90s and staircases; a second run changes nothing)
- **Footprint:** `fp_handsolder.py` rewrites `rev-e-lib.pretty/Ezurio_LWB+_453-00084.kicad_mod` for hand soldering
  (run from `rev-e/` with KiCad's Python). Then rebuild with `build.sh --keep`, and carry only M1 and the changed tracks into
  the committed board, so its UUIDs stay (a rebuild gives every track a new one).
- **Schematic edits:** `sch_lwb.py`, `sch_gpio.py` and `sch_vio.py`, applied once to rev D's copied sheets (not in the repo; the sheets are the source now).
- **After any change:** run `fab.sh`.

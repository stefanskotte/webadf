# LWB+ adapter for WiFi Floppy rev D

A small board that puts the **Ezurio Sterling-LWB+ 453-00084** on a rev D board's RM2 footprint (M1). The 5 rev D boards
ordered on 2026-12-03 can run the LWB+ without waiting for an RM2 (operator, 2026-12-04). Rev E (`../rev-e`) carries the LWB+
on the board itself.

**Status (2026-12-04): routed, every check passes.** Not ordered.

## How it fits

- **The underside is the RM2 footprint.**
  - Castellations 3-18 sit at the RM2's pad positions, on the RM2's own outline (RM2 datasheet figure 6; rev D's
    `Raspberry_Pi_RM2` footprint).
  - Each rev D pad shows 0.5 mm beyond the adapter's edge for the iron. Solder it on like an RM2.
  - Rev D's own parts stay as they are: R30 (470R) and R31 (10k) still make the gSPI data network, and C31 / L2 still
    filter VDDBAT.
- **Five RM2 pads are left off.** Pads 1 and 21 are GND; rev D's 4, 7, 11 and 15 remain. Pads 2, 19 and 20 are NC on rev
  D. Leaving them off lets the module part start 2.75 mm lower, which gives a 3 mm strip where the lines re-sort.
  - **Do not tin rev D's pads 1, 2, 19, 20 and 21:** the adapter's solder-masked underside lies on them.
- **The module part** carries the LWB+ on its side, past the old RF keep-out strip and off the board edge.
  - About **11.8 mm beyond rev D's south edge** and **2.8 mm beyond its east edge** (adapter x -11..11, y -20..8.25 in the
    RM2's frame).
  - No rev D part lies under either part of the adapter; this was checked against rev D's courtyards.
  - The MHF4 antenna connector is at the module's east end, which is the west end on rev D, beside the board.
- **The firmware does not change.** The castellations carry exactly the RM2's signals, so rev D's pins (GP23 ON, GP24
  DATA, GP25 CS, GP29 CLK), LED_WL (WL_GPIO_0) and VBUS_SENSE (WL_GPIO_2) work as with the RM2.

## The 32.768 kHz clock

LWB+ datasheet v2.2, section 10: "A 32.768 KHz crystal is required for the module to be functional. The module will not
boot without this crystal." The RM2 footprint has no pin to bring one from the RP2350, so the adapter carries its own.

- **Part:** X1, Yajingxin TFOM32768K4RHKCNT2T (LCSC C454609): 3.2 x 2.5 mm CMOS oscillator, 1.8-5 V, ±50 ppm. The LWB+
  needs ±200 ppm.
- **Supply:** powered from VIN (rev D's VDDBAT), with its tri-state pin held high. It runs whenever the radio has power, so
  the clock is there before REG_ON rises.

## Connections (`verify_pins.py`: 98 of 98)

| RM2 pad (rev D net) | LWB+ pad |
|---|---|
| 3 SCLK | 29 SDIO_CLK |
| 5 DATA_IN | 26 SDIO_CMD and 25 SDIO_D2 (D2 low selects SPI) |
| 6 DATA_OUT (470R on rev D) | 22 SDIO_D0 |
| 10 IRQ (10k on rev D) | 23 SDIO_D1 |
| 9 CS | 27 SDIO_D3 |
| 12 WL_ON / 13 BT_ON | 12 WL_REG_ON / 21 BT_REG_ON |
| 16 VIN / 14 VDDIO (VDDBAT on rev D) | 5 VDD_3V3 / 20 VDD_VIO, with C2 10 uF / C3 100 nF |
| 8 GPIO0 (LED_WL) / 17 GPIO2 (VBUS_SENSE) / 18 GPIO1 | 11 WL_GPIO_0 / 9 WL_GPIO_2 / 10 WL_GPIO_1 |
| 4, 7, 11, 15 GND | every LWB+ GND pad (1, 6, 14, 18, 24, 28, 30, 41, 42-47) |
| - | 19 32KHZ_OSC_IN <- X1 |

## Routing

- **Construction:**
  - 2 layers, 1 mm board recommended.
  - Every signal from the LWB+ drops to the back layer by a **tented via under the module**: its margins are too narrow
    for vias.
  - The lines re-sort under the module and in the strip into the RM2's pad order, then run straight to the castellations.
  - The only top-layer runs are SCLK, the 32 kHz hop into X1, and VIN / VDDIO to X1 and the capacitors.
- **Pours:** ground on both sides; the castellations and the module's ground pads join them solid.
- **Rules:** 45-degree rules as rev D/E.

## Checks (2026-12-04)

| Check | Result |
|---|---|
| KiCad DRC with schematic parity | 0 violations, 0 unconnected, 0 parity |
| ERC | 0 |
| `verify_pins.py lwb-adapter.kicad_pcb` | 98 of 98 against RM2 table 2, LWB+ table 13 and X1's datasheet |
| `check45.py` | PASS |
| trackgeom (`.bench/lwb-adapter/geom.py`) | 0 off-45, 0 acute, 0 kinks, 0 jogs, 0 90-degree bends, 0 hairpins |
| `fab.sh` | gerbers, JLC BOM/CPL, BOM.csv, schematic PDF and project zip made together and in sync |

## Ordering (JLCPCB)

- **PCB:** 2 layers, 1.0 mm, green.
- **Castellated holes: yes.** This is an extra option on the order page. Edge plating is not needed.
- **Via covering: tented.** This matters: there are vias under the LWB+, and the underside lies on rev D.
- **Surface finish:** ENIG is the better choice for the castellations and the LGA module. HASL works.
- **Assembly:** JLC fits X1, C1, C2 and C3 (`jlc/`). The LWB+ (M1) has no JLC source: consign it, or fit it by hot air or
  hot plate (LGA pads under the module).
- **Then:** solder the adapter onto rev D's RM2 pads with an iron, castellation by castellation.

## Owed

- The Pico 2 breadboard test should first show the LWB+ answering with a 32 kHz clock on pad 19.
- A person to read it.

## Build

- `gen_sch.py` writes the schematic and symbol library.
- `gen_pcb.py` writes the unrouted board: outline, parts, nets, pours.
- `.bench/lwb-adapter/build_a.sh` (gitignored) re-runs it with the routing steps: `r1_escape.py` (ground escapes) and
  `r2_route.py` (every line), then `gen_pro.py` (the rules; KiCad's SaveBoard writes a default project file).
- `fab.sh` makes every output together.

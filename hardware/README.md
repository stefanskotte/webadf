# wifirom hardware (draft A)

A Wi-Fi Kickstart ROM emulator for Amigas, built from two boards:

| Machine | Parts |
|---|---|
| 16-bit (A500, A500+, A600, A2000) | 1 ROM adapter, 1 Wi-Fi module, 1 FFC |
| 32-bit (A1200, A3000, A4000) | 2 ROM adapters, 1 Wi-Fi module, 2 FFCs |

Each adapter is an RP2350B that serves one ROM socket from its SRAM, with its own flash so it boots
without Wi-Fi. The FFC carries 5 V, a slow SPI link, SWD and RUN. The ROM bus never crosses it.

## Status

| | ROM adapter | Wi-Fi module |
|---|---|---|
| Schematic | Done, ERC 0 errors | Done, ERC 0 errors |
| BOM | `rom-adapter/BOM.csv` | `wifi-module/BOM.csv` |
| Layout | Routed, **2 nets still open**, DRC 0 violations | **Not started, on hold** |
| Gerbers | Not generated, do not order yet | Not generated |

Before the adapter can be ordered:

1. Finish `A15` (U1.42 to J1.34) and `nBYTE` (U1.45 to the existing nBYTE track at R7.1) by hand in KiCad.
2. Have a person review the regulator, crystal and QSPI areas. They were checked by DRC, not by eye on a bench.
3. Re-run DRC with schematic parity.

The Wi-Fi module layout waits on two things:

1. The LWB+ bench test in `webadf/wifi-floppy/hardware/rev-c-lwb-bringup`. `HANDOFF.md` rules out rev C
   layout until it passes, and this board uses the same radio and wiring.
2. A footprint for `Ezurio_LWB+_453-00084`. It does not exist yet and has to be drawn from figures 18-19 of the
   Sterling-LWB+ datasheet v2.2. That module has 34 pads.

## Known risks

- **Bus timing is unproven on 32-bit machines.** The RP2350B was chosen without the planned capture. RPROM ships
  the same approach on 16-bit Amigas, but no 32-bit version is out yet. KickSmash needed a filter on `/OE` for the
  A1200 with a TF1260, and R9 (0 R, in series with `/OE`) leaves a place for a filter if ours needs one.
- **A500 rev 3 and older A3000s** (rev 7 and below, with U182/U183) probably need an adapter or are unsupported.
- **AmigaPCI** uses a different ROM pinout and is left out.
- **5 V tolerance:** RP2350 pins are only rated for 5 V once IOVDD is up. RPROM and One ROM accept this too.
- **5 V current:** the adapter and module draw through socket pin 22 and the FFC. J5 on the module takes
  separate 5 V if that proves too much. The module's total draw has not been measured.
- **Antenna in a closed case:** only measured so far on an A500 with its case off (-49 to -53 dBm).

## Adapter pinout

Socket pins use 42-position numbering, from KickSmash 1200 Rev 10.1 and KickSmash 32 Rev 10 board data, and agree
with the A500+ and A2000 replicas. A 40-pin socket lines up with pins 2-41, so pins 1 and 42 overhang by one row at
each end. Check a real A1200 with a multimeter before fitting anything.

| Socket | Signal | Socket | Signal |
|---|---|---|---|
| 1 | A18 (above 512 KB) | 42 | A19 (above 512 KB) |
| 2 | A17 | 41-33 | A8-A16 |
| 3-10 | A7-A0 | 32 | /BYTE, or A17 on A500 rev 5. **Not power.** |
| 11 | /CE, tied to ground on some machines | 31 | GND |
| 12 | GND | 30-23 | D15, D7, D14, D6, D13, D5, D12, D4 |
| 13 | /OE (the /ROMEN select) | 22 | **+5 V, the only power pin** |
| 14-21 | D0, D8, D1, D9, D2, D10, D3, D11 | | |

| RP2350B | Use | Why |
|---|---|---|
| GP0-15 | D0-D15 | One PIO drives data with `gpiobase=0` |
| GP16, 17 | /OE, /CE | Visible from both PIO windows |
| GP18-35 | A0-A17 | A second PIO reads them with `gpiobase=16` |
| GP36, 37, 38 | /BYTE, A18, A19 | Follow A17, so the A500 rev 5 wiring can be read |
| GP39 | Test pad | Spare |
| GP40-44 | LINK MOSI, nCS, SCK, MISO, READY | SPI1. **3.3 V only**, so never on the socket |
| GP45 | LED | |
| GP46, 47 | Unconnected | |

## FFC

14-way, 0.5 mm, same-side contacts, with both boards component side up and the connectors facing each other. That
cable mirrors pin n to pin 15-n, so the module's connector is numbered to match. GND and +5 V sit in the same places
from either end, so a flipped or mirrored cable cannot put 5 V on a signal.

| Adapter pin | Signal | Module pin |
|---|---|---|
| 1, 3, 12, 14 | GND | 14, 12, 3, 1 |
| 2, 13 | +5 V | 13, 2 |
| 4 | SCK | 11 |
| 5 | MOSI | 10 |
| 6 | MISO | 9 |
| 7 | nCS | 8 |
| 8 | READY | 7 |
| 9 | SWCLK | 6 |
| 10 | SWDIO | 5 |
| 11 | RUN | 4 |

## Physical limits

- Adapter: 17.2 x 55 mm, four layers, parts on top only. KickSmash estimates the A1200's socket spacing at 17.60 mm,
  and ReA1200 is 17.76 mm, so two adapters fit side by side if that estimate holds. Measure a real A1200.
- Spacing elsewhere: A3000/A4000 about 19.05, A4000T 20.32, A3000T 21.38, A4000CR 55.56 mm. FFC length covers them.
- Height above the board is out of scope for now, as agreed.

## Choices made in this draft

These were not specified, so check they suit you:

- Adapters have a 16 MB flash, enough for about 30 images, and need no USB connector. The module updates them over SWD.
- The module uses a chip-down RP2350B with the floppy's rev C radio pins (GP23/24/25/29) and PSRAM CS (GP47), so the
  network firmware can carry over. It also has USB-C and Reset, Bootsel and User buttons.
- Amiga reset goes through a 2-pin JST on the module, with an open-drain BSS138 to pull it low and a sense input to see it.
- 3.3 V on the module comes from an AMS1117. It is simple and quiet near the radio, but runs warm during Wi-Fi peaks.
- R5, R6 and R7 are external pull resistors because of RP2350 erratum E9.

## Sourcing

Part numbers were looked up on LCSC on 2026-11-04.

- **L1, AOTA-B201610S3R3-101-T:** LCSC shows 0 in stock. Raspberry Pi says not to substitute it, so buy from another
  distributor and consign it.
- **APS6404L-3SQR-SN (module):** no LCSC number confirmed.
- **Sterling-LWB+ (module):** Mouser 239-453-00084R. Assembly would need it consigned.
- **W25Q128JVSIQ:** 2,557 in stock, and **RP2350B:** 3,954 in stock, so check both close to ordering.

Rough part cost per adapter is about $5 at LCSC single-unit prices, excluding PCB, assembly, headers and L1's postage.

## Regenerating

    python3 tools/gen_footprints.py
    python3 tools/gen_adapter_sch.py && python3 tools/gen_bom.py rom-adapter
    python3 tools/gen_module_sch.py && python3 tools/gen_bom.py wifi-module
    tools/route_adapter.sh /some/work/dir      # uses Freerouting from /Applications, or set FR=

**Running `route_adapter.sh` overwrites the placed board and gives a different route.** Do not re-run it once the
board has been finished by hand. Copy its `final.kicad_pcb` into `rom-adapter/` only if you want a fresh route.

The router result here came from Freerouting 2.5.0, which left fewer open signal nets than 2.4.1 on this board.
2.5.0's native `freerouting-cli` crashes on this design, so use the app build. 2.4.1 sometimes saves an empty session
on longer runs, which the script retries. Regulator copper and footprints come from Raspberry Pi's MIT-licensed
Minimal RP2350B design: see `lib/RPI-MINIMAL-LICENSE.txt`. Socket data comes from KickSmash32 (BSD-2).

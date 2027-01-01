# wifirom hardware (draft A)

A Wi-Fi Kickstart ROM emulator for Amigas, built from two boards:

| Machine | Parts |
|---|---|
| 16-bit (A500, A500+, A600, A2000) | 1 ROM adapter, 1 main board, 1 FFC |
| 32-bit (A1200, A3000, A4000) | 2 ROM adapters, 1 main board, 2 FFCs |

Each adapter is an RP2350B that serves one ROM socket from its SRAM, with its own flash so it boots
without Wi-Fi, and an 8 MB QSPI PSRAM for images too big for the 520 KB SRAM. The main board is a carrier for an off-the-shelf Raspberry Pi Pico 2 W, which brings the
Wi-Fi. Each adapter has its own FFC to the main board, which has two ports, A and B. The FFC carries 5 V,
a slow SPI link, SWD and RUN, so the Pico can reflash either adapter over SWD. The ROM bus never crosses it.

`wifi-module/` is the earlier chip-down design (RP2350B plus Sterling-LWB+). The Pico 2 W main board
replaces it. It is kept for reference only.

## Status

| | ROM adapter | Main board (Pico 2 W carrier) |
|---|---|---|
| Schematic | Done, ERC 0 errors | Done, ERC 0 errors |
| BOM | `rom-adapter/BOM.csv` | `main-board/BOM.csv` (Pico 2 W bought separately) |
| Layout | Reworked to RP2350 guidance (see below), DRC 0 violations, 0 unconnected, schematic parity 0 | Routed, 2 layers, 48 x 51 mm, DRC 0 violations, 0 unconnected, schematic parity 0 |
| JLCPCB files | `rom-adapter/jlc/` | `main-board/jlc/` |

Both boards were reviewed for routing on 2026-11-11 (track widths, return paths, QSPI lengths and skew, decoupling
copper paths, regulator and crystal areas) and ordered from JLCPCB. After any change, re-run DRC with schematic
parity (`tools/sync_adapter.py` brings the board in line first) and regenerate the JLC files.

### How the adapter follows Raspberry Pi's RP2350 guidance

- **Copied from Raspberry Pi's Minimal RP2350B board, rotated with the chip and locked:** the core regulator
  (L1, C6, C7, C9, R3 and their copper), the crystal (Y1, C3, C4, R2, their tracks and ground vias), the C10/C13
  supply stubs, and the DVDD pin 65 via run. Raspberry Pi join the DVDD pins with a 1.1 V pour under the chip;
  this board has no room for it, so one locked track under the chip (`POWER_TRACKS` in `gen_adapter_pcb.py`)
  ties DVDD pin 32 to the rest. C11 sits above U1's right side, on the via that DVDD pin 10 escapes to, so pin 10
  has a 100 nF within 9 mm of copper; it used to be 24 mm away, on the far side of pins 65 and 32.
- **QSPI routed by hand** (`QSPI_TRACKS` in `gen_adapter_pcb.py`). The flash (U3) and PSRAM (U4) are turned
  90 degrees so their pins line up under U1's QSPI pins. SD3, SCLK and SD0 run straight down on F.Cu to the flash
  and on through its pin gaps to the PSRAM: 15-16 mm, no vias. SD2, SD1 and SS cannot cross them, so each drops
  through one small via under U1, loops round the flash on B.Cu and comes up once under it: 30-33 mm including the
  PSRAM run. For comparison, Raspberry Pi's own board has 15-25 mm with one via. The skew is 18 mm, about
  110-120 ps, negligible at QSPI clock rates. If the PSRAM is unreliable at full speed, raise its QMI clock divider
  in firmware before suspecting the layout.
- **One width per class:** 0.12 mm for every signal, 0.3 mm for power. Raspberry Pi use 0.15 mm on their roomier
  board; this one does not route at 0.15. The copied Raspberry Pi copper keeps their widths. `tools/tidy_tracks.py`
  runs after routing: it deletes duplicate and in-pad pieces, removes jogs, merges split segments and lifts
  neck-downs to the class width wherever DRC allows. It left eight pieces at 0.09 mm (five on B.Cu, three on In2,
  24 mm in all, one of them 11.7 mm of LINK_MOSI), not because of the socket pins but because the router had laid
  them 0.105 mm from a neighbour. Those runs were nudged by hand and widened, so every unlocked signal track is now
  0.12 mm.
- **USB_DP/USB_DM are left unconnected.** The adapter is programmed over SWD from the main board, the datasheet
  gives both pins internal pulls, and their test-pad traces used to cut through the regulator area.
- In1 is a solid ground plane. In2 is a 3.3 V pour that also carries the data lines crossing from the right side of
  U1 to the socket's left row, so it is broken into a few islands. Every IOVDD pin has a 100 nF placed beside it,
  but by copper pins 15 and 24 reach theirs (C13, through the In2 pour) over 7-9 mm: the address fan-out on In2
  and F.Cu leaves no room for a direct link from C16/C17, so that would take a re-route with those links pre-placed.
- The test pads (TP1-3, TP6-8) are on the bottom, in a row along the bottom edge. They are bare pads, not assembled
  parts, so the board is still assembled on one side.

The main board is ready to order. Its antenna end was reviewed and approved on 2026-11-11: the Pico 2 W's antenna
sits over a 12 x 8.5 mm notch in the bottom edge, with ground poured up to both sides of it, as Raspberry Pi
recommends.

## Main board

The Pico 2 W is soldered flat by its castellations (KiCad's `RaspberryPi_Pico_W_SMD` footprint; Pico 2 W has the
same layout as Pico W). Its USB end is flush with the top edge, so it can still be plugged in for development.

**Module choice: Pimoroni Pico Plus 2 W (PIM726)**, chosen 2026-11-22 instead of the Pico 2 W. It has the same
40-pin layout and the same CYW43 pins (GP23/24/25/29), but an RP2350B, 16 MB flash and **8 MB PSRAM**. The
PSRAM lets the main board hold a whole ROM image before sending it to an adapter (see `INTEGRATION.md`), and
the floppy uses the same module. The RP2350B's extra GPIOs are on two inner rows of pads, unused here.

**Mounted on headers, not flat.** The footprint (`RaspberryPi_Pico_W_SMD`) has no holes: each of the 40 pins is
a 3.2 mm surface pad running outward from the pin line. So header strips go through the PIM726's own holes, and
on the main board each pin is soldered onto the top of its pad. Either cut the pins to about 1 mm and solder
them butt-on, or bend each tail outward to lie along its pad, which makes a stronger joint. Use female strips
on the main board if the module should be removable. Raised like this, nothing on the module's underside can
touch the main board's copper, and its antenna sits well clear of the ground pour. It does add the header
height to the main board.
FFC ports A and B are on the left, the Amiga reset connector and power on the right. There are three M2.5 holes.

| Pico | Port A | Pico | Port B | Use |
|---|---|---|---|---|
| GP0 | RUN_A | GP8 | RUN_B | Adapter reset, driven open-drain, no series resistor, 10k pull-up to the Pico's 3V3 (R21/R22) |
| GP1 | SWDIO_A | GP9 | SWDIO_B | SWD to the adapter, for reflashing |
| GP2 | SWCLK_A | GP10 | SWCLK_B | |
| GP3 | READY_A | GP11 | READY_B | Adapter ready for a transfer |
| GP4 | MISO_A | GP12 | MISO_B | SPI0 / SPI1 hardware pins (RX, CSn, SCK, TX) |
| GP5 | nCS_A | GP13 | nCS_B | |
| GP6 | SCK_A | GP14 | SCK_B | |
| GP7 | MOSI_A | GP15 | MOSI_B | |

| Pico | Use |
|---|---|
| GP20 | Pulls the Amiga's /RESET low through Q1 (BSS138, open drain, 10k gate pull-down) |
| GP21 | Reads /RESET through 10k |
| GP26, GP27 (ADC) | VSENSE_A/B: each port's 5 V, halved. Shows which adapters are present and powered |
| VSYS | Fed from each port's 5 V through D1/D2 (B5819W) |

- The two ports share nothing but ground and VSYS. Each has its own SPI block and pins, so one adapter
  cannot hold the bus for the other, and each can be reflashed alone.
- Every link line except RUN has a 33R series resistor next to the Pico.
- RUN_A/B are pulled up to the Pico's 3V3 pin (pin 36, its only other use) by R21/R22. Every RP2350 GPIO resets with
  its pull-down on, so without them a blank, crashed or BOOTSEL Pico could hold an adapter, and with it the Amiga,
  in reset. With the Pico on USB and the Amiga off, each pull-up feeds about 0.3 mA into the unpowered adapter's
  RUN pin; that is harmless, but don't leave it that way for long.
- Firmware must keep a port Hi-Z until its VSENSE reads about 2.5 V. That way a port is never driven into an
  absent or unpowered adapter, including when the Pico is on USB with the Amiga off.
- D1/D2 also stop the Pico's USB port back-feeding the Amiga's 5 V.
- 17 ground stitching vias tie the two ground pours together (there were five, plus the reset connector): a row
  along the FFC side and either side of the +5V_A/+5V_B runs that slot the bottom pour.
- Spare Pico pins: GP16-19, GP22, GP28.
- Firmware: the Pico 2 W's CYW43439 is supported by pico-sdk's cyw43 driver. The floppy's LWB+ (rev C) network
  code will need porting to it.

## Known risks

- **Bus timing is unproven on 32-bit machines.** The RP2350B was chosen without the planned capture. RPROM ships
  the same approach on 16-bit Amigas, but no 32-bit version is out yet. KickSmash needed a filter on `/OE` for the
  A1200 with a TF1260, and R9 (0 R, in series with `/OE`) leaves a place for a filter if ours needs one.
- **A500 rev 3/5:** the 40-pin socket has A17 on its pin 31 (ours 32, GP36) and nothing on its pin 1 (ours 2, GP35). The
  firmware finds this by itself from 0.2.3 (`rom_bus.pio` a17_copy: GP36 low in two reads, which +5 V never is) and
  copies A17 to GP35. Host tests only so far, not yet run on a real rev 3/5. Pin 1 being unconnected comes from adapter
  projects and repair notes, not from a schematic we have: check it with a meter first.
- **Older A3000s** (rev 7 and below, with U182/U183) probably need an adapter or are unsupported.
- **AmigaPCI** uses a different ROM pinout and is left out.
- **5 V tolerance:** RP2350 pins are only rated for 5 V once IOVDD is up. RPROM and One ROM accept this too.
- **5 V current:** the adapter and the main board draw through socket pin 22 and the FFC. The Pico 2 W can peak at a
  few hundred mA during Wi-Fi transmits, on top of the adapter.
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
| GP46 | Unconnected | |
| GP47 | PSRAM /CE | QMI chip-select 1 (XIP_CS1), so the PSRAM is memory-mapped next to the flash. R10 holds it high during boot |

## FFC

14-way, 0.5 mm, same-side contacts, with both boards component side up and the connectors facing each other. That
cable mirrors pin n to pin 15-n, so the main board's connectors are numbered to match. GND and +5 V sit in the same places
from either end, so a flipped or mirrored cable cannot put 5 V on a signal.

| Adapter pin | Signal | Main-board pin |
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

- Adapters have a 16 MB flash, enough for about 30 images, and need no USB connector. The main board updates them over SWD.
- Adapters also have an 8 MB APS6404L PSRAM (U4) on the flash's QSPI lines. The RP2350B has 520 KB of SRAM, which holds a
  512 KB socket image with only about 8 KB to spare, and nothing larger. Whether the PSRAM is fast enough to serve the ROM
  bus directly, or is only a staging area, depends on the firmware and the machine's access time. Test it on the bench.
- Amiga reset goes through a 2-pin JST PH on the main board, with an open-drain BSS138 to pull it low and a sense input to see it.
- The Pico 2 W is soldered flat rather than socketed. A Pico 2 WH on female headers would also work electrically, but
  needs a through-hole footprint and stands about 8 mm taller.
- R5, R6 and R7 are external pull resistors because of RP2350 erratum E9.

## Sourcing

Part numbers were looked up on LCSC on 2026-11-04.

- **L1, AOTA-B201610S3R3-101-T (C42411119):** JLC fits it from its own assembly stock (672 on 2026-11-11), and it is
  in the BOM and CPL like any other part. LCSC's shop showed 0, but that is a separate warehouse. Raspberry Pi say not
  to substitute it, so if JLC runs out, consign the same part rather than using an alternative.
- **Pimoroni Pico Plus 2 W, PIM726 (main board):** buy separately and solder it by hand. A Raspberry Pi Pico 2 W
  also fits, but has no PSRAM (see "Module choice" above).
- **FFC cables:** 14-way, 0.5 mm pitch, 0.3 mm thick, contacts on the **same side** at both ends (the connector,
  AFC01-S14FCA-00, contacts the cable from below). Using SHOU HAN FFC-0.5-14P-150mm (C6936336) and
  FFC-0.5-14P-200mm (C6936355), both with stiffened ends; LX C11109 is another 200 mm option. Sellers label
  same-side cables "A" or "B" inconsistently, so go by "Same Side", never "Reverse". JLC does not fit cables, so
  order them as loose parts. One per adapter.
- **U3, GD25Q128ESIGR (C2928891):** 16,708 in stock at LCSC on 2026-11-08. It replaced the W25Q128JVSIQ (C97521),
  which had run out. It has the same pinout and SOIC-8 208 mil package, and Winbond's status-register layout: QE is
  bit S9, written with 31h, and it does EBh quad reads. It ships with QE off, and the Pico SDK's boot stage 2 sets it.
  R1, the 10k chip-select pull-up that Raspberry Pi leave off only for the W25Q128, is now fitted. The W25Q128JVSIM
  (C401671, 976 in stock) is a Winbond fallback.
- **RP2350B:** 3,954 in stock on 2026-11-04, so check it close to ordering.
- **APS6404L-3SQR-SN (U4), C5333729:** 2,932 in stock on 2026-11-06. It is an extended part at JLCPCB.

Rough part cost per adapter is about $6 at LCSC single-unit prices, excluding PCB, assembly and headers.

## Ordering from JLCPCB

`tools/gen_jlc.py <board dir>` (run with KiCad's Python) writes `<board>/jlc/`:

- **`<board>-gerbers.zip`:** upload this as the PCB. It holds Gerbers and one Excellon drill file, exported with the
  settings in JLCPCB's KiCad guide (Protel extensions, no X2, soldermask subtracted from silkscreen).
- **`<board>-bom.csv`:** upload this as the BOM.
- **`<board>-cpl.csv`:** upload this as the placement file.
- **`report.txt`:** lists what was left out and how each rotation was worked out.

JLC places each part using the EasyEDA footprint of its LCSC number, not the KiCad one. The script fetches that
footprint (cached in `tools/easyeda_cache/`) and fits the KiCad pads onto it to get the rotation. Diodes and LEDs
are paired by cathode, because the libraries number their pads differently. All parts fit with 0 degrees of angle
error. Even so, check U1 to U4, D1, Y1, L1 and J2 in JLC's placement preview before paying.

Order settings:

| | ROM adapter | Main board |
|---|---|---|
| Layers | 4. It needs JLC's multilayer rules: 0.09 mm tracks and 0.45/0.2 mm vias | 2. Minimums are 0.15 mm tracks and 0.6/0.3 mm vias |
| Thickness | 1.6 mm | 1.6 mm |
| Size | 17.25 x 55.05 mm | 48.05 x 51.05 mm |
| Assembly | Top side only. Use Standard if JLC won't take the 0.4 mm-pitch RP2350B on Economic | Top side only. Use Standard, because J3 is through-hole |
| Not placed by JLC | J1 (the 42-pin ROM header, solder by hand) | A1 (the Pico 2 W, solder by hand) |

U1's footprint has nine 0.25 mm vias in the exposed pad. If JLC offers "epoxy filled and capped" vias for the order,
choose it, so solder doesn't wick down them.

Stock on 2026-11-08:

- **L1, AOTA-B201610S3R3-101-T (C42411119):** fitted by JLC from its assembly stock (672 on 2026-11-11). Check
  the stock when ordering; if it has run out, consign the same part.

## Regenerating

    python3 tools/gen_footprints.py
    python3 tools/gen_adapter_sch.py && python3 tools/gen_bom.py rom-adapter
    python3 tools/gen_main_sch.py && python3 tools/gen_bom.py main-board
    tools/route_adapter.sh /some/work/dir      # uses Freerouting from /Applications, or set FR=
    tools/route_main.sh /some/work/dir         # main board: regenerates main-board.kicad_pcb unrouted, routes a copy
    <KiCad python> tools/gen_jlc.py rom-adapter && <KiCad python> tools/gen_jlc.py main-board   # JLCPCB files

After copying a routed board in, run `tools/sync_adapter.py <board> <parts.json> <netlist>` (works for either board)
and DRC with `--schematic-parity`.

`render/assembly-*.png` show the main board cabled to two adapters. `tools/render_assembly.py` builds the scene
(see its docstring for the `kicad-cli pcb render` options used).

**Running `route_adapter.sh` overwrites the placed board and gives a different route.** Freerouting does not give
the same result twice on this board, even from the same input, and it skips its own clean-up pass whenever any
connection is left open, which on this board is always (it counts the power pads the planes connect later). So the
script keeps the best of several rounds and then runs `tools/tidy_tracks.py` in place of that clean-up. To get a
complete route, run it a few times in parallel with different pass schedules, e.g. `MPS="16 10 6"`,
`MPS="12 9 6 4"`, `MPS="20 12 8 4"`, each with `SKIPGEN=1` and its own work directory, and keep a run whose last DRC
line says 0 unconnected. Then copy its `final.kicad_pcb` into `rom-adapter/` and sync. The current board came from
the `MPS="16 10 6"` run.

The router result here came from Freerouting 2.5.0, which left fewer open signal nets than 2.4.1 on this board.
2.5.0's native `freerouting-cli` crashes on this design, so use the app build. 2.4.1 sometimes saves an empty session
on longer runs, which the script retries. Regulator copper and footprints come from Raspberry Pi's MIT-licensed
Minimal RP2350B design: see `lib/RPI-MINIMAL-LICENSE.txt`. Socket data comes from KickSmash32 (BSD-2).

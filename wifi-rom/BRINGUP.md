# Bring-up

Work through the steps in order, and stop at the first one that doesn't match. Each step only adds one
new thing. Test-pad names are from the adapter's netlist:

| Pad | Net |
|---|---|
| TP1 | +3V3 |
| TP2 | GND |
| TP3 | BOOTSEL (QSPI_SS through R4) |
| TP6 | GP39, spare |
| TP7 | +1V1 (DVDD, from the RP2350's own regulator through L1) |
| TP8 | /OE, after R9 |

**Where the adapter's power comes from.** The adapter's only 5 V input is ROM socket pin 22, which is
also the FFC's 5 V. The main board's Pico does **not** power it from USB: D1/D2 only let 5 V flow from the
ports to the Pico. On the bench, the adapter needs its own 5 V into socket pins 22 (+) and 12 or 31 (GND),
through the header pins or clip leads.

## 1. Before power

- Look over each adapter under magnification: U1's pin-1 mark, L1's dot, D1's polarity, and no bridges on
  U1's QFN pins or U3/U4.
- Measure resistance to GND (pin 12) from pin 22, TP1 and TP7. Under about 10 Ω is a short: **stop**.
  The capacitors charging under the meter will make the readings creep up, which is normal.

## 2. Adapter alone, current-limited

- Bench supply at 5.0 V with a **100 mA** limit, into pins 22 and 12. No FFC.
- With blank flash the RP2350 sits in its boot ROM, so the current should be tens of mA. **Stop** if it
  hits the limit or anything gets warm.
- TP1 should read 3.30 V ±0.1. TP7 should read about 1.1 V. If TP7 is 0 V or 3.3 V, the RP2350's own
  regulator isn't running; check L1 and C10/C11.

## 3. Main board's Pico as the programmer

- Hold BOOT on the PIM726 (or BOOTSEL on a Pico 2 W), plug it into USB and copy
  `firmware/debugprobe/out/debugprobe_wifirom_porta.uf2` onto the drive that appears.
- It should reappear as a CMSIS-DAP device named "wifirom main board, port A". On macOS, check with
  `system_profiler SPUSBDataType | grep -A3 wifirom`.

## 4. SWD to one adapter

- Power off. Connect the adapter to **port A** with the FFC. The contacts face down: the connector touches
  the cable from below. Close both latches.
- Bench supply back on, still at 100 mA. It now also feeds the Pico through D1, so the current goes up by
  about what the Pico draws. Keep the Pico's USB plugged in as well; the diodes keep the two sources apart.
- `firmware/tools/swd.sh check` should print `CHIP_ID = 0x?0004927`, where `?` is the silicon revision.
  If it can't connect, check the cable's orientation, then retry with `SPEED=100`.

## 5. Bring-up firmware

- Build it (once): `cd firmware/adapter && cmake -S . -B build -G Ninja && ninja -C build`. This needs
  `PICO_SDK_PATH` set to pico-sdk 2.3.0 or later.
- Load it: `firmware/tools/swd.sh flash firmware/adapter/build/bringup.elf`.
- Read it: `firmware/tools/swd.sh rtt firmware/adapter/build/bringup.elf`. A report appears every ~5 s:

      chip      RP2350 rev A2 (or A3, A4), unique id ...
      clocks    xosc 12000 kHz (ok), clk_sys 150000 kHz
      flash     JEDEC c8 40 18 (GD25Q128 ok), SR1 .., SR2 02, QE 1
      psram     ok (tested once at boot)
      socket    ...
      result    ALL OK

- The LED should blink at 1 Hz. 8 Hz means a check failed; the report says which.
- The socket section will look random on the bench, because the inputs are floating. That's expected.
- Power-cycle the adapter: it should come back up from its own flash, with the LED blinking, and no SWD
  needed.

Repeat steps 2, 4 and 5 for the second adapter. Using port A for each one is simplest. The port B image is
for when both adapters are connected at once.

## 6. In an Amiga, still driving nothing

The bring-up firmware leaves every socket pin as an input with no pulls, so it can't contend with anything.
The Amiga **will not boot** like this, because nothing answers its ROM reads. The point is to see the bus.

- Amiga off. Take out the original Kickstart ROM and fit the adapter in its socket, checking which end is pin 1 (see the README's adapter
  pinout). Connect the FFC to the main board, with the Pico on USB for SWD. Remove the bench supply: the
  Amiga now powers the adapter through pin 22.
- Power on, then run `swd.sh rtt`. In the socket section:
  - `/OE` and the low address lines A0-A17 should be toggling: the CPU is trying to read the ROM.
  - On an A500, A18/A19 shouldn't move, and `/CE` should sit low if the board ties it to ground.
  - D0-D15 float. Their values mean nothing until the adapter drives them.
- This checks the address and control wiring on a real machine before anything is driven.

## 7. Serving a ROM (`romserve`)

The real firmware. At power-on it copies the image from the flash slot into SRAM (about 5 ms for 512 KB,
CRC-checked), then PIO + DMA answer every ROM read without the CPU: /OE low to valid data takes 150 ns at
200 MHz. With no valid image it drives nothing, and the LED blinks fast.

- Build: `ninja -C firmware/adapter/build` (targets `romserve`, `benchtest`, `bringup`).
- Write an image to the slot: `firmware/tools/swd.sh rom <rom> [<rom2>]`. Any dump works and you never have
  to say which kind: plain emulator images, byte-swapped or word-swapped burner dumps, split hi/lo or
  even/odd pairs (in either order), zip downloads, and Amiga Forever encrypted ROMs (with `rom.key` next to
  them). `tools/romslot.py` finds the layout from the Kickstart checksum and writes the one canonical `WROM`
  container, the same format webadf will send. `tools/test_romslot.py <your.rom>` checks every layout.
- Load the firmware: `firmware/tools/swd.sh install` (once per adapter: backs up flash 0-1 MB, writes the partition
  table and `romserve_install.bin` into slot A; later updates come from the main board over the link into the other
  slot). `swd.sh flash` is for the bench images only: it writes at flash 0 over the partition table, and refuses
  `romserve.elf`, the TBYB update build, which the boot ROM never starts from there.
- `swd.sh rtt firmware/adapter/build/romserve.elf` (add `RTT_SECS=6` to stop by itself) shows the image, how many reads the bus has seen, and any
  "late" words (data that arrived after /OE had gone high: should stay 0).
- LED: 1 Hz = serving, 8 Hz = no valid image (not driving).
- For an A500, use a 16-bit image (Kickstart 1.3, 2.04, 3.1 for A500/A600/A2000). A1200/A4000 images need
  two adapters, which `romserve` doesn't split yet.

### Bench loopback (`benchtest`): bench only

`benchtest` checks the whole serving path with the socket **empty**: the RP2350 drives its own /OE and
A0-A17, reads D0-D15 back, and checks every one of the 262,144 words and its latency. It **drives the
socket's address pins, so it must never be on an adapter that goes into an Amiga.** Flash `romserve`
again straight after.

Measured on adapter #1 (Kickstart 2.04 image): no errors, bus released after every read, latency min = avg =
max:

| clk_sys | Input synchronisers | /OE low to data valid |
|---|---|---|
| 200 MHz | on | 190 ns |
| 200 MHz | bypassed (default) | 150 ns |
| 250 MHz | either | 152 ns |

`benchtest_rev5` is the same with the address as an A500 rev 3/5 gives it: A17 on GP36, GP35 left to the firmware's copy
of it. Not run yet.

### First boot: A500+ (2026-11-26)

Adapter #2 in an A500+ (rev 8), whose 42-pin socket takes the adapter with no overhang. Pin 1 (the crystal end)
goes where the old ROM's notch was. Step 6 was skipped: the adapter's flash was still blank, so it was
programmed in place over SWD with the Amiga powering it (`swd.sh flash` with `romserve`, then `swd.sh rom` with
the A500+ Kickstart 2.04). After a power cycle it went through the white Kickstart screen to Workbench 2.04,
booted from the hard drive.

- RTT: 11.5 million reads in the first 16 s, 0 late. The image (512 KB, crc32 c3bdb240) was loaded and
  served 67 ms after power-on, long before the 68000's first ROM read.
- A blank adapter in a running Amiga sits in the RP2350 boot ROM (PC around 0x6086), and the flash reads all
  FF. The Amiga then shows nothing. Program it and power-cycle the Amiga.

### Several images and switching (2026-11-26)

Images are stacked in the adapter's flash from 1 MB up, any size (`rom_store.h`). From the Mac, with the Amiga
running (nothing is reset, a change applies at the Amiga's next reset):

- `swd.sh roms` lists them (`*` = selected), `swd.sh rom-add <rom>` adds one, `swd.sh select <n>` picks one,
  `swd.sh delete <n>` removes one, `swd.sh rom <rom>` makes one the only image (add, select, then delete the
  rest).
- A power cut during any of these leaves a working adapter: an image's header is written last, deleting
  clears one word, and the settings (selection, role) alternate between two sectors with a sequence number.
  An image that fails its CRC is skipped for the next good one.
- These halt the adapter's CPU for the flash write only. The ROM bus keeps serving from SRAM (PIO + DMA), and
  `tools/romstore.tcl` keeps openocd's work area out of the ROM table and restores CPACR and both cores after.

**Role.** Each adapter has a role in its settings sector: `16` (one adapter, whole images: A500, A600, A2000)
or `hi`/`lo` (one half of a 32-bit pair: A1200, A3000, A4000, serving D31-D16 or D15-D0 of 512 KB or 1 MB
images). It is a setting, not wiring: `swd.sh role 16|hi|lo` sets it, and `swd.sh swap` swaps hi and lo, so a
pair fitted the other way round never needs reseating. Like images, it applies at the Amiga's next reset. A pair
also repairs itself: after a reset that dies at the vectors (under 2000 ROM reads in 500 ms) each adapter swaps
halves and saves it, and the next reset boots. Tested on the A500+: in `hi`, it died after 10 reads and swapped.

On the Amiga: two Ctrl+Amiga+Amiga about 1-3 s apart show a banner for the next image (holding the keys is not a
trigger: a crashed machine is just as quiet on the bus, and the reset after a crash must not switch ROMs)
(`firmware/banner/banner.S`: runs before Kickstart, writes no RAM, text in sprites with Topaz taken from the image).
Each further reset steps on, and so do the keys: left/right (up/down) step, 1-9 pick an image, Return or
Enter boot it at once, Esc keeps the current one (every key restarts the 8 s countdown). Left alone for 8 s it
boots the image shown, which becomes the default. Tested on the A500+ from the PiKVM keyboard: right, 2, 3,
Return booted Kickstart 1.3 (256 KB, mirrored) from a store of 3.1, 2.04 and 1.3. Tested on
the A500+ from the PiKVM (whose Ctrl+Alt+Del is a 500 ms tap).
(2026-11-29, wifirom#23: the banner is now drawn in hires by the boot menu's program, `firmware/banner/menu.S` in banner
mode, which backs up 6 KB of chip RAM first and puts it back, checked; banner.S and its sprites are gone. Same keys.)

**Main-board link.** The adapter is an SPI slave on the FFC (`firmware/adapter/src/link.c`); for now the
main board runs debugprobe with its CDC port bridged to the link (`firmware/debugprobe/cdc_link.c`, built in
by `build.sh`), so one USB cable gives SWD/RTT and the link. `tools/link.py` talks to it: `hello`, `list`,
`select`, `role`, `delete`, `upload` (any dump). Tested on the A500+ with the Amiga running: Kickstart 1.2
uploaded in 5.3 s (48 KB/s, 0 late reads), selected, booted after a reset, deleted again. `link.py bootsel`
puts the main board's Pico into BOOTSEL (the 1200-baud touch) for `picotool load -x`; the first install
needs the BOOT button (with RESET, or with the Amiga off too, as the Pico is also powered from the Amiga).

**Main board firmware: A/B slots (2026-11-29).** The main board's firmware lives in partition A or B (the floppy's
table) and updates itself over the air. Flash it by hand only with `mainboard/build/wifirom-main-install.uf2`: drop it
on the BOOTSEL drive, or `picotool load -x build/wifirom-main-install.uf2` (it writes the partition table, the install
image into A and blanks B; Wi-Fi settings, the token and the server override in the top sectors stay). The build makes
no `wifirom_main.uf2` any more: `wifirom_main.bin` is the TBYB over-the-air image, which the boot ROM only starts
through an update reboot into its slot -- loaded by hand it leaves the board in BOOTSEL.

**Restart without a reset line (issue #14).** The main board's reset transistor pulls `/RST`. On the rev 8A
board that line runs from the 68000 through U37 to the chips' `_RESET`/`_IORESET` (schematic sheet 7), and
without `/HALT` (driven by Gary) it never resets the CPU. Measured: ROM reads carried on through a 1 s hold.

So the adapter restarts the CPU itself (`link.py restart <n>`, `link.py menu`; link command RESTART 0x07):
1. The ROM becomes a field of `bra.s *`, so the CPU parks in a loop at its next ROM fetch.
2. That loop is patched into a branch to code that enters supervisor mode.
3. That code runs RESET + JMP $F80002, as `ColdReboot()` does.

Tested on the A500+ (rev 8A):
- From a guru into 3.1, and from 3.1 idle at the insert-disk screen into 1.3.
- Into the banner (`menu`), where the keys picked 1.3.
- 3.2 after the menu timed out, and the same image again.
- The first catch comes within the frame.

In WinUAE (`restart <n|menu>`, `chipreset` script actions), a chip-only reset before the restart (as the
main board's `/RST` gives) leaves an idle CPU stopped for good. So `link.py reset` stays only as a raw tool.

Supported: Kickstart 1.3 and up. Booted on the A500+ from the adapter: 1.3, 2.04, 2.05, 3.1, 3.2 (47.96) and
3.2.1 (47.102), the last two uploaded over the link. (3.1.4 not tried: only its A1200/A4000 builds were at hand.) 1.2 booted in WinUAE but hung grey on the A500+ (likely its IDE/CF
controller's boot ROM), and the next Kickstart's first boot after that hang showed a guru (state the hung
1.2 left in RAM); a second reset was clean.

**Standalone (issue #1).** With the FFC unplugged (no main board at all) the A500+ switched with a double
reset and the keys (picked Kickstart 2.05), and after a power cycle cold-booted the saved choice.

**WinUAE model.** The switching firmware also runs inside WinUAE (`firmware/sim/`, built into the
`wifirom-model` branch of the WinUAE fork with `-DWINUAE_UNIX_WIFIROM_DIR=<this repo>`): every Kickstart read
goes through the firmware's own code against a flash image from `tools/mkflash.py`, and `WIFIROM_SCRIPT` drives
resets, crashes, role changes and screenshots. A 32-bit pair is two flash images. Verified there: the double
reset and banner, a reversed A1200 pair repairing itself at power-on, a role change applied during a crash,
and no banner after a crash and reset.

## 8. Next

Adapter #1 in a machine, then splitting a 32-bit image across two adapters for the A1200, the link to the
main board, and the standalone test (issue #1).

**ROM boards in webadf, end to end on the A500+ (2026-11-27).** Adapter firmware (menu order, ARRANGE, READ,
RESTART without saving the default, power-safe compaction) and main-board firmware (reports the adapters in status,
runs jobs from the poll) on the boards; webadf master with ROM boards. Driven from the web app (Devices card):
the card listed the adapter's 6 ROMs with running and ★; *Restart into it now* (1.3, later 2.05) restarted the
running Amiga with ★ unchanged; *Copy to ROM:* read 1.3 and 2.05 off the adapter into ROM: (live "Copying to
ROM:..." row; a first failure showed *Try again*); *Remove from board* took 2.05 off (free 12.2 -> 12.7 MB, removed
space counts as free); *+ Add from ROM:* put it back while 1.3 ran, then the restart offer's *Restart now* booted it;
*Move to top* + *Save to adapter* changed the adapter's own order (2.05 first, 3.1 still the default).
Bugs the bench found (fixed): the main board's watch gave LIST 500 ms (LIST now only when HELLO changes, 3 s);
the adapter's link idle() dropped READY before re-arming SPI/RX, losing a request sent straight after an answer
(READY now last); READ hard-faulted on an unaligned halfword load from USB RAM (byte-wise reads, link.c built with
-mno-unaligned-access). Bench aids: `rom quick` (times the watch's HELLO+LIST), `rom readtest <n>`, and `net` shows
each port's last HELLO/LIST status. Open: the main board twice failed to get a DHCP address from the Wi-Fi
(join code 4, NET_JOIN_NO_ADDRESS) and fell back to its setup page; a reboot fixed it each time.

**Compaction on real flash, with a power cut (2026-11-27, A500+).** Store filled with copies of a 512 KB Kickstart
until WRITE_BEGIN answered no space (30 images, 131 KB at the end); one image near the start removed; an upload then
had to slide about 20 images down. The Amiga (and so the adapter) was switched off while the adapter was compacting
(the upload had not got past WRITE_BEGIN). After power-on: the same 29 images as before the cut (same count of each
CRC, none lost, none doubled), the default (3.1) served and the Amiga booted; the next upload finished the compaction
and landed (image 29, 11.9 s); a moved image read back over the link with a matching CRC. An earlier run with three
removed images compacted in ~1 s, too fast to cut. Test copies removed afterwards (back to the 6 Kickstarts).


**Boot menu, Phase 1: chip RAM backup channel on the A500+ (2026-11-27).** The spike (banner/spike.S, link RESTART 0xfe,
`link.py restart spike [fill]`) backs up 32 KB of chip RAM at $40000 into the adapter through handshaked ROM reads,
overwrites it, restores it and verifies it. First hardware runs hung: the adapter hard-faulted on an unaligned load
from USB RAM in the spike's log code (the compiler merged byte reads; fixed with byte-wise reads and
-mno-unaligned-access, as link.c). Then: plain spike PASS (region empty, sum 0); fill test (every byte value in every
position) PASS 3 of 3: 32768 bytes, sum 85358af6 both sides, 0 words differ, backup 707 ms (21 us/byte), restore +
verify 252 ms, 65-72 68000 retries and 4-5 repeat reads per run (sampling misses cost speed, never data). Clean hand
back to 3.1 each time. Still to do on hardware: a RAD: disk surviving the round trip.

**Boot menu on the A500+ (2026-11-28).** Driven over the link (`link.py restart menu|banner`) and PiKVM (keys and mouse
through its HID API; `/api/hid/events/send_shortcut` Ctrl+Alt+Del is a real CPU reset through its Amiga keyboard
converter, unlike `link.py reset`, which resets only the chips on this board). *Show boot menu* (RESTART 0xff) from
3.1, from 2.04 and from a 2.04 hung on a white screen: the menu shows each time; 32 KB backup confirmed in ~1.1 s,
restore PASS on every exit (countdown, Return, Esc, D, a Cancel click, a double-click, a reset while it showed: "2
runs", restored from the adapter's copy). Longest render ~2.97 ms, longest time off the bus 48-70 us. Mouse: a click
highlights the row under the pointer's tip (no offset seen); double-click boots once, the default untouched; Set
default (D) saved with the 68000 parked. Start-up check: right button held at a reset opens the menu (check 3.5 ms);
nothing held: 21 of 21 resets booted normally (check ~2.9 ms); two quick resets still open the banner and step.
Help (F11 on PiKVM's converter) in the banner opens the menu. Bugs found and fixed: (1) restarting into the banner
hung the Amiga (blue screen): the adapter waited for the single fetch of the banner's entry word, which sampling
missed; now any fetch in the banner's code after the catch counts. (2) The start-up check never parked the CPU: its
first reaction (code not run during the quiet, so XIP cache misses) took 16 us against ~2 us to the reset PC; the
sampling loop now writes the loop word itself. (3) PiKVM's keyboard converter sends no held keys in its power-up
stream (it ends at 862 ms): the check now listens ~0.5 s more for a Help press when Help is a trigger; F11 pressed
after the reset opens the menu (check 1.18 s). Not done by hand: Help held on the Amiga's own keyboard; RAD: on the
hardware (passed in WinUAE).

**Boot once on the A500+ (2026-11-28).** From the wifirom card's *Add from ROM:* (only 16-bit library ROMs listed):
*Boot once* on Kickstart 37.210 (a 2.05 pre-release, not on the board) uploaded it as a once image (`upload: 524288
bytes to @04c8000 (once)`) and restarted the Amiga into it; it dies on this machine (purple screen), the adapter took the
silence for a reset, deleted the once image (`boot once: 1 once image deleted`, free space back to 11999 KB) and served
the default; a reset (PiKVM Ctrl+Alt+Del) booted 3.1. The card said "Booted … once · the next reset boots the default
again". *Boot once* on Kickstart 1.3, already on the board: restart only (no upload), ★ stayed on 3.1, and the next
reset booted 3.1 with 1.3 still on the board. Also found: the boot menu took Topaz from the running image and a faulty
one garbled it; the menu now always uses its built-in font.

**Boot from ROM: in the boot menu (2026-11-28, A500+).** The menu lists the ROM: library's 16-bit Kickstarts that are
not on the board after the board's own, noted `from ROM:` (here 37.210). Choosing it (7, Return): "Fetching Kickstart
2.05 (37.210) over Wi-Fi… · Esc cancel"; the main board saw the request, downloaded it by crc+size and uploaded it as a
once image while the menu stayed up (`menu: 1 fetch, the last arrived (524288 of 524288 bytes)`, ~23 s from the choice;
longest time off the bus 142 ms, a flash erase, which the 68000's channel rides out), restore PASS, booted once. It dies
on this machine; a reset served 3.1 and deleted the once image (11999 KB free again). Esc during a fetch, with the
upload already started: `fetch of 4c0c1603 cancelled`, nothing added, the menu stays. The settings' library list was
sent by saving Board settings (the re-send on a library change covers it from now on).

**ROM: folder in the boot menu (2026-11-28, A500+).** Adapter link proto 5, main board answering page requests, web
route `/api/device/rom/library`. The menu ends with a `ROM:` folder row; entering it showed `◂Back`, then the library's
confirmed 16-bit ROMs (15: one page), `on board` beside those the board holds, the scroll arrow; the status line says
`Esc back`; the first page arrived within about a second (`menu: ROM: 1 page, 15 entries cached (0 skipped), library
15`). Esc went back to the top level (highlight on `ROM:`), a second Esc left the menu, restore PASS. Not seen on the
bench: a second page (the library has 15 confirmed 16-bit ROMs; paging is covered by host tests and the WinUAE model).
The same day the ROM: library learned which bus a ROM is for with certainty: the 56 official Kickstarts by crc (WinUAE's
list); any other ROM is "machine not set" until the user confirms 16 or 32-bit, and can't reach a board before that.

**Start-up triggers and ROM keys (2026-11-28, A500+; from the Discord thread: kavanoz, Pillock).** Set from webadf
(Board settings, a ROM's Start-up key…): F1 on Kickstart 1.3, F1 pressed just after a reset (PiKVM's converter, the
grace window): `F1 held: entry 3 boots once (the default stays)`, the 1.3 screen, check 1.36 s (the keyboard wait).
Trigger Left mouse button: held through a reset -> the menu (check 3.6 ms). Trigger Del: pressed after the reset ->
the menu (check 1.25 s). Settings put back afterwards (right mouse button, no keys). The main board's console now
prints the trigger bit set and each item's key.

**Boot menu slider, no wrap in ROM: (2026-11-28, A500+).** While the list is longer than the screen: both arrows and a
sunken track between them with a raised knob, sized from the library's total (the first page says it) so it doesn't
jump as pages load; a click on the track pages. In the ROM: folder Up stops at Back and Down at the last ROM (the top
level still wraps). On the bench: ROM: with 15 library ROMs (16 rows) showed the knob at the top on Back, Up there did
nothing, 20 x Down stopped on the last ROM with the knob at the bottom; Esc, Esc restarted 3.1. Golden render CRC
unchanged (8 rows, no slider).
**No wrap at the top level either (2026-11-28, A500+).** Up/Down stop at the ends at both levels. Bench: 3 x Up from
Kickstart 3.1 stopped on the first row; 10 x Down stopped on ROM: (the last row); Esc restarted 3.1. (The quick-switch
banner's stepping, a different screen, still goes round.)

**Kickstart 1.3 and the boot menu on hardware (2026-11-28, A500+).** The WinUAE model resets in a loop when the menu
is opened over a running 1.3; the real A500+ doesn't: 1.3 as default, booted, two quick resets, Help in the banner ->
the menu ("Running: Kickstart 1.3 (A500)"), Esc -> restore PASS, 1.3's hand-and-disk screen, no further resets.
A model-only problem (not chased). Also: a cancelled fetch now logs "cancelled (N of M bytes)" (it said "N of 0").

**Keep a ROM fetched in the boot menu: K (2026-11-28, A500+; wifirom#24).** In ROM:, on an entry not on the board, the
status line reads "Return boot once · K keep · Esc back"; Return fetches it as a once image (as before), K fetches it the
same way ("Fetching ... to keep...") and at the hand-over the adapter keeps it (rom_store_keep: the header's once word
programmed to 1, no erase). Bench: K on Kickstart 1.2 (33.180) -> "entry 7 kept on the board", 1.2 booted; a reset
booted the default 3.1 and entry 7 stayed. The default answer stays "no" (Return).

**wifirom OTA, first install on the bench (2026-11-29, A500+; plan 2026-11-29-wifirom-ota.md, wifirom#22, webadf#5).**
- Adapter: `swd.sh install` (main board as debugprobe; backup of flash 0-1 MB first): partition table, blank 0x1000,
  romserve_install.bin into slot A (verified 114820 bytes), blank 0x80000. ROM list and menu settings identical before and
  after (8 images, 3.1 default). HELLO: `romserve 0.2.0+g845364e7`, link protocol 7.
- Main board: `picotool save -a` backup (16 MB), then `picotool load -x wifirom-main-install.uf2` (the one-step install):
  rejoined Wi-Fi with its saved settings, paired as before; the server sees `firmwareVersion 0.2.0+g845364e7`,
  `updateProtocol 1`. The card: "Firmware 0.2.0 · No releases published", "Adapter firmware 0.2.0 · up to date".
- Migration 0065 (firmware_releases.product) applied to production: 147 floppy releases kept as 'floppy'.
- TEST release `0.2.1+g9843cc17` (product rom, sequence 1, not on GitHub) published; the card offers
  "Update to 0.2.1+g9843cc17" (password: the owner's step). Next: that update, then the adapter staging and switch.
- CI `wifirom-firmware.yml` green after: `-D_DEFAULT_SOURCE` for the host tests on glibc, the Arm GNU Toolchain 14.3.rel1,
  and the adapter's heap reservation 0x40 (nothing links malloc; other toolchains' newlib needs ~32 bytes more RAM).
- Backups: /Users/sfs/Devel/wifirom/adapter-A-before-install-20261129.bin, mainboard-before-install-20261129.bin.

**Hires quick-switch banner on the bench (2026-11-29, A500+; wifirom#23).** Adapter 0.2.1+g17d7ce88 installed with
`swd.sh install` (its backup now reads through the untranslated window 0x1c000000: on an installed adapter the boot ROM
maps only the running slot at 0x10000000, and `flash read_bank` failed at 0x10078000); the main board's flash saved with
`picotool save -a` before loading debugprobe and written back unchanged afterwards (0.2.0, so the pending TEST update
still applies). Two quick resets -> the hires band ("ROM 3 of 7 / Kickstart 2.04 (A500+) / 37.175 / keys"), backup 6144
bytes in 215 ms, longest time off the bus 88 us; the countdown booted the shown ROM and saved it as the default; 2 picked
3.1; a third reset stepped to "ROM 4 of 7 / Kickstart 1.3" (restore, then a new backup); Esc kept 3.1; Help (Insert) and
the right mouse button opened the boot menu on the shown ROM. Every run: "restore PASS". The main board, carrying adapter
0.2.0, staged it into slot B at once (the next power-on switches back) — expected until a release carries the banner.

**Adapter switch from the card (2026-11-29).** The owner pressed "Update adapters now": job 109 `fwadapter` sent 18:44:55,
done 18:44:56 (1.4 s; result `sentBoot 97e7b3d0`, the image already staged in slot B). The adapter rebooted into slot B on
trial, answered the main board's HELLO and bought it ("trial over: slot B bought (a HELLO answered)"); it now runs
romserve 0.2.0+g845364e7 (link protocol 7), serving 3.1 (fc24ae0d), 0 late reads; the main board reports adapter A
`current`. The A/B switch, the trial and the buy work on hardware. Still to bench: the main board's own OTA (the TEST
0.2.1 offer, the owner's step) and the staging of a newer adapter image that follows it.

**Main board OTA on the bench (2026-11-29).** The owner clicked "Update to 0.2.1" on the card: the board showed
`update applying`, downloaded the TEST release, rebooted into partition 1 on trial, heard its status report and rebooted
to keep it; by 19:47:37 it ran 0.2.1+g9843cc17 from partition 1, `update none`, the instruction acked (1/1). The adapter
kept serving the Amiga throughout (0 late reads). Then the main board saw adapter A behind (19:48:01 `due`) and staged its
embedded 0.2.1 image into the adapter's idle slot A: 114820 bytes, SHA-256 checked, `staged 0.2.1+g9843cc17` at
19:48:31 (about 30 s), the Amiga still running 3.1 from slot B. The adapter starts it at the next power-on, or at once on
"Update adapters now".
"Update adapters now" (job 110, sent 19:50:14, done 19:50:15.6): the adapter rebooted into slot A on trial, answered
HELLO and bought it; by 19:50:19 it ran romserve 0.2.1+g9843cc17, the main board reports A `current`, the Amiga booted
3.1 again (0 late reads). Both directions of the adapter's A/B switch work (B on job 109, A on job 110). Not yet benched:
the boot-to-first-read time on a partitioned adapter (needs the sampler), and a link cut mid-upload (needs a newer
adapter image than the one embedded: the next release).

**Long reset on a real keyboard (2026-11-29, A500+; wifirom#25).** Main board as debugprobe, the adapter's GPIO_IN
sampled over SWD for 240 s (938346 samples, ~0.26 ms apart; GPIO0-15 D0-D15, 16 /OE, 17-34 A0-A17). The owner held
Ctrl+Amiga+Amiga for 5 s, then tapped it: /OE stayed high for 5010 ms (the hold) and 564 ms (the tap) -- on a real
keyboard the reset lasts as long as the keys are held (the PiKVM's converter gives a fixed 500 ms). While the 68000 is
held in reset the data lines read 0xFF00 almost every sample (the CPU off the bus; D8-D15 high, D0-D7 low), the
address lines settle (A1-A11 low, A12-A13 high). Outside a reset that pattern never lasts more than ~20 ms in this
capture: those are the 68000's STOP between vertical-blank interrupts at the insert-disk screen. So a reset held for
more than ~1.5 s is told apart from a tap (0.5-0.6 s) and from a STOP (<= 20 ms while interrupts run) by the length of
the CPU-off-the-bus stretch that ends in the reset vector fetch. The only false case: a hung 68000 (STOP with all
interrupts masked) that is then reset by a tap. Main board restored afterwards from
/Users/sfs/Devel/wifirom/mainboard-0.2.1-installed-20261129.bin (0.2.1, partition 1).

**Long reset through the PiKVM (2026-11-30, A500+; wifirom#25).** The owner changed the a500pico-usb converter so
the Amiga's reset lasts as long as Ctrl+Amiga+Amiga is held (before: a fixed 500 ms pulse however long). Measured as
before (main board as debugprobe, the adapter's GPIO_IN over SWD for 30 s, ~0.27 ms apart), keys sent from the PiKVM's
HID API (`send_key` ControlLeft, MetaLeft, MetaRight down, wait, up): held 3.09 s -> /OE high for 3011 ms; tapped
(0.15 s) -> 501 ms. D8-D15 read 0xFF in every sample of both stretches (11092 and 1499). So the PiKVM can now test the
long reset; the converter keeps its 500 ms minimum for a tap. The main board's `rom rstwatch` reads /RST low
throughout on this machine (not usable here). Main board restored from
/Users/sfs/Devel/wifirom/mainboard-before-rstprobe-20261130.bin (0.2.1, partition 1, adapter A current).
The long reset's hold is now a setting (Board settings, 1-10 s, 1.5 s default; config 'WMN3', written only when not
the default). Not benched on the adapter yet: needs a release (0.2.1 refuses the trigger).

**Long reset opens the boot menu (2026-11-30, A500+, rom-0.2.2; wifirom#25).** Released as rom-0.2.2 (the first real
wifirom release): the main board updated itself over the air (partition 1 -> 0, kept), staged the adapter's image
(A due at 00:47:10, staged by 00:47:46), and "Update adapters now" switched it (A current at 00:52:26). Board settings:
hotkey "Right mouse button or long reset", hold 2 s; `rom menu-get` reads it back ("long reset: Ctrl+Amiga+Amiga held
at least 2.0 s": the 'WMN3' config). From the PiKVM (the owner's fixed a500pico-usb converter): held 1.5 s -> "nothing
held, entry 1 boots"; held 3 s -> "a long reset (3.0 s off the bus): the boot menu", the menu ran (32 KB backup
confirmed), Esc -> "cancel, restore PASS". A tap boots as ever.

**romnet transport spike (2026-11-30, A500+; wifirom#6, #21; phase 1 of docs/superpowers/specs/2026-11-30-romnet-design.md).**
`rom netspike [kb]` traps the running 68000 into banner/netspike.S (no RAM written): the Amiga sends an LFSR pattern as
the addresses it reads (a 16-bit value per read in A1-A16, the adapter logging every read on PIO1 SM2), then reads the
pattern back from a 2 KB receive window the adapter refills, then RESET + JMP back into its image.
- First build: send 314 KB/s with 2-9 of 32768 words lost per run: the log also took the program's own fetches (6 of
  every 7 reads), drained from flash through an 8-deep FIFO. Fixed in the PIO: SM2 takes only reads with A17 = 0 (the
  windows live in that half, the program in the other).
- Runs above 64 KB showed no result: mb.py stopped reading after 0.6 s of silence (the run is quiet for longer), and
  the build before aadc07d2 also stopped serving the link during a run (one late read seen then). Both fixed.
- Result (aadc07d2): 64 KB x 6, 128, 256, 512 KB x 2: every word right both ways. Send 157 K words/s = **314 KB/s**,
  receive 198 K words/s = **396 KB/s**, late 0 in every phase, longest time away from the log 62 us, 0 stray reads;
  the Amiga back at its Kickstart screen after each run. The socket is not romnet's limit; the link (66 KB/s) and the
  68000's TCP/IP stack are (phase 2 on).

**Adapter update cut midway (2026-11-30, A500+; wifirom#22).** Adapter on rom-0.2.2 (current). The main board was given
a build that carries another adapter image (the romnet spike's): the adapter went "due" at 02:12:55 and the copy into
its idle slot started (a whole copy took ~30 s earlier tonight); at 02:13:13 the main board was put into BOOTSEL (the
link cut), then the rom-0.2.2 backup restored. The adapter carried on serving throughout (its read counter went on
from 78 M to 370 M: no restart), still runs 0.2.2+g399e1983, and the main board reports it "A current, B -" with
nothing due; the Amiga stayed at its Kickstart screen. The half-written idle slot is never started (FW_END never came).
Caveat: the main board doesn't log copy progress, so "midway" rests on the timing (18 s into a ~30 s copy). The 2 late
reads counted since 02:11:27 come from "Update adapters now" (the adapter restarts under a running Amiga), before the cut.

**romnet phase 2: the link at 4 MHz (2026-11-30, A500+; wifirom#6).** Proto 8: the adapter polls the link through its
idle wait (answers in microseconds, not after its 500 us sleep), a LINKTEST sink/source with sequence and CRC per
frame, and `rom linkspeed [kb] [mhz]`. 1 MB each way:
- 1 MHz 116 / 113 KB/s; **4 MHz (3947 kHz) 425 / 404 KB/s, clean in 5 runs**; 5 MHz 525 / 495 clean; 5.8 MHz
  596 / 557 with 1 lost frame (resent); 7.5, 10.7 and 15 MHz: garbled, nothing through (the boards' cable).
- Default: 4 MHz for proto-8 adapters after their HELLO (1 MHz before, and for older adapters), dropping to 1 MHz
  for that adapter after 3 failures in a row. Real traffic at 4 MHz: the adapter's own update image copied and
  SHA-256 checked, `rom list`, `rom menu-get`, `rom readtest` 512 KB in 1438 ms (~356 KB/s, was ~66 KB/s), a boot
  menu run (32 KB backup confirmed, restore PASS), late 0, no fallback.

## 2026-11-30: the boot menu's look on the A500+ (wifirom#7, #8; webadf 35f012a2)
Both boards on 0.2.2+g35f012a2 (main board by picotool, adapter staged and switched from the card). Board settings →
Boot menu → Look: Icons, colours "Workbench 1.3"; the live preview on the page and the Amiga's screen match. `rom
menu-get`: "look: icon layout, notes on, key hints on, colours $05A $FFF $002 $F80" (config 'WMN4', 323 bytes).
`rom menu` from the console: the icon row with the chips' versions (2.05, 3.1, 2.04, 1.3 ...), the default framed,
the running one starred. Right x4 scrolled the row (arrows both sides, "ROM 6 of 7": the hidden 3.2 left out), the
countdown stopped at the first key; Esc: "cancel, restore PASS, 1 run", Kickstart 3.1 came back. Longest render 3380 us,
longest time off the bus 97 us; late reads 2, both from the adapter switch before the run (as in the cut test).

## 2026-11-30: romnet phase 3 on the A500+: frames both ways under a running AmigaOS (wifirom#6)
Both boards on 0.2.2+g6650ebb1 (link proto 9), `rom netecho on`, romnettest.adf booted from the WiFiFloppy (Kickstart
3.1, 512 KB: "overlay at $fffe24, 226 words"). First run (97512a3f) failed: 0 of 200 echoed, and afterwards the
adapter answered every link command "busy" (a held UP frame blocked the link; the main board's ack counter never
resynced to a restarted romnettest); only an SWD reset of the adapter freed it (and with the disk in DF0 the reboot ran
romnettest again and re-locked it). Fixed in 68b58409 / a1b09437 (the link is gated only while a session is open, 1 s
at most; an untaken UP is dropped at the session's end; the main board acks every UP at once and resyncs on any new
sequence number). Second run: "200 of 200 frames echoed right, 0 wrong", 6300 ms, 57348 bytes each way, 9102 bytes/s
each way, PASS. Main board: 200 echoed (197 delivered, 3 refused and resent), 0 again, 0 bad CRC, 5 link errors (all
retried). Adapter: 201 knocks, 201 sessions, 200 up (0 bad, 0 dropped), 200 down (2 bad, resent), 0 stray reads;
`rom status` answered throughout; late 1 (from the adapter switch before the run). The OS carried on and the CLI came
back. The rate is one frame per session (knock, unlock, one UP, one DOWN): streaming several frames per session is
the next step before a driver (phase 4).

## 2026-11-30: romnet phase 3b on the A500+: streaming, ~102 KB/s each way inside a session (wifirom#6)
Both boards on e2cd31f9, `rom netecho on`, romnettest.adf from the WiFiFloppy (Kickstart 3.1, 226-word overlay).
- **First 3b run (4b5fda2b):** `romnettest 500 stream` failed, 374 of 500 echoed right and 126 wrong. Echoes were
  matched by position, so one echo the main board sent again (its "delivered" answer lost on the link) put every later
  echo out of step. Also, an UP frame still waiting at a LOCK was dropped. Fixed in e2cd31f9: echoes are matched by
  frame number, duplicates are ignored, an unechoed frame is resent in the next session, and the driver waits for its
  last UP to be taken before it locks.
- **e2cd31f9, `romnettest 100` (a session a frame):** PASS, 100 of 100 echoed right.
- **e2cd31f9, `romnettest 500 stream`:** PASS, "500 of 500 frames echoed right, 0 wrong, 2 duplicates ignored, in 6
  sessions".
- **Main board:** 600 echoed, 600 delivered, 0 again, 0 bad, 0 refused, 0 dropped; 2 link errors, retried.
- **Adapter:** 108 knocks and 108 sessions; 600 up (0 bad, 0 dropped), 602 down (0 bad); 0 stray reads; late 0.
- **Rate:** the adapter's session log reads "session locked 504 ms: up 89 bad 0 busy 544, down 90 bad 0" twice: 89 x
  576 bytes in 0.504 s is about 102 KB/s each way inside a session, as the host model predicted (109-111 KB/s). The
  "busy" count is the Amiga waiting for its last UP frame to cross the link (the adapter has one send buffer).
- **The Amiga's own times were wrong:** "1073732 ms ... 26 bytes/s" and "1073739 ms ... 268 bytes/s". romnettest read
  CIA-B's time-of-day counter, which the OS sets back while it runs; the run's end read 140 ticks before its start, and
  (2^24 - 140) x 64 us is 1073732 ms. The rate above comes from the adapter's log, not from those lines.
- **Clock fixed in the next commit:** the whole run is timed by CIA-A's VSYNC count, the time inside sessions by CIA-B
  (sessions run under Disable()), and a counter that goes backwards is reported, never printed as a time.
Re-bench with the clock fix (bede2076, same firmware): echo mode 100/100 PASS; stream "500 of 500 frames echoed right,
0 wrong, 8 duplicates ignored, in 6 sessions", "inside the sessions 2841 ms, 101372 bytes/s each way", PASS: the
Amiga's own count agrees with the adapter's log. CIA-A's time-of-day counter didn't move on this A500+ during the run
(romnettest says so rather than print a time), so the whole run's length, gaps between sessions included, isn't measured.

## 2026-11-30: romnet phase 4 on the A500+: the Amiga pings the Internet through the ROM socket (wifirom#6)
Main board and adapter on d6dd223d (link proto 9), `rom net on` ("the Amiga is 10.42.0.2, its gateway and DNS
10.42.0.1, NAT onto this board's Wi-Fi"), romnettest.adf booted from the WiFiFloppy (Kickstart 3.1), then in the CLI:
- `romnettest ping 10.42.0.1`: replies seq 0-3 in 2-3 ms (inside the session), "4 of 4 answered: PASS".
- `romnettest ping 8.8.8.8`: replies in 81, 18, 132, 16 ms, "4 of 4 answered: PASS" (NAT onto the Wi-Fi and back).
`rom net stats`: nat 4 out, 4 in, 4 gateway pings, 0 evicted, 0 ring full, 0 no pbuf; late 0; no stray-read sessions.
The first run (d4e1fed0) got no replies: romnettest's in-session timeout check did a 32-bit divide, which libnix runs
through utility.library in ROM, a stray read that closed every session right after its UP; fixed (raw CIA-B ticks in a
session), and romnet/session_check.py now fails the build if session code can reach a library call. Not yet benched:
romnet.device under AmiTCP_NG (romnet-install.adf), TCP and DNS from AmiTCP; the router is off at every boot (`rom net
on`), and net-drivers.yml's romnet job stays disabled until the driver has passed a bench.

## 2026-11-30: romnet.device under Roadshow on the owner's Workbench: ping through the ROM socket, 0 % loss (wifirom#6)
The owner's Workbench (A500+, Kickstart 3.1 from the wifirom, Roadshow; the system used for webadf/PaulaNET work),
both boards on b7262f5d, `rom net on`. Temporary setup (nothing in DEVS:NetInterfaces, routes untouched): romnet.device
into DEVS:Networks/, romnet0 into RAM:, `AddNetInterface RAM:romnet0` ("romnet0: up, address 10.42.0.2"), `AddNetRoute
HOSTDESTINATION 8.8.8.8 VIA 10.42.0.1`. Roadshow's ping: 10.42.0.1 10/10, 30.1/31.2/32.6 ms; 8.8.8.8 6/6, 27.3/81.5/
132.1 ms (NAT onto the board's Wi-Fi). The first try (d6dd223d) lost exactly every other reply and logged "down 0
bad 1" on every idle session: the main board's DOWN arrived after the driver had stopped asking, and the close refused
it; fixed by DOWNSOON (the POLL says how many DOWNs the main board holds, the adapter tells the driver to keep asking),
UPWAIT re-asked each ms, the LOCK wait comparing raw words, no idle-session log lines. RTT ~31 ms is the driver's VBL
cadence (a reply waits for the next frame's turn); a timer wake after each UP would cut it. Switching the adapter
under the running Workbench crashed it (8000 0004), as the card's "reset the Amiga" note says; `rom restart 1` brought
it back. Typing over the PiKVM: the converter drops Shift on keystrokes; PiKVM's Text paste (80 ms between keys) works.

## 2026-11-30: romnet phase 5 on the owner's Workbench: Transfer over romnet, NET: browse and copy (wifirom#6, webadf#9)
Main board 3adde55e, adapter b7262f5d, romnet.device 9aa77d03, Transfer 2.15 (2.13 kept as Transfer.213), romnet0 in
DEVS:NetInterfaces. What worked: Files' "Send files to the Amiga" lists wifirom ("Transfer is running"); sends
delivered (59 B, 200 KB); NET:wifirom lists Queue, Ram Disk, romnet, Workbench; drawers list; Workbench:Downloads/
romnet-200k.bin copied to STASH: and STASH: to Ram Disk; after trusting it, "wifirom online · Transfer running ·
browsable · key BF59". What didn't, and what changed (feat/romnet after 3adde55e):
- Roadshow here doesn't start DEVS:NetInterfaces at boot (ShowNetStatus: nothing configured): romnet0 needed
  `AddNetInterface romnet0`. Install's "yes" now adds `AddNetInterface DEVS:NetInterfaces/romnet0` to S:User-Startup
  (once); "no" says to add it there for every boot.
- Trust was a trap: the window's Trust this board is live only while an untrusted board is connected, the wifirom
  connected only with work, and the web sends no browsing work to an untrusted board, so a file had to be sent first;
  `Transfer TRUST` in a Shell failed ("Could not listen on port 6800") beside the window. Now the board takes
  romnet.device's sessions (every 100 ms, even idle) as the Amiga's driver live and connects to Transfer within 15 s
  of its start, and `Transfer TRUST` tells the running Transfer (its message port, as `Transfer SEND` does).
- Slow: Transfer logged "200 KB to web: done, 13 KB/s" and 14 KB/s to the Amiga, against a raw 101 KB/s. Cause,
  found in romnet.device: a session took up to 8 datagrams down and handed them to the stack's posted CMD_READs;
  Roadshow keeps only a few out, and those beyond were dropped after the main board had been told they arrived, so
  TCP waited out a retransmission for each. On the host model (64 x 576 B down, 2 reads posted a turn) the old driver
  lost 48 of 64; the fixed one (datagrams wait in its buffer for the next read, a read arriving wakes it, a session
  takes only what fits) loses none and delivers at 42 KB/s at the VBL even with 2 reads a turn. The main board now
  logs each file's start and end with its KB/s ("transfer: to the Amiga ... in ... ms: ... KB/s").
- Ping 10.42.0.1 was still ~26 ms (the model's 4 ms is the reply taken in the ping's own session): to check on the
  next bench whether Roadshow's ping times by the VBL, or the reply misses the session.
- Bench of 473c14ac: romnet0 from S:User-Startup works; Transfer said "Board connected (key BF59)" after a reboot with
  no work sent (the trust fixes work, and trust survives a reboot). The copy stayed at 14 KB/s, and the adapter's log
  showed why: "session locked 68-91 ms: up 0-5, down 8 bad 1". Each session waited for 8 DOWNs one by one, at the main
  board's pace (~8-11 ms each), all under Disable(): far past the spec's few ms, and VBLs lost meanwhile left ~3
  sessions a second. Now (feat/romnet after 473c14ac):
  - A session's frame work has a budget (5.5 ms). It starts another UP only if that fits, and asks for DOWNs only
    until the budget is spent. Writes it didn't try go back to the head of the queue. While work is left, the next
    turn comes 4 ms later (timer.device), not at the next VBL.
  - The adapter takes a DOWN, and tells the main board the session is open, from the knock on, so the driver's 2 ms
    knock wait covers the main board's POLL (the adapter must be flashed for this).
  - On the host model (the driver's session code, the 68000's costs per read): the longest session 8.4 ms down and
    8.9 ms up (31 ms with no budget, and 60-90 ms on the bench); 55 KB/s down and 85 KB/s up; the gateway ping still 4 ms.
  - "down 8 bad 1" is the DOWN that arrives after a session's last DOWNPOLL, refused at the LOCK and sent again; the
    adapter from 9aa77d03 on doesn't count it bad (the bench adapter was b7262f5d).
- Bench of 61b0a9c8 (both boards flashed): still 12-13 KB/s both ways; "263 refused" against 440 delivered; 1711
  sessions for ~700 frames. On the host model the adapter's new session figures showed the reason. With the budget a
  session takes about two DOWNs, but the driver counted work as left only when a session filled all 8 slots, so every
  next turn waited for the VBL (gaps all ~20 ms): two frames per 20 ms. Now a session cut short while DOWNs keep
  coming (the last DOWNPOLL brought one, or said "soon") turns again 4 ms later. Model: 89 KB/s down, 85 KB/s up,
  Disable() at most 8.4 ms a session, gaps all under 6 ms. The model also refuses one DOWN a session for "no session":
  the main board still has the session open from the answer before its LOCK and sends a DOWN that arrives between
  sessions. It is sent again at the next knock, costing idle link time only.
- Diagnostics for the next bench, in one command: `rom xfer stats` prints the link (POLLs, DOWNs delivered and
  refused); the adapter's sessions (count, length average and longest, frames average and most, the gaps between
  sessions in four buckets: under 6 ms are the driver's follow-on turns, under 25 a VBL; DOWNs refused by why: no
  session, another in, late, check); each of the last 8 files (bytes, ms, KB/s, the ms in HTTPS requests against the
  Amiga side, the longest gap between Transfer's engine ticks); and TCP to the Amiga now (its window, cwnd, unacked,
  segments queued, rto, retries; lwIP's TCP sent and dropped). tools/mb.py now writes line by line into a pipe or a file.
- Bench of 7ba59c6d, `rom xfer stats` after a 200 KB copy to the Amiga: 15.8 s, 12 KB/s; HTTPS 3.9 s in 13 requests,
  the Amiga side 11.9 s (one after the other); 1926 sessions of 0.3 frames on average, the longest 22.7 ms; gaps 318
  follow-on, 642 VBL, 962 idle-pace; 232 of 244 refusals "late". TCP was fine (Amiga window 63784, cwnd 18526, nothing
  unacked or retried). Now:
  - A DOWN that comes after a session's last ask is no longer news only at the next idle turn. UPWAIT, which the
    driver says before every LOCK, answers UPCLEAR_DOWN when a DOWN is in or the main board holds one, and the driver
    turns again 4 ms later. Turns stay every VBL for 500 ms after traffic (200 before).
  - The longest session: the UP's BUSY retries had no budget check (an UP not taken goes back to the queue now), and
    every wait ends 3 ms past the budget whatever happens.
  - The next 16 KB chunk is fetched into the other half of the chunk buffer while this one goes out (amiga_send.c,
    shared with the floppy), and during each HTTPS request the main board keeps pushing the chunk to the Amiga (the
    transport's wait hook calls as_pump), so the web side and the Amiga side overlap.
  - TCP_SND_BUF is unchanged: in flight is capped by amiga_tcp's 4 x 1460 = 5840 bytes, ample at romnet's turn pace;
    the stats showed nothing waiting on it.
  - Model: 89 KB/s down and 85 up with the data at hand; with it coming a datagram every 8 ms (~68 KB/s, as TCP paces
    it), 67 KB/s and no late refusals; Disable() at most 8.4 ms a session. The adapter and romnet.device go together
    (UPCLEAR_DOWN: an older driver would wait out its UPWAIT on the new adapter).
- Bench of 64e8d3bc: unchanged (13 KB/s; 228 late; the longest session 20 ms; HTTPS 3469 + "the Amiga side" 11807 =
  the total). Two things to settle before more tuning:
  - The split couldn't show overlap: "the Amiga side" was the total minus HTTPS, so the two always added up. Now each
    file says how much of its HTTPS time a chunk was going out meanwhile, how many chunks were prefetched, and how many
    bytes the transport's wait hook pushed during HTTPS. A host test (test_xfer_prefetch) runs the floppy's engine with
    this board's HTTPS half end to end: the second chunk's GET goes out with 2000 of the first 16384 bytes sent.
  - Which romnet.device runs: the driver now says it every 16th session (INFO: its build id, a hash of its sources
    printed by build.sh, and its turns by what woke them: VBL, follow-on timer, write, read; budget cuts; the most
    datagrams waiting). `rom xfer stats` prints "driver: romnet.device <id>" and the adapter's firmware. A driver
    without INFO shows "no INFO yet", and its install didn't take.
  - While a file moves the adapter watch runs every 30 s, not 5 (its ~0.5 s of link calls hold the romnet pump).
- Bench of a3845279 (driver a8749b97 verified by INFO): prefetch overlaps (3165 of 3531 HTTPS ms), so HTTPS isn't the
  limit; the driver's own counters showed its pacing is: 309 sessions cut with work left, but only 178 follow-on timer
  turns against 1844 on a VBL, and gaps at the idle pace (886 under 110 ms) during the copy. Two causes in
  romnet.device: the timer was armed only when none was pending (one left from before a VBL's turn meant none for this
  turn's work), and the every-VBL period after traffic was counted down by turns, so 25 empty turns ended it in well
  under its 500 ms. Now the timer is re-armed on every turn that leaves work (INFO counts requests sent and fired), and
  the VBL server counts the busy period down by frames. The longest session (19.9 ms): its opening (2 ms knock wait,
  then up to 6.4 ms for OPEN) ran before the budget; now no wait goes past 9 ms from a session's start
  (RN_SESSION_HARD), and INFO carries the longest session's phases (opening, UPs, DOWNs, closing). Host: with the main
  board answering nothing, a session of eight UPs ends at 8.9 ms (open 2.0, up 3.8, down 2.2, close 0.9 ms).
- Bench of c99353f8 (driver 9dc0f2fc): the longest sessions 17-32 ms by the driver's clock (20.1 ms by the adapter's);
  313 follow-on timers sent, 133 fired. The timer is fine: a request is aborted (AbortIO + WaitIO) before it is sent
  again, never re-sent in flight (UNIT_MICROHZ, 4000 us), and one superseded by a VBL's turn is aborted, so "sent"
  exceeds "fired" by design. Two real faults:
  - The driver's clock: it read the beam's line as 8 bits (VHPOSR's byte), whose PAL frame goes 0-255, 0-55; the
    55 -> 0 step was taken as 201 lines, 12.9 ms, once a frame. Budgets ended early, hard ends cut opens and DOWN
    reads short, and the phases INFO reported were inflated. Now the line is all 9 bits (V8 from VPOSR), back to 0 each
    frame, and the model's clock turns over at 312 lines as the Amiga's does.
  - A frame's copy can't be cut, and on the A500+ it costs more than the cycle counts say (the driver's code and
    buffers in chip RAM, the display's DMA). A frame begun near the budget's end ran a session to 20 ms. Now the
    driver measures what a full UP and DOWN cost (INFO reports both) and starts one only if it fits.
  - The knock's 2 ms wait is out of Disable(): the driver knocks (two reads, interrupts off just for them), waits
    with interrupts on, then disables for the unlock and the session. The adapter lets the OS's reads by until the
    first unlock word (after three opens that fail, an older adapter's way, the driver waits under Disable() again).
  - Model (the driver's code, the beam turning over): Disable() at most 5.3 ms down and 6.9 ms up a session (98 and 85
    KB/s); the 68000 three times slower, 4.6 and 7.8 ms (51 and 39 KB/s). The build's no-ROM check caught a 32-bit
    divide in the first version of the cost scaling (shifts now).
- Bench of da7d6a18 (driver 98e6470f): idle sessions at most 7.5 ms (the clock fix works), but under load 21.6 ms
  (UPs 12.5, DOWNs 8.2 ms) and 314 late refusals. Under load a full DOWN measured 7.3 ms to read (the idle 1.9 ms was
  only the starting estimate: no full frames at idle). A DOWN is whole at the adapter when the session takes it (its
  POLL carries all of it), so that is the 68000 copying from chip RAM plus a handshake per overlay piece. One DOWN
  could not fit a short session, and the UP loop took DOWNs while the link said BUSY. Now:
  - A DOWN is read piece by piece. A piece starts only if its measured cost fits the session's budget; else the read
    stops (RNC_PARTIAL) and goes on in the next session from that piece.
  - The adapter holds a DOWN a session didn't finish (never asked for, or read in part) for up to RN_HOLD_US (100 ms),
    with its POLL's answer and any UP held with it, instead of refusing it. The next DOWNPOLL gets it back at its piece.
    Past that it is refused (romnet_idle), as before.
  - The knock's 2 ms wait sleeps on timer.device (a second request) instead of spinning; the follow-on turn comes 1 ms
    after a turn with work left (4 before).
  - Model at the A500+'s pace (the 68000 4x the cycle counts): sessions at most 7.1 ms, 29 KB/s down, no late and no
    no-session refusals. At the cycle counts' pace: 90 KB/s down and 110 up, sessions at most 6.9 ms.
- Bench of 5fcdd0a5 (driver 4595cedf): holding works (late refusals 0, refused 42 against 332), but 10 KB/s.
  - The driver had fallen back to the knock's wait under Disable(). It inferred an older adapter from three failed
    opens, and opens can fail for other reasons (the adapter still going through the OS's reads when the first unlock
    word comes). The opening then cost 4.2 ms. Now the adapter says it (RN_ST_OPEN_KT at OPEN), the driver waits with
    interrupts on only once it has heard that, never on a guess, and it waits ~128 us after Disable() before the unlock.
  - The busy period collapsed: BeginIO's CMD_WRITE still set `busy = 1` (the old boolean), so since busy counts VBLs
    each write cut it to one VBL (1320 gaps of 25-110 ms). Now a write raises it to the whole period, and INFO counts
    the busy -> idle transitions.
  - "fired" under-counts: a timer that completes during a VBL's turn is cleared at the re-arm without being counted.
  - The 11 "check" refusals: the link's CRC (3 link errors) or a partial DOWN in a session that ended by a stray or
    silence; to tell apart if they persist.
  - Model at the A500+'s measured timings (an UP frame 2560 us, a DOWN piece 1024 us, the knock out of Disable()):
    56 KB/s down and 96 KB/s up, sessions at most 7.9 and 9.0 ms. The bench's rate below that is then what the 68000
    has left for Roadshow and Transfer, which the model doesn't run.
- Bench of 0e3dc54f (driver d8a87c91): the knock's wait with interrupts on (OPEN_KT works), only 8 busy -> idle
  transitions (the busy fix works), refusals 26, 11 KB/s; but a session of 14.9 ms (UPs 7.0 + DOWNs 6.7 ms).
  - The budget is now the session's, across its phases: the UP loop takes no DOWN while BUSY once it is spent, the DOWN
    phase does nothing once it is spent, and every DOWN piece, the first too, starts only if it fits (else the read
    stops there and the adapter holds it at that piece).
  - Instruments for the CPU question (INFO 16-19, `rom xfer stats`): the driver's wake latency (from the first signal,
    or the follow-on's due time, to the turn: beam lines, longest and average) and an idle task at priority -127
    counting loops a frame, now and at their most (the idle share is the ratio). If the 68000 is saturated during a
    copy, this shows it; PaulaNET's ~47 KB/s on this machine says TCP and Transfer fit.
  - The "check" refusals are split: the link's CRC, the Amiga's check (DOWNBAD), and a read cut by a session that
    ended without a LOCK.
  - The web card no longer says "An adapter isn't answering properly" while an adapter takes staged firmware ("updating
    NN%": its update, not a fault).
  - Model at the A500+'s measured timings: 56 KB/s down (sessions at most 6.8 ms), 97 up (9.0 ms).
- Bench of 945b55d8 (driver 9fdd5450): the Workbench crashed at boot when User-Startup's AddNetInterface opened the
  driver, "Software Failure 8000 0003" (address error), and hung at the next boot; recovered with Boot With No
  Startup-Sequence and the previous driver. Cause: 945b55d8's instruments multiplied and divided 32-bit numbers outside
  any session (frames x 312 in the VBL server, the averages). libnix does that through utility.library, which nothing
  opens in a -nostartfiles device: a jump through an unset library base. The build's ROM check covered only code a
  session runs. Now:
  - The device has no 32-bit multiply or divide anywhere: lines are counted by adding 312 a VBL, and INFO carries raw
    sums for the main board to divide.
  - build.sh fails if the linked romnet.device contains libnix's arithmetic (__mulsi3, __udivsi3, __umodsi3, ...) or
    UtilityBase, or if the driver's sources have a packed structure; it builds with -Wcast-align. Checked against
    945b55d8's sources: the build fails on them (__umodsi3, __udivsi3).
  - INFO is self-describing: the driver says its word count first, the adapter takes an older driver's 16 words too
    (recognised by its build id), and any SAY ends an INFO in progress, so a mismatch never wedges a session.
  - Not run in an emulator: vamos runs DOS programs, not devices with tasks and interrupts. A safe first start of a new
    driver: copy it as DEVS:Networks/romnet.device with romnet0 started by hand (AddNetInterface in a Shell), not from
    S:User-Startup, until it has run once.
- Bench of 7751ee62 (driver 9d847024, started by hand: no crash): 11 KB/s; the 68000 0% idle; wake latency up to
  218 ms; sessions ~1437 x 4.1 ms with interrupts off for ~784 frames (0.5 a session); an UP phase of 10.2 ms. Now:
  - No waiting with interrupts off: a DOWN the main board says is coming (DOWNSOON) ends the asking at once, and it
    crosses the link during the next turn's knock wait (interrupts on). UPWAIT in the driver's sessions is one look
    (does a DOWN come?): the adapter keeps an UP past the LOCK for the main board's next POLL, which takes it session
    or not; the link's other commands answer BUSY meanwhile, and romnet_idle drops it past RN_HOLD_US.
  - Fewer empty sessions: while busy, VBL turns are every frame only while turns move frames (else every fourth); a
    turn that sent UPs is followed 1 ms later (their replies). A later UP in a session must fit twice its average
    cost, and none starts past the hard end less the close.
  - INFO 21-22: lines with a session open and bytes moved; `rom xfer stats` says us with interrupts off per KB, and
    the share of the 68000 that is at 47 KB/s.
  - Model at the A500+'s measured timings: down 81 KB/s and up 90 KB/s; sessions at most 3.7 / 3.1 ms; 6.6 ms of
    interrupts off per KB down (30% of the 68000 at 47 KB/s; 11.8 ms, 55%, before). A gateway ping 8 ms.
  - Not done: a "DOWN waiting" flag the driver reads with one ROM read and no session. It would live in the overlay's
    padding, which Kickstart's ROM checksum covers: set during a reset, the boot's checksum would fail. The adapter
    would have to restore the word on the reset's first reads, which it doesn't watch for outside a session yet.
- Bench of 634a5cda: still 12 KB/s. Root-cause analysis before any further change (no fix to the rate in this round):
  - **TCP loss is ruled out by the bench's own numbers.** lwIP sets ssthresh = max(min(cwnd, window) / 2, 2 MSS) at a
    loss or RTO, and above ssthresh grows cwnd by one MSS per cwnd of bytes acked. From ssthresh 1072 to the bench's
    cwnd 15008 takes ~200 KB acked with no loss between: the whole file. So there was one RTO-class event, while cwnd
    was at most 2144 (the connection's SYN, where lwIP's cwnd is 1 MSS, or the file's first segments), and none after.
    That is at most one RTO, 1.5-3 s, not 12 s. The 1500 ms rto is lwIP's floor here (RTT under one 500 ms tick).
  - **The counted events lose no segment.** The 14 "no session" refusals, the 3 sessions ended without a LOCK and the
    9 link errors all leave the DOWN with the main board (net_echo.c resends it; the driver drops a duplicate by its
    sequence number), costing a session's time. An UP dropped at a session's end is an ACK lost (cumulative: harmless).
    lwIP's "7 dropped" counts segments *into* lwIP, for any connection (TLS's too) that went nowhere, never one sent to
    the Amiga (now split: bad checksum, no connection).
  - **"97% idle" and the missing "us per KB" line describe the idle after the copy, not the copy.** INFO's figures were
    the last 16 turns before `rom xfer stats`; that window moved 0 bytes (hence no per-KB line). So "not CPU-bound"
    doesn't follow. Now INFO 17-22 come from the last 16 turns that moved 1 KB or more.
  - **The DOWN phase of 8.6 ms:** one wait for a DOWN's next piece ran its full 50 ticks (3.2 ms) after the budget's
    86 (136 ticks from the opening is the most a DOWN phase can reach). The next piece normally comes within
    microseconds of its NEXT. That wait now ends with the budget (8 ticks at least), and the driver counts waits that run
    out (INFO 25).
  - **The model with TCP in the loop** (sim/test/test_romnet.c, t_tcp_transfer_model) runs the path as before (the
    adapter's code, net_echo, the link's timing, rnc_turn at the A500+'s measured costs, the driver's turn pace).
    Around it: lwIP 2.2's sender as its sources do it (slow start, congestion avoidance, dup ACKs, fast retransmit,
    the RTO on the 500 ms timer), amiga_tcp's 4 x 1460-byte cap, Transfer's engine on the board (HTTPS 300 ms a 16 KB
    chunk with prefetch, the 20 ms sleep), the router's 16-deep ring, and a BSD receiver (Roadshow). The 68000 is shared:
    Roadshow 2 ms a segment and Transfer's time a KB, in what the driver's sessions leave. The board's new TCP watch runs
    beside it and agrees with the model's TCP counts.
    - Link and TCP alone: 50 KB/s, bounded by HTTPS (13 x 300 ms). With ssthresh 1072 from the start: the same, and
      cwnd ends at 15008, the bench's figure.
    - Losses: even one segment in 12 lost costs only fast retransmits (31 KB/s), and leaves cwnd ~2300 after the file,
      not the bench's 15008.
    - **The bench reproduced:** 13 KB/s (14.7 s), 832 sessions with 0.7 frames each, no retransmissions, cwnd 15008,
      ssthresh 1072, rto 1500, needs the Amiga to spend ~60 ms per KB outside the driver (Transfer and Roadshow). The
      68000 is then 2% idle, and the Amiga's window falls to ~650 bytes, holding the board back 9 of the 14.7 s.
      Transfer at 10/20/30/40/50/60 ms a KB: 44/30/23/19/16/13 KB/s.
    - That figure fits what was known before romnet. Transfer over PaulaNET on an A500 to RAM: got 13-14 KB/s, where
      ftp over the same link got 47.5 KB/s; a chip-only A600 got 6.5 KB/s. Transfer's CRC-32 loop compiles (-Os) to 108
      cycles a byte: 15.6 ms a KB at 7.09 MHz, 19-34 ms on chip RAM at the 1.2-2.2x measured for the driver's loops.
      Its recv and Write copies and Roadshow's own work come on top.
  - New counters, so the next bench settles it:
    - `rom xfer stats`, for each file to the Amiga (tcp_watch.c in the router; the lwIP lock held): segments and
      retransmissions; RTOs (spurious: the Amiga had the data; tail: the last segments lost) and the ms waited for
      them; fast retransmits; dup ACKs; segments lost to a full ring; time with nothing in flight; the longest wait for
      an ACK; RTT; and the Amiga's smallest window with the time it held the board back. Also in the log at each file's
      end.
    - The driver (romnet.device 7e41fa0c, INFO 28 words; the adapter and the main board read 28): datagrams the stack
      refused (CopyToBuff failed: lost after the board was told they came), writes that failed, DOWN piece waits that
      ran out, and the idle share and CPU per KB during the copy. The adapter, main board and driver go together (the
      STATS layout grew by 8 bytes).
  - **The model's predictions for that bench:** no retransmissions, no RTO, no dup ACKs, nothing lost to the ring;
    the Amiga's window down to well under 2 KB and holding the board back most of the file; the 68000 under ~5% idle
    during the copy. If instead the watch shows RTOs, their kind (spurious or tail) says which way the loss went.
  - **The fix this points to is on the Amiga, not in romnet:** the 68000's time per KB in Transfer (and Roadshow). Two
    cheap checks first, with no code: ftp the same 200 KB over romnet0 to RAM: (Roadshow alone, no CRC: the model
    puts that near the link's rate, far above 12 KB/s), and the same file over PaulaNET (13-14 KB/s before, if the
    68000 bounds both). Then, by the model, each 10 ms a KB taken out of Transfer is worth +3-7 KB/s at this level
    (60 -> 50 -> 40 ms a KB: 13 -> 16 -> 19 KB/s). The candidate is the CRC-32's byte loop, which a 68000 assembly loop
    brings from 108 to about 84 cycles a byte (the 24-cycle shift stays): ~5 ms a KB on chip RAM, ~1.5 KB/s. TCP
    tuning, the send cap and the RTO would gain nothing: the model has none of them binding.
- 2026-11-30, the network driver disk for both boards (9ac6cd83, deployed with 70ae3bcb) on the owner's A500+ (KS 3.1):
  - Production incident first, fixed by the coordinator: the merge of 3adde55e pinned driver disk 0256185b without
    uploading it, so /api/paulanet-disk answered 503 and floppies in Network mode sat at "Driver disk: loading" with DF1
    empty. 9ac6cd83 was uploaded (stored, read back) and deployed; /api/paulanet-disk is 200 again and the owner's
    floppy shows "Driver disk: in DF1". Guard since: the poll and /api/paulanet-disk name the newest driver disk the
    store holds when the pinned one isn't there (driver-disk-store.ts, logged), and `pnpm build` fails a Vercel
    production build whose pinned disk isn't stored (scripts/paulanet-disk-check.ts; `pnpm paulanet-disk:check` by hand).
  - `Execute PaulaNET:Install` found both boards: "NetProbe: DF1 holds PaulaNET: (a WiFi floppy board in Network mode)",
    "NetProbe: a wifirom answered". It wrote DEVS:NetInterfaces/romnet0, added `AddNetInterface eth0` to S:User-Startup
    and found romnet0's line there already. The three eth0 lines it printed are the existing-eth0 branch: the owner's
    eth0 (45 bytes, from before) was left as it is, unread; the lines say what PaulaNET needs if it were another
    driver's. `AddNetInterface eth0` then came up ("eth0: up, address 172.16.10.200 (DHCP)").
  - One `list DF1: ALL` hit "No disk present" while DF1's disk was still loading (the board empties DF1 before a load).
  - Both boards trusted by Transfer 2.15: NET: shows the WiFi floppy "online · Transfer running · browsable · key 2143"
    and Transfer says "Board connected (key 2143)"; the wifirom (BF59), trusted earlier, stays trusted. The both-boards
    setup is partly verified: Install's detection, both trusted, both browsable. Still to bench: both interfaces up from
    S:User-Startup after a reboot, a send through the serving board, an upload landing once.
  - PaulaNET for comparison: the same queued 200 KB file to the WiFi floppy, Transfer "done, 7 KB/s" (to SYS:Downloads
    on the hard drive), against romnet's 11-12 KB/s (to Ram Disk). Not quite like for like (hard drive against RAM:),
    but romnet is already the faster link for Transfer here: the Amiga's 68000 bounds both.
- 2026-11-30, both boards on one Amiga, verified on hardware (owner's A500+ after a plain reboot; main board and adapter
  from the b76a82c7 line, romnet.device 7e41fa0c and Transfer 2.15 from the network driver disk 9ac6cd83):
  - Both interfaces up from S:User-Startup with no manual step. ShowNetStatus: "Local host address = 10.42.0.2 (on
    interface 'romnet0')", "Default gateway address = 172.16.10.1", "Domain name system servers = 172.16.10.1": eth0's
    DHCP owns the route and the name server, romnet0 is point-to-point only. romnet's sessions run (the counter rises).
  - An upload: `Transfer SEND SYS:Downloads/romnet-hello.txt` went through the wifirom ("Board connected (key BF59)",
    "romnet-hello.txt 1 KB to web: done"); STASH: has romnet-hello.txt (59 B) exactly once.
  - Linked boards: the wifirom's card says "Same Amiga as: wififloppy" and "Files go through: the faster link (this
    board)". NET: shows one row, "wifirom · online · Transfer running · browsable · key BF59 · wififloppy standing by";
    the Send box says "To wifirom"; a send (linked-test.txt, 1 KB) arrived.
  - Both boards stay trusted across reboots (keys 2143 and BF59).
  - Not benched yet: "prefer the floppy" making them swap, and the wifirom off with the floppy serving.
- 2026-11-30, option (c) built: romnet's file channel (the spec's "Option (c)"). Transfer's protocol over a byte
  stream in romnet frames, no TCP/IP on the Amiga, the board checking each file's CRC-32 so Transfer 2.16 skips its
  own. The model, on the same link and A500+ costs that give TCP 12-13 KB/s: a 200 KB file at 50 KB/s (HTTPS-bound),
  47 UPs; 69 KB/s with no HTTPS limit. The model's main board is still the uncalibrated one: `rom xfer stats` now
  prints the POLL rate and turnaround for that. The safe bench:
  1. Flash the main board (this branch; the adapter is unchanged). `rom xfer stats` shows "file channel: no listener
     heard" until step 3.
  2. On the Amiga, before rebooting, take romnet0 out of the boot (comment out `AddNetInterface
     DEVS:NetInterfaces/romnet0` in S:User-Startup with a `;`). Then copy the new romnet.device to DEVS:Networks (keep
     the old one as romnet.device.old) and Transfer 2.16 to SYS:Tools and C:. Reboot.
  3. By hand: `AddNetInterface DEVS:NetInterfaces/romnet0`, then start Transfer. Its window or Shell says "Listening on
     port 6800 and on romnet"; within ~10 s `rom xfer stats` says "a listener (Transfer 2.16) heard".
  4. Send the 200 KB file to the wifirom (to RAM:). `rom xfer stats`: "Transfer reached over it", the file's KB/s, the
     channel's frames. The file's tcp line shows 0 segments (no TCP for it). Check the file against the original.
  5. Then an upload (Transfer SEND) and a NET: browse and write over it, and the same with Transfer 2.15 (TCP, as
     before).
  6. If all is well, put the User-Startup line back. If the Amiga crashes at step 3, reboot: romnet0 isn't started at
     boot, and romnet.device.old goes back.
- Bench of c71534f7, step 1: a deadlock. The main board restarted (`rom net` off at boot) while the Amiga ran romnet0.
  Every link command answered BUSY for good, `rom net on` too: the adapter held each of the driver's UPs past its LOCK
  for a POLL, answering the rest BUSY, and with the router off no POLL came; a new UP every ~100 ms kept it so.
  Recovered by a keyboard reset. Fixed on both sides:
  - The adapter answers any command with an UP held: it lets the UP go (counted dropped; an ACK, or the file channel's
    frame, both sent again), BUSY only for a session's ms. NET STATS likewise.
  - The main board keeps `rom net on|off` across restarts (a flash sector of its own, the seventh from the top) and turns
    the router on again by itself as soon as the adapter answers (tried every 2 s). An adapter still on the old firmware
    and BUSY is drained first (a NET POLL takes the UP), then HELLO goes through; `rom net on` by hand does the same.
  - Host: the adapter with the router off and the driver sending UPs (every command answered, NET STATS, then the router
    on); the console against an adapter BUSY until a POLL (net on gets through; the saved setting turns it on at the idle
    pass after a "restart").
- Bench of 6af5bcd8 (adapter still b76a82c7, the Amiga sending UPs): the main board's console silent, the card saying
  the adapter wasn't answering. 6af5bcd8 carries new adapter firmware (the fix), so core0 began staging it; it holds the
  link for the whole upload, and the old adapter answered every frame BUSY (an UP held, the router off, no POLL). Core1's
  console waited on the link for ever. (The 7th flash sector is free on this board: the partitions end at 8224 KB of 16
  MB; the stores are the 1st-6th and the 8th from the top.) Now:
  - Every exchange (adapter_link.c) that gets BUSY drains once: a NET POLL takes the held UP and a second lets it go
    (dropped), then the command goes again (link_call_drained). The watch, the update, HELLO and the console get through
    an old adapter in that state. The drain's two POLLs are checked byte for byte against the adapter's code
    (test_romnet).
  - The console's core waits for the link at most 1 s, then says "link in use" (LINK_E_BUSY_LOCAL) instead of going
    silent while core0 holds it.
- Benches of 6af5bcd8 and 939892eb: the USB console dead from boot (not a byte, the log lines neither), the rest of the
  board working. Cause: net_setting.c read its sector at XIP_BASE + offset. From a partitioned (A/B) boot XIP_BASE is
  the running partition, and the top of flash past it faults (key_store.c's note), so core1, which runs the console and
  drains the log, hard-faulted at its first idle pass. Now it reads at XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE as the other
  stores do, once (then kept in RAM). The host tests' `make` greps the main board's and the floppy's sources for
  `XIP_BASE +` and fails on one (it catches 939892eb's line).
- Option (c) on the A500+ (main board 4777d13b, adapter b76a82c7, driver ad29bcdc, Transfer 2.16): the stream works
  (tcp 0 segments for the file), 11 KB/s, and it stopped after 63 KB. With the WiFi floppy (1.25.0, no stand-back)
  holding Transfer over eth0, the wifirom stood by until eth0 was taken down.
  - The stall: the Amiga acknowledges only with its window's updates, and one was lost (an UP dropped after its UPOK:
    the old adapter's hold, and the main board's new drain takes held UPs). The board's window was closed, the Amiga
    thought it had said its edge, so both waited. Now a sender with a closed window, or everything out
    unacknowledged, and nothing heard for a while sends RN_STR_PROBE, and the receiver answers with its edge (board: every
    1 s; Amiga: 25 VBLs). Host: every window update lost for a while, 100 KB through. Driver 8f607622, driver disk
    1aeee93d (cb016905 the previous). "No listener heard" during a file was only the stats: LISTEN is said while
    unconnected; it now reads "connected".
  - The ceiling on a stock 7 MHz 68000 (A500+, Kickstart 3.1 40.63, chip RAM only), from the measured costs:
    - The overlay on 40.63 is 78 words (Kickstart's padding: 2.04 has 256): a DOWN piece is 75 words, 150 bytes.
      Measured 1024 us a piece: 6.8 us a byte, ~7 ms a KB, just reading the ROM window (the 68000 summing each word,
      its writes into chip RAM slowed by the display's DMA). A 576-byte frame is four pieces, each with a NEXT and a
      status poll.
    - The bench's sessions cost 22 ms a KB with interrupts off: ~7 reading, ~3 unpacking words into bytes (rnc_down's
      byte loop, in the session), the rest the per-piece and per-frame handshakes and each session's ~1.1 ms opening
      and closing, spread over few frames.
    - Outside the sessions the channel copies byte by byte twice more (the frame into the stream's buffer, the buffer
      into Transfer's read), ~3 ms a KB each; Transfer's Write to RAM: ~2-3 ms a KB.
    - So ~35-40 ms a KB now: ~25-30 KB/s at 100% of the 68000, ~20 with Workbench and Transfer's window running. The
      bench's 11 KB/s (the 68000 0% idle) is the rest: waits inside sessions (DOWNPOLL, piece status), and the stall.
    - What would move it:
      1. No byte loops: frames copied as words straight into the stream's buffer, CopyMem (outside a session) into
         Transfer's buffer: ~-8 ms a KB.
      2. Reading the window with a tighter loop: the sum taken in a second pass, or movem.l from the window: the read
         itself is ~1 us a word at the bus's pace against the measured ~14: up to ~-5 ms a KB.
      3. More data a session: a DOWN taken whole when the budget allows, the next one's pieces asked for without a
         DOWNPOLL round trip.
      4. A bigger overlay: not ours (the Kickstart's padding).
      5. A faster CPU card: the copy becomes bus-bound (~0.5 ms a KB), and the link (~100 KB/s raw) and HTTPS (~50 KB/s)
         bound it instead.
      - With 1-3: ~15 ms a KB, i.e. ~40-45 KB/s of CPU and HTTPS's ~50 the ceiling; realistic ~30-35 KB/s on a stock
        A500 while Workbench runs. Without them the channel stays near TCP's rate, as the bench shows.
- Optimisations 1-3 for the file channel (owner's go), driver 1d0a6c7d, driver disk 586e51c0 (1aeee93d the previous):
  1. No byte loops: a DOWN's data goes straight into the caller's buffer as 16-bit words (the 68000's byte order is the
     frame's: no unpacking pass), a partial read's part kept in rn_client's w between sessions. The file channel copies
     with memcpy (exec's CopyMem, outside the sessions) instead of byte loops. The device builds with
     -fno-tree-loop-distribute-patterns, so the compiler can't turn a loop into a library call inside a session (the
     session check stays green).
  2. The DOWN loop (rn_copy68k.h): ten words per movem.l read and write, the sum from the registers. Checked on a 68000
     under vamos against the C reference (602 lengths and alignments, test/copytest.sh) and under a memory trace (no odd
     access).
  3. More data a session: in a budgeted session, a DOWN the main board says is coming is waited for briefly (DOWNPOLL
     again, up to ~5 times) while a whole DOWN still fits the budget, instead of ending the session.
  - INFO 28-33 (RN_INFO_WORDS and RN_INFO_MAX 34: the adapter's STATS grew by 12 bytes, the adapter and main board go
    together) and `rom xfer stats` print, per KB in the last data window: the sessions' time split into reading the
    window, DOWNPOLL and the wait for a DOWN said coming, placing partial frames, and the rest (opening, closing, UPs,
    handshakes); the file channel's copies outside the sessions; the pieces (and bytes each) and the sessions.
  - Expected per KB (estimates for the bench to confirm with the breakdown):
    - Reading: ~7 -> ~5 ms (the loop's instruction fetches from chip RAM cut ~1.3x; the per-word sum stays).
    - Unpacking: ~3 -> 0.
    - The file channel's copies: ~6 -> ~1.
    - Handshakes and the sessions' overhead: down by the frames a session now takes after a "soon".
    - So ~35-40 -> ~20 ms a KB in all: ~50 KB/s of CPU, HTTPS's ~50 the other bound; ~30 KB/s expected on the A500+
      with Workbench and Transfer's window.
- Bench of 731bba27's breakdown, then driver ef107b7a (driver disk 4a86541d, 586e51c0 the previous), owner's A500+:
  - The 36 ms/KB "session overhead" was one window's: the copy's tail (16 sessions, 1.3 KB). Diffed over a whole 200 KB
    copy the sessions cost ~10-12 ms/KB with interrupts off and took ~0.55 frames each: the next DOWN was still on the
    link when the driver's ~0.6 ms of DOWNSOON looks gave up, and a new session for it costs ~3 ms (wake, knock, open).
    INFO 17-22 and 28-33 are now summed over the transfer (every 16-turn window that moved 1 KB or more since the driver
    last went idle), not its last window.
  - A DOWN said coming is waited for up to 2 ms (RN_SOON_TICKS) in a budgeted session: 0.84 frames a session; the
    200 KB file over the file channel in 8.6 s, 23 KB/s (20 before), 0 TCP; sessions 12.3 ms/KB, copies 2.0 ms/KB, the
    68000 2% idle: the rest is Transfer, RAM:, Workbench (wake latency ~4 ms).
  - Two stalls found on the way, both in code before this change:
    - A full receive queue with nothing to send ended the turn without a session but kept `more`: the follow-on timer
      fired ~400 times a second, the 68000 0% idle, keys dropped (fixed: no follow-on then).
    - romnet0 not configured (DEVS:NetInterfaces/romnet0.off) and Transfer alone on unit 1: the board's datagrams for
      10.42.0.2 had no reader, filled the 8-slot queue, and no session opened for 26 minutes, the file channel stalled
      with them. Fixed as a NIC does: with no opener on unit 0 datagrams are dropped on arrival, and a full queue drops
      its oldest half (counted: `rom xfer stats` "datagrams dropped").
  - With romnet0 up at boot too: ping 10.42.0.1 7/7, 54-93 ms. The board reached Transfer over TCP first (romnet IP)
    and kept it: 200 KB in 23.6 s, 8 KB/s, RTT 529 ms. The same with 1d0a6c7d: 24.1 s, 8 KB/s, RTT 530 ms: no change
    from this driver; the 68000 bounds TCP here (Transfer 2.16 checks CRCs itself on TCP). Open: when both reach
    Transfer, the board should prefer the file channel (23 KB/s) over TCP (8).
- Main board: Transfer moved to the file channel when both reach it (rom_stream.c rs_move_to_stream). On TCP (rx c)
  while a listener is heard, the engine stands by (as_set_standby: it lets go only once no file moves), and the next
  connect takes the stream; at most once a minute (RS_MOVE_MS). The server's standby is reported as before (the move
  isn't). Also: rs_listener said no in the millisecond a LISTEN came on an even ms (heard_ms = now | 1, unsigned
  difference wrapped); signed now. Host: test_stream_e2e step 4; all main-board tests.
  - Bench 2026-12-01 (main board 7c651a37, driver ef107b7a, romnet0 and eth0 up at boot, eth0 then taken down): the
    board took Transfer over the stream ("Transfer reached over it", rx c); the 200 KB file in 8.6 s, 23 KB/s, 0 TCP
    segments. After a main board restart: rx u for ~40 s (no listener heard yet), then the stream again on its own.
    Neither run connected over TCP first, so the move itself (TCP -> stream) is checked on the host only so far.

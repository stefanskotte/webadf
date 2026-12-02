# One board for WiFiFloppy and wifirom (combined firmware), design

Date: 2026-12-02. Issue: webadf#22. Status: operator asked for it ("merge it please", 2026-12-02); rulings below are
mine where the operator gave none, made reversible and listed under **Rulings**.

## Goal

One RP2350B does what the WiFiFloppy and the wifirom main board do today, at the same time, with nothing lost:
the floppy (DF0/DF1, PaulaNET, Transfer, quick boot, original drive, OLED, NFC, OTA) and the ROM host (two adapter
ports, ROM jobs, boot-menu fetches and pages, adapter firmware updates, romnet with its router and Transfer, OTA).
The ROM adapters stay separate boards in the Kickstart socket(s), on FFC, exactly as now.

This spec is the firmware and web half. The rev D PCB (rev C plus both FFC ports and the Amiga reset line) is its own
piece of work and follows the bench.

## Operator's statements this rests on

- 2026-12-02: one board; "I dont want anything to stall, so can everything run at the same time?" (answer: the Amiga's
  timing paths share nothing; rare flash writes wait for an idle drive; Wi-Fi bandwidth is shared, never stopped).
- 2026-12-02: "we need two ffc connectors from wifirom connected up to the rev d board": both ports, A and B.
- Stage 2 bench: the rev B WiFiFloppy (PIM726) with one adapter wired to spare module pins.

## Measured (stage 1, 2026-12-02, both firmwares built from master 131844e0)

- Floppy cores: core0 the floppy (timing), core1 the network. The ROM host runs on core1.
- Floppy SRAM: heap 67,416 B; bench heap low-water 20,480-24,576 B against a 20,480 floor. ~4 KB to spare.
- ROM-only SRAM in wifirom_main: 92,644 B. ROM-only PSRAM: 2,808,345 B (2 MB of it the OTA stage, which is shared).
- Floppy PSRAM: 7,962,324 of 8,388,608 B on the PIM726 (426 KB free). Rev C/D: 16 MB.
- ROM-only flash: 224,629 B (143 KB is the adapter image). The A/B slots are 4 MB.
- PIO: unaffected (the link is hardware SPI with a software chip select).

## Design

### 1. Firmware: one build of the floppy firmware with the ROM host in it

- CMake option `WF_ROM_HOST` (default OFF) in `wifi-floppy/firmware/CMakeLists.txt`. ON builds the same targets
  (`wifi_floppy`, `wifi_floppy_install`) plus the ROM host sources, compiled in place from
  `wifi-rom/firmware/mainboard/src` and `wifi-rom/firmware/romnet` (never copied), and the adapter image
  (the mainboard's ExternalProject + `gen_adapter_fw.cmake`, reused). OFF builds exactly today's floppy firmware.
- The ROM board's network-side logic now lives in `net_main.c` mixed with its own radio/portal/pairing flow. It is split:
  - `rom_host.c/.h` (new, in mainboard/src): everything ROM-specific that runs between and during polls: the adapter
    watch, jobs, boot-menu fetch and pages, adapter firmware updates, the `rom` status object, romnet Transfer's tick,
    early HELLO at boot. Driven through a small interface: `rom_host_init(env)`, `rom_host_boot_hello()`,
    `rom_host_between_polls(ctx) -> owe_status`, `rom_host_hold_hook() -> end hold`, `rom_host_status_json()`,
    `rom_host_poll_params()`, `rom_host_take_body(json)` (the poll body's `romJob`), `rom_host_run_job()`.
  - `net_main.c` keeps the main board's own flow and calls `rom_host_*`. The standalone ROM main board firmware
    must behave exactly as before (its host tests pass; bench smoke on the main board is listed below).
  - The floppy's core1 loop calls the same `rom_host_*` at the same points, under `#if WF_ROM_HOST`.
- `rom_client.c`'s poll and status requests are NOT used on the combined board: the floppy's `device_client` makes the
  one poll and the one status report, adding the ROM fields (`romAck`, `romBoot`, the `rom` object). `rom_client`'s
  other requests (ROM download by sha/ref, library page, rom-upload, firmware download for the adapters' image is
  in flash) are used as they are, on the floppy's transport.

### 2. Pins: a board table with link ports

`board_t` gains `link_ports` (0, 1 or 2) and per port: spi block, RUN, SWDIO, SWCLK, READY, MISO, nCS, SCK, MOSI,
VSENSE (ADC GPIO or -1), and board-wide Amiga /RST out and in (-1 when absent). `adapter_link.c` takes its pin
table from the board instead of its `PORTS[]` constant (the main board's table becomes its board entry, unchanged).

- Rev B trial (PIM726, `BOARD_PIM726_ROMTRIAL`, chosen by the WF_ROM_HOST build): port A only, on the module's spare
  edge pins: RUN GP14, SWDIO GP15, SWCLK GP16, READY GP17, nCS GP20, SCK GP26 (SPI1), MOSI GP27 (SPI1 TX), MISO GP28
  (SPI1 RX). The PIM726 ties GP26/27/28 to GP40/41/42 through 1k: GP40-42 stay Hi-Z, no pulls. No VSENSE (the port
  counts as powered when HELLO answers), no Amiga /RST (restarts use the adapter's software trap, which needs none).
  Port B is "not fitted" in status and on the card. Before wiring, the rev B netlist is checked for those pins.
- Rev D: both ports, VSENSE A/B on ADC GPIOs, /RST out and in. Pins chosen with the rev D layout.
- Rev D, as built (2026-12-02, branch feat/combo-revd): one build per board, `-DWF_BOARD=pim726|revd` (default pim726,
  WF_ROM_HOST builds only); both link tables in `src/rom_combo.c`, rev D's from the rev D layout (feat/rev-d 5e578332,
  `verify_pins.py` ROMLINK and the README's pin map, which it must match): port A SPI0 MISO 32, SCK 34, MOSI 35, nCS 36,
  READY 33, RUN 28, SWDIO 30, SWCLK 31; port B SPI1 MISO 40, SCK 42, MOSI 43, nCS 44, READY 41, RUN 37, SWDIO 38,
  SWCLK 39; VSENSE_A 45, VSENSE_B 46; RST_SENSE 26, RST_DRV 27. At boot `combo_board_check`: a rev D image needs 16 MB
  PSRAM (SDK size detection; smaller: halt, a trial reverts) and rev D's strap (RUN_B GP37's 10k pull-up reads high
  against the RP2350's pull-down; GP30-39 are unreached on the PIM726 and rev C; RUN_A GP28 is not used, being the
  trial's own MISO on the PIM726, which a fitted adapter may hold high); a trial image refuses to drive its pins where
  the strap reads (its GP27 is rev D's RST_DRV). On a mismatch
  the ROM link stays off; an OTA trial halts so it reverts. Both combined images make sure of the flash's QE bit before PSRAM (read SR2, write only if 0; the W25Q128JV-IQ
  ships QE=1 per its datasheet Rev M section 7.1.4, -IM/-JM and second sources QE=0). Rev D reads U8 IO2 (floppy +5V) at power-on, and rescues adapters over SWD (`mainboard/src/adapter_rescue.h`).
  A rescue (the web's `rescue` job, or the automatic blank check) is a run in the ROM host's one slot like any job: a
  step machine whose every step is bounded (at most 1 KB of SWD writes or reads, one ROM-table lookup, or one look at a
  boot ROM flash call under way; the longest step in the host test is 14,310 SWD clock cycles, ~15 ms), so the
  floppy's network side runs between steps. While it holds a port, the watch and romnet's pump leave that port alone;
  the safety gates are unchanged (5 V present, checked before every step; blank check for the automatic one; nothing at
  or above 0xFC000; read back; RUN pulse; once per power-on).

### 3. Memory

- SRAM growth budget: at most 4 KB of static SRAM over today's floppy; heap low-water must stay at or above 20,480 B
  on the bench with TLS held. Every ROM buffer that the stage 1 list shows (rom_client body/obj, the job, json and
  `rom` object buffers, rom_jobs and console blobs, the NAT table, link stream buffers) moves to
  `__uninitialized_psram`. None of them is in a timing path.
- The rom console is not built in (`rom ...` bench commands stay on the main board firmware); its 14.9 KB and
  the 8 KB console stack go.
- PSRAM: the OTA stage is one buffer, the floppy's. The ROM image buffer (512 KB: an add or a fetch) borrows that stage
  under the quick boot rule (`g_qbx`-style ownership: only while the updater is idle or failed; an update waiting for
  it takes it back within the existing cap). A ROM job that finds it busy waits and says so in its job row. romnet's
  rings (187 KB) and the moved SRAM buffers (~90 KB) are their own PSRAM. Total on the PIM726: ~280 KB of the 426 KB
  free. Rev D (16 MB): the ROM image gets its own buffer, no borrowing (`s_rom_image`, 1 MB + the WROM header, for
  webadf#17; rom_jobs takes ROM_WROM_MAX of it until then); the run lends it for its length and the update stage is
  never touched (the floppy's `image`/`image_done` are not called).

### 4. Never stall the floppy

- core0 (floppy) is untouched: no ROM code runs there, no new IRQ there.
- Flash writes from the ROM side: only the network setting (`rom net on|off`) and the board OTA; both already go
  through the floppy's idle-drive rule (`flash_safe_execute` on core1 with core0 parked only while the drive is idle).
  ROM images never touch the board's flash (they live on the adapters).
- The link is SPI with DMA on core1, polled between polls and inside the poll hold hook, as on the main board.

### 5. Network: one stack, both Amiga paths

- lwIP hooks: one hook file when both are built (`combo_lwip_hooks.h`): PaulaNET's DHCP client-id and TCP ooseq hooks
  and romnet's IP4 input hook. They don't overlap.
- Transfer: two engines (amiga_send is instance-based): the floppy's PaulaNET one and romnet's. They serve one Amiga,
  so one stands by, as two linked boards do today: romnet serves when its link is up, PaulaNET otherwise
  (`as_set_standby`). The poll carries the serving engine's Transfer params only.

### 6. Server: one device with both parts

- `devices.kind` gains `'combo'`. Helpers `hasFloppy(kind)` (floppy, combo) and `hasRom(kind)` (rom, combo) replace the
  39 direct kind checks; a combo board gets the floppy's card and drives plus the ROM board's section, WIFIROM: volume,
  jobs, menu settings and ROM firmware facts.
- Register accepts `kind: 'combo'`. A board already paired as a floppy that boots combined firmware reports
  `"kind":"combo"` in its status, and the server moves the row floppy -> combo (and back if plain floppy firmware
  returns): no re-pairing, disks and settings kept.
- The poll route is already capability-based (romAck present = can do jobs); unchanged apart from tests.
- Firmware product `'combo'`: tag `combo-X.Y.Z`, blob `firmware/combo/<v>.bin`, image `wifi_floppy.bin` built with
  WF_ROM_HOST=ON, label "WiFiFloppy + ROM". A combo board is only offered combo releases.
- One combined line per board (2026-12-02 follow-up, migration 0071): `combo` is the rev B trial's (PIM726,
  WF_BOARD=pim726), `combo-revd` rev D's (tag `combo-revd-X.Y.Z`, blob `firmware/combo-revd/<v>.bin`, label "WiFiFloppy
  + ROM (rev D)"), both in the floppy's sequence space. The combined firmware reports `"board":"pim726"|"revd"` beside
  `"kind":"combo"` (the hardware: rev D's strap, whichever image runs), kept in `devices.board`; the board's line is
  `productOfDevice(kind, board)` / `deviceProductSql()`. Publish: `pnpm firmware:publish --product combo --board revd`
  from `pnpm combo:build:revd` (build-combo-revd); the build's WF_BOARD must match. TEST builds only until the
  bench passes; never promoted without the operator.

## Rulings (mine, 2026-12-02; reversible)

1. ROM host on the floppy's network core (core1); core0 untouched.
2. `kind = 'combo'` with hasFloppy/hasRom helpers, rather than a capability column.
3. Kind moves floppy <-> combo from the status report (no re-pair).
4. Own firmware product `combo`.
5. Rom console not in the combined build.
6. romnet wins the Transfer standby when its link is up.
7. Trial port A pins as listed in section 2.

## Bench (stage 2, operator at the A500+)

1. Combined TEST firmware on the rev B WiFiFloppy; card shows one device, kind combo, floppy and ROM parts.
2. DF0 read + write while a ROM upload (Add from ROM:) runs; heap low-water >= 20,480.
3. ROM switch from the web, boot menu (double reset), a fetch from the menu's ROM: folder.
4. Adapter firmware update from the combined board.
5. romnet Transfer and PaulaNET Transfer, one at a time.
6. Board OTA (combo TEST release to a newer combo TEST release).
7. Standalone ROM main board firmware still works after the rom_host split (smoke: online, list, restart).

## Not in this spec

Rev D hardware; Kickstart 1 MB ROMs; several ROM boards per account (webadf#8).

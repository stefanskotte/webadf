# wifirom firmware releases and over-the-air updates (wifirom#22, webadf#5) — design and plan

> **For agentic workers:** REQUIRED SUB-SKILL: superpowers:subagent-driven-development. Steps use `- [ ]`.

**Goal:** wifirom gets its own release line (`rom-X.Y.Z`) beside the WiFiFloppy's (`fw-X.Y.Z`), and boards update
themselves: the main board over the air like the floppy (signed, A/B slots, try-before-you-buy), and the main board
then updates each adapter over the link into the adapter's own A/B slots.

**Decided with the user:**
- 2026-11-27 (issues): one version for main board and adapter, built and released together from one commit; a
  `product` column in `firmware_releases`, every reader filtering by it (a floppy is never offered wifirom firmware and
  the reverse); `pnpm firmware:publish --product rom`; GitHub release `rom-X.Y.Z` with the main board UF2 (drag and
  drop), the adapter image and the manifest; CI `wifirom-firmware.yml` (builds both, runs both host test suites,
  triggers on `wifi-rom/firmware/**` and `wifi-floppy/firmware/src/**`).
- 2026-11-29: adapters update over the link into A/B slots (the RP2350 boot ROM's partitions, as the floppy), not SWD
  from the main board. An adapter is flashed only when the Amiga is off, or after the user confirms "Update now" in the
  web app (the Amiga loses its ROM for a moment and needs a reset). Never under a running Amiga without asking.

- 2026-11-29: "a uf2 file for initial install on the mainboard, rest should just be applied automatically". So:
  the main board installs a newer published rom release by itself (no Update click; the floppy's offer path, but the
  server offers the latest rom release to every rom board that reports updateProtocol, and the board applies it):
  safe at any time, the adapters keep serving the Amiga meanwhile. The adapters follow by themselves: at once while the
  Amiga is off, otherwise the moment it is switched off (the board watches the adapters' state); the card shows
  "adapter update waiting for the Amiga to be off" and offers "Update now" (with the reset warning) for the impatient.
  (Revised 2026-11-29 during Task 4: the boards are powered by the Amiga, so "while the Amiga is off" never happens.
  Instead the main board stages the new adapter firmware in the adapter's idle slot at any time (as harmless as a ROM
  add), and the adapter switches to it by itself at the next power-on, before the 68000's first ROM read; "Update now"
  switches at once.)
  The only manual steps: the main board's first-install UF2, and once per existing adapter an SWD install (adapters
  made from now on carry the A/B firmware from the factory).

**My calls (stated, not asked):**
- The adapter image is built into the main board's firmware as data (one signed image, one version covers both;
  INTEGRATION.md §7's "bundled" option). The server and the release registry need nothing adapter-specific: the main
  board, once updated, compares each adapter's version (HELLO) with the one it carries and updates the ones that
  differ.
- The main board reuses the floppy's fw_* modules (fw_offer, fw_verify, fw_stage, fw_apply, fw_trial, fw_update,
  fw_state; fw_rom for the hardware layer) compiled in place, as it already does the floppy's networking. It already
  polls `/api/device/poll`, which carries the floppy's `update` offer; it reports `updateProtocol: 1` in status.
- Same signing key and manifest format as the floppy (`webadf-fw-v1`); the product isn't in the signed manifest (the
  registry, the download route and the board each filter by product; a floppy image can't boot on the main board
  anyway, and the reverse).

## Global Constraints
- Adapter: no new .bss/.data in the image table's RAM (RAM is full; see adapter CMakeLists' scratch-bank placement);
  `-mno-unaligned-access` and byte-wise access for anything in USB DPRAM; it must start serving ROM reads as fast as
  today after a power-on (measure the boot-to-first-read time before and after partitioning: same within 10 ms).
- Adapter flash below 1 MB today: firmware 0-0xFBFFF, menu config A/B 0xFC000/0xFD000, settings A/B 0xFE000/0xFF000;
  the ROM store from 0x100000. Partitions must not move or overlap the config/settings sectors or the store: slots A
  at 32K and B at 512K, each 480K (0x8000-0x7FFFF, 0x80000-0xF7FFF); 0xF8000-0xFBFFF stays free. The image (107 KB
  today) must stay under 480K (link-time assert).
- An adapter update writes only the idle slot; the running slot, config, settings and ROM store are never touched.
  A cut at any point leaves the adapter booting its old firmware. A new adapter image that doesn't come up (no
  `buy` within its trial) is reverted by the boot ROM.
- Main board: 16 MB flash, PSRAM 8 MB; partitions as the floppy's (A at 32K, B at 4128K, 4096K each); the
  floppy's settings sectors at the top of flash stay where they are (config_store -2, token_store -1 sectors; fw_state
  at -3 sectors: check nothing else uses it).
- Old firmware fails cleanly: an adapter without the FW commands answers them "unknown command" and the main board
  reports "this adapter needs one SWD install" instead of trying; a main board without OTA never gets an offer (no
  `updateProtocol`).
- Host tests for every rule (adapter sim tests, main board tests, web vitest); the WinUAE model must build; web tsc.
- Never publish a real release without the user: CI and the publish script are built and tested with TEST builds;
  publishing `rom-0.2.0` for real is the user's call (the bench uses a TEST release, `notes` starting "TEST build",
  never put on GitHub, as the floppy's flow already handles).

## Tasks

### Task 1: one version for both
- `wifi-rom/firmware/VERSION` (`0.2.0`); CMake reads it for the main board (`WIFIROM_FW_VERSION`, a generated header
  like the floppy's `wifi_floppy_version.h`) and the adapter (`ROMSERVE_VERSION`); dirty/dev builds get a suffix the
  release refuses (as the floppy's describe).
- Adapter HELLO firmware string: `romserve <version> <date> <time>` (the main board parses the version: the first
  token after "romserve "); main board status JSON reports each adapter's version (`rom.adapters` gains `fw` per port,
  only when known); web schema accepts it (optional), the card's Board settings shows main board and adapter versions.
- Tests: version parsing (main board), status JSON, web schema.

### Task 2: adapter A/B slots and the update commands
- Partition table (adapter/partitions.json) per the Global Constraints; TBYB build (`PICO_CRT0_IMAGE_TYPE_TBYB=1`) plus
  a non-TBYB install build; `romserve_pt.uf2` and an install UF2 or SWD script for the first install
  (tools/swd.sh `install` doing: back up 0-1 MB, write the table, write the image into slot A; never touch 0xFC000+).
- Link commands (proto 6): `0x13 FW_BEGIN size u32, sha256[32]` (refused while the menu runs or a ROM write is open; it
  erases the idle slot), `0x14 FW_DATA offset u32 + up to 1024 bytes` (in order), `0x15 FW_END` (checks the SHA-256
  over the written slot: answers OK or BAD_CRC), `0x16 FW_BOOT` (reboots into the idle slot on trial: `rom_reboot`
  with the TBYB flag; answered before it goes). HELLO reports the running slot and whether it is on trial.
- Trial: the new image buys itself (`rom_explicit_buy`) once it has served its first link HELLO after boot, or after
  its first 60 s of serving ROM reads without a crash, whichever comes first; until then a watchdog (8 s, fed by the
  main loop) reboots it and the boot ROM goes back to the old slot.
- Tests: the command parser and slot bookkeeping in the sim (flash_host), an interrupted upload leaves the old slot
  booting, FW_BOOT refused before a good FW_END. Bench later (Task 6).

### Task 3: main board A/B and OTA (the floppy's path)
- Partition table as the floppy's; TBYB build plus a non-TBYB install build, packed into ONE drag-and-drop first-install
  UF2 exactly as the floppy does (user, 2026-11-29: "the same approach"): reuse wifi-floppy/firmware/tools/
  make_install_uf2.py unchanged if it takes the paths as arguments (partition table, image, out; it already refuses
  the top six 4 KB sectors, so the main board's Wi-Fi config and device token survive; check the main board uses no
  flash outside those and the partitions), producing `wifirom-main-install.uf2`; the CMake wiring as the floppy's
  (CMakeLists ~:513-591: TBYB on the OTA target only, `picotool partition create`, the install target). Compile the floppy's
  fw_* modules in place with a main-board fw_rom-style layer (early buy, other slot, flash ops, reboot); wire
  fwu_ops_t: fetch from `/api/device/firmware/<version>` (stage into PSRAM), apply, save state, reboot; parse the poll's
  `update` offer (fw_offer) and ack the instruction; report `updateProtocol: 1`, `firmwareUpdateState/Error` in status.
- The adapter image as data: the main board build embeds `romserve.bin` (built first, same version) and its SHA-256.
- Tests: the main board's host tests (offer wiring, status fields); the floppy's fw_* tests keep passing.

### Task 4: main board updates the adapters
- After boot (and after each adapter HELLO): an adapter whose version differs from the embedded one is due. If the
  Amiga is off (the adapter's state says so, as the card's "Amiga off"), update it at once; otherwise report it
  `due` and update it by itself as soon as the Amiga is off, or earlier on a job `fwadapter` (the web's "Update
  now", which the user confirms knowing the Amiga will need a reset). Upload FW_BEGIN/DATA/END, then FW_BOOT, then wait for its HELLO with the new version (90 s), report done or
  failed (with the reason); a 32-bit pair: both ports, B then A.
- Status: `rom.adapters[i].fw`, `fwState` (`current` | `due` | `updating` NN% | `failed: <why>`), shown on the card.
- Tests: the decision (off vs running, consent job, old adapter without the commands), the upload sequence against a
  link fake, timeouts.

### Task 5: web — the rom release line, offers and the card
- Migration: `firmware_releases.product text not null default 'floppy'` (+ unique version per product, sequence per
  product); every reader filters by product (the agent's list: firmware-releases.ts, mount.ts readFirmwareInstruction,
  admin-queries, firmware-import, the device firmware route, promote, devices page, live-state, layout, about
  summary); `firmwareState` for a rom device reads the rom line.
- Automatic main board updates: the server offers the latest rom release (product rom, real releases only; TEST
  releases only to the boards an admin promotes, as the floppy's promote) to every rom board reporting updateProtocol
  1 whose version is behind, without a user request (the offer rides the existing poll `update` field and instruction
  version); the floppy's manual flow is unchanged.
- The card: main board version and update state (no button needed; "Updating to X…" while it runs), adapter versions
  and their state, and
  "Update adapters now" (a confirm: "The Amiga loses its ROM for a few seconds and needs a reset afterwards.") that
  queues the `fwadapter` job.
- Publishing: `pnpm firmware:publish --product rom` (reads wifi-rom/firmware/VERSION, the main board .bin, signs as the
  floppy, uploads `firmware/rom/<version>.bin`, inserts with product rom, GitHub release `rom-<semver>` with the main
  board UF2, install UF2, adapter .bin and manifest; TEST builds never on GitHub).
- CI: `.github/workflows/wifirom-firmware.yml` per the decisions.
- Tests: vitest for every reader's product filter, the card states, the publish script's pure parts.

### Task 6: bench (A500+, the user's boards)
- First partitioned install: main board by dropping `wifirom-main-install.uf2` on it in BOOTSEL (one step, as the
  floppy), adapter via swd.sh install; both boot, the main board rejoins Wi-Fi with its saved settings, the
  Amiga boots, ROM store and settings intact (list before/after equal).
- Publish a TEST release `0.2.1-test` (product rom); the card offers it; Update: the main board downloads, reboots on
  trial, buys; then (Amiga off, or Update adapters now) the adapter updates and comes back with the new version.
- Interrupt test: cut the link (main board reboot) mid adapter upload: the adapter still boots its old firmware.
- Record in BRINGUP.md; close wifirom#22 and webadf#5 (leave publishing a real `rom-0.2.0` to the user).

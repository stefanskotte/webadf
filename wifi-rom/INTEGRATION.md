# wifirom → webadf integration brief (DRAFT)

The plan for adding the wifirom Kickstart ROM emulator to webadf as a second device type, next to the
wifi-floppy. It is modelled on `webadf/INTEGRATION.md`, the floppy's brief. Status: **draft, written
before bring-up.** Anything marked **OPEN** depends on the hardware or firmware and is settled during
bring-up. Nothing in webadf changes until this brief is agreed.

## What already exists

* `hardware/`: two boards, both ordered from JLCPCB (see `hardware/README.md`).
  * **ROM adapter.** One per ROM socket: one on a 16-bit Amiga, two on a 32-bit one. Each is an RP2350B
    that serves the ROM bus from its 520 KB SRAM. It also has a 16 MB flash and an 8 MB PSRAM.
  * **Main board.** A carrier for a Pimoroni Pico Plus 2 W (PIM726: RP2350B, 16 MB flash, 8 MB PSRAM), the
    same module as the wifi-floppy. A Raspberry Pi Pico 2 W also fits the footprint. It is connected to each adapter by its own 14-way FFC.
    The FFC carries 5 V, a slow SPI link, SWD and RUN. The main board can also hold and sense the
    Amiga's `/RESET`.
* No firmware yet, on either board.

## Who talks to whom

    webadf  <-- HTTPS -->  PIM726 (main board)  <-- SPI link + SWD -->  adapter A [, adapter B]  <-->  ROM socket

* **Only the Pico is a webadf client.** It handles pairing, polling, status and fetching. The adapters are
  never on the network, and webadf never addresses an adapter directly.
* **The main board holds the whole image before touching an adapter.** The PIM726's 8 MB PSRAM takes the
  complete download, which is checked against the SHA-256 it was asked for. Only then is it sent to the
  adapters. This is the floppy's "fetch into the inactive slot, then swap" unchanged, and it is why the
  PIM726 is the module to use. (A Pico 2 W has no PSRAM, and its 520 KB of SRAM is mostly taken by the
  Wi-Fi and TLS stack, so it would have to stream the image straight through to the adapters.)

## The property this design must not break

The floppy's rule, applied to ROMs: **losing webadf affects ROM *switching*, never ROM *serving*.** It is
stronger here, because a ROM-less Amiga is a dead Amiga:

1. **The ROM never goes away.** A ROM device has no eject. An absent signal (timeout, 5xx, 404, a deleted
   device row) and an explicit `desired: null` both mean "keep what is running".
2. **No gap on a swap.** The new image is fetched, staged in the adapter's PSRAM and verified before the
   Amiga is held in reset. The swap happens inside the reset hold.
3. **Every adapter boots by itself.** Each adapter keeps the last ROM it was switched to in its own flash
   and serves it at power-on without waiting for the main board or Wi-Fi. This also covers running an
   adapter with no main board at all (issue #1).

## What is reused unchanged from webadf

Everything in webadf's device contract (`docs/superpowers/specs/2026-08-29-device-plane-disk-change-design.md`
§10) applies as written:

* Pairing (`POST /api/device/register`) and `Authorization: Bearer <device token>` on every call.
* `GET /api/device/poll?since=<version>`, the 25 s hold, **`since=0` on every cold boot**, and advancing
  `since` only once the transition has completed.
* The poll status-code table. 404 on poll means "stop polling, keep the ROM", exactly as for the floppy.
* `POST /api/device/status`: every ~60 s and on each transition, with the full set of fields every time.
* A socket read timeout of at least 30 s, exponential backoff with jitter, no `Range` support.
* The firmware update protocol, for the Pico's own firmware.
* The TLS setup, the provisioning portal and the board-server override. The floppy firmware's networking
  code (`device_client.c`, `transport_tls.c`, `http.c`, `token_store.c`) is meant to be reused, not
  rewritten.

The rest of this brief covers only what is **different**.

## 1. Device kind

The device table has no kind field today; every device is a floppy. Add one:

* `POST /api/device/register` takes a new optional field `"kind": "rom"`. Absent means `"floppy"`, so
  boards already in the field are unaffected.
* webadf stores it on `devices.kind` and uses it to keep the two apart. A disk is never set as desired for
  a `rom` device, a ROM is never set for a floppy, and the UI shows the controls for that device kind.

## 2. Poll payload for a `rom` device

```jsonc
// 200: a ROM is desired
{
  "version": 12,
  "desired": {
    "sha256": "<sha256 of the normalised image>",  // the key for GET /api/device/rom/<sha256>
    "romId": "rom_01H...",                         // the webadf row, echoed back in status
    "label": "Kickstart 3.1 (40.068) A1200",
    "size": 524288,                                // 262144 or 524288
    "bus": 32                                      // 16 or 32: the data-bus width this image is for
  }
}

// 200: nothing chosen yet
{ "version": 0, "desired": null }                  // keep serving whatever is in flash (rule 1)
```

The device checks `bus` against how many adapters it has (one means 16, two means 32). On a mismatch it
does not switch, and reports `error: "bus_mismatch"`. webadf should also refuse to set it in the first
place (section 6).

## 3. Image endpoint: `GET /api/device/rom/<sha256>`

This is a separate route from the floppy's `/image/<sha256>`, because the floppy route returns encoded
MFM. Same status codes and handling as the image row of the floppy table.

    200, application/octet-stream

    u32  magic       0x4D4F5257  ('WROM', little-endian, matching the floppy's 'WFMF')
    u32  version     1
    u32  size        262144 or 524288
    u32  crc32       of the payload, as a cheap check before the SHA-256
    u8[] payload     the image as the 68k CPU sees it: big-endian, not byte-swapped, not split
                     into high/low halves, not encrypted

The server always sends `version` 1. In the adapter's own flash store the same header also marks a *once*
image (Boot once: deleted at the next reset or power-on): `version` 0xFFFF0001. Keeping it (Make default)
programs the word to 1, which flash can do without an erase (bits 1 -> 0 only); deleting it does the same
alongside clearing the magic. A reader of the store takes any `version` whose low half is 1, and treats only
0xFFFF0001 as once (adapter/src/rom_bus.h). A once image is deleted at any reset the adapter detects, and
that includes 300 ms with no ROM reads, such as a program running from RAM with the OS off. A magic word that
is a bit-subset of 'WROM' but not 'WROM' itself (0, or a delete cut short by a power loss) is a removed image.

**The server normalises, the device lays out.** webadf turns every upload into this one canonical form
(section 6). The Pico takes care of the machine-specific layout:

* **16-bit:** send the whole image to the one adapter. A 256 KB image is mirrored across the A18 half of
  the socket by the adapter.
* **32-bit:** split into 16-bit words. The high word (D31-D16) goes to one adapter and the low word
  (D15-D0) to the other, 256 KB each. **OPEN:** which port is high. The proposal is port A = high,
  printed on the main board's silkscreen, with a setting in webadf to swap them for anyone who has the
  cables crossed.
* The main board checks the header's CRC32 and the SHA-256 of the whole image in its PSRAM before it
  splits anything. Each adapter then checks a CRC of its own half after the transfer over the link. Each
  check has to pass before anything is swapped.

## 4. The switch, step by step

1. Poll returns a new `desired`.
2. The main board fetches `/api/device/rom/<sha256>` into its own PSRAM and checks the SHA-256. A failed
   or short download goes no further; the adapters never see it.
3. The main board sends each adapter its half over the SPI link, into the adapter's PSRAM. The adapters
   keep serving the current ROM from SRAM throughout.
4. Each adapter checks its half, then signals READY.
5. The Pico sends the adapters RESTART (link command 0x07).
6. Each adapter catches the running 68000 in the ROM and parks it in a loop it serves. It then puts the new
   image in place around that loop, and lets the CPU run RESET + JMP $F80002, as `ColdReboot()` does.
7. The Amiga cold-boots into the new ROM.

The reset line is not used for this. On a 68000, `/RST` without `/HALT` resets only the chips: the CPU runs
on, and an idle one (in `STOP`) then sleeps for good (issue #14, measured on the A500+ rev 8A). The catch is
in `romswitch_trap` (firmware/adapter/src/romswitch.h):
   * The table becomes `bra.s *` everywhere, so the CPU loops at its next ROM fetch. A frame's interrupt is
     enough, even from `STOP`.
   * Each loop it is found in is turned into a branch to a few words that enter supervisor mode and jump to
     the hand-over loop.
   * RAM is untouched, apart from an exception frame or two.
   * A program that has turned the OS off and never reads the ROM can't be caught. After 3 s the old image
     goes back and the error is reported. That case needs a keyboard reset, or a `/HALT` wire.
8. `since` becomes `version`, and the device sends a status report.
9. In the background, each adapter writes the new image to its flash as the power-on default (rule 3).
   This must not disturb the bus. The serving code runs from SRAM, so a flash erase on the shared QSPI
   lines is safe. **Verify that during bring-up.**

If any step up to 4 fails, the old image stays active (the copy into SRAM only starts once the new image
has been verified), `since` keeps its old value, and the error is reported. The next poll delivers the
same instruction again.

Measured on the A500+: steps 5-7 complete within the frame the command arrives in. The image is loaded
from the adapter's flash while the CPU waits in the loop.

## 5. Status for a `rom` device

The standard fields, with these meanings:

| Field | For a `rom` device |
|---|---|
| `mountedSha256` | SHA-256 of the normalised image the adapters are serving (as webadf sent it) |
| `mountedDiskId` | Not used. Use `romId` instead |
| `version`, `error`, `rssi` | As for the floppy |
| `psramFree` | The main board's free PSRAM, as for the floppy |

Plus one new object:

```jsonc
"rom": {
  "romId": "rom_01H...",            // echoes desired.romId
  "bus": 16 | 32,                   // from how many adapters answer
  "adapters": {
    "A": { "present": true, "fw": "0.3.0", "ready": true },
    "B": { "present": false }
  },
  "defaultSha256": "...",           // what the adapters' flash will boot without the main board
  "amigaInReset": false             // from GP21
}
```

`present` comes from VSENSE_A/B (each port's 5 V) plus an answer over the link. Errors specific to ROM
devices include `bus_mismatch`, `adapter_missing`, `adapter_crc`, `adapter_timeout` and `flash_write`.

## 6. On the webadf side: a ROM library

webadf has no ROM model today. It needs:

* **A `roms` table**, scoped to an org, keyed by the SHA-256 of the normalised image, like disks.
  Users upload their own ROMs; webadf does not ship any.
* **Normalising on upload:**
  * Detect and undo byte-swapped dumps.
  * Join split high/low pairs (two 256 KB files) into one image.
  * Reject Amiga Forever encrypted images (they need `rom.key`) with a clear message.
  * Check the Kickstart checksum, and reject anything that isn't 256 KB or 512 KB.
* **Identification:** version, revision, the machines it is for, and `bus` (16 or 32), found from the
  checksum against a known-ROM list. **OPEN:** which list to use.
* **Human-facing routes**, mirroring the floppy's mount route:
  * `POST /api/devices/[id]/rom` with body `{ romId }` sets desired and bumps `desired_version`.
  * It is refused unless the device is a `rom` device and the ROM's `bus` matches the device's last
    reported `rom.bus`.
  * There is no eject route.

## 7. Adapter firmware updates

The adapters are reflashed by the Pico over SWD. **OPEN:** whether webadf hosts adapter firmware as a
second artefact next to the Pico's, or the Pico firmware carries the adapter image inside it. Bundling is
simpler, and one version number then covers both boards. Each adapter's version is reported in
`rom.adapters.*.fw` either way.

## 8. Versioning this contract

* The `WROM` header has a version field, and the device refuses a version it doesn't know, as `WFMF` does.
* Any change to this brief is made here first, then on both sides.
* Once the firmware moves into webadf (see below), this file moves to the webadf repo root next to the
  floppy's brief, and wifirom stops owning it.

## Proposed layout once bring-up is done

    webadf/
      wifi-floppy/        (as today)
      wifi-rom/
        firmware/pico/      PIM726 main-board firmware, sharing the floppy's board config and network code
        firmware/adapter/   RP2350B ROM-bus firmware (could stay in wifirom; see below)
        hardware/           KiCad, or a pointer to the wifirom repo

The Pico firmware belongs in webadf, because that is where the network code it reuses lives. The adapter
firmware and the hardware never talk to webadf, so they can stay in wifirom if that keeps the hardware
history apart from the web app.

## Open decisions, gathered

1. Which port carries the high word on a 32-bit machine (section 3).
2. How long the switch's reset hold takes in practice (section 4).
3. That a flash write on an adapter doesn't disturb bus serving (section 4, step 8).
4. Which known-ROM list identifies uploads (section 6).
5. How adapter firmware is distributed: bundled in the Pico's or hosted separately (section 7).
6. Whether the adapter firmware moves into webadf or stays in wifirom (layout).

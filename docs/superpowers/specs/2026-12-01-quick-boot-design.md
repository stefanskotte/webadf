# wififloppy quick boot: design

Date: 2026-12-01. Repo: webadf (web app + `wifi-floppy/firmware`).
Status: APPROVED. Pillock 2026-12-01 21:49 ("That seems useful yes!"); the operator said build it the same evening.

## Intent

A board can hold one **quick boot disk** in its own flash. When the slot holds a disk, that disk is in DF0 at every
power-on, before Wi-Fi connects, read-only, like a floppy left in the drive. It stays until someone removes it from
the slot in the web app. The slot is normally empty, and an empty slot changes nothing.

Why: Pillock's Amiga sometimes won't boot to Workbench from its hard drive. He wants to boot ATK or a Workbench
floppy instead, but the board joins Wi-Fi too late, so the hard drive boots first. With no keyboard he can't
reset into the floppy either. He doesn't want buttons or a USB stick, and doesn't want the disk to boot every time
unless he chose that (DM 2026-12-01, 13:09-13:46 and 21:12).

## Rulings (operator 2026-12-01, Pillock 2026-12-01 21:12)

1. **It comes back after every power-on** until it is removed from the slot.
2. **Nothing the web app mounts automatically replaces it.** It leaves DF0 only when someone mounts another disk
   on purpose. That mount lasts until the next power-on, when the quick boot disk is back.
3. **Read-only.** The Amiga can never write to the quick boot disk. A save to it fails as on a write-protected
   floppy.
4. **Normally empty.** An ordinary mount never fills the slot. Only "Set as quick boot disk" does.
5. **No new hardware**: no button, no USB stick, nothing Gotek-like.

## Goals

1. **Before Kickstart looks.** At power-on the board loads the slot from flash into DF0's PSRAM slot and shows the
   disk as inserted before Kickstart's first DF0 read. That is the same window the DF1 setting already meets
   (`drive_store_load` before the drive-ID read, main.c). **Measured on the A500 first**, before anything else is
   built: the time from power-on to the board serving DF0 from flash, against the time from power-on to
   Kickstart's first DF0 read.
2. **Set from the web app** (device card, DF0 drive menu): **Set as quick boot disk** on the disk mounted in DF0.
   The card gets a **Quick boot** row: empty, or the disk's title with **Remove**.
3. **Survives everything except Remove**: power cycles, Wi-Fi outages, a server that is down, firmware updates (OTA
   writes only partitions A and B).
4. **The web app tells the truth.** After a power-on the card shows the quick boot disk mounted in DF0
   (read-only, "from quick boot"), not whatever was mounted before the power cut.
5. **Both disk kinds**: DD (WFMF) and HD (WFAD).
6. **Self-host parity**: identical on a self-hosted server (no hosted-only dependency).

## Non-goals

- DF1. Quick boot is DF0 only.
- More than one slot, or choosing between slots at power-on (no controls to choose with).
- Reading from USB.
- Making the slot writable, or merging Amiga saves back into it.

## Firmware

### Flash region

- A new region above partition B: **start 8224K, size 2560K** (B ends at 4128K + 4096K = 8224K). It holds the
  largest container the board accepts (a long-track WFMF is at most 160 x 14,336 B, about 2.19 MB, psram_image.h)
  plus a header sector. It doesn't touch the settings stores (the top 8 sectors) or the partition table.
- Layout: **sector 0 = header**, sectors 1.. = the container **exactly as the server serves it**
  (`GET /image/<sha>`, WFMF or WFAD), so the existing `image_parse_*` path loads it unchanged.
- Header (one 4 KB sector): magic `WFQB`, layout version, container length, sha256 of the container, disk id,
  title and label (the same lengths as `DC_TITLE_MAX` and `DC_LABEL_MAX`), the version number, and a CRC32 of
  the header.
- **The header is written last and erased first.** A slot is valid only when the magic, the header CRC **and** the
  sha256 of the body all check out. A power cut while the slot is being written leaves an empty slot, never a
  half-written one.

### Power-on

1. After PSRAM init and `drive_store_load`, **after the drive-ID responders and DF1's machines have started** (review
   2026-12-01: a full slot takes long enough that Kickstart's DF1 ID read must already be answered, or DF1
   disappears; the responders need nothing from DF0's slot, and DF0 switches to HD later for an HD disk), before
   core1: read the header. If it is valid, parse the body from XIP flash into DF0's active PSRAM slot with
   `image_parse_begin/feed/end` while hashing it in the **same pass** (the body is read from flash once), check the
   sha256 against the header, publish the slot, and assert DSKCHG/ready as for a mount. The console logs the time
   the drive-ID responders start, for the bench. When rev C's original drive is DF0, the body is not loaded and not
   hashed at boot: core0 reads the header only, and core1 checks the whole slot before its first poll. WPROT stays asserted
   (`write_back_wprot` gets a forced-protect input from quick boot).
2. If the header or the sha256 is wrong, the drive stays empty and the board boots as today; the problem is logged
   and reported in the first poll.
3. The board remembers "DF0 came from quick boot, sha X" for this power-on.

### Protocol (THE CONTRACT: firmware and web are built against exactly this)

**Poll request** (`GET /api/device/poll`), new query parameters, sent on **every** poll by quick-boot firmware:

| Param | Value | Meaning |
|---|---|---|
| `qb` | 64 lowercase hex, or `0` | What the slot holds **right now** (valid header + body), `0` = empty. **Its presence is the capability**: the server offers quick boot only to a board that has sent `qb` (no firmware-version gate). |
| `qbAck` | decimal | The last `quickBoot.version` the board has **received** (0 after a boot). The cursor for the hold. |
| `qbOn` | `1` or absent | DF0 was loaded from the slot at this power-on (the same on every request of the boot). |
| `qbT` | `<ready>.<first>` decimal ms | Bench timing: ms from reset to DF0 published from the slot, and ms from reset to Kickstart's first DF0 access (0 = not seen yet). Only with `qbOn`. |

**Poll response body**: to a board that sent `qb`, every body carries
`"quickBoot": {"version": N, "sha256": "<hex>"|null, "diskId": "...", "title": "...", "label": "..."}`
(`sha256: null` means the slot must be empty. `title` and `label` are cut to `DC_TITLE_MAX`/`DC_LABEL_MAX` like the desired disk's.)
- **The hold wakes** when `devices.quick_boot_version != qbAck`, and only then. Not when `qb` differs from what is
  wanted, or a board that can't store yet would spin. The board sets `qbAck` to the body's version as soon as it
  has read the body.
- **The board acts on the state in every body**, not on the cursor:
  - the server's sha differs from the slot's: queue a job to store it;
  - `null` with a slot full: erase the header sector (the slot is now empty; the body stays and gets overwritten
    next time).
  - A job that fails is retried with backoff. A digest that fails its sha256 3 times is blocked for this boot
    (like `dc_block_digest`).
- **Storing**: fetch `GET /api/device/image/<sha>` (the same container DF0 mounts) without touching DF0's active
  slot, and check it is a container the boot load takes. Then erase the header, write the body, check the sha256
  **read back from flash**, and write the header last. The header is erased only when the first body sector is
  about to be written (review 2026-12-01), so a failing or slow fetch keeps the old disk bootable; a container
  longer than the stage (a long-track WFMF) is the one exception, since its first sectors go to flash while the rest
  arrives. The erase is skipped when the header is already blank (flash wear: a retry after a failed read-back).
  A store that has waited **10 minutes** for an idle drive without a flash op done (a trackloader keeping the motor
  on) gives the stage back **only when a firmware update is queued for it**, and is retried later with backoff; with
  no update waiting it keeps the stage and the container it fetched. It is never given up once the body is written
  and verified (the header is programmed when the drive goes idle). An erase job never uses the stage, so the
  updater runs beside it; a store still never starts while an update holds the stage. An erase that
  fails backs off without touching the store digest's 3-strike count. When a job ends any way other than a verified
  store, core1 re-reads the slot once core0 has let go and reports what is really there (a header programmed in a
  cancel race is then seen, and erased on the next state). Erasing and programming stall the QMI (flash **and** PSRAM), so flash work happens only while the drive
  is idle (motor off), a sector at a time under the same lockout the settings stores use. The mounted disk must
  keep playing. Where the container is staged on the way (spare PSRAM if it fits, else HTTP ranges) is the
  firmware's choice, measured against the PSRAM budget.

**Boot (server side)**: in `bootPatch` (boot-disk-store.ts), on a **fresh** boot whose request has `qbOn=1` and
whose `qb` is **any version of the quick boot disk** -- `devices.quick_boot_sha256`, the disk's current sha, or the
`image_sha256` of one of its `disk_versions` rows in the same org (review 2026-12-01: an Update the board had not
stored before the power cut) -- and whose quick boot disk row still exists in the device's org, desired DF0 becomes
the quick boot disk: **sha = `qb`** (what the board is serving), disk id from `quick_boot_disk_id`, game id and disk
no read from `disks` now, **write-protected**, with `desired_version + 1` and `desired_set_at = now()`. The same
statement sets `quick_boot_boot_sha256` to `qb` (null on any other fresh boot). That wins over Disk at startup =
"No disk" (the person asked for a disk at every power-on).

**The tap**: `POST /api/device/tap` carries the same `qb`, `qbAck`, `qbOn` and `qbT` as the poll (a tap can be a
power-on's first request), and the server applies the same boot rule there before the tap's own mount, which
then wins as before.

**Board side**: DF0 loaded from the slot is adopted as the current image (`dc_adopt_image`), so the desired disk
the server sets after the boot doesn't trigger a fetch. WPROT stays forced while DF0 holds the image loaded from
the slot (the same sha); any other image lifts it as usual.

### Desired mount after a power-on

When the first poll after power-on says `quickBoot.active`, the server sets the device's desired DF0 to the quick
boot disk at its slot version, write-protected, and records the mount source as "quick boot". So the server's next
answer agrees with what the board is serving: no swap, no eject. From then on it is an ordinary mount: mounting
another disk replaces it until the next power-on (ruling 2).

## Web app

- **DB** (one migration, the next in the sequence): on `devices`:
  - `quick_boot_sha256`, `quick_boot_disk_id`: what the slot should hold (both null = empty). The disk's game and
    number are **not stored** (review 2026-12-01): every reader derives them from `disks` through
    `quick_boot_disk_id`, because a TOSEC merge, a renumbering or a shared disk's first write moves a disk without
    updating the device row;
  - `quick_boot_disk_version`: the disk version pinned;
  - `quick_boot_version` int not null default 0: the cursor, +1 on every set, update or remove;
  - `quick_boot_reported` text: the board's last `qb` (null = never sent = not capable, `''` = empty);
  - `quick_boot_on` boolean: the last poll had `qbOn`;
  - `quick_boot_timing` text: the last `qbT`, for the bench;
  - `quick_boot_boot_sha256` text: the slot's sha DF0 was loaded with at this power-on (set by `bootPatch`, null
    after a fresh boot not from the slot). The read-only lock (readDesired, and the card's badge) is
    `quick_boot_on and desired_sha256 = quick_boot_boot_sha256`, so an Update or Remove during the session never
    makes the server say "writable" while the board still forces WPROT. It joins runBlobGc's reference list too.

  Written from the poll in the same single statement as `touchLastSeen`.
  **runBlobGc**: `quick_boot_sha256` must join the reference list (blob GC rule), or the weekly GC can delete the
  blob a board still has to fetch.
- **Set**: the DF0 drive menu on the device card gets **Set as quick boot disk** for the disk mounted there. It
  pins **that version** (ruling: a later save to the disk doesn't change the emergency copy). When a newer
  version exists, the Quick boot row shows "a newer version exists" with **Update**.
- **Quick boot row** on the card: "Quick boot: empty", or the title with a "saving to board" or "stored on board"
  state (from `quick_boot_reported_sha256`) and **Remove**.
- **Mounted badge**: DF0 mounted from quick boot shows "Quick boot - read-only".
- **A deleted disk, or a remote library's hidden disk that is purged** (purgeHidden, every round), clears the slots
  that hold it, with the cursor moved.
- **Unpair / remove device / account delete** clears the slot (the server sends `quickBoot: null`), so a board that
  changes owner never boots the old owner's disk. A board that is removed while offline clears its own slot when it
  pairs again.
- **Help text** (src/lib/help/topics.tsx): a Quick boot topic.
- **Original drive (rev C)**: when the original drive is DF0, the board isn't DF0. Quick boot can still be set,
  but the row says it boots only when the board is DF0.

## Bench (A500)

1. **Timing first** (goal 1): power-on to DF0 served from flash, against Kickstart's first DF0 read. If the board is
   late, stop and rethink before building the web half.
2. Set ATK as quick boot, power off and on with Wi-Fi off: ATK boots from DF0, and a save to it is refused.
3. Same with Wi-Fi on: the card shows ATK mounted from quick boot, and no swap happens.
4. Mount Workbench from the web app: it boots after a reset; after a power cycle ATK is back.
5. Remove: the next power-on boots the hard drive.
6. Cut the power while the slot is being written: the next power-on boots with the drive empty and the slot empty.
7. An HD disk as quick boot (A500 with an HD-capable setup if we have one, else DD only, recorded as untested).
8. OTA update with the slot full: the slot survives.

## Open

- The A500 timing (bench 1) decides whether this works without a reset at all. Kickstart 1.3 vs 3.x may differ.

## Known (review 2026-12-01, left as is)

- A store's fetch is not interruptible by a tap: a tap waits until the fetch ends (or its ring wait gives up).
- The bench watches the step FIFO during erases and programs (bench item), since flash work stalls the QMI.
- A malformed `qbAck` never wakes the hold for quick boot (the server reads it as absent).
- A late request from the previous boot rewrites `quick_boot_on`, `quick_boot_reported` and `quick_boot_timing`
  for one poll (the boot rule ignores it; these columns do not).
- Mounting the same bytes again by hand in the same session stays read-only (the lock compares shas).
- qbT's `first` can be smaller than `ready`: the bus IRQs are live during the slot's load, so a DF0 step or motor-on
  before the publish is counted. That means Kickstart looked at DF0 before the disk was in, which is exactly what
  the bench measures.

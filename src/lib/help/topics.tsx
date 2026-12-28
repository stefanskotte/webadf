import type { ReactNode } from 'react';
import { COPY_MAX_DISKS } from '@/lib/remote-limits';

// Context help (spec docs/superpowers/specs/2026-10-05-context-help-design.md).
// One source for the "?" popovers (title + short) and the /help page (body).
// Every claim here was checked against the code/HANDOFF named beside it --
// change the behaviour, change the text.

export type HelpTopic = { title: string; short: string; body: ReactNode };

function GoodToKnow({ items }: { items: ReactNode[] }) {
  return (
    <>
      <p className="font-semibold">Good to know</p>
      <ul className="list-disc pl-5">
        {items.map((it, i) => <li key={i}>{it}</li>)}
      </ul>
    </>
  );
}

export const HELP_TOPICS = {
  // Sources: library/page.tsx (view from ?view= else prefs library.view; no overview in the table),
  // game-table.tsx + library-table.ts (folders at the root, the up row), title-menu.tsx (the ⋯ menu a card
  // and a row share: its items, their order, Mount in DF0 vs Mount…), view-toggle.tsx (keeps the collection), collection-provider.tsx onDragEnd (a row files on a
  // rail drop only; reorder and card-on-card sets are the grid's), preferences-form.tsx (Library opens in, Titles per
  // page), library-pager.tsx + library-paging.ts (?page=, Per page saves the preference, a new size or sort goes to
  // page 1), library-table.ts (folders on page 1 only). Selecting: select-toggle.tsx, library-selection-bar.tsx, bulk-*-dialog.tsx,
  // bulk-delete-plan.ts (held titles kept). Adding disks: library-ingest/{add-disks-menu,drop-overlay,library-tray}.tsx,
  // lib/library-ingest/{drop-files,tray}.ts (Files increment 3, R8/R9).
  library: {
    title: 'Library',
    short:
      'Your titles, as a grid of cards or as a condensed table with the same controls. The table shows your collections as folders.',
    body: (
      <>
        <p>
          <strong>Adding disks.</strong> Drop disk images, folders of them or .zip and .lha files anywhere on the
          page, or use <em>Add disks</em>, which also takes a URL. A tray below says what each did. Inside a collection they
          are filed there.
        </p>
        <p>
          <strong>Grid or table.</strong> The grid and table buttons at the top switch views and keep the
          collection you are in. <em>Library opens in</em> under Preferences in Settings picks the view it starts in.
        </p>
        <p>
          <strong>Folders.</strong> In the table, the library&apos;s first page lists each collection as a folder,
          before the titles that are in no collection. Open a folder to
          see its titles; <em>↑ Library</em> takes you back (from <em>All titles</em> too). Collection names must differ, ignoring case.
        </p>
        <p>
          <strong>Pages.</strong> 48 titles to a page, unless you change <em>Per page</em> or{' '}
          <em>Titles per page</em> (Settings). A new size or sort starts at page 1.
        </p>
        <p>
          <strong>Controls.</strong> A card&apos;s or a row&apos;s <em>⋯</em> menu has, in order: mount or eject
          (with a board), write to an NFC tag (with a reader), version history, move to a collection, remove from
          the collection (inside one) and delete. A disk in a drive shows a DF0 pill: in the grid on the card&apos;s picture, in the table after
          the name, amber <em>DF0…</em> while it is fetching. A title made here can be renamed in place.
        </p>
        <p>
          <strong>Filing.</strong> Drag a card or a row onto a collection in the list, or use{' '}
          <em>Move to collection</em>. Reordering a
          collection, and making a disk set by dropping one title on another, are grid only.
        </p>
        <p>
          <strong>Selecting.</strong> <em>Select titles</em> ticks titles to move or delete; nothing changes until you
          confirm. Titles in a drive are kept.
        </p>
      </>
    ),
  },

  // Sources: Files spec 2026-10-29 §4-§7; increments 1-4 rulings (inc. 4 R2 delete confirm on disks only, R4 clash
  // answer, R6 the filter, R7 Show .info, R9 this topic); pane.tsx (device buttons, filter box "Filter names", Show .info
  // switch), files-manager.tsx (the button column Copy/Move/Delete/Rename/Makedir/Protect/Info/Download/Swap, the
  // phone's Left/Right and Copy to…/Move to…, a drag copies and Shift at the drop moves -- Chromium reads Shift only once
  // the drag has begun, increment-1 ledger Task 11), add-files-button.tsx (the phone's Add files to <disk>), disk-strip.tsx (drive chip, Mount or Eject to edit, History, ⬇ ADF),
  // dialogs.tsx (Replace, Skip, Keep both), keys.ts (the keys), view.ts (filter, Show .info, folders copied whole).
  // Files 2 (spec 2026-10-29-files-2-design.md): button-bank.tsx, bank.ts, shelf.ts/shelf-rules.ts, create-adf-dialog.tsx.
  // Progress: spec docs/superpowers/specs/2026-11-01-progress-panel-design.md; src/components/shell/transfers-panel.tsx,
  // src/lib/files/job-view.ts (the words), src/lib/files/job-cancel.ts (what Cancel the rest stops and keeps).
  // Disks onto a volume: spec docs/superpowers/specs/2026-11-02-big-copies-disks-as-folders-design.md part 2;
  // src/lib/files/disks-as-folders.ts (no title drawer, no drawer icon, what is refused), COPY_MAX_DISKS.
  files: {
    title: 'Files',
    short: 'Two panes for every file that is not a whole disk: STASH:, NET: and LIBRARY:, plus ROM: and WIFIROM: for Kickstarts. Pick files in the source pane and copy or move them to the other.',
    body: (
      <>
        <p>
          <strong>Three places.</strong> <em>STASH:</em> holds loose files you drop here or your Amiga sends.{' '}
          <em>NET:</em> lists your boards; copying into one sends to its Amiga. <em>LIBRARY:</em> shows your collections as
          folders, then the titles in none. A title with one disk opens straight into it; one with more lists its disk
          images (Disk 1 · ADF, 880 KB). Files copied into a disk land in its root.
        </p>
        <p>
          <strong>Source and destination.</strong> The pane you last clicked is the source, with the dark title bar. <em>Copy</em> and <em>Move</em> go to the other pane; the device column takes it to
          STASH:, LIBRARY: or NET:. Dragging rows across copies; to move, hold Shift after the drag has started. When a
          name is there or coming, choose Replace, Skip or Keep both.
        </p>
        <p>
          <strong>Filing.</strong> Move a title onto a collection to file it there and out of the one it was in (one already there is
          skipped); Copy files it in both. Move to LIBRARY: takes it out of its collection. Makedir on LIBRARY: makes a collection. Disk
          images copied from STASH: join the library. <em>Create ADF…</em> makes a blank disk named like its title; <em>Create SysConf…</em> makes a boot disk&apos;s settings file.
        </p>
        <p>
          <strong>Disks onto the Amiga.</strong> Copy a disk, or a title (all its disks), onto a volume: each disk arrives
          as a folder named like its row, with no title folder. These folders have no icons, so Workbench shows them only
          with Show All Files. Replace leaves other files in the folder. At most {COPY_MAX_DISKS} disks at a time. A disk
          is refused by name, while the others copy, if it cannot be read as files, has a damaged directory, a file over
          4 MB or one that cannot be read whole, or a name the Amiga cannot take. Disks stay in the library: no Move.
        </p>
        <p>
          <strong>Inside a disk.</strong> A disk sign in the path marks the disk. The strip shows the drive, <em>Mount</em>, <em>History</em> and{' '}
          <em>⬇ ADF</em>. Drop files from your computer on the pane to add them. Each change saves one new version, with Undo; <em>Eject to edit</em> a disk in a drive.{' '}
          <em>Protect</em> sets bits; <em>Info</em> shows details. Type in a filter box; <em>Show .info</em> hides or shows icon files.
        </p>
        <p>
          <strong>The Amiga&apos;s own disks.</strong> Inside a board, NET: lists its Amiga&apos;s volumes too: see{' '}
          <em>The Amiga’s disks</em>.
        </p>
        <p>
          <strong>Progress.</strong> Copies and moves to and from the Amiga, its deletes and changes, and files sent to it
          show in the <em>Transfers</em> panel at the bottom right, on every page: a bar, the files and megabytes so far
          and, after a few seconds, the time left. <em>Cancel the rest</em> stops what has not gone yet. What has arrived
          stays, and a move keeps the sources of what has not moved yet. A drawer being deleted finishes first.
        </p>
        <p>
          <strong>Keys.</strong> The box at the top of the tick column picks every row shown, or none. ↑ and ↓ move, Space picks, Enter opens, Backspace goes up, Tab switches pane, / filters,
          F5 copies, F6 moves, F7 makes a folder, F2 renames, Delete deletes. <em>Up one level</em> heads a folder&apos;s
          list; a click on a pane&apos;s left edge goes up too, as in Directory Opus.
        </p>
        <p>
          <strong>On a phone.</strong> One pane at a time: <em>Left</em> and <em>Right</em> switch.{' '}
          <em>Copy to…</em> and <em>Move to…</em> ask where. Inside a disk, <em>Add files to …</em> puts files from the
          phone on that disk, in the folder shown; the review&apos;s <em>Add more files</em> adds more. The top tile puts
          them in STASH:.
        </p>
        <GoodToKnow items={[
          'Settings › Account › Files sets the opening panes, .info files, the Comment column, the delete confirm and the answer when a name is already there.',
        ]} />
      </>
    ),
  },

  // Sources: pair-button.tsx, devices/page.tsx:58-68, device-state.ts:19 (60 s),
  // firmware-state.ts:107-148, HANDOFF trial/revert (5546-5577) and "waits for eject" (2064, 5148).
  // Deleting a board: delete-device-dialog.tsx (DeleteDeviceConfirm, opened from board-settings.tsx) + api/devices/[id] DELETE; the board's side (401 -> token erased ->
  // setup portal, same already-used code rejected, so a fresh code is asked for) is wifi-floppy/firmware/src/main.c
  // DC_HALTED branch; disk history kept because disk_versions.device_id has no FK (db/schema/disk-history.ts).
  // Address note: plan 2026-10-12 ruling 4 -- 1.11.0 sends the board's own DHCP client-id.
  // Naming at pairing: pair-button.tsx, api/devices/pair + device/register (plan 2026-10-17 R8).
  // Pairing steps (2026-11-09): lib/pairing-guide.ts holds each fact with its firmware source; pairing-guide.tsx.
  // Disk at startup: lib/boot-disk.ts + boot-disk-store.ts (cleared at a new boot's first request; not on the same
  // boot id or an &ota=1 boot), boot-disk-setting.tsx, firmware fw_trial.h (the update-reboot mark), BOOT_DISK_FW.
  // Stuck-start line: lib/last-boot.ts describeLastBoot, attention-strip.tsx; firmware boot_trail.h (fw 1.18.2).
  // Lost writes: lib/write-fail.ts describeWriteFail (a week), attention-strip.tsx; firmware write_back.h write_fail_add.
  // The card (2026-11-12): get-started.tsx + devices-look needsGetStarted, signalCell (Good/Fair/Weak), device-card.tsx
  // (Update to <version>, Select for update only with 2+ updatable boards: device-list.tsx), board-settings.tsx (This board).
  boards: {
    title: 'Boards',
    short:
      'A board is the WiFi floppy drive plugged into your Amiga. Pair it once with a code from the Devices page, and from then on it plays whatever you mount here.',
    body: (
      <>
        <p>
          <strong>Pairing.</strong> On Devices press <em>Pair a device</em>, give the board a name and
          press <em>Get a code</em>. Join the board&apos;s network <em>wifi-floppy-…</em> by phone
          (password <em>wififloppy</em>; setup page at <em>http://192.168.4.1</em>) and enter your 2.4 GHz Wi-Fi
          and the code; <em>How pairing works</em> has every step.
        </p>
        <p>
          <strong>The card.</strong> A new board shows <em>Get started</em>. Online means heard within a
          minute. <em>Signal</em> reads Good, Fair or Weak. <em>Board settings</em> shows the full firmware version and MAC.
          Also a ROM board: <a className="underline" href="/help#combo-board">combined boards</a>.
        </p>
        <p>
          <strong>Firmware updates.</strong> Press <em>Update to &lt;version&gt;</em> on the card (several boards:
          tick <em>Select for update</em>), then confirm with your password (unless you turned that off in Settings).
          The card shows <em>downloading</em>, then <em>applying — do not power off</em>; a version that doesn&apos;t
          check in within 5 minutes is undone (<em>update failed</em>).
        </p>
        <p>
          <strong>Disk at startup.</strong> In <em>Board settings</em>, <em>Last disk</em> puts the
          board&apos;s disk back at power-up; <em>No disk</em> leaves the drive empty: the Amiga waits at its
          insert-disk screen until you tap a card or mount one. Press <em>Save to board</em>. A firmware update or a
          Wi-Fi drop keeps the disk. Needs firmware 1.18.1.
        </p>
        <p>
          <strong>Needs attention.</strong> The last error, a stuck start (<em>Previous start stopped at</em>,
          firmware 1.18.2) and a lost write share a strip (<em>Details</em>).
        </p>
        <p>
          <strong>Deleting a board.</strong> <em>Delete device…</em> in <em>Board settings</em> removes it; your disks stay.
        </p>
        <p>
          Running <a className="underline" href="/help#own-server">your own server</a>?
        </p>
        <GoodToKnow items={[
          'An update waits until no disk is mounted, the Amiga is on and the drive is idle.',
          'After updating to firmware 1.11.0, your router may give the board a new network address once.',
        ]} />
      </>
    ),
  },

  // Sources: rom-board-card.tsx (the list, running / ★ / not in ROM: / hidden in menu, the row and board ⋯ menus,
  // Arrange + Save to adapter, Add from ROM: with Boot once and the once tag, the free line, Remove asks when the board
  // holds the only copy; Files' Boot once on <board> on a ROM: row, pane.tsx),
  // card-look.ts romHeaderLine, job-words.ts (Board is offline / Amiga is off), menu-config.ts; the quick switch is
  // wifi-rom/BRINGUP.md + firmware/banner/banner.S (two resets 1-3 s apart, keys, 8 s countdown saves the default,
  // Help or the right button opens the boot menu: romswitch.c on_key).
  'rom-boards': {
    title: 'ROM boards',
    short:
      'A ROM board sits in the Amiga’s Kickstart socket and holds several Kickstarts. Its card lists them; choose which one boots from here or on the Amiga.',
    body: (
      <>
        <p>
          <strong>Pairing.</strong> Each board belongs to one Amiga, with its own card.{' '}
          <em>Pair a device</em> gives a code, then join the board&apos;s network <em>wifirom-…</em> (password{' '}
          <em>wifirom-setup</em>) and enter your Wi-Fi and the code.
        </p>
        <p>
          <strong>The card.</strong> <em>ROMs on the board</em> lists its Kickstarts in order: <em>running</em> is
          in use, ★ the default it boots at power-on; <em>not in ROM:</em> means the board holds the only copy. Each
          ⋯ menu has <em>Restart into it now</em>, <em>★ Make default</em>, <em>Move to top</em>, <em>Download</em> (or{' '}
          <em>Copy to ROM:</em>), <em>Remove from board</em> and the boot menu&apos;s name and hiding. Order and default
          changes wait in a bar until <em>Save to adapter</em>; <em>Arrange</em> lets you drag. <em>Add from ROM:</em> adds
          one of your ROMs without affecting the Amiga.
        </p>
        <p>
          <strong>Boot once</strong> (16-bit boards for now; in <em>Add from ROM:</em> or a ROM: row in Files)
          restarts the Amiga into a ROM without keeping it: tagged <em>once</em>, gone at the next reset, which boots
          the default. A ROM already on the board stays; Boot once only restarts into it.
        </p>
        <p>
          <strong>Adapter firmware:</strong> each adapter&apos;s version and update.
        </p>
        <p>
          <strong>When it can&apos;t take changes</strong> the card says why: <em>Board is offline</em>,{' '}
          <em>The board hasn&apos;t reported its ROMs yet</em>, <em>Amiga is off</em>, or <em>An adapter isn&apos;t
          answering properly</em>.
        </p>
        <p>
          <strong>On the Amiga.</strong> Press Ctrl+Amiga+Amiga twice, 1-3 s apart: a banner shows the next ROM. Resets or
          the arrow keys step on, 1-9 picks, Return boots, Esc keeps the current one; left alone for 8 s it
          boots the ROM shown and makes it the default. Help or the right mouse button opens the{' '}
          <a className="underline" href="/help#boot-menu">Boot menu</a>.
        </p>
      </>
    ),
  },

  // Sources: lib/files/rom-driver.ts (ROM: lists the org's ROMs with the boards holding each; a file copied in is
  // normalised by rom/layout.ts, so any dump layout is one ROM; rename at most 64 characters; delete; download
  // <name>.rom, byte-swapped or a 32-bit ROM's hi/lo halves (rom/burner.ts, api/roms/[id]/file); copies only, never moves; a copy from a board queues a fetch job), wifirom-driver.ts (WIFIROM: lists the
  // ROM boards, each its images in menu order with running/default marks; a copy in is an add job, a delete a remove
  // job; a board that can't take jobs is marked and refuses them, rom-files.ts boardMarks / job-words.ts).
  'rom-files': {
    title: 'ROM: and WIFIROM:',
    short:
      'In Files, ROM: holds your Kickstart files and WIFIROM: shows what each ROM board holds. Copying between them puts a ROM on a board or brings one back.',
    body: (
      <>
        <p>
          <strong>ROM:</strong> is your Kickstart library. Drop a Kickstart on it from your computer or copy one in from
          another place in Files; any dump layout is recognised, so a byte-swapped file becomes one ROM, and so do the two
          halves of a split pair copied together. Each row says which boards hold it, and offers Boot once on each 16-bit
          board for its machine. Rename, delete or download one
          here: as stored, byte-swapped for a burner, or a 32-bit ROM as its two chip halves. A ROM that isn’t an official Kickstart shows Machine: not set: pick 16-bit or
          32-bit and Set, because it reaches no board until you do.
        </p>
        <p>
          <strong>WIFIROM:</strong> lists your ROM boards, each in its own Amiga; open one to see its ROMs in menu order, marked running and
          default. Copy a ROM from ROM: onto a board to add it; delete one to take it off the board. Copy one from a board
          to ROM: and the board sends it back, so it arrives a little later.
        </p>
        <GoodToKnow items={[
          'ROMs are always copied, never moved: ROM: keeps your copy when a board gets one.',
          'A board that can’t take changes now (offline, or its Amiga off) is marked in the list with the reason, and refuses them until it can.',
          'A 16-bit board takes only 16-bit ROMs, and a 32-bit pair only 32-bit ones.',
        ]} />
      </>
    ),
  },

  // romnet from the web app and the ROM link details (2026-12-02). Sources: rom-net-setting.tsx + src/lib/rom/net.ts
  // (On | Off, the Adapter port A | B only when diag reports two fitted ports, ROM_NET_HINT, romNetStatus words, shown only when the board reports the switch, applied at once, the
  // console's `rom net on|off` still works on the main board and stands until the next save here); wifi-rom mainboard
  // net_setting.h (the seq kept with the switch; a combined board starts on); rom-link-details.tsx + link-details.ts
  // (per port: power, hello / list, missed in a row, link clock fast / slow / fell back, bus reads / late / switches,
  // adapter firmware and update; romnet: link, frames, NAT); rom_report.h rom_diag_t (sent with each status, at least
  // once a minute).
  romnet: {
    title: 'romnet, ROM link details and the ROM page',
    short:
      'romnet gives the Amiga a network through the ROM adapter and this board\u2019s Wi-Fi. Switch it on or off in Board settings, where ROM link details also shows how the adapters are doing.',
    body: (
      <>
        <p>
          <strong>romnet.</strong> With romnet <em>On</em>, the Amiga&apos;s romnet.device reaches your network through
          the ROM adapter: the Amiga is 10.42.0.2, its gateway and DNS 10.42.0.1, and Transfer can use it. Switch it in{' '}
          <em>Board settings</em> › <em>romnet</em> (a board with two adapter ports also asks which one) and{' '}
          <em>Save to board</em>; the board switches at once, no restart.
          The line under it says what the board does now: <em>On: the Amiga is on the network</em>, <em>On, waiting for
          adapter A to answer</em>, or <em>Off</em>, with <em>Waiting for the board</em> until it has taken your change.
        </p>
        <p>
          A board that holds a floppy drive and the ROM host starts with romnet on. On a ROM board the USB console&apos;s{' '}
          <em>rom net on</em> and <em>rom net off</em> still work, and stand until you save here again.
        </p>
        <p>
          <strong>ROM link details</strong>, folded at the foot of <em>Board settings</em>, shows each adapter port as the
          board last reported it: power, answers and misses, the link speed (fast, slow, or fell back after errors), the
          Amiga&apos;s ROM reads, the adapter&apos;s firmware, then romnet&apos;s traffic. It updates at least once a
          minute while the board is online.
        </p>
        <p>
          <strong>The ROM page.</strong> On a board that is both a floppy and a ROM board, the display editor&apos;s{' '}
          <em>Pages</em> shows the floppy page, the ROM page, or both taking turns (8 s and 4 s). The ROM page lists the
          Kickstart each adapter serves, the boot menu&apos;s default, the link speed and romnet.
        </p>
        <GoodToKnow items={[
          'romnet needs adapter firmware with romnet; an older adapter leaves it waiting.',
          'The switch appears once the board runs firmware that reports it.',
        ]} />
      </>
    ),
  },

  // The combined board (spec 2026-12-02): kind 'combo' (device-kind.ts hasFloppy/hasRom: the floppy's card and drives
  // plus the ROM section), its own firmware line (firmware-product.ts; none offered until it reports its board);
  // rev D's Power fact (floppy-power.ts, status "floppy":{"power":...}); the SWD rescue (wifi-rom mainboard
  // adapter_rescue.h: automatic only for an adapter whose flash holds no working firmware, with 5 V present, once per
  // power-on; fw-look.ts "rescuing over SWD… NN%"; the board is never stalled: a rescue runs in short steps).
  'combo-board': {
    title: 'Floppy and ROM in one board',
    short:
      'One board can be your WiFi floppy and your ROM board at once. Its card shows both together.',
    body: (
      <>
        <p>
          <strong>One card.</strong> A board running the combined firmware (<em>WiFiFloppy + ROM</em>) shows its drives
          and its <em>ROMs on the board</em> on one card. A floppy board that gets the combined firmware keeps its
          pairing, disks and settings. Its updates come from its own line, offered once the board has said which board
          it is. See <a className="underline" href="/help#boards">Boards</a> and{' '}
          <a className="underline" href="/help#rom-boards">ROM boards</a>.
        </p>
        <p>
          <strong>Power</strong> (rev D boards) says where the board takes its power from: <em>From the floppy power
          connector</em>, or, in amber, <em>Floppy power off: running from the ROM socket</em>. Then the board and its
          Wi-Fi still run from the Amiga&apos;s Kickstart socket; check the floppy power cable.
        </p>
        <p>
          <strong>Adapter rescue.</strong> A rev D board is wired to its ROM adapters and can put firmware back on one
          that has none working (an adapter update cut off half-way, say). It does that by itself, once per power-on,
          only while the adapter has power, and never over an adapter with working firmware. The card&apos;s{' '}
          <em>Adapter firmware</em> line reads <em>rescuing over SWD… NN%</em> while it runs; reset the Amiga when it
          is done. The floppy keeps working meanwhile.
        </p>
      </>
    ),
  },

  // Sources: rom-board-card.tsx (Show boot menu, Name on the Amiga… dialog, Hide/Show in the Amiga's menu, the
  // default can't be hidden, Start-up key… dialog and the row's F-key tag), rom-menu-setting.tsx + menu-config.ts (Title,
  // countdown choices 0/5/10/15/30/60 s, MENU_STARTUP_CHOICES bit set, start-up keys F1-F10 unique per board, saved only
  // while the Amiga is on; an adapter before 2026-11-28 refuses a trigger above 3, one from before the long reset above 15; the long reset: romswitch.c, BRINGUP #25), adapter menu_model.h (keys, mouse,
  // countdown, Set default keeps the menu and is saved however it ends), menu_layout.h (32 KB of chip RAM backed up and put back),
  // romswitch.c (a reset in the menu goes back; the running ROM is always listed), peek.S (start-up check; a watched key
  // waits for the keyboard, ~0.5 s more for a USB keyboard adapter; the menu wins over a ROM key). Bench: wifi-rom/BRINGUP.md 2026-11-28.
  'boot-menu': {
    title: 'Boot menu',
    short:
      'A menu on the Amiga for choosing which Kickstart to boot, in the look of the Early Startup screen. Its title, countdown, names and hidden ROMs are set from the card.',
    body: (
      <>
        <p>
          <strong>Opening it.</strong> <em>Show boot menu</em> in the card&apos;s ⋯ menu restarts into it. On the
          Amiga, press Help or the right mouse button in the banner, or hold your start-up choice. Some cards use these
          too, so <em>Hotkey for boot menu</em> (Board settings) offers: right button (default), left
          button, Help, Del, right button or Help, a long reset (Ctrl+Amiga+Amiga held), or off.
        </p>
        <p>
          <strong>Start-up keys.</strong> <em>Start-up key…</em> in a ROM&apos;s ⋯ menu gives it F1-F10, one ROM
          per key. Hold that key at power-on or reset to boot the ROM once; the default stays. Held with a menu
          key, the menu wins.
        </p>
        <p>
          <strong>Choosing.</strong> Up/Down, 1-9 or a click highlight; Return boots once. <em>Set default</em> (D)
          moves ★ and the menu stays. Esc or a reset goes back.
        </p>
        <p>
          <strong>The ROM: folder.</strong> On a 16-bit board, ROM: lists your ROMs for that Amiga, pages loading as
          you scroll. Those marked <em>on board</em> boot at once; others are fetched over Wi-Fi to boot once (K keeps
          one). Esc or <em>Cancel</em> goes back out of the folder; again leaves the menu.
        </p>
        <p>
          <strong>Settings.</strong> <em>Board settings</em> › <em>Boot menu</em> sets the title and countdown (off, or
          5-60 s); each ROM&apos;s ⋯ menu has <em>Name on the Amiga…</em> and <em>Hide from the Amiga&apos;s menu</em>.
          Kept per board, they work without Wi-Fi and reach it only while the Amiga is on.
        </p>
        <GoodToKnow items={[
          'The menu borrows 32 KB of chip RAM and puts it back; RAD: survives.',
          'USB keyboard adapter: press the key again after reset.',
          'Left button, Del, the long reset and start-up keys need the latest firmware: an older one refuses the left button and Del, and ignores start-up keys.',
        ]} />
      </>
    ),
  },

  // Sources (2026-11-30, wifirom#8 and #7): rom-menu-look.tsx (Layout List/Icons, the Colours presets and Custom's
  // four pickers rounded to 12-bit, Show: notes column / key hints line, the live preview from the board's ROMs and
  // menu-render.ts, the port of the adapter's menu_render.c), menu-config.ts MENU_COLOUR_PRESETS / MenuLook (stored and
  // sent only when not the default; the main board's job L/S/P and config 'WMN4', which older adapters refuse), adapter
  // menu_model.h (the icon layout's keys and clicks; the ROM: folder opens as a list), design
  // docs/superpowers/specs/2026-11-30-boot-menu-look-design.md.
  'boot-menu-look': {
    title: 'Boot menu look',
    short:
      'How the Amiga’s boot menu looks: a list or a row of ROM chip icons, its four colours and what it shows. Set in Board settings, with a preview.',
    body: (
      <>
        <p>
          <strong>Where.</strong> <em>Board settings</em> › <em>Boot menu</em> › <em>Look</em>. The preview below it
          draws the menu as the board will, from its own ROMs and names, with the Amiga&apos;s tall pixels.
        </p>
        <p>
          <strong>Layout.</strong> <em>List</em> is the Early Startup look. <em>Icons</em> shows up to four ROM chips in
          a row, each with its Kickstart version on the label and its name below; Left/Right or a click highlight, a
          double click or Return boots, and the arrows beside the row scroll it. The ROM: folder is the last icon and
          opens as a list.
        </p>
        <p>
          <strong>Colours.</strong> Pick <em>Kickstart 2.0</em> (the default), <em>Workbench 1.3</em> or <em>Dark</em>,
          or change any of the four: Background, Text, Light (bevel highlights and highlighted text) and Accent (the
          title bar and the highlight). The Amiga has 4 bits a channel, so a colour is rounded to the nearest it can show.
        </p>
        <p>
          <strong>Show.</strong> Turn off the notes column (list layout) or the key hints line at the bottom.
        </p>
        <GoodToKnow items={[
          'A look other than the default needs the board’s latest firmware; an older one keeps its old menu.',
          'Like the other menu settings, it reaches the board only while the Amiga is on.',
        ]} />
      </>
    ),
  },

  // Sources: nfc/fob-button.tsx (flow, 120 s wait, texts), devices/page.tsx:19,59 (Next-disk card, fw 1.6.0+),
  // HANDOFF tap-to-mount (5248-5296) and Next-disk card (4968-4971).
  // Reader line: lib/i2c-scan.ts describeI2cScan (wording, 0x28 / 0x24 PN532 / 0x3c-0x3d display), device-card.tsx;
  // firmware i2c_scan.h (boot scan only, fw 1.17.0). Two reader chips: firmware nfc_reader.h (Si512 at 0x28 first,
  // then a PN532 at 0x24, fw 1.18.0). Tag kinds: nfc_reader_priv.h nfc_classify (MIFARE Classic 1K; NTAG21x from
  // fw 1.18.1); the "not a disk tag" / "not supported" lines are nfc_ui.c's.
  // Wi-Fi networks (2026-11-15): board-settings.tsx > wifi-networks-setting.tsx, lib/wifi-networks.ts (texts, the
  // 2-minute open TTL, WIFI_SETUP_MINUTES), api/devices/[id]/wifi. Firmware: wifi_ctl.h (ten minutes, two more after a
  // check), main.c wifi_online_* (the AP beside the station; Save joins to check, saves, goes back; a disk in the
  // drive refuses open and remove; no Remove for the network in use), wifi_fallback.h (moving: 30 s link
  // down, or 2 min and 2 unanswered requests; only with another saved network a scan sees; back to an earlier one every 10 min when idle),
  // config_store.h CONFIG_NETS_MAX 4,
  // pairing-guide.ts (setup network name, password, address).
  'wifi-networks': {
    title: 'Wi-Fi networks',
    short:
      'A board keeps up to four Wi-Fi networks and joins whichever is there. Board settings lists them, removes one, and opens the board\u2019s setup page so you can add one.',
    body: (
      <>
        <p>
          <strong>The list.</strong> <em>Board settings</em> shows each saved network as <em>Connected now</em> or{' '}
          <em>Saved</em>. Only the names reach this app; passwords stay on the board. <em>Remove</em> takes one off,
          except the one in use and the last one left.
        </p>
        <p>
          <strong>Adding one.</strong> Press <em>Add a network</em>: the board opens its setup page for 10 minutes
          and stays online. Join its Wi-Fi <em>wifi-floppy-…</em> (password <em>wififloppy</em>) from a phone; the page
          opens by itself, or go to <em>http://192.168.4.1</em>. Enter the name and password and press <em>Save</em>.
          The board joins the network to check it, so its setup Wi-Fi goes away, usually for under a minute (up to
          about 3 minutes if none answers, then the board restarts); it then saves it and goes back.
          Press <em>Done</em> there, or <em>Close setup page</em> here, when finished.
          Change a password the same way.
        </p>
        <p>
          <strong>Moving between them.</strong> If the network in use goes away for 30 seconds, or stays up but
          the board can&apos;t reach this app for 2 minutes, it moves to another saved
          network in range, or keeps trying. When it is idle (no disk in, DF1 not on Network), it goes back to a
          network higher in its list once that returns.
        </p>
        <p>
          <strong>No network at power-on.</strong> The board opens its setup page but keeps trying while nobody is on
          it. The card then says what failed.
        </p>
        <p>
          Add a phone hotspot at home, before you need it: switch on its 2.4 GHz or compatibility mode first.
        </p>
        <GoodToKnow items={[
          'Eject the disk first: the board doesn\u2019t change its saved networks while a disk is in it.',
          'A board with older firmware says so here; update it to manage its networks.',
        ]} />
      </>
    ),
  },
  nfc: {
    title: 'NFC cards',
    short:
      'Stick an NFC sticker or fob on a real floppy case, link it to a disk here, and tapping it on the board mounts that disk. A Next-disk card instead moves whatever is mounted to its next disk.',
    body: (
      <>
        <p>
          <strong>Linking a tag.</strong> Use MIFARE Classic 1K tags or NTAG213, NTAG215 or NTAG216 stickers. A
          blank one shows &ldquo;Tag: not a disk tag&rdquo;; any other kind shows &ldquo;Tag: not supported&rdquo;.
          Press the NFC button on a disk — it only appears when one of your boards has
          an NFC reader. Pick the disk and the board, then hold the tag on that board&apos;s reader within two
          minutes. Lift any tag that is already on the reader first: the board never writes to a tag that was lying
          there when you started.
        </p>
        <p>
          <strong>Tapping.</strong> Tapping a tag mounts its disk; tapping the disk already in the drive does
          nothing. The tag keeps working after the Amiga has saved to that disk.
        </p>
        <p>
          <strong>Next-disk card.</strong> Write one with <em>Write a Next-disk card</em> on the Devices page. Tapping
          it moves a multi-disk game on to its next disk.
        </p>
        <p>
          <strong>Readers.</strong> Modules with an Si512 chip (address 0x28) work. PN532 modules (0x24) are new
          and still being tested; restart the board after connecting one. With both fitted, the Si512 is used.
        </p>
        <p>
          <strong>No reader found?</strong> <em>Board settings</em> on the board&apos;s card says what answered at
          start-up; an amber dot on its button means no reader. Check the wires, then restart the board.
        </p>
        <GoodToKnow items={[
          'Next-disk cards need board firmware 1.6.0 or newer.',
          'The reader line in Board settings needs firmware 1.17.0 or newer.',
          'A PN532 reader needs firmware 1.18.0 or newer.',
          'NTAG stickers need firmware 1.18.1 or newer.',
        ]} />
      </>
    ),
  },

  // Sources: drive-chips.ts:14-18 (preload texts), next-disk-button.tsx, drive-chips.tsx:332,
  // HANDOFF next disk (4960-4991) and the swap gate (4811-4880: 3 s idle, 20 s forced, OLED text).
  // The empty second: wifi-floppy/firmware/src/swap_phase.h (SWAP_EMPTY_MS 1000, DF0 and DF1, every disk-over-disk
  // change; fw 1.15.0); trackdisk then reports the insertion at its next change check, up to ~2.5 s later.
  'next-disk': {
    title: 'Next disk and preloading',
    short:
      'Next disk steps a multi-disk game on to its next disk, in the disk set’s order. The board loads that disk ahead of time, so the swap is close to instant.',
    body: (
      <>
        <p>
          Use the <em>Next: disk N</em> button on the board&apos;s card, the drive menu, or a Next-disk card. After the
          last disk it wraps around to the first.
        </p>
        <p>
          <strong>Preloading.</strong> The line under the board shows <em>Disk N ready (instant swap)</em>,{' '}
          <em>Disk N loading…</em> or <em>Disk N not preloaded yet</em>. The board only preloads when it has nothing
          else to do, such as saves still to send or an update.
        </p>
        <p>
          <strong>Why a swap sometimes waits.</strong> After a save, the Amiga goes on writing for a moment. Taking
          the disk away then would damage it, just like ejecting a real floppy with the drive light on. So the board
          swaps only when the drive light is off and nothing has been written for 3 seconds. When you tap a Next-disk
          card during that wait, its display shows <em>Saving, then 2/3</em> (the next disk, of how many) for a moment.
        </p>
        <p>
          <strong>The empty second.</strong> When one disk replaces another, the board shows the Amiga an empty drive
          for about a second first, as a real swap would. A <em>Please insert volume</em> request then closes by
          itself. Before firmware 1.15.0 you may have to click <em>Retry</em>.
        </p>
        <GoodToKnow items={[
          'If the drive stays busy without writing (some games keep the motor running), the board swaps anyway after 20 seconds of quiet.',
        ]} />
      </>
    ),
  },

  // Sources: history-panel.tsx (labels, Restore dialog, mounted refusal), disk-history/history.ts:98-107,
  // HANDOFF write-back (3188-3215), restore (2975-2982), re-dating (4813-4863, volume-date.ts),
  // restore-dialog.tsx, disk-files-look.ts (openByDefault), docs/superpowers/specs/2026-10-25-phase-c4-disk-files-design.md §7.
  'write-back': {
    title: 'Saves and the time machine',
    short:
      'When the Amiga saves to a writable disk, the change is sent here and kept as a new version. The History lists every version, and you can browse or restore any of them.',
    body: (
      <>
        <p>
          A save arrives a few seconds after the Amiga stops writing. If you eject or swap sooner, the board finishes
          sending first. Each version in the History says where it came from: <em>As uploaded</em>,{' '}
          <em>Edited in browser</em>, <em>Amiga: &lt;board&gt;</em> or <em>Restored to version N</em>.
        </p>
        <p>
          Open a version in the History to see what changed. <em>Browse</em> shows that version&apos;s files,
          read-only; above them, <em>Restore this version</em> makes it current again and <em>Back to current</em>{' '}
          returns. <em>Restore…</em> in the History does the same and asks first.
        </p>
        <p>
          <strong>Restore</strong> adds the old version back as the newest one. Nothing is thrown away, so you can
          restore forward again. A disk that is mounted on a board can&apos;t be restored — eject it there first.
        </p>
        <p>
          <strong>Undo</strong> after changing a disk&apos;s files in the browser is a restore of the version before.
          A move between two disks has no Undo. Undo is refused once anything else has changed the disk, such as an
          Amiga save, or while it is in a drive; use the History then.
        </p>
        <p>
          <strong>Why a restored disk gets a new date.</strong> The Amiga recognises a disk by its creation date and
          name. If a restored disk looked exactly like the one it remembers, it could write its old memory of that
          disk back onto it. So a restore moves the disk&apos;s creation date on by one tick (a fiftieth of a second),
          and the Amiga treats it as a different disk.
        </p>
        <GoodToKnow items={[
          'Because of that date, a restored disk is not byte-for-byte the old version.',
          'Disks that are not standard AmigaDOS, such as many games, are restored exactly.',
        ]} />
      </>
    ),
  },

  // Sources: write-protect-toggle.tsx:38 (labels + tooltips), catalog.ts:142 (default protected),
  // HANDOFF write protect (1900-1901, 3113-3125, 3199-3202), disk-row.tsx:155-159 (HFE).
  'write-protect': {
    title: 'Write protection',
    short:
      'Writable lets the Amiga save to this disk, and each save becomes a new version here. Protected makes the disk read-only for the Amiga, like sliding the tab on a real floppy.',
    body: (
      <>
        <p>
          New disks start <em>Protected</em>. The setting belongs to the disk, so it goes with the disk to whichever
          board mounts it.
        </p>
        <p>
          You can change it while the disk is mounted: the board tells the Amiga the disk was taken out and put back,
          so the Amiga notices the new setting.
        </p>
        <GoodToKnow items={[
          'The board can also protect a disk by itself, when this site refuses its saves (for example because the disk was changed here meanwhile). It stays protected until the disk is mounted again.',
          'HFE disks are always read-only.',
        ]} />
      </>
    ),
  },

  // Sources: disk-set-section.tsx:166-175 (header texts), add-disks-dialog.tsx, disk-set-menu.tsx:58-100,
  // ingest/set-suggestion.tsx (shown in library-ingest/library-tray.tsx), card-mount-button.tsx:211, HANDOFF disk sets (4902-4941), disk-label.ts (the OLED name).
  'disk-sets': {
    title: 'Disk sets',
    short:
      'A disk set is a title with several disks, such as a multi-disk game or a Workbench install. Its order is the order Next disk steps through.',
    body: (
      <>
        <p>
          <strong>Making a set.</strong> When you add loose disks that seem to belong together, the tray at the bottom
          of the Library suggests <em>These N disks look like one set</em>. You can also use <em>Add disks…</em> on a title, choose{' '}
          <em>Add to a disk set…</em> from a single disk&apos;s menu, or drag one library card onto another.
        </p>
        <p>
          <strong>Ordering.</strong> Press <em>Reorder</em> and drag, or use the ⋯ menu&apos;s <em>Move up</em>,{' '}
          <em>Move down</em> and <em>Move out of set</em>. Once you have arranged a set yourself, automatic renumbering
          leaves it alone.
        </p>
        <p>
          <strong>Mounting.</strong> <em>Mount…</em> in a set&apos;s ⋯ menu asks which disk, and which board if you have
          more than one. The pencil by the set&apos;s name renames it.
        </p>
        <p>
          <strong>On the board&apos;s screen.</strong> A mounted disk of a set shows as <em>2/13</em> followed by its
          name, such as <em>2/13 Locale</em>: the disk&apos;s Amiga volume name, else the name of the file you
          uploaded, without its extension. The screen has room for about 16 characters of it. Firmware before 1.15.0
          shows <em>Disk 2/13</em> instead.
        </p>
      </>
    ),
  },

  // Sources: create-adf.tsx:181 (HD, Kickstart 3.x), hfe/messages.ts (texts), extract-action.tsx,
  // HANDOFF HD (5000-5100), HFE long tracks (5326-5413), copy protection (1553-1569).
  'hd-hfe': {
    title: 'HD disks and HFE images',
    short:
      'HD disks hold 1.76 MB and need Kickstart 3.x on the Amiga. HFE images store a disk as its raw magnetic signal, so they can hold games an ordinary ADF cannot, but they are play-only.',
    body: (
      <>
        <p>
          <strong>HD disks.</strong> Create one from <em>Create ADF</em>, or upload one. They mount only on boards that
          can play HD; saving to them needs board firmware 1.5.0 or newer.
        </p>
        <p>
          <strong>HFE images.</strong> Some games use tracks longer or stranger than a normal disk&apos;s (Turrican is
          one), which an ADF cannot hold. An HFE image keeps them. Only HFE v1 Amiga disks are taken: v3 and
          non-Amiga images are refused when you add them. If a board&apos;s firmware is too old for a disk&apos;s
          longest track, mounting it says so.
        </p>
        <p>
          <strong>Extract as ADF</strong> makes an ordinary, editable ADF copy of an HFE disk, when every part of it
          is standard AmigaDOS. Otherwise the disk is marked play only.
        </p>
        <GoodToKnow items={[
          'A copy-protected original can boot from an ADF and still not be complete: the protection check can fail quietly later in the game. A version with the protection removed avoids that.',
          'Weak-bit copy protections are not supported.',
        ]} />
      </>
    ),
  },

  // Sources: docs/superpowers/specs/2026-12-01-quick-boot-design.md; quick-boot.ts (QUICK_BOOT_MOUNTED, the row's words),
  // quick-boot-row.tsx (Empty, Saving to board…, Stored on board, A newer version exists, Update, Remove), drive-box.tsx
  // (Set as quick boot disk), quick-boot-store.ts (pins the version in the drive; a deleted disk empties the slot).
  'quick-boot': {
    title: 'Quick boot',
    short:
      'A board can keep one disk in its own memory and put it in DF0 every time the Amiga is switched on, before Wi-Fi connects. Handy for a rescue disk when the Amiga will not boot from its hard disk.',
    body: (
      <>
        <p>
          Put the disk in DF0 from the Library, then press <em>Set as quick boot disk</em> on the board&apos;s card. The
          card&apos;s <em>Quick boot</em> row names the disk and says <em>Saving to board…</em> until the board has stored
          it, then <em>Stored on board</em>. It is normally <em>Empty</em>, and an empty slot changes nothing.
        </p>
        <p>
          From then on the disk is in DF0 at every power-on, even with no Wi-Fi or no server, and it is read-only: a save
          to it fails as on a write-protected floppy. The card shows <em>Quick boot · read-only</em> while it is in the
          drive. Mounting another disk replaces it until the next power-on, when the quick boot disk is back.
        </p>
        <p>
          The board keeps the version you set, so later saves to the disk do not change it. When there is a newer one the
          row says <em>A newer version exists</em>; press <em>Update</em> to store that instead. <em>Remove</em> empties
          the slot.
        </p>
        <GoodToKnow items={[
          'Deleting the disk empties the slot. A board removed from your account empties it when it is paired again, so a new owner never boots your disk.',
          'With an original drive plugged in as DF0 (rev C boards), the quick boot disk boots only when the board is DF0.',
        ]} />
      </>
    ),
  },

  // Sources: display-editor.tsx, drive-glass.tsx, live-display.ts, display-editor-geometry.ts:172-178 (status texts), HANDOFF 3ax;
  // panel chips and the boot-time check: wifi-floppy/firmware/src/ssd1306.c (detect_sh1106, ssd1306_init), HANDOFF 3az.
  // NFC icon: display.c draw_nfc (present / struck = absent / inverted = write armed), main.c ui.nfc (armed wins,
  // then g_nfc_reader), display_layout.h EL_NFC (in no default), display-layout.ts NFC_ELEMENT_FIRMWARE 1.10.0,
  // display-editor.tsx withNfc (hidden by default; not offered below 1.10.0), display-store.ts (server refuses it).
  // Status icon: display.c STATUS_ICON (hourglass, mast, wifi arcs blinking, empty floppy, magnifier, filled
  // floppy, triangle blinking; downloading = draw_status_icon filling the empty floppy bottom-up with the percent,
  // full only at 100 %), display_layout.h STATUS_OPT_ICON (opt 1; the word in every default),
  // display_layout_for (built-in screens take the icon), display-layout.ts STATUS_ICON_FIRMWARE 1.15.0.
  // Rotation (1.17.0): oled_cmds.c (A0/C0 in the controller, every screen turns), display_layout.h
  // REC_ROTATION, display-editor.tsx (Rotation select, reset keeps the turn), drive-glass.tsx (stripRotation), route.ts tooOldReason.
  // Wi-Fi marks: display.c draw_wifi (bars < 0: bare dot, one thin strike; no_server: bold X over the arcs), main.c
  // g_ui_no_server from wifi_fallback.h wfb_no_server (first unanswered request or a link drop, until an answer).
  // Track counter side arrow (1.18.0): display.c track_text ("42" arrow "79", down = side 0, up = side 1).
  // The 1.17.0 head element (id 10) was withdrawn; stored layouts that name it lose it silently.
  display: {
    title: "The board's display",
    short:
      "Choose the panel fitted to the board and arrange what its screen shows. The preview is drawn by the board's own code, so it matches the real panel pixel for pixel.",
    body: (
      <>
        <p>
          Each board&apos;s card shows its screen, drawn from its layout and last reported disk. Press the screen, or <em>Change display</em> in <em>Board settings</em>, to edit it.
        </p>
        <p>
          Pick the <em>Panel</em> (128×32 or 128×64) and drag elements into place, shown or hidden, at 1× or 2×.{' '}
          <em>Preview as</em> shows other situations. <em>Rotation</em> 180° turns every screen for a board mounted
          upside down; previews stay upright.
        </p>
        <p>
          The <em>Track</em> counter reads cylinder, a side arrow, then the last cylinder, as{' '}
          <em>42↑79</em> or <em>42↓79</em>: up is side 1, down side 0. The <em>NFC</em> element, hidden until you tick it, shows
          the NFC reader (struck through when none is found, inverted while a tag write waits). The <em>Wi-Fi</em>{' '}
          signal shows a bold X while the board can&apos;t reach this app.
        </p>
        <p>
          The <em>Status</em> shows <em>as</em> a word or an icon: an empty or filled floppy, filling while
          downloading, blinking arcs while connecting, a blinking triangle on error.
        </p>
        <p>
          After <em>Save to board</em> it reads <em>Waiting for the board</em>, then <em>Applied on the board</em> or why the
          board refused it. <em>Cancel</em> discards unsaved changes;{' '}
          <em>Reset to default</em> restores the standard layout and keeps the rotation.
        </p>
        <p>
          Your layout is used while a disk runs; other screens use the standard layout, with your status choice. A
          board with ROM adapters adds <em>Pages</em> (<a className="underline" href="/help#romnet">romnet</a>).
        </p>
        <GoodToKnow items={[
          'Display layouts need board firmware 1.7.1 or newer; the NFC icon 1.10.0; the status icon 1.15.0; rotation 1.17.0; the side arrow 1.18.0.',
          '0.91" (128×32) and 0.96" (128×64) panels use the SSD1306 chip; most 1.3" (128×64) panels the SH1106, which needs firmware 1.7.4 or newer.',
          'Unplug the board before changing its panel: it detects the chip only at start-up.',
        ]} />
      </>
    ),
  },
  // Network (PaulaNET): spec 2026-10-12 §1 (one setting, three values).
  // Sources: control texts and override buttons "Switch on anyway…" / "Yes, I have removed the other DF1 drive
  // — switch DF1 on": plan docs/superpowers/plans/2026-10-08-df1-second-drive.md Task 21 (second-drive-setting.tsx
  // runs after this task and must keep them identical); src/lib/second-drive.ts (SECOND_DRIVE_FW 1.9.0,
  // DF1_SEEN_REASON, saveSecondDrive refuses unless override; off is never refused); firmware: DF1 always
  // write-protected -> saves fail as "write-protected" (bench 2026-10-09 `echo >df1:x`); restart: Kickstart reads
  // drive IDs at every reset (Task 19; bench: DF1 survives Ctrl-Amiga-Amiga; switching off while running leaves an
  // empty, write-protected DF1 until the restart); device_client.c dc_df1_want (only the verified next disk; after
  // Next disk DF0 changes at once, DF1 empty ~4 s on the bench, 4.1 s measured); big boxes: spec
  // docs/superpowers/research/2026-10-08-df1-second-drive.md §2 (second internal drive is DF1, external port is DF2,
  // J1 has no SEL2) -- from the spec, not the bench. Kickstart 1.3 deliberately not mentioned (not bench-verified).
  // "cold or warm": a warm restart re-reads the live setting; a cold one (the board is powered by the Amiga) reads
  // the board's stored setting, which main.c's DF1 store block writes once both drives are empty OR the Amiga is idle
  // with a disk in (drive_store_should_write/drive_store_idle: both motors off and no write activity for 3 s, no
  // unsent saves; Ruling R17, final review C1) -- so seconds after the change, with the drive light off. Bench: Task
  // 24's store step. Older firmware (I2): 1.8.x boots with the stored DF1 setting and reports the disk DF1 serves,
  // but cannot take a change -- second-drive.ts DF1_ON_OLD_FIRMWARE, shown when df1Sha256 is non-null.
  // HD next disk: device_client.c dc_df1_want (returns SLOT_NONE for SLOT_KIND_ADF_HD unless _df1_hd_ok) and
  // wifi-floppy/firmware/CMakeLists.txt:181 WF_DF1_HD OFF (decision D2: DF1's buffer is DD-only) -> DF1 stays empty.
  // DF1 any disk (spec 2026-10-14; A4 2026-10-23): "Next disk of the set" and "Any disk" are both stored 'df1'; Mount offers DF0/DF1 (mount-action.tsx,
  // card-mount-button.tsx), standard DD only, Eject DF1 on the card (second-drive-setting.tsx), fw 1.12.0
  // (df1-pick.ts DF1_PICK_FW); a pick works with DF0 empty and survives DF0 changes (device_client.c dc_df1_want).
  'second-drive': {
    title: 'Second drive (DF1)',
    short:
      'The board can also be your DF1: it holds the next disk of the set, or a disk you mount into DF1, so games that read a second disk from DF1 need no swapping. Off unless you switch it on.',
    body: (
      <>
        <p>
          Open <em>Second drive (DF1)</em> on the board&apos;s card with its arrow and choose <em>Next disk of the set</em>:
          DF1 holds the next disk of the set (an HD disk leaves it empty, as do the few seconds after <em>Next disk</em>). The other
          radios are <em>Off</em>, <em>Network (PaulaNET)</em> and <em>Any disk</em>.
        </p>
        <p>
          Or choose <em>Any disk</em> and mount a disk of your choice into DF1: press <em>DF1</em> beside <em>DF0</em> where you
          mount a disk. DF1 keeps it whatever DF0 does, until <em>Eject DF1</em> or <em>Next disk of the set</em>; then it
          follows the set again. Standard DD disks only.
        </p>
        <p>
          It takes effect when the Amiga restarts, cold or warm: switch it off and on, or press Ctrl-Amiga-Amiga.
        </p>
        <p>
          Use it only when no other drive is DF1: no external drive on an A500, A600 or A1200, no second internal
          drive on an A2000, A3000 or A4000 (the external port there is DF2). If the board has seen another DF1, the
          setting refuses to switch on; after removing that drive, use <em>Switch on anyway…</em>.
        </p>
        <p>
          <strong>Drive numbers.</strong> On an external port the board is DF1 + DF2, or DF2 + DF3 on a big box.
          Set it in <em>Board settings</em>.
        </p>
        <GoodToKnow items={[
          'DF1 is read-only: saving to it fails as write-protected. Saves to DF0 follow that disk’s own write protection.',
          <>The choice <em>Network (PaulaNET)</em> uses DF1 for networking instead: see{' '}
            <a className="underline" href="/help#network">Amiga networking</a>.</>,
          'DF1 needs board firmware 1.9.0 or newer, and Any disk needs 1.12.0; Network needs 1.11.0. Older firmware keeps the DF1 setting it had, and the card says DF1 is on while it holds a disk; install 1.9.0 or newer to switch it off.',
        ]} />
      </>
    ),
  },
  // Original drive (rev C, 2026-11-19). Sources: wifi-floppy/hardware/rev-c/README.md "Original drive connector";
  // src/lib/orig-drive.ts (ORIG_DRIVE_OPTIONS, ORIG_DRIVE_HINT, ORIG_DRIVE_APPLIES, origDriveStatus texts,
  // ORIG_DRIVE_ACTIVE_REASON); operator ruling 2026-11-19 (power-on only, never live); recordStatus in
  // src/lib/mount.ts (drive_base 1 when it starts being used, 0 when it stops); drive-numbers-store.ts (refused while
  // in use); orig-drive-setting.tsx (shown only when the board reports the expander).
  'orig-drive': {
    title: 'Original drive',
    short:
      'A rev C board can keep your Amiga’s own floppy drive working: plug it into the board’s EXT DRV connector and it stays DF0. Auto unless you switch it off.',
    body: (
      <>
        <p>
          The setting is under <em>Original drive</em> in <em>Board settings</em>, and only boards with the EXT DRV
          connector show it. With <em>Auto</em>, a drive plugged into EXT DRV when the Amiga is switched on is DF0, and the
          board answers as DF1, with its second drive as DF2. With <em>Off</em> the original drive is never used and the
          board is DF0 and DF1 as usual.
        </p>
        <p>
          The board looks for the drive only when the Amiga is switched on, and a change of setting waits for that too:
          a warm restart (Ctrl-Amiga-Amiga) changes nothing. The status line says what the board does now:{' '}
          <em>In use as DF0</em>, <em>No drive found at power-on</em>, <em>Off</em>, or <em>Drive found, not in use until
          the Amiga is switched on again</em>.
        </p>
        <p>
          <strong>Drive numbers.</strong> While the original drive is in use, <em>Drive numbers</em> shows DF1 + DF2 and
          cannot be changed. When it stops being used, the board goes back to DF0 + DF1.
        </p>
        <GoodToKnow items={[
          'Plug or unplug the original drive only with the Amiga switched off.',
          <>The board&apos;s second drive still works, as DF2: see{' '}
            <a className="underline" href="/help#second-drive">Second drive</a>.</>,
        ]} />
      </>
    ),
  },

  // Sources: spec docs/superpowers/specs/2026-10-12-paulanet-phase3-network-setting-design.md §1-§5, §8; the
  // setting and checklist texts in second-drive-setting.tsx / network-checklist.ts; DF0 empty or changing: plan
  // 2026-10-12 ruling 6 (SLOT_NET, psram_image.h; the poll sends the driver disk in Network mode with or without a
  // disk in DF0 -- as `next` before fw 1.12.1, as DF1's pick `df1` from 1.12.1, NET_PICK_FW),
  // bench Task 14 Steps 5 and 14b;
  // numbers: HANDOFF 3bi (47.5 KB/s alone, 24.4 KB/s during a DF0 copy, router pings 204-545 ms, avg ~250);
  // the steps: tools/paulanet-disk/Install and ReadMe; download: api/paulanet-disk/route.ts; Rob's permission:
  // third-party/paulanet/PERMISSION.md. Mouse: the driver busy-polls at priority 1 (HANDOFF 3bi, not yet measured).
  // LZ4: spec 2026-10-18 (fw 1.16.0, the variant on the driver disk). One IP (the Amiga shares the board's address;
  // a network switch takes the Amiga offline for a few seconds; a static address is kept): firmware pnet_shared.h,
  // operator ruling 2026-11-16.
  network: {
    title: 'Amiga networking (PaulaNET)',
    short:
      'Put your Amiga on your network through the board’s Wi-Fi, with the board as drive DF1. It uses Rob Smith’s PaulaNET driver and a TCP/IP stack on the Amiga.',
    body: (
      <>
        <p>
          Open <em>Second drive (DF1)</em> on the board&apos;s card, choose <em>Network (PaulaNET)</em>, then restart
          the Amiga. DF1 then holds the PaulaNET driver disk, whatever is in DF0. You need a TCP/IP stack such as
          AmiTCP_NG or Roadshow, and no other drive answering as DF1. If the board has seen another drive answer as DF1, the
          setting refuses to switch on; once you have removed that drive, override it with <em>Switch on anyway…</em>.
        </p>
        <p>
          <strong>Two steps.</strong> Open DF1 and double-click <em>Install</em>: it finds your boards (a WiFi floppy, a wifirom,
          or both) and adds each network to S:User-Startup. Then type <code>AddNetInterface eth0</code> in a Shell. The card&apos;s
          checklist shows the driver disk, the driver, and the Amiga&apos;s address.
        </p>
        <GoodToKnow items={[
          'The Amiga shares the board’s IP address; a Wi-Fi network change takes it offline briefly. A fixed address on the board’s network is kept.',
          'Expect about 45 KB/s, about half that during a DF0 copy, and pings of about 250 ms.',
          'The mouse may feel slower while the driver runs.',
          'DF0 can be empty (an Amiga starting from a hard drive), and changing its disk does not interrupt the network.',
          'Needs board firmware 1.11.0 or newer.',
          <>For a real floppy or an emulator, <a className="underline" href="/api/paulanet-disk">download the PaulaNET driver disk</a>.</>,
          'With board firmware 1.16.0, the driver compresses with LZ4: what the Amiga receives on every Amiga, and what it sends on a 68020 or faster. Already-compressed files travel as before. If you installed PaulaNET before, run Install again from the driver disk in DF1 to get it.',
          'PaulaNET is by Rob Smith (RobSmithDev), used with his permission. The driver disk carries WebFloppy’s LZ4 build of his driver.',
        ]} />
      </>
    ),
  },

  // Sources: Files spec 2026-10-29 §4.2-§4.3, §5; increment 2 rulings (STASH: keeps no versions, archives stay one file
  // and open read-only), increment 3 rulings R1-R8 (NET: rows, Delete cancels or clears, no move into NET:, the key on
  // the board's row), increment 4 R8 (the "dropped" mark); stash-drop-zone.tsx (the zone's title, Paste a URL),
  // stash-driver.ts (marks: dropped, no board mark since 2026-11-01; "kept 30 days"), net-driver.ts (boards on XFER_FW, `key ABCD`),
  // amiga-upload-limits.ts (500 files, 256 MB, 30 days, 4 MB), stash-paths.ts (20 MB), send-limits.ts (4 MB, 1,000, 128 MB);
  // net-driver.ts remove (Delete cancels a waiting or sending row), stash url/route.ts (a pasted URL is source 'browser').
  'stash-net': {
    title: 'STASH: and NET:',
    short: 'STASH: keeps loose files for 30 days: what you drop on the Files page and what your Amiga sends. NET: holds what waits to go to each board’s Amiga.',
    body: (
      <>
        <p>
          <strong>STASH:</strong> Drop files, folders, .lha or .zip on <em>Drop files into STASH:</em>, or paste a URL.
          Files your Amiga sends with Transfer land here too; files you dropped or fetched from a pasted URL are marked
          <em>dropped</em>. Make folders, rename, protect and comment as on a disk.
        </p>
        <p>
          <strong>Archives.</strong> An .lha or .zip stays one file. <em>Open</em> shows what is inside, read-only; copy
          files out to use them.
        </p>
        <p>
          <strong>Disk images.</strong> <em>Add to library</em> makes an ADF, DSK, ADZ, DMS, DMZ or HFE file a library disk.
        </p>
        <p>
          <strong>NET:</strong> lists your boards on firmware 1.15.0 or newer. Copy files or folders into a board&apos;s{' '}
          <em>Queue</em> to send them to its Amiga: each waits there until Transfer takes it, marked waiting, sending, delivered or failed (or expired after 24 hours).
          Delete cancels a file still waiting or sending, or clears a finished one. Its Amiga&apos;s volumes are listed beside
          Queue: see <em>The Amiga’s disks</em>. On firmware 1.19.0 or newer a board&apos;s row shows
          four digits of its key (<em>key AB12</em>), the digits Transfer shows.
        </p>
        <GoodToKnow items={[
          'STASH: holds up to 500 files or 256 MB for your organization, and keeps each file 30 days. A file can be 20 MB from your computer, 4 MB from the Amiga.',
          'Up to 4 MB a file, and 1,000 files or 128 MB waiting for one board.',
          'Nothing is copied out of a board’s Queue, and a copy into it leaves the original where it was.',
          'STASH: keeps no versions: a delete there cannot be undone.',
        ]} />
      </>
    ),
  },

  // Sources: NET: volumes specs 2026-10-30 (§2.3 the Read switch, §4.3-4.6 browsing, the 2-minute cache, Refresh) and
  // 2026-10-31 (§2.4 the Write switch, §4.1-4.2 the writes, Delete always asks, the .info goes along, write-protected in
  // words; §9 a Move removes only what it copied and keeps a drawer something new is in); plan 2026-11-01-transfer-2-7
  // (the "Web App: Read Write" row, unticking Write stops a copy onto a volume, the commodity, CX_POPUP, ctrl alt w);
  // tools/receive/README.md; src/lib/files/view.ts paneHelpTopic (a board's volumes open this topic).
  'amiga-disks': {
    title: 'The Amiga’s disks',
    short: 'Inside a board under NET:, the Amiga’s own volumes: open drawers and copy files off them, and, when Transfer allows it, copy onto them, make drawers, rename and delete.',
    body: (
      <>
        <p>
          <strong>Read and Write.</strong> Transfer&apos;s window has one row, <em>Web App: Read Write</em>.{' '}
          <em>Read</em> lets the web app list the Amiga&apos;s volumes and copy files off them (firmware 1.22 and
          Transfer 2.3 or newer). <em>Write</em> also lets it change them (Firmware 1.23 and Transfer 2.5): Copy and Move
          onto a volume, Makedir, Rename, Protect, comments and Delete. Both stay off until you tick them; Transfer
          remembers them. Makedir also adds the default drawer icon (firmware 1.24, Transfer 2.9).
        </p>
        <p>
          <strong>Browsing.</strong> Inside a board, NET: lists its volumes, then its <em>Queue</em>. Each drawer takes a
          few seconds to read; one read in the last 2 minutes opens at once and says when it was read.{' '}
          <em>Refresh</em> (Ctrl-R) reads it again.
        </p>
        <p>
          <strong>Moves and deletes.</strong> Delete always asks, and cannot be undone; the .info goes along. A Move
          removes only what it copied (off a volume it needs Transfer 2.6): a file saved into the source meanwhile is
          kept, and the Move says so. A write-protected disk is said in words.
        </p>
        <p>
          <strong>Starting Transfer.</strong> Transfer 2.7 is a commodity: double-click its icon, or copy Transfer and
          Transfer.info into SYS:WBStartup to start it with Workbench (with the tool type CX_POPUP=NO it starts hidden);
          running <em>Install</em> again updates that copy too.
          Ctrl-Alt-W shows its window, the close gadget hides it, and Exchange shows, hides or quits it.
        </p>
        <GoodToKnow items={[
          'Unticking Write while a file is being copied onto a volume stops it: the old file stays as it was, and the copy fails with “Writing is off in Transfer”. Files going into Transfer’s own folder carry on.',
          'Write needs Read: unticking Read stops both.',
          'A drawer lists its first 1,000 entries.',
        ]} />
      </>
    ),
  },

  // Sources: spec docs/superpowers/specs/2026-10-25-phase-c3-upload-design.md §2.2; docs/superpowers/specs/2026-10-16-paulanet-phase4-send-to-amiga-design.md §1 (D4 limits, D8 never
  // overwrite, D9 accepted risk), §4 (the Upload page column, Browse Send, Send .adf), §5 (Receive, now Transfer, and Install);
  // src/lib/send-limits.ts (XFER_FW, limits), src/lib/send-ui.ts (the words), tools/paulanet-disk/Install;
  // plan 2026-10-17 ruling R1 (1.15.0); Files spec 2026-10-29 §4.3, §5.1 and increment 3 rulings R1-R7 (the Send drop
  // zone, NET:/<board> rows, copies into NET:, Delete cancels or clears, no Retry), src/lib/send-ui.ts (transferState).
  // The Upload page and its Staging list retired with increment 3.
  send: {
    title: 'Sending files to the Amiga',
    short:
      'Send files from your computer, or from a disk in your library, to a folder on your Amiga. The Amiga saves them with Transfer, from the PaulaNET driver disk.',
    body: (
      <>
        <p>
          Your board must be in <em>Network (PaulaNET)</em> mode, on firmware 1.15.0 or newer. On the Amiga, run{' '}
          <em>Install</em> from the driver disk once: it copies <em>Transfer</em> to SYS:Tools and C:. Start it from its icon,
          from SYS:WBStartup, or in a Shell (<em>Transfer RECEIVE</em>), and choose a folder (before Transfer 2.9, press Save too).
          The default is RAM:.
        </p>
        <p>
          <strong>Three ways to send.</strong> On the Files page, drop files or a folder on <em>Send files to the
          Amiga</em>, or press <em>Choose files</em>; with more than one board, pick the board under it. In the panes,
          copy files or folders into <em>NET:</em> and the board — from a disk or from <em>STASH:</em>. On a
          title&apos;s page, press <em>Send .adf to Amiga</em> to send a whole disk as one file. Each waits under{' '}
          <em>NET:</em> and the board: waiting, sending, delivered with its saved name, or failed, and why.
        </p>
        <GoodToKnow items={[
          'Up to 4 MB a file, and up to 1,000 files or 128 MB waiting for one board.',
          'A file sent while Transfer is closed waits up to 24 hours, then expires.',
          'Nothing is overwritten: a second Foo.lha arrives as Foo_2.lha.',
          'Delete on a waiting or sending file cancels it; on a finished one it clears it. To send a failed file again, copy it into NET: again.',
          'A board whose Amiga was running when a new driver disk came out keeps its older driver disk until the Amiga has been off a while; then it gets the new one.',
          'While Transfer runs, any computer on your network can drop a file into its folder. It cannot overwrite anything or leave the folder, and nothing is run.',
        ]} />
      </>
    ),
  },
  // Sources: spec docs/superpowers/specs/2026-10-18-amiga-to-web-upload-design.md §1 (U2 the ways to send, U4 resume,
  // U5 limits, U6 the area, U7 trust), §2 (Receive, now Transfer), §4 (Add to library, attachments), §6 (the key digits);
  // Files spec 2026-10-29 §4.2 and increment 3 (STASH: holds the Amiga's files, marked with the board; Delete stops one
  // still arriving; the key digits on the board's row under NET:, plan-writer ruling 8); src/lib/files/arriving.ts
  // (a pane re-reads an arriving row; STALL_MS two minutes, the stopped words);
  // src/lib/amiga-upload-limits.ts (UPLOAD_FW, limits), src/lib/from-amiga-ui.ts, tools/receive/amiga/gui.c.
  'from-amiga': {
    title: 'Files from the Amiga',
    short:
      'Send files from your Amiga to the web app with Transfer. They land in STASH: on the Files page, where you can download them, add disk images to your library, copy them onto a disk or send them on.',
    body: (
      <>
        <p>
          Your board needs firmware 1.19.0 or newer, in <em>Network (PaulaNET)</em> mode. Run <em>Install</em> from the
          driver disk to get <em>Transfer</em>, and start it. Then drop files or
          drawers on its window, press <em>Send…</em>, or type <em>Transfer SEND DH0:file</em> in a Shell.
        </p>
        <p>
          <strong>Your board, and only yours.</strong> Transfer trusts the first board it meets: it saves that
          board&apos;s key and shows four of its digits, such as <em>Trusted board AB12</em>. The same four digits appear
          on your board&apos;s row under NET: in Files (<em>key AB12</em>), so check they match your board. Transfer sends only to that board; if another one connects it
          stops, and <em>Trust this board</em> (or <em>TRUST</em> in the Shell) accepts the new one.
        </p>
        <p>
          <strong>In STASH:.</strong> A file arriving that has not moved for two minutes reads <em>Stopped at N %</em>:
          send it again from the Amiga. <em>Add to library</em> puts a stored disk image in your library; the
          toast&apos;s <em>Open title</em> goes to it. <em>Delete</em> removes a file, or stops one still arriving and
          deletes what arrived.
        </p>
        <GoodToKnow items={[
          'Up to 4 MB a file. The area holds up to 500 files or 256 MB for your organization, and keeps each file 30 days.',
          'A file cut off by a reset or a lost connection continues where it stopped when you send it again within 24 hours. Or delete it in STASH:.',
          'Add to library is offered for ADF, DSK, ADZ, DMS, DMZ and HFE files; nothing is added on its own.',
          'Download always saves the file; a web page is never opened in the browser.',
          'A drawer sends at most 64 files.',
        ]} />
      </>
    ),
  },

  // Sources: cover-image.ts (types, 2 MB, 16-4096 px, effectiveCoverUrl precedence), cover-control.tsx
  // (button texts), api/games/[id]/cover/route.ts (Revert keeps nothing else), cover-override.ts (per-org row),
  // blob-gc-run.ts (unused images reclaimed within two weeks).
  'cover-image': {
    title: 'Cover images',
    short:
      'Give a title a picture of your own, such as a scan of the box for a utility nobody has catalogued. Revert to default puts back the cover found for it, if any.',
    body: (
      <>
        <p>
          <strong>Changing the image.</strong> On a title&apos;s page, press <em>Change image…</em> and pick a PNG,
          JPEG, GIF or WebP file of at most 2 MB, between 16 and 4096 pixels on each side. It replaces the cover on the
          title&apos;s page, on its library card and in the collection tiles it appears in.
        </p>
        <p>
          <strong>Which picture shows.</strong> Your own image always wins. Without one, the title uses the cover the
          automatic look-ups found for it, if any; with neither, the library card shows its plain placeholder.
        </p>
        <p>
          <strong>Going back.</strong> <em>Revert to default</em> removes your image from the title and the automatic
          cover returns. Nothing else about the title changes.
        </p>
        <GoodToKnow items={[
          'The image belongs to your organization: others who hold the same disk keep their own cover, but people you share your library with see yours.',
          'Photo details such as location are removed from the stored image.',
          'An image no title uses any more is deleted from storage within two weeks.',
        ]} />
      </>
    ),
  },
  // Sources: spec 2026-10-28-library-sharing-design.md; src/components/prefs/sharing-settings.tsx (Share, Revoke),
  // src/lib/share/* (claim link, token, protocol), src/selfhost/caddyfile.ts (the internal root Caddy serves).
  sharing: {
    title: 'Sharing your library',
    short: 'Give another WebFloppy owner access to your library, or to some of its collections, with a link.',
    body: (
      <>
        <p>
          <strong>Sharing.</strong> In Settings, Library, press <em>New share…</em>, name the person, choose everything or
          some collections, and press <em>Make link</em>. Send them the link: it works once, and expires if nobody claims
          it within seven days. Once claimed, access lasts until you press <em>Revoke…</em>; <em>Edit collections…</em>
          changes what they see.
        </p>
        <p>
          <strong>Reachable.</strong> Their WebFloppy must be able to open yours. On a home server forward port 443 from
          your router, put a reverse proxy in front, or use Tailscale Funnel or a Cloudflare Tunnel. Two self-hosted servers on
          the same network need no forwarding; this hosted site cannot reach a private address. Settings, Library checks the address once you share something or open New share;
          before that, press Check.
        </p>
        <p>
          <strong>Certificates.</strong> A public address with a trusted certificate just works. A server using its own
          internal certificate works on a local network too: the link carries what the other WebFloppy needs to trust it.
        </p>
        <p>
          <strong>What they can do.</strong> They browse, mount, send to their boards and download your disks. Saving on the
          Amiga makes a copy that is theirs; your disks never change. Disks you did not share stay private.
        </p>
      </>
    ),
  },
  // Sources: src/app/(app)/remote/*, src/components/remote/*, src/lib/share/recipient-*.ts (Add, hidden disks, Access ended).
  remote: {
    title: 'Remote libraries',
    short: 'Libraries other people shared with you. Browse them, and mount or download their disks.',
    body: (
      <>
        <p>
          <strong>Add.</strong> Open Remote, press <em>Add a shared library</em>, paste the link and press <em>Add library</em>. It asks before it
          connects, and the link only works once.
        </p>
        <p>
          <strong>Using a disk.</strong> <em>Mount</em> puts it in a drive on one of your boards. <em>Send to Amiga</em> puts the files on an Amiga
          board. Download gives you the disk file. Remote disks stay out of your own library and search.
        </p>
        <p>
          <strong>Saving.</strong> When the Amiga saves to a mounted remote disk, the result is a copy that becomes yours,
          in your library. The original stays as its owner shared it.
        </p>
        <p>
          <strong>Access ended.</strong> If the owner revokes your access, the library shows Access ended and its disks
          are taken out of your drives. <em>Remove…</em> clears it; disks you saved stay yours.
        </p>
        <p>
          <strong>Can&apos;t be opened on this server.</strong> The key your server keeps for a remote library is locked
          with its secret. If that secret changes, the library can no longer be opened: nothing is deleted, but you
          need to remove it and ask the owner for a new link.
        </p>
      </>
    ),
  },
  // Sources: spec 2026-10-15-board-server-override-design.md; commands in
  // wifi-floppy/firmware/src/serial_cmd.c, behaviour in main.c;
  'own-server': {
    title: 'Your own server',
    short:
      'If you run your own copy of this site, you can point a board at it. This needs firmware 1.13.0 or newer.',
    body: (
      <>
        <p>
          <strong>Setting it.</strong> Connect the board&apos;s USB port to a computer, open it in a serial terminal
          and type <code>wf server set https://your.host</code>. <code>wf server clear</code> goes back to this site.
          Eject any disk first: the board refuses to change the server while a disk is mounted.
        </p>
        <p>
          <strong>Setting up again.</strong> Changing the server means setting the board up again: it forgets its
          pairing and Wi-Fi, reboots into its setup network, and needs your Wi-Fi details and a new code from the new
          server.
        </p>
        <p>
          <strong>Self-signed certificate.</strong> For a home server with a self-signed certificate, also type{' '}
          <code>wf server tls noverify</code> and confirm with YES; the board then accepts any certificate, so use it
          only on a network you trust. The setting applies at the next boot.
        </p>
        <p>
          <strong>Updates.</strong> Firmware updates are still checked against our signing key, so a board on your own
          server only installs builds we signed. The full steps are in wifi-floppy/README.md.
        </p>
      </>
    ),
  },
  // Sources: src/lib/mcp/* (auth-plugins.ts the sign-in, access.ts the check on every call, server.ts the tools),
  // app/(auth)/connect, components/prefs/connected-apps.tsx, components/agents/connect-agent-card.tsx.
  agents: {
    title: 'Connected agents',
    short: 'Let Claude, or another agent that speaks MCP, work with your library. You sign it in once, and can disconnect it at any time.',
    body: (
      <>
        <p>
          <strong>Connecting.</strong> Copy the address under <em>Connected agents</em> in Settings into your agent. In
          Claude, add it as a custom connector; in Claude Code, run the command shown there. The first time it is used,
          this site opens: sign in and press <em>Allow</em>.
        </p>
        <p>
          <strong>What it can do.</strong> Find titles, put disks in your drives and eject them, sort collections, read
          and write files in STASH: and on disks, copy files to and from a running Amiga when <em>Read</em> and <em>Write</em> are ticked
          in its Transfer window, add disks from a web address, and delete titles, disks and files. It works under the
          same rules as you: a disk in a drive cannot be edited, for one.
        </p>
        <p>
          <strong>Things to ask.</strong> &ldquo;Put Lemmings in my drive.&rdquo; &ldquo;Make a blank disk and put this
          file on it.&rdquo; &ldquo;Which of my games are from 1991?&rdquo;
        </p>
        <p>
          <strong>What it cannot do.</strong> See anybody else&apos;s library, or change your password, your account,
          sharing, pairing, board firmware or Kickstart ROMs. It does get your name and email address.
        </p>
        <p>
          <strong>Disconnecting.</strong> <em>Disconnect</em> in Settings works at once. Changing your password
          does not disconnect an agent.
        </p>
        <GoodToKnow items={[
          'Agents make mistakes. A deleted title is gone for good, so keep your agent asking before it deletes.',
          'On your own server, the computer the agent runs on must trust the server\u2019s certificate, and an agent that runs in the cloud can only reach a server that is on the internet.',
        ]} />
      </>
    ),
  },
  // Sources: spec 2026-10-15-about-page-design.md; src/lib/about/*; src/components/prefs/about-server.tsx (C7 spec 2026-10-26 §10).
  about: {
    title: 'About this server',
    short: 'What this copy of the site is: its build, where it runs, and how much your library stores.',
    body: (
      <>
        <p>
          You find it in Settings, under Server.
        </p>
        <p>
          <strong>Web app.</strong> The commit the site was built from, and when; it links to the change on GitHub
          when the build recorded a full commit.
        </p>
        <p>
          <strong>Hosting.</strong> <em>Hosted</em> is this site, run by us. Anything else says <em>Self-hosted</em>:
          a copy someone runs on their own server. Nothing has to be set for that; every copy except ours reads
          self-hosted.
        </p>
        <p>
          <strong>Board firmware.</strong> The newest firmware your boards can install, and how many of your boards
          are behind it. The Devices page has the Update button.
        </p>
        <p>
          <strong>Your library.</strong> <em>Titles</em>, <em>Disks</em>, <em>History versions</em> and <em>Stored</em>, the space their disk images take.
          A disk image you hold twice is counted once. Other people&apos;s libraries are never included.
        </p>
      </>
    ),
  },
  // Sources: src/lib/user-prefs-schema.ts (choices, defaults), src/app/page.tsx + sign-in/page.tsx (start page),
  // library/page.tsx (sort skipped in a collection; ?view= else library.view), file-tree.tsx + browse-sort.ts (folders first),
  // components/prefs/preferences-form.tsx (saves as it changes), db/schema/user-prefs.ts (per user, not per org),
  // components/prefs/firmware-password-setting.tsx + api/me/prefs/firmware-skip-password (firmware password),
  // components/ui/seg-radio-group.tsx (Start page, Library opens in, Titles per page are radio rows; C5 spec
  // docs/superpowers/specs/2026-10-25-phase-c5-settings-help-search-signin-design.md §10).
  preferences: {
    title: 'Preferences',
    short: 'Your own start page, library view and sort orders. They are kept with your account, so they follow you to every browser.',
    body: (
      <>
        <p>
          <strong>Start page.</strong> Where you land after signing in, and when you open the site&apos;s address:
          Library, Devices or Files. Library unless you change it.
        </p>
        <p>
          <strong>Library opens in.</strong> Grid or Table: how the library shows when you open it. The grid and
          table buttons on the library switch for the moment without changing it.
        </p>
        <p>
          <strong>Titles per page.</strong> 24, 48 (the default), 96, 192 or All, in the grid and the table alike.
        </p>
        <p>
          <strong>Sort orders.</strong> The library&apos;s sort picker and the one above a disk&apos;s file list
          remember your choice as soon as you change it. The library starts with the newest added first; a
          disk&apos;s files start in name order, always with folders first. Inside a collection the sort picker is
          not shown: a collection keeps its own order, the one you set by dragging, and that order is shared with
          everyone in your organization.
        </p>
        <p>
          <strong>Changing them.</strong> Settings (the gear at the top; More, then Settings, on a phone) lists every preference under Account, and
          each change there is kept as soon as you make it.
        </p>
        <p>
          <strong>Files.</strong> Its own section sets the panes Files opens with, .info files, the Comment column,
          whether Delete asks and what happens when a name exists.
        </p>
        <p>
          <strong>Firmware updates.</strong> Settings can stop <em>Update</em> on Devices asking for your password.
          Turning that on takes your password; turning it off does not. Settings says which applies:{' '}
          <em>Password asked</em> or <em>Password not asked</em>. While it is on, anyone using your signed-in browser
          can update your boards&apos; firmware.
        </p>
        <GoodToKnow items={[
          'Preferences are yours alone: others in your organization keep their own, and they follow you to every browser you sign in from.',
        ]} />
      </>
    ),
  },
} as const satisfies Record<string, HelpTopic>;

export type HelpTopicId = keyof typeof HELP_TOPICS;

export type HelpGroupId = 'drives' | 'roms' | 'disks' | 'network' | 'server';
export type HelpGroup = { id: HelpGroupId; name: string; topics: readonly HelpTopicId[] };

/**
 * The Help page's groups, in the board's order (C5 spec §3.1, Ruling 14): Library joins the disks group and Display
 * joins Drives, the two topics the board's groups left out. HELP_ORDER is these flattened -- one source for the page,
 * its section list and the header search's Help ranking.
 */
export const HELP_GROUPS: readonly HelpGroup[] = [
  { id: 'drives', name: 'Drives', topics: ['boards', 'wifi-networks', 'display', 'second-drive', 'orig-drive', 'quick-boot', 'next-disk', 'nfc', 'write-protect'] },
  { id: 'roms', name: 'Kickstart ROMs', topics: ['rom-boards', 'boot-menu', 'boot-menu-look', 'rom-files', 'romnet', 'combo-board'] },
  { id: 'disks', name: 'Library and disks', topics: ['library', 'files', 'write-back', 'disk-sets', 'hd-hfe', 'cover-image'] },
  { id: 'network', name: 'Amiga networking', topics: ['network', 'stash-net', 'amiga-disks', 'send', 'from-amiga'] },
  { id: 'server', name: 'This server', topics: ['preferences', 'agents', 'sharing', 'remote', 'own-server', 'about'] },
];

export const HELP_ORDER: readonly HelpTopicId[] = HELP_GROUPS.flatMap((g) => g.topics);

export function helpGroupOf(id: HelpTopicId): HelpGroup {
  const g = HELP_GROUPS.find((x) => x.topics.includes(id));
  if (!g) throw new Error(`help topic ${id} is in no group`);
  return g;
}

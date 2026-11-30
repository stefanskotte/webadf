# romnet: networking through the ROM socket (wifirom#6, #21) — design, phase 1 (the transport spike)

**Owner's request (2026-11-30):** "build romnet networking". The owner went to bed with "keep building and push, commit
and merge as you see fit", so the calls here are mine, stated so they can be corrected.

## The whole thing, in phases
1. **Transport spike (this document's build):** prove the ROM socket can carry data both ways at a useful rate, with
   no errors, on the A500+, and measure it. Nothing else is built on an unmeasured transport.
2. **Link for streaming:** the main board ↔ adapter link carries ~66 KB/s today (#21's estimate); rework it (bigger
   frames, DMA) so it isn't the cap.
3. **Main board router:** the Amiga gets a point-to-point link (SLIP-like framing over the socket); the main board
   routes and NATs it onto Wi-Fi with lwIP (Wi-Fi in client mode can't bridge another MAC). DHCP-free fixed addresses
   for the link, DNS forwarded.
4. **romnet.device:** a SANA-II driver for AmiTCP-NG / Roadshow, polling from a VBL interrupt server; an install ADF
   built by webadf's net-drivers workflow (webadf#6 left its place), and later a ROM-resident install volume (#21).

## Phase 1: what is measured
Two directions, both with the OS off, from a 68000 program the adapter serves and runs the way the boot menu runs
(the trap of #14 catches the CPU in the ROM; the program runs from the table and ends with RESET + JMP back into the
running image; it writes no RAM, so nothing in RAM is disturbed).

**Amiga → adapter (send):** the 68000 sends data as the *addresses* it reads. A read at `window + (v << 1)` carries a
16-bit value v in A1-A16 (the window is 128 KB of ROM space, 64 K words: a call to use the table's top half, words
0x20000-0x3FFFF, which a 256 KB image mirrors and a 512 KB image uses; it doesn't matter, the data read is ignored and
nothing in the table changes). The adapter logs **every** read: a third state machine on PIO1 (SM2: PIO1 runs only
SM0 rom_addr and SM1 oe_count) samples A0-A17 at each /OE fall into its own RX FIFO, joined to 8 deep; the adapter's
CPU drains it in a tight loop (interrupts off, as it follows the boot menu), so there is no new RAM ring. Framing:
the program first reads a start marker sequence, then N 16-bit words of a known pseudo-random pattern (an LFSR both
sides compute), then an end marker; the adapter counts words, compares against the pattern, and times it.
- The loop: unrolled `move.w (a0,d0.w),d1`-style reads with d0 = value << 1 from the LFSR; the speed a real driver
  would get (data from RAM) is close to it.
- What it tells: whether the CPU drain keeps up with back-to-back 68000 reads (one every 4 bus cycles, ~0.57 µs at
  7.09 MHz). **Instruction fetches are reads too:** the program runs from the ROM, so its own fetches land in
  the log between data reads. Two calls to keep it simple: (a) the program is a tight loop at known addresses the
  adapter filters out (anything outside the data window), (b) and the loop is unrolled so fetches are few per datum.
  The report gives words/s and bytes/s net of that.

**Adapter → Amiga (receive):** the adapter puts N words of the same pattern into a 2 KB window of the table (words the
program doesn't run from), the program reads them with `move.w (a0)+` / `movem.l` bursts, checks them against its own
LFSR, and reports the result by reading one of a few "say" addresses (pass, fail at word k) as peek.S does. The window's
image words go back afterwards (from flash) before the program ends, as the boot menu's hand-over does. Timed by the
adapter from the first to the last window read.

**Repeat and vary:** several runs (e.g. 64 KB each way), with the result per run in the adapter's log: words, errors,
time, rate. A link command (or a console command on the main board: `rom netspike`) starts a run, the way RESTART 0xff
starts the menu.

## Rules kept
- The image the Amiga runs never changes under it: the program runs only after the trap catches the CPU; the receive
  window's words are restored before the hand-back.
- Adapter: no new .bss/.data in main RAM (the table fills it); USB DPRAM byte-wise; the bus is served exactly as today
  (the logging SM only reads pins); `late` reads stay 0 during a run.
- 16-bit role only for now (a 32-bit pair splits the work later).

## Proof (phase 1)
- Host tests (sim/test): the drain and pattern check against a simulated read stream (including dropped and
  duplicated reads, which must be counted as errors, never passed); the receive window restore; the command.
- The WinUAE model builds and runs the program end to end (the model serves the table and emulates the 68000).
- Bench on the A500+: rates both ways, errors 0, `late` 0, the Amiga carries on afterwards (RAM untouched). Recorded in
  BRINGUP.md; numbers commented on wifirom#21.
</content>
</invoke>

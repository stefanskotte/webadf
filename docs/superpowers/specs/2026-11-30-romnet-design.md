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

## Phase 2: the link for streaming

### What the link is today, and why it is slow
- **The wire:** SPI, the main board the master (mode 3), the adapter an SPI1 slave whose receive and send both go
  through DMA into buffers in the USB controller's RAM (link.h: rx 1040, tx 600 bytes). READY (adapter → main board)
  says an answer is loaded. The FFC carries SCK, MOSI, MISO, nCS and READY with ground between, 33R in series at the
  main board. **SCK is 1 MHz** (adapter_link.c `LINK_BAUD`): 125 KB/s on the wire at the very best.
- **A frame:** one exchange per command: the request in one nCS transaction (`cmd args...`), READY, the answer in a
  second (`len u16, cmd, status, payload`), READY drops. One frame in flight. The largest payloads are WRITE_DATA's
  1024 bytes in and READ's 512 out.
- **The turnaround:** the adapter's main loop does its work, then `sleep_us(500)`, then polls the link. A request
  waits for that poll (0-500 us, 250 on average), and so does the adapter noticing that its answer has been read
  (READY drops only then, and the main board waits for it before its next request): ~0.5 ms per exchange on average.
- **The numbers:** a READ of 512 bytes is 15 + 516 bytes on the wire, 4.25 ms at 1 MHz, plus the turnaround and the
  flash read: the measured 256 KB copy-back in 3.9 s is 7.6 ms per frame, 66 KB/s. Half the time is the clock, the
  rest the turnaround and the frames' size.

### The target
At least **400 KB/s each way**, so the socket (314 KB/s Amiga → adapter, 396 KB/s back, phase 1's bench) is never
capped by the link. At the main board's end the link then carries what the socket does, plus framing.

### The rework (proto 8)
1. **The clock.** The RP2350's SPI slave works up to clk_peri / 12: the adapter's clk_peri is clk_sys, 200 MHz, so
   16.7 MHz (`LINK_SCK_MAX_HZ` 16 MHz). The main board divides its clk_peri (150 MHz): 7.5 MHz for "8", 12.5 for
   "12". Whether the FFC carries that cleanly is the bench's question, which is why the clock goes up per run of the
   self-test only (`rom linkspeed [kb] [mhz]`, default 8) until it has been shown; then the main board uses the fast
   clock for every proto-8 adapter, and 1 MHz for older ones (they are slower to answer, and nothing is known of
   them at speed).
2. **The turnaround.** romserve's idle half-millisecond polls the link all through it: a request is taken within a
   few microseconds, and so is the read of its answer. Inside the follow loops (the menu, the spike) the link is
   polled once a millisecond (every 10 ms in a measured phase), which caps a stream there at one frame per poll: phase
   3 streams from those loops, and will poll the link at every turn it is idle, as the spike's drain already does.
3. **Frames with a sequence number and a CRC (LINKTEST, adapter link_test.h):** a sink frame carries seq u32, n u16, up
   to 1024 bytes and a CRC-32 over them; the adapter answers taken / duplicate / damaged / gap, always with the next
   sequence number it expects, so the main board resends a damaged frame, skips one taken whose answer was lost, and
   goes back to the first one missing after a loss (the resync). The source answers seq, n, up to 580 bytes and a
   CRC-32. Phase 3's data frames take the same shape.
4. **Bigger frames, not more RAM.** The adapter has no main RAM to spare (the ROM table fills it), its scratch banks are
   full, and its USB RAM holds the switch state (1152 bytes), the link's buffers (2548) and the firmware slots' state
   (52): 344 of 4096 bytes are left. So the frames stay inside today's buffers: 1024 bytes in (rx 1040) and 580 out
   (tx 600). That is enough: the per-frame overhead after (2) is tens of microseconds, under 10 % of a frame's time on
   the wire at 8 MHz. A pipelined window (a second frame on the wire while the first is handled) would need a second
   receive buffer the USB RAM hasn't got; it isn't needed for the target.
5. **DMA.** The adapter's end is DMA both ways already. The main board's end writes and reads its FIFO from the CPU
   (spi_write_blocking): at 7.5-12.5 MHz a 150 MHz core keeps up with it easily, and the console's core waits anyway.
   Phase 3's router moves it to DMA so the core is free for lwIP meanwhile.

### Expected throughput
A frame of N bytes on the wire at SCK f takes 8N / f plus the turnaround (~50-100 us: the adapter's poll, its CRC-32
of 1 KB from the flash-cached table, ~40 us, the main board's READY waits). At 7.5 MHz: to the adapter 1047 bytes per
1 KB frame, 1.12 + ~0.08 ms: **~850 KB/s**; from it 602 bytes per 580: 0.64 + ~0.06 ms: **~820 KB/s**. At 4 MHz both
are ~450 KB/s, the floor for the target; at 12.5 MHz ~1.2 MB/s.

### Compatibility
HELLO's proto goes to 8. The main board sends LINKTEST and raises SCK only to an adapter that says 8 or more; an
older one answers LINKTEST with status 1 (unknown command) anyway. Every earlier command is unchanged, byte for byte.

### Proof (phase 2)
- Host tests: sim/test/test_linkspeed.c runs the main board's side (mainboard/src/link_stream.c) against the adapter's
  link.c with faults between them: requests lost, answers lost, bytes damaged either way, a frame from the wrong place,
  the sink starting over; every byte must get through once, in order, and the counts say what happened.
  mainboard/test/test_console.c: `rom linkspeed`'s arguments, the proto check, the clock set and put back.
- Bench: `rom linkspeed 1024 1`, then 4, 8, 12, 16 MHz: rates both ways and lost/crc counts 0 at the clock chosen.

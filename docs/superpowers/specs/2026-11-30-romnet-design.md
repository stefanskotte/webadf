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

## Phase 3: the transport under a running OS

Phase 1 ran with the OS off: the adapter owned the table and logged every read. Under a running AmigaOS, Kickstart
reads the whole ROM all the time, so neither holds. What a SANA-II driver will use (romnet_proto.h has the protocol;
the adapter's side is romnet.c and link.c's NET; romnettest is its first user):

### The session, and why only the driver can be in it
A frame goes through in a **session**, which the driver opens, and only with interrupts off (`Disable()`) and its own
code in RAM. Then the only ROM reads on the bus are the ones the driver makes on purpose: no other task can run, no
interrupt code, and no other bus master reads the ROM (chip DMA never does).
1. **Knock**, in PIO, at no CPU cost: PIO1 SM2 runs `rom_knock` whenever nothing else uses it. It pushes one FIFO word
   for exactly two reads in a row: `RN_K0`, then `RN_K1` (RN_K0's 18 bits reversed, so one `mov y, ::isr` checks it).
   The CPU looks at that one FIFO flag in its idle loop and does nothing else while the OS runs. Code running from ROM
   can't make the pair: its own instruction fetches come between any two data reads. The host test shows near misses
   and Kickstart-like streams never knock (a checksum over the whole ROM, loops at K0, random fetches and data reads).
2. **Unlock**, by the CPU, rarely: after a knock the adapter logs every read (the phase-1 log, with no half skipped:
   the skip pin is the spare TP6, pulled down). The session opens only if the first six reads are `RN_K2..RN_K7`, in
   order, with no other read between them, within 20 ms. A knock by chance costs at most that much logging. Together
   that is eight scattered reads in a row that only RAM code with interrupts off can make.
3. **The overlay** holds the session's status words and the frames coming down. It is the only part of the table that
   changes, and it goes only over words nothing reads while the OS runs:
   - **256 KB images:** the copy in the A17 = 0 half, which the CPU never runs. The image runs at $FC0000; the copy at
     $F80000 is read only by a reset's vector fetch, words 0-3.
   - **512 KB images:** the run of $FFFF padding just before the ROM's checksum. On the images checked, that is 42 words
     on 3.1 A1200, 2628 on 3.1 A4000, 7098 on 3.2, 1138 on 2.0 (with two odd words between the run and the checksum).
   - **Either way:** both sides find it by the same rule. With fewer than 16 words there is no session on that image,
     and the driver says why.
4. **While a session is open,** any read that is not one of its own words (the send window, the say words, the
   overlay) ends it on the spot, and the overlay's words go back from flash, about a microsecond later. That covers an
   interrupt's code, an NMI, a crash's handler and a reset's vector fetch. So do 50 ms of silence (the driver gone, or a
   reset holding the bus quiet) and one second in all. The driver's LOCK ends it normally, and it waits until it sees
   the image's own word back before it calls `Enable()`.

**Why a wrong Kickstart word never reaches code that isn't the driver:**
- Outside a session, the table is the image, untouched.
- During one, only the overlay differs from the image, and the overlay is words no code runs and no OS code reads at
  run time (padding, or a mirror nothing executes).
- Something other than the driver can run during a session only by a stray (NMI or a crash). Its first ROM read is
  outside the overlay (code isn't in padding), so it is served right, and that read closes the session before the
  stray could reach the overlay.
- If the driver forgets to lock, the first interrupt after its `Enable()` closes the session the same way.

### Frames
- **Size:** at most `RN_MTU` 576 bytes of data each way: one link answer carries a whole UP frame (the link's 600-byte
  send buffer). Phase 4 can raise it by chaining.
- **Format:** sequence number, length, data and the CRC-32 of [seq, data], computed by the sender and checked by the
  receiver end to end.
- **UP (Amiga to main board):** the driver reads the phase-1 send window at `RN_WIN + v` for each 16-bit word: seq,
  len, data, CRC.
- **DOWN (main board to Amiga):** pieces through the overlay (overlay length minus 3 words each), the driver asking for
  the next by parity, as phase 1's receive did.
- **Acks and retries:**
  - The adapter acks an UP frame through the overlay's status (UPOK or UPBAD by seq). The main board acks it in its
    next NET POLL (`uack`).
  - The Amiga's DOWNOK or DOWNBAD becomes the DELIVERED or REFUSED flag of the NET POLL that carried the frame.
  - A lost answer or a damaged frame is sent again. A repeat is recognised by its sequence number and never doubled.
- **Nothing is buffered whole on the adapter, and there is no new RAM:**
  - **UP:** the frame is written word by word, as the Amiga reads it out, straight into the link's send buffer, as the
    payload of the next NET POLL's answer. While a session is open (a second at the very most) the other link commands
    answer BUSY with only the 4-byte head, so the frame isn't overwritten. An UP frame the main board hasn't taken by
    the session's end is dropped then, and counted. So nothing of romnet ever holds the link outside a session (bench
    2026-11-30: a held frame nobody acked had locked every other command out).
  - **DOWN:** the frame stays in the link's receive buffer, inside the NET POLL that brought it. That POLL's answer
    waits until the Amiga has the frame (a few ms), and the frame goes to the Amiga a piece at a time.
  - **State:** a session's state is 92 bytes in the link's struct in the USB RAM (3868 of 4096 bytes used now).
- **Link:** proto 9, `NET` 0x19 (POLL, STATS). The main board checks HELLO's proto before using it.

### The main board's end, for now
`rom netecho on|off|stats` returns every UP frame as a DOWN frame (net_echo.c, pumped from the console's loop),
with counters on both sides. Every UP frame is acked at once. One with the last frame's seq and CRC is a repeat; any
other seq is new, so a driver that starts over at 0, or a main board started late, is in step from its first frame.
An echo goes back in the same session or is dropped. Host-tested against a model of the adapter, and end to end in
sim/test against the adapter's own code. Phase 4's router takes its place.

### Proof (phase 3)
- Host tests:
  - sim/test/test_romnet.c: the knock on an emulator of rom_knock's assembled words (checked against the build's
    header), the unlock and its near misses, the overlay's place, sessions both ways with a model of the driver and
    the main board, every way a session ends, the overlay restored byte for byte.
  - mainboard/test/test_netecho.c: the echo endpoint against a model of the adapter, with faults.
- Bench: romnettest's ADF (firmware/romnet/build.sh) in the drive, `rom netecho on`. The screen and `rom log` show
  frames echoed right and wrong; late stays 0.
- Not yet: the WinUAE model (its source list needs netspike.c and romnet.c added, and its main-board stand-in a
  netecho pump), and a 32-bit pair.

## Phase 3b: streaming

**Phase 3's bench:** 200 frames, one knock and unlock per frame, 9.1 KB/s each way. The target is at least 100 KB/s
each way on the A500+. Where the time went, and what changed:
1. **A session per frame.**
   - Cost per frame: a 2 ms knock wait, the unlock, a lock, and a blocking DOWN wait.
   - Change: a session now carries any number of frames, within the 1 s cap and the 50 ms silence rule. romnettest's
     stream mode keeps one open up to 0.5 s, then locks, `Enable()`s and knocks again.
   - Every phase-3 safety rule stands: the overlay goes back on any stray read, and the link is never held outside an
     open session.
2. **UP and DOWN in turn, each waiting for the other.**
   - `RN_SAY_DOWNPOLL` answers at once: the echo that is in, or NODOWN.
   - The driver keeps up to four UP frames ahead of their echoes and takes DOWN frames whenever one is in.
   - The main board queues up to 8 echoes. It acks an UP frame alone, in a 5-byte POLL straight after taking it, so the
     adapter's send buffer is free for the Amiga's next UP about a millisecond sooner than if the ack rode behind a
     576-byte echo.
3. **CRC-32 on the 68000.**
   - Cost: a table CRC-32 costs about 80 cycles a byte at 7 MHz, more than the whole budget of ~35 cycles a byte for
     100 KB/s each way.
   - Change: the Amiga-to-adapter hop now uses `rn_sum`, two running 16-bit sums. A word wrong, missing, doubled or out
     of place changes it, and it costs 8 cycles a word. The adapter converts to and from the link's CRC-32 (it has the
     cycles), so every hop is still checked.
   - The driver's loops are 68000 asm: an UP word is 52 cycles (moveq, move.w (a1)+, two add.w, add.l, `tst.w
     0(a0,d0.l)`, dbf); a DOWN word is 34 (move.w in, move.w out, two add.w, dbf).
   - The stream checks each echo by its sum, adjusted for the sequence number, against the UP frame's: no second pass
     over the data.

### Expected rate (the host model)
sim/test/test_romnet's `t_stream_rate` runs 200 frames of 576 bytes each way. It uses the adapter's own code, the main
board's real net_echo.c, and a driver model with the loops' cycle counts (7.33 us an UP word, 4.79 us a DOWN word, 4.23
us per other read). The link is modelled at 4 MHz: 2 us a byte, 60 us of turnaround, and 120 us of the main board's loop
between POLLs.

| Overlay | Rate each way |
|---|---|
| 42 words (3.1 A1200, 39-word pieces) | 109 KB/s |
| 100 words | 111 KB/s |

What is left per frame pair (~5.2 ms):
- The Amiga's UP: 290 words, 2.1 ms.
- The Amiga's DOWN: 292 words, 1.4 ms.
- The UP frame's trip over the link before the next UP can go: the adapter's one send buffer, 1.2 ms.

Beyond 100 KB/s the next steps are a second UP buffer (no USB RAM for it today), a faster SCK (5 MHz was clean on the
bench), or full-duplex link exchanges.

### Bench
romnettest's ADF runs `romnettest 100` (a session a frame, sizes 1-576) and then `romnettest 500 stream`. The stream
prints frames echoed right and wrong, the sessions used and bytes/s each way, and tells `rom log` the totals.

### Bench 1 of 3b, and what it changed
- **Result:** `romnettest 500 stream` gave 374 right and 126 wrong, and claimed 600 ms.
- **The clock:** romnettest timed with DateStamp, which stops while interrupts are off, so only the gaps between
  sessions were counted. Now it reads CIA-B's time-of-day counter, which counts horizontal syncs in hardware (64 us a
  tick, `rn_hsync_ms`, across its 24-bit wrap). That clock covers both modes.
- **The 126 wrong:** echoes were matched by position, so one duplicate threw every later echo out of step. A duplicate
  is an echo the main board sent again because the answer saying it was delivered got lost. Echoes are now matched by
  the frame number in their first word. A duplicate is ignored. A frame whose echo its session ended without goes again
  in the next session.
- **The dropped UP frame:** before its LOCK the driver now waits for its last UP frame to be taken
  (`RN_SAY_UPWAIT` -> `RN_ST_UPCLEAR`), so the adapter has none to drop.
- **Host tests:** the stream with the main board stopping mid-session (an UP not taken by the LOCK, dropped, sent
  again); with every 7th answer to an echo-carrying POLL lost (duplicates, all ignored); the clock's arithmetic. The
  model's rate is unchanged: 109 and 111 KB/s each way.

## Phase 4: the network itself

The Amiga gets IPv4 over romnet: a point-to-point link with no ARP and no Ethernet header. Each romnet frame is one
IP datagram, up to RN_MTU = 576 bytes, so the link's MTU is 576 and TCP's MSS 536. The main board routes it onto
its Wi-Fi with NAT.

### Addresses
The link is 10.42.0.0/30: the Amiga is **10.42.0.2**, the main board **10.42.0.1** (the Amiga's gateway and its DNS
server). The addresses are fixed. NAT makes the Wi-Fi's network, and any change of it, invisible to the Amiga, whose
AmiTCP config never changes.
- Phase 3's floppy (PaulaNET) shares the board's one IP at layer 2. A raw-IP point-to-point link has no MACs and
  should not have to learn a new address on every network, hence NAT.
- **Risk:** a Wi-Fi network that is itself 10.42.0.0/30 would clash. That is rare; the address plan is a constant to
  change if it ever matters.

### The router (main board; net_nat.c pure, romnet_router.c the lwIP glue)
- **NAPT, pure and host-tested:** TCP and UDP by port, ICMP echo by its id, onto the board's Wi-Fi address.
  - **Outside ports:** 0x6000-0x7FFF, clear of lwIP's own ephemeral 0xC000-0xFFFF. The board's DNS client is kept out
    of that range too (lwipopts.h `DNS_PORT_ALLOWED`), so an answer meant for the board can never match the Amiga's
    mapping.
  - **Mappings:** symmetric (an answer must come from the address and port the Amiga sent to). At most NAT_ENTRIES 128;
    UDP and ICMP go after 60 s idle, TCP 30 min, 10 s after a FIN or RST; when the table is full the oldest goes.
  - **Checksums:** updated incrementally (RFC 1624).
  - **TCP SYNs** have their MSS clamped to 536, so no segment is ever too big for the link.
  - **Not translated:** fragments, IP options other than plain headers, and ICMP errors (dropped, counted).
- **DNS:** a datagram to 10.42.0.1:53 goes to the Wi-Fi's DNS server (lwIP `dns_getserver(0)`); the answer comes back
  as from 10.42.0.1:53.
- **Ping 10.42.0.1:** the router answers it itself (an echo reply, never on the Wi-Fi), so the link can be tested
  with no Internet.
- **Inbound:** an lwIP hook (`LWIP_HOOK_IP4_INPUT` on the Wi-Fi netif) takes a datagram only if a mapping matches it,
  translated, into a ring for the Amiga. Everything else is lwIP's own, so the cloud poll, OTA and the ROM jobs are
  untouched.
- **Outbound:** the Amiga's datagrams are translated and handed to the Wi-Fi netif's output, with ARP resolving the
  next hop.
- **Bounds:**
  - RAM: the ring (16 x 580 bytes), the table (128 entries) and one pbuf per datagram, from lwIP's heap (none when it's
    short: dropped).
  - CPU: core1 only, the console's core, which already pumps the link (`rom netecho`). The cloud poll and OTA run on
    core0; the ROM jobs share the link lock exchange by exchange.
- **Pump:** net_echo.c's pump with a router behind it instead of the echo. Inbound datagrams are queued (8) while no
  session is open, and not dropped as an echo is: they don't belong to a session.
- **Console:** `rom [a|b] net on|off|stats`. Off at every boot.
  - **Owner's decision:** a persistent per-board setting needs a flash sector of its own (and a place in the web UI).
    Until that is decided, the conservative choice is not to persist it.

### romnet.device (SANA-II; firmware/romnet/device/)
- **Interface:** raw IP (S2WireType_SLIP, no hardware address, packet type 2048 only), so AmiTCP configures it as a
  point-to-point interface with NOARP. Commands: CMD_READ, CMD_WRITE, CMD_FLUSH, S2_DEVICEQUERY,
  S2_GETSTATIONADDRESS, S2_CONFIGINTERFACE, S2_ONLINE, S2_OFFLINE, S2_ONEVENT, S2_GETGLOBALSTATS, S2_READORPHAN;
  everything else is NOCMDSUPPORT. Buffers through the stack's CopyToBuff and CopyFromBuff.
- **Polling:** a unit task, woken by a vertical-blank interrupt server. Each turn it copies the pending writes into its
  own buffers (outside the session: no ROM code may run inside one), then runs one phase-3b session: Disable(), knock,
  unlock, every write UP, every waiting datagram DOWN (DOWNPOLL until NODOWN), UPWAIT, LOCK, Enable(). Then it replies
  to the writes and copies the datagrams to the stack's reads.
- **Rate:** every frame (20 ms) while there is traffic, every fifth (100 ms) when idle.
- **CPU cost:** about 2.5 ms a session with interrupts off, mostly the knock's 2 ms wait. Under 3 % idle, ~12 % busy.
- The session code is one C library, rn_client.c, shared by the device and the host test that runs it against the
  adapter's own code.
- **The install ADF:** the device (DEVS:Networks/romnet.device), the AmiTCP_NG interface and route settings for the
  fixed link, a ReadMe, and romnettest (which also pings over raw romnet frames, with no stack at all:
  `romnettest ping 10.42.0.1`).

### Proof (phase 4)
- **Host tests:**
  - mainboard/test/test_nat.c: an ICMP echo out and its reply in, a DNS query to 10.42.0.1 and its answer, a TCP
    handshake and data both ways with the MSS clamped, every checksum recomputed from scratch and compared, unknown
    inbound left to lwIP, the table full, timeouts, a ping to the gateway answered locally.
  - sim/test/test_romnet.c: rn_client.c against the adapter's code, through the main board's pump and the router
    (a ping of 10.42.0.1 end to end).
- **Bench:** the install ADF in the drive, `rom net on`, then `romnettest ping 10.42.0.1`, `ping 8.8.8.8`, and DNS and
  HTTP from AmiTCP.

### Transfer and NET: (owner's direction 2026-11-30; webadf#9)
romnet's file access to and from the web app goes through **NET:**, as PaulaNET's does: Transfer on the Amiga, the
board under NET: on the Files page (Queue, the Amiga's volumes with Read and Write, the trust key). There is no
romnet-specific web UI for files. Joining the two networks into one is webadf#9; phase 4 is built so that it fits.

**How PaulaNET does it** (docs/amiga-networking.md; wifi-floppy/firmware/src/amiga_send.c, amiga_tcp.c):
- Transfer listens on the Amiga.
- The board's own lwIP opens a TCP connection to the Amiga's address (amiga_tcp.c, the raw API) and runs Transfer's
  protocol over it (amiga_send.c: pure, and the protocol engine).
- The board relays to the server's Transfer API over HTTPS (device_client).
- The web app sees a board with a Queue, the volumes and a key.

**What phase 4 builds for it:**
- **The link is a netif of the board's own stack** (romnet_router.c `rn0`): 10.42.0.1/30, no ARP.
  - What lwIP sends to 10.42.0.2 goes down the link; what the Amiga sends to 10.42.0.1 comes up into lwIP.
  - The exceptions are DNS and a ping of the gateway, which are the router's. net_nat.c returns NAT_LOCAL for them
    (host-tested).
  - So the board's TCP reaches the Amiga exactly as on PaulaNET. Transfer runs unchanged over romnet: AmiTCP sees an
    ordinary TCP connection from 10.42.0.1.
- **Nothing is invented in parallel:** no new file protocol, no new server API, no new UI.

**Shared with the WiFiFloppy, as they are:**
- Transfer (the Amiga program, tools/receive).
- Its protocol and the board's engine for it (amiga_send.c).
- The TCP side (amiga_tcp.c, given 10.42.0.2 as the Amiga's address).
- The server's Transfer API and the NET: device model, Queue and trust key.

**Left for webadf#9:**
- Building amiga_send.c and amiga_tcp.c into the wifirom main board, with their pcb and PSRAM budgets.
- The server knowing a wifirom board as a NET: device (its kind, its row under NET:, its key).
- Putting Transfer on romnet's install disk (the pinned binary, as the PaulaNET disk does).
- The two networks sharing one settings and status path.

### What reusing PaulaNET/Transfer costs over romnet (owner's ruling 2026-11-30: reuse it unless it hurts)
A model against the transport's measured ~101 KB/s each way (bench 3b, R = 103,000 B/s). The inputs are from the
code: wifi-floppy amiga_send.h, the PaulaNET phase-4 spec's D2, lwipopts.h.

**The protocol itself costs nothing material:**
- Transfer's control traffic is a few lines a file (FILE, GO, OK, PUT, TAKE, MORE, END).
- Its data is raw bytes in 16 KB chunks.
- Uploads run within a 32 KB credit, so the next chunk is sent while the board posts the last.

**What does cost something:**
1. **TCP at the link's MTU (any TCP over romnet, not Transfer's).** 40 bytes of headers in every 576-byte datagram is
   7 %, so ~94 KB/s of payload. The Amiga's ACKs are small UP frames, about 95 a second at full speed, roughly 13 % of
   the UP side's frame capacity; they share sessions with the data.
   - **Fix (later, both networks gain nothing from it):** a bigger RN_MTU needs a bigger link send buffer on the
     adapter, which has no USB RAM to spare.
2. **Web to Amiga: the board fetches a chunk, then forwards it, then fetches the next (D2).** The chunk is written to
   lwIP's TCP, which queues at most TCP_SND_BUF = 8 x 1460 = 11,680 bytes. So the next HTTPS fetch can start only once
   all but 11,680 bytes of the chunk are on the link, and the fetch and the link overlap by at most 11,680 / R =
   113 ms.
   - **Model:** rate = 16384 / (t_fetch + 16384 / R - min(t_fetch, 113 ms)), where t_fetch is the server's turnaround
     for a 16 KB ranged GET.

     | t_fetch | Rate |
     |---|---|
     | up to 113 ms | 101 KB/s (no cap) |
     | 150 ms | 84 KB/s |
     | 200 ms | 65 KB/s |
     | 300 ms | 46 KB/s |

   - **The cap is real only if the server's chunk turnaround is over ~113 ms.** The floppy's log can show it: the time
     between its chunk GETs. That is to be measured on the bench before anything changes.
   - **The smallest change that removes it, and helps PaulaNET too:** let a whole chunk queue at once. Either
     `TCP_SND_BUF >= 16 KB` (lwIP's heap, used only while a chunk drains), or fetch chunk k+1 into PSRAM while chunk k
     drains (the floppy already has a PSRAM ring for uploads). Then rate = 16384 / max(t_fetch, 16384 / R): no cap up
     to t_fetch = 158 ms on romnet, and on PaulaNET (47.5 KB/s, 345 ms a chunk) the fetch hides entirely.
   - **Not done now:** webadf#9 makes it, with the measurement.
3. **Amiga to web (uploads):** already overlapped by the 32 KB credit: rate = min(R, 16384 / t_post), no cap up to
   t_post = 158 ms.
4. **The board's CPU:**
   - On the floppy, amiga_send.c runs on core1 beside its HTTPS client. On the wifirom main board the HTTPS connection
     is core0's (net_main.c), so amiga_send.c belongs there, with the cloud poll it already shares the connection with
     (one HTTPS request per as_step).
   - The romnet pump stays on core1, which spends its time waiting on SPI.
   - TLS at ~100 KB/s is a small part of an RP2350 core (mbedTLS AES-GCM runs at MB/s).
   - **No contention, no change.**
5. **The device's polling:** one session per VBL takes up to RX_MAX = 8 datagrams down (4.6 KB / 20 ms = 230 KB/s),
   above the transport's rate. No cap.

**Verdict:** reuse PaulaNET's Transfer path as it is. The one place it can cap romnet is (2), and only if the server's
chunk turnaround is over ~113 ms. The fix is a change to the shared path (a whole chunk queued, or the next one
prefetched) that helps PaulaNET as much, not a romnet-only path.

## Phase 5: Transfer over romnet (webadf#9's first step; owner: reuse PaulaNET's Transfer and board code)

The wifirom main board serves Transfer's protocol to the Amiga over romnet exactly as a WiFiFloppy does over PaulaNET,
and the web app shows it under NET: as one more board. Nothing new on the Amiga (Transfer as it is, through any
SANA-II stack on romnet.device), on the wire (Transfer's protocol), or on the server's device API.

### What runs where (main board, core0: the network core, which owns the HTTPS connection)
- **amiga_send.c** (wifi-floppy, compiled in place): the protocol engine, unchanged. Its inputs: Network on = the
  router on (`rom net on`), the Amiga's address = 10.42.0.2 (fixed), the poll's `xfer.v` and `req.v`; "the Amiga's
  driver is live" = a romnet session within the last 10 s (the router's link counters moving).
- **amiga_tcp.c** (wifi-floppy, compiled in place), split in two: its lwIP socket half (`amiga_tcp_sock_ops`: the
  connection to Transfer's port 6800, the line ring, the upload's raw ring) is shared; its HTTPS half stays the
  floppy's (device_client.c). The main board's HTTPS half is **rom_xfer_ops.c** (rom_xfer.c puts the halves, the
  buffers and the key together): the same eight requests (send queue,
  chunk, done; upload open, chunk, close; request queue, answer), on rom_client.c's connection and framing. The
  socket reaches 10.42.0.2 through the rn0 netif (phase 4), so lwIP's TCP to the Amiga goes down the link.
- **The board key** (the trust key Transfer checks for uploads and NET: volumes): key_store.c (wifi-floppy) in the
  sector the floppy uses, 8 from the top; free on the main board (it uses 2-6). Generated at the first boot, as on the
  floppy; its first four digits go in the status report (`upKey`).
- **The loop** (net_main.c): as_tick every pass; while as_has_work, one as_step instead of the long poll (one HTTPS
  request per pass, as on the floppy); a reconnect due ends a held poll (the transport's interrupted hook). The poll
  says `xferAck`, `rx`, `reqAck` and, with Transfer 2+, `rxv`, `browse`, `write`, so the server sends `xfer` and `req`
  as it does to a floppy (/api/device/poll is shared).
- **Buffers in PSRAM:** the queue (6 KB), the chunk ring (32 KB), the line ring (48 KB), the upload and request state.

### The server
`listSendTargets` (src/lib/send-targets.ts) takes rom boards as well as floppies: a rom board is a target once it has
reported Transfer's state (`sendRxAt` set: only firmware with this phase sends `rx`). Its `network` is always on (romnet
is its one way to the Amiga; `rx` says whether Transfer answers). Everything after (Queue, volumes, Read and Write, the
key) is the floppy's code path, keyed by device id.

### What it costs (the model; measured on the bench)
The transport carries ~101 KB/s each way (bench 3b). On top of that:
1. **TCP over romnet:** 576-byte datagrams, MSS 536: 93 % of the link is payload (~94 KB/s).
2. **The device's cadence sets the round trip:** a datagram to the Amiga waits for the next session, one per VBL
   while busy, so the Amiga's ACKs come back one or two frames later (20-40 ms).
3. **amiga_tcp.c's send cap: 4 MSS in flight** (the floppy's: its link drains slowly, and every queued byte is in the
   lwIP heap). The MSS there is lwIP's configured TCP_MSS, 1460, so the cap is 5,840 bytes (eleven 536-byte segments
   over romnet) per 20-40 ms round trip: 146-292 KB/s, above the link. **No cap; unchanged.**
4. **The web side** (fetch, then forward; the 113 ms overlap) is as modelled in phase 4: no cap while the server's
   chunk turnaround is under ~113 ms.

**Expected:** about 90 KB/s each way for a file, against ~47 KB/s on PaulaNET, if the device's cadence holds two
frames of ACKs.
5. **Measured on the bench (3adde55e): 13-14 KB/s each way.** The cause wasn't in the model: romnet.device handed each
   datagram it took down to a CMD_READ the stack had posted, and dropped those beyond them. Roadshow keeps only a few
   reads out, and a session took up to 8, each already acknowledged to the main board, so TCP lost and retransmitted.
   Fixed in the driver (datagrams wait in its buffer, a session takes only what fits, a read arriving wakes it). Host
   model: 64 datagrams down with 2 reads posted a turn, 48 lost before and 0 after, 42 KB/s at the VBL even then.
   Still to measure on the bench: the rate with the fix, and the 68000's share (the device's session reads ~26 cycles a
   byte up and 17 down; Roadshow and Transfer need theirs).
6. **Bench of 473c14ac: still 14 KB/s, and sessions of 60-90 ms under Disable().** A session waited for each DOWN the
   main board said was coming, at the main board's pace. Now:
   - A session's frame work has a budget (5.5 ms; another UP only if its words fit), and what it leaves goes in the
     next turn 4 ms later.
   - The adapter takes a DOWN from the knock on, so the knock wait covers the main board's POLL.
   - Host model: Disable() at most 8.4 ms down and 8.9 ms up a session; 55 KB/s down and 85 KB/s up.
   - What bounds the rate down: about two DOWNs fit a session (~2 ms each on the link). Raising it means more per
     session (a longer budget) or more sessions (a shorter gap), both against the 68000's time for everything else.
7. **Bench of 61b0a9c8: still ~13 KB/s.** The model's own session figures (the adapter's new counters) showed the
   follow-on turns weren't happening. A session that took two DOWNs and ran out of budget looked like a session with no
   more work, so the next turn waited for the VBL. rnc_turn now reports `more_down` (its last DOWNPOLL brought a frame,
   or said the main board holds one), and the device turns again 4 ms later. Model: 89 KB/s down and 85 KB/s up;
   Disable() at most 8.4 ms. `rom xfer stats` shows on the real system where the time goes: the sessions and their
   gaps, refusals by why, each file's HTTPS time against its Amiga time, and the TCP connection's state.
8. **Bench of 7ba59c6d (`rom xfer stats`): 12 KB/s; HTTPS 3.9 s and the Amiga side 11.9 s, one after the other; 232
   late refusals; sessions at idle pace between bursts; one of 22.7 ms.**
   - UPWAIT, said before every LOCK, answers UPCLEAR_DOWN when a DOWN is in or the main board holds one. The driver
     then turns again 4 ms later, and a late DOWN costs one resend, not an idle turn.
   - The UP's BUSY retries are budgeted (an UP not taken goes back to the queue), and every wait ends 3 ms past the
     budget (RN_HARD_TICKS).
   - The next chunk is prefetched into the other half of the chunk buffer while this one goes out (amiga_send.c,
     shared), and during each HTTPS request the main board's transport hook pumps the chunk to the Amiga (as_pump).
     The web side and the Amiga side overlap: the rate becomes min(the link, 16 KB / the chunk's turnaround), not one
     after the other.
   - Model, a datagram every 8 ms offered (~68 KB/s): 67 KB/s, no late refusals, Disable() at most 8.4 ms. The bench measures the Transfer rate both ways, and the time between the board's chunk GETs.
9. **Root cause (bench 634a5cda, still 12 KB/s; wifi-rom/BRINGUP.md has the figures).** The host model now carries TCP:
   lwIP 2.2's sender and its timers, amiga_tcp's cap, Transfer's engine with its HTTPS fetches, the router's ring, a
   BSD receiver, and the 68000 shared between the driver's sessions, Roadshow and Transfer.
   - **TCP loss is ruled out for that file.** ssthresh 1072 with cwnd 15008 after it means ~200 KB acked loss-free
     since the one RTO-class event, which came while cwnd was at most 2144 (the SYN, or the file's first segments).
   - **The refusals, aborted reads and link errors lose nothing.** The main board keeps each DOWN until it is
     delivered.
   - **What the model needs to reproduce the bench:** 13 KB/s, ~0.7 frames a session, cwnd 15008, ssthresh 1072, rto
     1500, no retransmissions. It needs one thing: the Amiga spending ~60 ms a KB in Transfer and Roadshow. Then the
     68000 is ~2% idle and the Amiga's window falls under 1 KB, holding the board back most of the file.
   - **Why ~60 ms a KB is plausible:** Transfer over PaulaNET was 13-14 KB/s where ftp got 47.5 KB/s on the same
     link. Transfer's CRC-32 byte loop alone is 108 cycles a byte.
   - **The link and TCP alone give 50 KB/s here, bounded by HTTPS** (16 KB per 300 ms fetch).
   - **The bench's "97% idle" and the missing CPU-per-KB line were the idle after the copy.** INFO now reports the
     last window that moved data.
   - **The fix points at the Amiga's CPU per KB (Transfer first), not at romnet or TCP.** To be confirmed by the new
     per-file TCP watch and the driver's in-copy idle share, and by ftp over romnet0 as a control. The model's gain:
     each 10 ms a KB out of Transfer is +3-7 KB/s at this level, and the ceiling is the 50 KB/s HTTPS bound.

### Proof
- Host: rom_xfer.c's requests against a fake transport (paths, methods, bodies, statuses); the poll path with the
  Transfer parameters; key handling; the server's target list with a rom board (tests next to send-targets).
- amiga_send.c's own host tests (wifi-floppy) already cover the protocol; nothing in it changes.
- Bench: a file to the Amiga from Queue, a file from the Amiga, a NET: volume listed, read and written, all over
  romnet on the owner's Workbench (Roadshow, romnet0 started by hand beside PaulaNET).

### One Amiga, one or two boards (owner's requirement 2026-11-30)
People may have only a WiFiFloppy, only a wifirom, or both on the same Amiga. Sending to the Amiga, uploads from it,
NET: browse and write, trust, install and settings must work in all three cases.

**1. Trust (built: Transfer 2.15).**
- Transfer trusts up to four board keys, newest first, kept in ENVARC:webadf/BoardKeys. "Trust this board" (TRUST) adds
  the connected board's key; it no longer replaces the one before. A fifth board accepted drops the oldest.
- The security property is kept: only boards the owner accepted are trusted (the very first board on trust-on-first-use,
  as before). Keys never leave their boards; the server sees four digits. An org-shared key was rejected: the server
  would have had to hand keys to boards.
- ENVARC:webadf/BoardKey still holds the newest key alone. A Transfer before 2.15 reads only that file, so it trusts
  that one board and never a stranger. With two boards it behaves as it always did: the other board connects as
  "other" (downloads still work; uploads and NET: are off for it) until TRUST, which then replaces the first.
- Seeing and removing them: `Transfer BOARDS` lists the trusted boards by the four digits the web app shows;
  `Transfer FORGET <digits>|ALL` stops trusting one, which then asks again.
- The web: Transfer answers "browse off" both when Read is unticked and when it doesn't trust the board, so the pane
  says "Tick Read in Transfer on A500, and trust this board there (a Transfer before 2.15 trusts one board only)".
- Transfer 2.15 goes out on the PaulaNET disk (9e1a29f7; 0256185b, as first deployed, still served) and romnet's install disk.

**2. Which board serves an Amiga that has both (built; owner's decision 2026-11-30: the fastest link by default, the
person can prefer either).**
- The constraint: Transfer answers one board at a time. A second board connecting while the first holds the connection
  hears "ERR - busy". Each board holds its connection while idle (pings).
- Knowing the two reach one Amiga: the person says so. Boards aren't grouped into machines yet, so this is the minimal
  form: on the wifirom's card, "Same Amiga as <WiFiFloppy>", and "Files go through: the faster link (this board) /
  this board / the floppy". It's stored on both rows (devices.same_amiga_as, .link_prefer; migration 0066;
  POST /api/devices/[id]/amiga-link). No firmware or Transfer change is needed for the link itself. A stable per-Amiga
  id from Transfer could find the pair by itself later; it isn't needed for this.
- The serving board (amiga-link.ts servingBoard): the preferred one ('auto': the wifirom; romnet ~100 KB/s against
  PaulaNET's ~47), unless it is offline, or Transfer isn't connected to it while it is to the other. The second case
  covers a board that doesn't stand back yet, which holds Transfer's one connection.
- The web: of a linked pair only the serving board is a target. NET: shows the Amiga once ("<other> standing by" on its
  row), and sends, browsing and writing go through it. Unlinked boards are two rows, as before.
- Standing back: the poll sends the other board `xfer.standby: 1`. It starts no connection to Transfer, and lets go of
  an open one once nothing moves on it (a file in flight, an upload or a request answer finishes first), so Transfer is
  free for the serving board. A board echoes its standing (`xferStandby=0|1`), and the server answers with a body
  whenever that differs, so a change (the serving board going offline) arrives at once. standby goes only to boards
  that echo it: a floppy before this reads `xfer` into 48 bytes and would drop an object that doesn't fit. Such a floppy
  doesn't stand back, and the serving rule's second case covers it.
- Uploads (Transfer SEND) land in STASH: exactly once, whichever board carries them. Transfer has one upload queue; a
  file leaves it only after the board's DONE. A file cut off on one board starts again, whole, on the other as a new
  upload. The cut one never closes, so it never reaches STASH: (it expires in 24 h, as any abandoned upload).

**3. Each board alone.**
- A floppy alone behaves exactly as before: the floppy's minimums still gate floppies (floppyFwAtLeast), its tests stay
  green, and Transfer 2.15 with one key is Transfer 2.14.
- A wifirom alone works end to end: romnet's install disk carries Transfer (the pinned build) and Install puts it in
  SYS:Tools and C:. NET: and the gates take a rom board by what it reports.

**4. Two network interfaces on one Amiga (PaulaNET's and romnet0).**
- Addresses: romnet0 is always 10.42.0.2, point-to-point to 10.42.0.1 (/30). PaulaNET's interface keeps its own address
  on the LAN. The two never overlap, unless the LAN itself is 10.42.0.0/30 (not supported; the ReadMe says so).
- Default route and DNS: exactly one network owns them. Install asks, default No. With No, romnet0 goes to
  SYS:Storage/NetInterfaces, adds no route and no name server, and the other network's are untouched. With Yes, it
  goes in DEVS:NetInterfaces and sets the default route and name server only if none are set.
- Reaching the Internet through romnet while PaulaNET owns the default: a host route (AddNetRoute HOSTDESTINATION ...
  VIA 10.42.0.1).
- Transfer: each board reaches Transfer at the Amiga's address on its own link, and Transfer listens on all
  interfaces, so both boards find it side by side. Which one is served is rule 2.

**Bench:**
- Trust: with both boards, trust each once (2.15) and check both stay trusted across a reboot. With 2.14 on the same
  Amiga, check that the second board asks again.
- The romnet install disk: Install puts Transfer in place; a wifirom-only Amiga sends, uploads, browses and writes.
- Both boards live and linked on the wifirom's card: NET: shows the Amiga once, through the wifirom; the floppy (with
  this firmware) lets Transfer go within a few seconds. Prefer the floppy: they swap. Switch the wifirom off: the floppy
  serves. With an older floppy firmware: whichever holds Transfer serves, and its row says so.
- A floppy-only Amiga: a send, an upload and a NET: browse, as before.

### One network driver disk, three setups (owner 2026-11-30: "just make everything work when the user has both
wifirom and wififloppy, or either")
The PaulaNET: disk carries both drivers (PaulaNET.device, romnet.device), both interface files (eth0, romnet0),
Transfer and NetProbe. Install copies them, writes each interface file only if missing, and starts at boot (a line
each in S:User-Startup, once) the networks of the boards it finds. NetProbe ROMNET knocks as the driver does (a loaded
romnet.device counts as found); NetProbe PAULANET checks that DF1's handler holds the PaulaNET: volume, touching no
disk. It asks only when it finds neither. romnet0 adds no route or name server unless romnet alone starts at boot (and
then only if none is set). The acceptance checklist:

1. **WiFi floppy only.** Install: PaulaNET.device, Transfer, eth0 at boot, nothing asked, no route written. NET:, send,
   browse and write over PaulaNET as before.
   - Host: uae-test.sh 31|204 netinstall, scenario 6 (PaulaNET found); the existing install scenarios (WBStartup).
   - Bench: Network mode, Install from DF1 on a clean Workbench. `AddNetInterface eth0` from S:User-Startup after a
     reboot, then a file sent and an upload.
2. **wifirom only.** The same disk, downloaded (`/api/paulanet-disk`) to a floppy or emulator. Install: romnet.device,
   Transfer, romnet0 at boot, the default route and name server through 10.42.0.1 if none was set, nothing asked.
   Everything over romnet.
   - Host: netinstall scenario 4 (romnet found), scenario 5 (an existing route kept); NetProbe built with the session
     check (no ROM code under Disable()).
   - Bench: Install with the wifirom fitted, `rom net on`, a reboot, then a send, an upload, browse and write.
3. **Both.** Both drivers, both interfaces up at boot without fighting: PaulaNET's DHCP owns the default route and
   name server, romnet0 is point-to-point only. Transfer trusts both boards (2.15). The web serves through the faster
   link by default (the link/prefer settings, phase 5 rule 2). Uploads land once.
   - Host: netinstall scenarios 2 and 3 (both found; run twice: each line once; the owner's eth0, romnet0 and
     User-Startup kept; no route); the pair rules' tests (same_amiga_as, link_prefer, standby).
   - Bench: Install with both boards; after a reboot both interfaces up (ShowNetStatus), a ping of 10.42.0.1 and of the
     LAN; a file sent (it goes through the serving board), an upload (in STASH: once).
   - Neither found (scenarios 1 and 7: NetProbe run on an emulated 68000 under Kickstart 3.1 and 2.04, finding
     neither): Install asks for each.

### Option (c): romnet's file channel (owner's decision 2026-11-30)
Transfer's protocol unchanged, its transport replaced on a wifirom. The bench (b76a82c7) put the 68000's time at
~82 ms a KB at 12 KB/s: romnet's sessions ~28 (per-ACK UPs, each waiting for the board's POLL with interrupts off),
Roadshow and Transfer ~54 (its CRC-32 alone 19-34). The channel removes both TCP/IP on the Amiga and the ACKs.
- **Frames:** beside the IP datagrams in the same DOWNs and UPs, told apart by their first byte (RN_STR_TAG 'S'; IPv4's
  is 0x4N). Header 16 bytes: kind, connection, position, ack, edge (rn_stream.h); 560 bytes of data a frame.
- **Reliability:** byte positions with go-back. Board to Amiga the link loses nothing (net_echo.c resends until
  delivered). Amiga to board an UP can be lost after its UPOK (the adapter drops it past RN_HOLD_US); the Amiga goes back
  after 25 VBLs with no progress. A receiver takes data at its position only.
- **Flow:** the window is the receiver's free buffer (the Amiga's 16 KB). The Amiga acknowledges only with the window's
  updates (every 4 KB read), so a 100 KB download costs ~24 UPs against ~130 TCP ACKs.
- **romnet.device unit 1** (rn_stream_dev.h): LISTEN, ACCEPT, READ, WRITE, CLOSE, UNLISTEN. Its frames take the
  session's slots after the stack's datagrams, and those not sent are owed again. Those that come down are taken out
  before the datagrams go to the stack. LISTEN is said again every 10 s while no connection is open.
- **The board** (rom_stream.c): amiga_send.c's socket ops over the channel. rs_dual_ops uses them when a listener was
  heard within 35 s, else lwIP's TCP. An older Transfer, an older driver, and the WiFi floppy keep TCP.
- **The CRC (per file):** on the channel the board computes each file's CRC-32 as it fetches the chunks, and holds
  back the last chunk if it doesn't match the queue's. FILE says "-" for the CRC, and Transfer 2.16 skips its own.
  What still guards the bytes: TLS to the board, the link's CRC-32 to the adapter, the frame sum to the Amiga. Lost:
  the end-to-end check over the board's and the Amiga's own memory and code.
- **Model:** the same link, sessions and A500+ costs that give TCP 12-13 KB/s. A 200 KB file goes at 50 KB/s
  (HTTPS-bound: 16 KB a 300 ms fetch) with 47 UPs. With no HTTPS limit it is 69 KB/s; keeping Transfer's CRC gives
  26 KB/s.
  - Caveat: the model's sessions are shorter than the bench's for UP-heavy traffic. With few UPs that gap matters less,
    and `rom xfer stats` now prints the POLL rate to calibrate it.
- **Proof:**
  - Host: rn_stream's endpoint (UPs lost, unsent frames, FIN, a new connection, an old one's frame);
    test_stream_e2e (amiga_send.c and rom_stream.c, rn_stream both sides, Transfer's core on its test disk: the file
    whole, the board's CRC, none on the Amiga, a mismatch never completes, no listener -> TCP).
  - Build checks: romnet.device's session check (it caught a compiler-made memcpy: CopyMem, ROM); no libnix
    arithmetic; no packed structures.
  - FS-UAE (68000, Kickstart 3.1): Transfer 2.16 with this romnet.device in DEVS:Networks passes every TCP scenario.


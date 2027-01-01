// The A500 rev 3/5 socket (rom_bus.pio: a17_copy): that program and rom_addr, as pioasm makes them (the Makefile checks
// the words when the adapter's build is there), on a small PIO emulator with the socket's pins between them. What counts:
// on a rev 3/5 every read's address comes out whole from the reset's first vector on, and on any later board, where the
// 68000 drives the pin the copy would drive, the copy never starts.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static const uint16_t REV5[] = {0xe021, 0x202c, 0x00c6, 0x0046, 0xe081, 0xa000, 0x20ac, 0x0001};
static const uint16_t ADDR[] = {0x00c0, 0x402d, 0x4012, 0x4061, 0x00c0, 0x0004};
enum { WRAP5 = 5 };   // a17_copy: .wrap_target = .wrap = 5
// Pins as the PIOs number them, GPIO 16 = 0.
enum { OE = 0, A0 = 2, A17 = 19, P36 = 20 };
#define X_TABLE (0x20000000u >> 19)

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

typedef struct {
    bool rev5;             // the socket's wiring
    uint32_t pins;
    uint32_t x5, pc5; bool dir, out;            // a17_copy
    uint32_t pc, isr, n, got, words;            // rom_addr
    uint32_t clashes;      // cycles both the PIO and the 68000 drove pin 1
} sock_t;

static uint32_t ror(uint32_t v, unsigned n) { return n ? v >> n | v << (32 - n) : v; }

static void step5(sock_t *s) {
    uint16_t w = REV5[s->pc5];
    unsigned a = w & 31, next = s->pc5 == WRAP5 ? WRAP5 : s->pc5 + 1;
    switch (w >> 13) {
    case 0: {
        unsigned c = w >> 5 & 7;
        bool take = c == 0 || (c == 2 && s->x5 != 0) || (c == 6 && (s->pins >> P36 & 1));
        if (c != 0 && c != 2 && c != 6) abort();
        if (c == 2) s->x5--;
        if (take) next = a;
        break;
    }
    case 1:   // wait pol pin n, from in base
        if ((w >> 5 & 3) != 1) abort();
        if ((ror(s->pins, P36) >> a & 1) != (w >> 7 & 1u)) return;
        break;
    case 5:
        if (w != 0xa000) abort();
        s->out = s->pins >> P36 & 1;
        break;
    case 7:
        if ((w >> 5 & 7) == 1) s->x5 = a;
        else if ((w >> 5 & 7) == 4) s->dir = a & 1;
        else abort();
        break;
    default: abort();
    }
    s->pc5 = next;
}

static void step_addr(sock_t *s) {
    uint16_t w = ADDR[s->pc];
    unsigned a = w & 31, next = (s->pc + 1) % 6;
    if (w >> 13 == 0) {
        unsigned c = w >> 5 & 7;
        if (c != 0 && c != 6) abort();
        if (c == 0 || (s->pins >> OE & 1)) next = a;
    } else if (w >> 13 == 2) {
        unsigned src = w >> 5 & 7;
        uint32_t d = src == 0 ? ror(s->pins, A0) : src == 1 ? X_TABLE : src == 3 ? 0 : (abort(), 0);
        s->isr = s->isr << a | (d & ((1u << a) - 1));
        if ((s->n += a) == 32) { s->got = s->isr; s->words++; s->n = 0; }
    } else abort();
    s->pc = next;
}

// One 200 MHz cycle. The pads: pin 1 (A17) from the 68000 on a later board, from the copy once it drives, else the
// pull-down; pin 31 is the 68000's A18 on a rev 3/5, +5 V on a later board. high: what the 68000 puts on its A18.
static void cycle(sock_t *s, bool oe, uint32_t low17, bool high) {
    if (s->dir && !s->rev5) s->clashes++;
    bool a17 = s->rev5 ? s->dir && s->out : high, p36 = s->rev5 ? high : true;
    s->pins = (uint32_t)oe << OE | 1u << 1 | low17 << A0 | (uint32_t)a17 << A17 | (uint32_t)p36 << P36;
    step5(s);
    step_addr(s);
}

// A 68000 read of word idx: the bus let go (pulled up, so its A18 floats high), the address, /OE low 12 cycles (60 ns)
// later, /OE high again. Returns the word index the adapter would have fetched.
static uint32_t rd(sock_t *s, uint32_t idx) {
    for (int i = 0; i < 14; i++) cycle(s, true, 0x1ffff, true);
    for (int i = 0; i < 12; i++) cycle(s, true, idx & 0x1ffff, idx >> 17);
    uint32_t before = s->words;
    for (int i = 0; i < 60; i++) cycle(s, false, idx & 0x1ffff, idx >> 17);
    CHECK(s->words == before + 1);
    for (int i = 0; i < 6; i++) cycle(s, true, idx & 0x1ffff, idx >> 17);
    CHECK((s->got & ~0x7ffffu) == 0x20000000u);
    return s->got >> 1 & 0x3ffff;
}

static sock_t fresh(bool rev5) { return (sock_t){.rev5 = rev5}; }

static void boot(bool rev5, uint32_t pc_idx) {
    sock_t s = fresh(rev5);
    for (int i = 0; i < 5000; i++) cycle(&s, true, 0x1ffff, true);   // the 68000 held in reset: no reads
    CHECK(!s.dir);
    for (uint32_t i = 0; i < 4; i++) CHECK(rd(&s, i) == i);           // the vectors: right from the first one
    CHECK(s.dir == rev5);                                             // found before the first instruction
    for (uint32_t i = 0; i < 8; i++) CHECK(rd(&s, pc_idx + i) == pc_idx + i);
    for (uint32_t i = 0; i < 20000; i++) { uint32_t a = (uint32_t)rand() & 0x3ffff; CHECK(rd(&s, a) == a); }
    for (uint32_t i = 0; i < 4; i++) CHECK(rd(&s, i) == i);           // a later reset
    CHECK(s.clashes == 0 && s.dir == rev5);
}

int main(void) {
    for (int r = 0; r < 2; r++) {
        boot(r, 0x00069);   // $F800D2: a 512 KB Kickstart
        boot(r, 0x20069);   // $FC00D2: a 256 KB one
    }
    // The adapter started late, in the middle of the upper half's code: not found there, found at the next two low reads.
    sock_t s = fresh(true);
    for (uint32_t i = 0; i < 100; i++) rd(&s, 0x20100 + i);
    CHECK(!s.dir);
    rd(&s, 5); CHECK(!s.dir);
    rd(&s, 6); CHECK(s.dir);
    CHECK(rd(&s, 0x3ffff) == 0x3ffff);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}

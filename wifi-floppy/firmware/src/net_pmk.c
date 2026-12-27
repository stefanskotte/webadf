// See net_pmk.h. SHA-1 lives here and nowhere else: WPA2's key derivation is defined on it, and turning it on in
// mbedTLS would also offer it to TLS.
#include "net_pmk.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t h[5]; } sha1_t;
static const sha1_t SHA1_START = { { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u } };
#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

// One 64-byte block, as 16 big-endian words; w is used up.
static void sha1_block(sha1_t *s, uint32_t w[16]) {
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 80; i++) {
        if (i >= 16) {
            const uint32_t x = w[(i + 13) & 15] ^ w[(i + 8) & 15] ^ w[(i + 2) & 15] ^ w[i & 15];
            w[i & 15] = ROL(x, 1);
        }
        uint32_t f, k;
        if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else             { f = b ^ c ^ d;                   k = 0xCA62C1D6u; }
        const uint32_t t = ROL(a, 5) + f + e + k + w[i & 15];
        e = d; d = c; c = ROL(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}

// The rest of a message whose first block (64 bytes) is already in `s`: n <= 55 bytes.
static void sha1_tail(sha1_t *s, const uint8_t *p, unsigned n) {
    uint32_t w[16] = {0};
    for (unsigned i = 0; i < n; i++) w[i / 4] |= (uint32_t)p[i] << (24 - 8 * (i % 4));
    w[n / 4] |= 0x80000000u >> (8 * (n % 4));
    w[15] = (64 + n) * 8;
    sha1_block(s, w);
}

// HMAC-SHA1 with the two key pads already hashed (once per key, not once per round).
typedef struct { sha1_t in, out; } hmac_t;
static void digest_bytes(const sha1_t *s, uint8_t d[20]) {
    for (int i = 0; i < 20; i++) d[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}
static void hmac_start(hmac_t *m, const uint8_t *key, unsigned n) {   // n <= 64
    uint32_t k[16] = {0}, w[16];
    for (unsigned i = 0; i < n; i++) k[i / 4] |= (uint32_t)key[i] << (24 - 8 * (i % 4));
    m->in = m->out = SHA1_START;
    for (int i = 0; i < 16; i++) w[i] = k[i] ^ 0x36363636u;
    sha1_block(&m->in, w);
    for (int i = 0; i < 16; i++) w[i] = k[i] ^ 0x5C5C5C5Cu;
    sha1_block(&m->out, w);
}
static void hmac(const hmac_t *m, const uint8_t *p, unsigned n, uint8_t d[20]) {
    sha1_t s = m->in;
    sha1_tail(&s, p, n);
    digest_bytes(&s, d);
    s = m->out;
    sha1_tail(&s, d, 20);
    digest_bytes(&s, d);
}

static struct { uint8_t id[20]; char hex[NET_PMK_HEX + 1]; bool ok; } s_kept[NET_PMK_KEEP];
static int s_next;

const char *net_pmk_hex(const char *ssid, const char *pass) {
    const size_t sl = strlen(ssid), pl = strlen(pass);
    if (sl < 1 || sl > 32 || pl < 8 || pl > 63) return NULL;
    static hmac_t m;                  // static: off core1's stack
    uint8_t salt[32 + 4] = {0}, u[20], t[20];
    hmac_start(&m, (const uint8_t *)pass, (unsigned)pl);
    memcpy(salt, ssid, sl);
    // What the kept keys are told apart by: a MAC of the name under this password (block number 0, which the key
    // itself never uses), so no password is kept here.
    uint8_t id[20];
    hmac(&m, salt, (unsigned)sl + 4, id);
    for (int i = 0; i < NET_PMK_KEEP; i++)
        if (s_kept[i].ok && memcmp(s_kept[i].id, id, sizeof id) == 0) return s_kept[i].hex;

    const int at = s_next;
    s_next = (s_next + 1) % NET_PMK_KEEP;
    s_kept[at].ok = false;
    char *hex = s_kept[at].hex;
    int o = 0;
    for (int b = 1; o < NET_PMK_HEX; b++) {   // PBKDF2: block 1 gives 20 bytes of the 32, block 2 the rest
        salt[sl + 3] = (uint8_t)b;
        hmac(&m, salt, (unsigned)sl + 4, u);
        memcpy(t, u, sizeof t);
        for (int i = 1; i < 4096; i++) {
            hmac(&m, u, 20, u);
            for (int j = 0; j < 20; j++) t[j] ^= u[j];
        }
        for (int i = 0; i < 20 && o < NET_PMK_HEX; i++) {
            hex[o++] = "0123456789abcdef"[t[i] >> 4];
            hex[o++] = "0123456789abcdef"[t[i] & 15];
        }
    }
    hex[NET_PMK_HEX] = 0;
    memcpy(s_kept[at].id, id, sizeof id);
    s_kept[at].ok = true;
    return hex;
}

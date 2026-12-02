// Host tests for rom_jobs.c (running webadf's ROM jobs) against a fake link and fake transfers, and for the link
// frames ARRANGE and READ against the adapter's layout (firmware/adapter/src/link.c, the comment at the top).
// Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "link_frames.h"
#include "link_retry.h"
#include "menu_config.h"
#include "rom_jobs.h"
#include "sha256.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define CHECK_STR(got, want) do { if (strcmp((got), (want))) { \
    printf("  FAIL %s:%d:\n    got  \"%s\"\n    want \"%s\"\n", __FILE__, __LINE__, (got), (want)); failures++; } } while (0)

#define K256 262144u
#define K512 524288u

// ---------------------------------------------------------------------------------------------------------------
// The fake link: per port, an adapter with a list, and the image bytes behind each entry (for READ).

typedef struct {
    bool powered;
    link_status_t hello_st;
    link_hello_t hello;
    link_list_t list;
    uint8_t *bytes[LINK_MAX_IMAGES];
    link_status_t fail_upload, fail_delete, fail_arrange, fail_restart, fail_read, fail_list;
    link_status_t fail_list_after;   // set as fail_list on the other port when this port's upload fails
    int uploads, deletes, arranges, restarts, reads;
    uint8_t last_flags;   // the last upload's WRITE_BEGIN flags
    uint32_t store_room;  // the store's space while its table is full (HELLO's free is 0 then)
    int last_delete, last_restart;
    link_ref_t arr_order[LINK_MAX_IMAGES];
    int arr_n;
    bool arr_has_def;
    link_ref_t arr_def;
    uint16_t max_read;
    link_status_t fail_menu_set;
    int menu_sets;
    uint8_t menu[LINK_MENU_BLOB_MAX];
    uint16_t menu_len;
    // the boot menu's fetch, as the adapter takes it (link.c fetch_write): the frames that came, in order
    int fetch_calls;                 // link_upload_fetch calls
    int frames, data_frames;
    uint8_t frame_cmd[600];
    uint32_t frame_pos[600];         // WRITE_DATA's pos
    size_t begin_len;                // WRITE_BEGIN's request length (10: with the flags byte)
    uint8_t begin_flags;
    int want_gone_after;             // > 0: the want goes once this many WRITE_DATA frames are in (Esc on the Amiga)
    int timeout_at;                  // > 0: this WRITE_DATA frame is taken but its answer lost (LINK_E_TIMEOUT)
    bool writing;
    uint32_t w_size, w_crc, w_pos;
    uint8_t *w_buf;
    // the menu's ROM: folder (LIB_PAGE), as the adapter takes it (link.c 0x0C)
    int lib_pages;                   // link_lib_page calls
    uint8_t lib_frame[LINK_LIB_PAGE_FRAME];
    size_t lib_len;                  // the last frame's bytes
    link_status_t lib_answer;        // the adapter's status for it
} fake_port_t;

static fake_port_t F[LINK_PORTS];
static uint32_t le32(const uint8_t *p);

bool link_lock(uint32_t ms) { (void)ms; return true; }
void link_unlock(void) {}
static int s_seq;   // link_seq_begin's depth: every write under it, let go at every end
bool link_seq_begin(uint32_t ms) { (void)ms; s_seq++; return true; }
void link_seq_end(void) { s_seq--; }
bool link_powered(int port) { return F[port].powered; }

static int s_session;   // > 0: a romnet session holds the adapter for this many more exchanges (everything BUSY)
static int s_exchanges;  // every exchange on the link (HELLO, LIST, a frame): a step's are counted by the step tests
link_status_t link_hello(int port, link_hello_t *h) {
    if (!F[port].powered) return LINK_E_UNPOWERED;
    s_exchanges++;
    if (s_session > 0) { s_session--; return LINK_E_BUSY; }
    if (F[port].hello_st) return F[port].hello_st;
    *h = F[port].hello;
    h->count = (uint8_t)F[port].list.count;
    return LINK_OK;
}

link_status_t link_list(int port, link_list_t *l) {
    if (!F[port].powered) return LINK_E_UNPOWERED;
    s_exchanges++;
    if (F[port].fail_list) return F[port].fail_list;
    *l = F[port].list;
    return LINK_OK;
}

static void list_remove(fake_port_t *p, int i) {
    free(p->bytes[i]);
    for (int k = i; k + 1 < p->list.count; k++) { p->list.img[k] = p->list.img[k + 1]; p->bytes[k] = p->bytes[k + 1]; }
    p->list.count--;
}

link_status_t link_delete(int port, int i) {
    fake_port_t *p = &F[port];
    p->deletes++;
    p->last_delete = i;
    if (p->fail_delete) return p->fail_delete;
    if (i < 0 || i >= p->list.count) return LINK_E_ARGS;
    list_remove(p, i);
    return LINK_OK;
}

link_status_t link_arrange(int port, const link_ref_t *order, int n, const link_ref_t *def) {
    fake_port_t *p = &F[port];
    p->arranges++;
    if (p->fail_arrange) return p->fail_arrange;
    memcpy(p->arr_order, order, sizeof *order * (size_t)n);
    p->arr_n = n;
    p->arr_has_def = def != NULL;
    if (def) p->arr_def = *def;
    return LINK_OK;
}

link_status_t link_restart(int port, int i) {
    F[port].restarts++;
    F[port].last_restart = i;
    return F[port].fail_restart;
}

link_status_t link_read(int port, link_ref_t img, uint32_t pos, uint8_t *buf, uint16_t len) {
    fake_port_t *p = &F[port];
    p->reads++;
    if (len > p->max_read) p->max_read = len;
    if (p->fail_read) return p->fail_read;
    if (len == 0 || len > LINK_READ_MAX) return LINK_E_ARGS;
    int i = rom_list_find(&p->list, img);
    if (i < 0 || pos + len > img.size) return LINK_E_ARGS;
    memcpy(buf, p->bytes[i] + pos, len);
    return LINK_OK;
}

// As the adapter (link.c WRITE_BEGIN): flags need proto 3; a once upload first deletes the other once images, but
// the running one.
link_status_t link_upload_flags(int port, const uint8_t *img, uint32_t size, uint8_t flags, int *index,
                                void (*progress)(uint32_t done, uint32_t total)) {
    fake_port_t *p = &F[port];
    p->uploads++;
    p->last_flags = flags;
    if (flags && p->hello.proto < LINK_PROTO_ONCE) return LINK_E_ARGS;
    if (p->fail_upload) {
        if (p->fail_list_after) F[1 - port].fail_list = p->fail_list_after;
        return p->fail_upload;
    }
    uint32_t room = p->list.count >= LINK_MAX_IMAGES ? p->store_room : p->hello.free;
    if (flags & LINK_UPLOAD_ONCE)
        for (int k = p->list.count - 1; k >= 0; k--)
            if (p->list.img[k].once && k != p->list.current) {
                room += p->list.img[k].size;
                list_remove(p, k);
                if (p->list.current > k) p->list.current--;
                if (p->list.selected > k) p->list.selected--;
            }
    if (p->list.count >= LINK_MAX_IMAGES || room < size) return LINK_E_SPACE;
    int i = p->list.count++;
    link_image_t *m = &p->list.img[i];
    memset(m, 0, sizeof *m);
    m->once = flags & LINK_UPLOAD_ONCE;
    m->size = size;
    m->crc32 = crc32_update(0, img, size);
    p->bytes[i] = malloc(size);
    memcpy(p->bytes[i], img, size);
    if (index) *index = i;
    return LINK_OK;
}

// The adapter's side of the fetch's frames: taken only for the image the menu wants (WRITE_BEGIN with the once flag),
// BUSY once the want is gone; WRITE_DATA must carry the next position (a resent frame is "bad arguments").
static link_status_t fake_fetch_send(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    int port = *(const int *)ctx;
    fake_port_t *p = &F[port];
    if (p->frames < (int)(sizeof p->frame_cmd)) {
        p->frame_cmd[p->frames] = req[0];
        p->frame_pos[p->frames] = n >= 5 ? le32(req + 1) : 0;
    }
    p->frames++;
    uint32_t wcrc = p->hello.want_crc, wsize = p->hello.want_size;
    if (!wsize) return LINK_E_BUSY;   // the menu is up and wants nothing (any more)
    if (req[0] == 0x10) {
        p->begin_len = n;
        p->begin_flags = n == 10 ? req[9] : 0;
        if (n != 10 || le32(req + 1) != wsize || le32(req + 5) != wcrc || req[9] != 1) return LINK_E_BUSY;
        p->writing = true;
        p->w_size = wsize;
        p->w_crc = wcrc;
        p->w_pos = 0;
        free(p->w_buf);
        p->w_buf = malloc(wsize);
        if (got) *got = 4;
        return LINK_OK;
    }
    if (!p->writing || p->w_size != wsize || p->w_crc != wcrc) return LINK_E_BUSY;
    if (req[0] == 0x11) {
        if (le32(req + 1) != p->w_pos || p->w_pos + (n - 5) > p->w_size) {
            p->hello.want_crc = p->hello.want_size = 0;   // the adapter: any failure is the menu's "Fetch failed"
            return LINK_E_ARGS;
        }
        memcpy(p->w_buf + p->w_pos, req + 5, n - 5);
        p->w_pos += (uint32_t)(n - 5);
        p->data_frames++;
        if (p->want_gone_after && p->data_frames == p->want_gone_after) p->hello.want_crc = p->hello.want_size = 0;
        if (p->timeout_at && p->data_frames == p->timeout_at) return LINK_E_TIMEOUT;
        return LINK_OK;
    }
    if (req[0] == 0x12) {
        if (p->w_pos != p->w_size) return LINK_E_ORDER;
        p->writing = false;
        if (crc32_update(0, p->w_buf, p->w_size) != p->w_crc) return LINK_E_CRC;
        int i = p->list.count++;
        memset(&p->list.img[i], 0, sizeof p->list.img[i]);
        p->list.img[i].size = p->w_size;
        p->list.img[i].crc32 = p->w_crc;
        p->list.img[i].once = true;
        p->bytes[i] = p->w_buf;
        p->w_buf = NULL;
        p->hello.want_crc = p->hello.want_size = 0;   // the image is in: the menu boots it
        if (max) out[0] = (uint8_t)i;
        if (got) *got = 1;
        return LINK_OK;
    }
    return LINK_E_UNKNOWN;
}

// The real frame loop (link_frames.c) against the fake adapter above.
link_status_t link_upload_fetch(int port, const uint8_t *img, uint32_t size, int *index,
                                void (*progress)(uint32_t done, uint32_t total)) {
    static uint8_t req[LINK_UPLOAD_FRAME];
    F[port].fetch_calls++;
    return link_upload_frames(fake_fetch_send, &port, req, img, size, LINK_UPLOAD_ONCE, index, progress);
}

// The adapter's LIB_PAGE check (link.c case 0x0C), byte for byte: taken only while the menu waits for that offset (7),
// n at most the want's limit, every entry whole, names Latin-1 printable, len <= 32, nothing left over (2).
static link_status_t adapter_lib_page(const fake_port_t *p, const uint8_t *req, size_t n) {
    if (req[0] != 0x0C) return LINK_E_UNKNOWN;
    const uint8_t *a = req + 1;
    size_t na = n - 1;
    if (na < 9) return LINK_E_ARGS;
    if (!p->hello.want_page || le32(a + 4) != p->hello.want_offset) return LINK_E_BUSY;
    uint32_t cnt = a[8], pos = 9;
    if (cnt > p->hello.want_limit) return LINK_E_ARGS;
    for (uint32_t k = 0; k < cnt; k++) {
        if (pos + 9 > na) return LINK_E_ARGS;
        uint32_t len = a[pos + 8];
        if (len > 32 || pos + 9 + len > na) return LINK_E_ARGS;
        for (uint32_t i = 0; i < len; i++) {
            uint8_t ch = a[pos + 9 + i];
            if (ch < 0x20 || (ch >= 0x7f && ch < 0xa0)) return LINK_E_ARGS;
        }
        pos += 9 + len;
    }
    return pos == na ? LINK_OK : LINK_E_ARGS;
}

link_status_t link_lib_page(int port, uint32_t total, uint32_t offset, const link_lib_entry_t *e, int n) {
    fake_port_t *p = &F[port];
    p->lib_pages++;
    p->lib_len = link_frame_lib_page(p->lib_frame, total, offset, e, n);   // the real frame (link_frames.c)
    if (!p->lib_len) return p->lib_answer = LINK_E_ARGS;
    p->lib_answer = adapter_lib_page(p, p->lib_frame, p->lib_len);
    if (p->lib_answer == LINK_OK) p->hello.want_page = false;   // taken: the menu shows it (asks again on scrolling)
    return p->lib_answer;
}

link_status_t link_menu_set(int port, const uint8_t *blob, uint16_t len) {
    fake_port_t *p = &F[port];
    p->menu_sets++;
    if (p->fail_menu_set) return p->fail_menu_set;
    if (len > sizeof p->menu) return LINK_E_ARGS;
    memcpy(p->menu, blob, len);
    p->menu_len = len;
    return LINK_OK;
}

link_status_t link_hello_ms(int port, link_hello_t *h, uint32_t ms) { (void)ms; return link_hello(port, h); }
link_status_t link_list_ms(int port, link_list_t *l, uint32_t ms) { (void)ms; return link_list(port, l); }

// --- the frames, as the adapter takes them (link.c), into the fakes above ---
static uint32_t s_clock;   // the fake clock (env.now; env.sleep moves it)
// The banner or the menu: commands that change the store or the settings answer BUSY while the port's HELLO shows a
// phase (busy_menu set) until busy_until on the clock; then the phase is back to 0.
static bool menu_refused(uint8_t cmd) {
    return cmd == 0x05 || cmd == 0x07 || cmd == 0x08 || cmd == 0x0A || cmd == 0x10 || cmd == 0x11 || cmd == 0x12;
}
static uint32_t s_busy_until[LINK_PORTS];
static bool s_busy_menu[LINK_PORTS];
static int s_busy_answers;
static uint8_t s_menu_acc[LINK_PORTS][LINK_MENU_BLOB_MAX];
static int s_frames_on[LINK_PORTS];   // every frame that came, per port (the upload's pieces counted one by one)
static bool s_fetching[LINK_PORTS];   // the menu's fetch frames (the menu up: link.c fetch_write)
static uint8_t *s_up_buf[LINK_PORTS];
static uint32_t s_up_size[LINK_PORTS], s_up_pos[LINK_PORTS];
static uint8_t s_up_flags[LINK_PORTS];
static bool s_up_open[LINK_PORTS];

static link_status_t up_frame(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    fake_port_t *p = &F[port];
    if (req[0] == 0x10) {
        uint8_t flags = n == 10 ? req[9] : 0;
        p->uploads++;
        p->last_flags = flags;
        s_up_open[port] = false;
        if (flags && p->hello.proto < LINK_PROTO_ONCE) return LINK_E_ARGS;
        if (p->fail_upload) {
            if (p->fail_list_after) F[1 - port].fail_list = p->fail_list_after;
            return p->fail_upload;
        }
        uint32_t size = le32(req + 1);
        uint32_t room = p->list.count >= LINK_MAX_IMAGES ? p->store_room : p->hello.free;
        if (flags & LINK_UPLOAD_ONCE)
            for (int k = p->list.count - 1; k >= 0; k--)
                if (p->list.img[k].once && k != p->list.current) {
                    room += p->list.img[k].size;
                    list_remove(p, k);
                    if (p->list.current > k) p->list.current--;
                    if (p->list.selected > k) p->list.selected--;
                }
        if (p->list.count >= LINK_MAX_IMAGES || room < size) return LINK_E_SPACE;
        free(s_up_buf[port]);
        s_up_buf[port] = malloc(size);
        s_up_size[port] = size;
        s_up_pos[port] = 0;
        s_up_flags[port] = flags;
        s_up_open[port] = true;
        if (got) *got = max >= 4 ? 4 : 0;
        return LINK_OK;
    }
    if (!s_up_open[port]) return LINK_E_ORDER;
    if (req[0] == 0x11) {
        if (le32(req + 1) != s_up_pos[port] || s_up_pos[port] + (n - 5) > s_up_size[port]) return LINK_E_ARGS;
        memcpy(s_up_buf[port] + s_up_pos[port], req + 5, n - 5);
        s_up_pos[port] += (uint32_t)(n - 5);
        return LINK_OK;
    }
    if (s_up_pos[port] != s_up_size[port]) return LINK_E_ORDER;
    s_up_open[port] = false;
    int i = p->list.count++;
    link_image_t *m = &p->list.img[i];
    memset(m, 0, sizeof *m);
    m->once = s_up_flags[port] & LINK_UPLOAD_ONCE;
    m->size = s_up_size[port];
    m->crc32 = crc32_update(0, s_up_buf[port], s_up_size[port]);
    p->bytes[i] = s_up_buf[port];
    s_up_buf[port] = NULL;
    if (max) out[0] = (uint8_t)i;
    if (got) *got = 1;
    return LINK_OK;
}

link_status_t link_call_ms(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got, uint32_t ms) {
    (void)ms;
    if (got) *got = 0;
    fake_port_t *p = &F[port];
    if (!p->powered) return LINK_E_UNPOWERED;
    s_exchanges++;
    s_frames_on[port]++;
    if (s_session > 0) { s_session--; return LINK_E_BUSY; }
    if (s_busy_menu[port] && menu_refused(req[0]) && !p->hello.want_size) {
        if ((int32_t)(s_clock - s_busy_until[port]) < 0) { s_busy_answers++; return LINK_E_BUSY; }
        s_busy_menu[port] = false;
        p->hello.phase = 0;
    }
    switch (req[0]) {
    case 0x05: return link_delete(port, req[1]);
    case 0x07: return link_restart(port, req[1] == 0xff ? -1 : req[1]);
    case 0x08: {
        static link_ref_t order[LINK_MAX_IMAGES];
        int k = req[1];
        for (int i = 0; i < k; i++) order[i] = (link_ref_t){le32(req + 2 + 8 * i), le32(req + 6 + 8 * i)};
        link_ref_t def;
        bool has = req[2 + 8 * k];
        if (has) def = (link_ref_t){le32(req + 3 + 8 * k), le32(req + 7 + 8 * k)};
        return link_arrange(port, order, k, has ? &def : NULL);
    }
    case 0x09: {
        link_ref_t img = {le32(req + 1), le32(req + 5)};
        uint16_t len = (uint16_t)(req[13] | req[14] << 8);
        link_status_t st = link_read(port, img, le32(req + 9), out, len);
        if (!st && got) *got = len;
        return st;
    }
    case 0x0A: {   // MENU_SET: the pieces gathered; the first counts the call (a failure there), the last commits
        uint16_t off = (uint16_t)(req[1] | req[2] << 8), total = (uint16_t)(req[3] | req[4] << 8);
        size_t k = n - 5;
        if (off == 0) {
            p->menu_sets++;
            if (p->fail_menu_set) return p->fail_menu_set;
        }
        if (total > LINK_MENU_BLOB_MAX || off + k > total) return LINK_E_ARGS;
        memcpy(s_menu_acc[port] + off, req + 5, k);
        if (off + k == total) { memcpy(p->menu, s_menu_acc[port], total); p->menu_len = total; }
        return LINK_OK;
    }
    case 0x0C: {   // LIB_PAGE (the page's step machine sends the frame itself): as link_lib_page takes it
        p->lib_pages++;
        memcpy(p->lib_frame, req, n);
        p->lib_len = n;
        p->lib_answer = adapter_lib_page(p, req, n);
        if (p->lib_answer == LINK_OK) p->hello.want_page = false;
        return p->lib_answer;
    }
    case 0x10: case 0x11: case 0x12:
        if (req[0] == 0x10) {
            s_fetching[port] = p->hello.phase != 0;   // the menu up: only its fetch is taken (link.c fetch_write)
            if (s_fetching[port]) p->fetch_calls++;
        }
        if (s_fetching[port]) { int pt = port; return fake_fetch_send(&pt, req, n, out, max, got); }
        return up_frame(port, req, n, out, max, got);
    }
    return LINK_E_UNKNOWN;
}

#include "link_x_fake.h"

static void reset_ports(void) {
    for (int p = 0; p < LINK_PORTS; p++) {
        free(s_up_buf[p]);
        s_up_buf[p] = NULL;
        s_up_open[p] = s_fetching[p] = s_busy_menu[p] = false;
        s_frames_on[p] = 0;
        s_up_pos[p] = s_up_size[p] = 0;
    }
    s_session = 0;
    s_busy_answers = 0;
    s_seq = 0;
    for (int p = 0; p < LINK_PORTS; p++) {
        for (int i = 0; i < F[p].list.count; i++) free(F[p].bytes[i]);
        free(F[p].w_buf);
        memset(&F[p], 0, sizeof F[p]);
    }
}

static void adapter(int port, int role, uint32_t free_bytes) {
    fake_port_t *p = &F[port];
    p->powered = true;
    p->hello.proto = LINK_PROTO;
    p->hello.role = (uint8_t)role;
    p->hello.free = free_bytes;
    p->list.selected = -1;
    p->list.current = -1;
}

// An image of size bytes filled from seed, added to port's list; returns its crc.
static uint32_t put_image(int port, uint32_t size, uint8_t seed) {
    fake_port_t *p = &F[port];
    uint8_t *b = malloc(size);
    for (uint32_t i = 0; i < size; i++) b[i] = (uint8_t)(seed + i * 7 + (i >> 9));
    int i = p->list.count++;
    memset(&p->list.img[i], 0, sizeof p->list.img[i]);
    p->list.img[i].size = size;
    p->list.img[i].crc32 = crc32_update(0, b, size);
    p->bytes[i] = b;
    return p->list.img[i].crc32;
}

// ---------------------------------------------------------------------------------------------------------------
// The fake network: a WROM container to hand out, and what was uploaded.

static uint8_t s_wrom[ROM_WROM_MAX];
static uint32_t s_wrom_len;
static bool s_download_ok;
static int s_downloads;
static char s_asked_sha[65];
static uint8_t s_uploaded[ROM_WROM_MAX];
static uint32_t s_uploaded_len;
static bool s_upload_ok;
static int s_uploads;
static uint8_t s_buf[ROM_WROM_MAX];

// The server's ROM routes with ?offset=&length= (src/app/api/device/rom/...): the slice asked for, cut at the
// container's end (an offset past it: 400). s_whole: a server from before the slices (the whole container whatever was
// asked). Counted as a download at offset 0.
static bool s_whole;
static int s_parts;
static uint32_t s_part_max;   // the largest slice asked for
static bool serve_part(uint32_t off, uint32_t len, uint8_t *buf, uint32_t cap, uint32_t *got) {
    s_parts++;
    if (len > s_part_max) s_part_max = len;
    if (s_whole) {
        if (s_wrom_len > cap) return false;
        memcpy(buf, s_wrom, s_wrom_len);
        *got = s_wrom_len;
        return true;
    }
    if (off >= s_wrom_len) return false;
    uint32_t n = s_wrom_len - off < len ? s_wrom_len - off : len;
    if (n > cap) return false;
    memcpy(buf, s_wrom + off, n);
    *got = n;
    return true;
}

static bool fake_download(void *ctx, const char *sha256, uint32_t off, uint32_t len, uint8_t *buf, uint32_t cap,
                          uint32_t *got) {
    if (off == 0) s_downloads++;
    snprintf(s_asked_sha, sizeof s_asked_sha, "%s", sha256);
    if (!s_download_ok) return false;
    return serve_part(off, len, buf, cap, got);
}

static bool fake_upload(void *ctx, const uint8_t *wrom, uint32_t len) {
    s_uploads++;
    CHECK(s_seq == 0);   // network only: the link let go meanwhile
    memcpy(s_uploaded, wrom, len);
    s_uploaded_len = len;
    return s_upload_ok;
}

static int s_ref_downloads;
static link_ref_t s_asked_ref;
static char s_ref_sha[65];        // the X-Rom-Sha256 the fake server sends ("" none)
static bool s_ref_ok;             // false: a 404
static int s_ref_drop_want_port = -1;   // >= 0: the menu's want goes during the download (Esc)

static bool fake_download_ref(void *ctx, link_ref_t ref, uint32_t off, uint32_t len, uint8_t *buf, uint32_t cap,
                              uint32_t *got, char sha256[65]) {
    if (off == 0) s_ref_downloads++;
    s_asked_ref = ref;
    if (s_ref_drop_want_port >= 0) F[s_ref_drop_want_port].hello.want_crc = F[s_ref_drop_want_port].hello.want_size = 0;
    if (!s_ref_ok) return false;
    memcpy(sha256, s_ref_sha, 65);
    return serve_part(off, len, buf, cap, got);
}

// env.part: by sha256 (add, boot), or by ref (the boot menu's fetch)
static bool fake_part(void *ctx, const char *sha256, link_ref_t ref, uint32_t off, uint32_t len, uint8_t *buf,
                      uint32_t cap, uint32_t *got, char sha_out[65]) {
    return sha256 ? fake_download(ctx, sha256, off, len, buf, cap, got)
                  : fake_download_ref(ctx, ref, off, len, buf, cap, got, sha_out);
}

static uint32_t fake_now(void *ctx) { return s_clock; }
static int s_sleeps;
static void fake_sleep(void *ctx, uint32_t ms) { s_sleeps++; s_clock += ms; }

static char s_note[128];
static int s_notes;
static void fake_note(void *ctx, const char *msg) { s_notes++; snprintf(s_note, sizeof s_note, "%s", msg); }

// The fake server's library route: the JSON body it answers with (NULL: an error, nothing), what was asked.
static const char *s_lib_body;
static int s_lib_gets;
static uint32_t s_lib_offset, s_lib_limit;
static int s_lib_move_want_port = -1;   // >= 0: the menu asks for another offset during the request (scrolled on)

static const char *fake_library(void *ctx, uint32_t offset, uint8_t limit) {
    s_lib_gets++;
    s_lib_offset = offset;
    s_lib_limit = limit;
    if (s_lib_move_want_port >= 0) F[s_lib_move_want_port].hello.want_offset += 20;
    return s_lib_body;
}

static rom_job_env_t env = {.part = fake_part, .upload = fake_upload, .note = fake_note, .buf = s_buf,
                            .cap = sizeof s_buf, .library = fake_library, .now = fake_now, .sleep = fake_sleep};

static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// Serves a WROM container of size bytes from seed; sha_out gets the payload's sha256 (hex); returns its crc.
static uint32_t serve(uint32_t size, uint8_t seed, char sha_out[65]) {
    uint8_t *p = s_wrom + WROM_HEADER;
    for (uint32_t i = 0; i < size; i++) p[i] = (uint8_t)(seed * 3 + i * 13 + (i >> 11));
    uint32_t crc = crc32_update(0, p, size);
    put_le32(s_wrom, WROM_MAGIC);
    put_le32(s_wrom + 4, WROM_VERSION);
    put_le32(s_wrom + 8, size);
    put_le32(s_wrom + 12, crc);
    s_wrom_len = WROM_HEADER + size;
    sha256_t s;
    uint8_t d[32];
    sha256_init(&s);
    sha256_update(&s, p, size);
    sha256_final(&s, d);
    sha256_hex(d, sha_out);
    s_download_ok = true;
    return crc;
}

static void reset_all(void) {
    reset_ports();
    s_x_pend = 0;
    s_x_pend_each = 1;
    s_x_pendings = s_x_busy_calls = 0;
    s_wrom_len = 0;
    s_download_ok = false;
    s_downloads = 0;
    s_asked_sha[0] = 0;
    s_uploaded_len = 0;
    s_upload_ok = true;
    s_uploads = 0;
    s_notes = 0;
    s_note[0] = 0;
    s_ref_downloads = 0;
    s_asked_ref = (link_ref_t){0, 0};
    s_ref_sha[0] = 0;
    s_ref_ok = false;
    s_ref_drop_want_port = -1;
    s_lib_body = NULL;
    s_lib_gets = 0;
    s_lib_offset = s_lib_limit = 0;
    s_lib_move_want_port = -1;
    s_whole = false;
    s_parts = 0;
    s_part_max = 0;
    s_sleeps = 0;
}

static rc_job_result_t run(int seq, const char *kind, const char *args) {
    static rc_job_t j;
    memset(&j, 0, sizeof j);
    j.seq = seq;
    snprintf(j.kind, sizeof j.kind, "%s", kind);
    snprintf(j.args, sizeof j.args, "%s", args);
    rc_job_result_t r = rom_job_run(&j, &env);
    CHECK(s_seq == 0 && !rom_run_active());   // the link let go, whatever the outcome
    return r;
}

static char args[1536];

// ---------------------------------------------------------------------------------------------------------------

static void test_parse(void) {
    rom_job_args_t a;
    const char *sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    CHECK(rom_job_parse("add", args, &a));
    CHECK(a.kind == RJ_ADD && a.size == K512 && a.bus == 16);
    CHECK_STR(a.sha256, sha);
    // key order is not the parser's business
    snprintf(args, sizeof args, "{ \"bus\": 32, \"size\": 262144, \"sha256\": \"%s\" }", sha);
    CHECK(rom_job_parse("add", args, &a) && a.bus == 32 && a.size == K256);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524289,\"bus\":16}", sha);
    CHECK(!rom_job_parse("add", args, &a));   // not a ROM size
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":8}", sha);
    CHECK(!rom_job_parse("add", args, &a));
    CHECK(!rom_job_parse("add", "{\"sha256\":\"0123\",\"size\":524288,\"bus\":16}", &a));   // short digest
    snprintf(args, sizeof args, "{\"sha256\":\"%.63sg\",\"size\":524288,\"bus\":16}", sha);
    CHECK(!rom_job_parse("add", args, &a));   // not hex
    snprintf(args, sizeof args, "{\"sha256\":\"%s0\",\"size\":524288,\"bus\":16}", sha);
    CHECK(!rom_job_parse("add", args, &a));   // too long
    CHECK(!rom_job_parse("add", "{\"size\":524288,\"bus\":16}", &a));

    CHECK(rom_job_parse("remove", "{\"crc\":\"9a15519d\",\"size\":524288}", &a));
    CHECK(a.kind == RJ_REMOVE && a.ref.crc == 0x9a15519d && a.ref.size == K512);
    CHECK(rom_job_parse("fetch", "{\"size\":262144,\"crc\":\"0000BEEF\"}", &a));   // upper case reads too
    CHECK(a.kind == RJ_FETCH && a.ref.crc == 0xbeef && a.ref.size == K256);
    CHECK(!rom_job_parse("remove", "{\"crc\":\"9a15519\",\"size\":524288}", &a));
    CHECK(!rom_job_parse("remove", "{\"crc\":\"9a15519dd\",\"size\":524288}", &a));
    CHECK(!rom_job_parse("remove", "{\"crc\":\"9a15519x\",\"size\":524288}", &a));
    CHECK(!rom_job_parse("remove", "{\"crc\":\"9a15519d\",\"size\":1048576}", &a));
    CHECK(!rom_job_parse("fetch", "{\"crc\":\"9a15519d\"}", &a));

    CHECK(rom_job_parse("restart", "{\"menu\":true}", &a) && a.kind == RJ_RESTART && a.menu);
    CHECK(rom_job_parse("restart", "{\"crc\":\"9a15519d\",\"size\":524288}", &a) && !a.menu && a.ref.crc == 0x9a15519d);
    CHECK(!rom_job_parse("restart", "{\"menu\":false}", &a));
    CHECK(!rom_job_parse("restart", "{}", &a));

    CHECK(rom_job_parse("arrange",
                        "{\"order\":[{\"crc\":\"00000001\",\"size\":262144},{\"size\":524288,\"crc\":\"00000002\"}],"
                        "\"default\":{\"crc\":\"00000002\",\"size\":524288}}", &a));
    CHECK(a.kind == RJ_ARRANGE && a.n_order == 2 && a.has_default);
    CHECK(a.order[0].crc == 1 && a.order[0].size == K256 && a.order[1].crc == 2 && a.order[1].size == K512);
    CHECK(a.def.crc == 2 && a.def.size == K512);
    // default first, null, an empty order
    CHECK(rom_job_parse("arrange", "{\"default\":null,\"order\":[ ]}", &a) && a.n_order == 0 && !a.has_default);
    CHECK(rom_job_parse("arrange", "{\"default\":{\"crc\":\"00000003\",\"size\":262144},\"order\":[{\"crc\":\"00000003\",\"size\":262144}]}", &a));
    CHECK(a.n_order == 1 && a.has_default && a.def.crc == 3 && a.order[0].crc == 3);
    CHECK(!rom_job_parse("arrange", "{\"order\":[]}", &a));                     // default must be there (nullable)
    CHECK(!rom_job_parse("arrange", "{\"default\":null}", &a));                 // order must be there
    CHECK(!rom_job_parse("arrange", "{\"order\":[{\"crc\":\"zz\",\"size\":262144}],\"default\":null}", &a));
    CHECK(!rom_job_parse("arrange", "{\"order\":[{\"crc\":\"00000001\",\"size\":262144}],\"default\":{\"crc\":\"1\"}}", &a));
    CHECK(!rom_job_parse("arrange", "{\"order\":[{\"crc\":\"00000001\",\"size\":262144},],\"default\":null}", &a));
    // 32 images fit (the poll's 1536-byte args), 33 don't
    int o = snprintf(args, sizeof args, "{\"order\":[");
    for (int i = 0; i < 33; i++) o += snprintf(args + o, sizeof args - (size_t)o, "%s{\"crc\":\"%08x\",\"size\":524288}", i ? "," : "", i);
    snprintf(args + o, sizeof args - (size_t)o, "],\"default\":null}");
    CHECK(!rom_job_parse("arrange", args, &a));
    o = snprintf(args, sizeof args, "{\"order\":[");
    for (int i = 0; i < 32; i++) o += snprintf(args + o, sizeof args - (size_t)o, "%s{\"crc\":\"%08x\",\"size\":524288}", i ? "," : "", i + 100);
    snprintf(args + o, sizeof args - (size_t)o, "],\"default\":{\"crc\":\"%08x\",\"size\":524288}}", 131);
    CHECK(strlen(args) < 1536);
    CHECK(rom_job_parse("arrange", args, &a) && a.n_order == 32 && a.order[31].crc == 131 && a.def.crc == 131);

    CHECK(!rom_job_parse("format", "{}", &a));
    CHECK(!rom_job_parse("", "{}", &a));
}

static void test_targets(void) {
    rom_board_t b;
    int bus, ports[LINK_PORTS];
    const char *why = NULL;
    memset(&b, 0, sizeof b);
    // nothing powered: the Amiga is off
    CHECK(rom_job_targets(&b, &bus, ports, &why) == 0);
    CHECK_STR(why, "amiga off");
    // 16-bit, on port B
    b.port[1].powered = true;
    b.port[1].hello.proto = LINK_PROTO;
    CHECK(rom_job_targets(&b, &bus, ports, &why) == 1 && bus == 16 && ports[0] == 1);
    // an old adapter (protocol 1) can't do ARRANGE/READ
    b.port[1].hello.proto = 1;
    CHECK(rom_job_targets(&b, &bus, ports, &why) == 0);
    CHECK_STR(why, "adapter error");
    b.port[1].hello.proto = LINK_PROTO;
    // an adapter that didn't answer
    b.port[1].hello_st = LINK_E_TIMEOUT;
    CHECK(rom_job_targets(&b, &bus, ports, &why) == 0);
    CHECK_STR(why, "adapter error");
    // two 16-bit adapters: neither trusted
    memset(&b, 0, sizeof b);
    for (int p = 0; p < 2; p++) { b.port[p].powered = true; b.port[p].hello.proto = LINK_PROTO; }
    CHECK(rom_job_targets(&b, &bus, ports, &why) == 0);
    // a pair: high on A, low on B (or the other way round): A first
    b.port[0].hello.role = 1;
    b.port[1].hello.role = 2;
    CHECK(rom_job_targets(&b, &bus, ports, &why) == 2 && bus == 32 && ports[0] == 0 && ports[1] == 1);
    b.port[0].hello.role = 2;
    b.port[1].hello.role = 1;
    CHECK(rom_job_targets(&b, &bus, ports, &why) == 2 && ports[0] == 0);
    // two of the same half
    b.port[1].hello.role = 2;
    CHECK(rom_job_targets(&b, &bus, ports, &why) == 0);
    // half a pair
    b.port[1].hello.role = 1;
    b.port[1].powered = false;
    CHECK(rom_job_targets(&b, &bus, ports, &why) == 0);
    CHECK_STR(why, "adapter error");
}

static void test_words(void) {
    CHECK_STR(rom_job_link_word(LINK_E_SPACE), "no room");
    CHECK_STR(rom_job_link_word(LINK_E_CRC), "crc mismatch");
    CHECK_STR(rom_job_link_word(LINK_E_UNPOWERED), "amiga off");
    CHECK_STR(rom_job_link_word(LINK_E_TIMEOUT), "no answer");
    CHECK_STR(rom_job_link_word(LINK_E_ARGS), "refused");
    CHECK_STR(rom_job_link_word(LINK_E_FLASH), "adapter error");
    CHECK_STR(rom_job_link_word(LINK_E_PROTOCOL), "adapter error");
    CHECK_STR(rom_job_link_word(LINK_E_BUSY), "busy: the adapter is busy, try again");
    CHECK_STR(rom_job_link_word(LINK_E_BUSY_MENU), "busy: the Amiga is in the boot menu or ROM switch");
    CHECK_STR(rom_job_link_word(LINK_E_BUSY_LOCAL), "busy");
}

static void test_add_16(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    put_image(LINK_PORT_A, 1048576, 1);   // not a size the web names: left out of the reported list
    put_image(LINK_PORT_A, K512, 2);
    char sha[65];
    uint32_t crc = serve(K512, 9, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    rc_job_result_t r = run(7, "add", args);
    CHECK(r.seq == 7 && r.ok && r.error[0] == 0);
    CHECK_STR(s_asked_sha, sha);
    CHECK(F[0].uploads == 1 && F[0].list.count == 3 && F[0].list.img[2].crc32 == crc);
    CHECK(memcmp(F[0].bytes[2], s_wrom + WROM_HEADER, K512) == 0);
    CHECK(r.index == 1);   // adapter index 2, after the odd one: 1 in the reported list

    // Again (the job came twice: a reboot before the ack): already there, no second copy.
    r = run(8, "add", args);
    CHECK(r.ok && r.index == 1 && F[0].uploads == 1 && F[0].list.count == 3);
}

static void test_add_checks(void) {
    char sha[65];
    // the container's crc doesn't match its payload
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    serve(K256, 3, sha);
    s_wrom[WROM_HEADER + 100] ^= 1;
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16}", sha);
    rc_job_result_t r = run(1, "add", args);
    CHECK(!r.ok && r.index < 0 && F[0].uploads == 0);
    CHECK_STR(r.error, "crc mismatch");
    // crc right, but not the image asked for
    serve(K256, 3, sha);
    sha[0] = sha[0] == '0' ? '1' : '0';
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16}", sha);
    r = run(1, "add", args);
    CHECK(!r.ok && F[0].uploads == 0);
    CHECK_STR(r.error, "sha mismatch");
    // another size than asked for
    serve(K256, 3, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    r = run(1, "add", args);
    CHECK(!r.ok && F[0].uploads == 0);
    CHECK_STR(r.error, "bad image");
    // a bad magic
    serve(K256, 3, sha);
    s_wrom[0] = 'X';
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16}", sha);
    r = run(1, "add", args);
    CHECK_STR(r.error, "bad image");
    // the download failed
    serve(K256, 3, sha);
    s_download_ok = false;
    r = run(1, "add", args);
    CHECK(!r.ok && F[0].uploads == 0);
    CHECK_STR(r.error, "download failed");
    // no room on the adapter
    serve(K256, 3, sha);
    F[0].hello.free = K256 - 1;
    r = run(1, "add", args);
    CHECK(!r.ok);
    CHECK_STR(r.error, "no room");
    // the board is 16-bit but the web thought 32
    F[0].hello.free = 4u << 20;
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":32}", sha);
    r = run(1, "add", args);
    CHECK(!r.ok && s_downloads == 6);   // refused before downloading
    CHECK_STR(r.error, "wrong bus");
    // the Amiga is off
    F[0].powered = false;
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16}", sha);
    r = run(1, "add", args);
    CHECK_STR(r.error, "amiga off");
    // no image buffer (no PSRAM)
    F[0].powered = true;
    rom_job_env_t saved = env;
    env.buf = NULL;
    r = run(1, "add", args);
    CHECK_STR(r.error, "no memory");
    env = saved;
}

static void test_add_32(void) {
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    char sha[65];
    uint32_t crc = serve(K512, 5, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":32}", sha);
    rc_job_result_t r = run(3, "add", args);
    CHECK(r.ok && r.index == 0);
    CHECK(F[0].uploads == 1 && F[1].uploads == 1);
    CHECK(F[0].list.count == 1 && F[1].list.count == 1 && F[1].list.img[0].crc32 == crc);

    // B fails: A's new copy goes again, and the error is B's
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    put_image(LINK_PORT_A, K256, 1);
    put_image(LINK_PORT_B, K256, 1);
    serve(K512, 5, sha);
    F[1].fail_upload = LINK_E_FLASH;
    r = run(4, "add", args);
    CHECK(!r.ok && r.index < 0);
    CHECK_STR(r.error, "adapter error");
    CHECK(F[0].uploads == 1 && F[0].deletes == 1 && F[0].last_delete == 1 && F[0].list.count == 1);

    // B fails and A's LIST fails during the rollback: A's copy is deleted where its upload said it landed
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    put_image(LINK_PORT_A, K256, 1);
    put_image(LINK_PORT_A, K256, 2);
    put_image(LINK_PORT_B, K256, 1);
    put_image(LINK_PORT_B, K256, 2);
    serve(K512, 5, sha);
    F[1].fail_upload = LINK_E_FLASH;
    F[1].fail_list_after = LINK_E_TIMEOUT;
    r = run(4, "add", args);
    CHECK(!r.ok);
    CHECK_STR(r.error, "adapter error");
    CHECK(F[0].deletes == 1 && F[0].last_delete == 2 && F[0].list.count == 2 && s_notes == 0);
    // ... and the delete itself fails: said in the log
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    serve(K512, 5, sha);
    F[1].fail_upload = LINK_E_FLASH;
    F[0].fail_delete = LINK_E_TIMEOUT;
    r = run(4, "add", args);
    CHECK(!r.ok && F[0].deletes == 1 && F[0].last_delete == 0 && s_notes == 1);
    CHECK(strstr(s_note, "port 0") && strstr(s_note, "no answer"));
    CHECK_STR(r.error, "adapter error");

    // B lacks room (the smaller free counts): nothing is written anywhere
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, K256);
    serve(K512, 5, sha);
    r = run(5, "add", args);
    CHECK(!r.ok && F[0].uploads == 0 && F[1].uploads == 0);
    CHECK_STR(r.error, "no room");

    // A already has it (half done before a reboot): only B gets it, A's is never deleted
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    serve(K512, 5, sha);
    link_upload_flags(LINK_PORT_A, s_wrom + WROM_HEADER, K512, 0, NULL, NULL);
    F[0].uploads = 0;
    r = run(6, "add", args);
    CHECK(r.ok && F[0].uploads == 0 && F[1].uploads == 1 && r.index == 0);
    // and if B fails then, A's (older) copy stays
    reset_ports();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    link_upload_flags(LINK_PORT_A, s_wrom + WROM_HEADER, K512, 0, NULL, NULL);
    F[1].fail_upload = LINK_E_SPACE;
    r = run(6, "add", args);
    CHECK(!r.ok && F[0].deletes == 0 && F[0].list.count == 1);
    CHECK_STR(r.error, "no room");
}

static void test_remove(void) {
    reset_all();
    adapter(LINK_PORT_A, 1, 1u << 20);
    adapter(LINK_PORT_B, 2, 1u << 20);
    put_image(LINK_PORT_A, K256, 1);
    put_image(LINK_PORT_B, K256, 1);
    uint32_t c = put_image(LINK_PORT_A, K512, 2);
    put_image(LINK_PORT_B, K512, 2);
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":524288}", c);
    rc_job_result_t r = run(9, "remove", args);
    CHECK(r.ok && r.index < 0);
    CHECK(F[0].deletes == 1 && F[0].last_delete == 1 && F[1].deletes == 1 && F[1].last_delete == 1);
    CHECK(F[0].list.count == 1 && F[1].list.count == 1);
    // gone already: done, nothing deleted
    r = run(10, "remove", args);
    CHECK(r.ok && F[0].deletes == 1 && F[1].deletes == 1);
    // the adapter refuses (the image it runs)
    uint32_t c1 = F[0].list.img[0].crc32;
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":262144}", c1);
    F[0].fail_delete = LINK_E_ARGS;
    r = run(11, "remove", args);
    CHECK(!r.ok);
    CHECK_STR(r.error, "refused");
}

static void test_arrange(void) {
    reset_all();
    adapter(LINK_PORT_A, 1, 1u << 20);
    adapter(LINK_PORT_B, 2, 1u << 20);
    rc_job_result_t r = run(12, "arrange",
                            "{\"order\":[{\"crc\":\"00000002\",\"size\":524288},{\"crc\":\"00000001\",\"size\":262144}],"
                            "\"default\":{\"crc\":\"00000001\",\"size\":262144}}");
    CHECK(r.ok && r.index < 0);
    for (int p = 0; p < 2; p++) {
        CHECK(F[p].arranges == 1 && F[p].arr_n == 2 && F[p].arr_has_def);
        CHECK(F[p].arr_order[0].crc == 2 && F[p].arr_order[0].size == K512);
        CHECK(F[p].arr_order[1].crc == 1 && F[p].arr_order[1].size == K256);
        CHECK(F[p].arr_def.crc == 1 && F[p].arr_def.size == K256);
    }
    // the default null: no default sent
    r = run(13, "arrange", "{\"order\":[],\"default\":null}");
    CHECK(r.ok && F[0].arranges == 2 && !F[0].arr_has_def && F[0].arr_n == 0);
    // one half refuses
    F[1].fail_arrange = LINK_E_ARGS;
    r = run(14, "arrange", "{\"order\":[],\"default\":null}");
    CHECK(!r.ok);
    CHECK_STR(r.error, "refused");
    // args that don't parse: refused before the link
    r = run(15, "arrange", "{\"order\":[{}],\"default\":null}");
    CHECK(!r.ok && F[0].arranges == 3);
    CHECK_STR(r.error, "bad job");
}

static void test_restart(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    put_image(LINK_PORT_A, K256, 1);
    uint32_t c = put_image(LINK_PORT_A, K512, 2);
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":524288}", c);
    rc_job_result_t r = run(20, "restart", args);
    CHECK(r.ok && F[0].restarts == 1 && F[0].last_restart == 1);
    r = run(21, "restart", "{\"menu\":true}");
    CHECK(r.ok && F[0].restarts == 2 && F[0].last_restart == -1);
    r = run(22, "restart", "{\"crc\":\"12345678\",\"size\":524288}");
    CHECK(!r.ok && F[0].restarts == 2);
    CHECK_STR(r.error, "not found");
    // a pair: never restarted from here
    reset_all();
    adapter(LINK_PORT_A, 1, 1u << 20);
    adapter(LINK_PORT_B, 2, 1u << 20);
    r = run(23, "restart", "{\"menu\":true}");
    CHECK(!r.ok && F[0].restarts == 0 && F[1].restarts == 0);
    CHECK_STR(r.error, "not on 32-bit");
}

static void test_boot_parse(void) {
    rom_job_args_t a;
    const char *sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16}", sha);
    CHECK(rom_job_parse("boot", args, &a));
    CHECK(a.kind == RJ_BOOT && a.size == K256 && a.bus == 16);
    CHECK_STR(a.sha256, sha);
    // the same contract as add
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524289,\"bus\":16}", sha);
    CHECK(!rom_job_parse("boot", args, &a));
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":8}", sha);
    CHECK(!rom_job_parse("boot", args, &a));
    CHECK(!rom_job_parse("boot", "{\"crc\":\"9a15519d\",\"size\":524288}", &a));
    CHECK(!rom_job_parse("boot", "{}", &a));
    CHECK(!a.has_crc);
    // the optional crc: 8 lower-case hex digits
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16,\"crc\":\"9a15519d\"}", sha);
    CHECK(rom_job_parse("boot", args, &a) && a.has_crc && a.ref.crc == 0x9a15519d && a.ref.size == K256);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16}", sha);
    CHECK(rom_job_parse("boot", args, &a) && !a.has_crc);
    const char *bad[] = {"9A15519D", "9a15519", "9a15519dd", "9a15519x", ""};
    for (int i = 0; i < 5; i++) {
        snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16,\"crc\":\"%s\"}", sha, bad[i]);
        CHECK(!rom_job_parse("boot", args, &a));
    }
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16,\"crc\":12}", sha);
    CHECK(!rom_job_parse("boot", args, &a));
    // and add is still add
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16}", sha);
    CHECK(rom_job_parse("add", args, &a) && a.kind == RJ_ADD);
}

// Not on the adapter: downloaded, checked, uploaded with the once flag, then restarted into where the fresh LIST has it.
static void test_boot_absent(void) {
    reset_all();
    adapter(LINK_PORT_B, 0, 4u << 20);
    F[1].hello.proto = LINK_PROTO_ONCE;
    put_image(LINK_PORT_B, 1048576, 1);   // left out of the reported list
    uint32_t old = put_image(LINK_PORT_B, K256, 3);
    F[1].list.img[1].once = true;          // an older once image (not running): the adapter deletes it, the rest move
    put_image(LINK_PORT_B, K512, 2);
    F[1].list.selected = 2;
    char sha[65];
    uint32_t crc = serve(K512, 9, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    rc_job_result_t r = run(30, "boot", args);
    CHECK(r.seq == 30 && r.ok && r.error[0] == 0);
    CHECK(s_downloads == 1);
    CHECK_STR(s_asked_sha, sha);
    CHECK(F[1].uploads == 1 && F[1].last_flags == LINK_UPLOAD_ONCE);
    CHECK(F[1].list.count == 3 && F[1].list.img[2].crc32 == crc && F[1].list.img[2].once);
    CHECK(rom_list_find(&F[1].list, (link_ref_t){old, K256}) < 0);
    CHECK(F[1].restarts == 1 && F[1].last_restart == 2);   // the fresh LIST's index, not WRITE_BEGIN's guess
    CHECK(r.index == 1);
    CHECK(F[1].deletes == 0 && F[0].uploads == 0);

    // A bad download is refused before anything is written or restarted.
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    F[0].hello.proto = LINK_PROTO_ONCE;
    serve(K256, 4, sha);
    s_wrom[WROM_HEADER + 7] ^= 1;   // the payload no longer matches the header's crc
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16}", sha);
    r = run(31, "boot", args);
    CHECK(!r.ok && r.index == -1 && F[0].uploads == 0 && F[0].restarts == 0);
    CHECK_STR(r.error, "crc mismatch");

    // The upload fails: no restart.
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    F[0].hello.proto = LINK_PROTO_ONCE;
    F[0].fail_upload = LINK_E_SPACE;
    serve(K256, 4, sha);
    r = run(32, "boot", args);
    CHECK(!r.ok && F[0].uploads == 1 && F[0].restarts == 0);
    CHECK_STR(r.error, "no room");

    // The restart fails (the banner held it past the wait): failed, the image stays (gone at the next reset).
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    F[0].hello.proto = LINK_PROTO_ONCE;
    F[0].fail_restart = LINK_E_BUSY_MENU;
    serve(K256, 4, sha);
    r = run(33, "boot", args);
    CHECK(!r.ok && r.index == -1 && F[0].uploads == 1 && F[0].restarts == 1 && F[0].list.count == 1);
    CHECK_STR(r.error, "busy: the Amiga is in the boot menu or ROM switch");
}

// On the adapter already, kept or once: no upload, just the restart into it.
static void test_boot_present(void) {
    char sha[65];
    for (int once = 0; once < 2; once++) {
        reset_all();
        adapter(LINK_PORT_A, 0, 4u << 20);
        F[0].hello.proto = LINK_PROTO_ONCE;
        uint32_t crc = serve(K512, 5, sha);
        put_image(LINK_PORT_A, K256, 1);
        // the same bytes as served, at index 1
        int i = F[0].list.count++;
        F[0].list.img[i].size = K512;
        F[0].list.img[i].crc32 = crc;
        F[0].list.img[i].once = once;
        F[0].bytes[i] = malloc(K512);
        memcpy(F[0].bytes[i], s_wrom + WROM_HEADER, K512);
        put_image(LINK_PORT_A, K256, 2);
        snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
        rc_job_result_t r = run(40 + once, "boot", args);
        CHECK(r.ok && r.index == 1);
        CHECK(F[0].uploads == 0 && F[0].deletes == 0 && F[0].list.count == 3);
        CHECK(F[0].restarts == 1 && F[0].last_restart == 1);
    }
}

// With the crc arg: an image there (kept or once) is restarted into with no download; one not there is downloaded and
// uploaded as before; a crc that isn't the downloaded ROM's is refused before anything is written.
static void test_boot_crc_arg(void) {
    char sha[65];
    for (int once = 0; once < 2; once++) {
        reset_all();
        adapter(LINK_PORT_A, 0, 4u << 20);
        F[0].hello.proto = LINK_PROTO_ONCE;
        put_image(LINK_PORT_A, K256, 1);
        uint32_t c = put_image(LINK_PORT_A, K512, 2);
        F[0].list.img[1].once = once;
        snprintf(args, sizeof args, "{\"sha256\":\"%064x\",\"size\":524288,\"bus\":16,\"crc\":\"%08x\"}", 7, c);
        rc_job_result_t r = run(60 + once, "boot", args);
        CHECK(r.ok && r.index == 1 && s_downloads == 0);
        CHECK(F[0].uploads == 0 && F[0].restarts == 1 && F[0].last_restart == 1);
    }
    // not there: downloaded, uploaded once, restarted into
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    F[0].hello.proto = LINK_PROTO_ONCE;
    uint32_t crc = serve(K256, 3, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16,\"crc\":\"%08x\"}", sha, crc);
    rc_job_result_t r = run(62, "boot", args);
    CHECK(r.ok && r.index == 0 && s_downloads == 1 && F[0].uploads == 1 && F[0].last_flags == LINK_UPLOAD_ONCE);
    CHECK(F[0].restarts == 1 && F[0].last_restart == 0);
    // the crc given isn't the served ROM's
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    F[0].hello.proto = LINK_PROTO_ONCE;
    crc = serve(K256, 3, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":262144,\"bus\":16,\"crc\":\"%08x\"}", sha, crc ^ 1);
    r = run(63, "boot", args);
    CHECK(!r.ok && s_downloads == 1 && F[0].uploads == 0 && F[0].restarts == 0);
    CHECK_STR(r.error, "crc mismatch");
    // the refusals still come first: an image there on a proto-2 adapter
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    uint32_t c = put_image(LINK_PORT_A, K512, 2);
    snprintf(args, sizeof args, "{\"sha256\":\"%064x\",\"size\":524288,\"bus\":16,\"crc\":\"%08x\"}", 7, c);
    r = run(64, "boot", args);
    CHECK(!r.ok && F[0].restarts == 0);
    CHECK_STR(r.error, "the adapter's firmware is too old for Boot once");
}

// A once upload gets the room of the once images the adapter deletes first (not the running one); add doesn't.
static void test_boot_room(void) {
    char sha[65];
    // free 300 KB, an older once image of 256 KB not running: a 512 KB boot fits once that goes
    reset_all();
    adapter(LINK_PORT_A, 0, 300u << 10);
    F[0].hello.proto = LINK_PROTO_ONCE;
    put_image(LINK_PORT_A, K256, 1);
    F[0].list.img[0].once = true;
    serve(K512, 8, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    rc_job_result_t r = run(70, "boot", args);
    CHECK(r.ok && F[0].uploads == 1 && F[0].list.count == 1 && F[0].list.img[0].once && F[0].restarts == 1);
    // ... but not if that once image is the running one (it stays until the next reset)
    reset_all();
    adapter(LINK_PORT_A, 0, 300u << 10);
    F[0].hello.proto = LINK_PROTO_ONCE;
    put_image(LINK_PORT_A, K256, 1);
    F[0].list.img[0].once = true;
    F[0].list.current = 0;
    serve(K512, 8, sha);
    r = run(71, "boot", args);
    CHECK(!r.ok && F[0].uploads == 0 && F[0].restarts == 0);
    CHECK_STR(r.error, "no room");
    // ... and add never counts it
    reset_all();
    adapter(LINK_PORT_A, 0, 300u << 10);
    F[0].hello.proto = LINK_PROTO_ONCE;
    put_image(LINK_PORT_A, K256, 1);
    F[0].list.img[0].once = true;
    serve(K512, 8, sha);
    r = run(72, "add", args);
    CHECK(!r.ok && F[0].uploads == 0);
    CHECK_STR(r.error, "no room");
    // too little even with it: refused here, nothing deleted
    reset_all();
    adapter(LINK_PORT_A, 0, 100u << 10);
    F[0].hello.proto = LINK_PROTO_ONCE;
    put_image(LINK_PORT_A, K256, 1);
    F[0].list.img[0].once = true;
    serve(K512, 8, sha);
    r = run(73, "boot", args);
    CHECK(!r.ok && F[0].uploads == 0 && F[0].list.count == 1);
    CHECK_STR(r.error, "no room");

    // The table full (32 images, HELLO free 0) with a once image not running: the adapter frees its slot.
    reset_all();
    adapter(LINK_PORT_A, 0, 0);
    F[0].hello.proto = LINK_PROTO_ONCE;
    F[0].store_room = 1u << 20;
    for (int i = 0; i < LINK_MAX_IMAGES; i++) put_image(LINK_PORT_A, K256, (uint8_t)i);
    F[0].list.img[5].once = true;
    serve(K512, 8, sha);
    r = run(74, "boot", args);
    CHECK(r.ok && F[0].uploads == 1 && F[0].list.count == LINK_MAX_IMAGES);
    CHECK(F[0].list.img[LINK_MAX_IMAGES - 1].once && F[0].list.img[LINK_MAX_IMAGES - 1].size == K512);
    CHECK(F[0].restarts == 1 && F[0].last_restart == LINK_MAX_IMAGES - 1);
    // ... the adapter still finds no space: its answer, "no room" (the old once image is gone: it was going anyway)
    reset_all();
    adapter(LINK_PORT_A, 0, 0);
    F[0].hello.proto = LINK_PROTO_ONCE;
    for (int i = 0; i < LINK_MAX_IMAGES; i++) put_image(LINK_PORT_A, K256, (uint8_t)i);
    F[0].list.img[5].once = true;
    serve(K512, 8, sha);
    r = run(75, "boot", args);
    CHECK(!r.ok && F[0].uploads == 1 && F[0].restarts == 0);
    CHECK_STR(r.error, "no room");
    // ... the table full and no once image: refused here
    reset_all();
    adapter(LINK_PORT_A, 0, 0);
    F[0].hello.proto = LINK_PROTO_ONCE;
    for (int i = 0; i < LINK_MAX_IMAGES; i++) put_image(LINK_PORT_A, K256, (uint8_t)i);
    serve(K512, 8, sha);
    r = run(76, "boot", args);
    CHECK(!r.ok && F[0].uploads == 0);
    CHECK_STR(r.error, "no room");
}

static void test_boot_refused(void) {
    char sha[65];
    // a 32-bit pair: nothing downloaded, nothing written
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    F[0].hello.proto = F[1].hello.proto = LINK_PROTO_ONCE;
    serve(K512, 6, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":32}", sha);
    rc_job_result_t r = run(50, "boot", args);
    CHECK(!r.ok && r.index == -1 && s_downloads == 0);
    CHECK(F[0].uploads + F[1].uploads == 0 && F[0].restarts + F[1].restarts == 0);
    CHECK_STR(r.error, "restart on 32-bit boards comes later");
    // a 16-bit ROM for a pair: still the 32-bit refusal (the board can't, whatever the ROM)
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    r = run(51, "boot", args);
    CHECK_STR(r.error, "restart on 32-bit boards comes later");

    // a 32-bit ROM for a 16-bit board
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    F[0].hello.proto = LINK_PROTO_ONCE;
    serve(K512, 6, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":32}", sha);
    r = run(52, "boot", args);
    CHECK(!r.ok && s_downloads == 0 && F[0].uploads == 0 && F[0].restarts == 0);
    CHECK_STR(r.error, "wrong bus");

    // an adapter of link proto 2: too old, even for an image it holds (restart alone would do there, but the image
    // would not be the once one the web shows)
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    CHECK(F[0].hello.proto == 2);
    serve(K512, 6, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    r = run(53, "boot", args);
    CHECK(!r.ok && r.index == -1 && s_downloads == 0 && F[0].uploads == 0 && F[0].restarts == 0);
    CHECK_STR(r.error, "the adapter's firmware is too old for Boot once");
    // ... and add still works on it, with the old WRITE_BEGIN (no flags)
    r = run(54, "add", args);
    CHECK(r.ok && F[0].uploads == 1 && F[0].last_flags == 0 && !F[0].list.img[0].once);

    // no buffer (PSRAM missing)
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    F[0].hello.proto = LINK_PROTO_ONCE;
    rom_job_env_t e = env;
    e.buf = NULL;
    static rc_job_t j;
    memset(&j, 0, sizeof j);
    j.seq = 55;
    snprintf(j.kind, sizeof j.kind, "boot");
    snprintf(j.args, sizeof j.args, "%s", args);
    r = rom_job_run(&j, &e);
    CHECK(!r.ok && F[0].restarts == 0);
    CHECK_STR(r.error, "no memory");
}

static void test_fetch(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    put_image(LINK_PORT_A, 1048576, 4);
    uint32_t c = put_image(LINK_PORT_A, K256, 5);
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":262144}", c);
    rc_job_result_t r = run(30, "fetch", args);
    CHECK(r.ok && r.index == 0);   // the image's place in the reported list
    CHECK(s_uploads == 1 && s_uploaded_len == WROM_HEADER + K256);
    CHECK(le32(s_uploaded) == WROM_MAGIC && le32(s_uploaded + 4) == WROM_VERSION);
    CHECK(le32(s_uploaded + 8) == K256 && le32(s_uploaded + 12) == c);
    CHECK(memcmp(s_uploaded + WROM_HEADER, F[0].bytes[1], K256) == 0);
    CHECK(F[0].max_read == LINK_READ_MAX && F[0].reads == (int)(K256 / LINK_READ_MAX));
    // the upload failed
    s_upload_ok = false;
    r = run(31, "fetch", args);
    CHECK(!r.ok);
    CHECK_STR(r.error, "upload failed");
    // a read failed
    s_upload_ok = true;
    F[0].fail_read = LINK_E_TIMEOUT;
    r = run(32, "fetch", args);
    CHECK(!r.ok && s_uploads == 2);
    CHECK_STR(r.error, "no answer");
    // not there
    F[0].fail_read = LINK_OK;
    r = run(33, "fetch", "{\"crc\":\"12345678\",\"size\":262144}");
    CHECK_STR(r.error, "not found");
    // the bytes read back don't match the crc they're filed under
    F[0].bytes[1][5] ^= 0x40;
    r = run(34, "fetch", args);
    CHECK(!r.ok && s_uploads == 2);
    CHECK_STR(r.error, "crc mismatch");
    // a pair: from port A
    reset_all();
    adapter(LINK_PORT_A, 1, 1u << 20);
    adapter(LINK_PORT_B, 2, 1u << 20);
    c = put_image(LINK_PORT_A, K256, 6);
    put_image(LINK_PORT_B, K256, 6);
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":262144}", c);
    r = run(35, "fetch", args);
    CHECK(r.ok && F[0].reads > 0 && F[1].reads == 0);
}

static void test_bad_job(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    rc_job_result_t r = run(40, "", "");   // rc_poll: a job whose kind/args didn't parse
    CHECK(r.seq == 40 && !r.ok && r.index < 0);
    CHECK_STR(r.error, "bad job");
    r = run(41, "format", "{}");
    CHECK_STR(r.error, "bad job");
}

static void test_list_find_and_index(void) {
    link_list_t l;
    memset(&l, 0, sizeof l);
    l.count = 3;
    l.img[0] = (link_image_t){.size = 1048576, .crc32 = 1};
    l.img[1] = (link_image_t){.size = K512, .crc32 = 2};
    l.img[2] = (link_image_t){.size = K256, .crc32 = 2};
    CHECK(rom_list_find(&l, (link_ref_t){2, K256}) == 2);
    CHECK(rom_list_find(&l, (link_ref_t){2, K512}) == 1);
    CHECK(rom_list_find(&l, (link_ref_t){3, K512}) == -1);
    CHECK(rom_reported_index(&l, 0) == -1);   // an odd size isn't reported
    CHECK(rom_reported_index(&l, 1) == 0);
    CHECK(rom_reported_index(&l, 2) == 1);
}

// The frames as the adapter parses them (link.c): ARRANGE n u8, n x {crc u32, size u32}, has_default u8,
// {crc u32, size u32}; READ crc u32, size u32, pos u32, len u16. Little-endian.
static void test_frames(void) {
    uint8_t f[LINK_ARRANGE_FRAME_MAX];
    link_ref_t order[2] = {{0x9a15519d, K512}, {0x0000beef, K256}};
    link_ref_t def = {0x0000beef, K256};
    size_t n = link_frame_arrange(f, order, 2, &def);
    static const uint8_t want_arr[] = {
        0x08, 2,
        0x9d, 0x51, 0x15, 0x9a, 0x00, 0x00, 0x08, 0x00,
        0xef, 0xbe, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
        1,
        0xef, 0xbe, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
    };
    CHECK(n == sizeof want_arr && memcmp(f, want_arr, n) == 0);
    n = link_frame_arrange(f, order, 1, NULL);
    static const uint8_t want_nodef[] = {0x08, 1, 0x9d, 0x51, 0x15, 0x9a, 0x00, 0x00, 0x08, 0x00, 0};
    CHECK(n == sizeof want_nodef && memcmp(f, want_nodef, n) == 0);
    n = link_frame_arrange(f, NULL, 0, NULL);
    CHECK(n == 3 && f[0] == 0x08 && f[1] == 0 && f[2] == 0);
    static link_ref_t many[LINK_MAX_IMAGES + 1];
    CHECK(link_frame_arrange(f, many, LINK_MAX_IMAGES, many) == LINK_ARRANGE_FRAME_MAX);
    CHECK(link_frame_arrange(f, many, LINK_MAX_IMAGES + 1, NULL) == 0);
    CHECK(link_frame_arrange(f, many, -1, NULL) == 0);

    uint8_t r[LINK_READ_FRAME];
    n = link_frame_read(r, (link_ref_t){0x9a15519d, K512}, 0x0007fe00, 512);
    static const uint8_t want_read[] = {
        0x09,
        0x9d, 0x51, 0x15, 0x9a,
        0x00, 0x00, 0x08, 0x00,
        0x00, 0xfe, 0x07, 0x00,
        0x00, 0x02,
    };
    CHECK(n == sizeof want_read && memcmp(r, want_read, n) == 0);
}


// ---------------------------------------------------------------------------------------------------------------
// The menu job

static char margs[6656];   // rc_job_t's args

// {t, c, k, i:[...]} with n items: item i named "Name i" (up to the limit's 32 characters), noted likewise.
static void menu_args(int n, const char *title, int countdown, int trigger) {
    int o = snprintf(margs, sizeof margs, "{\"t\":\"%s\",\"c\":%d,\"k\":%d,\"i\":[", title, countdown, trigger);
    for (int i = 0; i < n; i++)
        o += snprintf(margs + o, sizeof margs - (size_t)o,
                      "%s{\"c\":\"%08x\",\"s\":%d,\"n\":\"%.32s\",\"o\":\"%.24s\",\"h\":%d}", i ? "," : "", 0xA0000000u + (unsigned)i,
                      i & 1 ? 524288 : 262144, "Kickstart 3.2.2 for the A1200 with a long name", "A note of twenty-four ch", i % 3 == 0);
    snprintf(margs + o, sizeof margs - (size_t)o, "]}");
}

static void test_menu_parse(void) {
    rom_job_args_t a;
    CHECK(rom_job_parse("menu", "{\"t\":\"\",\"c\":10,\"k\":1,\"i\":[]}", &a));
    CHECK(a.kind == RJ_MENU && a.cfg.n == 0 && a.cfg.countdown == 10 && a.cfg.trigger == 1 && !a.cfg.title[0]);
    // 32 items at the limits: name 32, note 24, the wire's own key order mixed up
    menu_args(32, "A title of thirty-two characters!", 60, 3);   // 33 chars: over
    CHECK(!rom_job_parse("menu", margs, &a));
    menu_args(32, "A title of thirty-two characters", 60, 3);
    CHECK(strlen(margs) < sizeof margs);
    CHECK(rom_job_parse("menu", margs, &a));
    CHECK(a.cfg.n == 32 && a.cfg.countdown == 60 && a.cfg.trigger == 3);
    CHECK(strlen(a.cfg.title) == 32);
    CHECK(strlen(a.cfg.item[5].name) == 32 && strlen(a.cfg.item[5].note) == 24);
    CHECK(a.cfg.item[0].crc == 0xA0000000u && a.cfg.item[0].size == K256 && (a.cfg.item[0].flags & MENU_FLAG_HIDDEN));
    CHECK(a.cfg.item[1].crc == 0xA0000001u && a.cfg.item[1].size == K512 && !a.cfg.item[1].flags);
    CHECK(a.cfg.item[31].crc == 0xA000001Fu);
    CHECK(strlen(margs) < sizeof ((rc_job_t *)0)->args && strlen(margs) > 3000);   // the job's args must fit rc_job_t's
    // key order and spacing don't matter; an item's c/n keys are not the top-level c
    CHECK(rom_job_parse("menu",
                        "{ \"i\": [ {\"h\":1,\"o\":\"n\",\"n\":\"c\",\"s\":524288,\"c\":\"DEADBEEF\"} ], \"k\":0, \"c\":0, \"t\":\"t\" }", &a));
    CHECK(a.cfg.n == 1 && a.cfg.countdown == 0 && a.cfg.trigger == 0 && a.cfg.item[0].crc == 0xdeadbeef);
    CHECK_STR(a.cfg.item[0].name, "c");
    CHECK_STR(a.cfg.item[0].note, "n");
    CHECK_STR(a.cfg.title, "t");
    // escapes and UTF-8 (the web sends the characters): quote, backslash, solidus, \u00e9, a raw e-acute and a no-break space
    CHECK(rom_job_parse("menu", "{\"t\":\"a\\\"b\\\\c\\/d\\u00e9\",\"c\":3,\"k\":2,\"i\":[{\"c\":\"00000001\",\"s\":262144,"
                                "\"n\":\"caf\xc3\xa9\xc2\xa0x\",\"o\":\"\",\"h\":0}]}", &a));
    CHECK_STR(a.cfg.title, "a\"b\\c/d\xe9");
    CHECK_STR(a.cfg.item[0].name, "caf\xe9\xa0x");
}

// Triggers 0-15 and the per-item start-up key f (0-10, absent 0) into the flags' bits 4-7.
static void test_menu_keys_and_triggers(void) {
    rom_job_args_t a;
    char j[400];
    for (int k = 0; k <= 31; k++) {
        snprintf(j, sizeof j, "{\"t\":\"x\",\"c\":10,\"k\":%d,\"i\":[]}", k);
        CHECK(rom_job_parse("menu", j, &a) && a.cfg.trigger == k);
    }
    // r: the long reset's hold, tenths of a second 10-100 (absent: the default, 15)
    CHECK(rom_job_parse("menu", "{\"t\":\"x\",\"c\":10,\"k\":16,\"i\":[]}", &a) && a.cfg.hold == MENU_HOLD_DEF);
    for (int r = MENU_HOLD_MIN; r <= MENU_HOLD_MAX; r += 5) {
        snprintf(j, sizeof j, "{\"t\":\"x\",\"c\":10,\"k\":17,\"r\":%d,\"i\":[]}", r);
        CHECK(rom_job_parse("menu", j, &a) && a.cfg.hold == r && a.cfg.trigger == 17);
    }
    CHECK(rom_job_parse("menu",
        "{\"t\":\"x\",\"c\":10,\"k\":5,\"i\":["
        "{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":1,\"f\":10},"
        "{\"c\":\"00000002\",\"s\":262144,\"n\":\"b\",\"o\":\"\",\"h\":0,\"f\":1},"
        "{\"c\":\"00000003\",\"s\":262144,\"n\":\"c\",\"o\":\"\",\"h\":0,\"f\":0},"
        "{\"c\":\"00000004\",\"s\":262144,\"n\":\"d\",\"o\":\"\",\"h\":0,\"l\":1,\"f\":3},"
        "{\"c\":\"00000005\",\"s\":262144,\"n\":\"e\",\"o\":\"\",\"h\":0}]}", &a));
    CHECK(a.cfg.trigger == 5 && a.cfg.n == 5);
    CHECK(a.cfg.item[0].flags == (MENU_FLAG_HIDDEN | 0xA0));
    CHECK(a.cfg.item[1].flags == 0x10 && a.cfg.item[2].flags == 0 && a.cfg.item[3].flags == (MENU_FLAG_LIBRARY | 0x30));
    CHECK(a.cfg.item[4].flags == 0);
    // through the runner: the blob's bytes
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    rc_job_result_t r = run(64, "menu",
        "{\"t\":\"x\",\"c\":10,\"k\":13,\"i\":["
        "{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0,\"f\":10},"
        "{\"c\":\"00000002\",\"s\":262144,\"n\":\"b\",\"o\":\"\",\"h\":1,\"f\":2}]}");
    CHECK(r.ok && F[0].menu_sets == 1);
    CHECK(F[0].menu[7] == 13);
    // header 4+2+1+1, title (1 + 1), n; then item 0: crc, size, flags
    CHECK(F[0].menu[8] == 1 && F[0].menu[10] == 2);
    CHECK(F[0].menu[11 + 8] == 0xA0);
    CHECK(F[0].menu[11 + (4 + 4 + 1 + 1 + 1 + 1) + 8] == (0x20 | MENU_FLAG_HIDDEN));
    static menu_config_t m;
    CHECK(menu_config_parse(F[0].menu, F[0].menu_len, &m) && menu_item_key(m.item[0].flags) == 10 && menu_item_key(m.item[1].flags) == 2);
    // the largest job: every item with ,"l":1 and ,"f":10, long escaped text, fits rc_job_t's args
    static char big[6656 + 512];
    int o = snprintf(big, sizeof big, "{\"t\":\"");
    for (int i = 0; i < 32; i++) o += snprintf(big + o, sizeof big - (size_t)o, "\xc3\xa9");
    o += snprintf(big + o, sizeof big - (size_t)o, "\",\"c\":60,\"k\":15,\"r\":100,\"L\":1,\"S\":3,\"P\":[4095,4095,4095,4095],\"i\":[");
    for (int i = 0; i < 32; i++) {
        o += snprintf(big + o, sizeof big - (size_t)o, "%s{\"c\":\"%08x\",\"s\":524288,\"n\":\"", i ? "," : "", 0xB0000000u + (unsigned)i);
        for (int k = 0; k < 32; k++) o += snprintf(big + o, sizeof big - (size_t)o, "\xc3\xa9");
        o += snprintf(big + o, sizeof big - (size_t)o, "\",\"o\":\"");
        for (int k = 0; k < 24; k++) o += snprintf(big + o, sizeof big - (size_t)o, "\xc3\xa9");
        o += snprintf(big + o, sizeof big - (size_t)o, "\",\"h\":1,\"l\":1,\"f\":10}");
    }
    snprintf(big + o, sizeof big - (size_t)o, "]}");
    printf("  worst-case menu args: %zu of %zu\n", strlen(big), sizeof ((rc_job_t *)0)->args);
    CHECK(strlen(big) < sizeof ((rc_job_t *)0)->args);
    CHECK(rom_job_parse("menu", big, &a) && a.cfg.n == 32 && menu_item_key(a.cfg.item[31].flags) == 10);
}

// The look: L (layout 0/1), S (show bits 0-3), P (four colours 0-4095), each optional (absent: the default's). A look
// that isn't the default makes the blob WMN4; the default's values (given or not) leave it WMN2.
static void test_menu_look(void) {
    rom_job_args_t a;
    CHECK(rom_job_parse("menu", "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[]}", &a) && menu_look_is_default(&a.cfg.look));
    CHECK(rom_job_parse("menu", "{\"t\":\"x\",\"c\":10,\"k\":1,\"L\":1,\"i\":[]}", &a) && a.cfg.look.layout == MENU_LAYOUT_ICONS);
    CHECK(menu_look_shows(&a.cfg.look) == MENU_SHOW_ALL && menu_look_colour(&a.cfg.look, 3) == 0x068b);
    for (int sb = 0; sb <= 3; sb++) {
        char j[200];
        snprintf(j, sizeof j, "{\"t\":\"x\",\"c\":10,\"k\":1,\"S\":%d,\"i\":[]}", sb);
        CHECK(rom_job_parse("menu", j, &a) && menu_look_shows(&a.cfg.look) == sb && a.cfg.look.layout == 0);
    }
    CHECK(rom_job_parse("menu", "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[90, 4095,2,3968],\"i\":[]}", &a));
    CHECK(menu_look_colour(&a.cfg.look, 0) == 0x005a && menu_look_colour(&a.cfg.look, 1) == 0x0fff &&
          menu_look_colour(&a.cfg.look, 2) == 0x0002 && menu_look_colour(&a.cfg.look, 3) == 0x0f80);
    CHECK(rom_job_parse("menu", "{ \"P\" : [ 0 , 0 , 0 , 0 ] , \"t\":\"x\",\"c\":10,\"k\":1,\"i\":[]}", &a));
    CHECK(menu_look_colour(&a.cfg.look, 0) == 0 && menu_look_colour(&a.cfg.look, 3) == 0);
    // the default's values: the default look
    CHECK(rom_job_parse("menu", "{\"t\":\"x\",\"c\":10,\"k\":1,\"L\":0,\"S\":3,\"P\":[2730,0,4095,1675],\"i\":[]}", &a));
    CHECK(menu_look_is_default(&a.cfg.look));
    // an item's keys named like the look's are not the look (find_top: depth 1 only)
    CHECK(rom_job_parse("menu", "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0,"
                                "\"L\":1,\"S\":0,\"P\":[1,2,3,4]}]}", &a) && menu_look_is_default(&a.cfg.look));
    static const char *const bad[] = {
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"L\":2,\"i\":[]}",                       // layout 2
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"L\":-1,\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"L\":\"1\",\"i\":[]}",                    // a string
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"L\":true,\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"L\":0.5,\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"S\":4,\"i\":[]}",                       // a show bit unknown
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"S\":4294967299,\"i\":[]}",              // wraps to 3
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1,2,3],\"i\":[]}",                 // three colours
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1,2,3,4,5],\"i\":[]}",             // five
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[],\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1,2,3,4096],\"i\":[]}",            // over $FFF
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1,2,-3,4],\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1,2,3.5,4],\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1,2,\"3\",4],\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1,2,3,4,],\"i\":[]}",             // a trailing comma
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1 2,3,4],\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":\"#05a\",\"i\":[]}",               // not an array
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":{\"0\":1},\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1,2,3,4",                          // cut short
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        if (rom_job_parse("menu", bad[i], &a)) { printf("  FAIL accepted: %s\n", bad[i]); failures++; }
    // through the runner: the bytes. A look: WMN4, the hold byte (the default's) then layout, show, colours LE.
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    rc_job_result_t r = run(65, "menu", "{\"t\":\"x\",\"c\":10,\"k\":1,\"L\":1,\"S\":2,\"P\":[90,4095,2,3968],\"i\":[]}");
    CHECK(r.ok && F[0].menu_sets == 1);
    const uint8_t *b = F[0].menu;
    CHECK(b[0] == 'W' && b[1] == 'M' && b[2] == 'N' && b[3] == '4' && b[6] == 10 && b[7] == 1 && b[8] == MENU_HOLD_DEF);
    CHECK(b[9] == 1 && b[10] == 2 && b[11] == 0x5a && b[12] == 0 && b[13] == 0xff && b[14] == 0x0f && b[15] == 2 && b[16] == 0 &&
          b[17] == 0x80 && b[18] == 0x0f);
    static menu_config_t m;
    CHECK(menu_config_parse(F[0].menu, F[0].menu_len, &m) && m.look.layout == 1 && menu_look_shows(&m.look) == 2 &&
          menu_look_colour(&m.look, 3) == 0x0f80);
    // the default's values: WMN2, as before the look
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    r = run(66, "menu", "{\"t\":\"x\",\"c\":10,\"k\":1,\"L\":0,\"S\":3,\"P\":[2730,0,4095,1675],\"i\":[]}");
    CHECK(r.ok && F[0].menu[3] == '2' && F[0].menu_len == 4 + 2 + 2 + 2 + 1 + 4);
    // a bad look through the runner: "bad job", nothing written
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    r = run(67, "menu", "{\"t\":\"x\",\"c\":10,\"k\":1,\"P\":[1,2,3,4096],\"i\":[]}");
    CHECK(!r.ok && F[0].menu_sets == 0);
    CHECK_STR(r.error, "bad job");
}

static void test_menu_job_rejects_bad_json(void) {
    rom_job_args_t a;
    static const char *const bad[] = {
        "{}", "{\"t\":\"x\",\"c\":10,\"k\":1}",                                  // no items
        "{\"t\":\"x\",\"c\":10,\"i\":[]}",                                        // no trigger
        "{\"c\":10,\"k\":1,\"i\":[]}",                                              // no title
        "{\"t\":\"x\",\"c\":2,\"k\":1,\"i\":[]}",                                   // countdown 1..2
        "{\"t\":\"x\",\"c\":61,\"k\":1,\"i\":[]}",
        "{\"t\":\"x\",\"c\":4294967306,\"k\":1,\"i\":[]}",                          // wraps to 10
        "{\"t\":\"x\",\"c\":10.5,\"k\":1,\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":32,\"i\":[]}",                                 // trigger 32
        "{\"t\":\"x\",\"c\":10,\"k\":16,\"r\":9,\"i\":[]}",                         // hold 0.9 s
        "{\"t\":\"x\",\"c\":10,\"k\":16,\"r\":101,\"i\":[]}",                       // hold 10.1 s
        "{\"t\":\"x\",\"c\":10,\"k\":16,\"r\":\"20\",\"i\":[]}",                    // hold a string
        "{\"t\":\"x\",\"c\":10,\"k\":-1,\"i\":[]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":{}}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[1]}",
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"0000000g\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0}]}",   // crc not hex
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"0000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0}]}",    // short crc
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":1048576,\"n\":\"a\",\"o\":\"\",\"h\":0}]}",  // size
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":2}]}",   // hidden 2
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"h\":0}]}",             // no note
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0,\"f\":11}]}",  // key 11
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0,\"f\":-1}]}",  // key -1
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0,\"f\":\"1\"}]}",  // key a string
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0},]}",   // trailing comma
        "{\"t\":\"x\\ny\",\"c\":10,\"k\":1,\"i\":[]}",                                 // a control (\n)
        "{\"t\":\"x\\u0007\",\"c\":10,\"k\":1,\"i\":[]}",
        "{\"t\":\"\\u20ac\",\"c\":10,\"k\":1,\"i\":[]}",                                // beyond Latin-1
        "{\"t\":\"\xe2\x82\xac\",\"c\":10,\"k\":1,\"i\":[]}",
        "{\"t\":\"x\\u007f\",\"c\":10,\"k\":1,\"i\":[]}",                                // DEL
        "{\"t\":\"x\\u0090\",\"c\":10,\"k\":1,\"i\":[]}",                                // C1
        "{\"t\":\"0123456789012345678901234567890123\",\"c\":10,\"k\":1,\"i\":[]}",       // 34
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"012345678901234567890123456789012\",\"o\":\"\",\"h\":0}]}",  // name 33
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"0123456789012345678901234\",\"h\":0}]}",   // note 25
        "{\"t\":\"x\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a",                                     // cut short
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        if (rom_job_parse("menu", bad[i], &a)) { printf("  FAIL accepted: %s\n", bad[i]); failures++; }
    }
    // 33 items
    menu_args(33, "x", 10, 1);
    CHECK(strlen(margs) < sizeof margs);
    CHECK(!rom_job_parse("menu", margs, &a));
    // through the runner: "bad job", nothing written
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    rc_job_result_t r = run(60, "menu", "{\"t\":\"x\",\"c\":2,\"k\":1,\"i\":[]}");
    CHECK(!r.ok && r.seq == 60);
    CHECK_STR(r.error, "bad job");
    CHECK(F[0].menu_sets == 0);
}

// The blob the main board encodes is the one the adapter's own parser reads back, field for field.
static void test_menu_blob_matches_adapter_parser(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    menu_args(32, "My Amiga", 20, 2);
    rc_job_result_t r = run(61, "menu", margs);
    CHECK(r.ok && r.index < 0 && !r.error[0]);
    CHECK(F[0].menu_sets == 1 && F[0].menu_len > 0);
    static menu_config_t m;
    CHECK(menu_config_parse(F[0].menu, F[0].menu_len, &m));
    CHECK(m.countdown == 20 && m.trigger == 2 && m.n == 32);
    CHECK_STR(m.title, "My Amiga");
    for (int i = 0; i < 32; i++) {
        CHECK(m.item[i].crc == 0xA0000000u + (unsigned)i);
        CHECK(m.item[i].size == (i & 1 ? K512 : K256));
        CHECK(!!(m.item[i].flags & MENU_FLAG_HIDDEN) == (i % 3 == 0));
        CHECK(!strncmp(m.item[i].name, "Kickstart 3.2.2 for the A1200 wi", 32) && strlen(m.item[i].name) == 32);
        CHECK_STR(m.item[i].note, "A note of twenty-four ch");
    }
    // and the bytes: 'WMN2', the whole length, countdown, trigger
    CHECK(F[0].menu[0] == 'W' && F[0].menu[1] == 'M' && F[0].menu[2] == 'N' && F[0].menu[3] == '2');
    CHECK((F[0].menu[4] | F[0].menu[5] << 8) == F[0].menu_len && F[0].menu[6] == 20 && F[0].menu[7] == 2);
    CHECK(F[0].menu_len <= MENU_BLOB_MAX);
}

static void test_menu_job_targets(void) {
    // a single adapter, either port
    reset_all();
    adapter(LINK_PORT_B, 0, 1u << 20);
    menu_args(1, "x", 0, 0);
    CHECK(run(62, "menu", margs).ok);
    CHECK(F[1].menu_sets == 1 && F[0].menu_sets == 0);
    // a pair gets the same blob on both
    reset_all();
    adapter(LINK_PORT_A, 1, 1u << 20);
    adapter(LINK_PORT_B, 2, 1u << 20);
    menu_args(3, "pair", 15, 1);
    CHECK(run(63, "menu", margs).ok);
    CHECK(F[0].menu_sets == 1 && F[1].menu_sets == 1);
    CHECK(F[0].menu_len == F[1].menu_len && memcmp(F[0].menu, F[1].menu, F[0].menu_len) == 0);
    // the Amiga is off
    reset_all();
    menu_args(1, "x", 10, 1);
    rc_job_result_t r = run(64, "menu", margs);
    CHECK(!r.ok);
    CHECK_STR(r.error, "amiga off");
    // an old link protocol: the targets refuse it before any command
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    F[0].hello.proto = 1;
    r = run(65, "menu", margs);
    CHECK(!r.ok && F[0].menu_sets == 0);
    CHECK_STR(r.error, "adapter error");
}

static void test_menu_job_errors(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    menu_args(2, "x", 10, 1);
    // firmware from before the boot menu answers "unknown command"
    F[0].fail_menu_set = LINK_E_UNKNOWN;
    rc_job_result_t r = run(70, "menu", margs);
    CHECK(!r.ok);
    CHECK_STR(r.error, "the adapter's firmware is too old for the boot menu");
    // the adapter takes less than the blob
    F[0].fail_menu_set = LINK_E_ARGS;
    r = run(71, "menu", margs);
    CHECK_STR(r.error, "the menu settings don't fit");
    // a bad blob (status 6), a flash fault, a garbled answer: "adapter error"
    F[0].fail_menu_set = LINK_E_FLASH;
    r = run(72, "menu", margs);
    CHECK_STR(r.error, "adapter error");
    F[0].fail_menu_set = LINK_E_PROTOCOL;
    r = run(73, "menu", margs);
    CHECK_STR(r.error, "adapter error");
    // the usual words for the link's own trouble
    F[0].fail_menu_set = LINK_E_TIMEOUT;
    CHECK_STR(run(74, "menu", margs).error, "no answer");
    F[0].fail_menu_set = LINK_E_BUSY_MENU;   // the menu stayed open for the whole wait
    CHECK_STR(run(75, "menu", margs).error, "busy: the Amiga is in the boot menu or ROM switch");
    F[0].fail_menu_set = LINK_E_BUSY;   // BUSY with no menu up (compacting)
    CHECK_STR(run(78, "menu", margs).error, "busy: the adapter is busy, try again");
    // a pair whose second adapter is the old one: A has the settings, the job fails and says so in the log
    reset_all();
    adapter(LINK_PORT_A, 1, 1u << 20);
    adapter(LINK_PORT_B, 2, 1u << 20);
    F[1].fail_menu_set = LINK_E_UNKNOWN;
    r = run(76, "menu", margs);
    CHECK(!r.ok && F[0].menu_sets == 1 && F[1].menu_sets == 1 && F[0].menu_len > 0);
    CHECK_STR(r.error, "the adapter's firmware is too old for the boot menu");
    CHECK(s_notes == 1 && strstr(s_note, "differ"));
    // the first adapter's failure stops the job before the second is touched
    reset_all();
    adapter(LINK_PORT_A, 1, 1u << 20);
    adapter(LINK_PORT_B, 2, 1u << 20);
    F[0].fail_menu_set = LINK_E_UNKNOWN;
    CHECK(!run(77, "menu", margs).ok && F[1].menu_sets == 0);
}

// MENU_SET/MENU_GET as link.c parses them: offset u16, total u16, data; offset u16.
static void test_menu_frames(void) {
    uint8_t f[LINK_MENU_SET_FRAME], d[LINK_MENU_PIECE];
    for (int i = 0; i < LINK_MENU_PIECE; i++) d[i] = (uint8_t)i;
    size_t n = link_frame_menu_set(f, 0x0200, 0x08fe, d, 3);
    static const uint8_t want[] = {0x0A, 0x00, 0x02, 0xfe, 0x08, 0, 1, 2};
    CHECK(n == sizeof want && memcmp(f, want, n) == 0);
    CHECK(link_frame_menu_set(f, 0, 2190, d, LINK_MENU_PIECE) == 5 + LINK_MENU_PIECE && f[5 + 511] == (uint8_t)511);
    CHECK(link_frame_menu_set(f, 0, 2190, d, LINK_MENU_PIECE + 1) == 0);
    uint8_t g[LINK_MENU_GET_FRAME];
    CHECK(link_frame_menu_get(g, 0x0400) == 3 && g[0] == 0x0B && g[1] == 0x00 && g[2] == 0x04);
}

// The worst case on the wire: a 32-character title and 32 items, names of 32 and notes of 24 characters, every one a
// 2-byte UTF-8 Latin-1 one (U+00C0..U+00FF). It must fit rc_job_t's args and parse to the characters themselves.
static void test_menu_worst_case(void) {
    static char w[6656 + 512];
    int o = 0;
    char title[100] = "", name[100] = "", note[100] = "";
    for (int i = 0; i < 32; i++) strcat(title, "\xc3\xa9");
    for (int i = 0; i < 32; i++) strcat(name, "\xc3\xbf");
    for (int i = 0; i < 24; i++) strcat(note, "\xc2\xa0");
    // (a hold and a look: WMN4, the longest blob; the look at its longest on the wire: four 4-digit colours)
    o += snprintf(w, sizeof w, "{\"t\":\"%s\",\"c\":60,\"k\":31,\"r\":100,\"L\":1,\"S\":0,\"P\":[4095,1000,2000,3000],\"i\":[",
                  title);
    for (int i = 0; i < 32; i++)
        o += snprintf(w + o, sizeof w - (size_t)o, "%s{\"c\":\"ffffff%02x\",\"s\":524288,\"n\":\"%s\",\"o\":\"%s\",\"h\":1,\"l\":1}",
                      i ? "," : "", i, name, note);
    snprintf(w + o, sizeof w - (size_t)o, "]}");
    printf("  worst-case menu args: %zu bytes\n", strlen(w));
    CHECK(strlen(w) < sizeof ((rc_job_t *)0)->args);   // rc_job_t's args (with its NUL), every item a library one
    static rom_job_args_t a;
    CHECK(rom_job_parse("menu", w, &a));
    CHECK(a.cfg.n == 32 && strlen(a.cfg.title) == 32 && (unsigned char)a.cfg.title[31] == 0xe9);
    CHECK(strlen(a.cfg.item[31].name) == 32 && (unsigned char)a.cfg.item[31].name[0] == 0xff);
    CHECK(strlen(a.cfg.item[31].note) == 24 && (unsigned char)a.cfg.item[31].note[23] == 0xa0);
    // and the whole job writes the largest blob there is
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    static rc_job_t j;
    memset(&j, 0, sizeof j);
    j.seq = 80;
    snprintf(j.kind, sizeof j.kind, "menu");
    CHECK(strlen(w) < sizeof j.args);
    memcpy(j.args, w, strlen(w) + 1);
    rc_job_result_t r = rom_job_run(&j, &env);
    CHECK(r.ok && F[0].menu_len == MENU_BLOB_MAX && F[0].menu[3] == '4');
    // overlong UTF-8 lead bytes (C0, C1) are refused
    CHECK(!rom_job_parse("menu", "{\"t\":\"\xc1\xa1\",\"c\":10,\"k\":1,\"i\":[]}", &a));
    CHECK(!rom_job_parse("menu", "{\"t\":\"\xc0\xa0\",\"c\":10,\"k\":1,\"i\":[]}", &a));
    // an args object that rc_poll couldn't take whole: "don't fit", not "bad job"; nothing written
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    memset(&j, 0, sizeof j);
    j.seq = 81;
    snprintf(j.kind, sizeof j.kind, "menu");
    j.args_too_big = true;
    r = rom_job_run(&j, &env);
    CHECK(!r.ok);
    CHECK_STR(r.error, "the menu settings don't fit");
    CHECK(F[0].menu_sets == 0);
    // the flag means nothing for another kind
    j.kind[0] = 0;
    CHECK_STR(rom_job_run(&j, &env).error, "bad job");
}

// ---------------------------------------------------------------------------------------------------------------
// The boot menu: library items in the menu job, and the fetch (HELLO's want)

static void test_menu_library_flag(void) {
    rom_job_args_t a;
    // l:1 sets the blob's library bit (menu_config.h MENU_FLAG_LIBRARY); l:0 and no l leave it clear
    CHECK(rom_job_parse("menu", "{\"t\":\"\",\"c\":10,\"k\":1,\"i\":["
                                "{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0},"
                                "{\"c\":\"00000002\",\"s\":524288,\"n\":\"b\",\"o\":\"\",\"h\":0,\"l\":1},"
                                "{\"l\":0,\"c\":\"00000003\",\"s\":524288,\"n\":\"c\",\"o\":\"\",\"h\":1}]}", &a));
    CHECK(a.cfg.n == 3);
    CHECK(a.cfg.item[0].flags == 0);
    CHECK(a.cfg.item[1].flags == MENU_FLAG_LIBRARY);
    CHECK(a.cfg.item[2].flags == MENU_FLAG_HIDDEN);
    // l other than 0 or 1, or not a number: refused
    CHECK(!rom_job_parse("menu", "{\"t\":\"\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0,\"l\":2}]}", &a));
    CHECK(!rom_job_parse("menu", "{\"t\":\"\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0,\"l\":true}]}", &a));
    CHECK(!rom_job_parse("menu", "{\"t\":\"\",\"c\":10,\"k\":1,\"i\":[{\"c\":\"00000001\",\"s\":262144,\"n\":\"a\",\"o\":\"\",\"h\":0,\"l\":\"1\"}]}", &a));
    // the blob the adapter reads carries it
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    rc_job_result_t r = run(90, "menu", "{\"t\":\"x\",\"c\":5,\"k\":1,\"i\":["
                                        "{\"c\":\"0000000a\",\"s\":262144,\"n\":\"Board\",\"o\":\"\",\"h\":0},"
                                        "{\"c\":\"0000000b\",\"s\":524288,\"n\":\"Library\",\"o\":\"\",\"h\":0,\"l\":1}]}");
    CHECK(r.ok && F[0].menu_sets == 1);
    static menu_config_t m;
    CHECK(menu_config_parse(F[0].menu, F[0].menu_len, &m));
    CHECK(m.n == 2 && m.item[0].flags == 0 && m.item[1].flags == MENU_FLAG_LIBRARY && m.item[1].crc == 0xb);
    CHECK_STR(m.item[1].name, "Library");
}

// HELLO's layout (adapter link.c): proto 4 ends the fw string with a NUL and puts the want in the last 8 bytes; before
// it the fw string runs to the end.
static void test_hello_parse(void) {
    uint8_t b[96];
    memset(b, 0, sizeof b);
    b[0] = 4; b[1] = 0; b[2] = 3; b[3] = 1; b[4] = 2; b[5] = 6;
    put_le32(b + 6, 0x11223344); put_le32(b + 22, 1u << 20);
    const char *fw = "romserve Nov 28 2026 12:00:00";
    size_t n = 26;
    memcpy(b + n, fw, strlen(fw)); n += strlen(fw);
    b[n++] = 0;
    put_le32(b + n, 0xdeadbeef); n += 4;
    put_le32(b + n, K512); n += 4;
    link_hello_t h;
    CHECK(link_parse_hello(b, n, &h));
    CHECK(h.proto == 4 && h.count == 3 && h.current == 1 && h.selected == 2 && h.phase == 6);
    CHECK(h.serving_crc == 0x11223344 && h.free == 1u << 20);
    CHECK_STR(h.fw, fw);
    CHECK(h.want_crc == 0xdeadbeef && h.want_size == K512);
    // no want: zeros
    put_le32(b + n - 8, 0); put_le32(b + n - 4, 0);
    CHECK(link_parse_hello(b, n, &h) && h.want_crc == 0 && h.want_size == 0);
    CHECK_STR(h.fw, fw);
    // proto 3: no NUL, no want; the fw string is the rest
    b[0] = 3;
    n = 26 + strlen(fw);
    CHECK(link_parse_hello(b, n, &h) && h.proto == 3 && h.want_size == 0 && h.want_crc == 0);
    CHECK_STR(h.fw, fw);
    // a fw string longer than link_hello_t keeps: cut in fw, the want still read after its NUL
    static uint8_t big[LINK_HELLO_MAX];
    memcpy(big, b, 26);
    big[0] = 4;
    size_t m = 26;
    for (int i = 0; i < 200; i++) big[m++] = (uint8_t)('a' + i % 26);
    big[m++] = 0;
    put_le32(big + m, 0xcafef00d); m += 4;
    put_le32(big + m, K256); m += 4;
    CHECK(link_parse_hello(big, m, &h) && h.want_crc == 0xcafef00d && h.want_size == K256);
    CHECK(strlen(h.fw) == sizeof h.fw - 1 && h.fw[0] == 'a');
    // not exactly 8 bytes after the NUL (a clipped answer, a layout this end doesn't know): no want
    CHECK(link_parse_hello(big, m - 1, &h) && h.want_size == 0 && h.want_crc == 0);
    big[m] = 0;
    CHECK(link_parse_hello(big, m + 1, &h) && h.want_size == 0);
    // no NUL at all (an fw string clipped at the buffer's end): no want, never fw bytes read as one
    memset(big + 26, 'x', LINK_HELLO_MAX - 26);
    CHECK(link_parse_hello(big, LINK_HELLO_MAX, &h) && h.want_size == 0 && h.want_crc == 0);
    // too short
    CHECK(!link_parse_hello(b, 25, &h));
    b[0] = 4;
    CHECK(!link_parse_hello(b, 26 + 8, &h));   // proto 4 needs the NUL and the 8 bytes
}

// Proto 6 (adapter link.c): one fw byte after the want (slot, on trial, an image waiting), so 2, 10 or 7 bytes follow
// the fw string's NUL; the want is read as proto 5's from the bytes before it; any other length carries neither.
static void test_hello_parse_proto6(void) {
    uint8_t b[96];
    memset(b, 0, sizeof b);
    b[0] = 6; b[2] = 2;
    const char *fw = "romserve 0.2.0+g1a2b3c4 Nov 29 2026";
    size_t base = 26;
    memcpy(b + base, fw, strlen(fw)); base += strlen(fw);
    b[base++] = 0;
    link_hello_t h;
    // kind 0, fw byte: slot B, on trial, nothing waiting
    size_t n = base;
    b[n++] = 0;
    b[n++] = 1 | 4;
    CHECK(link_parse_hello(b, n, &h) && h.fw_known && h.fw_slot == 1 && h.fw_trial && !h.fw_ready);
    CHECK(!h.want_size && !h.want_page);
    CHECK_STR(h.fw, fw);
    // kind 1 (a fetch) + fw byte: unpartitioned (3), an image waiting
    n = base;
    b[n++] = 1;
    put_le32(b + n, 0xdeadbeef); n += 4;
    put_le32(b + n, K512); n += 4;
    b[n++] = 3 | 8;
    CHECK(link_parse_hello(b, n, &h) && h.want_crc == 0xdeadbeef && h.want_size == K512);
    CHECK(h.fw_known && h.fw_slot == 3 && !h.fw_trial && h.fw_ready);
    // ... clipped by one (the fw byte lost): neither the want nor the byte
    CHECK(link_parse_hello(b, n - 1, &h) && !h.fw_known && !h.want_size);
    // kind 2 (a page) + fw byte: slot A
    n = base;
    b[n++] = 2;
    put_le32(b + n, 40); n += 4;
    b[n++] = 20;
    b[n++] = 0;
    CHECK(link_parse_hello(b, n, &h) && h.want_page && h.want_offset == 40 && h.want_limit == 20);
    CHECK(h.fw_known && h.fw_slot == 0 && !h.fw_trial && !h.fw_ready);
    // proto 7: bits 4 (staged) and 5 (reverted)
    b[0] = 7;
    n = base;
    b[n++] = 0;
    b[n++] = 0 | 16;
    CHECK(link_parse_hello(b, n, &h) && h.fw_known && h.fw_staged && !h.fw_reverted && h.fw_slot == 0);
    b[n - 1] = 1 | 32;
    CHECK(link_parse_hello(b, n, &h) && h.fw_known && !h.fw_staged && h.fw_reverted && h.fw_slot == 1);
    b[0] = 6;
    // an unknown kind: nothing read
    b[base] = 9;
    CHECK(link_parse_hello(b, base + 2, &h) && !h.fw_known && !h.want_page && !h.want_size);
    // proto 5 never reads a fw byte (its kind 0 is one byte)
    b[0] = 5;
    b[base] = 0;
    CHECK(link_parse_hello(b, base + 1, &h) && !h.fw_known);
    CHECK(link_parse_hello(b, base + 2, &h) && !h.fw_known);
}

// The fwadapter job ("Update now"): {} or {port: "a"|"b"}, handed to the board's adapter update (env->fw_adapter).
static int s_fwa_calls, s_fwa_port, s_fwa_steps, s_fwa_steps_left, s_fwa_cancels;
static const char *s_fwa_answer;
static bool fake_fw_begin(void *ctx, int port, const char **err) {
    s_fwa_calls++;
    s_fwa_port = port;
    s_fwa_steps = 0;
    if (!s_fwa_steps_left) { *err = s_fwa_answer; return false; }   // over at once
    return true;
}
static bool fake_fw_step(void *ctx, const char **err, rom_need_t *need, uint32_t *at) {
    s_fwa_steps++;
    if (--s_fwa_steps_left > 0) { *need = ROM_NEED_WAIT; *at = s_clock + 500; return false; }
    *err = s_fwa_answer;
    return true;
}
static void fake_fw_cancel(void *ctx) { s_fwa_cancels++; }
static void test_fwadapter_job(void) {
    rom_job_args_t a;
    CHECK(rom_job_parse("fwadapter", "{}", &a) && a.kind == RJ_FWADAPTER && a.port == -1);
    CHECK(rom_job_parse("fwadapter", "{\"port\":\"a\"}", &a) && a.port == LINK_PORT_A);
    CHECK(rom_job_parse("fwadapter", "{\"port\":\"b\"}", &a) && a.port == LINK_PORT_B);
    CHECK(!rom_job_parse("fwadapter", "{\"port\":\"c\"}", &a));
    CHECK(!rom_job_parse("fwadapter", "{\"port\":1}", &a));
    reset_all();
    rom_job_env_t saved = env;
    // a runner without the hook (never on the board): refused
    rc_job_result_t r = run(70, "fwadapter", "{}");
    CHECK(!r.ok);
    CHECK_STR(r.error, "bad job");
    env.fw_begin = fake_fw_begin;
    env.fw_step = fake_fw_step;
    env.fw_cancel = fake_fw_cancel;
    s_fwa_calls = 0;
    s_fwa_steps_left = 0;
    s_fwa_answer = NULL;
    r = run(71, "fwadapter", "{\"port\":\"b\"}");
    CHECK(r.ok && r.seq == 71 && r.index == -1 && s_fwa_calls == 1 && s_fwa_port == LINK_PORT_B);
    s_fwa_answer = "needs SWD install";
    r = run(72, "fwadapter", "{}");
    CHECK(!r.ok && s_fwa_calls == 2 && s_fwa_port == -1);
    CHECK_STR(r.error, "needs SWD install");
    CHECK(F[0].uploads == 0 && F[0].deletes == 0);   // nothing else on the link
    // the kind fits the poll's job (rom_client.h rc_job_t.kind)
    CHECK(sizeof ((rc_job_t *)0)->kind > strlen("fwadapter"));
    env = saved;
}

// The rescue job ("Rescue adapter"): {port: "a"|"b"}, required, handed to the board's SWD rescue -- a step machine of
// the board's (env->rescue_begin/_step/_cancel), stepped by the run like fwadapter's; a board without one (the main
// board, the PIM726 trial) answers that it has no SWD.
static int s_rsc_begins, s_rsc_port, s_rsc_steps, s_rsc_cancels, s_rsc_slices;
static const char *s_rsc_answer, *s_rsc_begin_err;
static bool s_rsc_begin_ok;
static bool fake_rescue_begin(void *ctx, int port, const char **err) {
    s_rsc_begins++;
    s_rsc_port = port;
    s_rsc_steps = 0;
    *err = s_rsc_begin_err;
    return s_rsc_begin_ok;
}
// s_rsc_slices steps, every other one a wait (a ROM call under way), then over with s_rsc_answer.
static bool fake_rescue_step(void *ctx, const char **err, rom_need_t *need, uint32_t *at) {
    s_rsc_steps++;
    if (s_rsc_steps >= s_rsc_slices) { *err = s_rsc_answer; return true; }
    *need = s_rsc_steps % 2 ? ROM_NEED_WAIT : ROM_NEED_LOCAL;
    *at = fake_now(NULL) + 2;
    return false;
}
static void fake_rescue_cancel(void *ctx) { s_rsc_cancels++; }
static void test_rescue_job(void) {
    rom_job_args_t a;
    CHECK(rom_job_parse("rescue", "{\"port\":\"a\"}", &a) && a.kind == RJ_RESCUE && a.port == LINK_PORT_A);
    CHECK(rom_job_parse("rescue", "{\"port\":\"b\"}", &a) && a.kind == RJ_RESCUE && a.port == LINK_PORT_B);
    CHECK(!rom_job_parse("rescue", "{}", &a));   // never "every adapter": one, named
    CHECK(!rom_job_parse("rescue", "{\"port\":\"c\"}", &a));
    CHECK(!rom_job_parse("rescue", "{\"port\":0}", &a));
    reset_all();
    rom_job_env_t saved = env;
    env.rescue_begin = NULL;
    env.rescue_step = NULL;
    rc_job_result_t r = run(80, "rescue", "{\"port\":\"a\"}");
    CHECK(!r.ok);
    CHECK_STR(r.error, ROM_JOB_ERR_NO_SWD);
    env.rescue_begin = fake_rescue_begin;
    env.rescue_step = fake_rescue_step;
    env.rescue_cancel = fake_rescue_cancel;
    // done, in slices: the run steps the board's machine to its end (its waits as timers)
    s_rsc_begins = s_rsc_cancels = 0;
    s_rsc_begin_ok = true;
    s_rsc_begin_err = NULL;
    s_rsc_answer = NULL;
    s_rsc_slices = 9;
    r = run(81, "rescue", "{\"port\":\"b\"}");
    CHECK(r.ok && r.seq == 81 && r.index == -1 && s_rsc_begins == 1 && s_rsc_port == LINK_PORT_B);
    CHECK(s_rsc_steps == 9 && s_rsc_cancels == 0);
    // failed on the way: its word
    s_rsc_answer = "the read-back failed";
    s_rsc_slices = 3;
    r = run(82, "rescue", "{\"port\":\"a\"}");
    CHECK(!r.ok && s_rsc_begins == 2 && s_rsc_port == LINK_PORT_A);
    CHECK_STR(r.error, "the read-back failed");
    // refused at its start (no 5 V): over at once, nothing stepped
    s_rsc_begin_ok = false;
    s_rsc_begin_err = "adapter not powered";
    r = run(83, "rescue", "{\"port\":\"a\"}");
    CHECK(!r.ok && s_rsc_begins == 3 && s_rsc_steps == 0);
    CHECK_STR(r.error, "adapter not powered");
    r = run(84, "rescue", "{}");
    CHECK(!r.ok && s_rsc_begins == 3);
    CHECK_STR(r.error, "bad job");
    // given up mid-rescue (a re-pairing): the board's machine cancelled, the result "cancelled"
    s_rsc_begin_ok = true;
    s_rsc_slices = 100;
    static rc_job_t j;
    memset(&j, 0, sizeof j);
    j.seq = 85;
    snprintf(j.kind, sizeof j.kind, "rescue");
    snprintf(j.args, sizeof j.args, "{\"port\":\"a\"}");
    rom_job_start(&j, &env);
    for (int i = 0; i < 5; i++) { s_clock += 5; rom_run_step(&env); }
    CHECK(rom_run_active() && s_rsc_steps > 0 && s_rsc_steps < 100);
    rom_run_cancel(&env);
    CHECK(!rom_run_active() && s_rsc_cancels == 1);
    r = rom_run_job_result();
    CHECK(!r.ok);
    CHECK_STR(r.error, "cancelled");
    CHECK(F[0].uploads == 0 && F[0].deletes == 0);
    CHECK(sizeof ((rc_job_t *)0)->kind > strlen("rescue"));
    env = saved;
}

// A 16-bit board, its one adapter of proto 4 on port A, wanting the image served (512 KB).
static uint32_t fetch_board(char sha[65]) {
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    F[0].hello.proto = LINK_PROTO_WANT;
    F[0].hello.phase = 6;   // the boot menu runs
    put_image(LINK_PORT_A, K256, 1);
    uint32_t crc = serve(K512, 11, sha);
    memcpy(s_ref_sha, sha, 65);
    s_ref_ok = true;
    F[0].hello.want_crc = crc;
    F[0].hello.want_size = K512;
    return crc;
}

static rom_board_t s_look;
// The watch's look at the fake board.
static const rom_board_t *look(void) {
    memset(&s_look, 0, sizeof s_look);
    for (int p = 0; p < LINK_PORTS; p++) {
        rom_port_t *q = &s_look.port[p];
        q->powered = F[p].powered;
        if (!q->powered) continue;
        q->hello_st = link_hello(p, &q->hello);
        q->list_st = q->hello_st ? q->hello_st : link_list(p, &q->list);
    }
    return &s_look;
}

static void test_fetch_wanted(void) {
    char sha[65];
    link_ref_t w;
    uint32_t crc = fetch_board(sha);
    CHECK(rom_fetch_wanted(look(), &w) && w.crc == crc && w.size == K512);
    // no want
    F[0].hello.want_crc = F[0].hello.want_size = 0;
    CHECK(!rom_fetch_wanted(look(), &w));
    // a proto 3 adapter: its HELLO has no want (link_parse_hello leaves it 0), and one set anyway is not read
    fetch_board(sha);
    F[0].hello.proto = LINK_PROTO_ONCE;
    CHECK(!rom_fetch_wanted(look(), &w));
    // a size that is no ROM's
    fetch_board(sha);
    F[0].hello.want_size = 1048576;
    CHECK(!rom_fetch_wanted(look(), &w));
    // a 32-bit pair: never (Boot once is 16-bit only)
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    for (int p = 0; p < 2; p++) {
        F[p].hello.proto = LINK_PROTO_WANT;
        F[p].hello.want_crc = 0x1234;
        F[p].hello.want_size = K512;
    }
    CHECK(!rom_fetch_wanted(look(), &w));
    // port B alone works as port A does
    reset_all();
    adapter(LINK_PORT_B, 0, 4u << 20);
    F[1].hello.proto = LINK_PROTO_WANT;
    F[1].hello.want_crc = 0x55;
    F[1].hello.want_size = K256;
    CHECK(rom_fetch_wanted(look(), &w) && w.crc == 0x55 && w.size == K256);
}

// Want seen: the ROM by crc and size, checked, uploaded as a once image frame by frame; no RESTART, no old-style upload.
static void test_fetch_run(void) {
    char sha[65];
    uint32_t crc = fetch_board(sha);
    link_ref_t w = {crc, K512};
    const char *err = rom_fetch_run(w, &env);
    CHECK(err == NULL);
    CHECK(s_ref_downloads == 1 && s_asked_ref.crc == crc && s_asked_ref.size == K512 && s_downloads == 0);
    CHECK(F[0].fetch_calls == 1 && F[0].uploads == 0);
    CHECK(F[0].begin_len == 10 && F[0].begin_flags == LINK_UPLOAD_ONCE);
    CHECK(F[0].data_frames == (int)(K512 / LINK_UPLOAD_BLOCK));
    CHECK(F[0].frames == 1 + (int)(K512 / LINK_UPLOAD_BLOCK) + 1);
    CHECK(F[0].frame_cmd[0] == 0x10 && F[0].frame_cmd[F[0].frames - 1] == 0x12);
    CHECK(F[0].restarts == 0);   // the adapter boots it itself
    CHECK(F[0].list.count == 2 && F[0].list.img[1].crc32 == crc && F[0].list.img[1].once);
    CHECK(memcmp(F[0].bytes[1], s_wrom + WROM_HEADER, K512) == 0);
    CHECK(F[0].deletes == 0);
    // the want gone with the image in: nothing more
    link_ref_t again;
    CHECK(!rom_fetch_wanted(look(), &again));
}

// Esc on the Amiga mid-upload: the next frame answers BUSY and the upload stops there: no frame resent, no END.
static void test_fetch_want_gone(void) {
    char sha[65];
    uint32_t crc = fetch_board(sha);
    F[0].want_gone_after = 3;
    const char *err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "the boot menu no longer wants it"));
    CHECK(F[0].data_frames == 3);
    CHECK(F[0].frames == 1 + 3 + 1);   // BEGIN, three taken, the one refused; nothing after
    for (int i = 1; i < F[0].frames; i++) CHECK(F[0].frame_cmd[i] == 0x11);
    for (int i = 2; i < F[0].frames; i++) CHECK(F[0].frame_pos[i] == F[0].frame_pos[i - 1] + LINK_UPLOAD_BLOCK);
    CHECK(F[0].list.count == 1 && F[0].restarts == 0 && F[0].fetch_calls == 1);
    // a frame's answer lost (timeout): never resent, the fetch ends (the adapter's own timeout covers the menu)
    crc = fetch_board(sha);
    F[0].timeout_at = 2;
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "no answer"));
    CHECK(F[0].frames == 1 + 2 && F[0].data_frames == 2 && F[0].list.count == 1);
    CHECK(F[0].frame_pos[1] == 0 && F[0].frame_pos[2] == LINK_UPLOAD_BLOCK);
    // gone during the download: nothing written
    crc = fetch_board(sha);
    s_ref_drop_want_port = 0;
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "the boot menu no longer wants it"));
    CHECK(s_ref_downloads == 1 && F[0].frames == 0 && F[0].fetch_calls == 0);
    // gone (another want) before the download even starts: not downloaded
    crc = fetch_board(sha);
    F[0].hello.want_crc ^= 1;
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "the boot menu no longer wants it"));
    CHECK(s_ref_downloads == 0 && F[0].frames == 0);
}

static void test_fetch_refused(void) {
    char sha[65];
    // a proto 3 adapter: no want to answer, nothing downloaded
    uint32_t crc = fetch_board(sha);
    F[0].hello.proto = LINK_PROTO_ONCE;
    const char *err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "the boot menu no longer wants it"));
    CHECK(s_ref_downloads == 0 && F[0].frames == 0 && F[0].uploads == 0 && F[0].restarts == 0);
    // the library has no such ROM (404): logged by the caller, nothing uploaded
    crc = fetch_board(sha);
    s_ref_ok = false;
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "download failed"));
    CHECK(s_ref_downloads == 1 && F[0].frames == 0 && F[0].list.count == 1);
    // the X-Rom-Sha256 isn't the bytes' sha256
    crc = fetch_board(sha);
    s_ref_sha[0] = s_ref_sha[0] == '0' ? '1' : '0';
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "sha mismatch"));
    CHECK(F[0].frames == 0 && F[0].list.count == 1);
    // no X-Rom-Sha256 (or not 64 lower-case hex digits): nothing to check it by
    crc = fetch_board(sha);
    s_ref_sha[0] = 0;
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "bad image") && F[0].frames == 0);
    crc = fetch_board(sha);
    for (int i = 0; i < 64; i++) if (s_ref_sha[i] >= 'a') s_ref_sha[i] = (char)(s_ref_sha[i] - 32);
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "bad image") && F[0].frames == 0);
    // a sound container of another ROM (its own sha256 right): not the crc the menu asked for
    crc = fetch_board(sha);
    F[0].hello.want_crc = crc ^ 0x100;
    err = rom_fetch_run((link_ref_t){crc ^ 0x100, K512}, &env);
    CHECK(err && !strcmp(err, "crc mismatch") && F[0].frames == 0);
    // the wrong size
    crc = fetch_board(sha);
    F[0].hello.want_size = K256;
    err = rom_fetch_run((link_ref_t){crc, K256}, &env);
    CHECK(err && !strcmp(err, "bad image") && F[0].frames == 0);
    // a header that's no WROM
    crc = fetch_board(sha);
    s_wrom[0] ^= 1;
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "bad image") && F[0].frames == 0);
    // no image buffer
    crc = fetch_board(sha);
    rom_job_env_t e = env;
    e.buf = NULL;
    err = rom_fetch_run((link_ref_t){crc, K512}, &e);
    CHECK(err && !strcmp(err, "no memory") && s_ref_downloads == 0);
    crc = fetch_board(sha);
    F[0].hello.free = 0;  // HELLO's free says no room, no once image to drop: refused before any frame
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "no room") && F[0].frames == 0);
    // on the board already (a race with the menu's own rows): nothing sent
    crc = fetch_board(sha);
    int i = F[0].list.count++;
    F[0].list.img[i].size = K512;
    F[0].list.img[i].crc32 = crc;
    F[0].bytes[i] = malloc(1);
    err = rom_fetch_run((link_ref_t){crc, K512}, &env);
    CHECK(err && !strcmp(err, "on the adapter already") && F[0].frames == 0 && s_ref_downloads == 1);
    // a pair: never
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    F[0].hello.proto = F[1].hello.proto = LINK_PROTO_WANT;
    err = rom_fetch_run((link_ref_t){0x1234, K512}, &env);
    CHECK(err && !strcmp(err, "restart on 32-bit boards comes later") && s_ref_downloads == 0);
}

// When the watch starts a fetch: a want once tried waits while it stands; seen gone and back, or another, at once; one
// never seen gone is a new choice ROM_FETCH_AGAIN_MS after it was first seen (not after the fetch ended).
static void test_fetch_gate(void) {
    char sha[65];
    rom_fetch_gate_t g;
    memset(&g, 0, sizeof g);
    link_ref_t w;
    uint32_t crc = fetch_board(sha);
    const rom_board_t *b = look();
    CHECK(rom_fetch_due(&g, b, 1000, &w) && w.crc == crc && w.size == K512);   // first seen at 1 s
    rom_fetch_tried(&g, w, 2000);
    CHECK(!rom_fetch_due(&g, b, 7000, &w));                            // the same want, 5 s on: not again
    CHECK(!rom_fetch_due(&g, b, 1000 + ROM_FETCH_AGAIN_MS - 1, &w));
    CHECK(rom_fetch_due(&g, b, 1000 + ROM_FETCH_AGAIN_MS, &w));        // the old choice has timed out: chosen again
    rom_fetch_tried(&g, w, 1000 + ROM_FETCH_AGAIN_MS + 500);
    CHECK(!rom_fetch_due(&g, b, 1000 + ROM_FETCH_AGAIN_MS + 5000, &w));   // ... and that one waits in its turn

    // the review's case: a 30 s download that failed (sha mismatch), the Amiga's Fetch failed at choice + 60 s, the
    // person choosing again at + 62 s, the gap never seen: fetched at the first watch from + 65 s (first seen + 60),
    // not held to the fetch's end + 65 s
    memset(&g, 0, sizeof g);
    CHECK(rom_fetch_due(&g, b, 5000, &w));       // chosen at 0, first seen at 5 s
    rom_fetch_tried(&g, w, 35000);               // the download failed at 35 s
    CHECK(!rom_fetch_due(&g, b, 60000, &w));
    CHECK(rom_fetch_due(&g, b, 65000, &w) && w.crc == crc);

    // the want gone (Fetch failed on the Amiga, Esc) and back: at once
    memset(&g, 0, sizeof g);
    CHECK(rom_fetch_due(&g, look(), 100000, &w));
    rom_fetch_tried(&g, w, 100500);
    F[0].hello.want_crc = F[0].hello.want_size = 0;
    CHECK(!rom_fetch_due(&g, look(), 101000, &w));
    F[0].hello.want_crc = crc;
    F[0].hello.want_size = K512;
    CHECK(rom_fetch_due(&g, look(), 102000, &w) && w.crc == crc);
    rom_fetch_tried(&g, w, 103000);
    CHECK(!rom_fetch_due(&g, look(), 104000, &w));
    // another want: at once
    F[0].hello.want_crc = crc ^ 1;
    CHECK(rom_fetch_due(&g, look(), 105000, &w) && w.crc == (crc ^ 1));
    // an old adapter: never
    fetch_board(sha);
    memset(&g, 0, sizeof g);
    F[0].hello.proto = LINK_PROTO_ONCE;
    CHECK(!rom_fetch_due(&g, look(), 1000, &w));
}


// --- proto 5: HELLO's want kinds, the ROM: folder's pages ---

// A proto 5 HELLO with the given bytes after the fw string's NUL.
static size_t hello5(uint8_t *b, const uint8_t *want, size_t wn) {
    memset(b, 0, 96);
    b[0] = 5; b[2] = 1; b[5] = 6;
    const char *fw = "romserve Nov 28 2026 17:00:00";
    size_t n = 26;
    memcpy(b + n, fw, strlen(fw)); n += strlen(fw);
    b[n++] = 0;
    memcpy(b + n, want, wn);
    return n + wn;
}

static void test_hello_parse_v5(void) {
    uint8_t b[96], w[16];
    link_hello_t h;
    // kind 0: one byte, no want
    w[0] = 0;
    CHECK(link_parse_hello(b, hello5(b, w, 1), &h) && h.proto == 5 && !h.want_page && h.want_size == 0);
    CHECK_STR(h.fw, "romserve Nov 28 2026 17:00:00");
    // kind 1: a fetch, 9 bytes
    w[0] = 1; put_le32(w + 1, 0xdeadbeef); put_le32(w + 5, K512);
    CHECK(link_parse_hello(b, hello5(b, w, 9), &h) && h.want_crc == 0xdeadbeef && h.want_size == K512 && !h.want_page);
    // kind 2: a page, 6 bytes
    w[0] = 2; put_le32(w + 1, 40); w[5] = 20;
    CHECK(link_parse_hello(b, hello5(b, w, 6), &h) && h.want_page && h.want_offset == 40 && h.want_limit == 20);
    CHECK(h.want_size == 0 && h.want_crc == 0);
    // wrong lengths for each kind: no want
    w[0] = 0;
    CHECK(link_parse_hello(b, hello5(b, w, 2), &h) && !h.want_page && h.want_size == 0);
    w[0] = 1; put_le32(w + 1, 0xdeadbeef); put_le32(w + 5, K512); w[9] = 0;
    CHECK(link_parse_hello(b, hello5(b, w, 8), &h) && !h.want_page && h.want_size == 0 && h.want_crc == 0);
    CHECK(link_parse_hello(b, hello5(b, w, 10), &h) && !h.want_page && h.want_size == 0 && h.want_crc == 0);
    w[0] = 2; put_le32(w + 1, 40); w[5] = 20; w[6] = 0;
    CHECK(link_parse_hello(b, hello5(b, w, 5), &h) && !h.want_page && h.want_size == 0);
    CHECK(link_parse_hello(b, hello5(b, w, 7), &h) && !h.want_page && h.want_size == 0);
    CHECK(link_parse_hello(b, hello5(b, w, 9), &h) && !h.want_page && h.want_size == 0);   // kind 2 in kind 1's length
    w[0] = 1;
    CHECK(link_parse_hello(b, hello5(b, w, 6), &h) && !h.want_page && h.want_size == 0);   // kind 1 in kind 2's length
    // an unknown kind: no want
    w[0] = 3;
    CHECK(link_parse_hello(b, hello5(b, w, 9), &h) && !h.want_page && h.want_size == 0);
    CHECK(link_parse_hello(b, hello5(b, w, 6), &h) && !h.want_page && h.want_size == 0);
    // the proto 4 layout (8 bytes: crc, size) from a proto 5 adapter: no want, never read as a fetch
    put_le32(w, 0xdeadbeef); put_le32(w + 4, K512);
    CHECK(link_parse_hello(b, hello5(b, w, 8), &h) && !h.want_page && h.want_size == 0 && h.want_crc == 0);
    // nothing after the NUL (a clipped answer): no want, still a HELLO
    CHECK(link_parse_hello(b, hello5(b, w, 0), &h) && !h.want_page && h.want_size == 0);
    // proto 4 still reads its 8 bytes as the fetch, and a kind-2 shaped 6 bytes as nothing
    size_t n = hello5(b, w, 8);
    b[0] = 4;
    CHECK(link_parse_hello(b, n, &h) && h.want_crc == 0xdeadbeef && h.want_size == K512 && !h.want_page);
    w[0] = 2; put_le32(w + 1, 40); w[5] = 20;
    n = hello5(b, w, 6);
    b[0] = 4;
    CHECK(link_parse_hello(b, n, &h) && !h.want_page && h.want_size == 0);
}

static void test_lib_parse(void) {
    static rom_lib_page_t pg;
    // UTF-8 to Latin-1: é (C3 A9), ß, a \u escape; € and an emoji (beyond Latin-1) as '?', one per character
    CHECK(rom_lib_parse("{\"total\":2,\"items\":[{\"c\":\"DEADBEEF\",\"s\":524288,\"n\":\"Caf\xc3\xa9 \xc3\x9f \\u00e9\"},"
                        "{\"c\":\"0000abcd\",\"s\":262144,\"n\":\"5\xe2\x82\xac \xf0\x9f\x98\x80 \\ud83d\\ude00 a\\nb\"}]}",
                        20, &pg));
    CHECK(pg.total == 2 && pg.n == 2);
    CHECK(pg.e[0].crc == 0xdeadbeef && pg.e[0].size == K512);
    CHECK(pg.e[0].len == 8 && !memcmp(pg.e[0].name, "Caf\xe9 \xdf \xe9", 8));
    CHECK(pg.e[1].crc == 0xabcd && pg.e[1].size == K256);
    CHECK(pg.e[1].len == 10 && !memcmp(pg.e[1].name, "5? ? ? a?b", 10));
    // a name over 32 bytes: cut there (Latin-1 bytes, not UTF-8 ones)
    CHECK(rom_lib_parse("{\"total\":1,\"items\":[{\"c\":\"00000001\",\"s\":524288,"
                        "\"n\":\"\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9"
                        "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9"
                        "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9"
                        "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9XYZ\"}]}", 20, &pg));
    CHECK(pg.n == 1 && pg.e[0].len == 32);
    for (int i = 0; i < 32; i++) CHECK((uint8_t)pg.e[0].name[i] == 0xe9);
    // empty: total 0
    CHECK(rom_lib_parse("{\"total\":0,\"items\":[]}", 20, &pg) && pg.total == 0 && pg.n == 0);
    CHECK(rom_lib_parse(" { \"items\" : [ ] , \"total\" : 7 } ", 20, &pg) && pg.total == 7 && pg.n == 0);
    // more items than the limit: the first ones
    CHECK(rom_lib_parse("{\"total\":9,\"items\":[{\"c\":\"00000001\",\"s\":1,\"n\":\"a\"},{\"c\":\"00000002\",\"s\":2,"
                        "\"n\":\"b\"},{\"c\":\"00000003\",\"s\":3,\"n\":\"c\"}]}", 2, &pg));
    CHECK(pg.n == 2 && pg.e[0].crc == 1 && pg.e[1].crc == 2 && pg.e[1].name[0] == 'b');
    // a key-shaped name never read as a key; item keys never read as the top's
    CHECK(rom_lib_parse("{\"items\":[{\"n\":\"total\",\"c\":\"00000001\",\"s\":1}],\"total\":3}", 20, &pg) &&
          pg.total == 3 && pg.n == 1 && pg.e[0].len == 5);
    // other members of an item, nested objects and arrays too (with braces in their strings): skipped
    CHECK(rom_lib_parse("{\"total\":2,\"items\":[{\"c\":\"00000001\",\"x\":{\"n\":\"no\",\"y\":[1,{\"z\":\"}]\"}]},"
                        "\"s\":1,\"tags\":[\"a\",\"b\"],\"n\":\"yes\"},{\"c\":\"00000002\",\"s\":2,\"n\":\"two\",\"m\":null}]}",
                        20, &pg));
    CHECK(pg.n == 2 && pg.e[0].crc == 1 && pg.e[0].len == 3 && !memcmp(pg.e[0].name, "yes", 3) && pg.e[1].crc == 2);
    CHECK(!rom_lib_parse("{\"total\":1,\"items\":[{\"c\":\"00000001\",\"s\":1,\"n\":\"a\",\"x\":{\"y\":1}]}", 20, &pg));
    // refused: no total, no items, a crc that isn't 8 hex digits, no size, no name, a fractional size, not an array
    CHECK(!rom_lib_parse("{\"items\":[]}", 20, &pg));
    CHECK(!rom_lib_parse("{\"total\":0}", 20, &pg));
    CHECK(!rom_lib_parse("{\"total\":1,\"items\":[{\"c\":\"0000001\",\"s\":1,\"n\":\"a\"}]}", 20, &pg));
    CHECK(!rom_lib_parse("{\"total\":1,\"items\":[{\"c\":\"0000000g\",\"s\":1,\"n\":\"a\"}]}", 20, &pg));
    CHECK(!rom_lib_parse("{\"total\":1,\"items\":[{\"c\":\"00000001\",\"n\":\"a\"}]}", 20, &pg));
    CHECK(!rom_lib_parse("{\"total\":1,\"items\":[{\"c\":\"00000001\",\"s\":1}]}", 20, &pg));
    CHECK(!rom_lib_parse("{\"total\":1,\"items\":[{\"c\":\"00000001\",\"s\":1.5,\"n\":\"a\"}]}", 20, &pg));
    CHECK(!rom_lib_parse("{\"total\":1,\"items\":{}}", 20, &pg));
    CHECK(!rom_lib_parse("{\"total\":1,\"items\":[{\"c\":\"00000001\",\"s\":1,\"n\":\"a\"}", 20, &pg));
    CHECK(!rom_lib_parse("{\"total\":1,\"items\":[{\"c\":\"00000001\",\"s\":1,\"n\":\"a}]}", 20, &pg));
    CHECK(!rom_lib_parse("", 20, &pg));
}

// A 16-bit board, its one adapter of proto 5 on port A, its menu's folder wanting entries from offset.
static void page_board(uint32_t offset, uint8_t limit) {
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    F[0].hello.proto = LINK_PROTO_PAGE;
    F[0].hello.phase = LINK_PHASE_MENU;
    put_image(LINK_PORT_A, K256, 1);
    F[0].hello.want_page = true;
    F[0].hello.want_offset = offset;
    F[0].hello.want_limit = limit;
}

static void test_page_wanted(void) {
    rom_page_want_t w;
    page_board(20, 20);
    CHECK(rom_page_wanted(look(), &w) && w.port == 0 && w.offset == 20 && w.limit == 20);
    // no want, a fetch want: no page
    F[0].hello.want_page = false;
    CHECK(!rom_page_wanted(look(), &w));
    F[0].hello.want_crc = 1; F[0].hello.want_size = K512;
    CHECK(!rom_page_wanted(look(), &w));
    // a limit of 0 (nothing would fit): none
    page_board(0, 0);
    CHECK(!rom_page_wanted(look(), &w));
    // a proto 4 adapter: never (its HELLO has no kinds; one set anyway is not read)
    page_board(0, 20);
    F[0].hello.proto = LINK_PROTO_WANT;
    CHECK(!rom_page_wanted(look(), &w));
    // a pair: never
    reset_all();
    adapter(LINK_PORT_A, 1, 4u << 20);
    adapter(LINK_PORT_B, 2, 4u << 20);
    for (int p = 0; p < 2; p++) {
        F[p].hello.proto = LINK_PROTO_PAGE;
        F[p].hello.want_page = true;
        F[p].hello.want_limit = 20;
    }
    CHECK(!rom_page_wanted(look(), &w));
    // port B alone
    reset_all();
    adapter(LINK_PORT_B, 0, 4u << 20);
    F[1].hello.proto = LINK_PROTO_PAGE;
    F[1].hello.want_page = true;
    F[1].hello.want_offset = 7;
    F[1].hello.want_limit = 5;
    CHECK(rom_page_wanted(look(), &w) && w.port == 1 && w.offset == 7 && w.limit == 5);
}

// A page want -> the server's page (offset and limit as asked) -> one LIB_PAGE, byte for byte as the adapter takes it.
static void test_page_run(void) {
    rom_page_want_t w;
    page_board(20, 20);
    s_lib_body = "{\"total\":22,\"items\":[{\"c\":\"1a2b3c4d\",\"s\":524288,\"n\":\"Kickstart 3.1 A1200\"},"
                 "{\"c\":\"00c0ffee\",\"s\":262144,\"n\":\"Diagn\xc3\xb6stic\"}]}";
    CHECK(rom_page_wanted(look(), &w));
    CHECK(rom_page_run(w, &env) == NULL);
    CHECK(s_lib_gets == 1 && s_lib_offset == 20 && s_lib_limit == 20);
    CHECK(F[0].lib_pages == 1 && F[0].lib_answer == LINK_OK);
    static const uint8_t want[] = {
        0x0C, 22, 0, 0, 0, 20, 0, 0, 0, 2,
        0x4d, 0x3c, 0x2b, 0x1a, 0x00, 0x00, 0x08, 0x00, 19,
        'K', 'i', 'c', 'k', 's', 't', 'a', 'r', 't', ' ', '3', '.', '1', ' ', 'A', '1', '2', '0', '0',
        0xee, 0xff, 0xc0, 0x00, 0x00, 0x00, 0x04, 0x00, 10,
        'D', 'i', 'a', 'g', 'n', 0xf6, 's', 't', 'i', 'c',
    };
    CHECK(F[0].lib_len == sizeof want && !memcmp(F[0].lib_frame, want, sizeof want));
    CHECK(!rom_page_wanted(look(), &w));   // taken: the menu wants nothing more for now
    CHECK(F[0].uploads == 0 && F[0].fetch_calls == 0 && F[0].restarts == 0);

    // a smaller limit (the adapter's cache nearly full): the server asked for that many, no more sent
    page_board(40, 3);
    s_lib_body = "{\"total\":50,\"items\":[{\"c\":\"00000001\",\"s\":524288,\"n\":\"a\"},{\"c\":\"00000002\",\"s\":524288,"
                 "\"n\":\"b\"},{\"c\":\"00000003\",\"s\":524288,\"n\":\"c\"},{\"c\":\"00000004\",\"s\":524288,\"n\":\"d\"}]}";
    CHECK(rom_page_wanted(look(), &w) && rom_page_run(w, &env) == NULL);
    CHECK(s_lib_limit == 3 && F[0].lib_answer == LINK_OK && F[0].lib_frame[9] == 3);
    // a limit over the server's 20: asked for 20
    page_board(0, 200);
    s_lib_body = "{\"total\":0,\"items\":[]}";
    CHECK(rom_page_wanted(look(), &w) && rom_page_run(w, &env) == NULL && s_lib_limit == LINK_LIB_PAGE_MAX);

    // a full page of the longest names: one frame, the adapter takes it
    page_board(0, 20);
    static char big[6144];
    int o = snprintf(big, sizeof big, "{\"total\":100,\"items\":[");
    for (int i = 0; i < 20; i++) {
        o += snprintf(big + o, sizeof big - (size_t)o, "%s{\"c\":\"%08x\",\"s\":524288,\"n\":\"", i ? "," : "", i);
        for (int k = 0; k < 32; k++) o += snprintf(big + o, sizeof big - (size_t)o, "\\u00e9");
        o += snprintf(big + o, sizeof big - (size_t)o, "\"}");
    }
    snprintf(big + o, sizeof big - (size_t)o, "]}");
    s_lib_body = big;
    CHECK(rom_page_wanted(look(), &w) && rom_page_run(w, &env) == NULL);
    CHECK(F[0].lib_answer == LINK_OK && F[0].lib_len == 10 + 20 * (9 + 32));
}

static void test_page_empty_and_errors(void) {
    rom_page_want_t w;
    // an empty library (total 0): an empty LIB_PAGE, so the folder shows it's empty
    page_board(0, 20);
    s_lib_body = "{\"total\":0,\"items\":[]}";
    CHECK(rom_page_wanted(look(), &w) && rom_page_run(w, &env) == NULL);
    static const uint8_t empty[] = {0x0C, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(F[0].lib_len == sizeof empty && !memcmp(F[0].lib_frame, empty, sizeof empty) && F[0].lib_answer == LINK_OK);
    // the library ends (n 0 with offset < total: entries were removed meanwhile)
    page_board(40, 20);
    s_lib_body = "{\"total\":45,\"items\":[]}";
    CHECK(rom_page_wanted(look(), &w) && rom_page_run(w, &env) == NULL && F[0].lib_frame[9] == 0);
    // a server error (HTTP 500, a network failure): nothing sent
    page_board(0, 20);
    s_lib_body = NULL;
    const char *err;
    CHECK(rom_page_wanted(look(), &w));
    err = rom_page_run(w, &env);
    CHECK(err && !strcmp(err, "download failed") && s_lib_gets == 1 && F[0].lib_pages == 0);
    // a page that doesn't parse: nothing sent
    page_board(0, 20);
    s_lib_body = "{\"total\":1,\"items\":[{\"c\":\"xyz\",\"s\":1,\"n\":\"a\"}]}";
    CHECK(rom_page_wanted(look(), &w));
    err = rom_page_run(w, &env);
    CHECK(err && !strcmp(err, "the server's page doesn't parse") && F[0].lib_pages == 0);
    // no library hook: nothing asked
    page_board(0, 20);
    rom_job_env_t e = env;
    e.library = NULL;
    CHECK(rom_page_wanted(look(), &w));
    err = rom_page_run(w, &e);
    CHECK(err && s_lib_gets == 0 && F[0].lib_pages == 0);
    // gone before the request (Back on the Amiga): not asked
    page_board(0, 20);
    s_lib_body = "{\"total\":0,\"items\":[]}";
    CHECK(rom_page_wanted(look(), &w));
    F[0].hello.want_page = false;
    err = rom_page_run(w, &env);
    CHECK(err && !strcmp(err, "the boot menu no longer wants it") && s_lib_gets == 0 && F[0].lib_pages == 0);
    // another offset by the time of the fresh look: not asked (the next want is answered on its own)
    page_board(0, 20);
    CHECK(rom_page_wanted(look(), &w));
    F[0].hello.want_offset = 20;
    err = rom_page_run(w, &env);
    CHECK(err && !strcmp(err, "the boot menu no longer wants it") && s_lib_gets == 0);
    // changed during the request: the adapter refuses the page (BUSY), nothing changes there
    page_board(0, 20);
    s_lib_body = "{\"total\":30,\"items\":[{\"c\":\"00000001\",\"s\":524288,\"n\":\"a\"}]}";
    s_lib_move_want_port = 0;
    CHECK(rom_page_wanted(look(), &w));
    err = rom_page_run(w, &env);
    CHECK(err && !strcmp(err, "the boot menu no longer wants it") && F[0].lib_pages == 1 && F[0].lib_answer == LINK_E_BUSY);
    CHECK(F[0].hello.want_page && F[0].hello.want_offset == 20);
    // the adapter unreachable at the fresh look
    page_board(0, 20);
    CHECK(rom_page_wanted(look(), &w));
    F[0].hello_st = LINK_E_TIMEOUT;
    err = rom_page_run(w, &env);
    CHECK(err && !strcmp(err, "no answer") && s_lib_gets == 0);
}

// The page gate: one request per want; taken -> the same want again goes at once; failed -> waits while it stands
// (gone and back, another offset, or ROM_FETCH_AGAIN_MS: at once).
static void test_page_gate(void) {
    rom_fetch_gate_t g;
    memset(&g, 0, sizeof g);
    rom_page_want_t w;
    page_board(0, 20);
    CHECK(rom_page_due(&g, look(), 1000, &w) && w.offset == 0);
    rom_page_tried(&g, w, true, 1200);
    CHECK(rom_page_due(&g, look(), 1300, &w) && w.offset == 0);   // asked again (folder entered again): at once
    // failed (a Wi-Fi blip): tried again ROM_PAGE_RETRY_MS after each failure, ROM_PAGE_RETRIES times, while it stands
    uint32_t t = 1400;
    rom_page_tried(&g, w, false, t);
    for (int i = 0; i < ROM_PAGE_RETRIES; i++) {
        CHECK(!rom_page_due(&g, look(), t + ROM_PAGE_RETRY_MS - 1, &w));
        CHECK(rom_page_due(&g, look(), t + ROM_PAGE_RETRY_MS, &w) && w.offset == 0);
        t += ROM_PAGE_RETRY_MS + 300;
        rom_page_tried(&g, w, false, t);
    }
    // then the fetch's rule: not again while it stands, until the adapter's 60 s are over (from the first sighting)
    CHECK(!rom_page_due(&g, look(), t + ROM_PAGE_RETRY_MS, &w));
    CHECK(!rom_page_due(&g, look(), 1300 + ROM_FETCH_AGAIN_MS - 1, &w));
    CHECK(rom_page_due(&g, look(), 1300 + ROM_FETCH_AGAIN_MS, &w));   // the adapter's timeout has passed: a retry
    rom_page_tried(&g, w, false, 1300 + ROM_FETCH_AGAIN_MS + 100);
    CHECK(!rom_page_due(&g, look(), 1300 + ROM_FETCH_AGAIN_MS + 1000, &w));
    CHECK(rom_page_due(&g, look(), 1300 + ROM_FETCH_AGAIN_MS + 100 + ROM_PAGE_RETRY_MS, &w));   // quick retries anew
    // a quick retry that works: forgotten, the next failure starts its own retries
    rom_page_tried(&g, w, true, 1300 + ROM_FETCH_AGAIN_MS + 3000);
    CHECK(rom_page_due(&g, look(), 1300 + ROM_FETCH_AGAIN_MS + 3001, &w));
    rom_page_tried(&g, w, false, 70000);
    CHECK(rom_page_due(&g, look(), 70000 + ROM_PAGE_RETRY_MS, &w));
    rom_page_tried(&g, w, false, 80000);
    // a fetch gate never quick-retries (a 512 KB download): its 60 s rule as before
    rom_fetch_gate_t fg0;
    memset(&fg0, 0, sizeof fg0);
    char sha0[65];
    uint32_t crc0 = fetch_board(sha0);
    link_ref_t r0;
    CHECK(rom_fetch_due(&fg0, look(), 1000, &r0) && r0.crc == crc0);
    rom_fetch_tried(&fg0, r0, 1500);
    CHECK(!rom_fetch_due(&fg0, look(), 1500 + ROM_PAGE_RETRY_MS, &r0));
    CHECK(!rom_fetch_due(&fg0, look(), 1000 + ROM_FETCH_AGAIN_MS - 1, &r0));
    page_board(0, 20);
    // another offset: at once
    F[0].hello.want_offset = 20;
    CHECK(rom_page_due(&g, look(), 100000, &w) && w.offset == 20);
    rom_page_tried(&g, w, false, 100100);
    // gone (Couldn't load) and back (Return retries): at once
    F[0].hello.want_page = false;
    CHECK(!rom_page_due(&g, look(), 101000, &w));
    F[0].hello.want_page = true;
    CHECK(rom_page_due(&g, look(), 102000, &w) && w.offset == 20);
    // the fetch gate is apart: a page want never starts a fetch, nor a fetch want a page
    rom_fetch_gate_t fg;
    memset(&fg, 0, sizeof fg);
    link_ref_t r;
    CHECK(!rom_fetch_due(&fg, look(), 103000, &r));
    F[0].hello.want_page = false;
    F[0].hello.want_crc = 1; F[0].hello.want_size = K512;
    CHECK(!rom_page_due(&g, look(), 104000, &w));
}

// Proto 5's kind-1 want is the fetch of proto 4: the same download, checks and once upload.
static void test_fetch_proto5(void) {
    char sha[65];
    uint32_t crc = fetch_board(sha);
    F[0].hello.proto = LINK_PROTO_PAGE;
    link_ref_t w;
    CHECK(rom_fetch_wanted(look(), &w) && w.crc == crc && w.size == K512);
    CHECK(rom_fetch_run(w, &env) == NULL);
    CHECK(F[0].fetch_calls == 1 && F[0].list.count == 2 && F[0].list.img[1].once && F[0].lib_pages == 0);
    rom_page_want_t pw;
    CHECK(!rom_page_wanted(look(), &pw));
}

// ---------------------------------------------------------------------------------------------------------------
// The run, a step at a time (rom_jobs.h "the run"): what each step needs and does, its waits as timers.

typedef struct {
    int steps, local, net, waits;
    int max_exchanges;   // the most link exchanges one step made
    int net_exchanges;   // link exchanges in a step that needed the network (none)
    int seq_in_net;      // network steps taken with the link held
    rom_need_t first;
} steps_t;

// Steps the run to its end as a caller's loop does: a step when due, the fake clock moved to a wait's end otherwise.
static steps_t step_all(void) {
    steps_t t;
    memset(&t, 0, sizeof t);
    t.first = rom_run_need(NULL);
    for (int guard = 0; rom_run_active() && guard < 200000; guard++) {
        uint32_t at = 0;
        rom_need_t need = rom_run_need(&at);
        if (need == ROM_NEED_WAIT && (int32_t)(at - s_clock) > 0) {
            t.waits++;
            CHECK(rom_run_step(&env) == ROM_NEED_WAIT);   // not due: nothing done
            s_clock = at;
            continue;
        }
        int x0 = s_exchanges, parts0 = s_parts;
        rom_run_step(&env);
        int x = s_exchanges - x0;
        t.steps++;
        if (x > t.max_exchanges) t.max_exchanges = x;
        if (need == ROM_NEED_NET) {
            t.net++;
            t.net_exchanges += x;
            if (s_seq) t.seq_in_net++;
        } else {
            t.local++;
            CHECK(s_parts == parts0);   // a step on the link never asks the network
        }
    }
    return t;
}

// One step as a caller's loop takes it: a wait's end awaited (the fake clock moved) first.
static void step1(void) {
    uint32_t at = 0;
    if (rom_run_need(&at) == ROM_NEED_WAIT && (int32_t)(at - s_clock) > 0) s_clock = at;
    rom_run_step(&env);
}

static rc_job_t s_sj;
static void start_job(int seq, const char *kind, const char *a) {
    memset(&s_sj, 0, sizeof s_sj);
    s_sj.seq = seq;
    snprintf(s_sj.kind, sizeof s_sj.kind, "%s", kind);
    snprintf(s_sj.args, sizeof s_sj.args, "%s", a);
    rom_job_start(&s_sj, &env);
}

// add, stepped: a look (one exchange a step), the download in ROM_PART_BYTES slices (network steps, the link not held),
// the hashing in slices, a look under the hold, the upload a frame a step, the index's LIST. Nothing on the link inside
// a network step, nothing on the network inside a link step, at most one exchange a step.
static void test_run_add_steps(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    char sha[65];
    uint32_t crc = serve(K512, 9, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    int x0 = s_exchanges;
    start_job(80, "add", args);
    CHECK(rom_run_active() && !rom_run_is_fetch() && s_exchanges == x0 && s_parts == 0);   // nothing yet
    steps_t t = step_all();
    rc_job_result_t r = rom_run_job_result();
    CHECK(r.ok && r.seq == 80 && r.index == 0 && F[0].list.count == 1 && F[0].list.img[0].crc32 == crc);
    CHECK(t.first == ROM_NEED_LOCAL);
    uint32_t parts = (WROM_HEADER + K512 + ROM_PART_BYTES - 1) / ROM_PART_BYTES;
    CHECK(t.net == (int)parts && s_parts == (int)parts && s_part_max == ROM_PART_BYTES);
    CHECK(t.net_exchanges == 0 && t.seq_in_net == 0);
    CHECK(t.max_exchanges == 1);
    // look (3: A's HELLO, A's LIST, B unpowered) + hash (16) + look (3) + BEGIN + 512 DATA + END + the step past the last
    // port + LIST
    CHECK(t.local == 3 + (int)(K512 / ROM_HASH_SLICE) + 3 + 1 + (int)(K512 / LINK_UPLOAD_BLOCK) + 1 + 1 + 1);
    CHECK(t.waits == 0 && s_seq == 0);
    CHECK(memcmp(F[0].bytes[0], s_wrom + WROM_HEADER, K512) == 0);
    // a server from before the slices: the whole container in the first answer, taken whole
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    serve(K512, 9, sha);
    s_whole = true;
    start_job(81, "add", args);
    t = step_all();
    CHECK(rom_run_job_result().ok && s_parts == 1 && t.net == 1 && F[0].list.count == 1);
    // ... and a wrong container from it: refused as before
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    serve(K256, 9, sha);
    s_whole = true;
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    CHECK_STR(run(82, "add", args).error, "bad image");
    // the server fails half-way: "download failed", nothing written
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    serve(K512, 9, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    start_job(83, "add", args);
    for (int i = 0; i < 6; i++) step1();   // the look and four slices
    s_download_ok = false;
    step_all();
    CHECK_STR(rom_run_job_result().error, "download failed");
    CHECK(F[0].uploads == 0 && s_seq == 0);
    // a container shorter than its size (the server's slice cut at its end): "bad image" at the header, no more asked
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    serve(K256, 9, sha);   // header says 256 KB
    s_wrom_len = 40000;    // and the body ends early
    start_job(84, "add", args);
    step_all();
    CHECK_STR(rom_run_job_result().error, "bad image");
    CHECK(s_parts == 1);
}

// The banner or the boot menu answering BUSY: waited out by timers (one try a second, the run's caller free between),
// the link held throughout; LINK_BUSY_WAIT_MS at a command that starts something, LINK_BUSY_UPLOAD_MS inside an upload.
static void test_run_menu_waits(void) {
    // WRITE_BEGIN meets the menu for 4 s: four tries a second apart, then the upload
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    char sha[65];
    serve(K512, 9, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    start_job(90, "add", args);
    // up to the look under the hold
    while (rom_run_active() && F[0].uploads == 0) {
        if (rom_run_need(NULL) == ROM_NEED_LOCAL && s_parts == (int)((WROM_HEADER + K512 + ROM_PART_BYTES - 1) / ROM_PART_BYTES) &&
            !s_busy_menu[0]) {
            s_busy_menu[0] = true;
            F[0].hello.phase = 4;   // the banner
            s_busy_until[0] = s_clock + 4000;
        }
        step1();
    }
    steps_t t = step_all();
    CHECK(rom_run_job_result().ok && F[0].list.count == 1);
    CHECK(s_busy_answers == 4 && t.max_exchanges <= 1 && F[0].uploads == 1);   // (the tries were before the loop's end)   // (a try and its HELLO)
    // the menu opens mid-upload and stays 2 minutes: the same frame tried each second, nothing lost
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    serve(K512, 9, sha);
    start_job(91, "add", args);
    while (rom_run_active() && s_up_pos[0] < 100 * LINK_UPLOAD_BLOCK) step1();
    s_busy_menu[0] = true;
    F[0].hello.phase = 6;
    s_busy_until[0] = s_clock + 120000;
    uint32_t t0 = s_clock;
    t = step_all();
    CHECK(rom_run_job_result().ok && F[0].list.count == 1 && memcmp(F[0].bytes[0], s_wrom + WROM_HEADER, K512) == 0);
    CHECK(t.waits == 120 && s_clock - t0 >= 120000 && t.max_exchanges <= 2);
    // ... and one that stays past LINK_BUSY_UPLOAD_MS: given up there, "busy: ... boot menu"
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    serve(K512, 9, sha);
    start_job(92, "add", args);
    while (rom_run_active() && s_up_pos[0] < 3 * LINK_UPLOAD_BLOCK) step1();
    s_busy_menu[0] = true;
    F[0].hello.phase = 6;
    s_busy_until[0] = s_clock + 10000000;
    t0 = s_clock;
    step_all();
    CHECK_STR(rom_run_job_result().error, "busy: the Amiga is in the boot menu or ROM switch");
    CHECK(s_clock - t0 >= LINK_BUSY_UPLOAD_MS && s_clock - t0 < LINK_BUSY_UPLOAD_MS + 5000 && s_seq == 0);
    // DELETE meets it past LINK_BUSY_WAIT_MS: the remove fails "busy", the link let go
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    uint32_t c = put_image(LINK_PORT_A, K256, 3);
    s_busy_menu[0] = true;
    F[0].hello.phase = 6;
    s_busy_until[0] = s_clock + 60000;
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":262144}", c);
    t0 = s_clock;
    start_job(93, "remove", args);
    step_all();
    CHECK_STR(rom_run_job_result().error, "busy: the Amiga is in the boot menu or ROM switch");
    CHECK(s_clock - t0 >= LINK_BUSY_WAIT_MS && s_clock - t0 < LINK_BUSY_WAIT_MS + 2000 && F[0].list.count == 1);
    // ... closing within it: done
    s_busy_until[0] = s_clock + 3000;
    start_job(94, "remove", args);
    step_all();
    CHECK(rom_run_job_result().ok && F[0].list.count == 0);
    // MENU_SET pieces and RESTART the same way
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    c = put_image(LINK_PORT_A, K256, 3);
    s_busy_menu[0] = true;
    F[0].hello.phase = 6;
    s_busy_until[0] = s_clock + 2500;
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":262144}", c);
    start_job(95, "restart", args);
    t = step_all();
    CHECK(rom_run_job_result().ok && F[0].restarts == 1 && t.waits == 3);
}

// A romnet session (everything BUSY for a few ms, HELLO too) met mid-upload: tried again in a moment, uncounted.
static void test_run_session_busy(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    char sha[65];
    serve(K512, 9, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    start_job(100, "add", args);
    while (rom_run_active() && s_up_pos[0] < 10 * LINK_UPLOAD_BLOCK) step1();
    s_session = 40;   // 20 tries (each a frame and its HELLO): more than LINK_BUSY_TRIES, uncounted
    steps_t t = step_all();
    CHECK(rom_run_job_result().ok && F[0].list.count == 1 && t.waits >= 20);
    CHECK(memcmp(F[0].bytes[0], s_wrom + WROM_HEADER, K512) == 0);
}

// Abandoned (a re-pairing) mid-upload: the link let go, the run over, no result; the next one starts clean.
static void test_run_cancel(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    char sha[65];
    serve(K512, 9, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    start_job(110, "add", args);
    while (rom_run_active() && s_up_pos[0] < 50 * LINK_UPLOAD_BLOCK) step1();
    CHECK(s_seq == 1);
    rom_run_cancel(&env);
    CHECK(!rom_run_active() && s_seq == 0 && rom_run_need(NULL) == ROM_NEED_DONE);
    CHECK(F[0].list.count == 0);   // the adapter's open upload: dropped by the next WRITE_BEGIN
    rc_job_result_t r = run(111, "add", args);
    CHECK(r.ok && F[0].list.count == 1 && memcmp(F[0].bytes[0], s_wrom + WROM_HEADER, K512) == 0);
    // during the wait for the menu too
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    uint32_t c = put_image(LINK_PORT_A, K256, 3);
    s_busy_menu[0] = true;
    F[0].hello.phase = 6;
    s_busy_until[0] = s_clock + 60000;
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":262144}", c);
    start_job(112, "remove", args);
    for (int i = 0; i < 4; i++) step1();
    CHECK(rom_run_need(NULL) == ROM_NEED_WAIT && s_seq == 1);
    rom_run_cancel(&env);
    CHECK(s_seq == 0 && !rom_run_active());
    // the fwadapter job: its own run given up too
    reset_all();
    env.fw_begin = fake_fw_begin;
    env.fw_step = fake_fw_step;
    env.fw_cancel = fake_fw_cancel;
    s_fwa_steps_left = 5;
    s_fwa_cancels = 0;
    start_job(113, "fwadapter", "{}");
    step1();
    CHECK(rom_run_active() && rom_run_need(NULL) == ROM_NEED_WAIT);
    rom_run_cancel(&env);
    CHECK(s_fwa_cancels == 1 && !rom_run_active());
    env.fw_begin = NULL;
    env.fw_step = NULL;
    env.fw_cancel = NULL;
}

// The copy back (fetch): READ a step each, the CRC-32 as they come; the POST a network step, the link let go first.
// The boot job and the menu's fetch: their frames a step each too.
static void test_run_other_steps(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    uint32_t c = put_image(LINK_PORT_A, K256, 5);
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":262144}", c);
    start_job(120, "fetch", args);
    steps_t t = step_all();
    CHECK(rom_run_job_result().ok && s_uploads == 1 && t.net == 1 && t.seq_in_net == 0 && t.max_exchanges == 1);
    CHECK(t.local == 3 + (int)(K256 / LINK_READ_MAX));   // the look (A: HELLO, LIST; B unpowered), a READ each
    // the menu's fetch: download slices, then the once upload a frame a step (no waits)
    char sha[65];
    uint32_t crc = fetch_board(sha);
    rom_fetch_start((link_ref_t){crc, K512}, &env);
    CHECK(rom_run_is_fetch());
    t = step_all();
    CHECK(rom_run_fetch_result() == NULL && F[0].list.count == 2 && t.waits == 0 && t.max_exchanges == 1);
    CHECK(t.net == (int)((WROM_HEADER + K512 + ROM_PART_BYTES - 1) / ROM_PART_BYTES) && t.seq_in_net == 0 && s_seq == 0);
    // a sha that changes between slices (the library replaced under the download): refused
    crc = fetch_board(sha);
    rom_fetch_start((link_ref_t){crc, K512}, &env);
    while (rom_run_active() && s_parts < 3) step1();
    s_ref_sha[3] = s_ref_sha[3] == 'a' ? 'b' : 'a';
    step_all();
    CHECK_STR(rom_run_fetch_result(), "bad image");
    CHECK(F[0].frames == 0 && s_seq == 0);
}

// Every exchange's answer slow to come (link_x_*: LINK_E_PENDING three times first, as an adapter answering after the
// spin): the run ends exactly as before, each step at most one exchange, a step that found its answer not in yet having
// done nothing else (no exchange, no request); the frame resent never (it went out once); a BUSY's HELLO slow too.
static void test_run_link_pending(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    char sha[65];
    uint32_t crc = serve(K512, 9, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    s_x_pend = 1 << 20;
    s_x_pend_each = 3;
    start_job(130, "add", args);
    steps_t t = step_all();
    rc_job_result_t r = rom_run_job_result();
    CHECK(r.ok && r.index == 0 && F[0].list.count == 1 && F[0].list.img[0].crc32 == crc && s_seq == 0);
    CHECK(memcmp(F[0].bytes[0], s_wrom + WROM_HEADER, K512) == 0);
    CHECK(t.max_exchanges == 1 && t.net_exchanges == 0 && s_x_busy_calls > 0 && s_x_pendings >= 3 * 516);
    CHECK(F[0].uploads == 1 && s_frames_on[0] > 0);   // one WRITE_BEGIN (a DATA twice would be "out of order")
    // a romnet session mid-upload, its HELLOs slow as well: waited out, the upload whole
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    serve(K512, 9, sha);
    s_x_pend = 1 << 20;
    s_x_pend_each = 2;
    start_job(131, "add", args);
    while (rom_run_active() && s_up_pos[0] < 10 * LINK_UPLOAD_BLOCK) step1();
    s_session = 10;
    t = step_all();
    CHECK(rom_run_job_result().ok && F[0].list.count == 1 && memcmp(F[0].bytes[0], s_wrom + WROM_HEADER, K512) == 0);
    // remove, arrange, menu and a copy back the same way
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    uint32_t c = put_image(LINK_PORT_A, K256, 5);
    s_x_pend = 1 << 20;
    s_x_pend_each = 2;
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":262144}", c);
    start_job(132, "fetch", args);
    step_all();
    CHECK(rom_run_job_result().ok && s_uploads == 1);
    start_job(133, "remove", args);
    step_all();
    CHECK(rom_run_job_result().ok && F[0].list.count == 0 && F[0].deletes == 1);
    // cancelled with an answer not in: the exchange given up (x idle), the next run clean
    reset_all();
    adapter(LINK_PORT_A, 0, 4u << 20);
    serve(K512, 9, sha);
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", sha);
    s_x_pend = 1 << 20;
    s_x_pend_each = 5;
    start_job(134, "add", args);
    step1();
    CHECK(rom_run_link_busy());
    rom_run_cancel(&env);
    CHECK(!rom_run_active() && !rom_run_link_busy() && s_seq == 0);
    s_x_pend = 0;
    start_job(135, "add", args);
    step_all();
    CHECK(rom_run_job_result().ok && F[0].list.count == 1);
    // a page with its HELLO and LIB_PAGE slow: one request, the frame sent once, taken
    page_board(20, 20);
    s_lib_body = "{\"total\":22,\"items\":[{\"c\":\"1a2b3c4d\",\"s\":524288,\"n\":\"K\"}]}";
    rom_page_want_t w;
    CHECK(rom_page_wanted(look(), &w));
    s_x_pend = 1 << 20;
    s_x_pend_each = 3;
    int gets0 = s_lib_gets, steps = 0, nets = 0;
    rom_page_start(w, &env);
    while (rom_page_active() && steps < 100) {
        if (rom_page_need() == ROM_NEED_NET) nets++;
        rom_page_step(&env);
        steps++;
    }
    CHECK(rom_page_result() == NULL && s_lib_gets == gets0 + 1 && nets == 1 && F[0].lib_pages == 1);
    CHECK(steps == 4 + 1 + 4);   // the HELLO's three answers not in and its own; the request; the LIB_PAGE's
    s_x_pend = 0;
}

// The copy back in parts (env->upload_part): the container's SHA-256 a slice a step, then one 32 KB part a step at its
// offset, the link let go; a part the server failed is sent again at the next step (ROM_POST_TRIES), then "upload failed".
static uint8_t s_parts_buf[WROM_HEADER + K512];
static uint32_t s_parts_end;
static int s_part_calls, s_part_fail;   // s_part_fail: the next this-many part requests fail
static char s_part_sha[65];
static bool fake_upload_part(void *ctx, const uint8_t *part, uint32_t off, uint32_t len, uint32_t total, const char *sha) {
    s_part_calls++;
    CHECK(s_seq == 0 && len <= ROM_POST_PART && off + len <= total && total <= sizeof s_parts_buf);
    if (s_part_fail > 0) { s_part_fail--; return false; }
    CHECK(off == s_parts_end);   // in order, none twice once taken
    memcpy(s_parts_buf + off, part, len);
    s_parts_end = off + len;
    snprintf(s_part_sha, sizeof s_part_sha, "%s", sha);
    return true;
}
static void test_copy_back_in_parts(void) {
    reset_all();
    adapter(LINK_PORT_A, 0, 1u << 20);
    uint32_t c = put_image(LINK_PORT_A, K512, 3);
    rom_job_env_t e = env;
    e.upload_part = fake_upload_part;
    s_parts_end = 0;
    s_part_calls = 0;
    s_part_fail = 2;   // the first part fails twice: sent a third time
    snprintf(args, sizeof args, "{\"crc\":\"%08x\",\"size\":524288}", c);
    start_job(140, "fetch", args);
    int nets = 0, guard = 0;
    while (rom_run_active() && guard++ < 100000) { if (rom_run_need(NULL) == ROM_NEED_NET) nets++; rom_run_step(&e); }
    CHECK(rom_run_job_result().ok && s_uploads == 0);
    const uint32_t total = WROM_HEADER + K512, parts = (total + ROM_POST_PART - 1) / ROM_POST_PART;
    CHECK(s_parts_end == total && s_part_calls == (int)parts + 2 && nets == (int)parts + 2);
    CHECK(!memcmp(s_parts_buf + WROM_HEADER, F[0].bytes[0], K512) && le32(s_parts_buf) == WROM_MAGIC);
    sha256_t h;
    uint8_t d[32];
    char hex[65];
    sha256_init(&h);
    sha256_update(&h, s_parts_buf, total);
    sha256_final(&h, d);
    sha256_hex(d, hex);
    CHECK(!strcmp(hex, s_part_sha));   // the container's own SHA-256
    // a part that keeps failing: "upload failed" after ROM_POST_TRIES
    s_parts_end = 0;
    s_part_fail = 100;
    start_job(141, "fetch", args);
    guard = 0;
    while (rom_run_active() && guard++ < 100000) rom_run_step(&e);
    CHECK_STR(rom_run_job_result().error, "upload failed");
    CHECK(s_seq == 0);
    s_part_fail = 0;
}

int main(void) {
    test_parse();
    test_targets();
    test_words();
    test_list_find_and_index();
    test_add_16();
    test_add_checks();
    test_add_32();
    test_remove();
    test_arrange();
    test_restart();
    test_boot_parse();
    test_boot_absent();
    test_boot_present();
    test_boot_refused();
    test_boot_crc_arg();
    test_boot_room();
    test_fetch();
    test_bad_job();
    test_frames();
    test_menu_parse();
    test_menu_keys_and_triggers();
    test_menu_job_rejects_bad_json();
    test_menu_look();
    test_menu_blob_matches_adapter_parser();
    test_menu_job_targets();
    test_menu_job_errors();
    test_menu_frames();
    test_menu_worst_case();
    test_menu_library_flag();
    test_hello_parse();
    test_hello_parse_proto6();
    test_fwadapter_job();
    test_rescue_job();
    test_fetch_wanted();
    test_fetch_run();
    test_fetch_want_gone();
    test_fetch_refused();
    test_fetch_gate();
    test_hello_parse_v5();
    test_lib_parse();
    test_page_wanted();
    test_page_run();
    test_page_empty_and_errors();
    test_page_gate();
    test_fetch_proto5();
    test_run_add_steps();
    test_run_menu_waits();
    test_run_session_busy();
    test_run_cancel();
    test_run_other_steps();
    test_run_link_pending();
    test_copy_back_in_parts();
    reset_ports();
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("all passed\n");
    return 0;
}

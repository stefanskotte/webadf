/*
 * NetProbe: which of webadf's boards this Amiga has, for the network driver disk's Install (webadf#9: one disk for
 * both, and Install detects instead of asking where it can).
 *
 *   NetProbe ROMNET     0 if a wifirom answers in the Kickstart socket (or romnet.device is in use), else 5
 *   NetProbe PAULANET   0 if DF1 holds the PaulaNET: volume (a WiFi floppy board in Network mode serves it), else 5
 *
 * ROMNET knocks and unlocks as romnet.device does (rn_client.c, under Disable(): ~2 ms with no wifirom, a few with one),
 * and at OPEN closes again (LOCK). On an Amiga without a wifirom it reads Kickstart words only. Not while romnet.device
 * runs: its sessions and this one would cut each other short; a romnet.device in use counts as present.
 * PAULANET compares handlers only (DF1's and the volume's): it never touches a disk, so no "No disk present" requester.
 */
#include <exec/types.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>
#include "romnet_proto.h"
#include "rn_client.h"

extern struct ExecBase *SysBase;
#define ROM ((volatile UWORD *)0xF80000)

static uint16_t pc_rd(rn_client_t *c, uint32_t idx) { (void)c; return ROM[idx]; }
static unsigned pc_line(rn_client_t *c) {   // the beam's line, all 9 bits (rn_client.h)
    (void)c;
    volatile UWORD *v = (volatile UWORD *)0xDFF004;
    UWORD a, h, b;
    do { a = v[0]; h = v[1]; b = v[0]; } while ((a ^ b) & 1);
    return (unsigned)((a & 1u) << 8 | h >> 8);
}
static int rom_is_256(void) {   // a 256 KB Kickstart is in the 512 KB space twice
    for (ULONG i = 0x80; i < 0x480; i++) if (ROM[i] != ROM[i + 0x20000]) return 0;
    return 1;
}

// The knock, the unlock, OPEN: then LOCK. Nothing in ROM between Disable() and Enable() (rn_client.c only).
static __attribute__((noinline)) int ses_probe(rn_client_t *c) {
    if (!rnc_open(c)) return 0;
    rnc_close(c);
    return 1;
}

static int romnet(void) {
    Forbid();
    struct Library *d = (struct Library *)FindName(&SysBase->DeviceList, (CONST_STRPTR)"romnet.device");
    int loaded = d && d->lib_OpenCnt;   // (open; one left in memory after a failed open, no wifirom, runs nothing)
    Permit();
    if (loaded) { printf("NetProbe: romnet.device is in use: a wifirom\n"); return 1; }
    static rn_client_t c;
    memset(&c, 0, sizeof c);
    c.rd = pc_rd;
    c.line = pc_line;
    if (!rnc_init(&c, rom_is_256())) { printf("NetProbe: this Kickstart has no room for romnet: no wifirom\n"); return 0; }
    Disable();
    int ok = ses_probe(&c);
    Enable();
    printf("NetProbe: %s\n", ok ? "a wifirom answered" : "no wifirom answered");
    return ok;
}

// The handler of a DOS list entry of this type and name (a BCPL name, compared without case), or NULL.
static struct MsgPort *handler(ULONG type, const char *name) {
    struct MsgPort *port = NULL;
    struct DosList *dl = LockDosList(type | LDF_READ);
    for (dl = NextDosEntry(dl, type); dl; dl = NextDosEntry(dl, type)) {
        const UBYTE *b = (const UBYTE *)BADDR(dl->dol_Name);
        size_t n = strlen(name);
        if (b && b[0] == n && !strncasecmp((const char *)b + 1, name, n)) { port = dl->dol_Task; break; }
    }
    UnLockDosList(type | LDF_READ);
    return port;
}

static int paulanet(void) {
    struct MsgPort *df1 = handler(LDF_DEVICES, "DF1"), *vol = handler(LDF_VOLUMES, "PaulaNET");
    int ok = df1 && vol && df1 == vol;
    printf("NetProbe: %s\n", ok ? "DF1 holds PaulaNET: (a WiFi floppy board in Network mode)" : "no PaulaNET: disk in DF1");
    return ok;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcasecmp(argv[1], "ROMNET")) return romnet() ? 0 : RETURN_WARN;
    if (argc == 2 && !strcasecmp(argv[1], "PAULANET")) return paulanet() ? 0 : RETURN_WARN;
    printf("usage: NetProbe ROMNET|PAULANET   (0: present, 5: not)\n");
    return RETURN_ERROR;
}

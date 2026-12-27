/* Transfer over romnet's file channel: see romnet_stream.h. One port, four requests: ACCEPT (waits for the board's
   connection), READ (one in flight: 4 KB), WRITE (one in flight), and one for LISTEN, CLOSE and UNLISTEN (DoIO). */
#include <string.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/execbase.h>
#include <devices/sana2.h>
#include <proto/exec.h>
#include "romnet_stream.h"

extern struct ExecBase *SysBase;
static struct MsgPort *port;
static struct IOStdReq *r_acc, *r_rd, *r_wr, *r_ctl;
static int acc_out, rd_out, wr_out, connected, opened;
static UBYTE rbuf[2][4096];   /* two: the next READ fills one while the caller still holds the other */
static int rcur;

static struct IOStdReq *mk(void) { return (struct IOStdReq *)CreateIORequest(port, sizeof(struct IOSana2Req)); }
static void post(struct IOStdReq *r, UWORD cmd, APTR data, ULONG len) {
    r->io_Command = cmd; r->io_Data = data; r->io_Length = len; r->io_Actual = 0; r->io_Flags = 0;
    SendIO((struct IORequest *)r);
}
static void ctl(UWORD cmd) { r_ctl->io_Command = cmd; r_ctl->io_Flags = 0; DoIO((struct IORequest *)r_ctl); }

int rs_open(void) {
    int loaded;
    if (!(port = CreateMsgPort())) return -1;
    if (!(r_acc = mk()) || !(r_rd = mk()) || !(r_wr = mk()) || !(r_ctl = mk())) { rs_close(); return -1; }
    /* The one copy Roadshow loaded (by its interface file's path), or loaded now from DEVS:Networks */
    Forbid();
    loaded = FindName(&SysBase->DeviceList, (CONST_STRPTR)"romnet.device") != NULL;
    Permit();
    if (OpenDevice((CONST_STRPTR)(loaded ? "romnet.device" : "DEVS:Networks/romnet.device"), RNS_UNIT, (struct IORequest *)r_ctl, 0) != 0) {
        rs_close();
        return -1;   /* no romnet.device (or one before 2.16's channel: no unit 1) */
    }
    opened = 1;
    r_acc->io_Device = r_rd->io_Device = r_wr->io_Device = r_ctl->io_Device;
    r_acc->io_Unit = r_rd->io_Unit = r_wr->io_Unit = r_ctl->io_Unit;
    ctl(RNS_CMD_LISTEN);
    if (r_ctl->io_Error) { int e = r_ctl->io_Error; rs_close(); return e == RNS_ERR_NOLINK ? -2 : e == RNS_ERR_NOBOARD ? -3 : -1; }   /* -2: no room for romnet's overlay on this Kickstart */
    post(r_acc, RNS_CMD_ACCEPT, NULL, 0); acc_out = 1;
    return 0;
}

static void finish(struct IOStdReq *r) { if (!CheckIO((struct IORequest *)r)) AbortIO((struct IORequest *)r); WaitIO((struct IORequest *)r); }

void rs_close(void) {
    if (opened) {
        ctl(RNS_CMD_UNLISTEN);   /* (ends what is pending in the driver) */
        if (acc_out) finish(r_acc);
        if (rd_out) finish(r_rd);
        if (wr_out) finish(r_wr);
        acc_out = rd_out = wr_out = connected = 0;
        CloseDevice((struct IORequest *)r_ctl);
        opened = 0;
    }
    if (r_acc) DeleteIORequest((struct IORequest *)r_acc);
    if (r_rd) DeleteIORequest((struct IORequest *)r_rd);
    if (r_wr) DeleteIORequest((struct IORequest *)r_wr);
    if (r_ctl) DeleteIORequest((struct IORequest *)r_ctl);
    r_acc = r_rd = r_wr = r_ctl = NULL;
    if (port) DeleteMsgPort(port);
    port = NULL;
}

ULONG rs_sigmask(void) { return port && opened ? 1UL << port->mp_SigBit : 0; }

int rs_next(const UBYTE **p, LONG *n) {
    struct Message *m;
    if (!opened) return RS_NONE;
    while ((m = GetMsg(port))) {
        struct IOStdReq *r = (struct IOStdReq *)m;
        if (r == r_acc) {
            acc_out = 0;
            if (r->io_Error) continue;
            connected = 1;
            post(r_rd, RNS_CMD_READ, rbuf[rcur], sizeof rbuf[0]); rd_out = 1;
            return RS_CONNECTED;
        }
        if (r == r_wr) { wr_out = 0; if (r->io_Error) { connected = 0; return RS_CLOSED; } continue; }
        if (r == r_rd) {
            rd_out = 0;
            if (r->io_Error || r->io_Actual <= 0) {
                connected = 0;
                if (!acc_out) { post(r_acc, RNS_CMD_ACCEPT, NULL, 0); acc_out = 1; }
                return RS_CLOSED;
            }
            *p = rbuf[rcur]; *n = (LONG)r->io_Actual;
            rcur ^= 1;   /* (the driver's task runs above ours: it may fill the next READ's buffer at once) */
            post(r_rd, RNS_CMD_READ, rbuf[rcur], sizeof rbuf[0]); rd_out = 1;
            return RS_DATA;
        }
    }
    return RS_NONE;
}

int rs_can_send(void) { return opened && connected && !wr_out; }
void rs_send(const char *p, LONG n) { post(r_wr, RNS_CMD_WRITE, (APTR)p, (ULONG)n); wr_out = 1; }

void rs_hangup(void) {
    if (!opened) return;
    ctl(RNS_CMD_CLOSE);
    connected = 0;
    if (!acc_out) { post(r_acc, RNS_CMD_ACCEPT, NULL, 0); acc_out = 1; }
}

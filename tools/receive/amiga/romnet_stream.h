/* Transfer over romnet's file channel (option c, 2026-11-30): romnet.device's unit 1 instead of TCP when the Amiga has a
   wifirom. The board connects to it as it would to port 6800; the bytes are the same protocol. The numbers are
   romnet.device's (wifi-rom/firmware/romnet/rn_stream_dev.h; tools/receive/build.sh checks they match). */
#ifndef ROMNET_STREAM_H
#define ROMNET_STREAM_H
#include <exec/types.h>
#define RNS_UNIT 1
#define RNS_CMD_LISTEN   0xA001
#define RNS_CMD_ACCEPT   0xA002
#define RNS_CMD_READ     0xA003
#define RNS_CMD_WRITE    0xA004
#define RNS_CMD_CLOSE    0xA005
#define RNS_CMD_UNLISTEN 0xA006
#define RNS_ERR_CLOSED 64
#define RNS_ERR_NOLINK 65
#define RNS_ERR_NOBOARD 66

int rs_open(void);                 /* 0: listening on romnet; -1: no romnet.device with the channel; -2: it can't run on this
                                      Kickstart (no room for its overlay); -3: no wifirom answers. Not 0: TCP only */
void rs_close(void);
ULONG rs_sigmask(void);            /* the channel's signal, 0 when closed */
/* What came since the last call (after a Wait): RS_CONNECTED once a connection opened, RS_DATA with *p and *n (valid
   until the next call), RS_CLOSED once it ended, RS_NONE. Call until RS_NONE. */
enum { RS_NONE, RS_CONNECTED, RS_DATA, RS_CLOSED };
int rs_next(const UBYTE **p, LONG *n);
int rs_can_send(void);             /* connected, no write in flight */
void rs_send(const char *p, LONG n); /* one write at a time; done when rs_can_send says so again */
void rs_hangup(void);              /* end the connection (FIN after what was written); the next ACCEPT is posted */
#endif

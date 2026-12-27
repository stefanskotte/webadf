#pragma once
/*
 * romnet.device's file channel for Transfer (option c): unit 1, opened with any IORequest the size of an IOSana2Req
 * (no buffer-management tags), driven with IOStdReq's fields (io_Data, io_Length, io_Actual). One listener at a time.
 * Transfer keeps its own copy of these numbers (tools/receive/amiga/romnet_stream.h; build.sh checks they match).
 *
 *   RNS_CMD_LISTEN    become the listener (the board then connects to it over romnet, not TCP); error RNS_ERR_NOLINK
 *                     on a Kickstart romnet can't run on, RNS_ERR_NOBOARD with no wifirom in the socket
 *   RNS_CMD_ACCEPT    completes when a connection is open (io_Actual: its number)
 *   RNS_CMD_READ      io_Data/io_Length: completes with io_Actual bytes (at least 1), or error RNS_ERR_CLOSED once the
 *                     connection ended and everything is read
 *   RNS_CMD_WRITE     io_Data/io_Length: completes once all of it is in the driver's send buffer (RNS_ERR_CLOSED: gone)
 *   RNS_CMD_CLOSE     end the connection (after what was written)
 *   RNS_CMD_UNLISTEN  no longer the listener; what is pending ends with IOERR_ABORTED
 */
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

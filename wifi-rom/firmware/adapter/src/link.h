#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "romnet.h"
#include "romswitch.h"

struct fw_slot;   // fw_slot.h

/*
 * The link to the main board over the FFC: SPI1 slave (mode 3, the main board clocks it at about 1 MHz)
 * on GP40-43, and READY (GP44) to say a response is waiting. See link.c for the frames and commands.
 * Nothing here touches the ROM bus: it never needs the CPU, and writes to flash keep it running.
 */
#define LINK_RX_MAX 1040   // a WRITE_DATA frame: 1 + 1 + 4 + 1024 bytes, with room
#define LINK_TX_MAX 600    // the largest response is LIST: 7 + 17 x 32 bytes (READ at 512 + 4 fits)
#define LINK_LOG_SIZE 600  // the adapter's printf output, kept for the LOG command
// The fastest SCK the main board may clock (proto 8): the RP2350's SPI slave wants clk_peri >= 12 x SCK, and clk_peri is
// clk_sys here (200 MHz: 16.7 MHz). Whether the FFC carries it cleanly is the bench's question (LINKTEST).
#define LINK_SCK_MAX_HZ 16000000u

typedef struct {
    uint8_t rx[LINK_RX_MAX], tx[LINK_TX_MAX];
    uint8_t page[256];         // the flash page being filled by an upload
    uint32_t page_addr;        // its flash address, ~0 if none
    // upload in progress
    bool writing;
    bool w_once;               // WRITE_BEGIN's flags bit 0: the header goes in as a once image (in the padding)
    uint32_t w_off, w_size, w_crc, w_pos, w_erased_to;
    uint32_t frames, errors;
    uint32_t free;             // rom_store_free() as last worked out, for HELLO while the banner or menu runs
    uint8_t log[LINK_LOG_SIZE];   // ring of recent printf output
    uint32_t log_head, log_tail;  // write and read positions (free-running)
    struct fw_slot *fw;           // link_fw_init: the firmware slots (FW_*, HELLO's slot), or NULL
    // LINKTEST (link_test.h): the sink's next sequence number and its counters since RESET
    uint32_t lt_expected, lt_bytes, lt_crc, lt_gaps, lt_dups, lt_sourced;
    // romnet phase 3: a session's state (romnet.h), and a NET POLL whose answer waits (link_net_answer)
    romnet_t net;
    bool deferred;
} link_buf_t;

// romnet's frames in the link's own buffers (romnet.h):
romnet_t *link_net(void);
// Where an UP frame's data goes: the send buffer, as the payload of the next NET POLL's answer (USB RAM: byte-wise).
uint8_t *link_net_up(void);
// The waiting NET POLL's DOWN frame: its data (*len bytes, then its CRC, little-endian) and *seq, in the receive buffer.
const uint8_t *link_net_down(uint32_t *len, uint8_t *seq);
// Answers the waiting NET POLL now (with romnet_t's down_done/down_ok, and an UP frame if one is held).
void link_net_answer(void);
// True while an answer is being read (the send buffer is the DMA's).
bool link_responding(void);

void link_init(link_buf_t *b, romswitch_t *sw);
// The firmware slots' state (fw_slot.h), for FW_* and HELLO's slot, after link_init. Without it FW_* answer "unknown
// command" and HELLO reports no slot (0xff), as on an unpartitioned adapter.
void link_fw_init(struct fw_slot *f);
// Call from the main loop: handles a finished request and a consumed response.
void link_poll(void);

// Adds the firmware's printf output to the log ring (a stdio driver, alongside RTT).
void link_log_init(void);
// While quiet, printf goes to RTT only (the periodic status block would push events out of the ring).
void link_log_quiet(bool q);

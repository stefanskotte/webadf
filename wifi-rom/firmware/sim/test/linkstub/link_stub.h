// Host stand-ins for the RP2350 pieces link.c drives (DMA, SPI, GPIO, stdio): just enough to compile it into a host
// test and feed it frames. The test defines the state (link_stub_*) and plays the main board: it puts a request into
// the link's rx buffer, sets the receive DMA's count and raises nCS, then calls link_poll.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define WIFIROM_LINK_MOSI_PIN  40
#define WIFIROM_LINK_NCS_PIN   41
#define WIFIROM_LINK_SCK_PIN   42
#define WIFIROM_LINK_MISO_PIN  43
#define WIFIROM_LINK_READY_PIN 44

typedef struct { volatile uint32_t transfer_count; } link_stub_dma_ch_t;
typedef struct { link_stub_dma_ch_t ch[16]; } link_stub_dma_t;
extern link_stub_dma_t link_stub_dma;
extern bool link_stub_ncs, link_stub_ready;

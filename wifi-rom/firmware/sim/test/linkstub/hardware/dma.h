#pragma once
#include "../link_stub.h"
#define dma_hw (&link_stub_dma)
#define DMA_SIZE_8 0
typedef struct { int unused; } dma_channel_config;
static inline int dma_claim_unused_channel(bool required) { static int next; (void)required; return next++ & 1; }   // link_init claims rx (0) then tx (1)
static inline void dma_channel_abort(int ch) { (void)ch; }
static inline dma_channel_config dma_channel_get_default_config(int ch) { (void)ch; return (dma_channel_config){0}; }
static inline void channel_config_set_transfer_data_size(dma_channel_config *c, int s) { (void)c; (void)s; }
static inline void channel_config_set_read_increment(dma_channel_config *c, bool i) { (void)c; (void)i; }
static inline void channel_config_set_write_increment(dma_channel_config *c, bool i) { (void)c; (void)i; }
static inline void channel_config_set_dreq(dma_channel_config *c, int d) { (void)c; (void)d; }
static inline void dma_channel_configure(int ch, const dma_channel_config *c, volatile void *to, const volatile void *from,
                                         uint32_t n, bool start) {
    (void)c; (void)to; (void)from; (void)start;
    link_stub_dma.ch[ch].transfer_count = n;   // nothing received / sent yet
}

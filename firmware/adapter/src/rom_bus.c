#include "rom_bus.h"

#include <string.h>
#include "crc32.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/structs/bus_ctrl.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "pico/time.h"
#include "rom_bus.pio.h"

#define PIO_DATA pio0  // GPIOBASE 0: D0-D15 and /OE
#define PIO_ADDR pio1  // GPIOBASE 16: /OE and A0-A17
#define SM_DATA  0
#define SM_ADDR  0
#define SM_COUNT 1

static int dma_addr = -1, dma_data = -1;

const char *rom_status_str(rom_status_t s) {
    switch (s) {
    case ROM_OK: return "ok";
    case ROM_NO_IMAGE: return "no image in the flash slot";
    case ROM_BAD_VERSION: return "unknown WROM version";
    case ROM_BAD_SIZE: return "size is not 256 or 512 KB";
    case ROM_BAD_CRC: return "CRC mismatch";
    }
    return "?";
}

static inline uint32_t swap_bytes_in_halfwords(uint32_t w) {
    return ((w & 0x00ff00ffu) << 8) | ((w >> 8) & 0x00ff00ffu);
}

void rom_image_load(rom_image_t *img) {
    const volatile uint32_t *slot = (const volatile uint32_t *)(XIP_BASE + ROM_SLOT_OFFSET);
    memset(img, 0, sizeof *img);
    if (slot[0] != WROM_MAGIC) { img->status = ROM_NO_IMAGE; return; }
    if (slot[1] != WROM_VERSION) { img->status = ROM_BAD_VERSION; return; }
    img->size = slot[2];
    img->crc32 = slot[3];
    if (img->size != 256u * 1024u && img->size != 512u * 1024u) { img->status = ROM_BAD_SIZE; return; }

    uint64_t t0 = time_us_64();
    const volatile uint32_t *src = slot + 4;
    volatile uint32_t *dst = (volatile uint32_t *)ROM_TABLE_BASE;
    uint32_t words = img->size / 4, crc = 0xffffffffu;
    for (uint32_t i = 0; i < words; i++) {
        uint32_t w = src[i];
        crc = crc32_step_word(crc, w);
        dst[i] = swap_bytes_in_halfwords(w);  // big-endian 68k word -> halfword that reads as D15..D0
    }
    if (img->size < ROM_TABLE_BYTES) {         // 256 KB: mirror it, so A17 is "don't care"
        for (uint32_t i = 0; i < words; i++) dst[words + i] = dst[i];
    }
    img->load_us = (uint32_t)(time_us_64() - t0);
    img->status = (~crc == img->crc32) ? ROM_OK : ROM_BAD_CRC;
    for (int i = 0; i < 4; i++) img->first[i] = ROM_TABLE[i];
}

void rom_table_fill_pattern(void) {
    for (uint32_t n = 0; n < ROM_TABLE_BYTES / 2; n++) ROM_TABLE[n] = rom_pattern_word(n);
}

static void init_pins(void) {
    // D0-D15: PIO0 owns them, as inputs until a read. Strong, fast drivers for the 5 V TTL bus.
    for (uint p = WIFIROM_D_BASE_PIN; p < WIFIROM_D_BASE_PIN + 16; p++) {
        pio_gpio_init(PIO_DATA, p);
        gpio_disable_pulls(p);
        gpio_set_drive_strength(p, GPIO_DRIVE_STRENGTH_12MA);
        gpio_set_slew_rate(p, GPIO_SLEW_RATE_FAST);
    }
    // Everything else on the socket: plain inputs, no pulls. The PIOs read inputs whatever the function.
    for (uint p = WIFIROM_NOE_PIN; p < WIFIROM_SOCKET_PIN_COUNT; p++) {
        gpio_init(p);
        gpio_disable_pulls(p);
    }
}

static void start_data_sm(void) {
    uint off = pio_add_program(PIO_DATA, &rom_data_program);
    pio_sm_config c = rom_data_program_get_default_config(off);
    sm_config_set_out_pins(&c, WIFIROM_D_BASE_PIN, 16);
    sm_config_set_jmp_pin(&c, WIFIROM_NOE_PIN);
    sm_config_set_out_shift(&c, true, false, 32);
    pio_sm_init(PIO_DATA, SM_DATA, off, &c);
    pio_sm_set_consecutive_pindirs(PIO_DATA, SM_DATA, WIFIROM_D_BASE_PIN, 16, false);
    pio_sm_exec(PIO_DATA, SM_DATA, pio_encode_mov_not(pio_y, pio_null));  // late counter = ~0
    pio_sm_set_enabled(PIO_DATA, SM_DATA, true);
}

static void start_addr_sms(void) {
    pio_set_gpio_base(PIO_ADDR, 16);

    uint off = pio_add_program(PIO_ADDR, &rom_addr_program);
    pio_sm_config c = rom_addr_program_get_default_config(off);
    sm_config_set_in_pins(&c, WIFIROM_A_BASE_PIN);
    sm_config_set_jmp_pin(&c, WIFIROM_NOE_PIN);
    sm_config_set_in_shift(&c, false, true, 32);  // shift left, autopush at 32
    pio_sm_init(PIO_ADDR, SM_ADDR, off, &c);
    // X = table base >> 19, through the TX FIFO (so don't join the FIFOs: that would remove it).
    pio_sm_put(PIO_ADDR, SM_ADDR, ROM_TABLE_BASE >> 19);
    pio_sm_exec(PIO_ADDR, SM_ADDR, pio_encode_pull(false, true));
    pio_sm_exec(PIO_ADDR, SM_ADDR, pio_encode_mov(pio_x, pio_osr));

    uint off_c = pio_add_program(PIO_ADDR, &oe_count_program);
    pio_sm_config cc = oe_count_program_get_default_config(off_c);
    sm_config_set_in_pins(&cc, WIFIROM_NOE_PIN);
    pio_sm_init(PIO_ADDR, SM_COUNT, off_c, &cc);
    pio_sm_exec(PIO_ADDR, SM_COUNT, pio_encode_mov_not(pio_x, pio_null));
    pio_sm_set_enabled(PIO_ADDR, SM_COUNT, true);
}

static void start_dma(void) {
    dma_addr = dma_claim_unused_channel(true);
    dma_data = dma_claim_unused_channel(true);

    // data: one 16-bit word from the table to rom_data's TX FIFO, started by a write to READ_ADDR_TRIG.
    dma_channel_config cd = dma_channel_get_default_config(dma_data);
    channel_config_set_transfer_data_size(&cd, DMA_SIZE_16);
    channel_config_set_read_increment(&cd, false);
    channel_config_set_write_increment(&cd, false);
    channel_config_set_dreq(&cd, pio_get_dreq(PIO_DATA, SM_DATA, true));
    channel_config_set_high_priority(&cd, true);
    dma_channel_configure(dma_data, &cd, &PIO_DATA->txf[SM_DATA], (const void *)ROM_TABLE_BASE, 1, false);

    // addr: forever, each address from rom_addr's RX FIFO into data's READ_ADDR_TRIG.
    dma_channel_config ca = dma_channel_get_default_config(dma_addr);
    channel_config_set_transfer_data_size(&ca, DMA_SIZE_32);
    channel_config_set_read_increment(&ca, false);
    channel_config_set_write_increment(&ca, false);
    channel_config_set_dreq(&ca, pio_get_dreq(PIO_ADDR, SM_ADDR, false));
    channel_config_set_high_priority(&ca, true);
    dma_channel_configure(dma_addr, &ca, &dma_hw->ch[dma_data].al3_read_addr_trig, &PIO_ADDR->rxf[SM_ADDR],
                          dma_encode_endless_transfer_count(), true);

    // The DMA gets the bus first: nothing else should delay a ROM read.
    bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;
}

bool rom_bus_set_clock_khz(uint32_t khz) {
    if (khz > 266000) vreg_set_voltage(VREG_VOLTAGE_1_20);
    else if (khz > 200000) vreg_set_voltage(VREG_VOLTAGE_1_15);
    if (khz > 200000) busy_wait_us(1000);  // let the regulator settle before the clock goes up
    return set_sys_clock_khz(khz, false);
}

void rom_bus_start(void) {
    init_pins();
    start_data_sm();
    start_addr_sms();
    start_dma();
#if ROM_BUS_SYNC_BYPASS
    PIO_DATA->input_sync_bypass |= 1u << WIFIROM_NOE_PIN;               // PIO0 window: GP0-31
    PIO_ADDR->input_sync_bypass |= 0x000ffffdu;                         // PIO1 window: GP16, GP18-35
#endif
    pio_sm_set_enabled(PIO_ADDR, SM_ADDR, true);  // last: from here on, reads are answered
}

// Reads X or Y of a running state machine by injecting "mov isr, reg; push". Only for SMs whose
// RX FIFO is otherwise unused. Approximate by nature, which is fine for status counters.
static uint32_t sm_peek(PIO pio, uint sm, enum pio_src_dest reg) {
    pio_sm_exec(pio, sm, pio_encode_mov(pio_isr, reg));
    pio_sm_exec(pio, sm, pio_encode_push(false, false));
    return pio_sm_is_rx_fifo_empty(pio, sm) ? 0xffffffffu : pio_sm_get(pio, sm);
}

uint32_t rom_bus_reads(void) { return ~sm_peek(PIO_ADDR, SM_COUNT, pio_x); }
uint32_t rom_bus_late(void) { return ~sm_peek(PIO_DATA, SM_DATA, pio_y); }

uint32_t rom_bus_last_word_index(void) {
    if (dma_data < 0) return 0;
    return (dma_hw->ch[dma_data].read_addr - ROM_TABLE_BASE) / 2;
}

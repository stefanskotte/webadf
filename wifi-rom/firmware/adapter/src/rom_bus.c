#include "rom_bus.h"

#include <string.h>
#include "crc32.h"
#include "rom_store.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/structs/bus_ctrl.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "pico/time.h"
#include "rom_bus.pio.h"
#include "romnet_proto.h"

#define PIO_DATA pio0  // GPIOBASE 0: D0-D15 and /OE
#define PIO_ADDR pio1  // GPIOBASE 16: /OE and A0-A17
#define PIO_REV5 pio2  // GPIOBASE 16: the A500 rev 3/5 socket (a17_copy)
#define SM_DATA  0
#define SM_ADDR  0
#define SM_COUNT 1
#define SM_LOG   ROM_BUS_LOG_SM

static int dma_addr = -1, dma_data = -1;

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

    // The read log's program (rom_bus_log_start), loaded now at its fixed offset; its state machine stays off.
    pio_add_program(PIO_ADDR, &rom_log_program);
    pio_add_program(PIO_ADDR, &rom_knock_program);   // (and romnet's knock watch: started by rom_bus_start)
}

// The A500 rev 3/5 socket: watched for from the first read, and A17 copied to where it is read (rom_bus.pio: a17_copy).
static void start_rev5_sm(void) {
    const uint a17 = WIFIROM_A_BASE_PIN + 17;
    pio_set_gpio_base(PIO_REV5, 16);
    uint off = pio_add_program(PIO_REV5, &a17_copy_program);
    pio_sm_config c = a17_copy_program_get_default_config(off);
    sm_config_set_in_pins(&c, WIFIROM_NBYTE_PIN);
    sm_config_set_jmp_pin(&c, WIFIROM_NBYTE_PIN);
    sm_config_set_out_pins(&c, a17, 1);
    sm_config_set_set_pins(&c, a17, 1);
    pio_sm_init(PIO_REV5, 0, off, &c);
    pio_sm_set_consecutive_pindirs(PIO_REV5, 0, a17, 1, false);
#if ROM_BUS_SYNC_BYPASS
    PIO_REV5->input_sync_bypass |= 1u << (WIFIROM_NBYTE_PIN - 16);
#endif
    // Nothing drives the pin there until the copy does: the pull-down makes the first two reads' A17 a 0, as it is.
    // It drives one trace to an unconnected socket pin, so the weakest drive: if a board ever fooled the watch, the
    // least current into whatever else drives that pin.
    gpio_pull_down(a17);
    gpio_set_drive_strength(a17, GPIO_DRIVE_STRENGTH_2MA);
    pio_gpio_init(PIO_REV5, a17);   // (an input still: the PIO's output enable is off)
    pio_sm_set_enabled(PIO_REV5, 0, true);
}

bool rom_bus_rev5(void) { return PIO_REV5->dbg_padoe >> (WIFIROM_A_BASE_PIN + 17 - 16) & 1u; }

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
    if (!rom_role_is_32(rom_role())) start_rev5_sm();   // (no 32-bit machine has that socket)
#if ROM_BUS_SYNC_BYPASS
    PIO_DATA->input_sync_bypass |= 1u << WIFIROM_NOE_PIN;               // PIO0 window: GP0-31
    PIO_ADDR->input_sync_bypass |= 0x000ffffdu;                         // PIO1 window: GP16, GP18-35
#endif
    pio_sm_set_enabled(PIO_ADDR, SM_ADDR, true);  // last: from here on, reads are answered
    rom_bus_knock_start();                         // romnet's knock watch (PIO only)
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

// The log with its skip pin: A17 (the netspike: only the first half), or the spare pin TP6 (GP39), held low by its
// pull-down (romnet's session: every read).
static void log_start(uint skip_pin) {
    uint off = (uint)rom_log_program.origin;
    pio_sm_config c = rom_log_program_get_default_config(off);
    sm_config_set_in_pins(&c, WIFIROM_NOE_PIN);           // pin 0 /OE, pin 2 A0
    sm_config_set_jmp_pin(&c, skip_pin);                  // (inside PIO1's window from GPIO 16)
    sm_config_set_in_shift(&c, false, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);   // 8 deep
    pio_sm_init(PIO_ADDR, SM_LOG, off, &c);           // (this state machine's registers only: SM0 and SM1 run on)
    pio_sm_exec(PIO_ADDR, SM_LOG, pio_encode_mov(pio_x, pio_null));
    pio_sm_set_enabled(PIO_ADDR, SM_LOG, true);
}

void rom_bus_log_start(void) { log_start(WIFIROM_A_BASE_PIN + 17); }

void rom_bus_log_all_start(void) {
    gpio_init(WIFIROM_SPARE_PIN);   // an input with its pull-down: reads 0, so the log skips no read
    gpio_pull_down(WIFIROM_SPARE_PIN);
    log_start(WIFIROM_SPARE_PIN);
}

void rom_bus_log_stop(void) {
    pio_sm_set_enabled(PIO_ADDR, SM_LOG, false);
    pio_sm_clear_fifos(PIO_ADDR, SM_LOG);
}

void rom_bus_knock_start(void) {
    uint off = (uint)rom_knock_program.origin;
    pio_sm_config c = rom_knock_program_get_default_config(off);
    sm_config_set_in_pins(&c, WIFIROM_A_BASE_PIN);
    sm_config_set_jmp_pin(&c, WIFIROM_NOE_PIN);
    sm_config_set_in_shift(&c, true, false, 32);   // right
    pio_sm_init(PIO_ADDR, SM_LOG, off, &c);
    pio_sm_put(PIO_ADDR, SM_LOG, RN_K0);           // X = the knock's first address
    pio_sm_exec(PIO_ADDR, SM_LOG, pio_encode_pull(false, true));
    pio_sm_exec(PIO_ADDR, SM_LOG, pio_encode_mov(pio_x, pio_osr));
    pio_sm_set_enabled(PIO_ADDR, SM_LOG, true);
}

bool rom_bus_knocked(void) {
    if (pio_sm_is_rx_fifo_empty(PIO_ADDR, SM_LOG)) return false;
    pio_sm_clear_fifos(PIO_ADDR, SM_LOG);   // (a second knock meanwhile is the same knock)
    return true;
}

uint32_t rom_bus_last_word_index(void) {
    if (dma_data < 0) return 0;
    return (dma_hw->ch[dma_data].read_addr - ROM_TABLE_BASE) / 2;
}

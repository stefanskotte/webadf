// Host stand-ins for the pico-sdk calls adapter_link.c makes (test_link_x): GPIO, SPI, ADC, the mutex and the clock,
// all routed to the test's fake adapter (test_link_x.c). One clock in microseconds (fk_us); every look at it moves it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef unsigned int uint;
typedef uint64_t absolute_time_t;
typedef struct { int depth; } recursive_mutex_t;
typedef struct { int n; } spi_inst_t;

// The test's (test_link_x.c).
extern uint64_t fk_us;
void fk_tick(uint64_t us);   // time moves: the fake adapter acts
bool fk_gpio_get(uint pin);
void fk_gpio_put(uint pin, bool v);
void fk_spi_write(const uint8_t *b, size_t n);
void fk_spi_read(uint8_t *b, size_t n);

#define ADC_BASE_PIN 40
#define NUM_ADC_CHANNELS 8
enum { GPIO_IN = 0, GPIO_OUT = 1 };
enum { GPIO_FUNC_SPI = 1, GPIO_FUNC_NULL = 0x1f };
enum { GPIO_SLEW_RATE_SLOW = 0, GPIO_SLEW_RATE_FAST = 1 };
enum { GPIO_DRIVE_STRENGTH_2MA = 0, GPIO_DRIVE_STRENGTH_4MA = 1 };
enum { SPI_CPOL_1 = 1, SPI_CPHA_1 = 1, SPI_MSB_FIRST = 1 };

static inline uint32_t time_us_32(void) { fk_tick(1); return (uint32_t)fk_us; }
static inline absolute_time_t get_absolute_time(void) { return fk_us; }
static inline absolute_time_t make_timeout_time_ms(uint32_t ms) { return fk_us + (uint64_t)ms * 1000u; }
#define at_the_end_of_time UINT64_MAX
static inline bool time_reached(absolute_time_t t) { fk_tick(1); return fk_us >= t; }
static inline void sleep_us(uint64_t us) { fk_tick(us); }
static inline void sleep_ms(uint32_t ms) { fk_tick((uint64_t)ms * 1000u); }
extern int fk_core;           // the core the code under test runs on (a test's hook plays the other one)
static inline uint get_core_num(void) { return (uint)fk_core; }
static inline void __dmb(void) { __atomic_thread_fence(__ATOMIC_SEQ_CST); }
// adapter_link.c's cross-core moments (LINK_X_TEST_HOOK): the test runs the other core's call there.
void fk_link_hook(int port);
#define LINK_X_TEST_HOOK(port) fk_link_hook(port)
#define panic(...) do { fprintf(stderr, __VA_ARGS__); abort(); } while (0)

static inline void recursive_mutex_init(recursive_mutex_t *m) { m->depth = 0; }
static inline void recursive_mutex_enter_blocking(recursive_mutex_t *m) { m->depth++; }
static inline bool recursive_mutex_enter_block_until(recursive_mutex_t *m, absolute_time_t t) { (void)t; m->depth++; return true; }
static inline void recursive_mutex_exit(recursive_mutex_t *m) { m->depth--; }

static inline void gpio_init(uint p) { (void)p; }
static inline void gpio_set_dir(uint p, int d) { (void)p; (void)d; }
static inline void gpio_put(uint p, bool v) { fk_gpio_put(p, v); }
static inline bool gpio_get(uint p) { fk_tick(1); return fk_gpio_get(p); }
static inline void gpio_pull_down(uint p) { (void)p; }
static inline void gpio_disable_pulls(uint p) { (void)p; }
static inline void gpio_set_function(uint p, int f) { (void)p; (void)f; }
static inline void gpio_set_input_enabled(uint p, bool e) { (void)p; (void)e; }
static inline void gpio_set_slew_rate(uint p, int s) { (void)p; (void)s; }
static inline void gpio_set_drive_strength(uint p, int s) { (void)p; (void)s; }

static spi_inst_t fk_spi_inst[2];
static inline spi_inst_t *spi_get_instance(uint n) { return &fk_spi_inst[n]; }
static inline uint spi_init(spi_inst_t *s, uint hz) { (void)s; return hz; }
static inline void spi_deinit(spi_inst_t *s) { (void)s; }
static inline uint spi_set_baudrate(spi_inst_t *s, uint hz) { (void)s; return hz; }
static inline void spi_set_format(spi_inst_t *s, uint b, int pol, int pha, int o) { (void)s; (void)b; (void)pol; (void)pha; (void)o; }
static inline int spi_write_blocking(spi_inst_t *s, const uint8_t *b, size_t n) { (void)s; fk_spi_write(b, n); return (int)n; }
static inline int spi_read_blocking(spi_inst_t *s, uint8_t tx, uint8_t *b, size_t n) { (void)s; (void)tx; fk_spi_read(b, n); return (int)n; }

static inline void adc_init(void) {}
static inline void adc_gpio_init(uint p) { (void)p; }
static inline void adc_select_input(uint c) { (void)c; }
static inline uint16_t adc_read(void) { return 4095; }

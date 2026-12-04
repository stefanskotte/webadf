#pragma once
#include "../link_stub.h"
#define GPIO_OUT 1
#define GPIO_FUNC_SPI 1
static inline void gpio_init(unsigned pin) { (void)pin; }
static inline void gpio_set_dir(unsigned pin, int out) { (void)pin; (void)out; }
static inline void gpio_set_function(unsigned pin, int fn) { (void)pin; (void)fn; }
static inline void gpio_pull_up(unsigned pin) { (void)pin; }
static inline void gpio_put(unsigned pin, bool v) { if (pin == WIFIROM_LINK_READY_PIN) link_stub_ready = v; }
static inline bool gpio_get(unsigned pin) { return pin == WIFIROM_LINK_NCS_PIN ? link_stub_ncs : false; }
typedef unsigned int uint;
#define GPIO_SLEW_RATE_SLOW 0
#define GPIO_DRIVE_STRENGTH_4MA 1
static inline void gpio_set_slew_rate(unsigned pin, int rate) { (void)pin; (void)rate; }
static inline void gpio_set_drive_strength(unsigned pin, int strength) { (void)pin; (void)strength; }

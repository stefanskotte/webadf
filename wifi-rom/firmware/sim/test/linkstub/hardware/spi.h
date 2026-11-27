#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { volatile uint32_t dr; } spi_hw_t;
typedef struct spi_inst spi_inst_t;
#define spi1 ((spi_inst_t *)1)
#define SPI_CPOL_1 1
#define SPI_CPHA_1 1
#define SPI_MSB_FIRST 1
static inline unsigned spi_init(spi_inst_t *s, unsigned baud) { (void)s; return baud; }
static inline void spi_deinit(spi_inst_t *s) { (void)s; }
static inline void spi_set_format(spi_inst_t *s, unsigned bits, int cpol, int cpha, int order) {
    (void)s; (void)bits; (void)cpol; (void)cpha; (void)order;
}
static inline void spi_set_slave(spi_inst_t *s, bool slave) { (void)s; (void)slave; }
static inline int spi_get_dreq(spi_inst_t *s, bool tx) { (void)s; return tx; }
static inline spi_hw_t *spi_get_hw(spi_inst_t *s) { static spi_hw_t hw; (void)s; return &hw; }

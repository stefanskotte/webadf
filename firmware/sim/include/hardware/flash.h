// WinUAE model of the wifirom adapter: flash writes go to the model's flash buffer (and its file).
#pragma once
#include <stddef.h>
#include <stdint.h>
#define FLASH_PAGE_SIZE 256u
#define FLASH_SECTOR_SIZE 4096u
void flash_range_erase(uint32_t off, size_t count);
void flash_range_program(uint32_t off, const uint8_t *data, size_t count);

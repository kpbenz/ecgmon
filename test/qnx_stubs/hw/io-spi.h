#pragma once
#include <stdint.h>
typedef struct { uint32_t mode; uint32_t clock_rate; } spi_cfg_t;
typedef struct { uint32_t nbytes; uint8_t data[0]; } spi_xchng_t;
#define DCMD_SPI_SET_CONFIG  0x0611
#define DCMD_SPI_DATA_XCHNG  0x0614

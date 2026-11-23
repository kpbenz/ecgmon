#pragma once
#include <stdint.h>
typedef struct { uint32_t addr; uint32_t fmt; } i2c_addr_t;
#define I2C_ADDRFMT_7BIT  0x0001
#define I2C_ADDRFMT_10BIT 0x0002
typedef struct { i2c_addr_t slave; uint32_t len; uint32_t stop; } i2c_send_t;
typedef struct { i2c_addr_t slave; uint32_t len; uint32_t stop; } i2c_recv_t;
typedef struct { i2c_addr_t slave; uint32_t send_len; uint32_t recv_len; uint32_t stop; } i2c_sendrecv_t;
#define DCMD_I2C_SET_BUS_SPEED 0x0302
#define DCMD_I2C_SEND          0x0305
#define DCMD_I2C_RECV          0x0306
#define DCMD_I2C_SENDRECV      0x0307

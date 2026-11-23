/*
 * adc_ads1115.c - TI ADS1115 16-bit ADC on I2C (QNX hw/i2c.h devctl API)
 *
 * Single-ended on AINx vs GND, PGA +/-4.096 V (covers the 0..3.3 V
 * AD8232 output).
 *
 * One channel:  continuous conversion at the nearest data rate >= fs;
 *               each read() fetches the latest result.
 * Two channels: the ADS1115 has a single multiplexed converter, so each
 *               read() runs one single-shot conversion per channel at
 *               860 SPS (~1.2 ms each, completion polled over I2C).
 *               That limits two-lead sampling to ~300 Hz and skews the
 *               leads by ~1.2 ms; the MCP3008 is the better choice.
 *
 * Start the I2C driver for the 40-pin header (GPIO2/3 = I2C1) with:
 *     gpio-bcm2711 set 2,3 a0
 *     i2c-bcm2711 -p0xfe804000 --b400000 --u1      ->  /dev/i2c1
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adc.h"
#include "spsc.h"

#ifdef __QNX__
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <unistd.h>
#include <hw/i2c.h>

#define ADS_REG_CONV   0x00
#define ADS_REG_CONFIG 0x01

#define ADS_CFG_OS      0x8000u
#define ADS_CFG_PGA4V   (1u << 9)          /* +/-4.096 V              */
#define ADS_CFG_SINGLE  (1u << 8)          /* single-shot mode        */
#define ADS_CFG_NOCOMP  0x0003u            /* comparator disabled     */
#define ADS_CFG_MUX(ch) ((uint16_t)((4 + (ch)) << 12))   /* AINx vs GND */
#define ADS_CFG_DR(dr)  ((uint16_t)((dr) << 5))

typedef struct {
    int   fd;
    int   addr;
    int   ch[ECG_MAX_CH];
    float lsb_volts;
} ads1115_t;

/* Message buffers: header immediately followed by payload. */
typedef struct { i2c_send_t     hdr; uint8_t buf[3]; } ads_send_msg_t;
typedef struct { i2c_sendrecv_t hdr; uint8_t buf[2]; } ads_sendrecv_msg_t;

static int ads_write_reg(ads1115_t *d, uint8_t reg, uint16_t val)
{
    ads_send_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.hdr.slave.addr = (uint32_t)d->addr;
    msg.hdr.slave.fmt  = I2C_ADDRFMT_7BIT;
    msg.hdr.len        = 3;
    msg.hdr.stop       = 1;
    msg.buf[0] = reg;
    msg.buf[1] = (uint8_t)(val >> 8);
    msg.buf[2] = (uint8_t)(val & 0xff);
    return devctl(d->fd, DCMD_I2C_SEND, &msg, sizeof(msg), NULL) == EOK ? 0 : -1;
}

static int ads_read_reg(ads1115_t *d, uint8_t reg, uint16_t *val)
{
    ads_sendrecv_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.hdr.slave.addr = (uint32_t)d->addr;
    msg.hdr.slave.fmt  = I2C_ADDRFMT_7BIT;
    msg.hdr.send_len   = 1;
    msg.hdr.recv_len   = 2;
    msg.hdr.stop       = 1;
    msg.buf[0] = reg;
    if (devctl(d->fd, DCMD_I2C_SENDRECV, &msg, sizeof(msg), NULL) != EOK)
        return -1;
    *val = (uint16_t)((msg.buf[0] << 8) | msg.buf[1]);
    return 0;
}

static int ads1115_read_cont(adc_t *a, float *volts)
{
    ads1115_t *d = a->priv;
    uint16_t raw;
    if (ads_read_reg(d, ADS_REG_CONV, &raw) != 0)
        return -1;
    volts[0] = (float)(int16_t)raw * d->lsb_volts;
    return 0;
}

static int ads1115_read_multi(adc_t *a, float *volts)
{
    ads1115_t *d = a->priv;
    int rc = 0;
    for (int i = 0; i < a->nch; i++) {
        uint16_t cfg = ADS_CFG_OS | ADS_CFG_MUX(d->ch[i]) | ADS_CFG_PGA4V |
                       ADS_CFG_SINGLE | ADS_CFG_DR(7) | ADS_CFG_NOCOMP;
        if (ads_write_reg(d, ADS_REG_CONFIG, cfg) != 0) { rc = -1; continue; }
        /* OS reads 0 while converting, 1 when done. ~1.2 ms at 860 SPS;
         * each poll is an I2C transaction (~70 us at 400 kHz). */
        uint16_t st = 0;
        int polls = 0;
        do {
            if (ads_read_reg(d, ADS_REG_CONFIG, &st) != 0) { st = 0; break; }
        } while (!(st & ADS_CFG_OS) && ++polls < 60);
        uint16_t raw;
        if (!(st & ADS_CFG_OS) || ads_read_reg(d, ADS_REG_CONV, &raw) != 0) {
            rc = -1;
            continue;
        }
        volts[i] = (float)(int16_t)raw * d->lsb_volts;
    }
    return rc;
}

static void ads1115_close(adc_t *a)
{
    ads1115_t *d = a->priv;
    if (d) {
        if (d->fd >= 0)
            close(d->fd);
        free(d);
    }
    free(a);
}

adc_t *adc_open_ads1115(const char *dev, int addr, const int *channels, int nch, int fs)
{
    if (nch < 1 || nch > ECG_MAX_CH)
        return NULL;
    for (int i = 0; i < nch; i++)
        if (channels[i] < 0 || channels[i] > 3) {
            fprintf(stderr, "ads1115: channels must be 0..3\n");
            return NULL;
        }
    if (nch > 1 && fs > 300)
        fprintf(stderr, "ads1115: %d channels at %d Hz will overrun; "
                "use -r 250 or an MCP3008\n", nch, fs);

    int fd = open(dev, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "ads1115: open(%s): %s\n"
                "  Is i2c-bcm2711 running (see scripts/setup-ecg-io.sh)?\n",
                dev, strerror(errno));
        return NULL;
    }

    uint32_t speed = 400000;
    if (devctl(fd, DCMD_I2C_SET_BUS_SPEED, &speed, sizeof(speed), NULL) != EOK)
        fprintf(stderr, "ads1115: could not set 400 kHz, using driver default\n");

    /* Data-rate field (bits 7:5): 8,16,32,64,128,250,475,860 SPS. */
    static const int rates[8] = { 8, 16, 32, 64, 128, 250, 475, 860 };
    int dr = 7;
    for (int i = 0; i < 8; i++)
        if (rates[i] >= fs) { dr = i; break; }
    if (nch == 1 && rates[dr] < fs)
        fprintf(stderr, "ads1115: fs=%d exceeds 860 SPS; samples will repeat\n", fs);

    /* Initial config: continuous on the first channel.  In two-channel
     * mode every read() rewrites it as a single-shot conversion. */
    uint16_t cfg = ADS_CFG_MUX(channels[0]) | ADS_CFG_PGA4V | ADS_CFG_DR(dr) |
                   ADS_CFG_NOCOMP;

    adc_t     *a = calloc(1, sizeof(*a));
    ads1115_t *d = calloc(1, sizeof(*d));
    if (!a || !d) {
        free(a); free(d); close(fd);
        return NULL;
    }
    d->fd        = fd;
    d->addr      = addr;
    d->lsb_volts = 4.096f / 32768.0f;
    for (int i = 0; i < nch; i++)
        d->ch[i] = channels[i];
    a->name  = "ADS1115";
    a->nch   = nch;
    a->read  = nch == 1 ? ads1115_read_cont : ads1115_read_multi;
    a->close = ads1115_close;
    a->priv  = d;

    uint16_t check = 0;
    if (ads_write_reg(d, ADS_REG_CONFIG, cfg) != 0 ||
        ads_read_reg(d, ADS_REG_CONFIG, &check) != 0) {
        fprintf(stderr, "ads1115: no response at 0x%02x on %s\n", addr, dev);
        ads1115_close(a);
        return NULL;
    }
    if ((check & 0x7fff) != (cfg & 0x7fff))   /* bit 15 = OS status, ignore */
        fprintf(stderr, "ads1115: config readback 0x%04x != 0x%04x\n", check, cfg);
    return a;
}

#else  /* !__QNX__ */

adc_t *adc_open_ads1115(const char *dev, int addr, const int *channels, int nch, int fs)
{
    (void)dev; (void)addr; (void)channels; (void)nch; (void)fs;
    fprintf(stderr, "ads1115: only available when built for QNX (use -a sim)\n");
    return NULL;
}

#endif

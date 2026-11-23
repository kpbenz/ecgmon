/*
 * adc.h - analog front-end abstraction
 *
 * Each AD8232 board outputs one analog lead voltage (0..3.3 V, centred
 * near Vs/2).  The Raspberry Pi 4 has no ADC, so one of these is used:
 *
 *   mcp3008  - Microchip MCP3008, 10-bit, 8 ch, SPI0 via io-spi (default)
 *   ads1115  - TI ADS1115, 16-bit, 4 ch, I2C1 via i2c-bcm2711
 *   sim      - synthetic two-lead ECG, no hardware needed
 *
 * One read() returns one sample for every configured channel.
 */
#ifndef ECGMON_ADC_H
#define ECGMON_ADC_H

typedef struct adc adc_t;

struct adc {
    const char *name;
    int         nch;
    /* Read one sample per channel into volts[0..nch-1]. 0 = OK. */
    int  (*read)(adc_t *a, float *volts);
    void (*close)(adc_t *a);
    void *priv;
};

adc_t *adc_open_mcp3008(const char *dev, const int *channels, int nch, float vref);
adc_t *adc_open_ads1115(const char *dev, int addr, const int *channels, int nch, int fs);
adc_t *adc_open_sim(int fs, float board_gain, int nch);

#endif

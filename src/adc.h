/*
 * adc.h - analog front-end abstraction
 *
 * Each AD8232 board outputs one analog lead voltage (0..3.3 V, centred
 * near Vs/2).  The Raspberry Pi 4 has no ADC, so one of these is used:
 *
 *   mcp3008  - Microchip MCP3008, 10-bit, 8 ch, SPI0 via io-spi (default)
 *   sim      - synthetic two-lead ECG, no hardware needed
 *
 * One read() returns one sample for every configured channel.
 * ________________________________________________________________________________________________
 * Copyright (C) 2026 Karsten Benz <karsten@benz-engineering.co.nz>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#ifndef ECGMON_ADC_H
#define ECGMON_ADC_H

typedef struct adc adc_t;

struct adc
{
    const char *name;
    int nch;
    /* Read one sample per channel into volts[0..nch-1]. 0 = OK. */
    int (*read)(adc_t *a, float *volts);
    void (*close)(adc_t *a);
    void *priv;
};

adc_t* adc_open_mcp3008(const char *dev, const int *channels, int nch, float vref);
adc_t* adc_open_sim(int fs, float board_gain, int nch);

#endif

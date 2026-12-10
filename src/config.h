/*
 * config.h - run-time configuration for ecgmon
 *
 * ecgmon: QNX SDP 8.0 ECG monitor for Raspberry Pi 4 + AD8232
 * (Duinotech "ECG Heart Rate Sensor Kit").
 *
 * NOT A MEDICAL DEVICE. For hobby / educational use only.
 *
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
#ifndef ECGMON_CONFIG_H
#define ECGMON_CONFIG_H

#include <stdint.h>

#include "spsc.h"          /* ECG_MAX_CH */

typedef enum
{
  ADC_MCP3008 = 0, ADC_SIM
} adc_kind_t;
typedef enum
{
  VIEW_SCROLL = 0, VIEW_SWEEP
} view_mode_t;

typedef struct
{
    /* --- acquisition --- */
    adc_kind_t adc;
    const char *adc_dev; /* /dev/io-spi/spi0/dev0 or /dev/i2c1   */
    int nch; /* 1 = Lead I, 2 = Leads I + II         */
    int adc_ch[ECG_MAX_CH]; /* ADC input per lead (0,1)         */

    float vref; /* MCP3008 reference voltage (3.3 V)    */
    int fs; /* sample rate in Hz                    */
    int acq_prio; /* SCHED_FIFO priority of sampler       */

    /* lo_gpio[2c] = LO+ and lo_gpio[2c+1] = LO- of lead c (-1 = none) */
    int lo_gpio[2 * ECG_MAX_CH];
    uint32_t invert_mask; /* bit c: invert lead c                 */

    /* --- signal processing --- */
    float board_gain; /* AD8232 board total gain (V/V)        */
    float hp_hz; /* high-pass (baseline wander), 0 = off */
    float lp_hz; /* low-pass, 0 = off                    */
    float notch_hz; /* mains notch 50/60, 0 = off           */

    /* --- display --- */
    const char *display; /* "screen", "sdl", "null"              */
    int width, height; /* 0,0 = use display size (fullscreen)  */
    int fps;
    view_mode_t view;
    float speed_mm_s; /* 12.5 / 25 / 50                       */
    float gain_mm_mv; /* 2.5 .. 40, 0 = auto-fit              */
    int leadset; /* 2, 3 or 6 leads shown                */
    int zorder; /* Screen window z-order                */

    /* --- misc --- */
    const char *csv_path; /* log samples to CSV (NULL = off)      */
    const char *snapshot_path; /* write PPM on exit (NULL = off)       */
    double duration_s; /* run time limit, 0 = forever          */
    int verbose;
} ecg_config_t;

#endif

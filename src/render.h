/*
 * render.h - software renderer for the ECG monitor
 *
 * Draws into any 32-bit 0xAARRGGBB framebuffer (QNX Screen RGBX8888,
 * SDL ARGB8888, or a plain memory buffer), so the same code runs under
 * Screen on the Pi, under SDL on a desktop, and headless for tests.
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
#ifndef ECGMON_RENDER_H
#define ECGMON_RENDER_H

#include <stdint.h>

typedef struct
{
    uint32_t *px;
    int w, h;
    int stride; /* in pixels */
} fb_t;

typedef struct render render_t;

typedef struct
{
    float hr_bpm; /* 0 = unknown                           */
    float fs;
    const char *adc_name;
    double late_max_us; /* worst sampler wake-up lateness        */
    uint64_t dropped; /* ring overflow + overruns              */
    uint64_t read_errors;
    uint32_t lo_flags; /* current LO_*_CH state                 */
    int lo_available; /* lead-off pins are being read          */
    int frozen;
    int filter_on;
    float notch_hz;
    float hp_hz, lp_hz;
    double uptime_s;
    double since_beat_s; /* time since last beat (heart flash)    */
} render_info_t;

/* nch = measured channels: 1 (Lead I) or 2 (Leads I and II). */
render_t* render_create(int w, int h, float fs, int nch);
void render_destroy(render_t *r);

/* Feed one sample set: display mV and raw ADC volts per channel. */
void render_push(render_t *r, const float *mv, const float *raw_v, uint32_t lo_flags);
/* Mark an R peak at absolute sample index k (same count as pushes). */
void render_beat(render_t *r, int64_t k);
/* Append one point (per second) to the heart-rate trend. */
void render_hr_trend(render_t *r, float bpm);

/* Leads shown: 2 = I, II;  3 = + III;  6 = + aVR, aVL, aVF.
 * Needs two channels; with one channel only Lead I is shown. */
void render_set_leadset(render_t *r, int n);
int render_leadset(const render_t *r);
void render_set_speed(render_t *r, float mm_s);
void render_set_gain(render_t *r, float mm_mv); /* 0 = auto-fit */
float render_gain(const render_t *r); /* effective mm/mV */
void render_set_sweep(render_t *r, int sweep);
void render_set_frozen(render_t *r, int frozen);

void render_frame(render_t *r, fb_t *fb, const render_info_t *info);

/* Write the framebuffer as a binary PPM (P6). 0 = OK. */
int fb_write_ppm(const fb_t *fb, const char *path);

#endif

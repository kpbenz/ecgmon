/*
 * test_render.c - render UI states to PPM files for visual review.
 *   build/r_2lead.ppm      1280x720, leads I+II, scroll
 *   build/r_6lead.ppm      1920x1080, six limb leads, scroll
 *   build/r_3lead_lo.ppm   800x480, I/II/III, sweep, LL electrode off
 *   build/r_1ch.ppm        1280x720, single channel (v1 layout)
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
#include <stdio.h>
#include <stdlib.h>

#include "../src/adc.h"
#include "../src/dsp.h"
#include "../src/render.h"
#include "../src/spsc.h"

typedef struct {
    const char *path;
    int w, h, nch, leadset, sweep;
    int lo_from, lo_to;          /* seconds */
    uint32_t lo_bits;
    int lo_at_end;               /* electrode still off at the snapshot */
} scene_t;

static void render_scene(const scene_t *sc)
{
    const int fs = 250;
    adc_t *a = adc_open_sim(fs, 1100.0f, sc->nch);
    dsp_t d;
    dsp_init(&d, fs, 1100.0f, sc->nch, 0.5f, 50.0f, 40.0f, 0);
    render_t *r = render_create(sc->w, sc->h, fs, sc->nch);
    render_set_leadset(r, sc->leadset);
    render_set_sweep(r, sc->sweep);
    fb_t fb = { calloc((size_t)sc->w * sc->h, 4), sc->w, sc->h, sc->w };

    int64_t last_beat = -1;
    uint32_t lo = 0;
    int n = fs * 47 + fs / 3;
    for (int i = 0; i < n; i++) {
        float v[ECG_MAX_CH];
        a->read(a, v);
        int off = (i >= fs * sc->lo_from && i < fs * sc->lo_to) ||
                  (sc->lo_at_end && i >= n - fs * 2);
        lo = off ? sc->lo_bits : 0;
        if (lo & LO_CH(1)) v[1] = 3.3f;          /* AD8232 output rails */
        if (lo & LO_CH(0)) v[0] = 3.3f;
        dsp_out_t o;
        dsp_step(&d, v, lo, &o);
        render_push(r, o.mv_filt, v, lo);
        if (o.beat) { render_beat(r, o.beat_index); last_beat = o.beat_index; }
        if ((i + 1) % fs == 0) render_hr_trend(r, dsp_heart_rate(&d));
    }
    render_info_t info = {
        .hr_bpm = dsp_heart_rate(&d), .fs = fs, .adc_name = "MCP3008",
        .late_max_us = 85, .lo_available = 1, .filter_on = 1, .notch_hz = 50,
        .hp_hz = 0.5f, .lp_hz = 40, .uptime_s = 47, .lo_flags = lo,
        .since_beat_s = (double)(n - 1 - last_beat) / fs,
    };
    render_frame(r, &fb, &info);
    fb_write_ppm(&fb, sc->path);
    printf("%-22s gain %g mm/mV (auto), HR %.0f\n", sc->path, render_gain(r), info.hr_bpm);
    render_destroy(r);
    a->close(a);
    free(fb.px);
}

int main(void)
{
  static const scene_t scenes[] =
    {
        { "build/r_2lead.ppm",    1280,  720, 2, 2, 0,  0,  0, 0,             0 },
        { "build/r_6lead.ppm",    1920, 1080, 2, 6, 0,  0,  0, 0,             0 },
        { "build/r_3lead_lo.ppm",  800,  480, 2, 3, 1, 43, 44, LO_PLUS_CH(1), 1 },
        { "build/r_1ch.ppm",      1280,  720, 1, 2, 0,  0,  0, 0,             0 },
    };
    for (size_t i = 0; i < sizeof(scenes) / sizeof(scenes[0]); i++)
        render_scene(&scenes[i]);
    return 0;
}

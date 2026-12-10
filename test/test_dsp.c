/*
 * test_dsp.c - offline check of the DSP chain against the simulator.
 * Build & run:  make test
 *
 * Checks, for 1 and 2 channels: beat count over 60 s, heart rate,
 * filtered amplitude, recovery from a 2 s electrode-off on one or both
 * leads, and that each reported beat index sits on the R peak.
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
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/adc.h"
#include "../src/dsp.h"
#include "../src/leads.h"

typedef struct {
    int fs, nch;
    float notch;
    int lo_at;            /* sample index of a 2 s electrode-off, 0 = none */
    uint32_t lo_bits;     /* which lead-off bits are set during it        */
    uint32_t invert;      /* invert mask passed to the DSP                */
    int beats_lo, beats_hi;
} tcase_t;

static int run(const tcase_t *t)
{
    adc_t *a = adc_open_sim(t->fs, 1100.0f, t->nch);
    dsp_t d;
    dsp_init(&d, (float)t->fs, 1100.0f, t->nch, 0.5f, t->notch, 40.0f, t->invert);

    int n = t->fs * 60;
    float *lead[2] = { calloc(n, sizeof(float)), calloc(n, sizeof(float)) };
    int64_t *beats = calloc(n, sizeof(int64_t));
    int nb = 0;
    double max_abs[2] = { 0, 0 };
    float hr_during_lo = -1.0f;

    for (int i = 0; i < n; i++) {
        float v[ECG_MAX_CH];
        a->read(a, v);
        uint32_t lo = (t->lo_at > 0 && i >= t->lo_at && i < t->lo_at + t->fs * 2) ? t->lo_bits : 0;
        dsp_out_t o;
        dsp_step(&d, v, lo, &o);
        for (int c = 0; c < t->nch; c++) {
            lead[c][i] = o.mv_filt[c];
            if (i > t->fs * 5 && fabs(o.mv_filt[c]) > max_abs[c]) max_abs[c] = fabs(o.mv_filt[c]);
        }
        if (o.beat) beats[nb++] = o.beat_index;
        if (t->lo_at > 0 && i == t->lo_at + t->fs * 3 / 2) hr_during_lo = dsp_heart_rate(&d);
    }

    /* every beat index must be within 12 ms of the local |lead| maximum
     * in at least one lead (a lead may be off at that moment) */
    int misplaced = 0, w = t->fs / 10;
    for (int b = 0; b < nb; b++) {
        int64_t k = beats[b];
        int good = 0;
        for (int c = 0; c < t->nch; c++) {
            int64_t best = k;
            for (int64_t j = k - w; j <= k + w; j++)
                if (j >= 0 && j < n && fabsf(lead[c][j]) > fabsf(lead[c][best])) best = j;
            if (fabsf(lead[c][best]) > 0.2f && llabs(best - k) * 1000 / t->fs <= 12) good = 1;
        }
        if (!good) misplaced++;
    }

    float hr = dsp_heart_rate(&d);
    double r_ratio = t->nch > 1 ? max_abs[1] / max_abs[0] : 0;
    int ok = nb >= t->beats_lo && nb <= t->beats_hi && hr > 60 && hr < 90 &&
             max_abs[0] > 0.4 && max_abs[0] < 2.0 && misplaced == 0;
    if (t->nch > 1)
        ok &= r_ratio > 1.4 && r_ratio < 2.0;    /* sim: R(II)/R(I) = 1.7 */
    /* one lead off: HR must stay available from the other lead */
    int one_lead_off = t->nch > 1 && t->lo_at > 0 && t->lo_bits != (LO_CH(0) | LO_CH(1));
    if (one_lead_off)
        ok &= hr_during_lo > 60 && hr_during_lo < 90;
    printf("fs=%3d ch=%d notch=%2.0f lo@%-5d bits=%x inv=%x: beats=%3d HR=%5.1f "
           "|I|=%.2f |II|=%.2f misplaced=%d HR@lo=%.0f  %s\n",
           t->fs, t->nch, t->notch, t->lo_at, t->lo_bits, t->invert, nb, hr,
           max_abs[0], max_abs[1], misplaced, hr_during_lo, ok ? "ok" : "FAIL");
    a->close(a);
    free(lead[0]); free(lead[1]); free(beats);
    return ok;
}

int main(void)
{
  static const tcase_t cases[] =
    {
        /* fs  ch notch lo_at     lo_bits               inv  beats */
        { 250, 1, 50, 0,        0,                    0,   66, 78 },
        { 250, 2, 50, 0,        0,                    0,   66, 78 },
        { 500, 2, 50, 0,        0,                    0,   66, 78 },
        { 250, 2, 60, 0,        0,                    0,   66, 78 },
        { 250, 2, 50, 250 * 20, LO_CH(0),             0,   62, 78 },  /* LA off */
        { 250, 2, 50, 250 * 20, LO_CH(1),             0,   62, 78 },  /* LL off */
        { 250, 2, 50, 250 * 20, LO_CH(0) | LO_CH(1),  0,   60, 76 },  /* both   */
        { 250, 2, 50, 0,        0,                    1,   66, 78 },  /* I inverted */
    };
    int ok = 1;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        ok &= run(&cases[i]);

    /* derived-lead identities: Einthoven I + III = II, aVR + aVL + aVF = 0 */
    float I = 0.7f, II = 1.2f;
    float s1 = lead_value(LEAD_I, I, II) + lead_value(LEAD_III, I, II) - lead_value(LEAD_II, I, II);
    float s2 = lead_value(LEAD_AVR, I, II) + lead_value(LEAD_AVL, I, II) + lead_value(LEAD_AVF, I, II);
    int id_ok = fabsf(s1) < 1e-6f && fabsf(s2) < 1e-6f;
    printf("lead identities: I+III-II=%g aVR+aVL+aVF=%g  %s\n", s1, s2, id_ok ? "ok" : "FAIL");
    ok &= id_ok;

    printf("%s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

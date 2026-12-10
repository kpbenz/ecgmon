/*
 * dsp.h - multi-lead ECG filtering and QRS / heart-rate detection
 *
 *________________________________________________________________________________________________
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
#ifndef ECGMON_DSP_H
#define ECGMON_DSP_H

#include <stdint.h>

#include "spsc.h"          /* ECG_MAX_CH, LO_* flags */

typedef struct
{
    double b0, b1, b2, a1, a2; /* normalised, a0 = 1 */
    double s1, s2; /* DF-II transposed state */
    int on;
} biquad_t;

/* ---- single-lead QRS detector (Pan-Tompkins style) -------------------- */

#define QRS_HIST_LEN  512        /* filtered-signal history for R search */
#define QRS_MWI_MAX   256

typedef struct
{
    float fs;
    biquad_t bp; /* 5..15 Hz QRS emphasis band-pass      */
    double d[5]; /* derivative taps                      */
    double mwi_buf[QRS_MWI_MAX];
    double mwi_sum;
    int mwi_len, mwi_pos;
    double m1, m2; /* previous two MWI outputs             */

    double spki, npki, thr;
    int learning; /* samples left in learning phase       */
    double learn_max, learn_sum;
    int learn_n;

    float hist[QRS_HIST_LEN]; /* filtered input, indexed by abs. n    */
    int64_t last_beat; /* abs. sample index of last R, -1      */
    int64_t last_timeout; /* for adaptive threshold decay         */
} qrs_t;

/* ---- per-lead chain --------------------------------------------------- */

typedef struct
{
    biquad_t hp, notch, lp; /* "monitor" chain, user-configurable   */
    double dc_x1, dc_y1; /* 0.05 Hz DC blocker for "raw" view    */
    double sign; /* +1, or -1 if the board is reversed   */
    int primed; /* 0 after start-up / leads-off         */
    qrs_t qrs; /* this lead's own beat detector        */
} dsp_chan_t;

#define DSP_RR_HIST 5

typedef struct
{
    float fs;
    float board_gain;
    int nch;
    double dc_r;
    dsp_chan_t ch[ECG_MAX_CH];
    int64_t abs_n; /* samples seen, including leads-off    */

    /* beats fused across leads */
    int64_t last_beat; /* abs. index of last accepted R, -1    */
    int skip_rr; /* next RR spans an all-leads-off gap   */
    float rr[DSP_RR_HIST]; /* seconds                              */
    int rr_count, rr_pos;
} dsp_t;

typedef struct
{
    float mv_filt[ECG_MAX_CH]; /* electrode mV after monitor filters   */
    float mv_wide[ECG_MAX_CH]; /* electrode mV, DC-blocked only        */
    int beat; /* 1 if an R peak was confirmed         */
    int64_t beat_index; /* absolute sample index of that peak   */
} dsp_out_t;

/* invert_mask bit c flips channel c (board wired with RA/LA swapped). */
void dsp_init(dsp_t *d, float fs, float board_gain, int nch, float hp_hz, float notch_hz, float lp_hz, uint32_t invert_mask);
/* Process one sample set (volts at ADC per channel). A channel whose
 * LO_CH(c) bit is set is held at 0 and its detector restarts later. */
void dsp_step(dsp_t *d, const float *volts, uint32_t lo_flags, dsp_out_t *out);
float dsp_heart_rate(const dsp_t *d);
void dsp_set_notch(dsp_t *d, float notch_hz);

#endif

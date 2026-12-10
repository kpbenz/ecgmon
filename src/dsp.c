/*
 * dsp.c - multi-lead ECG filtering and QRS / heart-rate detection
 **
 * Monitor chain (per lead, per sample):
 *   volts -> mV at electrodes (/ board gain)
 *         -> 2nd-order Butterworth high-pass (baseline wander, DC offset)
 *         -> mains notch (50 Hz in NZ/AU, 60 Hz elsewhere)
 *         -> 2nd-order Butterworth low-pass (EMG / noise)
 *
 * The filters are primed to their steady state on the first sample and
 * after every leads-off event, so the 1.65 V DC offset of the AD8232
 * output does not produce a multi-second high-pass transient.
 *
 * QRS detection follows the Pan-Tompkins structure: 5-15 Hz band-pass,
 * 5-point derivative, squaring, 150 ms moving-window integration, then
 * adaptive signal/noise peak thresholds with a 250 ms refractory period.
 * Each lead has its own detector; their beats are fused (a beat from
 * either lead counts, duplicates within the 250 ms refractory period are
 * merged), so heart rate keeps running from one lead while an electrode
 * on the other is off, and a detector only re-learns for its own lead.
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
#include <stdlib.h>
#include <string.h>

#include "dsp.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_SQRT1_2
#define M_SQRT1_2 0.70710678118654752440
#endif

/* ---- biquads (RBJ audio-EQ cookbook) ----------------------------------- */

enum
{
  BQ_LP, BQ_HP, BQ_NOTCH, BQ_BP
};

static void bq_design(biquad_t *q, int type, double fs, double f0, double Q)
{
  memset (q, 0, sizeof(*q));
  if (f0 <= 0.0 || f0 >= 0.45 * fs)
    return; /* disabled */
  double w0 = 2.0 * M_PI * f0 / fs;
  double c = cos (w0), s = sin (w0), alpha = s / (2.0 * Q);
  double b0, b1, b2, a0 = 1.0 + alpha, a1 = -2.0 * c, a2 = 1.0 - alpha;
  switch (type)
  {
    case BQ_LP:
      b0 = (1 - c) / 2;
      b1 = 1 - c;
      b2 = (1 - c) / 2;
      break;
    case BQ_HP:
      b0 = (1 + c) / 2;
      b1 = -(1 + c);
      b2 = (1 + c) / 2;
      break;
    case BQ_NOTCH:
      b0 = 1;
      b1 = -2 * c;
      b2 = 1;
      break;
    default:
      b0 = alpha;
      b1 = 0;
      b2 = -alpha;
      break;
  }
  q->b0 = b0 / a0;
  q->b1 = b1 / a0;
  q->b2 = b2 / a0;
  q->a1 = a1 / a0;
  q->a2 = a2 / a0;
  q->on = 1;
}

static inline double bq_step(biquad_t *q, double x)
{
  if (!q->on)
    return x;
  double y = q->b0 * x + q->s1;
  q->s1 = q->b1 * x - q->a1 * y + q->s2;
  q->s2 = q->b2 * x - q->a2 * y;
  return y;
}

/* Set state as if input u had been applied forever; returns the output. */
static double bq_prime(biquad_t *q, double u)
{
  if (!q->on)
    return u;
  double den = 1.0 + q->a1 + q->a2;
  double h = (den != 0.0) ? (q->b0 + q->b1 + q->b2) / den : 0.0;
  double y = h * u;
  q->s2 = q->b2 * u - q->a2 * y;
  q->s1 = q->b1 * u - q->a1 * y + q->s2;
  return y;
}

/* ---- single-lead QRS detector ------------------------------------------ */

/* (Re)start: clear filter state and learn thresholds for the next 2 s. */
static void qrs_restart(qrs_t *q)
{
  q->bp.s1 = q->bp.s2 = 0.0;
  memset (q->d, 0, sizeof(q->d));
  memset (q->mwi_buf, 0, sizeof(q->mwi_buf));
  q->mwi_sum = 0.0;
  q->mwi_pos = 0;
  q->m1 = q->m2 = 0.0;
  q->spki = q->npki = q->thr = 0.0;
  q->learn_max = q->learn_sum = 0.0;
  q->learn_n = 0;
  q->learning = (int) (2.0f * q->fs);
  q->last_beat = -1;
  q->last_timeout = 0;
}

static void qrs_init(qrs_t *q, float fs)
{
  memset (q, 0, sizeof(*q));
  q->fs = fs;
  bq_design (&q->bp, BQ_BP, fs, 10.0, 0.9); /* ~5..16 Hz */
  q->mwi_len = (int) (0.150f * fs + 0.5f);
  if (q->mwi_len < 1)
    q->mwi_len = 1;
  if (q->mwi_len > QRS_MWI_MAX)
    q->mwi_len = QRS_MWI_MAX;
  qrs_restart (q);
}

/* Locate the R peak: largest |x| in the last (mwi_len + 50 ms) samples
 * before the MWI peak at absolute index pk (now = current index). */
static int64_t qrs_locate_r(const qrs_t *q, int64_t pk, int64_t now)
{
  int span = q->mwi_len + (int) (0.05f * q->fs);
  if (span >= QRS_HIST_LEN)
    span = QRS_HIST_LEN - 1;
  int64_t best = pk;
  float bestv = -1.0f;
  for (int i = 0; i < span; i++)
  {
    int64_t k = pk - i;
    if (k < 0 || now - k >= QRS_HIST_LEN)
      break;
    float v = fabsf (q->hist[k % QRS_HIST_LEN]);
    if (v > bestv)
    {
      bestv = v;
      best = k;
    }
  }
  return best;
}

/* Feed sample x (filtered mV) at absolute index n. Returns 1 and sets
 * *r to the R-peak index when a beat is confirmed. */
static int qrs_step(qrs_t *q, float x, int64_t n, int64_t *r)
{
  q->hist[n % QRS_HIST_LEN] = x;

  double b = bq_step (&q->bp, x);
  memmove (&q->d[1], &q->d[0], 4 * sizeof(double));
  q->d[0] = b;
  double der = (2.0 * q->d[0] + q->d[1] - q->d[3] - 2.0 * q->d[4]) * (q->fs / 8.0);
  double sq = der * der;
  q->mwi_sum += sq - q->mwi_buf[q->mwi_pos];
  q->mwi_buf[q->mwi_pos] = sq;
  q->mwi_pos = (q->mwi_pos + 1) % q->mwi_len;
  double m = q->mwi_sum / q->mwi_len;
  if (m < 0.0)
    m = 0.0; /* rounding guard */

  int beat = 0;

  if (q->learning > 0)
  {
    if (m > q->learn_max)
      q->learn_max = m;
    q->learn_sum += m;
    q->learn_n++;
    if (--q->learning == 0)
    {
      q->spki = q->learn_max / 3.0;
      q->npki = 0.5 * q->learn_sum / (q->learn_n ? q->learn_n : 1);
      q->thr = q->npki + 0.25 * (q->spki - q->npki);
      q->last_timeout = n;
    }
  }
  else
  {
    /* local maximum of the MWI output at n-1 */
    if (q->m1 > q->m2 && q->m1 >= m)
    {
      double pk_v = q->m1;
      int64_t pk_n = n - 1;
      int refractory = q->last_beat >= 0 && (pk_n - q->last_beat) < (int64_t) (0.25f * q->fs);
      if (pk_v > q->thr && !refractory)
      {
        *r = qrs_locate_r (q, pk_n, n);
        q->last_beat = *r;
        q->last_timeout = n;
        q->spki = 0.125 * pk_v + 0.875 * q->spki;
        beat = 1;
      }
      else if (!refractory)
      {
        q->npki = 0.125 * pk_v + 0.875 * q->npki;
      }
      q->thr = q->npki + 0.25 * (q->spki - q->npki);
    }

    /* No beat for a long time: decay the signal level so a smaller
     * QRS (electrode moved, gain changed) is picked up again. */
    if (n - q->last_timeout > (int64_t) (2.0f * q->fs))
    {
      q->spki = 0.5 * q->spki + 0.5 * q->npki;
      q->thr = q->npki + 0.25 * (q->spki - q->npki);
      q->last_timeout = n;
    }
  }

  q->m2 = q->m1;
  q->m1 = m;
  return beat;
}

static int cmp_float(const void *a, const void *b)
{
  float x = *(const float*) a, y = *(const float*) b;
  return (x > y) - (x < y);
}

/* ---- public chain ------------------------------------------------------- */

void dsp_init(dsp_t *d, float fs, float board_gain, int nch, float hp_hz, float notch_hz, float lp_hz, uint32_t invert_mask)
{
  memset (d, 0, sizeof(*d));
  d->fs = fs;
  d->board_gain = board_gain > 0.0f ? board_gain : 1100.0f;
  d->nch = nch < 1 ? 1 : (nch > ECG_MAX_CH ? ECG_MAX_CH : nch);
  if (hp_hz < 0.05f)
    hp_hz = 0.05f; /* always remove DC */
  for (int c = 0; c < d->nch; c++)
  {
    dsp_chan_t *ch = &d->ch[c];
    bq_design (&ch->hp, BQ_HP, fs, hp_hz, M_SQRT1_2);
    bq_design (&ch->notch, BQ_NOTCH, fs, notch_hz, 8.0);
    bq_design (&ch->lp, BQ_LP, fs, lp_hz, M_SQRT1_2);
    ch->sign = (invert_mask & (1u << c)) ? -1.0 : 1.0;
    qrs_init (&ch->qrs, fs);
  }
  d->dc_r = 1.0 - 2.0 * M_PI * 0.05 / fs;
  d->last_beat = -1;
}

void dsp_set_notch(dsp_t *d, float notch_hz)
{
  for (int c = 0; c < d->nch; c++)
  {
    bq_design (&d->ch[c].notch, BQ_NOTCH, d->fs, notch_hz, 8.0);
    d->ch[c].primed = 0;
  }
}

static void accept_beat(dsp_t *d, int64_t r, dsp_out_t *out)
{
  /* the other lead already reported this beat */
  if (d->last_beat >= 0 && llabs (r - d->last_beat) < (int64_t) (0.25f * d->fs))
    return;
  if (r < d->last_beat)
    return;
  if (d->last_beat >= 0 && !d->skip_rr)
  {
    float rr = (float) (r - d->last_beat) / d->fs;
    if (rr >= 0.25f && rr <= 2.5f)
    {
      d->rr[d->rr_pos] = rr;
      d->rr_pos = (d->rr_pos + 1) % DSP_RR_HIST;
      if (d->rr_count < DSP_RR_HIST)
        d->rr_count++;
    }
  }
  d->skip_rr = 0;
  d->last_beat = r;
  out->beat = 1;
  out->beat_index = r;
}

void dsp_step(dsp_t *d, const float *volts, uint32_t lo_flags, dsp_out_t *out)
{
  const int64_t n = d->abs_n++;
  int active = 0;
  out->beat = 0;
  out->beat_index = -1;

  for (int c = 0; c < ECG_MAX_CH; c++)
  {
    out->mv_filt[c] = out->mv_wide[c] = 0.0f;
    if (c >= d->nch)
      continue;
    dsp_chan_t *ch = &d->ch[c];

    if (lo_flags & LO_CH(c))
    {
      /* The AD8232 output rails when an electrode is off: hold the
       * trace flat; re-prime and re-learn on reconnection. */
      ch->primed = 0;
      continue;
    }
    active++;

    double mv = ch->sign * (double) volts[c] * 1000.0 / d->board_gain;
    if (!ch->primed)
    {
      double y = bq_prime (&ch->hp, mv);
      y = bq_prime (&ch->notch, y);
      bq_prime (&ch->lp, y);
      ch->dc_x1 = mv;
      ch->dc_y1 = 0.0;
      qrs_restart (&ch->qrs);
      ch->primed = 1;
    }
    double y = bq_step (&ch->hp, mv);
    y = bq_step (&ch->notch, y);
    y = bq_step (&ch->lp, y);

    double w = mv - ch->dc_x1 + d->dc_r * ch->dc_y1;
    ch->dc_x1 = mv;
    ch->dc_y1 = w;

    out->mv_filt[c] = (float) y;
    out->mv_wide[c] = (float) w;

    int64_t r;
    if (qrs_step (&ch->qrs, (float) y, n, &r))
      accept_beat (d, r, out);
  }

  if (!active)
    d->skip_rr = 1; /* RR across a total signal gap is meaningless */
}

float dsp_heart_rate(const dsp_t *d)
{
  if (d->rr_count < 2 || d->last_beat < 0)
    return 0.0f;
  if (d->abs_n - d->last_beat > (int64_t) (3.0f * d->fs))
    return 0.0f; /* asystole / signal lost */
  float tmp[DSP_RR_HIST];
  memcpy (tmp, d->rr, sizeof(float) * (size_t) d->rr_count);
  qsort (tmp, (size_t) d->rr_count, sizeof(float), cmp_float);
  float med = tmp[d->rr_count / 2];
  return med > 0.0f ? 60.0f / med : 0.0f;
}

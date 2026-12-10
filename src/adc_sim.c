/*
 * adc_sim.c - synthetic two-lead ECG source (no hardware needed)
 *
 * Each beat is a sum of Gaussians (P, Q, R, S, T) placed around the R
 * peak, with separate amplitudes for Lead I (LA-RA) and Lead II (LL-RA)
 * roughly matching a normal +60 degree frontal axis, so the derived
 * Lead III (= II - I) and augmented leads also look plausible.
 * Heart rate drifts slowly around 72 bpm with respiratory variation.
 * Baseline wander, 50 Hz hum and noise are added, then each lead is
 * scaled like an AD8232 board (gain, Vs/2 offset), clipped to 0..3.3 V
 * and quantised to 10 bits so it looks like MCP3008 data.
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
#include <stdint.h>
#include <stdlib.h>

#include "adc.h"
#include "spsc.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct
{
  double fs;
  double gain;
  uint64_t n; /* sample counter                      */
  double r0, r1; /* previous and next R-peak times (s)  */
  uint32_t rng;
} sim_t;

/* amplitude in mV for Lead I and Lead II, centre (s), width (s) */
static const struct
{
  double a[2], t_s, w_s;
} waves[] =
  {
    {
      { 0.08, 0.15 },
      -0.200, 0.025 }, /* P */
      {
        { -0.06, -0.10 },
        -0.035, 0.010 }, /* Q */
      {
        { 0.70, 1.20 },
        0.000, 0.011 }, /* R */
      {
        { -0.18, -0.22 },
        0.035, 0.012 }, /* S */
      {
        { 0.20, 0.32 },
        0.260, 0.045 }, /* T */
  };

static double frand(sim_t *s) /* uniform 0..1, xorshift32 */
{
  s->rng ^= s->rng << 13;
  s->rng ^= s->rng >> 17;
  s->rng ^= s->rng << 5;
  return (double) s->rng / 4294967296.0;
}

static double beat_mv(double dt, int lead)
{
  double v = 0.0;
  for (size_t i = 0; i < sizeof(waves) / sizeof(waves[0]); i++)
  {
    double x = (dt - waves[i].t_s) / waves[i].w_s;
    v += waves[i].a[lead] * exp (-0.5 * x * x);
  }
  return v;
}

static double next_rr(sim_t *s, double t)
{
  double bpm = 72.0 + 4.0 * sin (2.0 * M_PI * 0.25 * t) /* respiration */
  + 6.0 * sin (2.0 * M_PI * 0.01 * t) /* slow drift  */
  + 2.0 * (frand (s) - 0.5);
  return 60.0 / bpm;
}

static int sim_read(adc_t *a, float *volts)
{
  sim_t *s = a->priv;
  double t = (double) s->n++ / s->fs;

  while (t >= s->r1)
  {
    s->r0 = s->r1;
    s->r1 += next_rr (s, s->r1);
  }

  double hum = 0.04 * sin (2.0 * M_PI * 50.0 * t); /* common to both */
  double wander = 0.20 * sin (2.0 * M_PI * 0.30 * t);
  for (int c = 0; c < a->nch; c++)
  {
    double mv = beat_mv (t - s->r0, c) + beat_mv (t - s->r1, c);
    mv += wander * (c ? 0.7 : 1.0);
    mv += hum;
    mv += 0.03 * (frand (s) + frand (s) - 1.0);
    double v = 1.65 + mv * 1e-3 * s->gain; /* AD8232 output */
    if (v < 0.0)
      v = 0.0;
    if (v > 3.3)
      v = 3.3;
    double lsb = 3.3 / 1024.0;
    volts[c] = (float) (floor (v / lsb) * lsb);
  }
  return 0;
}

static void sim_close(adc_t *a)
{
  free (a->priv);
  free (a);
}

adc_t* adc_open_sim(int fs, float board_gain, int nch)
{
  if (nch < 1 || nch > ECG_MAX_CH)
    return NULL;
  adc_t *a = calloc (1, sizeof(*a));
  sim_t *s = calloc (1, sizeof(*s));
  if (!a || !s)
  {
    free (a);
    free (s);
    return NULL;
  }
  s->fs = fs;
  s->gain = board_gain;
  s->rng = 0x12345678u;
  s->r0 = -1.0;
  s->r1 = 0.6;
  a->name = "SIM";
  a->nch = nch;
  a->read = sim_read;
  a->close = sim_close;
  a->priv = s;
  return a;
}

/*
 * spsc.h - lock-free single-producer / single-consumer ring of ECG samples
 *
 * Producer: the real-time sampling thread.  Consumer: the UI thread.
 * The producer never blocks; if the UI falls behind by more than the
 * ring capacity, new samples are dropped and counted.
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
#ifndef ECGMON_SPSC_H
#define ECGMON_SPSC_H

#include <stdatomic.h>
#include <stdint.h>

#define SPSC_CAPACITY 8192u               /* power of two, ~16 s @ 500 Hz */

#define ECG_MAX_CH 2                      /* AD8232 boards / ADC channels */

/* Lead-off flags: two bits per channel (one AD8232 board per channel). */
#define LO_PLUS_CH(c)   (1u << (2 * (c)))      /* +IN electrode off       */
#define LO_MINUS_CH(c)  (2u << (2 * (c)))      /* -IN electrode off       */
#define LO_CH(c)        (3u << (2 * (c)))
#define LO_PLUS   LO_PLUS_CH(0)
#define LO_MINUS  LO_MINUS_CH(0)

typedef struct
{
    float volts[ECG_MAX_CH]; /* voltage at each ADC input            */
    uint32_t flags; /* LO_*_CH bits                         */
} ecg_sample_t;

typedef struct
{
    ecg_sample_t buf[SPSC_CAPACITY];_Atomic
    uint32_t head; /* written by producer  */
    _Atomic
    uint32_t tail; /* written by consumer  */
    _Atomic
    uint32_t dropped;
} spsc_ring_t;

static inline void spsc_init(spsc_ring_t *r)
{
  atomic_store (&r->head, 0);
  atomic_store (&r->tail, 0);
  atomic_store (&r->dropped, 0);
}

static inline int spsc_push(spsc_ring_t *r, const ecg_sample_t *s)
{
  uint32_t h = atomic_load_explicit (&r->head, memory_order_relaxed);
  uint32_t t = atomic_load_explicit (&r->tail, memory_order_acquire);
  if (h - t >= SPSC_CAPACITY)
  {
    atomic_fetch_add_explicit (&r->dropped, 1, memory_order_relaxed);
    return 0;
  }
  r->buf[h & (SPSC_CAPACITY - 1)] = *s;
  atomic_store_explicit (&r->head, h + 1, memory_order_release);
  return 1;
}

static inline int spsc_pop(spsc_ring_t *r, ecg_sample_t *s)
{
  uint32_t t = atomic_load_explicit (&r->tail, memory_order_relaxed);
  uint32_t h = atomic_load_explicit (&r->head, memory_order_acquire);
  if (t == h)
    return 0;
  *s = r->buf[t & (SPSC_CAPACITY - 1)];
  atomic_store_explicit (&r->tail, t + 1, memory_order_release);
  return 1;
}

#endif

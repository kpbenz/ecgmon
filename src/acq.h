/*
 * acq.h - real-time sampling thread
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
#ifndef ECGMON_ACQ_H
#define ECGMON_ACQ_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#include "adc.h"
#include "leadoff.h"
#include "spsc.h"

typedef struct
{
    /* inputs (set before acq_start) */
    adc_t *adc;
    leadoff_t *lo;
    spsc_ring_t *ring;
    int fs;
    int prio; /* SCHED_FIFO priority, 0 = inherit */

    /* statistics (read by the UI thread) */
    _Atomic
    uint64_t samples;_Atomic
    uint64_t read_errors;_Atomic
    uint64_t overruns; /* deadline missed by > 1 period     */
    _Atomic
    int64_t late_max_ns; /* worst wake-up lateness, resettable */

    /* private */
    _Atomic
    int run;
    pthread_t thread;
    int started;
} acq_t;

int acq_start(acq_t *a);
void acq_stop(acq_t *a);

/* Return worst wake-up lateness since the previous call, in us. */
double acq_take_late_max_us(acq_t *a);

#endif

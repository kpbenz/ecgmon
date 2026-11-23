/*
 * acq.h - real-time sampling thread
 */
#ifndef ECGMON_ACQ_H
#define ECGMON_ACQ_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#include "adc.h"
#include "leadoff.h"
#include "spsc.h"

typedef struct {
    /* inputs (set before acq_start) */
    adc_t       *adc;
    leadoff_t   *lo;
    spsc_ring_t *ring;
    int          fs;
    int          prio;          /* SCHED_FIFO priority, 0 = inherit */

    /* statistics (read by the UI thread) */
    _Atomic uint64_t samples;
    _Atomic uint64_t read_errors;
    _Atomic uint64_t overruns;      /* deadline missed by > 1 period     */
    _Atomic int64_t  late_max_ns;   /* worst wake-up lateness, resettable */

    /* private */
    _Atomic int  run;
    pthread_t    thread;
    int          started;
} acq_t;

int  acq_start(acq_t *a);
void acq_stop(acq_t *a);

/* Return worst wake-up lateness since the previous call, in us. */
double acq_take_late_max_us(acq_t *a);

#endif

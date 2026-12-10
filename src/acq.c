/*
 * acq.c - fixed-rate sampling thread
 *
 * Wakes on absolute CLOCK_MONOTONIC deadlines (no cumulative drift),
 * reads one sample per ADC channel (one per lead) plus the lead-off pins and pushes them into the
 * lock-free ring.  Runs SCHED_FIFO so the UI and the desktop can never
 * delay it.  If a deadline is missed by more than one whole period the
 * schedule is re-anchored and the event is counted as an overrun.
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
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "acq.h"

#define NSEC_PER_SEC 1000000000LL

static inline int64_t ts_ns(const struct timespec *t)
{
  return (int64_t) t->tv_sec * NSEC_PER_SEC + t->tv_nsec;
}

static inline void ts_set(struct timespec *t, int64_t ns)
{
  t->tv_sec = (time_t) (ns / NSEC_PER_SEC);
  t->tv_nsec = (long) (ns % NSEC_PER_SEC);
}

static void* acq_thread(void *arg)
{
  acq_t *a = arg;
  const int64_t period = NSEC_PER_SEC / a->fs;
  struct timespec ts;

  clock_gettime (CLOCK_MONOTONIC, &ts);
  int64_t deadline = ts_ns (&ts) + period;

  while (atomic_load_explicit (&a->run, memory_order_relaxed))
  {
    ts_set (&ts, deadline);
    int rc;
    do
    {
      rc = clock_nanosleep (CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
    }
    while (rc == EINTR && atomic_load (&a->run));

    clock_gettime (CLOCK_MONOTONIC, &ts);
    int64_t now = ts_ns (&ts);
    int64_t late = now - deadline;
    if (late > atomic_load_explicit (&a->late_max_ns, memory_order_relaxed))
      atomic_store_explicit (&a->late_max_ns, late, memory_order_relaxed);

    ecg_sample_t s;
    memset (&s, 0, sizeof(s));
    if (a->adc->read (a->adc, s.volts) != 0)
      atomic_fetch_add (&a->read_errors, 1);
    s.flags = leadoff_read (a->lo);
    spsc_push (a->ring, &s);
    atomic_fetch_add_explicit (&a->samples, 1, memory_order_relaxed);

    deadline += period;
    if (now - deadline > period)
    { /* fell behind: re-anchor */
      atomic_fetch_add (&a->overruns, 1);
      deadline = now + period;
    }
  }
  return NULL ;
}

int acq_start(acq_t *a)
{
  pthread_attr_t attr;
  pthread_attr_init (&attr);

  if (a->prio > 0)
  {
    struct sched_param sp;
    memset (&sp, 0, sizeof(sp));
    sp.sched_priority = a->prio;
    pthread_attr_setinheritsched (&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy (&attr, SCHED_FIFO);
    pthread_attr_setschedparam (&attr, &sp);
  }

  atomic_store (&a->run, 1);
  int rc = pthread_create (&a->thread, &attr, acq_thread, a);
  if (rc == EPERM && a->prio > 0)
  {
    fprintf (stderr, "acq: no permission for SCHED_FIFO %d, "
             "falling back to default priority\n",
             a->prio);
    pthread_attr_setinheritsched (&attr, PTHREAD_INHERIT_SCHED);
    rc = pthread_create (&a->thread, &attr, acq_thread, a);
  }
  pthread_attr_destroy (&attr);
  if (rc != 0)
  {
    fprintf (stderr, "acq: pthread_create: %s\n", strerror (rc));
    return -1;
  }
#ifdef __QNX__
  pthread_setname_np (a->thread, "ecg-acq");
#endif
  a->started = 1;
  return 0;
}

void acq_stop(acq_t *a)
{
  if (!a->started)
    return;
  atomic_store (&a->run, 0);
  pthread_join (a->thread, NULL);
  a->started = 0;
}

double acq_take_late_max_us(acq_t *a)
{
  int64_t v = atomic_exchange (&a->late_max_ns, 0);
  return (double) v / 1000.0;
}

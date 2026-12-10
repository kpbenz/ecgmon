/*
 * ecgmon - ECG monitor for QNX SDP 8.0 on Raspberry Pi 4
 *
 * Sensors: one or two Duinotech ECG Heart Rate Sensor Kits (AD8232
 * front end), one board per lead:
 *     board A: Lead I  = LA - RA  -> ADC ch0, LO+/LO- on GPIO23/24
 *     board B: Lead II = LL - RA  -> ADC ch1, LO+/LO- on GPIO5/6
 * through a small ADC (MCP3008 on SPI0).
 * Lead III and aVR/aVL/aVF are derived from I and II.
 *
 * Threads:
 *   ecg-acq (SCHED_FIFO) : fixed-rate ADC + lead-off sampling -> SPSC ring
 *   main                 : DSP, QRS/HR, rendering, keyboard
 *
 * NOT A MEDICAL DEVICE. For hobby / educational use only.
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
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "acq.h"
#include "adc.h"
#include "config.h"
#include "display.h"
#include "dsp.h"
#include "leadoff.h"
#include "render.h"
#include "spsc.h"

#define ECGMON_VERSION "1.2.0"

static volatile sig_atomic_t g_quit = 0;
static void on_signal(int sig)
{
  (void) sig;
  g_quit = 1;
}

static double now_s(void)
{
  struct timespec ts;
  clock_gettime (CLOCK_MONOTONIC, &ts);
  return (double) ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void sleep_until(double t)
{
  struct timespec ts;
  ts.tv_sec = (time_t) t;
  ts.tv_nsec = (long) ((t - (double) ts.tv_sec) * 1e9);
  while (clock_nanosleep (CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR && !g_quit)
    ;
}

static void usage(const char *prog)
{
  printf ("ecgmon %s - ECG monitor for QNX 8 / Raspberry Pi 4 + AD8232\n"
          "usage: %s [options]\n"
          "  -a adc      mcp3008 | sim          (default mcp3008)\n"
          "  -N n        leads measured: 1 (I) or 2 (I + II)   (default 2)\n"
          "  -c a[,b]    ADC channels for Lead I[,II] board OUTPUTs (default 0,1)\n"
          "  -V volts    MCP3008 Vref (default 3.3)\n"
          "  -r hz       sample rate (default 250)\n"
          "  -p prio     SCHED_FIFO priority of the sampling thread (default 50, 0=off)\n"
          "  -l list     LO+,LO- GPIOs per board: I then II (default 23,24,5,6), or 'none'\n"
          "  -I list     invert these leads, e.g. -I 1 (Lead II board wired reversed)\n"
          "  -g gain     AD8232 board gain V/V (default 1100)\n"
          "  -H hz       high-pass cut-off (default 0.5, min 0.05)\n"
          "  -L hz       low-pass cut-off (default 40, 0=off)\n"
          "  -n hz       mains notch 50|60|0 (default 50)\n"
          "  -D name     display backend: %s\n"
          "  -W WxH      window size (default: full display)\n"
          "  -F fps      frame rate (default 30)\n"
          "  -z order    Screen window z-order (default 10)\n"
          "  -m mode     scroll | sweep (default scroll)\n"
          "  -s mm/s     paper speed 12.5|25|50 (default 25)\n"
          "  -G mm/mV    gain 2.5|5|10|20|40, 0 = auto-fit (default 0)\n"
          "  -S n        leads shown: 2 (I,II) | 3 (+III) | 6 (+aVR,aVL,aVF) (default 2)\n"
          "  -o file     log samples to CSV\n"
          "  -x file     write a PPM screenshot on exit\n"
          "  -t sec      exit after this many seconds\n"
          "  -v          verbose: print statistics every 5 s\n"
          "Keys: q/Esc quit, space freeze, +/- gain, a auto gain, [ ] speed,\n"
          "      l lead set (2/3/6), m mode, f filter, n notch, s snapshot\n"
          "NOT A MEDICAL DEVICE.\n",
          ECGMON_VERSION, prog, display_backends ());
}

static int parse_args(int argc, char **argv, ecg_config_t *c)
{
  *c = (ecg_config_t
        )
          { .adc = ADC_MCP3008, .adc_dev = NULL, .nch = 2, .adc_ch =
            { 0, 1 },
            .vref = 3.3f, .fs = 250, .acq_prio = 50, .lo_gpio = { 23, 24, 5, 6 },
            .board_gain = 1100.0f, .hp_hz = 0.5f, .lp_hz = 40.0f, .notch_hz = 50.0f, .display = NULL, .width = 0, .height = 0,
            .fps = 30, .zorder = 10, .view = VIEW_SCROLL, .speed_mm_s = 25.0f, .gain_mm_mv = 0.0f, .leadset = 2, };
  int opt;
  while ((opt = getopt (argc, argv, "a:d:N:c:V:r:p:l:I:g:H:L:n:D:W:F:z:m:s:G:S:o:x:t:vh")) != -1)
  {
    switch (opt)
    {
      case 'a':
        if (!strcmp (optarg, "mcp3008"))
          c->adc = ADC_MCP3008;
        else if (!strcmp (optarg, "sim"))
          c->adc = ADC_SIM;
        else
        {
          fprintf (stderr, "unknown ADC '%s'\n", optarg);
          return -1;
        }
        break;
      case 'd':
        c->adc_dev = optarg;
        break;
      case 'N':
        c->nch = atoi (optarg);
        break;
      case 'c':
        {
          int n = sscanf (optarg, "%d,%d", &c->adc_ch[0], &c->adc_ch[1]);
          if (n < 1)
          {
            fprintf (stderr, "-c expects a[,b]\n");
            return -1;
          }
          break;
        }
      case 'V':
        c->vref = strtof (optarg, NULL);
        break;
      case 'r':
        c->fs = atoi (optarg);
        break;
      case 'p':
        c->acq_prio = atoi (optarg);
        break;
      case 'l':
        for (int i = 0; i < 2 * ECG_MAX_CH; i++)
          c->lo_gpio[i] = -1;
        if (strcmp (optarg, "none") != 0)
        {
          int *g = c->lo_gpio;
          int n = sscanf (optarg, "%d,%d,%d,%d", &g[0], &g[1], &g[2], &g[3]);
          if (n != 2 && n != 4)
          {
            fprintf (stderr, "-l expects p,n[,p2,n2] or none\n");
            return -1;
          }
        }
        break;
      case 'I':
        {
          char *save = NULL, *tok, *dup = strdup (optarg);
          for (tok = strtok_r (dup, ",", &save); tok; tok = strtok_r (NULL, ",", &save))
          {
            int ch = atoi (tok);
            if (ch < 0 || ch >= ECG_MAX_CH)
            {
              fprintf (stderr, "-I: lead 0 or 1\n");
              free (dup);
              return -1;
            }
            c->invert_mask |= 1u << ch;
          }
          free (dup);
          break;
        }
      case 'g':
        c->board_gain = strtof (optarg, NULL);
        break;
      case 'H':
        c->hp_hz = strtof (optarg, NULL);
        break;
      case 'L':
        c->lp_hz = strtof (optarg, NULL);
        break;
      case 'n':
        c->notch_hz = strtof (optarg, NULL);
        break;
      case 'D':
        c->display = optarg;
        break;
      case 'W':
        if (sscanf (optarg, "%dx%d", &c->width, &c->height) != 2)
        {
          fprintf (stderr, "-W expects WxH\n");
          return -1;
        }
        break;
      case 'F':
        c->fps = atoi (optarg);
        break;
      case 'z':
        c->zorder = atoi (optarg);
        break;
      case 'm':
        c->view = !strcmp (optarg, "sweep") ? VIEW_SWEEP : VIEW_SCROLL;
        break;
      case 's':
        c->speed_mm_s = strtof (optarg, NULL);
        break;
      case 'G':
        c->gain_mm_mv = strtof (optarg, NULL);
        break;
      case 'S':
        c->leadset = atoi (optarg);
        break;
      case 'o':
        c->csv_path = optarg;
        break;
      case 'x':
        c->snapshot_path = optarg;
        break;
      case 't':
        c->duration_s = strtod (optarg, NULL);
        break;
      case 'v':
        c->verbose = 1;
        break;
      case 'h':
        usage (argv[0]);
        exit (0);
      default:
        usage (argv[0]);
        return -1;
    }
  }
  if (c->fs < 50 || c->fs > 2000)
  {
    fprintf (stderr, "-r must be 50..2000 Hz\n");
    return -1;
  }
  if (c->fps < 1 || c->fps > 120)
    c->fps = 30;
  if (c->nch < 1 || c->nch > ECG_MAX_CH)
  {
    fprintf (stderr, "-N must be 1 or 2\n");
    return -1;
  }
  if (!c->adc_dev)
    c->adc_dev = "/dev/io-spi/spi0/dev0";
  return 0;
}

static void snapshot(render_t *r, const render_info_t *info, int w, int h, const char *path)
{
  fb_t fb =
    { calloc ((size_t) w * h, sizeof(uint32_t)), w, h, w };
  if (!fb.px)
    return;
  render_frame (r, &fb, info);
  char auto_name[64];
  if (!path)
  {
    time_t t = time (NULL);
    strftime (auto_name, sizeof(auto_name), "ecgmon-%Y%m%d-%H%M%S.ppm", localtime (&t));
    path = auto_name;
  }
  if (fb_write_ppm (&fb, path) == 0)
    printf ("snapshot written to %s\n", path);
  else
    fprintf (stderr, "snapshot: cannot write %s: %s\n", path, strerror (errno));
  free (fb.px);
}

int main(int argc, char **argv)
{
  ecg_config_t cfg;
  if (parse_args (argc, argv, &cfg) != 0)
    return 2;

  struct sigaction sa;
  memset (&sa, 0, sizeof(sa));
  sa.sa_handler = on_signal;
  sigaction (SIGINT, &sa, NULL);
  sigaction (SIGTERM, &sa, NULL);

  /* ---- acquisition ---- */
  adc_t *adc = NULL;
  switch (cfg.adc)
  {
    case ADC_MCP3008:
      adc = adc_open_mcp3008 (cfg.adc_dev, cfg.adc_ch, cfg.nch, cfg.vref);
      break;
    case ADC_SIM:
      adc = adc_open_sim (cfg.fs, cfg.board_gain, cfg.nch);
      break;
  }
  if (!adc)
    return 1;

  leadoff_t *lo = NULL;
  if (cfg.adc != ADC_SIM)
    lo = leadoff_open (cfg.lo_gpio, cfg.nch);

  static spsc_ring_t ring;
  spsc_init (&ring);

  static acq_t acq;
  acq.adc = adc;
  acq.lo = lo;
  acq.ring = &ring;
  acq.fs = cfg.fs;
  acq.prio = cfg.acq_prio;

  /* ---- display ---- */
  int W = cfg.width, H = cfg.height;
  display_t *disp = display_open (cfg.display, &W, &H, cfg.zorder);
  if (!disp)
  {
    adc->close (adc);
    leadoff_close (lo);
    return 1;
  }
  render_t *rnd = render_create (W, H, (float) cfg.fs, cfg.nch);
  if (!rnd)
  {
    fprintf (stderr, "out of memory\n");
    return 1;
  }
  render_set_speed (rnd, cfg.speed_mm_s);
  render_set_leadset (rnd, cfg.leadset);
  render_set_gain (rnd, cfg.gain_mm_mv);
  render_set_sweep (rnd, cfg.view == VIEW_SWEEP);

  dsp_t dsp;
  dsp_init (&dsp, (float) cfg.fs, cfg.board_gain, cfg.nch, cfg.hp_hz, cfg.notch_hz, cfg.lp_hz, cfg.invert_mask);

  FILE *csv = NULL;
  if (cfg.csv_path)
  {
    csv = fopen (cfg.csv_path, "w");
    if (!csv)
      fprintf (stderr, "csv: cannot open %s: %s\n", cfg.csv_path, strerror (errno));
    else
      fprintf (csv, cfg.nch > 1 ? "t_s,adc_v_I,adc_v_II,I_mv,II_mv,lo_flags,beat\n" : "t_s,adc_v_I,I_mv,lo_flags,beat\n");
  }

  if (cfg.nch > 1)
    printf ("ecgmon %s: ADC %s on %s ch%d (I) ch%d (II), %d Hz, display %s %dx%d, lead-off %s\n",
    ECGMON_VERSION,
            adc->name, cfg.adc == ADC_SIM ? "-" : cfg.adc_dev, cfg.adc_ch[0], cfg.adc_ch[1], cfg.fs, disp->ops->name, W, H,
            lo ? "on" : "off");
  else
    printf ("ecgmon %s: ADC %s on %s ch%d (I), %d Hz, display %s %dx%d, lead-off %s\n",
    ECGMON_VERSION,
            adc->name, cfg.adc == ADC_SIM ? "-" : cfg.adc_dev, cfg.adc_ch[0], cfg.fs, disp->ops->name, W, H, lo ? "on" : "off");

  if (acq_start (&acq) != 0)
    return 1;

  /* ---- UI loop ---- */
  static const float gains[] =
    { 2.5f, 5.0f, 10.0f, 20.0f, 40.0f };
  static const float speeds[] =
    { 12.5f, 25.0f, 50.0f };
  const int ngains = (int) (sizeof(gains) / sizeof(gains[0]));
  int speed_i = 1;
  for (int i = 0; i < 3; i++)
    if (speeds[i] == cfg.speed_mm_s)
      speed_i = i;

  int filter_on = 1, frozen = 0, sweep = cfg.view == VIEW_SWEEP;
  float notch = cfg.notch_hz;
  uint32_t lo_now = 0;
  uint64_t n_samples = 0;
  int64_t last_beat = -1;
  double t0 = now_s (), next_frame = t0, last_stats = t0;
  double late_us_disp = 0.0, late_us_acc = 0.0;
  double frame_dt = 1.0 / cfg.fps;
  render_info_t info;
  memset (&info, 0, sizeof(info));

  while (!g_quit)
  {
    /* drain samples */
    ecg_sample_t s;
    while (spsc_pop (&ring, &s))
    {
      dsp_out_t o;
      dsp_step (&dsp, s.volts, s.flags, &o);
      render_push (rnd, filter_on ? o.mv_filt : o.mv_wide, s.volts, s.flags);
      if (o.beat)
      {
        render_beat (rnd, o.beat_index);
        last_beat = o.beat_index;
      }
      lo_now = s.flags;
      n_samples++;
      if (n_samples % (uint64_t) cfg.fs == 0)
        render_hr_trend (rnd, (s.flags & LO_CH(0)) && (cfg.nch < 2 || (s.flags & LO_CH(1))) ? 0.0f : dsp_heart_rate (&dsp));
      if (csv)
      {
        double ts = (double) (n_samples - 1) / cfg.fs;
        if (cfg.nch > 1)
          fprintf (csv, "%.4f,%.4f,%.4f,%.4f,%.4f,%u,%d\n", ts, s.volts[0], s.volts[1], o.mv_filt[0], o.mv_filt[1], s.flags,
                   o.beat);
        else
          fprintf (csv, "%.4f,%.4f,%.4f,%u,%d\n", ts, s.volts[0], o.mv_filt[0], s.flags, o.beat);
      }
    }

    /* keys */
    int key;
    while ((key = display_poll (disp)) != 0)
    {
      switch (key)
      {
        case DISP_KEY_QUIT:
        case 'q':
        case 'Q':
          g_quit = 1;
          break;
        case ' ':
          frozen = !frozen;
          render_set_frozen (rnd, frozen);
          break;
        case '+':
        case '=':
        case '-':
        case '_':
          {
            int up = (key == '+' || key == '=');
            float g = render_gain (rnd);
            int gi = 0;
            for (int k = 0; k < ngains; k++)
              if (gains[k] <= g + 1e-3f)
                gi = k;
            gi += up ? 1 : -1;
            if (gi < 0)
              gi = 0;
            if (gi >= ngains)
              gi = ngains - 1;
            render_set_gain (rnd, gains[gi]);
            break;
          }
        case 'a':
        case 'A':
          render_set_gain (rnd, 0.0f);
          break;
        case ']':
          if (speed_i < 2)
            speed_i++;
          render_set_speed (rnd, speeds[speed_i]);
          break;
        case '[':
          if (speed_i > 0)
            speed_i--;
          render_set_speed (rnd, speeds[speed_i]);
          break;
        case 'l':
        case 'L':
          {
            int n = render_leadset (rnd);
            render_set_leadset (rnd, n == 2 ? 3 : (n == 3 ? 6 : 2));
            break;
          }
        case 'm':
        case 'M':
          sweep = !sweep;
          render_set_sweep (rnd, sweep);
          break;
        case 'f':
        case 'F':
          filter_on = !filter_on;
          break;
        case 'n':
        case 'N':
          notch = (notch > 0.0f) ? 0.0f : (cfg.notch_hz > 0.0f ? cfg.notch_hz : 50.0f);
          dsp_set_notch (&dsp, notch);
          break;
        case 's':
        case 'S':
          snapshot (rnd, &info, W, H, NULL);
          break;
        default:
          break;
      }
    }

    /* status */
    double t = now_s ();
    double late = acq_take_late_max_us (&acq);
    if (late > late_us_acc)
      late_us_acc = late;
    if (t - last_stats >= 1.0)
    { /* show the worst of the last second */
      late_us_disp = late_us_acc;
      late_us_acc = 0.0;
      if (cfg.verbose && (int) (t - t0) % 5 == 0)
        printf ("t=%.0fs samples=%llu HR=%.0f late_max=%.0fus dropped=%u overruns=%llu err=%llu\n", t - t0,
                (unsigned long long) n_samples, dsp_heart_rate (&dsp), late_us_disp, atomic_load (&ring.dropped),
                (unsigned long long) atomic_load (&acq.overruns), (unsigned long long) atomic_load (&acq.read_errors));
      last_stats = t;
    }

    info.hr_bpm = dsp_heart_rate (&dsp);
    info.fs = (float) cfg.fs;
    info.adc_name = adc->name;
    info.late_max_us = late_us_disp;
    info.dropped = atomic_load (&ring.dropped) + atomic_load (&acq.overruns);
    info.read_errors = atomic_load (&acq.read_errors);
    info.lo_flags = lo_now;
    info.lo_available = lo != NULL;
    info.frozen = frozen;
    info.filter_on = filter_on;
    info.notch_hz = notch;
    info.hp_hz = cfg.hp_hz < 0.05f ? 0.05f : cfg.hp_hz;
    info.lp_hz = cfg.lp_hz;
    info.uptime_s = t - t0;
    info.since_beat_s = last_beat >= 0 ? (double) ((int64_t) n_samples - 1 - last_beat) / cfg.fs : -1.0;

    /* draw */
    fb_t fb;
    if (display_begin (disp, &fb) == 0)
    {
      render_frame (rnd, &fb, &info);
      display_end (disp);
    }

    if (cfg.duration_s > 0.0 && t - t0 >= cfg.duration_s)
      break;

    next_frame += frame_dt;
    if (next_frame < t) /* we fell behind; don't spiral */
      next_frame = t + frame_dt;
    sleep_until (next_frame);
  }

  acq_stop (&acq);

  if (cfg.snapshot_path)
    snapshot (rnd, &info, W, H, cfg.snapshot_path);
  if (csv)
    fclose (csv);

  printf ("ecgmon: %llu samples in %.1f s, dropped %u, overruns %llu, read errors %llu\n", (unsigned long long) n_samples,
          now_s () - t0, atomic_load (&ring.dropped), (unsigned long long) atomic_load (&acq.overruns),
          (unsigned long long) atomic_load (&acq.read_errors));

  render_destroy (rnd);
  display_close (disp);
  leadoff_close (lo);
  adc->close (adc);
  return 0;
}

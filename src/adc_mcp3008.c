/*
 * adc_mcp3008.c - MCP3008 10-bit ADC over the QNX 8 io-spi framework
 *
 * The SPI mode and clock come from spi.conf (see config/spi-ecg.conf):
 *     cpol=0 cpha=0 bit_order=msb word_width=8 clock_rate=1000000
 * so this code only needs DCMD_SPI_DATA_XCHNG.
 *
 * MCP3008 single-ended read, 3-byte frame (datasheet fig. 6-1):
 *   TX: 0000 0001 | S D2 D1 D0 xxxx | xxxx xxxx     (S = 1 single-ended)
 *   RX: xxxx xxxx | xxxx x0 B9 B8   | B7 ... B0
 *
 * Each conversion needs its own chip-select cycle, so one devctl is
 * issued per channel.  At 1 MHz a frame takes ~24 us plus message-pass
 * overhead, so the two leads are sampled well under 0.1 ms apart.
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
#include <string.h>

#include "adc.h"
#include "spsc.h"

#ifdef __QNX__
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <hw/io-spi.h>

typedef struct
{
  int fd;
  int ch[ECG_MAX_CH];
  float lsb_volts;
  spi_xchng_t *xchg; /* header + 3 data bytes */
} mcp3008_t;

static int mcp3008_convert(mcp3008_t *m, int channel, float *volts)
{
  spi_xchng_t *x = m->xchg;

  x->nbytes = 3;
  x->data[0] = 0x01; /* start bit      */
  x->data[1] = (uint8_t) (0x80 | (channel << 4)); /* SGL + channel  */
  x->data[2] = 0x00;

  if (devctl (m->fd, DCMD_SPI_DATA_XCHNG, x, sizeof(*x) + 3, NULL) != EOK)
    return -1;

  unsigned raw = ((unsigned) (x->data[1] & 0x03) << 8) | x->data[2];
  *volts = (float) raw * m->lsb_volts;
  return 0;
}

static int mcp3008_read(adc_t *a, float *volts)
{
  mcp3008_t *m = a->priv;
  int rc = 0;
  for (int i = 0; i < a->nch; i++)
    if (mcp3008_convert (m, m->ch[i], &volts[i]) != 0)
      rc = -1;
  return rc;
}

static void mcp3008_close(adc_t *a)
{
  mcp3008_t *m = a->priv;
  if (m)
  {
    if (m->fd >= 0)
      close (m->fd);
    free (m->xchg);
    free (m);
  }
  free (a);
}

adc_t* adc_open_mcp3008(const char *dev, const int *channels, int nch, float vref)
{
  if (nch < 1 || nch > ECG_MAX_CH)
    return NULL ;
  for (int i = 0; i < nch; i++)
    if (channels[i] < 0 || channels[i] > 7)
    {
      fprintf (stderr, "mcp3008: channels must be 0..7\n");
      return NULL ;
    }
  int fd = open (dev, O_RDWR);
  if (fd < 0)
  {
    fprintf (stderr, "mcp3008: open(%s): %s\n"
             "  Is spi-bcm2711 running with config/spi-ecg.conf?\n",
             dev, strerror (errno));
    return NULL ;
  }

  adc_t *a = calloc (1, sizeof(*a));
  mcp3008_t *m = calloc (1, sizeof(*m));
  if (!a || !m)
    goto fail;
  m->xchg = calloc (1, sizeof(spi_xchng_t) + 3);
  if (!m->xchg)
    goto fail;
  m->fd = fd;
  m->lsb_volts = vref / 1024.0f;
  for (int i = 0; i < nch; i++)
    m->ch[i] = channels[i];

  a->name = "MCP3008";
  a->nch = nch;
  a->read = mcp3008_read;
  a->close = mcp3008_close;
  a->priv = m;

  /* Sanity check: one conversion per channel must succeed. */
  float v[ECG_MAX_CH];
  if (mcp3008_read (a, v) != 0)
  {
    fprintf (stderr, "mcp3008: SPI exchange on %s failed\n", dev);
    mcp3008_close (a);
    return NULL ;
  }
  return a;

  fail: if (m)
    free (m->xchg);
  free (m);
  free (a);
  close (fd);
  return NULL ;
}

#else  /* !__QNX__ */

adc_t *adc_open_mcp3008(const char *dev, const int *channels, int nch, float vref)
{
    (void)dev; (void)channels; (void)nch; (void)vref;
    fprintf(stderr, "mcp3008: only available when built for QNX (use -a sim)\n");
    return NULL;
}

#endif

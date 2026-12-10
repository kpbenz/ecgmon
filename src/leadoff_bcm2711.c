/*
 * leadoff_bcm2711.c - read AD8232 LO+/LO- from BCM2711 GPIO level regs
 *
 * BCM2711 GPIO block (ARM physical, "low peripheral" mode):
 *   base 0xFE200000, GPLEV0 @ +0x34 (GPIO 0..31), GPLEV1 @ +0x38 (32..57)
 *
 * Pin direction is set up front with the BSP utility, e.g.
 *     gpio-bcm2711 set 23,24,5,6 ip pu
 * so this file only needs a read-only, uncached mapping.
 * Requires root (or the mem_phys ability).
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

#include "leadoff.h"
#include "spsc.h"

#define BCM2711_GPIO_BASE  0xFE200000u
#define BCM2711_GPIO_SIZE  0x100u
#define GPLEV0             (0x34u / 4u)

struct leadoff
{
  volatile uint32_t *regs;
  int npins;
  int pins[2 * ECG_MAX_CH];
};

#ifdef __QNX__
#include <errno.h>
#include <sys/mman.h>

leadoff_t* leadoff_open(const int *pins, int nch)
{
  int any = 0;
  if (nch < 1 || nch > ECG_MAX_CH)
    return NULL ;
  for (int i = 0; i < 2 * nch; i++)
  {
    if (pins[i] > 57)
    {
      fprintf (stderr, "leadoff: GPIO numbers must be 0..57\n");
      return NULL ;
    }
    if (pins[i] >= 0)
      any = 1;
  }
  if (!any)
    return NULL ;
  void *p = mmap_device_memory (NULL, BCM2711_GPIO_SIZE, PROT_READ | PROT_NOCACHE, 0, BCM2711_GPIO_BASE);
  if (p == MAP_FAILED)
  {
    fprintf (stderr, "leadoff: mmap_device_memory(GPIO): %s (run as root, or use -l none)\n", strerror (errno));
    return NULL ;
  }
  leadoff_t *lo = calloc (1, sizeof(*lo));
  if (!lo)
  {
    munmap_device_memory (p, BCM2711_GPIO_SIZE);
    return NULL ;
  }
  lo->regs = p;
  lo->npins = 2 * nch;
  for (int i = 0; i < lo->npins; i++)
    lo->pins[i] = pins[i];
  return lo;
}

void leadoff_close(leadoff_t *lo)
{
  if (!lo)
    return;
  munmap_device_memory ((void*) lo->regs, BCM2711_GPIO_SIZE);
  free (lo);
}

#else  /* !__QNX__: no GPIO on the development host */

leadoff_t *leadoff_open(const int *pins, int nch)
{
    (void)pins;
    (void)nch;
    return NULL;
}

void leadoff_close(leadoff_t *lo) { (void)lo; }

#endif

uint32_t leadoff_read(leadoff_t *lo)
{
  if (!lo)
    return 0;
  /* GPLEV0 and GPLEV1 are each read once so all pins share a snapshot. */
  uint32_t lev[2] =
    { lo->regs[GPLEV0], lo->regs[GPLEV0 + 1] };
  uint32_t f = 0;
  for (int i = 0; i < lo->npins; i++)
  {
    int pin = lo->pins[i];
    if (pin >= 0 && ((lev[pin / 32] >> (pin % 32)) & 1u))
      f |= 1u << i; /* bit 2c = LO+ of ch c, 2c+1 = LO- */
  }
  return f;
}

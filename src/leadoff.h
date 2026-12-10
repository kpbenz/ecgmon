/*
 * leadoff.h - AD8232 lead-off detection via BCM2711 GPIO
 *
 * Each AD8232 board has push-pull 3.3 V LO+ and LO- outputs; they go
 * straight to GPIO inputs.  We read the GPIO level registers directly
 * (read-only mapping), cheap enough to do on every sample.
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
#ifndef ECGMON_LEADOFF_H
#define ECGMON_LEADOFF_H

#include <stdint.h>

typedef struct leadoff leadoff_t;

/* pins[2*c] = LO+ GPIO and pins[2*c+1] = LO- GPIO of channel c, for
 * c < nch.  A pin < 0 disables that input.  NULL if mapping fails. */
leadoff_t* leadoff_open(const int *pins, int nch);
uint32_t leadoff_read(leadoff_t *lo); /* LO_PLUS_CH/LO_MINUS_CH bits */
void leadoff_close(leadoff_t *lo);

#endif

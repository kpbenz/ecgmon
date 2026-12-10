/*
 * leads.h - frontal-plane (limb) leads from the two measured leads
 *
 * Measured (one AD8232 board each):
 *     I  = LA - RA        II = LL - RA
 * Derived (Einthoven / Goldberger):
 *     III = LL - LA = II - I
 *     aVR = RA - (LA+LL)/2 = -(I + II) / 2
 *     aVL = LA - (RA+LL)/2 =  I - II / 2
 *     aVF = LL - (RA+LA)/2 =  II - I / 2
 *
 *________________________________________________________________________________________________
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
#ifndef ECGMON_LEADS_H
#define ECGMON_LEADS_H

#include "spsc.h"

typedef enum
{
  LEAD_I = 0, LEAD_II, LEAD_III, LEAD_AVR, LEAD_AVL, LEAD_AVF, LEAD_COUNT
} lead_id_t;

static const char *const lead_names[LEAD_COUNT] =
  { "I", "II", "III", "aVR", "aVL", "aVF" };

/* Electrode names for each measured channel's +IN / -IN (lead-off). */
static const char *const lead_pos_electrode[ECG_MAX_CH] =
  { "LA", "LL" };
static const char *const lead_neg_electrode[ECG_MAX_CH] =
  { "RA", "RA" };

static inline float lead_value(lead_id_t id, float I, float II)
{
  switch (id)
  {
    case LEAD_I:
      return I;
    case LEAD_II:
      return II;
    case LEAD_III:
      return II - I;
    case LEAD_AVR:
      return -0.5f * (I + II);
    case LEAD_AVL:
      return I - 0.5f * II;
    case LEAD_AVF:
      return II - 0.5f * I;
    default:
      return 0.0f;
  }
}

/* Lead-off bits that make a lead invalid. */
static inline uint32_t lead_lo_mask(lead_id_t id)
{
  switch (id)
  {
    case LEAD_I:
      return LO_CH(0);
    case LEAD_II:
      return LO_CH(1);
    default:
      return LO_CH(0) | LO_CH(1);
  }
}

#endif

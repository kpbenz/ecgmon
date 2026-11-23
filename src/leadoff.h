/*
 * leadoff.h - AD8232 lead-off detection via BCM2711 GPIO
 *
 * Each AD8232 board has push-pull 3.3 V LO+ and LO- outputs; they go
 * straight to GPIO inputs.  We read the GPIO level registers directly
 * (read-only mapping), cheap enough to do on every sample.
 */
#ifndef ECGMON_LEADOFF_H
#define ECGMON_LEADOFF_H

#include <stdint.h>

typedef struct leadoff leadoff_t;

/* pins[2*c] = LO+ GPIO and pins[2*c+1] = LO- GPIO of channel c, for
 * c < nch.  A pin < 0 disables that input.  NULL if mapping fails. */
leadoff_t *leadoff_open(const int *pins, int nch);
uint32_t   leadoff_read(leadoff_t *lo);     /* LO_PLUS_CH/LO_MINUS_CH bits */
void       leadoff_close(leadoff_t *lo);

#endif

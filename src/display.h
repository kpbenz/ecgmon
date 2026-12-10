/*
 * display.h - output backends]
 *
 *   screen - QNX Screen Graphics Subsystem, CPU-rendered window (native)
 *   sdl    - SDL2 window (QNX Developer Desktop, or Linux for testing)
 *   null   - off-screen buffer only (headless test / snapshot)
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
#ifndef ECGMON_DISPLAY_H
#define ECGMON_DISPLAY_H

#include "render.h"

#define DISP_KEY_QUIT  (-1)

typedef struct display display_t;

typedef struct
{
    const char *name;
    int (*open)(display_t *d, int *w, int *h, int zorder);
    int (*begin)(display_t *d, fb_t *fb); /* get a buffer to draw into */
    void (*end)(display_t *d); /* present it                */
    int (*poll)(display_t *d); /* key (ASCII), 0, or QUIT   */
    void (*close)(display_t *d);
} display_ops_t;

struct display
{
    const display_ops_t *ops;
    void *priv;
};

/* w,h: requested size, 0 = native display size.  Updated on return. */
display_t* display_open(const char *backend, int *w, int *h, int zorder);
void display_close(display_t *d);
const char* display_backends(void); /* list compiled in */

static inline int display_begin(display_t *d, fb_t *fb)
{
  return d->ops->begin (d, fb);
}
static inline void display_end(display_t *d)
{
  d->ops->end (d);
}
static inline int display_poll(display_t *d)
{
  return d->ops->poll (d);
}

extern const display_ops_t display_null_ops;
#ifdef HAVE_SCREEN
extern const display_ops_t display_screen_ops;
#endif
#ifdef HAVE_SDL
extern const display_ops_t display_sdl_ops;
#endif

#endif

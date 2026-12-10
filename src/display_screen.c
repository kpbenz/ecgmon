/*
 * display_screen.c - QNX Screen backend (CPU-rendered, double-buffered)
 **
 * Creates one application window the size of the first display (or the
 * size requested with -W), RGBX8888, SCREEN_USAGE_READ|WRITE so the CPU
 * can draw into it (and read back for antialiased text).  Each frame we draw into the current render buffer and
 * post it; Screen flips at vsync (swap interval 1).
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
#ifdef HAVE_SCREEN

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <screen/screen.h>
#include <sys/keycodes.h>

#include "display.h"

typedef struct {
    screen_context_t ctx;
    screen_window_t  win;
    screen_event_t   ev;
    screen_buffer_t  cur;
    int              w, h;
} scr_t;

#define SCR_CHECK(call)                                                   \
    do {                                                                  \
        if ((call) != 0) {                                                \
            fprintf(stderr, "screen: %s failed: %s\n", #call, strerror(errno)); \
            goto fail;                                                    \
        }                                                                 \
    } while (0)

static int scr_open(display_t *d, int *w, int *h, int zorder)
{
    scr_t *s = calloc(1, sizeof(*s));
    if (!s)
        return -1;

    if (screen_create_context(&s->ctx, SCREEN_APPLICATION_CONTEXT) != 0) {
        fprintf(stderr, "screen: cannot connect to Screen (%s).\n"
                "  Is 'screen' running? Try: screen -c /usr/lib/graphics/<bsp>/graphics.conf\n",
                strerror(errno));
        free(s);
        return -1;
    }

    if (*w <= 0 || *h <= 0) {
        int ndisp = 0;
        SCR_CHECK(screen_get_context_property_iv(s->ctx, SCREEN_PROPERTY_DISPLAY_COUNT, &ndisp));
        if (ndisp < 1) {
            fprintf(stderr, "screen: no displays attached\n");
            goto fail;
        }
        screen_display_t *disp = calloc((size_t)ndisp, sizeof(*disp));
        if (!disp)
            goto fail;
        int size[2] = { 0, 0 };
        if (screen_get_context_property_pv(s->ctx, SCREEN_PROPERTY_DISPLAYS, (void **)disp) == 0)
            screen_get_display_property_iv(disp[0], SCREEN_PROPERTY_SIZE, size);
        free(disp);
        if (size[0] <= 0 || size[1] <= 0) { size[0] = 1280; size[1] = 720; }
        *w = size[0];
        *h = size[1];
    }
    s->w = *w;
    s->h = *h;

    SCR_CHECK(screen_create_window(&s->win, s->ctx));
    int fmt = SCREEN_FORMAT_RGBX8888;
    SCR_CHECK(screen_set_window_property_iv(s->win, SCREEN_PROPERTY_FORMAT, &fmt));
    /* READ too: antialiased text blends with what is already drawn */
    int usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
    SCR_CHECK(screen_set_window_property_iv(s->win, SCREEN_PROPERTY_USAGE, &usage));
    int size[2] = { s->w, s->h };
    SCR_CHECK(screen_set_window_property_iv(s->win, SCREEN_PROPERTY_BUFFER_SIZE, size));
    SCR_CHECK(screen_set_window_property_iv(s->win, SCREEN_PROPERTY_SIZE, size));
    int pos[2] = { 0, 0 };
    screen_set_window_property_iv(s->win, SCREEN_PROPERTY_POSITION, pos);
    int swap = 1;
    screen_set_window_property_iv(s->win, SCREEN_PROPERTY_SWAP_INTERVAL, &swap);
    screen_set_window_property_iv(s->win, SCREEN_PROPERTY_ZORDER, &zorder);
    const char *id = "ecgmon";
    screen_set_window_property_cv(s->win, SCREEN_PROPERTY_ID_STRING, (int)strlen(id), id);
    SCR_CHECK(screen_create_window_buffers(s->win, 2));
    SCR_CHECK(screen_create_event(&s->ev));

    d->priv = s;
    return 0;

fail:
    if (s->ev)  screen_destroy_event(s->ev);
    if (s->win) screen_destroy_window(s->win);
    screen_destroy_context(s->ctx);
    free(s);
    return -1;
}

static int scr_begin(display_t *d, fb_t *fb)
{
    scr_t *s = d->priv;
    screen_buffer_t bufs[2];
    if (screen_get_window_property_pv(s->win, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)bufs) != 0)
        return -1;
    void *ptr = NULL;
    int stride = 0;
    if (screen_get_buffer_property_pv(bufs[0], SCREEN_PROPERTY_POINTER, &ptr) != 0 ||
        screen_get_buffer_property_iv(bufs[0], SCREEN_PROPERTY_STRIDE, &stride) != 0 ||
        !ptr)
        return -1;
    s->cur     = bufs[0];
    fb->px     = ptr;
    fb->w      = s->w;
    fb->h      = s->h;
    fb->stride = stride / 4;
    return 0;
}

static void scr_end(display_t *d)
{
    scr_t *s = d->priv;
    int dirty[4] = { 0, 0, s->w, s->h };
    screen_post_window(s->win, s->cur, 1, dirty, 0);
}

static int scr_poll(display_t *d)
{
    scr_t *s = d->priv;
    while (screen_get_event(s->ctx, s->ev, 0) == 0) {
        int type = SCREEN_EVENT_NONE;
        screen_get_event_property_iv(s->ev, SCREEN_PROPERTY_TYPE, &type);
        if (type == SCREEN_EVENT_NONE)
            break;
        if (type == SCREEN_EVENT_CLOSE)
            return DISP_KEY_QUIT;
        if (type != SCREEN_EVENT_KEYBOARD)
            continue;
        int flags = 0, sym = 0;
        screen_get_event_property_iv(s->ev, SCREEN_PROPERTY_FLAGS, &flags);
        screen_get_event_property_iv(s->ev, SCREEN_PROPERTY_SYM, &sym);
        if (!(flags & KEY_DOWN) || !(flags & KEY_SYM_VALID))
            continue;
        if (sym == KEYCODE_ESCAPE)   return DISP_KEY_QUIT;
        if (sym == KEYCODE_KP_PLUS)  return '+';
        if (sym == KEYCODE_KP_MINUS) return '-';
        if (sym > 0 && sym < 128)    return sym;
    }
    return 0;
}

static void scr_close(display_t *d)
{
    scr_t *s = d->priv;
    if (!s)
        return;
    screen_destroy_event(s->ev);
    screen_destroy_window(s->win);
    screen_destroy_context(s->ctx);
    free(s);
}

const display_ops_t display_screen_ops = {
    "screen", scr_open, scr_begin, scr_end, scr_poll, scr_close
};

#endif /* HAVE_SCREEN */

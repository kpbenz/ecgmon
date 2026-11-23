/*
 * display.c - backend selection and the headless "null" backend
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"

/* ---- null backend ------------------------------------------------------ */

typedef struct { uint32_t *px; int w, h; } null_t;

static int null_open(display_t *d, int *w, int *h, int zorder)
{
    (void)zorder;
    if (*w <= 0) *w = 1280;
    if (*h <= 0) *h = 720;
    null_t *n = calloc(1, sizeof(*n));
    if (!n) return -1;
    n->w = *w; n->h = *h;
    n->px = calloc((size_t)n->w * n->h, sizeof(uint32_t));
    if (!n->px) { free(n); return -1; }
    d->priv = n;
    return 0;
}

static int null_begin(display_t *d, fb_t *fb)
{
    null_t *n = d->priv;
    fb->px = n->px; fb->w = n->w; fb->h = n->h; fb->stride = n->w;
    return 0;
}

static void null_end(display_t *d)  { (void)d; }
static int  null_poll(display_t *d) { (void)d; return 0; }

static void null_close(display_t *d)
{
    null_t *n = d->priv;
    if (n) { free(n->px); free(n); }
}

const display_ops_t display_null_ops = {
    "null", null_open, null_begin, null_end, null_poll, null_close
};

/* ---- selection --------------------------------------------------------- */

static const display_ops_t *const backends[] = {
#ifdef HAVE_SCREEN
    &display_screen_ops,
#endif
#ifdef HAVE_SDL
    &display_sdl_ops,
#endif
    &display_null_ops,
};
#define NBACKENDS (sizeof(backends) / sizeof(backends[0]))

const char *display_backends(void)
{
    static char list[64];
    if (!list[0])
        for (size_t i = 0; i < NBACKENDS; i++) {
            if (i) strcat(list, ",");
            strcat(list, backends[i]->name);
        }
    return list;
}

display_t *display_open(const char *name, int *w, int *h, int zorder)
{
    const display_ops_t *ops = NULL;
    if (!name || !*name)
        ops = backends[0];                    /* first compiled-in backend */
    for (size_t i = 0; !ops && i < NBACKENDS; i++)
        if (strcmp(backends[i]->name, name) == 0)
            ops = backends[i];
    if (!ops) {
        fprintf(stderr, "display: backend '%s' not built in (have: %s)\n",
                name, display_backends());
        return NULL;
    }
    display_t *d = calloc(1, sizeof(*d));
    if (!d)
        return NULL;
    d->ops = ops;
    if (ops->open(d, w, h, zorder) != 0) {
        free(d);
        return NULL;
    }
    return d;
}

void display_close(display_t *d)
{
    if (!d)
        return;
    d->ops->close(d);
    free(d);
}

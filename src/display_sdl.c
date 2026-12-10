/*
 * display_sdl.c - SDL2 backend (QNX Developer Desktop or Linux)
 *
 * This file was ported from an old SDR Project on RPi to QNX.
 *
 * Streams the CPU-rendered ARGB8888 frame into a texture each frame.
 *
 * ________________________________________________________________________________________________
 * Copyright (C) 2018,2026 Karsten Benz <karsten@benz-engineering.co.nz>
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
#ifdef HAVE_SDL

#include <stdio.h>
#include <stdlib.h>
#include <SDL.h>

#include "display.h"

typedef struct {
    SDL_Window   *win;
    SDL_Renderer *ren;
    SDL_Texture  *tex;
    uint32_t     *px;
    int           w, h;
} sdl_t;

static int sdl_open(display_t *d, int *w, int *h, int zorder)
{
    (void)zorder;
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "sdl: SDL_Init: %s\n", SDL_GetError());
        return -1;
    }
    int fullscreen = (*w <= 0 || *h <= 0);
    if (fullscreen) {
        SDL_DisplayMode dm;
        if (SDL_GetDesktopDisplayMode(0, &dm) == 0) { *w = dm.w; *h = dm.h; }
        else { *w = 1280; *h = 720; }
    }
    sdl_t *s = calloc(1, sizeof(*s));
    if (!s) return -1;
    s->w = *w; s->h = *h;
    s->win = SDL_CreateWindow("ecgmon", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              s->w, s->h, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    if (!s->win) goto fail;
    s->ren = SDL_CreateRenderer(s->win, -1, SDL_RENDERER_PRESENTVSYNC);
    if (!s->ren) s->ren = SDL_CreateRenderer(s->win, -1, SDL_RENDERER_SOFTWARE);
    if (!s->ren) goto fail;
    SDL_RenderSetLogicalSize(s->ren, s->w, s->h);
    s->tex = SDL_CreateTexture(s->ren, SDL_PIXELFORMAT_ARGB8888,
                               SDL_TEXTUREACCESS_STREAMING, s->w, s->h);
    s->px  = calloc((size_t)s->w * s->h, sizeof(uint32_t));
    if (!s->tex || !s->px) goto fail;
    d->priv = s;
    return 0;
fail:
    fprintf(stderr, "sdl: %s\n", SDL_GetError());
    if (s->tex) SDL_DestroyTexture(s->tex);
    if (s->ren) SDL_DestroyRenderer(s->ren);
    if (s->win) SDL_DestroyWindow(s->win);
    free(s->px);
    free(s);
    SDL_Quit();
    return -1;
}

static int sdl_begin(display_t *d, fb_t *fb)
{
    sdl_t *s = d->priv;
    fb->px = s->px; fb->w = s->w; fb->h = s->h; fb->stride = s->w;
    return 0;
}

static void sdl_end(display_t *d)
{
    sdl_t *s = d->priv;
    SDL_UpdateTexture(s->tex, NULL, s->px, s->w * 4);
    SDL_RenderClear(s->ren);
    SDL_RenderCopy(s->ren, s->tex, NULL, NULL);
    SDL_RenderPresent(s->ren);
}

static int sdl_poll(display_t *d)
{
    (void)d;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT)
            return DISP_KEY_QUIT;
        if (e.type == SDL_KEYDOWN) {
            SDL_Keycode k = e.key.keysym.sym;
            if (k == SDLK_ESCAPE)     return DISP_KEY_QUIT;
            if (k == SDLK_KP_PLUS)    return '+';
            if (k == SDLK_KP_MINUS)   return '-';
            if ((e.key.keysym.mod & KMOD_SHIFT) && k == SDLK_EQUALS) return '+';
            if (k > 0 && k < 128)     return (int)k;
        }
    }
    return 0;
}

static void sdl_close(display_t *d)
{
    sdl_t *s = d->priv;
    if (!s) return;
    SDL_DestroyTexture(s->tex);
    SDL_DestroyRenderer(s->ren);
    SDL_DestroyWindow(s->win);
    free(s->px);
    free(s);
    SDL_Quit();
}

const display_ops_t display_sdl_ops = {
    "sdl", sdl_open, sdl_begin, sdl_end, sdl_poll, sdl_close
};

#endif /* HAVE_SDL */

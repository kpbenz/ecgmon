/*
 * render.c - ECG monitor drawing: multi-lead paper grid with scrolling or
 * sweeping traces, raw ADC strips, heart-rate trend, header and status.
 *
 * Measured leads I and II are stored per sample; derived leads (III,
 * aVR, aVL, aVF) are computed from them while drawing, so switching the
 * lead set is instant and works on frozen data too.
 *
 * Small text uses the crisp 5x7 bitmap font; text at scale >= 2 uses
 * antialiased signed-distance-field glyphs (DejaVu Sans Mono Bold) laid
 * out on the same 6s x 7s grid, so both fonts share all layout code.
 *
 * Everything is plain pixel work on a 0xAARRGGBB buffer.  The
 * static parts (grids, labels, help line) are drawn once into a
 * background buffer and copied in at the start of each frame.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "font5x7.h"
#include "font_sdf.h"
#include "leads.h"
#include "render.h"
#include "spsc.h"

/* ---- colours (0xAARRGGBB) ---------------------------------------------- */
#define C_BG        0xFF070B0Au
#define C_PANEL     0xFF0A1210u
#define C_GRID_MIN  0xFF102419u
#define C_GRID_MAJ  0xFF1C4A30u
#define C_ROWSEP    0xFF2E5A44u
#define C_TRACE     0xFF3DFF8Au
#define C_TRACE_DER 0xFF8AF5C0u     /* derived leads: lighter green */
#define C_TRACE_DIM 0xFF1F7A45u
#define C_RAW0      0xFFFFC24Du
#define C_RAW1      0xFFFF7AD9u
#define C_HR        0xFF4DD6FFu
#define C_TEXT      0xFFE6EDEAu
#define C_TEXT_DIM  0xFF7F8C87u
#define C_ALARM     0xFFFF4D4Du
#define C_WARN      0xFFFFD84Du
#define C_MARK      0xFFFFFFFFu
#define C_BORDER    0xFF22302Bu

#define HR_TREND_N   300           /* 5 minutes at 1 point/s */
#define BEAT_RING    128
#define HIST_SECONDS 64
#define MAX_ROWS     LEAD_COUNT
#define BASELINE_FRAC 0.60f        /* baseline 60 % down each row: QRS is mostly upright */

typedef struct { int x, y, w, h; } rect_t;

typedef struct {
    float   *ecg[ECG_MAX_CH];
    float   *raw[ECG_MAX_CH];
    uint8_t *lo;
    uint64_t total;                 /* samples pushed so far */
    int64_t  beats[BEAT_RING];
    int      beat_pos, beat_count;
    float    hr_trend[HR_TREND_N];
    int      hr_pos, hr_count;
} hist_t;

struct render {
    int       w, h;
    float     fs;
    int       nch;
    uint32_t *bg;
    int       bg_valid;
    rect_t    hdr, ecg, raw, hrp, ftr;
    int       nrows;
    lead_id_t row_lead[MAX_ROWS];
    rect_t    row[MAX_ROWS];
    float     px_per_mm;
    float     speed_mm_s;
    float     gain_req;             /* requested mm/mV, 0 = auto */
    float     gain_mm_mv;           /* effective */
    int       leadset;
    int       sweep, frozen;
    int       cap;                  /* history capacity in samples */
    hist_t    live, frz;
};

/* ---- primitives -------------------------------------------------------- */

static inline void put(fb_t *fb, int x, int y, uint32_t c)
{
    if ((unsigned)x < (unsigned)fb->w && (unsigned)y < (unsigned)fb->h)
        fb->px[(size_t)y * fb->stride + x] = c;
}

static void fill(fb_t *fb, int x, int y, int w, int h, uint32_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fb->w) w = fb->w - x;
    if (y + h > fb->h) h = fb->h - y;
    for (int j = 0; j < h; j++) {
        uint32_t *row = fb->px + (size_t)(y + j) * fb->stride + x;
        for (int i = 0; i < w; i++)
            row[i] = c;
    }
}

static void hline(fb_t *fb, int x0, int x1, int y, uint32_t c) { fill(fb, x0, y, x1 - x0 + 1, 1, c); }
static void vline(fb_t *fb, int x, int y0, int y1, uint32_t c)
{
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    fill(fb, x, y0, 1, y1 - y0 + 1, c);
}

static void line(fb_t *fb, int x0, int y0, int x1, int y1, uint32_t c)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put(fb, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void frame_rect(fb_t *fb, rect_t r, uint32_t c)
{
    hline(fb, r.x, r.x + r.w - 1, r.y, c);
    hline(fb, r.x, r.x + r.w - 1, r.y + r.h - 1, c);
    vline(fb, r.x, r.y, r.y + r.h - 1, c);
    vline(fb, r.x + r.w - 1, r.y, r.y + r.h - 1, c);
}

/* ---- text ---------------------------------------------------------------- */

#define SMOOTH_MIN_SCALE 2          /* bitmap below this, SDF glyphs at/above */

/* c over d with coverage a (0..256), opaque result */
static inline uint32_t blend(uint32_t d, uint32_t c, uint32_t a)
{
    uint32_t na = 256u - a;
    uint32_t rb = (((c & 0x00FF00FFu) * a + (d & 0x00FF00FFu) * na) >> 8) & 0x00FF00FFu;
    uint32_t g  = (((c & 0x0000FF00u) * a + (d & 0x0000FF00u) * na) >> 8) & 0x0000FF00u;
    return 0xFF000000u | rb | g;
}

static inline float sdf_at(const uint8_t *g, int u, int v)
{
    if ((unsigned)u >= SDF_W || (unsigned)v >= SDF_H)
        return 0.0f;                                     /* far outside */
    return (float)g[v * SDF_W + u];
}

/* One glyph: pen position (left edge of its advance) and baseline y. */
static void glyph_sdf(fb_t *fb, int ch, float pen_x, float base_y, float cap_px, uint32_t c)
{
    const uint8_t *g = font_sdf[ch - SDF_FIRST];
    const float k = SDF_CAP / cap_px;                    /* SDF px per screen px */
    const float val_per_px = (127.0f / SDF_SPREAD) * k;  /* SDF value per screen px */
    const float cell_x = pen_x - SDF_ORG_X * cap_px;
    const float cell_y = base_y - SDF_ORG_Y * cap_px;

    int x0 = (int)floorf(cell_x), x1 = (int)ceilf(cell_x + SDF_W / k);
    int y0 = (int)floorf(cell_y), y1 = (int)ceilf(cell_y + SDF_H / k);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > fb->w) x1 = fb->w;
    if (y1 > fb->h) y1 = fb->h;

    for (int py = y0; py < y1; py++) {
        float v = ((float)py + 0.5f - cell_y) * k - 0.5f;
        int   iv = (int)floorf(v);
        float fv = v - (float)iv;
        uint32_t *row = fb->px + (size_t)py * fb->stride;
        for (int px = x0; px < x1; px++) {
            float u = ((float)px + 0.5f - cell_x) * k - 0.5f;
            int   iu = (int)floorf(u);
            float fu = u - (float)iu;
            float top = sdf_at(g, iu, iv)     * (1 - fu) + sdf_at(g, iu + 1, iv)     * fu;
            float bot = sdf_at(g, iu, iv + 1) * (1 - fu) + sdf_at(g, iu + 1, iv + 1) * fu;
            float val = top * (1 - fv) + bot * fv;
            /* signed distance in screen px -> coverage of this pixel */
            float a = (val - 128.0f) / val_per_px + 0.5f;
            if (a <= 0.0f)
                continue;
            if (a >= 1.0f)
                row[px] = c;
            else
                row[px] = blend(row[px], c, (uint32_t)(a * 256.0f));
        }
    }
}

static int text(fb_t *fb, int x, int y, int s, uint32_t c, const char *str)
{
    int x0 = x;
    if (s >= SMOOTH_MIN_SCALE) {
        const float cap = (float)(FONT_H * s);           /* same box as bitmap */
        const float adv = (float)((FONT_W + 1) * s);
        const float inset = 0.5f * (adv - SDF_ADVANCE * cap);
        for (; *str; str++, x += (FONT_W + 1) * s) {
            int ch = (unsigned char)*str;
            if (ch == ' ') continue;
            if (ch < SDF_FIRST || ch > SDF_LAST) ch = '?';
            glyph_sdf(fb, ch, (float)x + inset, (float)(y + FONT_H * s), cap, c);
        }
        return x - x0;
    }
    for (; *str; str++) {
        int ch = (unsigned char)*str;
        if (ch < FONT_FIRST || ch > FONT_LAST) ch = '?';
        const uint8_t *g = font5x7[ch - FONT_FIRST];
        for (int row = 0; row < FONT_H; row++)
            for (int col = 0; col < FONT_W; col++)
                if (g[row] & (0x10 >> col))
                    fill(fb, x + col * s, y + row * s, s, s, c);
        x += (FONT_W + 1) * s;
    }
    return x - x0;
}

static int text_w(int s, const char *str) { return (int)strlen(str) * (FONT_W + 1) * s; }

static void heart(fb_t *fb, int cx, int cy, int size, uint32_t c)
{
    /* implicit heart curve: (x^2 + y^2 - 1)^3 - x^2 y^3 <= 0 */
    for (int j = -size; j <= size; j++)
        for (int i = -size; i <= size; i++) {
            float x = 1.3f * i / size, y = -1.3f * j / size + 0.2f;
            float a = x * x + y * y - 1.0f;
            if (a * a * a - x * x * y * y * y <= 0.0f)
                put(fb, cx + i, cy + j, c);
        }
}
static int ui_scale(const render_t *r) { return r->h >= 600 ? 2 : 1; }

static void layout(render_t *r)
{
    int m = r->w >= 1000 ? 10 : 6;
    int hdr_h = r->h / 9;  if (hdr_h < 56) hdr_h = 56;
    int ftr_h = r->h >= 600 ? 22 : 16;
    int avail = r->h - hdr_h - ftr_h - 4 * m;

    /* lead set -> rows */
    static const lead_id_t sets[3][MAX_ROWS] = {
        { LEAD_I, LEAD_II },
        { LEAD_I, LEAD_II, LEAD_III },
        { LEAD_I, LEAD_II, LEAD_III, LEAD_AVR, LEAD_AVL, LEAD_AVF },
    };
    if (r->nch < 2) {
        r->nrows = 1;
        r->row_lead[0] = LEAD_I;
    } else {
        int si = r->leadset >= 6 ? 2 : (r->leadset == 3 ? 1 : 0);
        r->nrows = si == 2 ? 6 : si + 2;
        memcpy(r->row_lead, sets[si], sizeof(r->row_lead));
    }

    int ecg_pct = r->nrows >= 6 ? 74 : (r->nrows >= 2 ? 66 : 60);
    int ecg_h = avail * ecg_pct / 100;
    int raw_h = avail * (r->nrows >= 6 ? 12 : 16) / 100;
    int hr_h  = avail - ecg_h - raw_h;

    r->hdr = (rect_t){ m, m / 2, r->w - 2 * m, hdr_h };
    r->ecg = (rect_t){ m, r->hdr.y + hdr_h + m, r->w - 2 * m, ecg_h };
    r->raw = (rect_t){ m, r->ecg.y + ecg_h + m, r->w - 2 * m, raw_h };
    r->hrp = (rect_t){ m, r->raw.y + raw_h + m, r->w - 2 * m, hr_h };
    r->ftr = (rect_t){ m, r->h - ftr_h, r->w - 2 * m, ftr_h };

    for (int i = 0; i < r->nrows; i++) {
        int y0 = r->ecg.y + r->ecg.h * i / r->nrows;
        int y1 = r->ecg.y + r->ecg.h * (i + 1) / r->nrows;
        r->row[i] = (rect_t){ r->ecg.x, y0, r->ecg.w, y1 - y0 };
    }

    /* "paper" scale: 6 s across the panel at 25 mm/s */
    r->px_per_mm = (float)r->ecg.w / (6.0f * 25.0f);
    if (r->px_per_mm < 2.0f) r->px_per_mm = 2.0f;

    /* gain: requested, or the largest standard step where a 1.2 mV R wave
     * (typical upper normal in limb leads) fits above the row baseline */
    if (r->gain_req > 0.0f) {
        r->gain_mm_mv = r->gain_req;
    } else {
        static const float steps[] = { 40.0f, 20.0f, 10.0f, 5.0f, 2.5f };
        float room = BASELINE_FRAC * (float)r->row[0].h - 4.0f;
        r->gain_mm_mv = 2.5f;
        for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
            if (1.2f * steps[i] * r->px_per_mm <= room) { r->gain_mm_mv = steps[i]; break; }
    }
    r->bg_valid = 0;
}

static int win_samples(const render_t *r)
{
    int n = (int)((float)r->ecg.w / (r->px_per_mm * r->speed_mm_s) * r->fs);
    if (n < 16) n = 16;
    if (n > r->cap - 1) n = r->cap - 1;
    return n;
}

static int row_baseline(const rect_t *row) { return row->y + (int)(BASELINE_FRAC * row->h); }

static void draw_background(render_t *r)
{
    fb_t fb = { r->bg, r->w, r->h, r->w };
    fill(&fb, 0, 0, r->w, r->h, C_BG);
    int s = ui_scale(r);

    /* ECG paper: 1 mm minor / 5 mm major grid over the whole lead area */
    rect_t e = r->ecg;
    fill(&fb, e.x, e.y, e.w, e.h, C_PANEL);
    float mm = r->px_per_mm;
    if (mm >= 4.0f) {
        for (int i = 0;; i++) {
            int x = e.x + (int)(i * mm + 0.5f);
            if (x >= e.x + e.w) break;
            if (i % 5) vline(&fb, x, e.y, e.y + e.h - 1, C_GRID_MIN);
        }
        for (int i = 0;; i++) {
            int y = e.y + (int)(i * mm + 0.5f);
            if (y >= e.y + e.h) break;
            if (i % 5) hline(&fb, e.x, e.x + e.w - 1, y, C_GRID_MIN);
        }
    }
    for (int i = 0;; i += 5) {
        int x = e.x + (int)(i * mm + 0.5f);
        if (x >= e.x + e.w) break;
        vline(&fb, x, e.y, e.y + e.h - 1, C_GRID_MAJ);
    }
    for (int i = 0;; i += 5) {
        int y = e.y + (int)(i * mm + 0.5f);
        if (y >= e.y + e.h) break;
        hline(&fb, e.x, e.x + e.w - 1, y, C_GRID_MAJ);
    }

    /* per row: separator, lead name, 1 mV / 0.2 s calibration pulse */
    int ph = (int)(r->gain_mm_mv * mm + 0.5f);
    int pw = (int)(0.2f * r->speed_mm_s * mm + 0.5f);
    for (int i = 0; i < r->nrows; i++) {
        rect_t row = r->row[i];
        if (i > 0)
            hline(&fb, row.x, row.x + row.w - 1, row.y, C_ROWSEP);
        int by = row_baseline(&row);
        int px = row.x + 6 + text_w(s + 1, "aVR") + 8;
        if (ph < by - row.y - 2) {
            vline(&fb, px, by, by - ph, C_TRACE_DIM);
            hline(&fb, px, px + pw, by - ph, C_TRACE_DIM);
            vline(&fb, px + pw, by - ph, by, C_TRACE_DIM);
        }
        int ls = (row.h >= 9 * (s + 1) + 8) ? s + 1 : s;
        text(&fb, row.x + 6, row.y + 5, ls,
             r->row_lead[i] <= LEAD_II ? C_TEXT : C_TEXT_DIM, lead_names[r->row_lead[i]]);
    }
    frame_rect(&fb, e, C_BORDER);

    /* raw strips, one per measured channel */
    fill(&fb, r->raw.x, r->raw.y, r->raw.w, r->raw.h, C_PANEL);
    for (int c = 1; c < r->nch; c++) {
        int y0 = r->raw.y + r->raw.h * c / r->nch;
        hline(&fb, r->raw.x, r->raw.x + r->raw.w - 1, y0, C_BORDER);
    }
    frame_rect(&fb, r->raw, C_BORDER);

    /* heart-rate trend: 30..180 bpm over 5 minutes */
    rect_t h = r->hrp;
    fill(&fb, h.x, h.y, h.w, h.h, C_PANEL);
    int lab_w = text_w(s, "180") + 10;
    int lab_step = (h.h >= 8 * (FONT_H * s + 4)) ? 20 : 40;
    for (int bpm = 40; bpm <= 160; bpm += 20) {
        int y = h.y + h.h - 1 - (int)((bpm - 30) / 150.0f * (h.h - 1));
        hline(&fb, h.x + lab_w, h.x + h.w - 1, y, bpm == 60 || bpm == 100 ? C_GRID_MAJ : C_GRID_MIN);
        if (bpm % lab_step == 0 && h.h >= 3 * FONT_H * s) {
            char b[8];
            snprintf(b, sizeof(b), "%d", bpm);
            text(&fb, h.x + 4, y - FONT_H * s / 2, s, C_TEXT_DIM, b);
        }
    }
    for (int m = 0; m <= 5; m++) {
        int x = h.x + lab_w + (int)(m / 5.0f * (h.w - lab_w - 1));
        vline(&fb, x, h.y, h.y + h.h - 1, C_GRID_MIN);
    }
    text(&fb, h.x + lab_w + 6, h.y + 4, s, C_TEXT_DIM, "HR TREND 5 MIN");
    frame_rect(&fb, h, C_BORDER);

    /* footer */
    const char *help = r->nch > 1
        ? "Q QUIT  SPACE FREEZE  +/-/A GAIN  [ ] SPEED  L LEADS  M SWEEP  F FILTER  N NOTCH  S SNAP"
        : "Q QUIT  SPACE FREEZE  +/-/A GAIN  [ ] SPEED  M SWEEP  F FILTER  N NOTCH  S SNAPSHOT";
    int fs_ = s;
    if (text_w(fs_, help) > r->ftr.w) fs_ = 1;
    text(&fb, r->ftr.x, r->ftr.y + (r->ftr.h - FONT_H * fs_) / 2, fs_, C_TEXT_DIM, help);

    r->bg_valid = 1;
}

/* ---- history ---------------------------------------------------------- */

static int hist_alloc(hist_t *h, int cap, int nch)
{
    memset(h, 0, sizeof(*h));
    for (int c = 0; c < nch; c++) {
        h->ecg[c] = calloc((size_t)cap, sizeof(float));
        h->raw[c] = calloc((size_t)cap, sizeof(float));
        if (!h->ecg[c] || !h->raw[c])
            return -1;
    }
    h->lo = calloc((size_t)cap, 1);
    return h->lo ? 0 : -1;
}

static void hist_free(hist_t *h)
{
    for (int c = 0; c < ECG_MAX_CH; c++) { free(h->ecg[c]); free(h->raw[c]); }
    free(h->lo);
}

static void hist_copy(hist_t *dst, const hist_t *src, int cap, int nch)
{
    for (int c = 0; c < nch; c++) {
        memcpy(dst->ecg[c], src->ecg[c], sizeof(float) * (size_t)cap);
        memcpy(dst->raw[c], src->raw[c], sizeof(float) * (size_t)cap);
    }
    memcpy(dst->lo, src->lo, (size_t)cap);
    dst->total = src->total;
    memcpy(dst->beats, src->beats, sizeof(src->beats));
    dst->beat_pos = src->beat_pos;
    dst->beat_count = src->beat_count;
    memcpy(dst->hr_trend, src->hr_trend, sizeof(src->hr_trend));
    dst->hr_pos = src->hr_pos;
    dst->hr_count = src->hr_count;
}

/* ---- public API -------------------------------------------------------- */

render_t *render_create(int w, int h, float fs, int nch)
{
    render_t *r = calloc(1, sizeof(*r));
    if (!r)
        return NULL;
    r->w = w; r->h = h; r->fs = fs;
    r->nch = nch < 1 ? 1 : (nch > ECG_MAX_CH ? ECG_MAX_CH : nch);
    r->speed_mm_s = 25.0f;
    r->gain_req = 0.0f;
    r->leadset = 2;
    r->cap = (int)(fs * HIST_SECONDS);
    r->bg = calloc((size_t)w * h, sizeof(uint32_t));
    if (!r->bg || hist_alloc(&r->live, r->cap, r->nch) || hist_alloc(&r->frz, r->cap, r->nch)) {
        render_destroy(r);
        return NULL;
    }
    layout(r);
    return r;
}

void render_destroy(render_t *r)
{
    if (!r)
        return;
    hist_free(&r->live);
    hist_free(&r->frz);
    free(r->bg);
    free(r);
}

void render_push(render_t *r, const float *mv, const float *raw_v, uint32_t lo_flags)
{
    hist_t *h = &r->live;
    size_t i = (size_t)(h->total % (uint64_t)r->cap);
    for (int c = 0; c < r->nch; c++) {
        h->ecg[c][i] = mv[c];
        h->raw[c][i] = raw_v[c];
    }
    h->lo[i] = (uint8_t)lo_flags;
    h->total++;
}

void render_beat(render_t *r, int64_t k)
{
    hist_t *h = &r->live;
    h->beats[h->beat_pos] = k;
    h->beat_pos = (h->beat_pos + 1) % BEAT_RING;
    if (h->beat_count < BEAT_RING) h->beat_count++;
}

void render_hr_trend(render_t *r, float bpm)
{
    hist_t *h = &r->live;
    h->hr_trend[h->hr_pos] = bpm;
    h->hr_pos = (h->hr_pos + 1) % HR_TREND_N;
    if (h->hr_count < HR_TREND_N) h->hr_count++;
}

void render_set_leadset(render_t *r, int n)
{
    r->leadset = (n >= 6) ? 6 : (n == 3 ? 3 : 2);
    layout(r);
}

int   render_leadset(const render_t *r)        { return r->nch < 2 ? 1 : r->leadset; }
void  render_set_speed(render_t *r, float mm_s) { r->speed_mm_s = mm_s; r->bg_valid = 0; }
void  render_set_gain(render_t *r, float mm_mv) { r->gain_req = mm_mv; layout(r); }
float render_gain(const render_t *r)            { return r->gain_mm_mv; }
void  render_set_sweep(render_t *r, int sweep)  { r->sweep = sweep; }

void render_set_frozen(render_t *r, int frozen)
{
    if (frozen && !r->frozen)
        hist_copy(&r->frz, &r->live, r->cap, r->nch);
    r->frozen = frozen;
}

/* Map a window position p (0..N-1) to an absolute sample index, or -1. */
static int64_t pos_to_index(const render_t *r, const hist_t *h, int64_t N, int64_t p)
{
    int64_t T = (int64_t)h->total;
    int64_t k;
    if (r->sweep) {
        int64_t pos  = T % N;
        int64_t base = T - pos;
        k = (p < pos) ? base + p : base + p - N;
    } else {
        k = T - N + p;
    }
    if (k < 0 || k >= T || T - k > r->cap)
        return -1;
    return k;
}

static int in_sweep_gap(const render_t *r, int64_t p, int64_t N, int64_t sweep_pos, int64_t gap)
{
    if (!r->sweep)
        return 0;
    int64_t d = p - sweep_pos;
    if (d < 0) d += N;
    return d < gap;
}

static float sample_value(const render_t *r, const hist_t *h, lead_id_t lead, size_t i)
{
    float I  = h->ecg[0][i];
    float II = r->nch > 1 ? h->ecg[1][i] : 0.0f;
    return lead_value(lead, I, II);
}

/* Draw one trace (lead row or raw strip) column by column using the
 * per-column min/max, joined to the previous column. */
typedef struct {
    int      kind;          /* 0 = lead row, 1 = raw strip */
    lead_id_t lead;
    int      ch;
    int      y0, y1;        /* clip range (inclusive)      */
    int      base;          /* baseline y (lead rows)      */
    float    scale;         /* px per unit                 */
    float    vmin;          /* raw strip: value at y1      */
    uint32_t lo_mask;
    uint32_t colour;
    int      pen;           /* pen thickness in px         */
} trace_t;

static void draw_trace(render_t *r, fb_t *fb, const hist_t *h, int N, const trace_t *t)
{
    const float spp = (float)N / (float)r->ecg.w;
    const int64_t sweep_pos = (int64_t)(h->total % (uint64_t)N);
    const int64_t gap = (int64_t)(0.25f * r->fs);
    int have_prev = 0, prev_y = 0;

    for (int c = 0; c < r->ecg.w; c++) {
        int64_t p0 = (int64_t)(c * spp), p1 = (int64_t)((c + 1) * spp);
        if (p1 <= p0) p1 = p0 + 1;
        if (p1 > N) p1 = N;

        int skip = 0;
        for (int64_t p = p0; p < p1 && !skip; p++)
            skip = in_sweep_gap(r, p, N, sweep_pos, gap);
        if (skip) { have_prev = 0; continue; }

        int ymin = 1 << 30, ymax = -(1 << 30), last_y = 0, n = 0, broken = 0;
        for (int64_t p = p0; p < p1; p++) {
            int64_t k = pos_to_index(r, h, N, p);
            if (k < 0) { broken = 1; continue; }
            size_t i = (size_t)(k % r->cap);
            if (h->lo[i] & t->lo_mask) { broken = 1; continue; }
            int y;
            if (t->kind == 0)
                y = t->base - (int)lrintf(sample_value(r, h, t->lead, i) * t->scale);
            else
                y = t->y1 - (int)lrintf((h->raw[t->ch][i] - t->vmin) * t->scale);
            if (y < t->y0) y = t->y0;
            if (y > t->y1) y = t->y1;
            if (y < ymin) ymin = y;
            if (y > ymax) ymax = y;
            last_y = y;
            n++;
        }
        if (n == 0) { have_prev = 0; continue; }
        if (have_prev && !broken) {
            if (prev_y < ymin) ymin = prev_y;
            if (prev_y > ymax) ymax = prev_y;
        }
        int x = r->ecg.x + c;
        if (t->pen > 1)
            fill(fb, x, ymin - (t->pen - 1) / 2, t->pen, ymax - ymin + t->pen, t->colour);
        else
            vline(fb, x, ymin, ymax, t->colour);
        prev_y = last_y;
        have_prev = 1;
    }
}

static void draw_traces(render_t *r, fb_t *fb, const hist_t *h, uint32_t lo_now, int N)
{
    const float spp = (float)N / (float)r->ecg.w;
    const float px_per_mv = r->gain_mm_mv * r->px_per_mm;
    const int64_t T = (int64_t)h->total;
    const int64_t sweep_pos = T % N;
    const int64_t gap = (int64_t)(0.25f * r->fs);
    const int s = ui_scale(r);
    const int pen = r->nrows >= 6 ? 1 : 2;

    /* lead rows */
    for (int i = 0; i < r->nrows; i++) {
        rect_t row = r->row[i];
        lead_id_t lead = r->row_lead[i];
        trace_t t = {
            .kind = 0, .lead = lead, .y0 = row.y + 1, .y1 = row.y + row.h - 2,
            .base = row_baseline(&row), .scale = px_per_mv,
            .lo_mask = r->nch > 1 ? lead_lo_mask(lead) : LO_CH(0),
            .colour = lead <= LEAD_II ? C_TRACE : C_TRACE_DER, .pen = pen,
        };
        draw_trace(r, fb, h, N, &t);
        if (!r->frozen && (lo_now & t.lo_mask)) {
            const char *msg = "LEAD OFF";
            text(fb, row.x + row.w - text_w(s, msg) - 8, row.y + 5, s, C_ALARM, msg);
        }
    }

    /* raw strips, each autoscaled over the visible window */
    char b[48];
    for (int c = 0; c < r->nch; c++) {
        int ry0 = r->raw.y + r->raw.h * c / r->nch + 3;
        int ry1 = r->raw.y + r->raw.h * (c + 1) / r->nch - 3;
        float vmin = 1e9f, vmax = -1e9f;
        for (int64_t p = 0; p < N; p++) {
            int64_t k = pos_to_index(r, h, N, p);
            if (k < 0) continue;
            float v = h->raw[c][k % r->cap];
            if (v < vmin) vmin = v;
            if (v > vmax) vmax = v;
        }
        if (vmax < vmin) { vmin = 0.0f; vmax = 3.3f; }
        if (vmax - vmin < 0.02f) { float m = 0.5f * (vmin + vmax); vmin = m - 0.01f; vmax = m + 0.01f; }
        trace_t t = {
            .kind = 1, .ch = c, .y0 = ry0, .y1 = ry1, .vmin = vmin,
            .scale = (float)(ry1 - ry0) / (vmax - vmin),
            .lo_mask = 0,                 /* show the railed output too */
            .colour = c == 0 ? C_RAW0 : C_RAW1, .pen = 1,
        };
        draw_trace(r, fb, h, N, &t);
        /* labels on a backing box so the trace never obscures them */
        const char *name = c == 0 ? "RAW I" : "RAW II";
        fill(fb, r->raw.x + 2, ry0, text_w(s, name) + 8, FONT_H * s + 4, C_PANEL);
        text(fb, r->raw.x + 6, ry0 + 2, s, c == 0 ? C_RAW0 : C_RAW1, name);
        snprintf(b, sizeof(b), "%.2f-%.2f V", vmin, vmax);
        int bw = text_w(s, b);
        fill(fb, r->raw.x + r->raw.w - bw - 10, ry0, bw + 8, FONT_H * s + 4, C_PANEL);
        text(fb, r->raw.x + r->raw.w - bw - 6, ry0 + 2, s, C_TEXT_DIM, b);
    }

    /* sweep cursor */
    if (r->sweep) {
        int xc = r->ecg.x + (int)(sweep_pos / spp);
        vline(fb, xc, r->ecg.y + 1, r->ecg.y + r->ecg.h - 2, C_TRACE_DIM);
    }

    /* beat markers: triangle at the top of the lead area, tick per row */
    for (int b2 = 0; b2 < h->beat_count; b2++) {
        int64_t k = h->beats[b2];
        if (k < 0 || k >= T || T - k >= N) continue;
        int64_t p = r->sweep ? k % N : k - (T - N);
        if (in_sweep_gap(r, p, N, sweep_pos, gap)) continue;
        int x = r->ecg.x + (int)(p / spp);
        for (int t = 0; t < 6; t++)
            hline(fb, x - 5 + t, x + 5 - t, r->ecg.y + 3 + t, C_MARK);
        for (int i = 1; i < r->nrows; i++)
            vline(fb, x, r->row[i].y + 1, r->row[i].y + 4, C_MARK);
    }
}

static void draw_hr_trend(render_t *r, fb_t *fb, const hist_t *h)
{
    rect_t t = r->hrp;
    int s = ui_scale(r);
    int lab_w = text_w(s, "180") + 10;
    int x0 = t.x + lab_w, xw = t.w - lab_w - 1;
    int have_prev = 0, px = 0, py = 0;
    for (int i = 0; i < h->hr_count; i++) {
        /* oldest first; newest point at the right edge */
        int idx = (h->hr_pos - h->hr_count + i + HR_TREND_N) % HR_TREND_N;
        float bpm = h->hr_trend[idx];
        int age = h->hr_count - 1 - i;                     /* seconds ago */
        int x = x0 + xw - (int)((float)age / (HR_TREND_N - 1) * xw);
        if (bpm <= 0.0f) { have_prev = 0; continue; }
        if (bpm < 30.0f) bpm = 30.0f;
        if (bpm > 180.0f) bpm = 180.0f;
        int y = t.y + t.h - 1 - (int)((bpm - 30.0f) / 150.0f * (t.h - 1));
        if (have_prev) {
            line(fb, px, py, x, y, C_HR);
            line(fb, px, py + 1, x, y + 1, C_HR);
        } else {
            fill(fb, x - 1, y - 1, 3, 3, C_HR);
        }
        px = x; py = y; have_prev = 1;
    }
}

static void draw_header(render_t *r, fb_t *fb, const render_info_t *in)
{
    rect_t h = r->hdr;
    int s  = ui_scale(r);
    int big = (h.h - 8) / FONT_H;  if (big < 3) big = 3;
    char b[128];

    text(fb, h.x, h.y + 4, s + 1, C_TEXT, "ECGMON");
    snprintf(b, sizeof(b), "QNX 8  %s  %.0f HZ  %d CH", in->adc_name ? in->adc_name : "?",
             in->fs, r->nch);
    text(fb, h.x, h.y + 4 + (FONT_H + 3) * (s + 1), s, C_TEXT_DIM, b);
    text(fb, h.x, h.y + 4 + (FONT_H + 3) * (s + 1) + (FONT_H + 3) * s, s, C_WARN,
         "NOT A MEDICAL DEVICE");

    /* heart rate: unknown only if every measured lead is off */
    int all_off = ((in->lo_flags & LO_CH(0)) != 0) &&
                  (r->nch < 2 || (in->lo_flags & LO_CH(1)) != 0);
    int hx = h.x + h.w / 2 - text_w(big, "000") / 2;
    int hy = h.y + (h.h - FONT_H * big) / 2;
    if (in->hr_bpm > 0.0f && !all_off)
        snprintf(b, sizeof(b), "%3d", (int)lrintf(in->hr_bpm));
    else
        snprintf(b, sizeof(b), "---");
    int tw = text(fb, hx, hy, big, all_off ? C_TEXT_DIM : C_TRACE, b);
    text(fb, hx + tw + 6, hy + FONT_H * big - FONT_H * s, s, C_TEXT_DIM, "BPM");
    int hs = FONT_H * big / 3;
    if (!all_off && in->since_beat_s >= 0.0 && in->since_beat_s < 0.15)
        heart(fb, hx - hs - 10, hy + FONT_H * big / 2, hs, C_ALARM);

    /* right-hand status block */
    int lh = (FONT_H + 3) * s;
    int rx = h.x + h.w;
    snprintf(b, sizeof(b), "%g MM/S  %g MM/MV%s  %s", r->speed_mm_s, r->gain_mm_mv,
             r->gain_req > 0.0f ? "" : " AUTO", r->sweep ? "SWEEP" : "SCROLL");
    text(fb, rx - text_w(s, b), h.y + 4, s, C_TEXT, b);
    if (in->filter_on) {
        if (in->notch_hz > 0)
            snprintf(b, sizeof(b), "FILTER %.2g-%.0f HZ  NOTCH %.0f HZ", in->hp_hz, in->lp_hz, in->notch_hz);
        else
            snprintf(b, sizeof(b), "FILTER %.2g-%.0f HZ  NOTCH OFF", in->hp_hz, in->lp_hz);
    } else {
        snprintf(b, sizeof(b), "FILTER OFF (0.05 HZ DC BLOCK)");
    }
    text(fb, rx - text_w(s, b), h.y + 4 + lh, s, in->filter_on ? C_TEXT_DIM : C_WARN, b);
    snprintf(b, sizeof(b), "LATE MAX %.0f US  DROP %llu  ERR %llu",
             in->late_max_us, (unsigned long long)in->dropped,
             (unsigned long long)in->read_errors);
    text(fb, rx - text_w(s, b), h.y + 4 + 2 * lh, s,
         (in->dropped || in->read_errors) ? C_WARN : C_TEXT_DIM, b);
    int up = (int)in->uptime_s;
    snprintf(b, sizeof(b), "%s  %02d:%02d:%02d",
             in->lo_available ? "LEAD-OFF DET ON" : "LEAD-OFF DET OFF",
             up / 3600, (up / 60) % 60, up % 60);
    text(fb, rx - text_w(s, b), h.y + 4 + 3 * lh, s, C_TEXT_DIM, b);
}

/* "LEADS OFF  RA LL" - electrode names from the LO+/LO- bits. */
static void leads_off_text(const render_t *r, uint32_t lo, char *buf, size_t n)
{
    const char *names[2 * ECG_MAX_CH];
    int k = 0;
    for (int c = 0; c < r->nch; c++) {
        const char *cand[2] = {
            (lo & LO_MINUS_CH(c)) ? lead_neg_electrode[c] : NULL,
            (lo & LO_PLUS_CH(c))  ? lead_pos_electrode[c] : NULL,
        };
        for (int j = 0; j < 2; j++) {
            if (!cand[j]) continue;
            int dup = 0;
            for (int m = 0; m < k; m++) dup |= strcmp(names[m], cand[j]) == 0;
            if (!dup) names[k++] = cand[j];
        }
    }
    snprintf(buf, n, "LEADS OFF");
    for (int m = 0; m < k; m++) {
        size_t len = strlen(buf);
        snprintf(buf + len, n - len, "  %s", names[m]);
    }
}

void render_frame(render_t *r, fb_t *fb, const render_info_t *in)
{
    if (!r->bg_valid)
        draw_background(r);

    for (int y = 0; y < fb->h && y < r->h; y++)
        memcpy(fb->px + (size_t)y * fb->stride, r->bg + (size_t)y * r->w,
               sizeof(uint32_t) * (size_t)(fb->w < r->w ? fb->w : r->w));

    const hist_t *h = r->frozen ? &r->frz : &r->live;
    int N = win_samples(r);
    draw_traces(r, fb, h, in->lo_flags, N);
    draw_hr_trend(r, fb, h);
    draw_header(r, fb, in);

    int s = ui_scale(r);
    rect_t e = r->ecg;
    if (in->lo_flags) {
        char b[64];
        leads_off_text(r, in->lo_flags, b, sizeof(b));
        int bs = s * (r->w >= 1000 ? 3 : 2);
        int tw = text_w(bs, b);
        int bx = e.x + (e.w - tw) / 2, by = e.y + e.h / 2 - FONT_H * bs / 2;
        fill(fb, bx - 16, by - 12, tw + 32, FONT_H * bs + 24, C_BG);
        frame_rect(fb, (rect_t){ bx - 16, by - 12, tw + 32, FONT_H * bs + 24 }, C_ALARM);
        text(fb, bx, by, bs, C_ALARM, b);
    }
    if (r->frozen) {
        const char *f = "FROZEN";
        text(fb, e.x + e.w - text_w(s * 2, f) - 10, e.y + 8, s * 2, C_WARN, f);
    }
}

int fb_write_ppm(const fb_t *fb, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    fprintf(f, "P6\n%d %d\n255\n", fb->w, fb->h);
    unsigned char *row = malloc((size_t)fb->w * 3);
    if (!row) { fclose(f); return -1; }
    for (int y = 0; y < fb->h; y++) {
        const uint32_t *src = fb->px + (size_t)y * fb->stride;
        for (int x = 0; x < fb->w; x++) {
            row[3 * x + 0] = (unsigned char)(src[x] >> 16);
            row[3 * x + 1] = (unsigned char)(src[x] >> 8);
            row[3 * x + 2] = (unsigned char)(src[x]);
        }
        fwrite(row, 3, (size_t)fb->w, f);
    }
    free(row);
    return fclose(f) == 0 ? 0 : -1;
}

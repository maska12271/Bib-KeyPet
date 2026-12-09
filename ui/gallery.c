#include "gallery.h"
#include "bib.h"
#include "doodle.h"
#include "phone.h"
#include "shell.h"
#include "src/libs/tjpgd/tjpgd.h"
#include "theme.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define COLS 3
#define CELL 112
#define GAP 6
#define ROWH (CELL + GAP)
#define TOP 84                  /* the first row clear of the round glass's corners */
#define PARTS_MAX 104           /* 2 + 10 x 10 tiles: a long edge of 2560 */
#define SRC_MAX SCR             /* a part's side at most: the overview's (tiles are GAL_TILE) */
#define POOL (10 * 1024)        /* the decoder's tables */
#define LIT_MS (2 * 60 * 1000)  /* looked at: the screen stays on this long */
#define TAP_MS 400
#define DOUBLE_MS 380
#define PINCH_MS 30             /* two fingers moving: the quick look redrawn this often */
#define SNAP (SCR / 2)          /* the quick look's own picture: the screen at half size */
#define ZOOM_MAX 2.0f           /* the photo's own pixels twice over at most, */
#define ZOOM_RANGE 4.0f         /* but always four times the whole photo */

enum { M_GRID, M_VIEW };

typedef struct { gal_head_t h; gal_part_t part[PARTS_MAX]; int n; } info_t;
typedef struct { int16_t x0, y0, x1, y1; } rect16_t;

typedef struct { /* one block while the app is open, not many small ones: internal RAM is short */
    info_t in, tin;                           /* the photo looked at; a thumbnail's */
    uint8_t hb[sizeof(gal_head_t) + PARTS_MAX * sizeof(gal_part_t)];
    int16_t col[SCR], row[SCR];               /* a draw under way: each screen column's and row's pixel of the part */
    int16_t xs[SRC_MAX + 2], ys[SRC_MAX + 2]; /* the other way: the first screen column and row showing each */
    rect16_t drawn[1 + PARTS_MAX];            /* what of each source is on screen, on the scaled photo (0 the overview, 1.. the tiles) */
} work_t;

static const gal_host_t *host;
static work_t *w;

static struct {
    lv_obj_t *page;
    int mode, shown;           /* shown: the photo looked at, or last looked at */
    bool swapped;              /* the screen takes byte-swapped RGB565 */
    uint32_t since;            /* the last touch */
    lv_timer_t *timer;
    /* the grid */
    lv_obj_t *grid, *cell[GAL_MAX];
    lv_obj_t *thumb[GAL_MAX];
    lv_draw_buf_t *thumb_buf[GAL_MAX];
    /* one photo */
    lv_draw_buf_t *buf;        /* the frame: the photo as it is on screen */
    lv_obj_t *canvas, *label;
    lv_timer_t *label_timer;
    float s, fit, smax;        /* screen pixels per photo pixel: now, the whole photo, the most */
    int ox, oy;                /* the scaled photo's pixel at the screen's top left (negative: a margin) */
    uint32_t panned, repaired;
    struct {
        bool down, moved, two, multi; /* two: a pinch now; multi: this touch has been one */
        lv_point_t start, last;
        uint32_t t0, tap_at, drawn;
        lv_point_t tap_p;
        float d0, s0;          /* a pinch: the fingers' first distance, the scale then */
        float ix, iy;          /* the photo's pixel under their middle */
        int ox0, oy0;          /* the screen as the quick look's picture has it */
        uint16_t *snap;
    } t;
    struct { bool down; int x, y; } f2;
} g;

static int count(void) { return host ? host->count() : 0; }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ---------- the decoder ---------- */

typedef struct {
    const uint8_t *src;
    size_t n, at;
    lv_draw_buf_t *dst;
    int ox, oy;                  /* as it is: where the JPEG's own top left lands in dst */
    int cx0, cy0, cx1, cy1;      /* only this part of dst is written */
    bool map;                    /* through w's columns and rows (a photo at any scale), not as it is (a thumbnail) */
    int sw, sh;                  /* mapped: the part's size, as the photo's head says */
} jctx_t;

static size_t j_in(JDEC *jd, uint8_t *buf, size_t n)
{
    jctx_t *c = jd->device;
    size_t k = c->n - c->at < n ? c->n - c->at : n;
    if (buf) memcpy(buf, c->src + c->at, k);
    c->at += k;
    return k;
}

static inline uint16_t px565(const uint8_t *p)
{
    uint16_t v = (uint16_t)((p[2] & 0xF8) << 8 | (p[1] & 0xFC) << 3 | p[0] >> 3); /* TJpgDec gives B, G, R */
    return g.swapped ? (uint16_t)(v << 8 | v >> 8) : v;
}

static int j_out(JDEC *jd, void *bm, JRECT *r)
{
    jctx_t *c = jd->device;
    int w_ = r->right - r->left + 1;
    const uint8_t *p = bm;
    size_t st = c->dst->header.stride;
    if (c->map) {
        if (r->right >= c->sw || r->bottom >= c->sh) return 0; /* not the size the head said: damaged */
        int ya = w->ys[r->top], yb = w->ys[r->bottom + 1], xa = w->xs[r->left], xb = w->xs[r->right + 1];
        if (ya >= c->cy1) return 0; /* the rest is below what is wanted */
        for (int y = ya; y < yb; y++) {
            const uint8_t *s = p + (size_t)(w->row[y] - r->top) * w_ * 3;
            uint16_t *row = (uint16_t *)(c->dst->data + (size_t)y * st);
            for (int x = xa; x < xb; x++) row[x] = px565(s + (w->col[x] - r->left) * 3);
        }
        return 1;
    }
    if (r->top + c->oy >= c->cy1) return 0;
    for (int y = r->top; y <= r->bottom; y++, p += w_ * 3) {
        int dy = y + c->oy;
        if (dy < c->cy0 || dy >= c->cy1) continue;
        uint16_t *row = (uint16_t *)(c->dst->data + (size_t)dy * st);
        int k0 = c->cx0 - (r->left + c->ox), k1 = c->cx1 - (r->left + c->ox);
        if (k0 < 0) k0 = 0;
        if (k1 > w_) k1 = w_;
        for (int k = k0; k < k1; k++) row[r->left + c->ox + k] = px565(p + k * 3);
    }
    return 1;
}

static bool jpeg(const uint8_t *src, size_t n, jctx_t *c)
{
    c->src = src, c->n = n, c->at = 0;
    void *pool = malloc(POOL);
    if (!pool) return false;
    JDEC jd;
    bool ok = false;
    if (jd_prepare(&jd, j_in, pool, POOL, c) == JDR_OK) {
        JRESULT r = jd_decomp(&jd, j_out, 0);
        ok = r == JDR_OK || r == JDR_INTR;
    }
    free(pool);
    return ok;
}

/* ---------- a photo's parts ---------- */

static bool head(int i, info_t *o)
{
    uint8_t *b = w->hb;
    uint32_t size = host ? host->size(i) : 0, n = size < sizeof w->hb ? size : (uint32_t)sizeof w->hb;
    if (n < sizeof(gal_head_t) || !host->read(i, 0, b, n)) return false;
    memcpy(&o->h, b, sizeof o->h);
    o->n = 2 + o->h.cols * o->h.rows;
    if (o->h.magic != GAL_MAGIC || !o->h.w || !o->h.h || !o->h.ow || !o->h.oh || o->h.ow > SCR || o->h.oh > SCR || o->n > PARTS_MAX ||
        o->h.tile > SRC_MAX || sizeof o->h + o->n * sizeof(gal_part_t) > n)
        return false;
    memcpy(o->part, b + sizeof o->h, o->n * sizeof(gal_part_t));
    for (int k = 0; k < o->n; k++)
        if (o->part[k].off > size || o->part[k].len > size - o->part[k].off) return false;
    if (o->h.tile && (o->h.cols != (o->h.w + o->h.tile - 1) / o->h.tile || o->h.rows != (o->h.h + o->h.tile - 1) / o->h.tile)) return false;
    return true;
}

static bool draw_part(int i, const info_t *in, int k, jctx_t *c) /* part k of photo i into c->dst */
{
    uint8_t *b = malloc(in->part[k].len ? in->part[k].len : 1);
    bool ok = b && host->read(i, in->part[k].off, b, in->part[k].len) && jpeg(b, in->part[k].len, c);
    free(b);
    return ok;
}

/* ---------- the grid ---------- */

static void grid_free_thumb(int i)
{
    if (g.thumb[i]) lv_obj_delete(g.thumb[i]), g.thumb[i] = NULL;
    if (g.thumb_buf[i]) lv_draw_buf_destroy(g.thumb_buf[i]), g.thumb_buf[i] = NULL;
}

static void grid_load_thumb(int i)
{
    lv_color_format_t cf = g.swapped ? LV_COLOR_FORMAT_RGB565_SWAPPED : LV_COLOR_FORMAT_RGB565;
    lv_draw_buf_t *b = lv_draw_buf_create(GAL_THUMB, GAL_THUMB, cf, 0);
    if (!b) return;
    lv_draw_buf_clear(b, NULL);
    jctx_t c = {.dst = b, .cx1 = GAL_THUMB, .cy1 = GAL_THUMB};
    if (!head(i, &w->tin) || !draw_part(i, &w->tin, 0, &c)) { lv_draw_buf_destroy(b); b = NULL; }
    if (!b) return;
    const int R = 14; /* the corners rounded here, a pixel at a time: no clipping layer on the board */
    uint16_t bg = (uint16_t)(((th->bg >> 19) & 31) << 11 | ((th->bg >> 10) & 63) << 5 | ((th->bg >> 3) & 31));
    if (g.swapped) bg = (uint16_t)(bg << 8 | bg >> 8);
    for (int y = 0; y < R; y++)
        for (int x = 0; x < R; x++) {
            int dx = R - x, dy = R - y;
            if (dx * dx + dy * dy <= R * R) continue;
            uint16_t *top = (uint16_t *)(b->data + (size_t)y * b->header.stride), *bot = (uint16_t *)(b->data + (size_t)(GAL_THUMB - 1 - y) * b->header.stride);
            top[x] = top[GAL_THUMB - 1 - x] = bot[x] = bot[GAL_THUMB - 1 - x] = bg;
        }
    g.thumb_buf[i] = b;
    g.thumb[i] = lv_image_create(g.cell[i]);
    lv_image_set_src(g.thumb[i], b);
    lv_obj_remove_flag(g.thumb[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(g.thumb[i]);
}

static void grid_tick(lv_timer_t *t) /* one thumbnail a turn: those on screen and a row beyond; the far ones let go */
{
    (void)t;
    if (g.mode != M_GRID || !g.grid) return;
    int y = lv_obj_get_scroll_y(g.grid), n = count();
    for (int i = 0; i < n && i < GAL_MAX; i++) {
        int top = TOP + (i / COLS) * ROWH;
        if (g.thumb[i] && (top + CELL < y - 3 * ROWH || top > y + SCR + 3 * ROWH)) grid_free_thumb(i);
    }
    for (int i = 0; i < n && i < GAL_MAX; i++) {
        int top = TOP + (i / COLS) * ROWH;
        if (!g.thumb[i] && top + CELL > y - ROWH && top < y + SCR + ROWH) { grid_load_thumb(i); return; }
    }
}

static void view_open(int i);

static void cell_click(lv_event_t *e) { view_open((int)(intptr_t)lv_event_get_user_data(e)); }

static void grid_build(void)
{
    int n = count() < GAL_MAX ? count() : GAL_MAX;
    for (int k = 0; k < GAL_MAX; k++) grid_free_thumb(k);
    lv_obj_clean(g.page);
    g.grid = NULL, g.canvas = g.label = NULL;
    if (!n) {
        if (phone_missing(g.page, NEED_BT, ICON_GALLERY, "gallery")) return;
        lv_obj_t *img = lv_image_create(g.page);
        lv_image_set_src(img, shell_icon(ICON_GALLERY));
        lv_obj_align(img, LV_ALIGN_CENTER, 0, -60);
        lv_obj_t *l = th_text(g.page, th->small, th->dim, th_label(tr(TX_GAL_EMPTY)));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 70);
        return;
    }
    g.grid = lv_obj_create(g.page);
    lv_obj_remove_style_all(g.grid);
    lv_obj_set_size(g.grid, SCR, SCR);
    lv_obj_set_scrollbar_mode(g.grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(g.grid, LV_DIR_VER);
    lv_obj_set_style_pad_bottom(g.grid, TOP - GAP, 0);
    int x0 = (SCR - (COLS * CELL + (COLS - 1) * GAP)) / 2;
    for (int i = 0; i < n; i++) {
        lv_obj_t *c = th_box(g.grid, x0 + (i % COLS) * (CELL + GAP), TOP + (i / COLS) * ROWH, CELL, CELL, 14, th->panel);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
        lv_obj_add_event_cb(c, cell_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        g.cell[i] = c;
    }
    int at = TOP + (g.shown / COLS) * ROWH + CELL / 2 - SCR / 2; /* the one looked at last, in the middle */
    lv_obj_update_layout(g.grid);
    lv_obj_scroll_to_y(g.grid, at < 0 ? 0 : at, LV_ANIM_OFF);
    if (!g.timer) g.timer = lv_timer_create(grid_tick, 25, NULL);
}

/* ---------- one photo ----------
   The photo is drawn at any scale from its sources: the overview while it is whole on screen, else the tiles. The frame
   keeps what is drawn; a drag moves it at once and clears what it uncovers, and repair() then draws, a source at a time
   between frames, whatever on screen is not drawn yet (drawn[] says how much of each is). Two fingers scale a half-size
   picture of the screen as it was (the quick look), and the sources sharpen it from where the fingers let go. */

static bool zoomed(void) { return g.mode == M_VIEW && g.s > g.fit * 1.01f; }

static bool use_tiles(void) { return w->in.h.tile && zoomed(); }

static int scaled(int i) { return (int)ceilf(i * g.s - 0.5f); } /* where the photo's pixel i begins on the scaled photo */

static void clear_rect(int x0, int y0, int x1, int y1)
{
    for (int y = y0; y < y1; y++) memset(g.buf->data + (size_t)y * g.buf->header.stride + (size_t)x0 * 2, 0, (size_t)(x1 - x0) * 2);
}

static void ends(int size, int *lo, int *hi) /* where the screen's origin can be along an axis of this many scaled pixels */
{
    *lo = size < SCR ? -(SCR - size) / 2 : 0;
    *hi = size < SCR ? *lo : size - SCR;
}

static void clamp_origin(void)
{
    int lx, hx, ly, hy;
    ends(scaled(w->in.h.w), &lx, &hx);
    ends(scaled(w->in.h.h), &ly, &hy);
    g.ox = clampi(g.ox, lx, hx), g.oy = clampi(g.oy, ly, hy);
}

static void forget(void) { memset(w->drawn, 0, sizeof w->drawn); }

static void src_rect(int k, int r[4]) /* source k on the scaled photo */
{
    const gal_head_t *h = &w->in.h;
    if (!k) {
        r[0] = r[1] = 0, r[2] = scaled(h->w), r[3] = scaled(h->h);
        return;
    }
    int T = h->tile, x = (k - 1) % h->cols * T, y = (k - 1) / h->cols * T;
    r[0] = scaled(x), r[1] = scaled(y), r[2] = scaled(x + T < h->w ? x + T : h->w), r[3] = scaled(y + T < h->h ? y + T : h->h);
}

static void draw_source(int k, int x0, int y0, int x1, int y1) /* source k into the screen's rectangle: only the pixels it holds */
{
    const gal_head_t *h = &w->in.h;
    int part = 1, u0 = 0, v0 = 0, sw = h->ow, sh = h->oh;
    float ax = (float)h->ow / h->w / g.s, ay = (float)h->oh / h->h / g.s;
    if (k) {
        int T = h->tile;
        part = 1 + k, u0 = (k - 1) % h->cols * T, v0 = (k - 1) / h->cols * T;
        sw = h->w - u0 < T ? h->w - u0 : T, sh = h->h - v0 < T ? h->h - v0 : T;
        ax = ay = 1 / g.s;
    }
    for (int x = x0; x < x1; x++) w->col[x] = (int16_t)((int)floorf((x + g.ox + 0.5f) * ax) - u0);
    for (int y = y0; y < y1; y++) w->row[y] = (int16_t)((int)floorf((y + g.oy + 0.5f) * ay) - v0);
    for (int u = 0, x = x0; u <= sw; u++) {
        while (x < x1 && w->col[x] < u) x++;
        w->xs[u] = (int16_t)x;
    }
    for (int v = 0, y = y0; v <= sh; v++) {
        while (y < y1 && w->row[y] < v) y++;
        w->ys[v] = (int16_t)y;
    }
    jctx_t j = {.dst = g.buf, .map = true, .sw = sw, .sh = sh, .cy1 = y1};
    draw_part(g.shown, &w->in, part, &j);
}

static bool repair(void) /* the source nearest the middle whose part on screen is not all drawn: drawn; false: none left */
{
    bool tiles = use_tiles();
    int k1 = tiles ? 1 + w->in.h.cols * w->in.h.rows : 1, best = -1, bd = 0, br[4] = {0};
    for (int k = tiles ? 1 : 0; k < k1; k++) {
        int r[4];
        src_rect(k, r);
        if (r[0] < g.ox) r[0] = g.ox;
        if (r[1] < g.oy) r[1] = g.oy;
        if (r[2] > g.ox + SCR) r[2] = g.ox + SCR;
        if (r[3] > g.oy + SCR) r[3] = g.oy + SCR;
        if (r[0] >= r[2] || r[1] >= r[3]) continue;
        const rect16_t *d = &w->drawn[k];
        if (d->x0 <= r[0] && d->y0 <= r[1] && d->x1 >= r[2] && d->y1 >= r[3]) continue;
        int cx = (r[0] + r[2]) / 2 - g.ox - SCR / 2, cy = (r[1] + r[3]) / 2 - g.oy - SCR / 2;
        if (best < 0 || cx * cx + cy * cy < bd) best = k, bd = cx * cx + cy * cy, memcpy(br, r, sizeof br);
    }
    if (best < 0) return false;
    /* a pixel more each way: a seam's pixel is written by whichever source it maps to */
    int x0 = clampi(br[0] - g.ox - 1, 0, SCR), y0 = clampi(br[1] - g.oy - 1, 0, SCR);
    int x1 = clampi(br[2] - g.ox + 1, 0, SCR), y1 = clampi(br[3] - g.oy + 1, 0, SCR);
    draw_source(best, x0, y0, x1, y1);
    w->drawn[best] = (rect16_t){(int16_t)br[0], (int16_t)br[1], (int16_t)br[2], (int16_t)br[3]};
    lv_area_t a = {x0, y0, x1 - 1, y1 - 1};
    lv_obj_invalidate_area(g.canvas, &a);
    return true;
}

static void pan(int dx, int dy) /* what stays is moved, what is uncovered cleared for repair() */
{
    int x = g.ox, y = g.oy;
    g.ox += dx, g.oy += dy;
    clamp_origin();
    int sx = g.ox - x, sy = g.oy - y;
    if (!sx && !sy) return;
    if (abs(sx) >= SCR || abs(sy) >= SCR) {
        clear_rect(0, 0, SCR, SCR);
    } else {
        size_t st = g.buf->header.stride;
        uint8_t *d = g.buf->data;
        if (sy > 0) memmove(d, d + sy * st, (size_t)(SCR - sy) * st);
        else if (sy < 0) memmove(d - sy * st, d, (size_t)(SCR + sy) * st);
        for (int r = 0; sx && r < SCR; r++) {
            uint16_t *row = (uint16_t *)(d + r * st);
            if (sx > 0) memmove(row, row + sx, (size_t)(SCR - sx) * 2), memset(row + SCR - sx, 0, (size_t)sx * 2);
            else memmove(row - sx, row, (size_t)(SCR + sx) * 2), memset(row, 0, (size_t)-sx * 2);
        }
        if (sy > 0) clear_rect(0, SCR - sy, SCR, SCR);
        else if (sy < 0) clear_rect(0, 0, SCR, -sy);
    }
    for (int k = 0; k <= PARTS_MAX; k++) { /* drawn: only what is still on screen */
        rect16_t *r = &w->drawn[k];
        if (r->x0 < g.ox) r->x0 = (int16_t)g.ox;
        if (r->y0 < g.oy) r->y0 = (int16_t)g.oy;
        if (r->x1 > g.ox + SCR) r->x1 = (int16_t)(g.ox + SCR);
        if (r->y1 > g.oy + SCR) r->y1 = (int16_t)(g.oy + SCR);
        if (r->x0 >= r->x1 || r->y0 >= r->y1) *r = (rect16_t){0, 0, 0, 0};
    }
    g.panned = lv_tick_get();
    lv_obj_invalidate(g.canvas);
}

static void set_scale(float s, float ix, float iy, float sx, float sy) /* s, with the photo's pixel (ix, iy) at the screen's (sx, sy) */
{
    g.s = s < g.fit ? g.fit : s > g.smax ? g.smax : s;
    g.ox = (int)lroundf(ix * g.s - sx), g.oy = (int)lroundf(iy * g.s - sy);
    clamp_origin();
    forget();
}

static bool snap_take(void) /* the screen as it is, at half size: the quick look's picture */
{
    if (!g.t.snap) g.t.snap = malloc(SNAP * SNAP * 2);
    if (!g.t.snap) return false;
    for (int y = 0; y < SNAP; y++) {
        const uint16_t *src = (const uint16_t *)(g.buf->data + (size_t)y * 2 * g.buf->header.stride);
        for (int x = 0; x < SNAP; x++) g.t.snap[y * SNAP + x] = src[x * 2];
    }
    g.t.ox0 = g.ox, g.t.oy0 = g.oy, g.t.s0 = g.s;
    return true;
}

static void snap_free(void) { free(g.t.snap), g.t.snap = NULL; }

static void snap_show(void) /* the picture scaled to the screen as it is now: what the sources will sharpen */
{
    float r = g.t.s0 / g.s; /* this screen's X shows the old screen's (X + ox) * r - ox0 */
    int32_t step = (int32_t)(r * 32768), fx0 = (int32_t)(((g.ox + 0.5f) * r - g.t.ox0) * 32768);
    for (int y = 0; y < SCR; y++) {
        uint16_t *row = (uint16_t *)(g.buf->data + (size_t)y * g.buf->header.stride);
        int py = (int)floorf(((y + g.oy + 0.5f) * r - g.t.oy0) * 0.5f);
        if (py < 0 || py >= SNAP) { memset(row, 0, SCR * 2); continue; }
        const uint16_t *src = g.t.snap + py * SNAP;
        int32_t fx = fx0;
        for (int x = 0; x < SCR; x++, fx += step) {
            int px = fx >> 16;
            row[x] = (unsigned)px < SNAP ? src[px] : 0;
        }
    }
    lv_obj_invalidate(g.canvas);
}

static void show_fit(void)
{
    g.s = g.fit, g.ox = g.oy = 0;
    clamp_origin();
    forget();
    clear_rect(0, 0, SCR, SCR);
    while (repair()) {}
    lv_obj_invalidate(g.canvas);
}

static void zoom_at(lv_point_t p, float s) /* the photo at s, the tapped place in the middle: a quick look at once, then sharper */
{
    float ix = (p.x + g.ox + 0.5f) / g.s, iy = (p.y + g.oy + 0.5f) / g.s;
    bool look = snap_take();
    set_scale(s, ix, iy, SCR / 2, SCR / 2);
    if (look) snap_show();
    else clear_rect(0, 0, SCR, SCR), lv_obj_invalidate(g.canvas);
    snap_free();
    lv_obj_add_flag(g.label, LV_OBJ_FLAG_HIDDEN);
}

static void label_hide(lv_timer_t *t)
{
    (void)t;
    g.label_timer = NULL;
    if (g.label) lv_obj_add_flag(g.label, LV_OBJ_FLAG_HIDDEN);
}

static void label_show(void)
{
    char t[24];
    snprintf(t, sizeof t, "%d / %d", g.shown + 1, count());
    lv_label_set_text(g.label, t);
    lv_obj_remove_flag(g.label, LV_OBJ_FLAG_HIDDEN);
    if (g.label_timer) lv_timer_delete(g.label_timer);
    g.label_timer = lv_timer_create(label_hide, 1600, NULL);
    lv_timer_set_repeat_count(g.label_timer, 1);
}

static bool load(int i) /* photo i on the screen, whole */
{
    if (!head(i, &w->in)) return false;
    g.shown = i;
    g.fit = (float)w->in.h.ow / w->in.h.w;
    g.smax = ZOOM_MAX > g.fit * ZOOM_RANGE ? ZOOM_MAX : g.fit * ZOOM_RANGE;
    show_fit();
    label_show();
    return true;
}

static void pinch(lv_point_t p)
{
    float dx = (float)(g.f2.x - p.x), dy = (float)(g.f2.y - p.y), d = sqrtf(dx * dx + dy * dy);
    float mx = (p.x + g.f2.x) * 0.5f, my = (p.y + g.f2.y) * 0.5f;
    if (!g.t.two) { /* it begins */
        if (!snap_take()) return;
        g.t.two = g.t.multi = g.t.moved = true, g.t.tap_at = 0;
        g.t.d0 = d < 20 ? 20 : d;
        g.t.ix = (mx + g.ox + 0.5f) / g.s, g.t.iy = (my + g.oy + 0.5f) / g.s;
        g.t.drawn = 0;
        lv_obj_add_flag(g.label, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (lv_tick_elaps(g.t.drawn) < PINCH_MS) return;
    g.t.drawn = lv_tick_get();
    set_scale(g.t.s0 * d / g.t.d0, g.t.ix, g.t.iy, mx, my);
    snap_show();
}

static void pinch_end(lv_point_t p) /* a finger went: the photo as the pinch left it, sharpened from here */
{
    g.t.two = false;
    g.t.last = p; /* the finger left may be the other one: no jump */
    snap_free();
    if (!zoomed()) show_fit();
}

static void view_touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    g.since = lv_tick_get();
    if (code == LV_EVENT_PRESSED) {
        g.t.down = true, g.t.moved = g.t.two = g.t.multi = false, g.t.start = g.t.last = p, g.t.t0 = lv_tick_get();
        if (g.f2.down) pinch(p);
    } else if (code == LV_EVENT_PRESSING && g.t.down) {
        if (g.f2.down) { pinch(p); return; }
        if (g.t.two) { pinch_end(p); return; }
        if (!g.t.moved && abs(p.x - g.t.start.x) + abs(p.y - g.t.start.y) > 14) g.t.moved = true;
        if (zoomed() && g.t.moved && (p.x != g.t.last.x || p.y != g.t.last.y)) {
            pan(g.t.last.x - p.x, g.t.last.y - p.y);
            g.t.last = p;
        }
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && g.t.down) {
        g.t.down = false;
        if (g.t.two) { pinch_end(p); return; }
        if (code == LV_EVENT_RELEASED && !g.t.moved && !g.t.multi && lv_tick_elaps(g.t.t0) < TAP_MS) {
            bool second = g.t.tap_at && lv_tick_elaps(g.t.tap_at) < DOUBLE_MS && abs(p.x - g.t.tap_p.x) + abs(p.y - g.t.tap_p.y) < 60;
            if (second) {
                g.t.tap_at = 0;
                if (zoomed()) show_fit(), label_show();
                else zoom_at(p, g.fit * 2.5f > 1 ? g.fit * 2.5f : 1); /* the photo's own pixels, or more if that is hardly bigger */
            } else {
                g.t.tap_at = lv_tick_get() | 1, g.t.tap_p = p;
            }
        }
    }
}

static void view_tick(lv_timer_t *t)
{
    (void)t;
    if (g.mode != M_VIEW || g.t.two) return;
    /* while a finger drags, the moving comes first: a source now and then */
    if (g.t.down && lv_tick_elaps(g.panned) < 60 && lv_tick_elaps(g.repaired) < 100) return;
    if (repair()) g.repaired = lv_tick_get();
}

static void view_open(int i)
{
    if (!host || i < 0 || i >= count()) return;
    lv_color_format_t cf = g.swapped ? LV_COLOR_FORMAT_RGB565_SWAPPED : LV_COLOR_FORMAT_RGB565;
    lv_draw_buf_t *b = lv_draw_buf_create(SCR, SCR, cf, 0);
    if (!b) return;
    if (g.timer) lv_timer_delete(g.timer), g.timer = NULL;
    for (int k = 0; k < GAL_MAX; k++) grid_free_thumb(k);
    lv_obj_clean(g.page);
    g.grid = NULL;
    g.buf = b;
    g.canvas = lv_canvas_create(g.page);
    lv_canvas_set_draw_buf(g.canvas, b);
    lv_obj_add_flag(g.canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g.canvas, view_touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g.canvas, view_touch, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g.canvas, view_touch, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g.canvas, view_touch, LV_EVENT_PRESS_LOST, NULL);
    g.label = th_text(g.page, th->tiny, th->text, "");
    lv_obj_align(g.label, LV_ALIGN_BOTTOM_MID, 0, -26);
    lv_obj_set_style_bg_color(g.label, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g.label, LV_OPA_70, 0);
    lv_obj_set_style_pad_all(g.label, 4, 0);
    g.label_timer = NULL;
    g.mode = M_VIEW;
    g.t.down = g.t.two = g.t.multi = false, g.t.tap_at = 0;
    g.since = lv_tick_get();
    if (!load(i)) { /* damaged: back to the grid */
        g.mode = M_GRID;
        lv_obj_clean(g.page);
        lv_draw_buf_destroy(b);
        g.buf = NULL, g.canvas = g.label = NULL;
        grid_build();
        return;
    }
    g.timer = lv_timer_create(view_tick, 10, NULL);
}

static void view_close(void)
{
    if (g.label_timer) lv_timer_delete(g.label_timer), g.label_timer = NULL;
    if (g.timer) lv_timer_delete(g.timer), g.timer = NULL;
    snap_free();
    g.t.two = false;
    g.mode = M_GRID;
    lv_obj_clean(g.page);
    g.canvas = g.label = NULL;
    if (g.buf) lv_draw_buf_destroy(g.buf), g.buf = NULL;
    grid_build();
}

/* ---------- the app ---------- */

void gal_host(const gal_host_t *h) { host = h; }

void gal_touch2(bool down, int x, int y) { g.f2.down = down, g.f2.x = x, g.f2.y = y; }

void gal_changed(void)
{
    if (!g.page) return;
    int n = count();
    if (g.mode == M_VIEW && n) {
        if (g.shown >= n) g.shown = n - 1;
        load(g.shown);
    } else if (g.mode == M_VIEW) {
        view_close();
    } else {
        if (g.shown >= n) g.shown = n ? n - 1 : 0;
        grid_build();
    }
}

void gal_open(lv_obj_t *scr)
{
    g.swapped = lv_display_get_color_format(NULL) == LV_COLOR_FORMAT_RGB565_SWAPPED;
    g.page = lv_obj_create(scr);
    lv_obj_remove_style_all(g.page);
    lv_obj_set_size(g.page, SCR, SCR);
    lv_obj_remove_flag(g.page, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    g.mode = M_GRID, g.shown = 0;
    g.since = lv_tick_get();
    if (!w) w = calloc(1, sizeof *w);
    if (!w) return;
    grid_build();
}

void gal_close(void)
{
    if (g.timer) lv_timer_delete(g.timer), g.timer = NULL;
    if (g.label_timer) lv_timer_delete(g.label_timer), g.label_timer = NULL;
    for (int k = 0; k < GAL_MAX; k++) {
        g.thumb[k] = NULL; /* the screen is going: its pictures with it */
        if (g.thumb_buf[k]) lv_draw_buf_destroy(g.thumb_buf[k]), g.thumb_buf[k] = NULL;
    }
    if (g.buf) lv_draw_buf_destroy(g.buf), g.buf = NULL;
    snap_free();
    free(w), w = NULL;
    g.page = g.grid = g.canvas = g.label = NULL;
    g.mode = M_GRID;
}

bool gal_button(int id)
{
    if (id == BIB_BTN_BOOT) { /* bottom: back to the grid, zoomed or not */
        if (g.mode != M_VIEW) return false;
        view_close();
        return true;
    }
    if (id == BIB_BTN_PWR && g.mode == M_VIEW && g.shown + 1 < count()) load(g.shown + 1); /* top: the next one */
    return id == BIB_BTN_PWR;
}

bool gal_gesture(int dir)
{
    if (g.mode == M_VIEW) {
        if (zoomed() || g.t.multi) return true; /* the fingers are moving or scaling the photo */
        lv_indev_wait_release(lv_indev_active());
        if (dir == LV_DIR_LEFT && g.shown + 1 < count()) load(g.shown + 1);
        else if (dir == LV_DIR_RIGHT && g.shown > 0) load(g.shown - 1);
        else if (dir == LV_DIR_RIGHT || dir == LV_DIR_BOTTOM) view_close();
        return dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT || dir == LV_DIR_BOTTOM;
    }
    if (dir != LV_DIR_RIGHT) return false;
    lv_indev_wait_release(lv_indev_active());
    shell_button(BIB_BTN_BOOT); /* back to the menu */
    return true;
}

bool gal_held(void) { return g.mode == M_VIEW && lv_tick_elaps(g.since) < LIT_MS; }

const char *gal_report(void)
{
    static char t[64];
    int n = count(), k = (int)snprintf(t, sizeof t, "%s:%d/%d:", g.mode == M_VIEW ? "view" : "grid", n ? g.shown + 1 : 0, n);
    if (zoomed()) snprintf(t + k, sizeof t - (size_t)k, "zoom@%d,%d*%d", g.ox, g.oy, (int)lroundf(g.s * 100));
    else snprintf(t + k, sizeof t - (size_t)k, "fit");
    return t;
}

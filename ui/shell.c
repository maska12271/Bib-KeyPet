#include "shell.h"
#include "friend.h"
#define APPS_MAX 40 /* apps[] may hold this many */
#include "doodle.h"
#include "alarm.h"
#include "phone.h"
#include "bib.h"
#include "theme.h"
#include "voice.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define ICON 150           /* icon sprite size */
#define ROW 76.0f          /* list: px between rows: a fingertip each */
#define ROW_X 96           /* list: where the rows start */

static struct {
    lv_obj_t *bib_scr, *menu_scr, *app_scr;
    lv_obj_t *rows[APPS_MAX], *marker;
    lv_obj_t *bat, *bat_fill, *bat_text; /* the battery at the top of the menu */
    bool updating;            /* shell_updating(): the screen stays lit until the reset */
    lv_obj_t *upd, *upd_pct, *upd_track, *upd_fill;
    lv_obj_t *lock, *lock_face, *lock_circle, *lock_fill; /* shell_lock(): over everything, takes every touch */
    lv_timer_t *lock_timer;
    int lock_held, lock_idle; /* ms */
    lv_obj_t *find;           /* shell_find(): over everything */
    lv_obj_t *nap;            /* a page asleep: takes the touch that wakes it */
    uint32_t dark_at;         /* when the screen went dark */
    bool dark;
    bool alarm;               /* shell_alarm(): an alarm lies over everything */
    lv_timer_t *find_timer;
    int find_ticks;
    int tick_row; /* the wheel clicks each time a new row reaches the middle */
    lv_draw_buf_t *sprites[ICON_COUNT];
    int open;  /* app index, -1 = none */
    bool paneled, next_paneled; /* opened from a button of the settings panel: back goes there */
    int came, next_came; /* BIB_SWIPE_* that brought the open app from Bib's face (0: from the menu); next: for open_app */
    /* the wheel */
    float pos, drag_from, anim_from, anim_to, vy;
    /* input */
    lv_point_t press, last;
    uint32_t press_tick, last_tick;
    int64_t now;
    int tz;
    /* the list's rows, as indices into apps[]: the menu, or in its place a group (the games, «Other») */
    int8_t list[APPS_MAX];
    int n;
    const char *group;
} sh = {.open = -1};


/* SDF art, slow, and 90 KB each: only the one asked for (made ahead for every icon, they took 2.7 MB of PSRAM, and the
   dice, a megabyte themselves, hung the board) */
static void icon_draw(int icon)
{
    if (sh.sprites[icon] || !(sh.sprites[icon] = lv_draw_buf_create(ICON, ICON, LV_COLOR_FORMAT_ARGB8888, 0))) return;
    lv_draw_buf_clear(sh.sprites[icon], NULL);
    doodle_icon(icon, th->text, th->faint, (uint32_t *)sh.sprites[icon]->data, ICON, ICON);
}
lv_draw_buf_t *shell_icon(int icon) /* just this one: an app's offline page must not wait for the whole menu's */
{
    icon_draw(icon);
    return sh.sprites[icon];
}
int64_t shell_local_time(void) { return sh.now + (int64_t)sh.tz * 60; }

static struct { int pct; bool charging; } bat = {-1, false};

/* Over everything for a few seconds (a tap closes it): «мало заряда» at 20, 10 and 5 % on the way down, once each, and
   the charge when the cable goes in. Both wake the screen. */
static struct { lv_obj_t *o; lv_timer_t *t; const char *kind; int warned; } bo = {.warned = 101};

static void bo_hide(void)
{
    if (bo.t) lv_timer_delete(bo.t), bo.t = NULL;
    if (bo.o) lv_obj_delete_async(bo.o), bo.o = NULL; /* maybe from its own tap */
    bo.kind = NULL;
}
static void bo_timeout(lv_timer_t *t) { (void)t; bo.t = NULL; bo_hide(); } /* a one-shot timer: it goes by itself */
static void bo_tap(lv_event_t *e) { (void)e; bo_hide(); }
static void bo_fill_exec(void *o, int32_t v) { lv_obj_set_width(o, v); }

static void bo_show(bool charging, int pct)
{
    bo_hide();
    bib_wake();
    uint32_t col = charging ? 0x30D158 : pct <= 10 ? 0xFF453A : 0xFF9F0A;
    lv_obj_t *o = bo.o = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, SCR, SCR);
    lv_obj_set_style_bg_color(o, lv_color_hex(th->bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE); /* swallows touches: a tap closes it, nothing under it */
    lv_obj_add_event_cb(o, bo_tap, LV_EVENT_CLICKED, NULL);
    /* a big battery: its body, the nub, the fill growing to the charge */
    lv_obj_t *body = th_box(o, SCR / 2 - 94, 112, 176, 76, 16, th->bg);
    lv_obj_set_style_border_width(body, 5, 0);
    lv_obj_set_style_border_color(body, lv_color_hex(0x8E8E93), 0);
    th_box(o, SCR / 2 + 86, 136, 10, 28, 4, 0x8E8E93);
    int full = 176 - 2 * 12, w = full * (pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100;
    lv_obj_t *fill = th_box(o, SCR / 2 - 94 + 12, 124, w < 6 ? 6 : w, 52, 8, col);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, fill);
    lv_anim_set_exec_cb(&a, bo_fill_exec);
    lv_anim_set_values(&a, 6, w < 6 ? 6 : w);
    lv_anim_set_duration(&a, 600);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    if (charging) lv_obj_align(th_text(o, th->body, 0xFFFFFF, LV_SYMBOL_CHARGE), LV_ALIGN_TOP_MID, -6, 132);
    char t[8];
    lv_snprintf(t, sizeof t, "%d%%", pct);
    th_text_at(o, th->digits, col, t, -1, 206);
    lv_obj_t *l = th_text(o, th->small, th->dim, th_label(tr(charging ? TX_CHARGING : pct <= 5 ? TX_ALMOST_EMPTY : TX_LOW_BATTERY)));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 326);
    bo.kind = charging ? "charging" : "lowbat";
    bo.t = lv_timer_create(bo_timeout, charging ? 3500 : 5000, NULL);
    lv_timer_set_repeat_count(bo.t, 1);
    voice_say(charging ? VOICE_HAPPY : VOICE_SAD);
}
static void bat_show(void)
{
    if (!sh.bat) return;
    lv_obj_set_flag(sh.bat, LV_OBJ_FLAG_HIDDEN, bat.pct < 0);
    lv_obj_set_flag(sh.bat_text, LV_OBJ_FLAG_HIDDEN, bat.pct < 0);
    if (bat.pct < 0) return;
    uint32_t c = bat.pct < 20 ? 0xFF453A : bat.pct < 50 ? 0xFF9F0A : 0x34C759;
    lv_obj_set_width(sh.bat_fill, 2 + 26 * bat.pct / 100);
    lv_obj_set_style_bg_color(sh.bat_fill, lv_color_hex(c), 0);
    lv_obj_set_style_text_font(sh.bat_text, th->small, 0);
    lv_obj_set_style_text_color(sh.bat_text, lv_color_hex(th->dim), 0);
    lv_label_set_text_fmt(sh.bat_text, "%s%d%%", bat.charging ? LV_SYMBOL_CHARGE " " : "", bat.pct);
    lv_obj_update_layout(sh.bat_text); /* the icon and the number are centred together */
    lv_obj_align(sh.bat, LV_ALIGN_TOP_MID, -(lv_obj_get_width(sh.bat_text) + 8) / 2, 14);
    lv_obj_align_to(sh.bat_text, sh.bat, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
}
void shell_battery(int percent, bool charging)
{
    bool first = bat.pct < 0, plugged = !first && percent >= 0 && charging && !bat.charging;
    bool changed = percent != bat.pct || charging != bat.charging;
    bat.pct = percent, bat.charging = charging, bib_battery(percent, charging);
    if (changed) bat_show();
    if (percent < 0) return;
    /* the warnings, once each on the way down; charging, or at power-on, only the next step down is still to come */
    static const int steps[3] = {20, 10, 5};
    int at = 101;
    for (int k = 0; k < 3; k++)
        if (percent <= steps[k]) at = steps[k];
    if (charging || first) bo.warned = at;
    else if (percent > 25) bo.warned = 101;
    else if (at < bo.warned) bo.warned = at, bo_show(false, percent);
    if (plugged) bo_show(true, percent);
}
int shell_battery_level(bool *charging)
{
    if (charging) *charging = bat.charging;
    return bat.pct;
}
const char *shell_battery_text(void)
{
    static char t[8];
    if (bat.pct < 0) return "--";
    lv_snprintf(t, sizeof t, "%d%%%s", bat.pct, bat.charging ? "+" : "");
    return t;
}
const char *shell_where(void)
{
    if (sh.alarm) return "alarm!";
    if (sh.find) return "find!";
    if (bo.kind) return bo.kind; /* the battery's screen over everything */
    const char *over = phone_where(); /* a call, the pairing or a banner on top */
    if (over) return over;
    lv_obj_t *a = lv_screen_active();
    return a == sh.bib_scr ? "bib" : a == sh.menu_scr ? "menu" : sh.open >= 0 ? apps[sh.open].id : "?";
}

/* plain pages: nothing on them needs the chip flat out, the microphone or the radio's fast pace, so the board may
   slow down there between touches (main.c). Not Bib's face (drawn on both cores, listens), nor the games, the tilt
   and shake pages, the radio's (remote, camera, find, friend, bt) or the microphone's (ask, noise) */
bool shell_calm(void)
{
    static const char *const calm[] = {"menu", "clock", "weather", "list", "alarm", "timer", "stopwatch", "music", "settings", "notify", "torch", "about", "qr", "gallery", "cal"};
    const char *w = shell_where();
    for (int i = 0; i < (int)(sizeof calm / sizeof calm[0]); i++)
        if (!strcmp(w, calm[i])) return true;
    return false;
}

static void open_app(int i);
static void group_leave(void);

static void list_layout(void);

static void snap_exec(void *var, int32_t v)
{
    (void)var;
    sh.pos = sh.anim_from + (sh.anim_to - sh.anim_from) * v / 1000.0f;
    list_layout();
}

static void snap_path(float target, uint32_t ms, lv_anim_path_cb_t path)
{
    sh.anim_from = sh.pos;
    sh.anim_to = target;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &sh);
    lv_anim_set_exec_cb(&a, snap_exec);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}

static void snap_to(float target) { snap_path(target, 260, lv_anim_path_ease_out); }

/* cubic ease out: it starts at 3 x distance / duration and slows to a stop, so a duration chosen from the finger's
   speed carries that speed on without a lurch */
static int32_t path_coast(const lv_anim_t *a)
{
    float left = 1 - fminf(1, (float)a->act_time / (float)a->duration);
    return a->start_value + (int32_t)lroundf((float)(a->end_value - a->start_value) * (1 - left * left * left));
}

/* ---------- the menu: a vertical list, like a rotary dial ---------- */

static int list_middle(void) { return (int)fmaxf(0, fminf(sh.n - 1, roundf(sh.pos))); }

/* size and ink by distance from the middle, continuous: 36 px in the middle, 26 one row away, 20 two away */
static float row_scale(float ad) { return (ad < 1 ? 36 - ad * 10 : ad < 2 ? 26 - (ad - 1) * 6 : 20) / 36.0f; }

/* Area-averaging downscale of an alpha mask by f (0.5..1): separable, each output pixel covers at most three source
   pixels a side, weights in 1/256. Fast enough for the ESP32 (it runs when the menu is built). */
#define SHRINK_MAX 512
static void shrink_weights(int n_out, float f, int n_in, int16_t idx[][3], uint8_t wt[][3])
{
    for (int o = 0; o < n_out; o++) {
        float a = o / f, b = (o + 1) / f;
        int t = 0;
        for (int s = (int)a; s < (int)ceilf(b) && s < n_in && t < 3; s++, t++) {
            float cover = fminf(b, s + 1) - fmaxf(a, s);
            idx[o][t] = (int16_t)s, wt[o][t] = (uint8_t)lroundf(cover * f * 255);
        }
        for (; t < 3; t++) idx[o][t] = 0, wt[o][t] = 0;
    }
}

static void shrink(const uint8_t *src, int sstride, int w, int h, uint8_t *dst, int dstride, int mw, int mh, float f)
{
    static int16_t xi[SHRINK_MAX][3], yi[SHRINK_MAX][3];
    static uint8_t xw[SHRINK_MAX][3], yw[SHRINK_MAX][3];
    if (mw > SHRINK_MAX || mh > SHRINK_MAX) return;
    shrink_weights(mw, f, w, xi, xw);
    shrink_weights(mh, f, h, yi, yw);
    for (int y = 0; y < mh; y++)
        for (int x = 0; x < mw; x++) {
            uint32_t v = 0;
            for (int j = 0; j < 3; j++) {
                const uint8_t *row = src + yi[y][j] * sstride;
                v += yw[y][j] * (uint32_t)(row[xi[x][0]] * xw[x][0] + row[xi[x][1]] * xw[x][1] + row[xi[x][2]] * xw[x][2]);
            }
            v = (v + 32512) / 65025; /* both weights were x 255 */
            dst[y * dstride + x] = (uint8_t)(v > 255 ? 255 : v);
        }
}

/* ---------- what the menu holds ----------
   The owner arranges it from the phone (shell_menu_set): its own rows, «Other» (a list opened by the menu's last row)
   and the hidden ones, which only a shortcut still opens. */
enum { MENU_TOP, MENU_OTHER, MENU_HIDDEN, MENU_PARTS };
static struct { int8_t at[MENU_PARTS][APPS_MAX]; uint8_t n[MENU_PARTS]; } mn;

static int app_index(const char *id)
{
    for (int i = 0; i < app_total; i++)
        if (!strcmp(apps[i].id, id)) return i;
    return -1;
}

static bool menu_in(int app, int part)
{
    for (int k = 0; k < mn.n[part]; k++)
        if (mn.at[part][k] == app) return true;
    return false;
}


/* "clock,games|noise|camera": the three parts. A menu app not named (a new one, after an update) joins the end of the
   menu; one named twice, or unknown, counts once or not at all. False: nothing changed. */
static bool menu_read(const char *spec)
{
    __typeof__(mn) was = mn;
    bool seen[APPS_MAX] = {0};
    memset(&mn, 0, sizeof mn);
    int part = 0;
    for (const char *p = spec ? spec : ""; *p && part < MENU_PARTS;) {
        size_t len = strcspn(p, ",|");
        for (int i = 0; i < app_count; i++)
            if (!seen[i] && strlen(apps[i].id) == len && !strncmp(apps[i].id, p, len)) seen[i] = true, mn.at[part][mn.n[part]++] = (int8_t)i;
        p += len;
        if (*p == '|') part++;
        if (*p) p++;
    }
    for (int i = 0; i < app_count; i++)
        if (!seen[i]) mn.at[MENU_TOP][mn.n[MENU_TOP]++] = (int8_t)i;
    if (!mn.n[MENU_TOP] && !mn.n[MENU_OTHER]) return menu_read(NULL), memcmp(&was, &mn, sizeof mn) != 0; /* never an empty menu */
    return memcmp(&was, &mn, sizeof mn) != 0;
}

void shell_menu(char *out, size_t size)
{
    size_t n = 0;
    out[0] = 0;
    for (int part = 0; part < MENU_PARTS; part++)
        for (int k = 0; k <= mn.n[part] && n < size; k++) {
            if (k < mn.n[part]) n += (size_t)lv_snprintf(out + n, size - n, "%s%s", k ? "," : "", apps[mn.at[part][k]].id);
            else if (part < MENU_PARTS - 1) n += (size_t)lv_snprintf(out + n, size - n, "|");
        }
}

static void list_fill(const char *group)
{
    sh.group = group, sh.n = 0;
    if (!group || !strcmp(group, "other")) {
        int part = group ? MENU_OTHER : MENU_TOP;
        for (int k = 0; k < mn.n[part]; k++) sh.list[sh.n++] = mn.at[part][k];
        if (!group && mn.n[MENU_OTHER]) sh.list[sh.n++] = (int8_t)app_index("other");
    } else
        for (int i = app_count; i < app_total; i++)
            if (apps[i].group && !strcmp(apps[i].group, group)) sh.list[sh.n++] = (int8_t)i;
}

static const char *app_home(int app) /* the list it is a row of; NULL: the menu's (or hidden) */
{
    return apps[app].group ? apps[app].group : menu_in(app, MENU_OTHER) ? "other" : NULL;
}

/* Each row is drawn once, as an alpha mask in the big font, and shrunk ahead of time to every size from 20 to 36 px:
   scrolling then only picks a mask and tints it. (Scaling text live made LVGL render every row into a layer and
   transform it each frame: ~45 ms a menu frame on the board.)
   Kept in two big blocks, not one draw buffer each: ~400 small headers went to the board's scarce internal RAM (~16 KB);
   one block of headers and one of pixels per row are large enough to go to PSRAM. */
#define ROW_PX_MIN 20
#define ROW_PX_MAX 36
#define ROW_SIZES (ROW_PX_MAX - ROW_PX_MIN + 1)
static lv_draw_buf_t (*row_mask)[ROW_SIZES]; /* APPS_MAX rows of masks */
static uint8_t *row_px[APPS_MAX];             /* each row's masks' pixels, one block */

static void rows_build(void)
{
    /* an off-screen canvas and one scratch mask, wide enough for any row, to draw the text with */
    static lv_obj_t *pen;
    static lv_draw_buf_t *base;
    const lv_font_t *font = th->title; /* 40 px capitals, shrunk; never scaled up */
    int h = lv_font_get_line_height(font), big = 40; /* the font's px size */
    if (base && base->header.h != h) lv_draw_buf_destroy(base), base = NULL;
    if (!base) base = lv_draw_buf_create(SCR, h, LV_COLOR_FORMAT_A8, 0);
    LV_ASSERT_MALLOC(base);
    if (!pen) pen = lv_canvas_create(sh.menu_scr), lv_obj_add_flag(pen, LV_OBJ_FLAG_HIDDEN);
    if (!row_mask) row_mask = lv_malloc_zeroed(APPS_MAX * sizeof *row_mask);
    LV_ASSERT_MALLOC(row_mask);
    lv_canvas_set_draw_buf(pen, base);
    for (int i = 0; i < app_total; i++) {
        bool row = apps[i].group || menu_in(i, MENU_TOP) || menu_in(i, MENU_OTHER) || (!strcmp(apps[i].id, "other") && mn.n[MENU_OTHER]);
        if (!row) { /* hidden, or never a row (settings, notifications...: 0.6 MB saved) */
            lv_free(row_px[i]), row_px[i] = NULL;
            continue;
        }
        char text[48];
        lv_snprintf(text, sizeof text, "%s", app_title(&apps[i])); /* each row wears its app's small icon */
        const char *t = th_label(text);
        lv_point_t sz;
        lv_text_get_size(&sz, t, font, 1, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        int isz = h, ix = isz + h / 4;
        int w = ix + sz.x + 2 < SCR ? ix + sz.x + 2 : SCR;
        lv_draw_buf_clear(base, NULL);
        lv_layer_t layer;
        lv_canvas_init_layer(pen, &layer);
        lv_draw_label_dsc_t dsc;
        lv_draw_label_dsc_init(&dsc);
        dsc.font = font, dsc.text = t, dsc.letter_space = 1, dsc.color = lv_color_white();
        lv_area_t a = {ix, 0, w - 1, h - 1};
        lv_draw_label(&layer, &dsc, &a);
        lv_canvas_finish_layer(pen, &layer);
        doodle_icon_mask(apps[i].icon, base->data + (h - isz) / 2 * base->header.stride, (int)base->header.stride, isz);
        int mw[ROW_SIZES], mh[ROW_SIZES];
        uint32_t stride[ROW_SIZES], total = 0;
        for (int k = 0; k < ROW_SIZES; k++) { /* the sizes first: one block holds them all */
            float f = (float)(ROW_PX_MIN + k) / big;
            mw[k] = (int)lroundf(w * f), mh[k] = (int)lroundf(h * f);
            mw[k] = mw[k] < 1 ? 1 : mw[k], mh[k] = mh[k] < 1 ? 1 : mh[k];
            stride[k] = lv_draw_buf_width_to_stride((uint32_t)mw[k], LV_COLOR_FORMAT_A8);
            total += (stride[k] * (uint32_t)mh[k] + 3) & ~3u;
        }
        lv_free(row_px[i]);
        row_px[i] = lv_malloc(total);
        LV_ASSERT_MALLOC(row_px[i]);
        for (int k = 0, at = 0; k < ROW_SIZES; k++) { /* area-averaged down to each size */
            uint32_t size = stride[k] * (uint32_t)mh[k];
            lv_draw_buf_t *m = &row_mask[i][k];
            lv_draw_buf_init(m, (uint32_t)mw[k], (uint32_t)mh[k], LV_COLOR_FORMAT_A8, stride[k], row_px[i] + at, size);
            shrink(base->data, base->header.stride, w, h, m->data, m->header.stride, mw[k], mh[k], (float)(ROW_PX_MIN + k) / big);
            at += (int)((size + 3) & ~3u);
        }
    }
}

static void restyle_menu(void);
void shell_names_changed(void)
{
    if (sh.menu_scr) restyle_menu();
}

void shell_language(int lang)
{
    if (!lang_set(lang) || !sh.menu_scr) return;
    shell_home(); /* a page already built has the old words: it is built again when it is opened */
    restyle_menu();
}

static lv_draw_buf_t *row_at(int i, float ad)
{
    int k = (int)lroundf(row_scale(ad) * ROW_PX_MAX) - ROW_PX_MIN;
    if (!row_px[i]) return NULL; /* never a row */
    return &row_mask[i][k < 0 ? 0 : k >= ROW_SIZES ? ROW_SIZES - 1 : k];
}

static void list_layout(void)
{
    bool listed[APPS_MAX] = {0};
    for (int k = 0; k < sh.n; k++) listed[sh.list[k]] = true;
    for (int i = 0; i < app_total; i++)
        if (!listed[i]) lv_obj_add_flag(sh.rows[i], LV_OBJ_FLAG_HIDDEN);
    for (int k = 0; k < sh.n; k++) {
        int i = sh.list[k];
        float d = k - sh.pos, ad = fabsf(d);
        lv_obj_t *r = sh.rows[i];
        bool far = ad > 2.3f; /* past this it is off the dial (faded out): not drawn at all */
        lv_obj_set_flag(r, LV_OBJ_FLAG_HIDDEN, far);
        if (far) continue;
        /* the row's pre-shrunk mask for this distance: it grows and shrinks a pixel at a time */
        lv_draw_buf_t *m = row_at(i, ad);
        if (lv_image_get_src(r) != m) lv_image_set_src(r, m);
        lv_color_t ink = lv_color_mix(lv_color_hex(th->faint), lv_color_hex(th->dim), (uint8_t)(255 * fminf(fmaxf(ad - 1, 0), 1)));
        /* the dial brightens a whole row gradually as it nears the middle */
        if (ad < 1) ink = lv_color_mix(lv_color_hex(th->dim), lv_color_hex(th->text), (uint8_t)(255 * ad));
        lv_obj_set_style_image_recolor(r, ink, 0);
        lv_obj_set_style_opa(r, (lv_opa_t)(255 * fminf(1, (2.3f - ad) / 0.3f)), 0);
        lv_obj_align(r, LV_ALIGN_LEFT_MID, ROW_X, (int32_t)roundf(d * ROW));
    }
    int mid = list_middle();
    if (mid != sh.tick_row) { /* a detent */
        sh.tick_row = mid;
        if (lv_screen_active() == sh.menu_scr) voice_say(VOICE_TICK);
    }
}

/* a picker wheel: drag it, flick it and it coasts, slowing down to land exactly on a row */
static void list_input(lv_event_code_t code, lv_point_t p)
{
    int dx = p.x - sh.press.x, dy = p.y - sh.press.y;
    if (code == LV_EVENT_PRESSED) {
        lv_anim_delete(&sh, snap_exec); /* a touch catches a coasting wheel */
        sh.drag_from = sh.pos;
        sh.vy = 0;
    } else if (code == LV_EVENT_PRESSING) {
        uint32_t el = lv_tick_elaps(sh.last_tick);
        if (el > 0) sh.vy = 0.6f * sh.vy + 0.4f * (p.y - sh.last.y) / el; /* px per ms */
        if (abs(dy) > abs(dx)) {
            float pos = sh.drag_from - dy / ROW, lo = 0, hi = sh.n - 1;
            /* past either end it pulls back like a rubber band */
            if (pos < lo) pos = lo - (lo - pos) / (1 + (lo - pos) * 2);
            if (pos > hi) pos = hi + (pos - hi) / (1 + (pos - hi) * 2);
            sh.pos = pos;
            list_layout();
        }
    } else if (code == LV_EVENT_RELEASED) {
        if (dy > 90 && abs(dx) < dy && roundf(sh.drag_from) <= 0) { /* pulled down from the top: back the way it came */
            snap_to(0);
            if (sh.group) group_leave();
            else shell_home();
            return;
        }
        if (dx > 90 && abs(dy) < dx) { /* swipe right: out of a group, or back to Bib */
            if (sh.group) group_leave();
            else snap_to((float)list_middle()), shell_home();
            return;
        }
        if (abs(dx) < 12 && abs(dy) < 12) {                                                  /* tap a row */
            int row = (int)roundf(sh.pos + (p.y - SCR / 2) / ROW);
            if (row == list_middle() && fabsf(sh.pos - row) < 0.1f) open_app(sh.list[row]);
            else if (row >= 0 && row < sh.n) snap_to((float)row);
            return;
        }
        if (lv_tick_elaps(sh.last_tick) > 60) sh.vy = 0; /* held still before letting go: no throw */
        /* where a wheel losing ~0.3% of its speed per ms would stop, rounded to a row */
        float target = roundf(sh.pos - sh.vy * 330 / ROW);
        target = fmaxf(0, fminf(sh.n - 1, target));
        float rows = fabsf(target - sh.pos), speed = fabsf(sh.vy) / ROW; /* rows per ms */
        bool thrown = (target - sh.pos) * sh.vy < 0 && speed > 0.0005f;   /* on the way the finger was going */
        float ms = thrown ? 3 * rows / speed : 260 + 110 * rows;
        snap_path(target, (uint32_t)fmaxf(220, fminf(1100, ms)), path_coast);
    }
}

/* ---------- the menu screen ---------- */

static void menu_input(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSED) sh.press = p, sh.press_tick = lv_tick_get();
    list_input(code, p);
    sh.last = p, sh.last_tick = lv_tick_get();
}

/* the list becomes `group`'s (NULL: the menu), on that app's row; an app not in it: the same row, within the list */
static void list_show(const char *group, int app)
{
    list_fill(group);
    for (int k = 0; k < sh.n; k++)
        if (sh.list[k] == app) sh.pos = (float)k;
    sh.pos = (float)list_middle(), sh.tick_row = list_middle(); /* no click for setting it */
    list_layout();
}

static void group_leave(void) /* a step out: to the list the group's own row is in, on it */
{
    int owner = app_index(sh.group);
    sh.pos = 0;
    list_show(app_home(owner), owner);
}

static bool group_owner(int i) /* some apps are listed under this one */
{
    if (!strcmp(apps[i].id, "other")) return mn.n[MENU_OTHER] > 0;
    for (int k = app_count; k < app_total; k++)
        if (apps[k].group && !strcmp(apps[k].group, apps[i].id)) return true;
    return false;
}

/* the menu's rows and what stands round them, again: at the start, and when an app's name changes */
static void restyle_menu(void)
{
    th_screen(sh.menu_scr);
    for (int i = 0; i < app_total; i++) lv_image_set_src(sh.rows[i], NULL); /* the masks are about to change */
    rows_build();
    lv_obj_set_style_bg_color(sh.marker, lv_color_hex(th->accent), 0);
    bat_show();
    list_show(sh.group, -1);
}

void shell_menu_set(const char *spec)
{
    if (!menu_read(spec) || !sh.menu_scr) return;
    sh.group = NULL, sh.pos = 0; /* from the top of the new menu */
    restyle_menu();
}

const char *shell_menu_report(void) /* "<list, - the menu>:<row in the middle>:<its rows>" */
{
    static char t[200];
    size_t n = (size_t)lv_snprintf(t, sizeof t, "%s:%d:", sh.group ? sh.group : "-", list_middle());
    for (int k = 0; k < sh.n && n < sizeof t; k++) n += (size_t)lv_snprintf(t + n, sizeof t - n, "%s%s", k ? "," : "", apps[sh.list[k]].id);
    return t;
}

static void go(lv_obj_t *scr, lv_screen_load_anim_t anim, uint32_t ms, bool delete_old)
{
    lv_screen_load_anim(scr, anim, ms, 0, delete_old);
}

static void show_menu(lv_screen_load_anim_t anim)
{
    list_layout();
    go(sh.menu_scr, anim, 250, false);
}

/* ---------- apps ---------- */

static void back_to_menu(void);

#define STRIP 80 /* px at the top: the handle's, whatever the page does with drags */
static struct { lv_point_t from; bool on, scrolled; } pull; /* scrolled: it began on a list that is not at its top */

static void app_gesture(lv_event_t *e)
{
    (void)e;
    if (sh.open < 0) return;
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    if (apps[sh.open].gesture && apps[sh.open].gesture((int)d)) { /* a page inside the app goes back first */
        if (d == LV_DIR_BOTTOM) pull.on = false, lv_indev_wait_release(lv_indev_active()); /* once, and the rest of the drag is nobody's */
        return;
    }
    if (apps[sh.open].panel) { if (d == LV_DIR_TOP) shell_home(); return; } /* pushed back up */
    /* a page flicked in from the side goes back the way it came, unless it takes sideways swipes itself */
    if (((sh.came == BIB_SWIPE_RIGHT && d == LV_DIR_LEFT) || (sh.came == BIB_SWIPE_LEFT && d == LV_DIR_RIGHT)) && !apps[sh.open].horizontal) {
        shell_home();
        return;
    }
    if (apps[sh.open].vertical) return;
    if (d == LV_DIR_BOTTOM) back_to_menu();
}

/* LVGL's own swipe only counts when the finger moves 3 px or more on every touch read, so a slow or wobbly pull down
   (the handle at the top of a page invites exactly that) never closed anything. The pull is also judged by distance when
   the finger lifts, the way the menu's is: down 80 px or more, steeply, from the top of a page that is not working
   vertical drags itself (or whose strip at the top is kept for it). A list gives way when it is at its top. */
bool shell_on_handle(void) { return pull.from.y < STRIP; }
bool shell_tapped(void)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    return abs(p.x - pull.from.x) < 20 && abs(p.y - pull.from.y) < 20;
}

static void pull_watch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (code == LV_EVENT_PRESSED) {
        pull.from = p, pull.scrolled = false;
        for (lv_obj_t *o = lv_indev_get_active_obj(); o; o = lv_obj_get_parent(o)) pull.scrolled |= lv_obj_get_scroll_y(o) > 0;
        pull.on = sh.open >= 0 && !apps[sh.open].panel && (apps[sh.open].vertical ? apps[sh.open].strip && p.y < STRIP : p.y < 130);
    } else if (code == LV_EVENT_RELEASED && pull.on) {
        pull.on = false;
        int dx = p.x - pull.from.x, dy = p.y - pull.from.y;
        if (sh.open < 0 || dy < 80 || abs(dx) * 2 > dy) return;
        if (pull.scrolled && lv_indev_get_scroll_obj(in)) return; /* the list was being scrolled back up */
        lv_indev_reset(in, NULL); /* what lay under the finger is not clicked */
        if (apps[sh.open].gesture && apps[sh.open].gesture(LV_DIR_BOTTOM)) return; /* it takes the pull itself */
        back_to_menu();
    }
}

static void close_app(void)
{
    if (sh.open < 0) return;
    if (apps[sh.open].close) apps[sh.open].close();
    sh.open = -1, sh.came = 0, sh.paneled = false;
}

void shell_handle(void)
{
    const app_t *a = sh.open >= 0 ? &apps[sh.open] : NULL;
    if (!a || (a->vertical && !a->strip)) return; /* no pull-down */
    for (uint32_t k = 0; k < lv_obj_get_child_count(sh.app_scr); k++)
        if (lv_obj_has_flag(lv_obj_get_child(sh.app_scr, (int32_t)k), LV_OBJ_FLAG_USER_1)) return; /* there already */
    lv_obj_t *pill = lv_obj_create(sh.app_scr); /* the handle: pull down to go back, or push the panel up */
    lv_obj_remove_style_all(pill);
    lv_obj_add_flag(pill, LV_OBJ_FLAG_USER_1);
    lv_obj_remove_flag(pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(pill, 44, 5);
    lv_obj_set_style_radius(pill, 3, 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(th->dim), 0);
    lv_obj_align(pill, a->panel ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_TOP_MID, 0, a->panel ? -24 : 14);
}

static void open_app(int i)
{
    if (group_owner(i)) { /* the list turns into the group */
        sh.next_came = 0, sh.next_paneled = false;
        sh.pos = 0;
        list_show(apps[i].id, -1);
        if (lv_screen_active() != sh.menu_scr) show_menu(LV_SCREEN_LOAD_ANIM_FADE_IN);
        return;
    }
    lv_obj_t *old = sh.open >= 0 ? sh.app_scr : NULL; /* jumping from one app straight into another */
    bool again = i == sh.open; /* built again (the phone came or went): the way back stays */
    int came = again ? sh.came : sh.next_came;
    bool paneled = again ? sh.paneled : sh.next_paneled;
    sh.next_came = 0, sh.next_paneled = false;
    close_app();
    sh.open = i, sh.came = came, sh.paneled = paneled;
    static bool watching;
    if (!watching && lv_indev_get_next(NULL)) watching = true, lv_indev_add_event_cb(lv_indev_get_next(NULL), pull_watch, LV_EVENT_ALL, NULL);
    sh.app_scr = lv_obj_create(NULL);
    th_screen(sh.app_scr);
    lv_obj_remove_flag(sh.app_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_text_font(sh.app_scr, th->body, 0);
    lv_obj_set_style_text_color(sh.app_scr, lv_color_hex(th->text), 0);
    lv_obj_add_event_cb(sh.app_scr, app_gesture, LV_EVENT_GESTURE, NULL);
    apps[i].open(sh.app_scr);
    /* a page flicked in from Bib's face follows the finger; from the menu it fades in */
    lv_screen_load_anim_t anim = apps[i].panel || came == BIB_SWIPE_DOWN ? LV_SCREEN_LOAD_ANIM_MOVE_BOTTOM
                                 : came == BIB_SWIPE_RIGHT              ? LV_SCREEN_LOAD_ANIM_MOVE_RIGHT
                                 : came == BIB_SWIPE_LEFT               ? LV_SCREEN_LOAD_ANIM_MOVE_LEFT
                                                                        : LV_SCREEN_LOAD_ANIM_FADE_IN;
    uint32_t ms = anim == LV_SCREEN_LOAD_ANIM_FADE_IN ? 200 : 250;
    shell_handle();
    lv_screen_load_anim(sh.app_scr, anim, ms, 0, old != NULL); /* the replaced app goes after */
}

static void back_to_menu(void)
{
    if (sh.open < 0) return;
    if (sh.paneled) { sh.next_came = BIB_SWIPE_DOWN; shell_open("settings"); return; } /* the panel comes down again */
    /* what came from Bib's face, and the pages that are not in the menu (settings, notifications), go back to him */
    if (sh.came || (sh.open >= app_count && !apps[sh.open].group)) { shell_home(); return; }
    int i = sh.open;
    close_app();
    list_show(app_home(i), i); /* the list it is in (the menu, the games, «Other»), on it */
    go(sh.menu_scr, LV_SCREEN_LOAD_ANIM_MOVE_BOTTOM, 250, true); /* the app's screen goes when the slide is done */
}

void shell_back(void) { back_to_menu(); }

/* ---------- navigation ---------- */

bool shell_open(const char *id)
{
    int i = app_index(id);
    if (i < 0 || (!apps[i].open && !group_owner(i))) return false; /* «Other» with nothing in it */
    if (i < app_count) list_show(app_home(i), i); /* a grouped one leaves the menu where it was */
    open_app(i);
    return true;
}

bool shell_open_from_face(const char *id)
{
    sh.next_came = BIB_SWIPE_UP; /* nothing else opens "from above": it only means the way back is Bib's face */
    bool ok = shell_open(id);
    sh.next_came = 0;
    return ok;
}

bool shell_open_from_panel(const char *id)
{
    sh.next_paneled = true;
    bool ok = shell_open(id);
    sh.next_paneled = false;
    return ok;
}

/* «Найти Биба» from the phone: a loud song again and again and a blinking screen, so he is heard and seen. A touch or
   any button means he is found (the app is told). */
static void find_stop(bool found)
{
    if (!sh.find) return;
    lv_obj_delete_async(sh.find), sh.find = NULL;
    lv_timer_delete(sh.find_timer), sh.find_timer = NULL;
    voice_shout(false);
    apps_find_light(false);
    if (sh.lock) lv_obj_remove_flag(sh.lock, LV_OBJ_FLAG_HIDDEN);
    if (found) phone_found();
}

/* the screen breathes slowly between two warm colours (a hard orange-white flashing was too much) */
#define FIND_LOW 0xD9764C
#define FIND_HIGH 0xFFD0AC
#define FIND_TICK_MS 100
#define FIND_BREATH 24 /* ticks: one slow in and out */
static void find_tick(lv_timer_t *t)
{
    (void)t;
    if (++sh.find_ticks > 60000 / FIND_TICK_MS) { find_stop(true); return; } /* a minute is enough */
    float k = 0.5f - 0.5f * cosf(sh.find_ticks * 6.2831853f / FIND_BREATH);
    lv_obj_set_style_bg_color(sh.find, lv_color_mix(lv_color_hex(FIND_HIGH), lv_color_hex(FIND_LOW), (uint8_t)(255 * k)), 0);
    if (!voice_busy()) voice_say(VOICE_FIND);
}

static void find_tapped(lv_event_t *e) { (void)e; find_stop(true); }

void shell_find(bool on)
{
    if (!on) { find_stop(false); return; }
    bib_wake();
    sh.find_ticks = 0;
    if (sh.find) return;
    if (sh.lock) lv_obj_add_flag(sh.lock, LV_OBJ_FLAG_HIDDEN); /* to be found, a touch must reach him */
    voice_shout(true);
    apps_find_light(true);
    lv_obj_t *o = sh.find = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, SCR, SCR);
    lv_obj_set_style_bg_color(o, lv_color_hex(FIND_LOW), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, find_tapped, LV_EVENT_PRESSED, NULL);
    th_text_at(o, th->title, 0x000000, th_label(tr(TX_HERE)), -1, 190);
    th_text_at(o, th->small, 0x000000, th_label(tr(TX_TAP_ME)), -1, 266);
    sh.find_timer = lv_timer_create(find_tick, FIND_TICK_MS, NULL);
    voice_say(VOICE_FIND);
}

bool shell_finding(void) { return sh.find != NULL; }

void shell_alarm(bool on)
{
    if (sh.alarm == on) return;
    sh.alarm = on;
    apps_find_light(on);
    bib_covered(on);
    if (sh.lock) {
        if (on) lv_obj_add_flag(sh.lock, LV_OBJ_FLAG_HIDDEN); /* the lock is above the top layer: out of the way */
        else lv_obj_remove_flag(sh.lock, LV_OBJ_FLAG_HIDDEN);
    }
}

bool shell_covered(void) { return sh.alarm; }

/* ---------- the pocket lock ----------
   Over everything on the system layer, see-through: Bib and notifications still show, but no touch and no button does
   anything. A touch or a button brings up a circle; holding a finger on it for 1.5 s unlocks. Two separate things are
   needed (a touch to show the circle, then a held press that starts on it), which a pocket hardly manages. */
#define UNLOCK_MS 1500
#define LOCK_FACE_MS 5000

static void lock_show(void)
{
    bib_seen(); /* lights a dark screen */
    sh.lock_idle = 0;
    lv_obj_remove_flag(sh.lock_face, LV_OBJ_FLAG_HIDDEN);
}

static void lock_pressed(lv_event_t *e) { (void)e; lock_show(); }

static void lock_tick(lv_timer_t *t)
{
    (void)t;
    if (lv_obj_has_flag(sh.lock_face, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_has_state(sh.lock_circle, LV_STATE_PRESSED)) {
        sh.lock_idle = 0, sh.lock_held += 50;
        bib_seen();
    } else {
        sh.lock_held = 0, sh.lock_idle += 50;
        if (sh.lock_idle >= LOCK_FACE_MS) lv_obj_add_flag(sh.lock_face, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_width(sh.lock_fill, 200 * (sh.lock_held < UNLOCK_MS ? sh.lock_held : UNLOCK_MS) / UNLOCK_MS);
    if (sh.lock_held >= UNLOCK_MS) {
        voice_say(VOICE_TICK);
        shell_lock(false);
    }
}

static lv_obj_t *lock_glyph(lv_obj_t *parent, int size, uint32_t color)
{
    static lv_draw_buf_t *bufs[2];
    lv_draw_buf_t **b = &bufs[size > 40];
    if (!*b && (*b = lv_draw_buf_create((uint32_t)size, (uint32_t)size, LV_COLOR_FORMAT_A8, 0)))
        doodle_icon_mask(GLYPH_LOCK, (*b)->data, (int)(*b)->header.stride, size);
    lv_obj_t *img = lv_image_create(parent);
    if (*b) lv_image_set_src(img, *b);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_style_image_recolor(img, lv_color_hex(color), 0);
    return img;
}

bool shell_locked(void) { return sh.lock != NULL; }

void shell_lock(bool on)
{
    if (on == (sh.lock != NULL)) return;
    bib_lock(on);
    if (!on) {
        lv_timer_delete(sh.lock_timer), sh.lock_timer = NULL;
        lv_obj_delete_async(sh.lock), sh.lock = NULL;
        bib_seen();
        return;
    }
    shell_home(); /* a pocket gets his face, not an app */
    lv_obj_t *o = sh.lock = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, SCR, SCR);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(o, lock_pressed, LV_EVENT_PRESSED, NULL);
    lv_obj_align(lock_glyph(o, 34, th->dim), LV_ALIGN_TOP_MID, 0, 18);

    lv_obj_t *f = sh.lock_face = th_box(o, 0, 0, SCR, SCR, 0, 0x000000);
    lv_obj_add_flag(f, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(f, lock_pressed, LV_EVENT_PRESSED, NULL);
    lv_obj_align(lock_glyph(f, 56, th->text), LV_ALIGN_TOP_MID, 0, 56);
    lv_obj_t *c = sh.lock_circle = th_box(f, (SCR - 160) / 2, 140, 160, 160, LV_RADIUS_CIRCLE, th->panel);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_PRESS_LOCK); /* sliding off lets go */
    lv_obj_set_style_border_width(c, 4, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(th->accent), 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(th->accent), LV_STATE_PRESSED);
    lv_obj_center(th_text(c, th->body, th->text, th_label(tr(TX_HOLD))));
    lv_obj_t *track = th_box(f, (SCR - 200) / 2, 326, 200, 10, th->radius ? 5 : 0, th->faint);
    sh.lock_fill = th_box(track, 0, 0, 0, 10, th->radius ? 5 : 0, th->accent);
    lv_obj_align(th_text(f, th->small, th->dim, th_label(tr(TX_TO_OPEN))), LV_ALIGN_TOP_MID, 0, 354);
    lv_obj_add_flag(f, LV_OBJ_FLAG_HIDDEN);
    sh.lock_held = sh.lock_idle = 0;
    sh.lock_timer = lv_timer_create(lock_tick, 50, NULL);
}

/* The panel is about to write new firmware: say so on top of everything. The chip then sits in the flasher and draws
   nothing, but the panel keeps its last frame, so this stays on the glass until the new firmware boots. */
void shell_updating(void)
{
    if (sh.updating) return;
    sh.updating = true;
    bib_wake();
    bib_covered(true); /* the update takes the chip; nobody sees him under it */
    lv_obj_t *o = sh.upd = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, SCR, SCR);
    th_screen(o);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE); /* swallows touches */
    th_text_at(o, th->title, th->text, th_label(tr(TX_UPDATING)), -1, 176);
    th_text_at(o, th->small, th->accent, th_label(tr(TX_DONT_SWITCH_OFF)), -1, 236);
    sh.upd_pct = th_text(o, th->small, th->dim, "");
    lv_obj_align(sh.upd_pct, LV_ALIGN_TOP_MID, 0, 290);
    /* the bar: shown once there is a step to show (flashing by cable has none) */
    sh.upd_track = th_box(o, (SCR - 260) / 2, 326, 260, 10, th->radius ? 5 : 0, th->faint);
    sh.upd_fill = th_box(sh.upd_track, 0, 0, 0, 10, th->radius ? 5 : 0, th->accent);
    lv_obj_add_flag(sh.upd_track, LV_OBJ_FLAG_HIDDEN);
}

void shell_update_progress(int step, int percent)
{
    if (!sh.updating) return;
    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    /* it is written to flash as it comes: what is left at the end is only checking it (a second) */
    if (step == 2) lv_label_set_text(sh.upd_pct, th_label(tr(TX_CHECKING))), percent = 100;
    else lv_label_set_text_fmt(sh.upd_pct, "%s %d%%", th_label(tr(TX_RECEIVING)), percent);
    lv_obj_remove_flag(sh.upd_track, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(sh.upd_fill, 260 * percent / 100);
}

void shell_updating_end(void)
{
    if (!sh.updating) return;
    sh.updating = false;
    bib_covered(false);
    lv_obj_delete(sh.upd), sh.upd = sh.upd_pct = sh.upd_track = sh.upd_fill = NULL;
}

void shell_home(void)
{
    if (lv_screen_active() == sh.bib_scr) return;
    while (sh.group) group_leave(); /* the menu comes back as the menu */
    bool app = sh.open >= 0;
    /* back the way it came: the settings up, a side page sideways, the menu and its apps down */
    lv_screen_load_anim_t anim = app && apps[sh.open].panel ? LV_SCREEN_LOAD_ANIM_MOVE_TOP
                                 : sh.came == BIB_SWIPE_RIGHT ? LV_SCREEN_LOAD_ANIM_MOVE_LEFT
                                 : sh.came == BIB_SWIPE_LEFT  ? LV_SCREEN_LOAD_ANIM_MOVE_RIGHT
                                                              : LV_SCREEN_LOAD_ANIM_MOVE_BOTTOM;
    close_app();
    go(sh.bib_scr, anim, 250, app); /* an app screen is deleted after */
}

/* Top (PWR): Bib -> menu -> the app in the middle -> the app's main action (nothing where it has none). Bottom (BOOT):
   "meet" on Bib, back to Bib from the menu, back to the menu from an app unless the app uses it. */
void shell_button(int id)
{
    bool dark = !bib_display_on();
    bib_seen();
    if (alarm_button(id)) return;             /* a ringing alarm takes every key */
    if (sh.find) { find_stop(true); return; } /* found, whatever the screen did */
    if (sh.lock) { lock_show(); return; }     /* in a pocket the buttons do nothing but ask */
    if (dark) return; /* the press that wakes the screen does nothing else */
    if (phone_button(id)) return; /* a call, the pairing or a banner answers first */
    if (friend_card_button(id)) return; /* then the friend's invitation to play */
    lv_obj_t *now = lv_screen_active();
    if (now == sh.bib_scr) {
        if (id == BIB_BTN_PWR) show_menu(LV_SCREEN_LOAD_ANIM_FADE_IN);
        else bib_meet();
    } else if (now == sh.menu_scr) {
        if (id == BIB_BTN_PWR) open_app(sh.list[list_middle()]);
        else if (sh.group) group_leave(); /* out of the games or «Other» first */
        else shell_home();
    } else if (sh.open >= 0) {
        /* the top one is an app's main action, never a way out: an app that has none just ignores it */
        if (!(apps[sh.open].button && apps[sh.open].button(id)) && id != BIB_BTN_PWR) back_to_menu();
    }
}

/* like a phone: push up for the apps, pull down for the settings; right brings the notifications, left (the page to
   his right) how he is */
static void from_bib(int dir)
{
    if (dir == BIB_SWIPE_UP) { show_menu(LV_SCREEN_LOAD_ANIM_MOVE_TOP); return; }
    const char *id = dir == BIB_SWIPE_DOWN ? "settings" : dir == BIB_SWIPE_RIGHT ? "notify" : "care";
    sh.next_came = dir;
    shell_open(id);
}

void shell_time(int64_t unix_s, int tz_min)
{
    sh.now = unix_s;
    sh.tz = tz_min;
    bib_time(unix_s, tz_min);
}

void shell_button_up(int id)
{
    alarm_button_up(id);
    if (!sh.lock && sh.open >= 0 && apps[sh.open].button_up) apps[sh.open].button_up(id);
}

/* A page sleeps as his face does and wakes as it was left. While it is dark a see-through cover takes the touch, so the
   finger that wakes the screen does nothing else (no row ticked blind); it goes once the screen is lit and the finger
   lifted. Dark for HOME_AFTER_MS, the page gives way to his face. */
#define HOME_AFTER_MS (5 * 60 * 1000)

static void nap(bool held)
{
    bool dark = !bib_display_on(), page = lv_screen_active() != sh.bib_scr || phone_where();
    if (dark && !sh.dark) sh.dark_at = lv_tick_get();
    sh.dark = dark;
    if (dark && page && !held && !phone_where() && lv_tick_elaps(sh.dark_at) > HOME_AFTER_MS) shell_home(), page = false;
    if (dark && page && !sh.nap) {
        sh.nap = lv_obj_create(lv_layer_sys());
        lv_obj_remove_style_all(sh.nap);
        lv_obj_set_size(sh.nap, SCR, SCR);
        lv_obj_add_flag(sh.nap, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(sh.nap, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    } else if (sh.nap && (!dark || !page) && !lv_obj_has_state(sh.nap, LV_STATE_PRESSED)) {
        lv_obj_delete(sh.nap), sh.nap = NULL;
    }
}

void shell_imu(float ax, float ay, float az, float dt)
{
    bool held = sh.open >= 0 && (apps[sh.open].awake || (apps[sh.open].held && apps[sh.open].held()));
    bool playing = friend_game() == FRIEND_GAME_INVITING || friend_game() == FRIEND_GAME_PLAYING; /* waiting for the other one */
    bib_hold_awake(held || playing || sh.updating || sh.find || sh.alarm);
    if (sh.alarm) alarm_imu(ax, ay, dt);
    bib_motion_counts(sh.open >= 0 && apps[sh.open].imu); /* tilting a game is playing it */
    nap(held);
    if (!sh.lock && bib_carried() && bib_feature_on(BIB_F_POCKET) && !held && !playing && !sh.updating && !sh.find && !sh.alarm && !phone_where())
        shell_lock(true); /* in a pocket: locked by itself, the screen staying dark */
    bib_shake_ok(sh.open < 0 || !apps[sh.open].imu); /* shaking a die is not shaking him */
    bib_imu(ax, ay, az, dt);
    if (sh.open >= 0 && apps[sh.open].imu) apps[sh.open].imu(ax, ay, az, dt);
}

void shell_create(void)
{
    LV_ASSERT_MSG(app_total <= APPS_MAX, "more apps than the menu holds: raise APPS_MAX");
    sh.bib_scr = lv_screen_active();
    bib_create(sh.bib_scr);
    bib_on_swipe(from_bib);

    sh.menu_scr = lv_obj_create(NULL);
    lv_obj_remove_flag(sh.menu_scr, LV_OBJ_FLAG_SCROLLABLE);
    if (!mn.n[MENU_TOP] && !mn.n[MENU_OTHER]) menu_read(NULL); /* as it comes: the host may have said before */
    for (int i = 0; i < app_total; i++) {
        sh.rows[i] = lv_image_create(sh.menu_scr); /* a tinted alpha mask, see rows_build */
        lv_obj_set_style_image_recolor_opa(sh.rows[i], LV_OPA_COVER, 0);
    }
    sh.marker = lv_obj_create(sh.menu_scr); /* the dial's pointer on the left */
    lv_obj_remove_style_all(sh.marker);
    lv_obj_set_size(sh.marker, 14, 14);
    lv_obj_set_style_radius(sh.marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(sh.marker, LV_OPA_COVER, 0);
    lv_obj_align(sh.marker, LV_ALIGN_LEFT_MID, 62, 0);
    sh.bat = lv_obj_create(sh.menu_scr); /* the body with the fill inside, the nub on the right */
    lv_obj_remove_style_all(sh.bat);
    lv_obj_set_size(sh.bat, 38, 16);
    lv_obj_remove_flag(sh.bat, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(sh.bat, LV_ALIGN_TOP_MID, 0, 14);
    sh.bat_text = lv_label_create(sh.menu_scr); /* the percentage, right of the icon */
    lv_obj_t *body = lv_obj_create(sh.bat);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, 34, 16);
    lv_obj_set_style_radius(body, 4, 0);
    lv_obj_set_style_border_width(body, 2, 0);
    lv_obj_set_style_border_color(body, lv_color_hex(0x8E8E93), 0);
    lv_obj_set_style_pad_all(body, 2, 0);
    sh.bat_fill = lv_obj_create(body);
    lv_obj_remove_style_all(sh.bat_fill);
    lv_obj_set_size(sh.bat_fill, 2, 8);
    lv_obj_set_style_radius(sh.bat_fill, 2, 0);
    lv_obj_set_style_bg_opa(sh.bat_fill, LV_OPA_COVER, 0);
    th_box(sh.bat, 35, 5, 3, 6, 1, 0x8E8E93);
    bat_show();
    lv_obj_add_flag(sh.menu_scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(sh.menu_scr, menu_input, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(sh.menu_scr, menu_input, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(sh.menu_scr, menu_input, LV_EVENT_RELEASED, NULL);
    restyle_menu();
    icon_draw(ICON_BELL); /* ahead of time: a flick right shows the notifications at once, offline page included */
    apps_init();
    friend_init();
}

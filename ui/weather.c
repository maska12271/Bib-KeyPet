#include "weather.h"
#include "doodle.h"
#include "phone.h"
#include "bib.h"
#include "shell.h"
#include "theme.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define HOURS 24

typedef struct { int min, max, code, rain; } day_t;
typedef struct {
    bool have;
    long long at; /* fetched, local seconds */
    int now_t, now_code;
    day_t day[2];
    struct { int h, t, code; } hour[HOURS];
    int hours;
    int rise, set; /* today's sunrise and sunset, minutes into the day; -1: not told */
    char city[40];
} town_t;
static town_t towns[WEATHER_TOWNS];
static int shown, rev; /* the town on screen; counts changes */
#define wx towns[shown]

static int town_count(void) /* the towns held, from the first on */
{
    int n = 0;
    while (n < WEATHER_TOWNS && towns[n].have) n++;
    return n;
}

void weather_count(int n)
{
    for (int i = n < 0 ? 0 : n; i < WEATHER_TOWNS; i++) towns[i].have = false;
    if (shown >= town_count()) shown = 0;
    rev++;
}

bool weather_set(const char *line) { return weather_set_town(0, line); }

bool weather_set_town(int town, const char *line)
{
    if (town < 0 || town >= WEATHER_TOWNS) return false;
    town_t *w = &towns[town];
    long long at;
    int v[10], used = 0;
    static char hours[320]; /* off the stack: the debug task's is small */
    if (sscanf(line, "%lld %d %d %d %d %d %d %d %d %d %d %319s %n", &at, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8],
               &v[9], hours, &used) != 12 || !used)
        return false;
    w->at = at, w->now_t = v[0], w->now_code = v[1];
    w->day[0] = (day_t){v[2], v[3], v[4], v[5]};
    w->day[1] = (day_t){v[6], v[7], v[8], v[9]};
    w->hours = 0;
    for (const char *p = hours; *p && *p != '-' && w->hours < HOURS;) {
        int h, t, c, n = 0;
        if (sscanf(p, "%d,%d,%d%n", &h, &t, &c, &n) != 3) break;
        w->hour[w->hours].h = h, w->hour[w->hours].t = t, w->hour[w->hours].code = c, w->hours++;
        p += n;
        if (*p == ';') p++;
    }
    const char *sun = strstr(hours, "sun");
    int rh, rm, sh, sm;
    w->rise = w->set = -1;
    if (sun && sscanf(sun, "sun%2d%2d-%2d%2d", &rh, &rm, &sh, &sm) == 4) w->rise = rh * 60 + rm, w->set = sh * 60 + sm;
    size_t k = strlen(line + used);
    if (k >= sizeof w->city) { /* cut whole letters */
        k = sizeof w->city - 1;
        while (k && ((unsigned char)line[used + k] & 0xC0) == 0x80) k--;
    }
    memcpy(w->city, line + used, k), w->city[k] = 0;
    w->have = true, rev++;
    return true;
}

/* how many local days since it was fetched: 0 today, 1 its "tomorrow" is today, more: stale */
static int days_old(void)
{
    long long d = shell_local_time() / 86400 - wx.at / 86400;
    return d < 0 ? 0 : (int)d;
}

/* ---------- pictures ---------- */
enum { SKY_CLEAR, SKY_PARTLY, SKY_CLOUD, SKY_FOG, SKY_DRIZZLE, SKY_RAIN, SKY_POUR, SKY_SLEET, SKY_SNOW, SKY_BLIZZARD,
       SKY_STORM };

/* WMO weather codes; the phone adds 100 for the night hours (a moon instead of the sun) */
static bool is_night(int code) { return code >= 100; }
static int sky_of(int code)
{
    code %= 100;
    if (code == 0) return SKY_CLEAR;
    if (code <= 2) return SKY_PARTLY;
    if (code == 3) return SKY_CLOUD;
    if (code == 45 || code == 48) return SKY_FOG;
    if (code >= 95) return SKY_STORM;
    if (code == 56 || code == 57 || code == 66 || code == 67) return SKY_SLEET; /* freezing drizzle and rain */
    if (code >= 51 && code <= 55) return SKY_DRIZZLE;
    if (code == 65 || code == 82) return SKY_POUR;
    if (code == 75 || code == 86) return SKY_BLIZZARD;
    if ((code >= 71 && code <= 77) || code == 85) return SKY_SNOW;
    return SKY_RAIN;
}

static const char *sky_word(int sky) { return tr((tx_t)(TX_SKY_CLEAR + sky)); } /* the rows are in SKY_* order */

bool weather_today(const char **sky, int *min, int *max, int *rain, bool *wet)
{
    const town_t *w = &towns[0];
    long long old = shell_local_time() / 86400 - w->at / 86400;
    if (!w->have || old < 0 || old > 1) return false;
    const day_t *t = &w->day[old];
    int s = sky_of(t->code);
    *sky = sky_word(s), *min = t->min, *max = t->max, *rain = t->rain;
    *wet = s == SKY_DRIZZLE || s == SKY_RAIN || s == SKY_POUR || s == SKY_SLEET || s == SKY_STORM;
    return true;
}

static lv_draw_buf_t *mask(int g, int size) /* each glyph once at each size */
{
    static struct { int g, size; lv_draw_buf_t *b; } cache[48];
    static int n;
    lv_draw_buf_t *b = NULL;
    for (int i = 0; i < n; i++)
        if (cache[i].g == g && cache[i].size == size) b = cache[i].b;
    if (!b && n < 48 && (b = lv_draw_buf_create((uint32_t)size, (uint32_t)size, LV_COLOR_FORMAT_A8, 0))) {
        doodle_icon_mask(g, b->data, (int)b->header.stride, size);
        cache[n].g = g, cache[n].size = size, cache[n].b = b, n++;
    }
    return b;
}

static lv_obj_t *glyph(lv_obj_t *parent, int g, int size, uint32_t color)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, mask(g, size));
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_style_image_recolor(img, lv_color_hex(color), 0);
    return img;
}

struct layer { int g; uint32_t color; int dx, dy, scale; }; /* offsets and scale in % of the sky's size */

/* what a sky is made of: a sun or a moon, a cloud, and what falls from it; how many layers */
static int sky_layers(int code, struct layer *l)
{
    int sky = sky_of(code);
    bool night = is_night(code);
    int orb = night ? GLYPH_MOON : GLYPH_SUN;
    uint32_t orb_col = night ? 0xE8E3B8 : 0xFFC21A;
 /* offsets and scale in % of size */
    int n = 0;
    if (sky == SKY_CLEAR) l[n++] = (struct layer){orb, orb_col, 0, 0, night ? 86 : 100};
    if (sky == SKY_PARTLY) {
        l[n++] = (struct layer){orb, orb_col, 18, -18, night ? 56 : 66};
        l[n++] = (struct layer){GLYPH_CLOUD, 0xD5D9E0, -6, 8, 90};
    }
    if (sky == SKY_CLOUD) l[n++] = (struct layer){GLYPH_CLOUD, 0xC8CDD6, 0, 0, 100};
    bool heavy = sky == SKY_POUR || sky == SKY_BLIZZARD || sky == SKY_STORM;
    if (sky >= SKY_FOG) l[n++] = (struct layer){GLYPH_CLOUD, heavy ? 0x8D93A0 : 0xC8CDD6, 0, -10, 92};
    if (sky == SKY_FOG) l[n++] = (struct layer){GLYPH_FOG, 0x9AA0A8, 0, 18, 92};
    if (sky == SKY_DRIZZLE) l[n++] = (struct layer){GLYPH_DRIZZLE, 0x7CC4FF, 0, 20, 92};
    if (sky == SKY_RAIN) l[n++] = (struct layer){GLYPH_DROPS, 0x4AA3FF, 0, 20, 92};
    if (sky == SKY_POUR) l[n++] = (struct layer){GLYPH_POUR, 0x2E86FF, 0, 20, 92};
    if (sky == SKY_SLEET) l[n++] = (struct layer){GLYPH_SLEET_DROPS, 0x4AA3FF, 0, 20, 92}, l[n++] = (struct layer){GLYPH_SLEET_FLAKE, 0xFFFFFF, 0, 20, 92};
    if (sky == SKY_SNOW) l[n++] = (struct layer){GLYPH_FLAKES, 0xFFFFFF, 0, 20, 92};
    if (sky == SKY_BLIZZARD) l[n++] = (struct layer){GLYPH_BLIZZARD, 0xFFFFFF, 0, 20, 92};
    if (sky == SKY_STORM) l[n++] = (struct layer){GLYPH_DROPS, 0x4AA3FF, 0, 20, 92}, l[n++] = (struct layer){GLYPH_BOLT, 0xFFD60A, 0, 22, 52};
    return n;
}

/* a sky of `size` px with its middle at (cx, cy), as objects */
static void sky_draw(lv_obj_t *parent, int code, int cx, int cy, int size)
{
    struct layer l[4];
    int n = sky_layers(code, l);
    for (int i = 0; i < n; i++) {
        int s = size * l[i].scale / 100;
        lv_obj_set_pos(glyph(parent, l[i].g, s, l[i].color), cx + size * l[i].dx / 100 - s / 2, cy + size * l[i].dy / 100 - s / 2);
    }
}

/* ---------- the app ---------- */
static struct { lv_obj_t *scr, *body; lv_timer_t *timer; int page, rev, days; } app;

static lv_obj_t *text_at(const lv_font_t *font, uint32_t color, const char *t, int y)
{
    return th_text_at(app.body, font, color, th_label(t), -1, y);
}

static void big_temp(int t, int y) /* the digits font has no minus or degree: a bar and a small "°" */
{
    char s[12];
    snprintf(s, sizeof s, "%d", abs(t));
    lv_obj_t *n = th_text(app.body, th->digits, th->text, s);
    lv_obj_align(n, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_update_layout(n);
    int w = lv_obj_get_width(n), h = lv_obj_get_height(n);
    if (t < 0) th_box(app.body, SCR / 2 - w / 2 - 34, y + h / 2 - 5, 24, 8, 2, th->text);
    lv_obj_align_to(th_text(app.body, th->body, th->text, "\xC2\xB0"), n, LV_ALIGN_OUT_RIGHT_TOP, 4, 14);
}

static void fetched_line(char *t, size_t n)
{
    long long s = wx.at % 86400;
    int d = days_old();
    snprintf(t, n, tr(d == 1 ? TX_YESTERDAY_AT : TX_LONG_AGO_AT), (int)(s / 3600), (int)(s / 60 % 60));
}

/* the first of the kept hours still to come: they start at the hour after the fetch */
static int hours_from(void)
{
    long long gone = shell_local_time() / 3600 - wx.at / 3600;
    return gone < 0 ? 0 : gone > wx.hours ? wx.hours : (int)gone;
}
static bool hours_ahead(void) { return wx.have && hours_from() < wx.hours; }

#define LIST_W 300
#define HEAD_H 78
#define ROW_H 50
#define DAY_H 36 /* «завтра» */
#define CELL_W 112

static bool past_midnight(int i) { return i > hours_from() && wx.hour[i].h < wx.hour[i - 1].h; }

static void text_draw(lv_layer_t *layer, const lv_font_t *font, uint32_t color, const char *text, int x1, int y1, int x2,
                      lv_text_align_t align)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = font, d.color = lv_color_hex(color), d.text = text, d.text_local = 1, d.align = align;
    lv_area_t a = {x1, y1, x2, y1 + lv_font_get_line_height(font) - 1};
    lv_draw_label(layer, &d, &a);
}

static void list_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(lv_event_get_target(e), &c);
    char t[16];
    if (c.y1 + HEAD_H > 0)
        text_draw(layer, th->small, th->dim, th_label(tr(TX_HOURLY)), c.x1, c.y1 + HEAD_H - lv_font_get_line_height(th->small), c.x2,
                  LV_TEXT_ALIGN_CENTER);
    int y = c.y1 + HEAD_H;
    for (int i = hours_from(); i < wx.hours; i++) {
        if (past_midnight(i)) {
            if (y + DAY_H > 0 && y < SCR)
                text_draw(layer, th->small, th->accent, th_label(tr(TX_TOMORROW)), c.x1, y + (DAY_H - lv_font_get_line_height(th->small)) / 2, c.x2,
                          LV_TEXT_ALIGN_CENTER);
            y += DAY_H;
        }
        if (y + ROW_H > 0 && y < SCR) { /* only what is on screen */
            int ty = y + (ROW_H - lv_font_get_line_height(th->body)) / 2;
            snprintf(t, sizeof t, "%02d:00", wx.hour[i].h);
            text_draw(layer, th->body, th->dim, t, c.x1 + 16, ty, c.x1 + 130, LV_TEXT_ALIGN_LEFT);
            struct layer l[4];
            int n = sky_layers(wx.hour[i].code, l);
            for (int k = 0; k < n; k++) {
                int s = 40 * l[k].scale / 100, x = c.x1 + 166 + 40 * l[k].dx / 100 - s / 2, yy = y + 25 + 40 * l[k].dy / 100 - s / 2;
                lv_draw_image_dsc_t d;
                lv_draw_image_dsc_init(&d);
                d.src = mask(l[k].g, s), d.recolor = lv_color_hex(l[k].color), d.recolor_opa = LV_OPA_COVER;
                lv_area_t a = {x, yy, x + s - 1, yy + s - 1};
                if (d.src) lv_draw_image(layer, &d, &a);
            }
            snprintf(t, sizeof t, "%d\xC2\xB0", wx.hour[i].t);
            text_draw(layer, th->body, th->text, t, c.x1 + 180, ty, c.x1 + LIST_W - 24, LV_TEXT_ALIGN_RIGHT);
        }
        y += ROW_H;
        if (y >= SCR) break;
    }
}

/* The town's sky as a wash behind today: a colour at the top fading into black by the middle of the glass. Dark
   colours in multiples of 8 a channel (RGB565 tints near-blacks green otherwise). */
static uint32_t sky_tint(int code)
{
    int sky = sky_of(code);
    if (is_night(code)) return sky <= SKY_PARTLY ? 0x182048 : 0x182030;
    switch (sky) {
    case SKY_CLEAR: return 0x1850A8;
    case SKY_PARTLY: return 0x285090;
    case SKY_CLOUD: case SKY_FOG: return 0x384050;
    case SKY_STORM: return 0x302848;
    case SKY_SNOW: case SKY_BLIZZARD: case SKY_SLEET: return 0x385068;
    default: return 0x203858; /* rain */
    }
}

/* The wash as a picture, dithered: a plain gradient in RGB565 bands into visible stripes on the dark AMOLED. Made
   again only when the tint changes; one buffer, in PSRAM. */
#define WASH_H 300
static lv_draw_buf_t *wash_buf;
static uint32_t wash_tint = 1; /* what it holds now (1: nothing yet) */
static lv_draw_buf_t *wash(uint32_t tint)
{
    if (!wash_buf && !(wash_buf = lv_draw_buf_create(SCR, WASH_H, LV_COLOR_FORMAT_RGB565, 0))) return NULL;
    if (tint == wash_tint) return wash_buf;
    wash_tint = tint;
    static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    int r = tint >> 16 & 255, g = tint >> 8 & 255, b = tint & 255;
    for (int y = 0; y < WASH_H; y++) {
        uint16_t *row = (uint16_t *)(wash_buf->data + (size_t)y * wash_buf->header.stride);
        int k = (WASH_H - y) * (WASH_H - y) * 256 / (WASH_H * WASH_H); /* 256 at the top, eased out to 0 */
        for (int x = 0; x < SCR; x++) {
            int d = bayer[y & 3][x & 3]; /* a sixteenth of a step: which way this pixel rounds */
            int r5 = (r * k * 31 / 255 * 16 / 256 + d) / 16, g6 = (g * k * 63 / 255 * 16 / 256 + d) / 16, b5 = (b * k * 31 / 255 * 16 / 256 + d) / 16;
            row[x] = (uint16_t)(r5 << 11 | g6 << 5 | b5);
        }
    }
    return wash_buf;
}

/* one of the three plates under today: a word over a number, on a lighter glass */
static void cell(int x, int y, const char *label, const char *value)
{
    lv_obj_t *c = th_box(app.body, x, y, CELL_W, 62, 18, 0xFFFFFF);
    lv_obj_set_style_bg_opa(c, 28, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(th_text(c, th->tiny, 0xB8C0D0, th_label(label)), LV_ALIGN_TOP_MID, 0, 8);
    lv_obj_align(th_text(c, th->small, 0xFFFFFF, value), LV_ALIGN_TOP_MID, 0, 30);
}

static void deg(char *t, size_t n, int v) { snprintf(t, n, "%d\xC2\xB0", v); }
static void span(char *t, size_t n, const day_t *d) { snprintf(t, n, "%d\xE2\x80\xA6%d\xC2\xB0", d->min, d->max); } /* "-6…0°" */

static void scrolled(lv_event_t *e) { (void)e; app.page = lv_obj_get_scroll_y(app.body) > SCR / 2; }

/* LVGL lets the page take a drag down even when it is at the top, so the shell never sees the pull-down that leaves:
   watch for it here. */
static struct { lv_point_t at; bool top; } pull;
static void leave(void *p) { (void)p; shell_back(); }
static void pulled(lv_event_t *e)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) { pull.at = p, pull.top = lv_obj_get_scroll_y(app.body) <= 0; return; }
    int dx = p.x - pull.at.x, dy = p.y - pull.at.y;
    if (pull.top && dy > 90 && abs(dx) < dy) pull.top = false, lv_async_call(leave, NULL); /* not from inside its own event */
}

/* A town is one page: today fills the glass, the hours follow under it (scroll down to them). A flick sideways is
   the next town; at the top a pull down still leaves. */
static void paint(void)
{
    lv_obj_clean(app.body);
    lv_obj_scroll_to_y(app.body, 0, LV_ANIM_OFF);
    app.page = 0;
    app.rev = rev, app.days = wx.have ? days_old() : 0;
    char t[96];
    if (!wx.have || app.days > 1) {
        if (phone_missing(app.body, NEED_BT, ICON_WEATHER, "weather")) return; /* no forecast comes then */
        sky_draw(app.body, 2, SCR / 2, 150, 110);
        lv_obj_t *l = th_text_at(app.body, th->small, th->dim, /* not text_at(): its capitals stop at 92 bytes */
                              tr(wx.have ? TX_STALE : TX_NO_FORECAST), -1, 244);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        return;
    }
    const day_t *today = &wx.day[app.days];
    bool fresh = app.days == 0 && shell_local_time() - wx.at < 3 * 3600;
    int code = fresh ? wx.now_code : today->code, sky = sky_of(code);
    /* the wash, scrolling away with today */
    lv_draw_buf_t *w = wash(sky_tint(code));
    if (w) {
        lv_obj_t *sky_o = lv_image_create(app.body);
        lv_image_set_src(sky_o, w);
    }
    lv_obj_t *city = text_at(th->small, 0xD0D8E8, wx.city, 40);
    lv_label_set_long_mode(city, LV_LABEL_LONG_DOT);
    sky_draw(app.body, code, SCR / 2, 100, 76);
    big_temp(fresh ? wx.now_t : today->max, 162);
    snprintf(t, sizeof t, fresh ? "%s" : tr(TX_BY_DAY), sky_word(sky));
    text_at(th->small, 0xD0D8E8, t, 278);
    /* in three hours, today, tomorrow: as the app's card has them */
    int x = (SCR - 3 * CELL_W - 2 * 8) / 2, later = hours_from() + 2;
    char when[24];
    snprintf(when, sizeof when, "%s", tr(TX_LATER));
    if (later < wx.hours) deg(t, sizeof t, wx.hour[later].t), snprintf(when, sizeof when, "%02d:00", wx.hour[later].h);
    else snprintf(t, sizeof t, "--");
    cell(x, 312, when, t);
    span(t, sizeof t, today), cell(x + CELL_W + 8, 312, tr(TX_TODAY), t);
    if (app.days == 0) span(t, sizeof t, &wx.day[1]), cell(x + 2 * (CELL_W + 8), 312, tr(TX_TOMORROW), t);
    else snprintf(t, sizeof t, "%d%%", today->rain), cell(x + 2 * (CELL_W + 8), 312, tr(TX_PRECIP), t); /* yesterday's tomorrow: no day after */
    bool sun = app.days == 0 && wx.rise >= 0; /* yesterday's times are no good for today */
    if (sun) { /* a sun and its rise, a moon and the sunset: words would not fit the round glass down here */
        lv_obj_t *row = th_box(app.body, 0, 384, SCR, 30, 0, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 8, 0);
        const int at[2] = {wx.rise, wx.set};
        for (int i = 0; i < 2; i++) {
            lv_obj_t *g = glyph(row, i ? GLYPH_MOON : GLYPH_SUN, i ? 22 : 28, i ? 0xE8E3B8 : 0xFFC21A);
            if (i) lv_obj_set_style_margin_left(g, 26, 0);
            snprintf(t, sizeof t, "%02d:%02d", at[i] / 60, at[i] % 60);
            th_text(row, th->small, 0xD0D8E8, t);
        }
    }
    if (app.days > 0) fetched_line(t, sizeof t), text_at(th->tiny, th->dim, t, 386); /* only when it is yesterday's */
    if (hours_ahead()) { /* more under it: a small chevron */
        static const lv_point_precise_t v[3] = {{0, 0}, {9, 7}, {18, 0}};
        lv_obj_t *l = lv_line_create(app.body);
        lv_line_set_points(l, v, 3);
        lv_obj_set_style_line_width(l, 3, 0), lv_obj_set_style_line_rounded(l, true, 0);
        lv_obj_set_style_line_color(l, lv_color_hex(th->dim), 0);
        lv_obj_set_pos(l, SCR / 2 - 9, sun ? 426 : 416);
    }
    int n = town_count();
    for (int i = 0; n > 1 && i < n; i++) /* which town of them: flick sideways */
        th_box(app.body, SCR / 2 - n * 9 + i * 18 + 4, sun ? 446 : 438, 10, 10, LV_RADIUS_CIRCLE, i == shown ? th->text : th->faint);
    if (!hours_ahead()) return;
    /* every hour to come, under today: drawn by hand, only the rows on the glass */
    int h = HEAD_H + 120; /* room under the last: it can come up to the middle of the round screen */
    for (int i = hours_from(); i < wx.hours; i++) h += ROW_H + (past_midnight(i) ? DAY_H : 0);
    lv_obj_t *rows = th_box(app.body, (SCR - LIST_W) / 2, SCR, LIST_W, h, 0, th->bg);
    lv_obj_set_style_bg_opa(rows, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(rows, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(rows, list_draw, LV_EVENT_DRAW_MAIN, NULL);
}

static void tick(lv_timer_t *timer)
{
    (void)timer;
    if (app.rev != rev || (wx.have && app.days != days_old())) paint();
}

/* the top button and a tap: down to the hours, and back up to today */
static void flip(void)
{
    if (!wx.have || app.days > 1 || !hours_ahead()) return;
    app.page = !app.page;
    lv_obj_scroll_to_y(app.body, app.page ? SCR : 0, LV_ANIM_ON);
}
static void tapped(lv_event_t *e) { (void)e; flip(); }

const char *weather_report(void)
{
    static char t[96];
    if (!wx.have) return "none";
    char town[32] = "", sun[48] = "";
    if (town_count() > 1) snprintf(town, sizeof town, "town=%d/%d,", shown + 1, town_count());
    if (wx.rise >= 0) snprintf(sun, sizeof sun, "sun=%02d%02d-%02d%02d,", wx.rise / 60, wx.rise % 60, wx.set / 60, wx.set % 60);
    snprintf(t, sizeof t, "t=%d,days=%d,%s%spage=%d", wx.now_t, days_old(), town, sun, app.page);
    return t;
}

bool weather_gesture(int dir)
{
    int n = town_count();
    if (n < 2 || (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT)) return false;
    shown = (shown + (dir == LV_DIR_LEFT ? 1 : n - 1)) % n;
    lv_indev_wait_release(lv_indev_active()); /* the flick is no tap */
    th_cover(app.scr, paint, (lv_dir_t)dir);
    return true;
}

bool weather_button(int id) /* top: to the hours and back up; bottom: up from the hours, else leave */
{
    if (id != BIB_BTN_PWR && !app.page) return false;
    flip();
    return true;
}

void weather_close(void)
{
    if (app.timer) lv_timer_delete(app.timer), app.timer = NULL;
}

void weather_open(lv_obj_t *scr)
{
    app.scr = scr, app.page = 0, shown = 0;
    app.body = th_box(scr, 0, 0, SCR, SCR, 0, 0); /* scrolls: today, then the hours */
    lv_obj_set_style_bg_opa(app.body, LV_OPA_TRANSP, 0);
    lv_obj_set_scroll_dir(app.body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(app.body, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(app.body, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(app.body, LV_OBJ_FLAG_SCROLL_ELASTIC); /* at the top a pull down is the way out, not a stretch */
    lv_obj_add_event_cb(app.body, scrolled, LV_EVENT_SCROLL_END, NULL);
    lv_obj_add_event_cb(app.body, tapped, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(app.body, pulled, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(app.body, pulled, LV_EVENT_RELEASED, NULL);
    paint();
    app.timer = lv_timer_create(tick, 1000, NULL);
}

#include "weather.h"
#include "doodle.h"
#include "phone.h"
#include "pip.h"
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

static const char *sky_word(int sky)
{
    static const char *const w[] = {"ясно", "переменная облачность", "облачно", "туман", "морось", "дождь", "ливень",
                                    "ледяной дождь", "снег", "сильный снег", "гроза"};
    return w[sky];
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
    snprintf(t, n, "%s%02d:%02d", d == 0 ? "обновлено " : d == 1 ? "вчера в " : "давно, в ", (int)(s / 3600), (int)(s / 60 % 60));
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
        text_draw(layer, th->small, th->dim, th_label("по часам"), c.x1, c.y1 + HEAD_H - lv_font_get_line_height(th->small), c.x2,
                  LV_TEXT_ALIGN_CENTER);
    int y = c.y1 + HEAD_H;
    for (int i = hours_from(); i < wx.hours; i++) {
        if (past_midnight(i)) {
            if (y + DAY_H > 0 && y < SCR)
                text_draw(layer, th->small, th->accent, th_label("завтра"), c.x1, y + (DAY_H - lv_font_get_line_height(th->small)) / 2, c.x2,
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

static void flip_event(lv_event_t *e);

/* every hour to come: time, sky, temperature; «завтра» where midnight passes. A finger scrolls it (swipes stay in it);
   a tap goes back */
static void hours_page(void)
{
    lv_obj_t *list = lv_obj_create(app.body);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, LIST_W, SCR);
    lv_obj_set_pos(list, (SCR - LIST_W) / 2, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(list, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(list, flip_event, LV_EVENT_SHORT_CLICKED, NULL);
    int h = HEAD_H + 120; /* room under the last: it can come up to the middle of the round screen */
    for (int i = hours_from(); i < wx.hours; i++) h += ROW_H + (past_midnight(i) ? DAY_H : 0);
    lv_obj_t *rows = th_box(list, 0, 0, LIST_W, h, 0, th->bg);
    lv_obj_set_style_bg_opa(rows, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(rows, list_draw, LV_EVENT_DRAW_MAIN, NULL);
}

static void paint(void)
{
    lv_obj_clean(app.body);
    app.rev = rev, app.days = wx.have ? days_old() : 0;
    char t[96];
    if (!wx.have || app.days > 1) {
        if (phone_missing(app.body, NEED_BT, ICON_WEATHER, "weather")) return; /* no forecast comes then */
        sky_draw(app.body, 2, SCR / 2, 150, 110);
        lv_obj_t *l = th_text_at(app.body, th->small, th->dim, /* not text_at(): its capitals stop at 92 bytes */
                              wx.have ? "прогноз устарел\nоткрой приложение «Пип»\nили панель брелока"
                                      : "нет прогноза\nвыбери город в приложении\n«Пип» или в панели", -1, 244);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        return;
    }
    const day_t *today = &wx.day[app.days];
    if (app.page == 1 && hours_ahead()) { hours_page(); return; }
    bool fresh = app.days == 0 && shell_local_time() - wx.at < 3 * 3600;
    int code = fresh ? wx.now_code : today->code, sky = sky_of(code);
    lv_obj_t *city = text_at(th->small, th->dim, wx.city, 40);
    lv_label_set_long_mode(city, LV_LABEL_LONG_DOT);
    sky_draw(app.body, code, SCR / 2, 100, 78);
    big_temp(fresh ? wx.now_t : today->max, 162);
    snprintf(t, sizeof t, "%s%s", fresh ? "" : "днём, ", sky_word(sky));
    text_at(th->small, th->text, t, 286);
    snprintf(t, sizeof t, "\xE2\x86\x93%d\xC2\xB0  \xE2\x86\x91%d\xC2\xB0   осадки %d%%", today->min, today->max, today->rain);
    text_at(th->small, th->dim, t, 318);
    if (app.days == 0) {
        sky_draw(app.body, wx.day[1].code, SCR / 2 - 108, 376, 40);
        snprintf(t, sizeof t, "завтра %d\xC2\xB0\xE2\x80\xA6%d\xC2\xB0", wx.day[1].min, wx.day[1].max);
        th_text_at(app.body, th->small, th->text, th_label(t), SCR / 2 - 80, 365);
    }
    fetched_line(t, sizeof t);
    text_at(th->tiny, th->dim, t, 408);
    int n = town_count();
    for (int i = 0; n > 1 && i < n; i++) /* which town of them: swipe sideways */
        th_box(app.body, SCR / 2 - n * 9 + i * 18 + 4, 440, 10, 10, LV_RADIUS_CIRCLE, i == shown ? th->text : th->faint);
}

static void tick(lv_timer_t *timer)
{
    (void)timer;
    if (app.rev != rev || (wx.have && app.days != days_old())) paint();
}

static void flip(void)
{
    app.page = !app.page && hours_ahead();
    paint();
}
static void flip_later(void *p) { (void)p; if (app.timer) flip(); } /* not from inside the list being rebuilt */
static void flip_event(lv_event_t *e) { (void)e; lv_async_call(flip_later, NULL); }
static void tapped(lv_event_t *e) { (void)e; flip(); }

const char *weather_report(void)
{
    static char t[96];
    if (!wx.have) return "none";
    char town[32] = "";
    if (town_count() > 1) snprintf(town, sizeof town, "town=%d/%d,", shown + 1, town_count());
    snprintf(t, sizeof t, "t=%d,days=%d,%spage=%d", wx.now_t, days_old(), town, app.page);
    return t;
}

bool weather_gesture(int dir)
{
    int n = town_count();
    if (app.page || n < 2 || (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT)) return false;
    shown = (shown + (dir == LV_DIR_LEFT ? 1 : n - 1)) % n;
    lv_indev_wait_release(lv_indev_active()); /* the swipe is no tap: the hours stay closed */
    paint();
    return true;
}

bool weather_button(int id) /* top: the hours and back; bottom: back from the hours, else leave */
{
    if (id != PIP_BTN_PWR && !app.page) return false;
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
    app.body = th_box(scr, 0, 0, SCR, SCR, 0, 0);
    lv_obj_set_style_bg_opa(app.body, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, tapped, LV_EVENT_SHORT_CLICKED, NULL);
    paint();
    app.timer = lv_timer_create(tick, 1000, NULL);
}

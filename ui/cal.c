#include "cal.h"
#include "alarm.h"
#include "bib.h"
#include "doodle.h"
#include "phone.h"
#include "shell.h"
#include "theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define DAY 86400
#define CELL_W 52 /* the month grid: 7 columns, 4 to 6 weeks sharing its height, inside the round screen */
#define GRID_X ((SCR - 7 * CELL_W) / 2)
#define GRID_Y 108
#define GRID_H 288
#define ROW_W 330 /* a day's list */
#define ROW_LINES 3 /* of an event's name; a longer one ends in dots */
#define CAL_ROWS 60 /* a day shows so many */
#define ALLDAY (1u << 24) /* in an event's colour */
#define SOON_S 3600       /* the foot of his face: this long before an event starts */

typedef struct { /* all bytes: kept as it is */
    uint32_t start, end, color; /* local seconds; 0xRRGGBB, ALLDAY */
    uint32_t rems;              /* how many reminders */
    int32_t rem[CAL_REMS];      /* each, minutes before the start */
    char title[CAL_TITLE + 1], place[CAL_PLACE + 1];
} ev_t;
typedef struct {
    uint32_t from, to, sum, n; /* the days covered, the CRC-32 of the lines it came in, how many */
    ev_t ev[CAL_MAX];
} set_t;
#define HEAD offsetof(set_t, ev)
#define KEPT_MIN 2560 /* over 2 KB the board takes it from PSRAM, not the scarce internal RAM */

enum { P_MONTH, P_DAY, P_EVENT };

static struct {
    set_t *now, *next; /* kept (as long as its events need), and coming in from the phone */
    uint32_t crc;      /* of the lines coming in, so far */
    void (*save)(const void *, size_t);
    lv_obj_t *scr, *page;
    int pg, y, m;     /* the page; the month shown */
    int cell_h;       /* a week's height in it */
    bool direct;      /* the event page was opened from his face (the foot, a card): back goes to him */
    int64_t day;      /* the day shown (its days since 1970) */
    int pick;         /* the event shown: its place in the day's list */
    lv_obj_t *foot, *dot, *text, *when;
    char foot_s[CAL_TITLE + 48];
    int64_t rem_at;   /* reminders up to here are dealt with; 0: the clock was not known yet */
    int rem_i;        /* ... of those right at rem_at: up to this event */
    uint32_t card[3], seen[3]; /* the events on the card and at the foot: start, end, colour (the set may change under them) */
} cal = {.pick = -1};

static int *idx; /* a day's events (on_day) */

static bool ready(void)
{
    if (!idx) idx = calloc(1, KEPT_MIN); /* CAL_MAX of them, and over 2 KB */
    return idx != NULL;
}

static int count(void) { return cal.now ? (int)cal.now->n : 0; }

/* ---------- dates, without the C library's zones: local seconds are counted as if they were UTC ---------- */

static int64_t days_of(int y, int m, int d) /* days since 1970-01-01 (H. Hinnant's days_from_civil) */
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int yoe = (int)(y - era * 400), doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static void civil(int64_t z, int *y, int *m, int *d)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = (int)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)(yoe + era * 400) + (*m <= 2);
}

static int weekday(int64_t day) { return (int)(((day + 3) % 7 + 7) % 7); } /* 0 Monday: 1970-01-01 was a Thursday */
static int64_t today(void) { int64_t t = shell_local_time(); return (t >= 0 ? t : t - DAY + 1) / DAY; }
static int month_days(int y, int m) { return (int)(days_of(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1) - days_of(y, m, 1)); }

static void date_text(int64_t day, char *s, size_t n) /* "wednesday, 9 december" in the language's way */
{
    int y, m, d;
    civil(day, &y, &m, &d);
    snprintf(s, n, tr(TX_CAL_DATE), tr((tx_t)(TX_WDAY1 + weekday(day))), d, tr((tx_t)(TX_MONTHG1 + m - 1)));
}

static bool covered(int64_t day) { return cal.now && cal.now->to && day * DAY >= cal.now->from && day * DAY < cal.now->to; }

/* the events on a day, in their order (the set is sorted by start, all-day ones first) */
static int on_day(int64_t day, int *out, int max)
{
    int n = 0;
    uint32_t d0 = (uint32_t)(day * DAY), d1 = d0 + DAY;
    for (int i = 0; i < count() && n < max; i++) {
        const ev_t *e = &cal.now->ev[i];
        if (e->start < d1 && (e->end > d0 || (e->end <= e->start && e->start >= d0))) out[n++] = i;
    }
    return n;
}

/* ---------- the wire ---------- */

static uint32_t crc32_add(uint32_t crc, const char *s, size_t n) /* the plain CRC-32 (zlib's, java.util.zip's) */
{
    crc = ~crc;
    while (n--) {
        crc ^= (unsigned char)*s++;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

static void cut(char *dst, const char *src, size_t len, size_t max) /* whole letters, drawable ones */
{
    if (len > max) {
        len = max;
        while (len && ((unsigned char)src[len] & 0xC0) == 0x80) len--;
    }
    memcpy(dst, src, len);
    dst[len] = 0;
    phone_drawable_only(dst);
}

static int by_start(const void *a, const void *b)
{
    const ev_t *x = a, *y = b;
    if (x->start != y->start) return x->start < y->start ? -1 : 1;
    return (int)(y->color & ALLDAY ? 1 : 0) - (int)(x->color & ALLDAY ? 1 : 0); /* all day first */
}

static void paint(void);

void cal_command(const char *line, void (*out)(const char *line))
{
    unsigned long a, b;
    unsigned color;
    int allday, at = 0;
    char t[48];
    bool begin = sscanf(line, "begin %lu %lu", &a, &b) == 2, add = !begin && !strncmp(line, "add ", 4), end = !strcmp(line, "end");
    bool rem = !strncmp(line, "rem ", 4);
    if (begin && !cal.next) cal.next = malloc(sizeof *cal.next);
    if (begin || add || rem || end) {
        if (!cal.next) return; /* no set begun, or no room for it */
        if (begin) cal.crc = 0, cal.next->n = 0, cal.next->from = (uint32_t)a, cal.next->to = (uint32_t)b;
        cal.crc = crc32_add(cal.crc, line, strlen(line));
        cal.crc = crc32_add(cal.crc, "\n", 1);
    }
    if (add && cal.next->n < CAL_MAX && sscanf(line, "add %lu %lu %d %x %n", &a, &b, &allday, &color, &at) == 4 && at) {
        ev_t *e = &cal.next->ev[cal.next->n++];
        const char *title = line + at, *bar = strchr(title, '|');
        size_t tl = bar ? (size_t)(bar - title) : strlen(title);
        e->start = (uint32_t)a, e->end = b > a ? (uint32_t)b : (uint32_t)a;
        e->color = (color & 0xFFFFFF) | (allday ? ALLDAY : 0);
        cut(e->title, title, tl, CAL_TITLE);
        e->rems = 0;
        cut(e->place, bar ? bar + 1 : "", bar ? strlen(bar + 1) : 0, CAL_PLACE);
    }
    if (rem && cal.next->n) {
        ev_t *e = &cal.next->ev[cal.next->n - 1];
        char *p = (char *)line + 4, *q;
        for (long v; e->rems < CAL_REMS && (v = strtol(p, &q, 10), q != p); p = q) e->rem[e->rems++] = (int32_t)v;
    }
    if (end) {
        cal.next->sum = cal.crc;
        qsort(cal.next->ev, cal.next->n, sizeof *cal.next->ev, by_start);
        size_t size = HEAD + cal.next->n * sizeof *cal.next->ev;
        set_t *fit = realloc(cal.next, size < KEPT_MIN ? KEPT_MIN : size);
        free(cal.now);
        cal.now = fit ? fit : cal.next, cal.next = NULL;
        if (cal.save) cal.save(cal.now, HEAD + cal.now->n * sizeof *cal.now->ev);
        if (cal.page) cal.pick = -1, cal.pg = cal.pg == P_EVENT ? P_DAY : cal.pg, paint();
    }
    if ((end || !strcmp(line, "sum")) && out) {
        snprintf(t, sizeof t, "@A cal %08lx %d r\n", (unsigned long)(cal.now ? cal.now->sum : 0), count());
        out(t);
    }
}

void cal_on_save(void (*save)(const void *, size_t)) { cal.save = save; }

void cal_restore(const void *data, size_t size)
{
    const set_t *s = data;
    if (size < HEAD || s->n > CAL_MAX || size != HEAD + s->n * sizeof *s->ev) return;
    set_t *now = malloc(size < KEPT_MIN ? KEPT_MIN : size);
    if (!now) return;
    memcpy(now, data, size);
    free(cal.now);
    cal.now = now;
    for (uint32_t i = 0; i < cal.now->n; i++) cal.now->ev[i].title[CAL_TITLE] = 0, cal.now->ev[i].place[CAL_PLACE] = 0;
    for (uint32_t i = 0; i < cal.now->n; i++) if (cal.now->ev[i].rems > CAL_REMS) cal.now->ev[i].rems = 0;
}

const char *cal_report(void)
{
    static char t[64];
    static const char *const pages[] = {"month", "day", "event"};
    int y, m, d, n = snprintf(t, sizeof t, "%s:%d:%04d%02d", cal.page ? pages[cal.pg] : "off", count(), cal.y, cal.m);
    if (cal.page && cal.pg != P_MONTH) civil(cal.day, &y, &m, &d), n += snprintf(t + n, sizeof t - n, ":%d", d);
    if (cal.page && cal.pg == P_EVENT) snprintf(t + n, sizeof t - n, ":%d", cal.pick);
    return t;
}

/* ---------- the pages ---------- */

static lv_obj_t *plain(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y), lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE);
    return o;
}

static void time_text(const ev_t *e, int64_t day, char *s, size_t n) /* "14:00 – 15:30"; "..." where it goes on past the day */
{
    if (e->color & ALLDAY) { snprintf(s, n, "%s", th_label(tr(TX_CAL_ALL_DAY))); return; }
    uint32_t d0 = (uint32_t)(day * DAY), d1 = d0 + DAY;
    char a[8] = "...", b[8] = "...";
    if (e->start >= d0) snprintf(a, sizeof a, "%02u:%02u", (unsigned)(e->start / 3600 % 24), (unsigned)(e->start / 60 % 60));
    if (e->end <= d1) snprintf(b, sizeof b, "%02u:%02u", (unsigned)(e->end / 3600 % 24), (unsigned)(e->end / 60 % 60));
    if (e->end <= e->start) snprintf(s, n, "%s", a);
    else snprintf(s, n, "%s - %s", a, b);
}

static void open_day_async(void *p);
static void open_event_async(void *p);

static void grid_tap(lv_event_t *e)
{
    if (!shell_tapped()) return;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    int col = (p.x - a.x1) / CELL_W, row = (p.y - a.y1) / cal.cell_h;
    int64_t first = days_of(cal.y, cal.m, 1), day = first - weekday(first) + row * 7 + col;
    if (col < 0 || col > 6 || row < 0) return;
    int y, m, d;
    civil(day, &y, &m, &d);
    if (m != cal.m) return; /* the empty cells round the month */
    lv_async_call(open_day_async, (void *)(intptr_t)day);
}

static void month_paint(lv_obj_t *pg)
{
    char s[48];
    snprintf(s, sizeof s, "%s %d", tr((tx_t)(TX_MONTH1 + cal.m - 1)), cal.y);
    th_text_at(pg, th->small, th->text, th_label(s), -1, 44);
    for (int c = 0; c < 7; c++) {
        lv_obj_t *l = th_text_at(pg, th->tiny, th->dim, th_label(tr((tx_t)(TX_DAY1 + c))), 0, 80);
        lv_obj_set_width(l, CELL_W);
        lv_obj_set_x(l, GRID_X + c * CELL_W);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    int64_t first = days_of(cal.y, cal.m, 1), now = today();
    int lead = weekday(first), days = month_days(cal.y, cal.m), rows = (lead + days + 6) / 7, ch = cal.cell_h = GRID_H / rows;
    bool known = alarm_clock_known();
    lv_obj_t *grid = plain(pg, GRID_X, GRID_Y, 7 * CELL_W, GRID_H);
    lv_obj_add_flag(grid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(grid, grid_tap, LV_EVENT_SHORT_CLICKED, NULL);
    for (int d = 1; d <= days; d++) {
        int64_t day = first + d - 1;
        int k = lead + d - 1, x = k % 7 * CELL_W, y = k / 7 * ch + (ch - 48) / 2; /* 48: the number's circle and the dot */
        bool is_today = known && day == now;
        if (is_today) th_box(grid, x + CELL_W / 2 - 19, y, 38, 38, LV_RADIUS_CIRCLE, th->accent);
        snprintf(s, sizeof s, "%d", d);
        lv_obj_t *l = th_text_at(grid, th->mid, is_today ? th->bg : known && day < now ? th->dim : th->text, s, x, y + 19 - lv_font_get_line_height(th->mid) / 2);
        lv_obj_set_width(l, CELL_W);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        int first_ev;
        if (on_day(day, &first_ev, 1))
            th_box(grid, x + CELL_W / 2 - 3, y + 40, 7, 7, LV_RADIUS_CIRCLE, cal.now->ev[first_ev].color & 0xFFFFFF);
    }
}

static void row_tap(lv_event_t *e) { if (shell_tapped()) lv_async_call(open_event_async, lv_obj_get_user_data(lv_event_get_current_target(e))); }

static void day_paint(lv_obj_t *pg)
{
    char s[CAL_TITLE + 32];
    lv_obj_t *list = lv_obj_create(pg);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, SCR, SCR);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    date_text(cal.day, s, sizeof s);
    lv_obj_t *h = th_text_at(list, th->small, th->text, th_label(s), -1, 44);
    lv_obj_set_width(h, 320);
    lv_label_set_long_mode(h, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 44);
    int64_t now = today();
    const char *when = !alarm_clock_known() ? "" : cal.day == now ? tr(TX_TODAY) : cal.day == now + 1 ? tr(TX_TOMORROW) : "";
    if (*when) th_text_at(list, th->tiny, th->accent, th_label(when), -1, 72);
    int n = on_day(cal.day, idx, CAL_MAX), y = 108;
    if (!n) {
        lv_obj_t *l = th_text_at(list, th->small, th->dim, th_label(tr(covered(cal.day) ? TX_CAL_FREE : TX_CAL_NOT_SENT)), -1, 200);
        lv_obj_set_width(l, 340);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 200);
        return;
    }
    lv_obj_t *rows[CAL_ROWS];
    if (n > CAL_ROWS) n = CAL_ROWS;
    for (int k = 0; k < n; k++) {
        const ev_t *e = &cal.now->ev[idx[k]];
        lv_obj_t *b = rows[k] = th_box(list, (SCR - ROW_W) / 2, y, ROW_W, 64, 14, th->panel);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_user_data(b, (void *)(intptr_t)k);
        lv_obj_add_event_cb(b, row_tap, LV_EVENT_SHORT_CLICKED, NULL);
        th_box(b, 14, 12, 5, 40, 2, e->color & 0xFFFFFF);
        time_text(e, cal.day, s, sizeof s);
        th_text_at(b, th->tiny, th->dim, s, 32, 6);
        lv_obj_t *t = th_text_at(b, th->small, th->text, e->title, 32, 32);
        lv_obj_set_width(t, ROW_W - 48);
        lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    }
    lv_obj_update_layout(list); /* how tall each name came out */
    for (int k = 0; k < n; k++) {
        lv_obj_t *t = lv_obj_get_child(rows[k], 2);
        int line = lv_font_get_line_height(th->small), gap = lv_obj_get_style_text_line_space(t, 0);
        int most = ROW_LINES * line + (ROW_LINES - 1) * gap, h = lv_obj_get_height(t);
        if (h > most) h = most, lv_label_set_long_mode(t, LV_LABEL_LONG_DOT), lv_obj_set_height(t, h);
        h = 64 + h - line;
        lv_obj_set_y(rows[k], y), lv_obj_set_height(rows[k], h);
        lv_obj_set_height(lv_obj_get_child(rows[k], 0), h - 24);
        y += h + 8;
    }
    plain(list, 0, y, SCR, 90); /* the last row can come up past the round edge */
}

static void event_paint(lv_obj_t *pg)
{
    int n = on_day(cal.day, idx, CAL_MAX);
    if (cal.pick < 0 || cal.pick >= n) { cal.pg = P_DAY; day_paint(pg); return; }
    const ev_t *e = &cal.now->ev[idx[cal.pick]];
    char s[CAL_TITLE + 32];
    lv_obj_t *col = lv_obj_create(pg);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, SCR, SCR);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(col, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(col, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(col, 70, 0);
    lv_obj_set_style_pad_bottom(col, 90, 0);
    lv_obj_set_style_pad_row(col, 14, 0);
    date_text(cal.day, s, sizeof s);
    th_text(col, th->tiny, th->dim, th_label(s));
    lv_obj_t *bar = plain(col, 0, 0, 48, 6);
    lv_obj_set_style_radius(bar, 3, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(e->color & 0xFFFFFF), 0);
    time_text(e, cal.day, s, sizeof s);
    th_text(col, e->color & ALLDAY ? th->small : th->body, th->text, s);
    lv_obj_t *t = th_text(col, th->mid, th->text, e->title);
    lv_obj_set_width(t, 350);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    if (*e->place) {
        lv_obj_t *p = th_text(col, th->small, th->dim, e->place);
        lv_obj_set_width(p, 350);
        lv_label_set_long_mode(p, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(p, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (n > 1) { /* which one of the day's: flick sideways */
        snprintf(s, sizeof s, "%d / %d", cal.pick + 1, n);
        th_text(col, th->tiny, th->dim, s);
    }
}

static void paint(void)
{
    if (!cal.page) return;
    lv_obj_clean(cal.page);
    if (!count() && !(cal.now && cal.now->to) && phone_missing(cal.page, NEED_APP, ICON_CAL, "cal")) return;
    if (cal.pg == P_MONTH) month_paint(cal.page);
    else if (cal.pg == P_DAY) day_paint(cal.page);
    else event_paint(cal.page);
}

static void turn(lv_dir_t way) { paint(), th_slide(cal.page, way); } /* another page: deeper comes up, back comes down */

static void show_month_of(int64_t day)
{
    int d;
    civil(day, &cal.y, &cal.m, &d);
}

static void open_day_async(void *p)
{
    if (!cal.page) return;
    int64_t to = (int64_t)(intptr_t)p;
    lv_dir_t way = cal.pg == P_MONTH || to == cal.day ? (cal.pg == P_EVENT ? LV_DIR_BOTTOM : LV_DIR_TOP) : to > cal.day ? LV_DIR_LEFT : LV_DIR_RIGHT;
    cal.day = to, cal.pg = P_DAY, cal.pick = -1;
    show_month_of(cal.day);
    turn(way);
}

static void open_event_async(void *p)
{
    if (!cal.page) return;
    cal.pick = (int)(intptr_t)p, cal.pg = P_EVENT;
    turn(LV_DIR_TOP);
}

void cal_open(lv_obj_t *scr)
{
    ready();
    cal.scr = scr;
    cal.page = lv_obj_create(scr);
    lv_obj_remove_style_all(cal.page);
    lv_obj_set_size(cal.page, SCR, SCR);
    lv_obj_remove_flag(cal.page, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(cal.page, LV_OBJ_FLAG_GESTURE_BUBBLE);
    cal.day = today(), cal.pg = P_MONTH, cal.pick = -1, cal.direct = false;
    show_month_of(cal.day);
    paint();
}

void cal_close(void) { cal.page = cal.scr = NULL; }

bool cal_button(int id) /* top: today's day; bottom: back a page (from the month: out) */
{
    if (!cal.page) return false;
    if (id == BIB_BTN_PWR) {
        if (alarm_clock_known() && !(cal.pg == P_DAY && cal.day == today())) open_day_async((void *)(intptr_t)today());
        return true;
    }
    if (cal.pg == P_MONTH || (cal.pg == P_EVENT && cal.direct)) return false; /* out: to the menu, or to his face where it came from */
    cal.pg = cal.pg == P_EVENT ? P_DAY : P_MONTH, cal.pick = -1;
    turn(LV_DIR_BOTTOM);
    return true;
}

bool cal_gesture(int dir)
{
    if (dir == LV_DIR_BOTTOM) return cal_button(BIB_BTN_BOOT); /* a pull down: a page back, as the button */
    if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return false;
    lv_indev_wait_release(lv_indev_active());
    int step = dir == LV_DIR_LEFT ? 1 : -1;
    if (cal.pg == P_MONTH) {
        cal.m += step;
        if (cal.m > 12) cal.m = 1, cal.y++;
        if (cal.m < 1) cal.m = 12, cal.y--;
    } else if (cal.pg == P_DAY) {
        cal.day += step;
        show_month_of(cal.day);
    } else {
        int n = on_day(cal.day, idx, CAL_MAX);
        if (cal.pick + step < 0 || cal.pick + step >= n) return true;
        cal.pick += step;
    }
    turn((lv_dir_t)dir);
    return true;
}

/* ---------- the foot of Bib's face: the next event within the hour, or the one under way ---------- */

static void remind(void);
static void open_event(const uint32_t *k);

static void foot_tap(lv_event_t *e) { (void)e; open_event(cal.seen); }

static void foot_tick(lv_timer_t *t)
{
    (void)t;
    remind();
    char s[sizeof cal.foot_s] = "", when[32] = "", title[CAL_TITLE + 4] = "";
    uint32_t color = 0;
    if (alarm_clock_known() && count()) {
        int64_t now = shell_local_time();
        const ev_t *soon = NULL, *on = NULL;
        for (int i = 0; i < count(); i++) {
            const ev_t *e = &cal.now->ev[i];
            if (e->color & ALLDAY || e->end <= now || (int64_t)e->start - SOON_S > now) continue;
            if (e->start > now) { if (!soon) soon = e; } /* sorted: the first is the soonest */
            else if (e->end > now) on = e;               /* the latest begun */
        }
        const ev_t *e = soon ? soon : on;
        if (e) {
            int letters = 0, k = 0; /* the title line fits the round edge: 18 letters */
            while (e->title[k] && letters < 18) letters += ((unsigned char)e->title[k++] & 0xC0) != 0x80;
            while (((unsigned char)e->title[k] & 0xC0) == 0x80) k++;
            memcpy(title, e->title, (size_t)k);
            strcpy(title + k, e->title[k] ? "..." : "");
            if (soon) snprintf(when, sizeof when, tr(TX_IN_MIN), (int)((e->start - now + 59) / 60));
            else snprintf(when, sizeof when, "%s", tr(TX_CAL_NOW));
            snprintf(s, sizeof s, "%s: %s", when, title);
            color = e->color & 0xFFFFFF;
            cal.seen[0] = e->start, cal.seen[1] = e->end, cal.seen[2] = e->color;
        }
    }
    bool hidden = lv_obj_has_flag(cal.foot, LV_OBJ_FLAG_HIDDEN);
    if (!*s) {
        if (!hidden) lv_obj_add_flag(cal.foot, LV_OBJ_FLAG_HIDDEN);
        cal.foot_s[0] = 0;
        return;
    }
    if (strcmp(s, cal.foot_s)) strcpy(cal.foot_s, s), th_set_text(cal.text, th_label(title)), th_set_text(cal.when, th_label(when));
    lv_obj_set_style_bg_color(cal.dot, lv_color_hex(color), 0);
    int y = *apps_timer_foot() ? -58 : -28; /* over a timer at work */
    if (lv_obj_get_y_aligned(cal.foot) != y) lv_obj_align(cal.foot, LV_ALIGN_BOTTOM_MID, 0, y);
    if (hidden) lv_obj_remove_flag(cal.foot, LV_OBJ_FLAG_HIDDEN);
}

/* ---------- an event's reminders: a card over whatever is on screen, one after another ---------- */

#define LATE_S 300 /* a reminder waiting longer than this (a call, an alarm, a jump of the clock) is let go */

static void open_event(const uint32_t *k) /* an event's page, found by its start, end and colour */
{
    for (int i = 0; i < count(); i++) {
        const ev_t *e = &cal.now->ev[i];
        if (e->start != k[0] || e->end != k[1] || e->color != k[2]) continue;
        bool was = cal.page != NULL;
        if (!was) shell_open_from_face("cal");
        if (!cal.page) return;
        cal.direct = !was;
        cal.day = e->start / DAY, cal.pg = P_DAY, cal.pick = -1;
        show_month_of(cal.day);
        int n = on_day(cal.day, idx, CAL_MAX);
        for (int k = 0; k < n; k++)
            if (idx[k] == i) cal.pg = P_EVENT, cal.pick = k;
        paint();
        return;
    }
}

static void card_open(void) { open_event(cal.card); } /* the card tapped */

static void remind(void)
{
    if (!alarm_clock_known()) { cal.rem_at = 0; return; }
    int64_t now = shell_local_time();
    if (!cal.rem_at || now - cal.rem_at > LATE_S || cal.rem_at - now > LATE_S) cal.rem_at = now, cal.rem_i = CAL_MAX;
    if (now < cal.rem_at) return; /* the phone put the clock back a little: nothing twice */
    int64_t at = 0;
    int which = -1;
    for (int i = 0; i < count(); i++)
        for (uint32_t k = 0; k < cal.now->ev[i].rems; k++) {
            int64_t r = cal.now->ev[i].start - (int64_t)cal.now->ev[i].rem[k] * 60;
            if (r > now || r < cal.rem_at || (r == cal.rem_at && i <= cal.rem_i)) continue;
            if (which < 0 || r < at) at = r, which = i;
        }
    if (which < 0) { cal.rem_at = now, cal.rem_i = CAL_MAX; return; }
    if (phone_where() || !strncmp(alarm_report(), "ring", 4)) return; /* a call, another card, an alarm: after it */
    cal.rem_at = at, cal.rem_i = which;
    const ev_t *e = &cal.now->ev[which];
    char s[64], day[40] = "";
    int64_t d = e->start / DAY - today();
    int y, m, dd, left = (int)(((int64_t)e->start - now + 59) / 60);
    if (d == 0 || d == 1) snprintf(day, sizeof day, "%s", tr(d ? TX_TOMORROW : TX_TODAY));
    else if (d > 1 && d < 7) snprintf(day, sizeof day, "%s", tr((tx_t)(TX_WDAY1 + weekday(e->start / DAY))));
    else civil(e->start / DAY, &y, &m, &dd), snprintf(day, sizeof day, "%d %s", dd, tr((tx_t)(TX_MONTHG1 + m - 1)));
    if (e->color & ALLDAY) snprintf(s, sizeof s, "%s", day);
    else if (left <= 0) snprintf(s, sizeof s, "%s", tr(TX_CAL_NOW));
    else if (left <= 60) snprintf(s, sizeof s, tr(TX_IN_MIN), left);
    else snprintf(s, sizeof s, "%s, %d:%02d", day, (int)(e->start % DAY / 3600), (int)(e->start % 3600 / 60));
    cal.card[0] = e->start, cal.card[1] = e->end, cal.card[2] = e->color;
    phone_card(tr(TX_APP_CAL), e->title, s, card_open);
}

void cal_foot_create(lv_obj_t *scr)
{
    cal.foot = lv_obj_create(scr); /* two lines: the dot and the title, then how long */
    lv_obj_remove_style_all(cal.foot);
    lv_obj_set_size(cal.foot, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cal.foot, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cal.foot, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(cal.foot, 0, 0);
    lv_obj_align(cal.foot, LV_ALIGN_BOTTOM_MID, 0, -28);
    lv_obj_remove_flag(cal.foot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(cal.foot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE); /* a tap: the event */
    lv_obj_set_ext_click_area(cal.foot, 10);
    lv_obj_add_event_cb(cal.foot, foot_tap, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_flag(cal.foot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *row = lv_obj_create(cal.foot);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
    cal.dot = lv_obj_create(row);
    lv_obj_remove_style_all(cal.dot);
    lv_obj_set_size(cal.dot, 10, 10);
    lv_obj_set_style_radius(cal.dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(cal.dot, LV_OPA_COVER, 0);
    lv_obj_remove_flag(cal.dot, LV_OBJ_FLAG_CLICKABLE);
    cal.text = th_text(row, th->tiny, th->text, "");
    cal.when = th_text(cal.foot, th->tiny, th->dim, "");
    lv_timer_create(foot_tick, 1000, NULL);
}

const char *cal_foot(void) { return cal.foot && !lv_obj_has_flag(cal.foot, LV_OBJ_FLAG_HIDDEN) ? cal.foot_s : ""; }

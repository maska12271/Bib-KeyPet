/* «Будильник»: see alarm.h. A watch looks at the clock once a second; a ringing alarm lies over everything on the top
   layer (the shell hides the pocket lock and Bib's face under it) and is worked by a timer every 30 ms. Touches on it
   only leave a note (r.act) that the timer acts on: nothing is deleted inside its own event. */
#include "alarm.h"
#include "bib.h"
#include "imu.h"
#include "maze.h"
#include "moods.h"
#include "phone.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define SCR 466
#define KNOWN 1700000000  /* a local clock past this is a real one */
#define LATE_S 300        /* due longer ago than this (the clock came late): not rung */
#define SNOOZE_S 300
#define SNOOZES 3
#define RAMP_S 30.0f
#define STOP_HOLD_MS 10000 /* the bottom button held this long stops any alarm */
#define SHOW_MS 4000       /* "good morning" or "gave up", then gone */
#define OVERSLEPT_S 120.0f /* switched off this long after its first ring (or snoozed): Bib is groggy */
#define IDLE_MS 1000
#define RING_MS 30
#define MZ_SIDE 308
#define MZ_IMG (MZ_SIDE + 12)
#define MZ_PUSH 1100
#define PIC 150 /* Bib's surprised face over a button alarm */

static const char *const hows[ALARM_HOWS] = {"button", "maze", "sum"};
static const float vol_gain[5] = {0.15f, 0.35f, 0.7f, 1.3f, 2.2f};
static const int maze_n[3] = {5, 7, 9};

static alarm_t al[ALARM_MAX], inc[ALARM_MAX]; /* the set, and one coming in from the phone */
static int al_n, inc_n;
static void (*save_cb)(const void *, size_t);
static void (*changed_cb)(void);
static bool clock_real = true;

enum { R_IDLE, R_RING, R_SNOOZE, R_DONE, R_GAVE_UP, R_STOPPED };
enum { ACT_NONE, ACT_OFF, ACT_SNOOZE, ACT_PICK };

static struct {
    lv_timer_t *timer;
    int64_t checked; /* local seconds: alarms due up to here have been looked at */
    int state, id;   /* R_*; the ringing one's place (-1: a try) */
    alarm_t a;       /* what rings (or sleeps on) */
    uint32_t start, first, hold, shown; /* lv ticks: it began (first: before any snooze), the bottom key went down, the message went up */
    bool holding, testing;
    int64_t snooze_at;
    int snoozes, act, pick;
    float took;
    lv_obj_t *o, *clock, *hint, *ask, *tally, *slot[4], *ball;
    int answer, right, got, need; /* sums */
    maze_t m;
    imu_lean_t lean;
    uint32_t last;
} r = {.id = -1};
#define TIMER -2 /* r.id: the timer rings, not an alarm */
static void (*timer_over)(int how);
static struct { alarm_t a; int id, snoozes; int64_t at; uint32_t first; } slept; /* an alarm snoozed while the timer rings (at: 0 none) */
static lv_draw_buf_t *pic, *walls; /* kept once made (PSRAM) */

static struct {
    lv_obj_t *scr, *next, *hr, *mn, *day[7], *how;
    int edit; /* -1: the list; else the one edited (al_n: a new one) */
    alarm_t e, was; /* was: as it came into the editor */
    lv_obj_t *warn; /* the bottom key with changes: said once, the next press drops them */
} pg = {.edit = -1};

static int cl(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void cut(char *to, size_t size, const char *from) /* whole letters only, nothing the fonts cannot draw */
{
    size_t k = strlen(from);
    if (k >= size) {
        k = size - 1;
        while (k && ((unsigned char)from[k] & 0xC0) == 0x80) k--;
    }
    memcpy(to, from, k), to[k] = 0;
    phone_drawable_only(to);
}

static void tidy(alarm_t *a)
{
    a->on = *(uint8_t *)&a->on != 0; /* a kept byte may be anything */
    a->ramp = *(uint8_t *)&a->ramp != 0;
    a->hour = (uint8_t)(a->hour % 24), a->min = (uint8_t)(a->min % 60), a->days &= 0x7F;
    a->vol = (uint8_t)cl(a->vol, 1, 5), a->limit = (uint8_t)cl(a->limit, 1, 30), a->level = (uint8_t)cl(a->level, 0, 2);
    if (a->tune >= VOICE_TUNES) a->tune = 0;
    if (a->how >= ALARM_HOWS) a->how = ALARM_BUTTON;
    a->name[sizeof a->name - 1] = 0;
}

static void keep(void)
{
    static const char none[1];
    if (save_cb) save_cb(al_n ? (const void *)al : none, (size_t)al_n * sizeof al[0]);
}

static void changed_here(void) /* on Bib: kept, and the phone told */
{
    keep();
    r.checked = shell_local_time();
    if (changed_cb) changed_cb();
}

/* ---------- the clock ---------- */
static int weekday(int64_t t) { return (int)((t / 86400 + 3) % 7); } /* 1970-01-01 was a Thursday; Monday is 0 */
static bool on_day(const alarm_t *a, int64_t t) { return !a->days || (a->days >> weekday(t) & 1); }

static int64_t due_at(const alarm_t *a, int64_t now, int dir) /* dir < 0: the last time at or before now; > 0: the next after */
{
    int64_t t = now / 86400 * 86400 + a->hour * 3600 + a->min * 60;
    for (int k = 0; k < 9; k++, t += dir * 86400)
        if ((dir < 0 ? t <= now : t > now) && on_day(a, t)) return t;
    return -1;
}

static float gain(float t)
{
    float g = vol_gain[r.a.vol - 1];
    if (r.a.ramp) g *= fminf(1, 0.1f + 0.9f * t / RAMP_S);
    if (t > 60) g *= 1 + 0.5f * (t - 60) / 60; /* unsolved: louder every minute */
    return fminf(g, 3);
}

/* ---------- ringing ---------- */
static void page_refresh(void);

static void close_overlay(void)
{
    if (!r.o) return;
    lv_obj_delete(r.o);
    r.o = r.clock = r.hint = r.ask = r.tally = r.ball = NULL;
    memset(r.slot, 0, sizeof r.slot);
    r.shown = 0;
    lv_timer_set_period(r.timer, IDLE_MS);
    shell_alarm(false);
    if (r.state == R_DONE && !r.testing && (r.snoozes || lv_tick_elaps(r.first) > OVERSLEPT_S * 1000 + SHOW_MS)) bib_overslept();
    else if (r.state == R_DONE) bib_react(BIB_HAPPY, 3, "good morning");
    else if (r.state == R_GAVE_UP) bib_react(BIB_HURT, 6, "alarm gave up");
    else if (r.state == R_STOPPED) bib_react(BIB_SKEPTICAL, 3, "alarm stopped");
    else if (r.state == R_SNOOZE) bib_react(BIB_SLEEPY, 3, "snooze");
    page_refresh();
}

static void timer_end(int how)
{
    voice_alarm(-1);
    voice_stop();
    r.state = R_IDLE, r.id = -1, r.holding = false;
    close_overlay();
    if (slept.at) r.a = slept.a, r.id = slept.id, r.snoozes = slept.snoozes, r.first = slept.first, r.snooze_at = slept.at, r.state = R_SNOOZE;
    slept.at = 0;
    timer_over(how);
}

static void finish(int how) /* R_SNOOZE, R_DONE, R_GAVE_UP, R_STOPPED */
{
    if (r.id == TIMER) { timer_end(how == R_SNOOZE ? TIMER_MORE : how == R_GAVE_UP ? TIMER_MISSED : TIMER_OFF); return; }
    r.took = lv_tick_elaps(r.start) / 1000.0f;
    r.state = how;
    r.holding = false;
    voice_alarm(-1);
    voice_stop();
    if (how == R_SNOOZE) {
        r.snoozes++;
        r.snooze_at = shell_local_time() + SNOOZE_S;
        close_overlay();
        return;
    }
    lv_obj_clean(r.o);
    r.clock = r.hint = r.ask = r.tally = r.ball = NULL;
    memset(r.slot, 0, sizeof r.slot);
    char s[48];
    if (how == R_DONE) {
        th_text_at(r.o, th->title, th->text, tr(TX_GOOD_MORNING), -1, 180);
        snprintf(s, sizeof s, tr(TX_UP_IN), (int)r.took / 60, (int)r.took % 60);
    } else if (how == R_GAVE_UP) {
        th_text_at(r.o, th->title, th->text, tr(TX_NOT_UP), -1, 180);
        snprintf(s, sizeof s, tr(TX_I_CALLED), r.a.limit);
    } else {
        th_text_at(r.o, th->title, th->text, tr(TX_STOPPED), -1, 180);
        snprintf(s, sizeof s, "%s", tr(TX_BY_BUTTON));
    }
    th_text_at(r.o, th->small, th->dim, s, -1, 244);
    r.shown = lv_tick_get();
}

static void nothing(lv_event_t *e) { (void)e; } /* th_button's own callback: the act comes with tapped's */
static void tapped(lv_event_t *e)
{
    r.act = (int)(intptr_t)lv_event_get_user_data(e);
    if (r.act >= ACT_PICK) r.pick = r.act - ACT_PICK, r.act = ACT_PICK;
}

static void deal(void) /* a new sum, the right answer in a random one of four places */
{
    int a, b, c = 0;
    char q[32];
    if (r.a.level == 0) a = (int)lv_rand(11, 49), b = (int)lv_rand(11, 49), r.answer = a + b, snprintf(q, sizeof q, "%d + %d", a, b);
    else {
        a = (int)lv_rand(3, 9), b = (int)lv_rand(4, 12);
        if (r.a.level == 2) c = (int)lv_rand(5, 40);
        r.answer = a * b + c;
        if (c) snprintf(q, sizeof q, "%d x %d + %d", a, b, c);
        else snprintf(q, sizeof q, "%d x %d", a, b);
    }
    th_set_text(r.ask, th_label(q));
    int v[4], near[5] = {1, 2, 10, a, b}; /* wrong ones close to it: off by one, by ten, by a factor */
    r.right = (int)lv_rand(0, 3);
    v[0] = v[1] = v[2] = v[3] = 0;
    v[r.right] = r.answer;
    for (int i = 0; i < 4; i++)
        for (int tries = 0; !v[i]; tries++) {
            int x = tries < 40 ? r.answer + near[lv_rand(0, 4)] * (lv_rand(0, 1) ? 1 : -1) : r.answer + 7 * (i + 1);
            bool dup = x <= 0;
            for (int j = 0; j < 4 && !dup; j++) dup = v[j] == x;
            if (!dup) v[i] = x;
        }
    for (int i = 0; i < 4; i++) {
        char t[12];
        snprintf(t, sizeof t, "%d", v[i]);
        th_set_text(lv_obj_get_child(r.slot[i], 0), t);
    }
    snprintf(q, sizeof q, "%d / %d", r.got, r.need);
    th_set_text(r.tally, q);
}

static void maze_place(lv_obj_t *o, float x, float y)
{
    lv_obj_set_pos(o, (int32_t)lroundf((SCR - MZ_SIDE) / 2 + x) - lv_obj_get_width(o) / 2,
                   (int32_t)lroundf((SCR - MZ_SIDE) / 2 + y) - lv_obj_get_height(o) / 2);
}

static void build(void)
{
    lv_obj_t *o = r.o = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, SCR, SCR);
    lv_obj_set_style_bg_color(o, lv_color_hex(th->bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE); /* nothing under it answers */
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    bool timer = r.id == TIMER;
    const char *name = timer ? tr(TX_TIME_UP) : r.a.name[0] ? r.a.name : tr(TX_ALARM);
    if (r.a.how == ALARM_BUTTON) {
        if (!pic) {
            lv_color_format_t cf = lv_display_get_color_format(NULL) == LV_COLOR_FORMAT_RGB565_SWAPPED
                                       ? LV_COLOR_FORMAT_RGB565_SWAPPED : LV_COLOR_FORMAT_RGB565;
            pic = lv_draw_buf_create(PIC, PIC, cf, 0);
            if (pic) bib_portrait(BIB_SURPRISED, (uint16_t *)pic->data, PIC);
        }
        if (pic) {
            lv_obj_t *im = lv_image_create(o);
            lv_image_set_src(im, pic);
            lv_obj_set_pos(im, (SCR - PIC) / 2, 22);
        }
        r.clock = th_text_at(o, th->digits, th->text, "", -1, 170);
        th_text_at(o, th->small, th->dim, name, -1, 282);
        bool more = r.snoozes < SNOOZES;
        if (more) lv_obj_add_event_cb(th_button_at(o, 97, 330, 130, tr(timer ? TX_PLUS_MIN : TX_SNOOZE5), false, nothing), tapped, LV_EVENT_CLICKED, (void *)ACT_SNOOZE);
        lv_obj_t *off = th_button_at(o, more ? 239 : 168, 330, 130, tr(TX_ALARM_OFF), true, nothing);
        lv_obj_add_event_cb(off, tapped, LV_EVENT_CLICKED, (void *)ACT_OFF);
        r.hint = th_text_at(o, th->tiny, th->dim, "", -1, 392);
    } else if (r.a.how == ALARM_MAZE) {
        if (!walls) walls = lv_draw_buf_create(MZ_IMG, MZ_IMG, LV_COLOR_FORMAT_A8, 0);
        maze_new(&r.m, maze_n[r.a.level], MZ_SIDE, lv_rand(1, 0x7FFFFFFF));
        if (walls) {
            maze_paint(&r.m, walls->data, (int)walls->header.stride, MZ_IMG, (MZ_IMG - MZ_SIDE) / 2.0f);
            lv_obj_t *im = lv_image_create(o);
            lv_image_set_src(im, walls);
            lv_obj_set_pos(im, (SCR - MZ_IMG) / 2, (SCR - MZ_IMG) / 2);
            lv_obj_set_style_image_recolor(im, lv_color_hex(th->text), 0);
            lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
        }
        int g = (int)(r.m.c * 0.44f), d = (int)(r.m.r * 2);
        lv_obj_t *goal = th_box(o, 0, 0, g, g, LV_RADIUS_CIRCLE, th->accent);
        maze_place(goal, (r.m.n - 0.5f) * r.m.c, (r.m.n - 0.5f) * r.m.c);
        r.ball = th_box(o, 0, 0, d, d, LV_RADIUS_CIRCLE, th->text);
        maze_place(r.ball, r.m.x, r.m.y);
        r.clock = th_text_at(o, th->small, th->text, "", -1, 30);
        r.hint = th_text_at(o, th->tiny, th->dim, tr(TX_TILT_TO_DOT), -1, 404);
        r.last = lv_tick_get();
    } else {
        r.need = r.a.level + 1;
        r.clock = th_text_at(o, th->small, th->dim, "", -1, 52);
        r.ask = th_text_at(o, th->title, th->text, "", -1, 112);
        r.tally = th_text_at(o, th->small, th->dim, "", -1, 174);
        for (int i = 0; i < 4; i++) {
            r.slot[i] = th_button_at(o, i % 2 ? 239 : 87, i / 2 ? 290 : 228, 140, "", false, nothing);
            lv_obj_add_event_cb(r.slot[i], tapped, LV_EVENT_CLICKED, (void *)(intptr_t)(ACT_PICK + i));
            lv_obj_set_style_text_font(lv_obj_get_child(r.slot[i], 0), th->body, 0);
        }
        r.hint = th_text_at(o, th->tiny, th->dim, "", -1, 356);
        deal();
    }
}

static void ring(int id, const alarm_t *a, bool again)
{
    close_overlay(); /* a message still up */
    r.a = *a, r.id = id, r.state = R_RING, r.start = lv_tick_get(), r.holding = false, r.testing = false;
    r.snooze_at = 0, r.act = ACT_NONE, r.got = 0, r.lean = (imu_lean_t){0};
    if (!again) r.snoozes = 0, r.first = r.start;
    if (id >= 0 && !a->days && al[id].on) al[id].on = false, changed_here(); /* once: done with */
    voice_alarm(gain(0));
    voice_tune(r.a.tune);
    bib_wake();
    shell_alarm(true);
    build();
    lv_timer_set_period(r.timer, RING_MS);
}

bool alarm_timer(int minutes, bool night, void (*over)(int how))
{
    if (r.state == R_RING) return false;
    slept.at = 0;
    if (r.state == R_SNOOZE) slept.a = r.a, slept.id = r.id, slept.snoozes = r.snoozes, slept.first = r.first, slept.at = r.snooze_at;
    timer_over = over;
    alarm_t a = {.on = true, .min = (uint8_t)minutes, .days = 127, .vol = night ? 2 : 3, .tune = 2, .how = ALARM_BUTTON, .ramp = night, .limit = TIMER_LIMIT};
    ring(TIMER, &a, false);
    return true;
}

static void picked(int k)
{
    if (k == r.right) {
        if (++r.got >= r.need) { finish(R_DONE); return; }
    } else r.got = 0; /* in a row */
    deal();
}

static void ringing(void)
{
    float t = lv_tick_elaps(r.start) / 1000.0f;
    int act = r.act;
    r.act = ACT_NONE;
    if (act == ACT_OFF) { finish(R_DONE); return; }
    if (act == ACT_SNOOZE && r.snoozes < SNOOZES) { finish(R_SNOOZE); return; }
    if (act == ACT_PICK) {
        picked(r.pick);
        if (r.state != R_RING) return;
    }
    if (r.holding && lv_tick_elaps(r.hold) >= STOP_HOLD_MS) { finish(R_STOPPED); return; }
    if (t >= r.a.limit * 60) { finish(R_GAVE_UP); return; }
    voice_alarm(gain(t));
    if (!voice_busy()) voice_tune(r.a.tune);
    bib_wake(); /* lit, even face down or locked */
    if (r.a.how == ALARM_MAZE) {
        float dt = fminf(lv_tick_elaps(r.last) / 1000.0f, 0.05f); /* never more than half a cell a step: maze_test */
        r.last = lv_tick_get();
        maze_step(&r.m, r.lean.x * MZ_PUSH, r.lean.y * MZ_PUSH, dt);
        maze_place(r.ball, r.m.x, r.m.y);
        if (maze_done(&r.m)) { finish(R_DONE); return; }
    }
    int64_t now = shell_local_time();
    char s[64];
    if (r.id == TIMER) snprintf(s, sizeof s, "%02d:00", r.a.min); /* how long it was */
    else snprintf(s, sizeof s, "%02d:%02d", (int)(now / 3600 % 24), (int)(now / 60 % 60));
    if (r.a.how != ALARM_BUTTON && r.a.name[0]) snprintf(s + 5, sizeof s - 5, " · %s", r.a.name);
    th_set_text(r.clock, r.a.how == ALARM_BUTTON ? s : th_label(s));
    if (r.holding) snprintf(s, sizeof s, tr(TX_HOLD_MORE), (int)((STOP_HOLD_MS - lv_tick_elaps(r.hold) + 999) / 1000));
    else if (r.a.how == ALARM_SUM) snprintf(s, sizeof s, tr(TX_IN_A_ROW), r.need);
    else if (r.a.how == ALARM_MAZE) snprintf(s, sizeof s, "%s", tr(TX_TILT_TO_DOT));
    else snprintf(s, sizeof s, "%s", r.id != TIMER && r.snoozes < SNOOZES ? tr(TX_BOTTOM_SNOOZE) : "");
    th_set_text(r.hint, th_label(s));
}

static void test(int tune, int vol)
{
    if (r.state == R_RING) return;
    if (tune < 0) {
        voice_stop(), voice_alarm(-1), r.testing = false;
        return;
    }
    voice_alarm(vol_gain[cl(vol, 1, 5) - 1]);
    voice_tune(tune);
    r.testing = true;
}

static void tick(lv_timer_t *t)
{
    (void)t;
    if (r.shown && lv_tick_elaps(r.shown) >= SHOW_MS) close_overlay();
    if (r.testing && !voice_busy()) r.testing = false, voice_alarm(-1);
    if (r.state == R_RING) { ringing(); return; }
    int64_t now = shell_local_time();
    if (now < KNOWN || !clock_real) { page_refresh(); return; }
    if (!r.checked || now < r.checked) r.checked = now; /* the first real time, or the clock went back */
    if (r.state == R_SNOOZE && now >= r.snooze_at) { r.checked = now; ring(r.id, &r.a, true); return; }
    for (int i = 0; i < al_n; i++) {
        int64_t at = al[i].on ? due_at(&al[i], now, -1) : -1;
        if (at > r.checked && now - at <= LATE_S) {
            r.checked = now;
            ring(i, &al[i], false);
            return;
        }
    }
    r.checked = now;
    page_refresh();
}

/* ---------- the wire ---------- */
void alarm_command(const char *s, void (*out)(const char *))
{
    int v[9], k = -1;
    if (!strcmp(s, "begin")) inc_n = 0;
    else if (sscanf(s, "add %d %d %d %d %d %d %d %d %d%n", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &k) == 9) {
        if (inc_n >= ALARM_MAX) return;
        alarm_t *a = &inc[inc_n++];
        memset(a, 0, sizeof *a);
        a->on = v[0] != 0, a->hour = (uint8_t)cl(v[1] / 100, 0, 23), a->min = (uint8_t)cl(v[1] % 100, 0, 59);
        a->days = (uint8_t)cl(v[2], 0, 127), a->vol = (uint8_t)cl(v[3], 1, 5), a->tune = (uint8_t)cl(v[4], 0, VOICE_TUNES - 1);
        a->how = (uint8_t)cl(v[5], 0, ALARM_HOWS - 1), a->level = (uint8_t)cl(v[6], 0, 2), a->ramp = v[7] != 0;
        a->limit = (uint8_t)cl(v[8], 1, 30);
        const char *name = k > 0 ? s + k : "";
        while (*name == ' ') name++;
        cut(a->name, sizeof a->name, name);
    } else if (!strcmp(s, "end")) {
        memcpy(al, inc, sizeof al);
        al_n = inc_n;
        keep();
        r.checked = shell_local_time();
        if (pg.scr && pg.edit < 0) page_refresh();
    } else if (!strcmp(s, "list")) {
        char line[96];
        for (int i = 0; out && i < al_n; i++) {
            const alarm_t *a = &al[i];
            int n = snprintf(line, sizeof line, "@M %d %d %d %d %d %d %d %d %d", a->on, a->hour * 100 + a->min, a->days, a->vol,
                             a->tune, a->how, a->level, a->ramp, a->limit);
            if (a->name[0]) snprintf(line + n, sizeof line - n, " %s", a->name);
            out(line);
        }
        if (out) out("@M end");
    } else if (sscanf(s, "test %d %d", &v[0], &v[1]) == 2) test(v[0], v[1]);
    else if ((k = sscanf(s, "now %d %d %d", &v[0], &v[1], &v[2])) >= 2) {
        int64_t now = shell_local_time();
        alarm_t a = {.on = true, .hour = (uint8_t)(now / 3600 % 24), .min = (uint8_t)(now / 60 % 60), .vol = 3, .ramp = true,
                     .how = (uint8_t)cl(v[0], 0, ALARM_HOWS - 1), .level = (uint8_t)cl(v[1], 0, 2),
                     .limit = (uint8_t)(k == 3 ? cl(v[2], 1, 30) : 10)};
        ring(-1, &a, false);
    }
}

void alarm_on_save(void (*save)(const void *, size_t)) { save_cb = save; }
void alarm_on_change(void (*changed)(void)) { changed_cb = changed; }
void alarm_restore(const void *data, size_t size)
{
    al_n = (int)(size / sizeof al[0]);
    if (al_n > ALARM_MAX) al_n = ALARM_MAX;
    memcpy(al, data, (size_t)al_n * sizeof al[0]);
    for (int i = 0; i < al_n; i++) tidy(&al[i]);
}

/* ---------- the shell ---------- */
void alarm_init(void) { r.timer = lv_timer_create(tick, IDLE_MS, NULL); }
void alarm_clock(bool real) { clock_real = real; }
bool alarm_clock_known(void) { return clock_real && shell_local_time() >= KNOWN; }

bool alarm_button(int id)
{
    if (r.shown) { close_overlay(); return true; } /* the message: any key takes it away */
    if (r.state != R_RING) return false;
    if (id == BIB_BTN_BOOT) {
        if (!r.holding) r.holding = true, r.hold = lv_tick_get();
        if (r.a.how == ALARM_BUTTON && r.snoozes < SNOOZES) finish(R_SNOOZE);
    } else if (r.a.how == ALARM_BUTTON) finish(R_DONE);
    return true;
}

void alarm_button_up(int id)
{
    if (id == BIB_BTN_BOOT) r.holding = false;
}

void alarm_imu(float ax, float ay, float dt)
{
    if (r.state != R_RING || r.a.how != ALARM_MAZE) return;
    imu_lean(&r.lean, ax, ay, dt);
}

const char *alarm_report(void)
{
    static char s[48];
    int secs = (int)(lv_tick_elaps(r.start) / 1000);
    switch (r.state) {
    case R_RING:
        if (r.a.how == ALARM_SUM) snprintf(s, sizeof s, "ring:sum:%d:%d:%d/%d", secs, r.right, r.got, r.need);
        else snprintf(s, sizeof s, "ring:%s:%d", r.id == TIMER ? "timer" : hows[r.a.how], secs);
        return s;
    case R_SNOOZE: return "snooze";
    case R_DONE: snprintf(s, sizeof s, "done:%d", (int)r.took); return s;
    case R_GAVE_UP: return "gave_up";
    case R_STOPPED: return "stopped";
    default: return pg.scr && pg.edit >= 0 ? "edit" : "idle"; /* "edit": the editor is open */
    }
}

void alarm_counts(int *on, int *all)
{
    *on = 0, *all = al_n;
    for (int i = 0; i < al_n; i++) *on += al[i].on;
}

/* ---------- the page: the list, a tap on a row edits it, a tap on its switch switches it ---------- */
#define ROW_W 330
#define ROW_H 72

/* the week's days, the ones it rings on lit (a label's recolour marks); "once" for a once alarm */
static void days_text(const alarm_t *a, char *s, size_t n)
{
    int k = 0;
    s[0] = 0;
    if (!a->days) { snprintf(s, n, "%s", tr(TX_ONCE)); return; }
    for (int i = 0; i < 7 && k < (int)n; i++)
        k += snprintf(s + k, n - k, "%s#%06x %s#", i ? " " : "", (unsigned)(a->days >> i & 1 ? th->accent : th->dim), tr((tx_t)(TX_DAY1 + i)));
}

static int64_t next_on(int64_t now) /* the first of the switched-on ones after now, -1: none */
{
    int64_t best = -1;
    for (int i = 0; i < al_n; i++) {
        int64_t t = al[i].on ? due_at(&al[i], now, 1) : -1;
        if (t > 0 && (best < 0 || t < best)) best = t;
    }
    return best;
}

int64_t alarm_next(void)
{
    int64_t now = shell_local_time();
    if (now < KNOWN || !clock_real) return -1;
    int64_t t = next_on(now);
    return r.state == R_SNOOZE && (t < 0 || r.snooze_at < t) ? r.snooze_at : t;
}

static void next_text(char *s, size_t n)
{
    int64_t now = shell_local_time(), best;
    if (r.state == R_SNOOZE) {
        snprintf(s, n, tr(TX_SNOOZED_TILL), (int)(r.snooze_at / 3600 % 24), (int)(r.snooze_at / 60 % 60));
        return;
    }
    if (now < KNOWN || !clock_real) { snprintf(s, n, "%s", tr(TX_NO_CLOCK)); return; }
    best = next_on(now);
    if (best < 0) { snprintf(s, n, "%s", tr(al_n ? TX_ALL_OFF : TX_NONE_YET)); return; }
    int m = (int)((best - now + 59) / 60);
    if (m >= 60) snprintf(s, n, tr(TX_IN_H_MIN), m / 60, m % 60);
    else snprintf(s, n, tr(TX_IN_MIN), m);
}

/* a row's children: 0 the time, 1 the days, 2 the switch's touch area (its track, the track's knob), 3 the way's icon */
static void switch_paint(lv_obj_t *row, bool on)
{
    lv_obj_t *time = lv_obj_get_child(row, 0), *track = lv_obj_get_child(lv_obj_get_child(row, 2), 0);
    th_set_color(time, on ? th->text : th->dim);
    lv_obj_set_style_bg_color(track, lv_color_hex(on ? th->accent : th->faint), 0);
    lv_obj_set_x(lv_obj_get_child(track, 0), on ? 26 : 2);
}

/* the way it is switched off, small, out of plain boxes: a push button, a maze, a sum */
static void how_icon(lv_obj_t *row, int how, int x, int y)
{
    lv_obj_t *o = lv_obj_create(row);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y), lv_obj_set_size(o, 24, 24);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    if (how == ALARM_SUM) {
        lv_obj_t *t = th_text_at(o, th->tiny, th->dim, "+=", 0, 0);
        lv_obj_align(t, LV_ALIGN_CENTER, 0, 0);
        return;
    }
    lv_obj_t *f = th_box(o, 2, 2, 20, 20, how == ALARM_MAZE ? 3 : 7, th->panel);
    lv_obj_set_style_border_width(f, 2, 0);
    lv_obj_set_style_border_color(f, lv_color_hex(th->dim), 0);
    if (how == ALARM_BUTTON) th_box(o, 8, 8, 8, 8, LV_RADIUS_CIRCLE, th->dim);
    else th_box(o, 9, 2, 2, 13, 0, th->dim), th_box(o, 14, 9, 2, 13, 0, th->dim), /* walls; a way in and out: */
         th_box(o, 4, 2, 4, 2, 0, th->panel), th_box(o, 17, 20, 4, 2, 0, th->panel);
}

static void edit_async(void *p);
static void row_tap(lv_event_t *e) { if (shell_tapped()) lv_async_call(edit_async, lv_obj_get_user_data(lv_event_get_current_target(e))); }

static void knob_exec(void *o, int32_t v) { lv_obj_set_x(o, v); }

static void switch_tap(lv_event_t *e)
{
    if (!shell_tapped()) return;
    lv_obj_t *row = lv_obj_get_parent(lv_event_get_current_target(e));
    int i = (int)(intptr_t)lv_obj_get_user_data(row);
    if (i >= al_n) return;
    al[i].on = !al[i].on;
    switch_paint(row, al[i].on);
    th_move(lv_obj_get_child(lv_obj_get_child(lv_obj_get_child(row, 2), 0), 0), knob_exec, al[i].on ? 2 : 26, al[i].on ? 26 : 2, 140);
    changed_here();
    char s[64];
    next_text(s, sizeof s);
    if (pg.next) th_set_text(pg.next, th_label(s));
}

static void edit_paint(void);
static void edit_async(void *p)
{
    int i = (int)(intptr_t)p;
    if (!pg.scr) return;
    pg.edit = i < al_n ? i : al_n;
    if (pg.edit < al_n) pg.e = al[pg.edit];
    else pg.e = (alarm_t){.on = true, .hour = 7, .vol = 3, .ramp = true, .limit = 10, .level = 1};
    pg.was = pg.e;
    edit_paint();
}
static void add_tap(lv_event_t *e) { (void)e; if (shell_tapped()) lv_async_call(edit_async, (void *)(intptr_t)ALARM_MAX); }

static void list_paint(void)
{
    lv_obj_clean(pg.scr);
    shell_handle();
    pg.edit = -1;
    lv_obj_t *list = lv_obj_create(pg.scr);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, SCR, SCR);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    th_text_at(list, th->small, th->text, tr(TX_ALARM), -1, 40);
    pg.next = th_text_at(list, th->tiny, th->dim, "", -1, 74);
    int y = 114;
    for (int i = 0; i < al_n; i++, y += ROW_H) {
        const alarm_t *a = &al[i];
        lv_obj_t *b = th_box(list, (SCR - ROW_W) / 2, y, ROW_W, ROW_H - 8, 14, th->panel);
        th_press(b), lv_obj_add_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, row_tap, LV_EVENT_SHORT_CLICKED, NULL);
        char s[64];
        snprintf(s, sizeof s, "%02d:%02d", a->hour, a->min);
        th_text_at(b, th->body, th->text, s, 20, 4);
        char w[112];
        days_text(a, w, sizeof w);
        lv_obj_t *d = th_text_at(b, th->tiny, th->dim, w, 20, 36);
        lv_label_set_recolor(d, true);
        lv_obj_set_width(d, ROW_W - 150);
        lv_label_set_long_mode(d, LV_LABEL_LONG_DOT);
        lv_obj_t *hit = lv_obj_create(b); /* the switch takes a finger-wide area round it */
        lv_obj_remove_style_all(hit);
        lv_obj_set_pos(hit, ROW_W - 96, 0), lv_obj_set_size(hit, 96, ROW_H - 8);
        lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_remove_flag(hit, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(hit, switch_tap, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t *track = th_box(hit, 22, (ROW_H - 8) / 2 - 14, 52, 28, LV_RADIUS_CIRCLE, th->faint);
        th_box(track, 2, 2, 24, 24, LV_RADIUS_CIRCLE, th->bg);
        how_icon(b, a->how, ROW_W - 130, (ROW_H - 8) / 2 - 12);
        switch_paint(b, a->on);
    }
    if (al_n < ALARM_MAX) th_button_at(list, (SCR - 200) / 2, y + 6, 200, tr(TX_NEW), false, add_tap), y += 56;
    if (y > SCR - 60) th_box(list, 0, y + 120, 1, 1, 0, th->bg); /* room to bring the last row up */
    char s[64];
    next_text(s, sizeof s);
    th_set_text(pg.next, th_label(s));
}

static void page_refresh(void)
{
    if (!pg.scr || pg.edit >= 0) return;
    char s[64];
    next_text(s, sizeof s);
    if (pg.next) th_set_text(pg.next, th_label(s));
}

/* ---------- the editor: the time on two wheels, the days, the way to switch it off ---------- */
static lv_obj_t *wheel(lv_obj_t *p, int count, int sel, int x)
{
    static char opts[2][60 * 3];
    char *o = opts[count == 60];
    o[0] = 0;
    for (int i = 0, k = 0; i < count; i++) k += snprintf(o + k, sizeof opts[0] - k, i ? "\n%02d" : "%02d", i);
    lv_obj_t *w = lv_roller_create(p);
    lv_roller_set_options(w, o, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_visible_row_count(w, 3);
    lv_obj_set_width(w, 110);
    lv_obj_set_pos(w, x, 50);
    lv_obj_set_style_text_font(w, th->title, 0);
    lv_obj_set_style_text_color(w, lv_color_hex(th->faint), 0);
    lv_obj_set_style_text_align(w, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_opa(w, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(w, 0, 0);
    lv_obj_set_style_bg_opa(w, LV_OPA_TRANSP, LV_PART_SELECTED);
    lv_obj_set_style_text_color(w, lv_color_hex(th->text), LV_PART_SELECTED);
    lv_obj_set_style_text_font(w, th->title, LV_PART_SELECTED);
    lv_roller_set_selected(w, (uint32_t)sel, LV_ANIM_OFF);
    return w;
}

static void day_paint(int i)
{
    bool on = pg.e.days >> i & 1;
    lv_obj_set_style_bg_color(pg.day[i], lv_color_hex(on ? th->accent : th->bg), 0);
    lv_obj_set_style_border_color(pg.day[i], lv_color_hex(on ? th->accent : th->faint), 0);
    th_set_color(lv_obj_get_child(pg.day[i], 0), on ? th->bg : th->text);
}

static void day_tap(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    pg.e.days ^= (uint8_t)(1 << i);
    day_paint(i);
}

static void how_tap(lv_event_t *e)
{
    (void)e;
    pg.e.how = (uint8_t)((pg.e.how + 1) % ALARM_HOWS);
    th_set_text(lv_obj_get_child(pg.how, 0), th_label(tr((tx_t)(TX_HOW_BUTTON + pg.e.how))));
}

static void edit_save(void)
{
    pg.e.hour = (uint8_t)lv_roller_get_selected(pg.hr), pg.e.min = (uint8_t)lv_roller_get_selected(pg.mn), pg.e.on = true;
    if (pg.edit < al_n) al[pg.edit] = pg.e;
    else if (al_n < ALARM_MAX) al[al_n++] = pg.e;
    changed_here();
    list_paint();
}

static void edit_delete(void)
{
    if (pg.edit < al_n) {
        memmove(&al[pg.edit], &al[pg.edit + 1], (size_t)(al_n - pg.edit - 1) * sizeof al[0]);
        al_n--;
        changed_here();
    }
    list_paint();
}

static bool edit_changed(void)
{
    return lv_roller_get_selected(pg.hr) != pg.was.hour || lv_roller_get_selected(pg.mn) != pg.was.min || pg.e.days != pg.was.days || pg.e.how != pg.was.how;
}

static void save_async(void *p) { (void)p; if (pg.scr && pg.edit >= 0) edit_save(); }
static void delete_async(void *p) { (void)p; if (pg.scr && pg.edit >= 0) edit_delete(); }
static void save_tap(lv_event_t *e) { (void)e; lv_async_call(save_async, NULL); }
static void delete_tap(lv_event_t *e) { (void)e; lv_async_call(delete_async, NULL); }

static void edit_paint(void)
{
    lv_obj_clean(pg.scr);
    pg.next = pg.warn = NULL;
    if (pg.e.name[0]) th_text_at(pg.scr, th->tiny, th->dim, pg.e.name, -1, 22);
    pg.hr = wheel(pg.scr, 24, pg.e.hour, SCR / 2 - 122);
    pg.mn = wheel(pg.scr, 60, pg.e.min, SCR / 2 + 12);
    th_text_at(pg.scr, th->title, th->text, ":", -1, 104);
    for (int i = 0; i < 7; i++) {
        lv_obj_t *c = pg.day[i] = th_box(pg.scr, 75 + i * 46, 232, 40, 40, LV_RADIUS_CIRCLE, th->bg);
        lv_obj_set_style_border_width(c, 2, 0);
        th_press(c);
        lv_obj_set_ext_click_area(c, 3); /* they stand 46 apart */
        lv_obj_add_event_cb(c, day_tap, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_center(th_text(c, th->small, th->text, tr((tx_t)(TX_DAY1 + i))));
        day_paint(i);
    }
    pg.how = th_button_at(pg.scr, (SCR - 270) / 2, 292, 270, tr((tx_t)(TX_HOW_BUTTON + pg.e.how)), false, how_tap);
    bool old = pg.edit < al_n;
    if (old) th_button_at(pg.scr, 97, 352, 130, tr(TX_DELETE), false, delete_tap);
    th_button_at(pg.scr, old ? 239 : 168, 352, 130, tr(TX_DONE), true, save_tap);
}

void alarm_open(lv_obj_t *scr)
{
    pg.scr = scr;
    list_paint();
}

void alarm_close(void) { pg.scr = pg.next = NULL, pg.edit = -1; }

/* the editor has no pull back: its wheels are right under the finger there, and a slip would lose the changes */
bool alarm_gesture(int dir) { return dir == LV_DIR_BOTTOM && pg.edit >= 0; }

bool alarm_page_button(int id) /* top: a new one (in the editor: done); bottom in the editor: back to the list */
{
    if (!pg.scr) return false;
    if (pg.edit >= 0) {
        if (id == BIB_BTN_PWR) edit_save();
        else if (!pg.warn && edit_changed()) pg.warn = th_text_at(pg.scr, th->tiny, th->accent, th_label(tr(TX_UNSAVED)), -1, 402), voice_say(VOICE_TICK);
        else list_paint();
        return true;
    }
    if (id != BIB_BTN_PWR) return false;
    if (al_n < ALARM_MAX) edit_async((void *)(intptr_t)ALARM_MAX);
    return true;
}

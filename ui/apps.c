/* The menu's apps. Each one builds its screen in open() and cleans its timers in close().
   Colours and fonts are theme.h's. */
#include "doodle.h"
#include "imu.h"
#include "maze.h"
#include "mic.h"
#include "phone.h"
#include "bib.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include "weather.h"
#include "todo.h"
#include "qr.h"
#include "gallery.h"
#include "friend.h"
#include "games.h"
#include "day.h"
#include "ask.h"
#include "alarm.h"
#include "cal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SCR 466

static lv_obj_t *dot(lv_obj_t *parent, int x, int y, int size, uint32_t color)
{
    return th_box(parent, x - size / 2, y - size / 2, size, size, LV_RADIUS_CIRCLE, color);
}

static void recolor(lv_obj_t *o, uint32_t color) /* only a change is redrawn */
{
    if (lv_color_to_u32(lv_obj_get_style_bg_color(o, 0)) != lv_color_to_u32(lv_color_hex(color))) lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
}

/* How a page is worked when nothing on it says so (tilting, shaking, a tap anywhere): a line that fades after a few
   seconds. y < 0: in the middle, on a plate, over what is there. */
static lv_obj_t *how_to(lv_obj_t *scr, const char *text, int y)
{
    lv_obj_t *l = th_text(scr, y < 0 ? th->small : th->tiny, y < 0 ? th->text : th->dim, th_label(text));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(l, 4, 0);
    if (y < 0) {
        lv_obj_set_style_bg_color(l, lv_color_hex(th->panel), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_90, 0);
        lv_obj_set_style_pad_all(l, 16, 0);
        lv_obj_set_style_radius(l, 22, 0);
        lv_obj_center(l);
    } else lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_fade_out(l, 600, 3500);
    return l;
}

/* what the settings panel needs from the device: apps_settings_host() in shell.h */
static int own_bright = 80;
static int own_brightness(void) { return own_bright; }
static void own_set_brightness(int pct) { own_bright = pct; }
static void no_save(void) {}
static void no_force(int pct) { (void)pct; }
static struct { int (*bright)(void); void (*set_bright)(int); void (*save)(void); void (*force)(int); } host = {own_brightness, own_set_brightness, no_save, no_force};

static int bright_forced = -2; /* what the panel was last told to show over the owner's own (-1: nothing; -2: not told yet) */

static const char *app_version = "";
void apps_version(const char *version) { app_version = version; }

void apps_settings_host(int (*brightness)(void), void (*set_brightness)(int pct), void (*save)(void), void (*force)(int pct))
{
    host.bright = brightness, host.set_bright = set_brightness, host.save = save, host.force = force;
    bright_forced = -2; /* tell the new host */
}

static struct tm local_now(void)
{
    time_t now = (time_t)shell_local_time();
    struct tm tm;
    gmtime_r(&now, &tm);
    return tm;
}


/* ================= night: the screen dims, sounds and notification pop-ups stop ================= */
/* Switched by hand (the moon on the settings panel, the app) and, if the owner wants, by a schedule: at its start hour it
   comes on, at its end it goes off, by the local clock (the phone's). Between those a hand may switch it either way; the
   next start or end of the schedule wins again. Notifications are still kept in their list. Dragging the brightness
   slider at night undoes the dimming until it goes off. The torch holds the panel at full whatever the hour. */

#define NIGHT_PCT 25 /* the night's brightness, unless the owner picks another */
static struct { bool sched, now, dim_off, was_in, primed; int from, to, pct; } night = {false, false, false, false, false, 23, 7, NIGHT_PCT};
static bool torch_lit, find_lit;

static bool night_dim(void) { return night.now && !night.dim_off && host.bright() > night.pct; }

static int bright_target(void) { return torch_lit || find_lit ? 100 : night_dim() ? night.pct : -1; } /* -1: the owner's own */

static void bright_apply(void) /* the torch's full, the night's dim, or the owner's own */
{
    int f = bright_target();
    if (f != bright_forced) bright_forced = f, host.force(f);
}

void apps_find_light(bool on) { find_lit = on; bright_apply(); }

static void bright_glide(int from); /* the settings panel's: the screen and its bar together */
static void qs_night_shown(void);

/* the schedule says night: false while the clock is not set yet */
static bool night_in(void)
{
    if (!night.sched || night.from == night.to || shell_local_time() < 1700000000) return false;
    struct tm tm = local_now();
    int h = tm.tm_hour;
    return night.from < night.to ? h >= night.from && h < night.to : h >= night.from || h < night.to;
}

static int night_level(void) { int f = bright_target(); return f >= 0 ? f : host.bright(); } /* what the screen shows */

static void night_turn(bool on)
{
    if (on == night.now) return;
    int was = night_level();
    night.now = on, night.dim_off = false, voice_mute(on), phone_hush(on);
    bright_glide(was);
    qs_night_shown();
}

static void night_check(lv_timer_t *t) /* each second: the schedule's start and end */
{
    (void)t;
    bool in = night_in(), known = shell_local_time() >= 1700000000;
    if (known && !night.primed) { /* the first time the clock is known: the schedule says how it is (a hand's choice from
                                     before a restart counts only without one) */
        night.primed = true, night.was_in = in;
        if (night.sched) night_turn(in);
    } else if (known && in != night.was_in) night.was_in = in, night_turn(in);
    bright_apply();
}

void apps_night(bool sched, int from, int to) /* the schedule; changed, it says at once whether it is night */
{
    from = from < 0 ? 0 : from > 23 ? 23 : from, to = to < 0 ? 0 : to > 23 ? 23 : to;
    if (sched == night.sched && from == night.from && to == night.to) return;
    night.sched = sched, night.from = from, night.to = to;
    night.was_in = night_in();
    if (night.primed) night_turn(night.was_in);
}
void apps_night_set(bool on) /* by hand, till the schedule's next start or end */
{
    if (shell_local_time() >= 1700000000) night.primed = true, night.was_in = night_in(); /* a hand's now, not a restart's: the
                                                                                             schedule waits for its next edge */
    night_turn(on);
}
void apps_night_level(int pct)
{
    pct = pct < 5 ? 5 : pct > 100 ? 100 : pct;
    if (pct == night.pct) return;
    int was = night_level();
    night.pct = pct;
    bright_glide(was);
}
int apps_night_pct(void) { return night.pct; }
bool apps_night_on(void) { return night.sched; }
int apps_night_from(void) { return night.from; }
int apps_night_to(void) { return night.to; }
bool apps_night_now(void) { return night.now; }

/* ================= clock ================= */

static struct {
    lv_obj_t *window, *hands[3];
    lv_point_precise_t pts[3][2], ticks[60][2];
    lv_timer_t *timer;
    int sec, day; /* the second and the day shown */
} ck;


static void clock_tick(lv_timer_t *t)
{
    (void)t;
    struct tm tm = local_now();
    if (tm.tm_sec == ck.sec) return; /* polled four times a second, so the second hand is on time; redrawn once */
    ck.sec = tm.tm_sec;
    float ang[3] = {(tm.tm_hour % 12 + tm.tm_min / 60.0f) * 30, (tm.tm_min + tm.tm_sec / 60.0f) * 6, tm.tm_sec * 6.0f};
    const float len[3] = {112, 168, 186}, tail[3] = {16, 20, 36};
    for (int i = 0; i < 3; i++) {
        float a = ang[i] * 3.14159f / 180, sx = sinf(a), cy = -cosf(a);
        ck.pts[i][0] = (lv_point_precise_t){SCR / 2 - sx * tail[i], SCR / 2 - cy * tail[i]};
        ck.pts[i][1] = (lv_point_precise_t){SCR / 2 + sx * len[i], SCR / 2 + cy * len[i]};
        lv_line_set_points(ck.hands[i], ck.pts[i], 2);
    }
    if (tm.tm_yday == ck.day) return;
    ck.day = tm.tm_yday; /* the weekday and the date, once the phone has told them */
    char s[64];
    snprintf(s, sizeof s, tr(TX_CAL_DATE), tr((tx_t)(TX_WD1 + (tm.tm_wday + 6) % 7)), tm.tm_mday, tr((tx_t)(TX_MONTHG1 + tm.tm_mon)));
    lv_label_set_text(ck.window, th_label(s));
    lv_obj_set_flag(ck.window, LV_OBJ_FLAG_HIDDEN, !alarm_clock_known());
}


static void clock_open(lv_obj_t *scr)
{
    for (int i = 0; i < 60; i++) {
        float a = i * 6 * 3.14159f / 180, r0 = i % 5 ? 202 : 186;
        ck.ticks[i][0] = (lv_point_precise_t){SCR / 2 + sinf(a) * r0, SCR / 2 - cosf(a) * r0};
        ck.ticks[i][1] = (lv_point_precise_t){SCR / 2 + sinf(a) * 214, SCR / 2 - cosf(a) * 214};
        lv_obj_t *l = lv_line_create(scr);
        lv_line_set_points(l, ck.ticks[i], 2);
        lv_obj_set_style_line_width(l, i % 5 ? 2 : 4, 0);
        lv_obj_set_style_line_color(l, lv_color_hex(i % 15 == 0 ? th->accent : i % 5 ? th->faint : th->text), 0);
    }
    static const char *const nums[4] = {"12", "3", "6", "9"};
    for (int i = 0; i < 4; i++) {
        float a = i * 90 * 3.14159f / 180;
        lv_obj_t *n = th_text(scr, th->body, th->text, nums[i]);
        lv_obj_align(n, LV_ALIGN_CENTER, (int)(sinf(a) * 156), (int)(-cosf(a) * 156));
    }
    ck.window = th_text(scr, th->small, th->dim, "");
    lv_obj_set_style_border_width(ck.window, 2, 0);
    lv_obj_set_style_border_color(ck.window, lv_color_hex(th->faint), 0);
    lv_obj_set_style_radius(ck.window, th->radius, 0);
    lv_obj_set_style_pad_hor(ck.window, 12, 0);
    lv_obj_set_style_pad_ver(ck.window, 4, 0);
    lv_obj_align(ck.window, LV_ALIGN_CENTER, 0, 78);
    const int width[3] = {10, 6, 3};
    const uint32_t color[3] = {th->text, th->text, th->accent};
    for (int i = 0; i < 3; i++) {
        ck.hands[i] = lv_line_create(scr);
        lv_obj_set_style_line_width(ck.hands[i], width[i], 0);
        lv_obj_set_style_line_rounded(ck.hands[i], true, 0);
        lv_obj_set_style_line_color(ck.hands[i], lv_color_hex(color[i]), 0);
    }
    dot(scr, SCR / 2, SCR / 2, 18, th->accent);
    ck.sec = ck.day = -1;
    clock_tick(NULL);
    ck.timer = lv_timer_create(clock_tick, 250, NULL);
}


static void clock_close(void) { lv_timer_delete(ck.timer); }

/* ================= timer: drag the arc to set minutes, it keeps running when you leave ================= */

static struct {
    int minutes;
    bool running, open;
    bool more;   /* this run is the minute more asked for when it rang */
    bool missed; /* it rang and nobody came: 00:00 at the foot of Bib's face till the timer is opened or started */
    uint32_t end_tick, left_ms; /* left_ms when paused */
    lv_obj_t *arc, *time, *start, *quick;
    lv_timer_t *ui;
} tm_ = {.minutes = 5};

static uint32_t timer_left(void)
{
    if (!tm_.running) return tm_.left_ms;
    int32_t left = (int32_t)(tm_.end_tick - lv_tick_get());
    return left > 0 ? (uint32_t)left : 0;
}

static void timer_ui(lv_timer_t *t)
{
    (void)t;
    if (!tm_.open) return;
    uint32_t left = timer_left();
    bool fresh = !tm_.running && left == (uint32_t)tm_.minutes * 60000;
    char txt[16];
    lv_snprintf(txt, sizeof txt, "%02u:%02u", (unsigned)(left / 60000), (unsigned)((left / 1000) % 60));
    th_set_text(tm_.time, txt); /* polled five times a second, redrawn when it changes */
    th_set_text(lv_obj_get_child(tm_.start, 0), tm_.running ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    if (!fresh) lv_arc_set_value(tm_.arc, (int32_t)((left + 59999) / 60000));
    lv_obj_set_state(tm_.arc, LV_STATE_DISABLED, !fresh); /* the knob only sets a fresh timer */
    if (lv_obj_has_flag(tm_.quick, LV_OBJ_FLAG_HIDDEN) == fresh) lv_obj_set_flag(tm_.quick, LV_OBJ_FLAG_HIDDEN, !fresh);
}

/* A timer at work (running, or paused part way) shows at the foot of Bib's face: a ring that empties, and the time left.
   Made once on his screen; orange while it runs, grey while paused; gone when it rings or is reset. */
static struct { lv_obj_t *box, *ring, *text; bool ran; } tf;

static void timer_foot_tap(lv_event_t *e) { (void)e; shell_open_from_face("timer"); }

static void timer_foot_create(lv_obj_t *scr)
{
    tf.box = lv_obj_create(scr);
    lv_obj_remove_style_all(tf.box);
    lv_obj_set_size(tf.box, 96, 24);
    lv_obj_align(tf.box, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_remove_flag(tf.box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(tf.box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE); /* a tap: the timer */
    lv_obj_set_ext_click_area(tf.box, 14);
    lv_obj_add_event_cb(tf.box, timer_foot_tap, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_flag(tf.box, LV_OBJ_FLAG_HIDDEN);
    tf.ring = lv_arc_create(tf.box);
    lv_obj_set_size(tf.ring, 16, 16);
    lv_obj_set_pos(tf.ring, 0, 4);
    lv_arc_set_range(tf.ring, 0, 100);
    lv_arc_set_bg_angles(tf.ring, 0, 360);
    lv_arc_set_rotation(tf.ring, 270);
    lv_obj_set_style_pad_all(tf.ring, 0, LV_PART_MAIN);
    lv_obj_set_style_arc_width(tf.ring, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(tf.ring, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(tf.ring, lv_color_hex(th->faint), LV_PART_MAIN);
    lv_obj_set_style_arc_color(tf.ring, lv_color_hex(th->accent), LV_PART_INDICATOR);
    lv_obj_set_style_opa(tf.ring, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_remove_flag(tf.ring, LV_OBJ_FLAG_CLICKABLE);
    tf.ran = true;
    tf.text = th_text(tf.box, th->tiny, th->dim, "");
    lv_obj_set_pos(tf.text, 26, 0);
}

static void timer_foot(void)
{
    uint32_t total = (uint32_t)(tm_.more ? 1 : tm_.minutes) * 60000, left = tm_.missed ? 0 : timer_left();
    bool show = tm_.missed || tm_.running || (left && left < total), hidden = lv_obj_has_flag(tf.box, LV_OBJ_FLAG_HIDDEN);
    if (!show) {
        if (!hidden) lv_obj_add_flag(tf.box, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char s[16];
    lv_snprintf(s, sizeof s, "%02u:%02u", (unsigned)(left / 60000), (unsigned)((left / 1000) % 60)); /* as the timer shows it */
    th_set_text(tf.text, s);
    int v = total ? (int)((uint64_t)left * 100 / total) : 0;
    if (lv_arc_get_value(tf.ring) != v) lv_arc_set_value(tf.ring, v);
    if (tf.ran != tm_.running)
        tf.ran = tm_.running, lv_obj_set_style_arc_color(tf.ring, lv_color_hex(tm_.running ? th->accent : th->dim), LV_PART_INDICATOR);
    if (hidden) lv_obj_remove_flag(tf.box, LV_OBJ_FLAG_HIDDEN);
}

const char *apps_timer_foot(void) { return tf.box && !lv_obj_has_flag(tf.box, LV_OBJ_FLAG_HIDDEN) ? lv_label_get_text(tf.text) : ""; }

static void timer_over(int how) /* the ring is done with */
{
    if (how == TIMER_MORE) tm_.left_ms = 60000, tm_.end_tick = lv_tick_get() + 60000, tm_.running = tm_.more = true;
    else if (how == TIMER_MISSED) tm_.missed = true, bib_react(BIB_HURT, 4, "timer missed");
    else bib_react(BIB_HAPPY, 2, "timer off");
    timer_ui(NULL);
}

static void timer_watch(lv_timer_t *t) /* runs always: rings even when the app is closed */
{
    (void)t;
    /* over whatever page is open, till it is stopped: with his voice off, the volume at 0 and at night too */
    if (tm_.running && timer_left() == 0 && alarm_timer(tm_.more ? 1 : tm_.minutes, night.now, timer_over))
        tm_.running = tm_.more = false, tm_.left_ms = (uint32_t)tm_.minutes * 60000, timer_ui(NULL);
    timer_foot();
}

static void timer_set(lv_event_t *e)
{
    (void)e;
    tm_.minutes = lv_arc_get_value(tm_.arc);
    tm_.left_ms = (uint32_t)tm_.minutes * 60000;
    timer_ui(NULL);
}

static void timer_start(lv_event_t *e)
{
    (void)e;
    if (tm_.running) tm_.left_ms = timer_left(), tm_.running = false;
    else tm_.end_tick = lv_tick_get() + tm_.left_ms, tm_.running = true, tm_.missed = false;
    timer_ui(NULL);
}

static void timer_quick(lv_event_t *e) /* one tap: set and off it goes */
{
    if (!shell_tapped()) return;
    tm_.minutes = (int)(intptr_t)lv_event_get_user_data(e);
    tm_.left_ms = (uint32_t)tm_.minutes * 60000;
    timer_start(NULL);
}

static void timer_reset(lv_event_t *e)
{
    (void)e;
    tm_.running = tm_.more = false;
    tm_.left_ms = (uint32_t)tm_.minutes * 60000;
    if (tm_.arc) lv_arc_set_value(tm_.arc, tm_.minutes);
    timer_ui(NULL);
}

/* Turning the knob round the rim is setting the time, never a flick that leaves (down the right side it looked like a
   pull-down): while the finger that holds the ring is still out on it, flicks are the knob's. A pull that starts at the
   top and heads into the middle still goes back. */
static bool timer_gesture(int dir)
{
    (void)dir;
    if (!tm_.arc || !lv_obj_has_state(tm_.arc, LV_STATE_PRESSED)) return false;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    return hypotf(p.x - SCR / 2.0f, p.y - SCR / 2.0f) > 165; /* the ring runs at ~193 px */
}

/* top: start and pause; bottom: reset a used timer, or leave a fresh one */
static bool timer_button(int id)
{
    bool fresh = !tm_.running && timer_left() == (uint32_t)tm_.minutes * 60000;
    if (id == BIB_BTN_PWR) timer_start(NULL);
    else if (!fresh) timer_reset(NULL);
    else return false;
    return true;
}

static void timer_open(lv_obj_t *scr)
{
    if (!tm_.running && !tm_.left_ms) tm_.left_ms = (uint32_t)tm_.minutes * 60000;
    tm_.open = true, tm_.missed = false;
    tm_.arc = lv_arc_create(scr);
    lv_obj_set_size(tm_.arc, 400, 400);
    lv_obj_center(tm_.arc);
    lv_arc_set_range(tm_.arc, 1, 60);
    lv_arc_set_value(tm_.arc, tm_.minutes);
    lv_arc_set_bg_angles(tm_.arc, 135, 45);
    lv_obj_set_style_arc_width(tm_.arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(tm_.arc, 14, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(tm_.arc, th->radius != 0, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(tm_.arc, th->radius != 0, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(tm_.arc, lv_color_hex(th->faint), LV_PART_MAIN);
    lv_obj_set_style_arc_color(tm_.arc, lv_color_hex(th->accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(tm_.arc, lv_color_hex(th->text), LV_PART_KNOB);
    lv_obj_set_style_radius(tm_.arc, th->radius, LV_PART_KNOB);
    lv_obj_set_style_pad_all(tm_.arc, 6, LV_PART_KNOB);
    lv_obj_add_event_cb(tm_.arc, timer_set, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(tm_.arc, LV_OBJ_FLAG_ADV_HITTEST); /* only the ring itself is the knob's: the middle belongs to the page */
    tm_.time = th_text(scr, th->digits, th->text, "");
    lv_obj_align(tm_.time, LV_ALIGN_CENTER, 0, -14);
    tm_.quick = lv_obj_create(scr); /* the usual ones, while nothing is counted */
    lv_obj_remove_style_all(tm_.quick);
    lv_obj_set_size(tm_.quick, 246, 84);
    lv_obj_align(tm_.quick, LV_ALIGN_TOP_MID, 0, 70);
    lv_obj_remove_flag(tm_.quick, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    th_text_at(tm_.quick, th->tiny, th->dim, th_label(tr(TX_MINUTES)), -1, 0);
    static const int usual[4] = {1, 3, 5, 10};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *c = th_box(tm_.quick, i * 64, 30, 54, 54, LV_RADIUS_CIRCLE, th->panel);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(c, 5);
        lv_obj_add_event_cb(c, timer_quick, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)usual[i]);
        char s[8];
        snprintf(s, sizeof s, "%d", usual[i]);
        lv_obj_center(th_text(c, th->small, th->text, s));
    }
    tm_.start = th_button(scr, LV_SYMBOL_PLAY, true, timer_start);
    lv_obj_set_size(tm_.start, 84, 64);
    lv_obj_align(tm_.start, LV_ALIGN_CENTER, -50, 92);
    lv_obj_t *reset = th_button(scr, LV_SYMBOL_REFRESH, false, timer_reset);
    lv_obj_set_size(reset, 84, 64);
    lv_obj_align(reset, LV_ALIGN_CENTER, 50, 92);
    timer_ui(NULL);
    tm_.ui = lv_timer_create(timer_ui, 200, NULL);
}

static void timer_close(void)
{
    lv_timer_delete(tm_.ui);
    tm_.arc = NULL;
    tm_.open = false;
}

/* ================= torch: the whole AMOLED as a lamp; tap for colour, drag up/down for brightness ================= */
/* The panel goes to full while it is open (back to the owner's own after). Vertical drags are its own: they never close
   it; a bar at the edge and the level in the middle show while the finger is down. The bottom button leaves. */

static struct {
    lv_obj_t *scr, *hint, *bar, *bar_fill, *pct;
    int color;
    float level;
    int32_t drag_y, press_y;
    bool moved;
} tc = {.level = 1};

static void torch_bar(void) /* the level: the bar fills from the bottom, the number in the middle */
{
    int h = (int)lroundf(196 * tc.level);
    lv_obj_set_height(tc.bar_fill, h);
    lv_obj_set_y(tc.bar_fill, 200 - 2 - h);
    lv_label_set_text_fmt(tc.pct, "%d%%", (int)lroundf(tc.level * 100));
}
static void torch_shown(bool on) /* the bar and the number: at once with the finger, fading after it */
{
    lv_obj_t *const o[2] = {tc.bar, tc.pct};
    for (int i = 0; i < 2; i++) {
        lv_anim_delete(o[i], NULL);
        if (on) lv_obj_set_style_opa(o[i], LV_OPA_COVER, 0);
        else lv_obj_fade_out(o[i], 300, 700);
    }
}

static void torch_paint(void)
{
    static const uint32_t colors[] = {0xFFFFFF, 0xFFD9A0, 0xFF2A1A};
    uint32_t c = colors[tc.color];
    lv_obj_set_style_bg_color(tc.scr, lv_color_make((uint8_t)((c >> 16 & 255) * tc.level), (uint8_t)((c >> 8 & 255) * tc.level),
                                                    (uint8_t)((c & 255) * tc.level)), 0);
}

static void torch_input(lv_event_t *e)
{
    if (shell_on_handle()) return; /* the way back */
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSED) tc.drag_y = tc.press_y = p.y, tc.moved = false;
    else if (code == LV_EVENT_PRESSING) {
        if (abs(p.y - tc.press_y) > 10 && !tc.moved) tc.moved = true, torch_shown(true);
        if (!tc.moved) return;
        tc.level = fmaxf(0.15f, fminf(1, tc.level - (p.y - tc.drag_y) / 300.0f));
        tc.drag_y = p.y;
        torch_paint();
        torch_bar();
    } else if (code == LV_EVENT_RELEASED && tc.moved) torch_shown(false);
    else if (code == LV_EVENT_SHORT_CLICKED && !tc.moved) { /* a tap, not the end of a drag */
        tc.color = (tc.color + 1) % 3;
        torch_paint();
    }
}

static void torch_open(lv_obj_t *scr)
{
    tc.scr = scr;
    torch_paint();
    tc.bar = th_box(scr, 414, 133, 16, 200, 8, 0x000000);
    lv_obj_set_style_bg_opa(tc.bar, LV_OPA_20, 0);
    tc.bar_fill = th_box(tc.bar, 2, 0, 12, 0, 6, 0x000000);
    lv_obj_set_style_bg_opa(tc.bar_fill, LV_OPA_70, 0);
    tc.pct = th_text(scr, th->body, 0x000000, "");
    lv_obj_center(tc.pct);
    lv_obj_set_style_opa(tc.bar, LV_OPA_TRANSP, 0), lv_obj_set_style_opa(tc.pct, LV_OPA_TRANSP, 0);
    torch_bar();
    tc.hint = th_text(scr, th->small, 0x777777, tr(TX_TORCH_HELP));
    lv_obj_set_style_text_align(tc.hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(tc.hint, LV_ALIGN_CENTER, 0, 90);
    lv_obj_fade_out(tc.hint, 600, 2200);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, torch_input, LV_EVENT_ALL, NULL);
    torch_lit = true, bright_apply();
}

static void torch_close(void) { torch_lit = false, bright_apply(); }

static bool torch_button(int id) /* top: the next colour, as a tap; bottom leaves */
{
    if (id != BIB_BTN_PWR) return false;
    tc.color = (tc.color + 1) % 3;
    torch_paint();
    return true;
}

/* ================= Bib: needs, feed and play ================= */

#define METER_N 16
typedef struct { lv_obj_t *cells[METER_N], *val; uint32_t color; } meter_t;

static void meter_make(meter_t *m, lv_obj_t *scr, int x, int y, uint32_t color)
{
    m->color = color;
    for (int i = 0; i < METER_N; i++) m->cells[i] = th_box(scr, x + i * 10, y, 7, 18, 1, th->faint);
    m->val = th_text(scr, th->small, th->text, "");
    lv_obj_set_pos(m->val, x + 164, y - 2);
}


static void meter_set(meter_t *m, float v)
{
    uint32_t c = v < 0.25f ? th->accent : m->color;
    for (int i = 0; i < METER_N; i++) recolor(m->cells[i], i < (int)roundf(v * METER_N) ? c : th->faint);
    char s[8];
    snprintf(s, sizeof s, "%d", (int)(v * 100));
    th_set_text(m->val, s);
}


static struct {
    meter_t m[5];
    lv_obj_t *state, *feed, *play;
    lv_timer_t *timer;
} care;


static void care_tick(lv_timer_t *t)
{
    (void)t;
    bib_info_t in;
    bib_get_info(&in);
    float v[5] = {in.food, in.energy, in.fun, in.love, in.walk};
    for (int i = 0; i < 5; i++) meter_set(&care.m[i], v[i]);
    char s[64];
    int n = snprintf(s, sizeof s, tr(TX_CARE_LINE), tr(in.asleep ? TX_ASLEEP : TX_AWAKE), in.steps);
    if (bib_feature_on(BIB_F_GOAL)) snprintf(s + n, sizeof s - n, " / %d", STEP_GOAL);
    th_set_text(care.state, th_label(s)); /* polled twice a second, redrawn on a change */
    bool ok = bib_can_feed(); /* he turned food down: not till he is hungry again */
    lv_obj_set_state(care.feed, LV_STATE_DISABLED, !ok);
    th_set_color(lv_obj_get_child(care.feed, 0), ok ? th->bg : th->dim); /* a label has no state of its own */
    ok = bib_can_play(); /* too tired to play: not till he has rested */
    lv_obj_set_state(care.play, LV_STATE_DISABLED, !ok);
    th_set_color(lv_obj_get_child(care.play, 0), ok ? th->text : th->faint);
}

static void care_feed(lv_event_t *e) { (void)e; shell_home(); bib_feed_start(); } /* three foods to pick, then onto his face */
static void care_play(lv_event_t *e) { (void)e; shell_home(); bib_play_start(); } /* three toys to pick, then a game */

static void care_open(lv_obj_t *scr)
{
    lv_obj_t *title = th_text(scr, th->body, th->text, tr(TX_BIB));
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 40);
    for (int i = 0; i < 5; i++) {
        int y = 96 + i * 40;
        lv_obj_t *l = th_text(scr, th->small, th->dim, tr((tx_t)(TX_NEED_FOOD + i)));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(l, 62, y);
        meter_make(&care.m[i], scr, 196, y + 2, th->good);
    }
    care.state = th_text(scr, th->small, th->dim, "");
    lv_obj_align(care.state, LV_ALIGN_TOP_MID, 0, 302);
    lv_obj_t *row = lv_obj_create(scr);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 340);
    care.feed = th_button(row, tr(TX_FEED), true, care_feed);
    lv_obj_set_style_bg_color(care.feed, lv_color_hex(th->faint), LV_STATE_DISABLED);
    care.play = th_button(row, tr(TX_PLAY), false, care_play);
    care_tick(NULL);
    care.timer = lv_timer_create(care_tick, 500, NULL);
}

static void care_close(void)
{
    lv_timer_delete(care.timer);
}

/* ================= ball: roll onto the hearts before the ring runs out; touching the rim ends it too ===== */

#define ROUND_MS 20000 /* a full ring */
#define HEART_MS 2500  /* each heart buys a little time back */
static struct {
    lv_obj_t *ball, *star, *score, *ring, *over, *hint;
    bool red; /* the ring: ended on the rim */
    lv_timer_t *timer;
    float x, y, vx, vy, sx, sy;
    imu_lean_t lean;
    bool ended;
    bool played; /* a round worth the name this time: playing with him counts */
    int points;
    int32_t left_ms;
    uint32_t last;
} gm;

static void game_score(void)
{
    lv_label_set_text_fmt(gm.score, "%d", gm.points);
}


static void game_ring(void)
{
    lv_arc_set_value(gm.ring, gm.left_ms * 1000 / ROUND_MS);
    lv_obj_set_style_arc_color(gm.ring, lv_color_hex(gm.red ? 0xFF4245 : th->accent), LV_PART_INDICATOR);
}


static void game_place_star(void)
{
    float a = (float)lv_rand(0, 6283) / 1000, r = (float)lv_rand(30, 150);
    gm.sx = SCR / 2 + cosf(a) * r, gm.sy = SCR / 2 + sinf(a) * r;
    lv_obj_set_pos(gm.star, (int32_t)gm.sx - lv_obj_get_width(gm.star) / 2, (int32_t)gm.sy - lv_obj_get_height(gm.star) / 2);
}

static bool game_best(void) /* true: beat a real score, he is amazed */
{
    gm.played |= gm.points >= 3;
    if (gm.points <= scores.ball) return false;
    bool record = scores.ball >= 3;
    if (record) bib_game(BIB_GAME_RECORD);
    scores.ball = (uint16_t)gm.points, scores_keep();
    return record;
}

static void game_restart(void)
{
    gm.x = gm.y = SCR / 2, gm.vx = gm.vy = 0;
    gm.points = 0, gm.left_ms = ROUND_MS, gm.red = false, gm.ended = false;
    game_score();
    lv_obj_add_flag(gm.over, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(gm.ball, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(gm.star, LV_OBJ_FLAG_HIDDEN);
    game_place_star();
}

static void game_over(bool rim) /* the time ran out, or the ball burst on the rim */
{
    gm.ended = true;
    bool record = game_best();
    if (!record) voice_say(VOICE_SAD);
    char s[96];
    snprintf(s, sizeof s, tr(rim ? TX_BALL_RIM : TX_BALL_OVER), gm.points, scores.ball);
    lv_label_set_text(gm.over, th_label(s));
    lv_obj_remove_flag(gm.over, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(gm.hint, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(gm.ball, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(gm.star, LV_OBJ_FLAG_HIDDEN);
    if (rim) gm.red = true, fx_burst(lv_obj_get_screen(gm.ball), (int)gm.x, (int)gm.y, th->text, 12, 80); /* the ring stays red */
    fx_peek(lv_obj_get_screen(gm.ball), record ? BIB_AMAZED : gm.points >= 3 ? BIB_HAPPY : BIB_SAD, 384);
    game_ring();
}

static void game_tick(lv_timer_t *t)
{
    (void)t;
    uint32_t el = lv_tick_elaps(gm.last);
    gm.last = lv_tick_get();
    if (gm.ended || shell_covered()) return;
    float dt = fminf(el / 1000.0f, 0.05f);
    if ((gm.left_ms -= (int32_t)el) <= 0) { /* time's up */
        gm.left_ms = 0;
        game_over(false);
        return; /* the round is over: no heart, no rim */
    }
    game_ring();
    gm.vx += gm.lean.x * 1600 * dt, gm.vy += gm.lean.y * 1600 * dt;
    gm.vx *= 0.985f, gm.vy *= 0.985f;
    gm.x += gm.vx * dt, gm.y += gm.vy * dt;
    float rim = SCR / 2 - 18 - 22;
    if (hypotf(gm.x - SCR / 2, gm.y - SCR / 2) > rim) {
        game_over(true);
        return;
    }
    if (hypotf(gm.x - gm.sx, gm.y - gm.sy) < 38) {
        gm.points++;
        fx_ring(lv_obj_get_screen(gm.ball), (int)gm.sx, (int)gm.sy, th->accent, 34);
        fx_burst(lv_obj_get_screen(gm.ball), (int)gm.sx, (int)gm.sy, th->accent, 8, 60);
        voice_say(VOICE_POP);
        gm.left_ms = gm.left_ms + HEART_MS > ROUND_MS ? ROUND_MS : gm.left_ms + HEART_MS;
        game_score();
        game_place_star();
    }
    lv_obj_set_pos(gm.ball, (int32_t)gm.x - lv_obj_get_width(gm.ball) / 2, (int32_t)gm.y - lv_obj_get_height(gm.ball) / 2);
}

static void game_imu(float ax, float ay, float az, float dt)
{
    (void)az;
    imu_lean(&gm.lean, ax, ay, dt);
}

static void game_tap(lv_event_t *e)
{
    (void)e;
    if (gm.ended) game_restart();
}

static bool game_button(int id) /* top starts a new round once time is up */
{
    if (id != BIB_BTN_PWR || !gm.ended) return false;
    game_restart();
    return true;
}

static void game_open(lv_obj_t *scr)
{
    memset(&gm, 0, sizeof gm);
    gm.last = lv_tick_get();
    gm.ring = lv_arc_create(scr); /* the time left, running down around the rim */
    lv_obj_set_size(gm.ring, SCR - 16, SCR - 16);
    lv_obj_center(gm.ring);
    lv_arc_set_range(gm.ring, 0, 1000);
    lv_arc_set_bg_angles(gm.ring, 0, 360);
    lv_arc_set_rotation(gm.ring, 270);
    lv_obj_set_style_arc_width(gm.ring, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_width(gm.ring, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(gm.ring, th->radius != 0, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(gm.ring, lv_color_hex(th->faint), LV_PART_MAIN);
    lv_obj_set_style_opa(gm.ring, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_remove_flag(gm.ring, LV_OBJ_FLAG_CLICKABLE);
    gm.score = th_text(scr, th->digits, th->faint, "0");
    lv_obj_center(gm.score);
    gm.star = th_text(scr, th->body, th->accent, "\xEF\x80\x84"); /* U+F004, a heart */
    lv_obj_set_size(gm.star, 44, 44);
    gm.ball = dot(scr, SCR / 2, SCR / 2, 44, th->text);
    gm.over = th_text(scr, th->body, th->text, "");
    lv_obj_set_style_bg_color(gm.over, lv_color_hex(th->panel), 0);
    lv_obj_set_style_bg_opa(gm.over, LV_OPA_90, 0);
    lv_obj_set_style_pad_all(gm.over, 18, 0);
    lv_obj_set_style_radius(gm.over, 24, 0);
    lv_obj_center(gm.over);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, game_tap, LV_EVENT_CLICKED, NULL);
    game_restart();
    gm.hint = how_to(scr, tr(TX_BALL_HELP), -1);
    gm.timer = lv_timer_create(game_tick, 16, NULL);
}

static void game_close(void)
{
    lv_timer_delete(gm.timer);
    if (gm.played || gm.points >= 3) bib_action(BIB_ACT_PLAY); /* playing with him counts */
}

/* ================= maze: tilt the ball from the top left corner to the mark in the bottom right ================= */
/* Four sizes, each solved maze leads to a bigger one; the top button deals a new one. The walls are one A8 image in
   the text's ink, drawn once a maze; the ball and the mark are small objects. The physics is ui/maze.c. */

#define MZ_SIDE 308                /* the maze's square, centred: its corners stay inside the round glass */
#define MZ_IMG (MZ_SIDE + 12)      /* the walls' image, with room for their thickness round the edge */
#define MZ_PUSH 1100               /* px/s^2 for a tilt of 1 g */
static const int mz_sizes[] = {6, 8, 10, 12};
static struct {
    maze_t m;
    lv_obj_t *walls, *ball, *goal, *label;
    lv_timer_t *timer;
    imu_lean_t lean;
    float next_in; /* > 0: solved, the next one comes */
    uint32_t ms;   /* the time so far */
    int solved;
    uint32_t last;
} mz;
static lv_draw_buf_t *mz_buf; /* kept between games: one allocation */

static void mz_draw(void)
{
    maze_paint(&mz.m, mz_buf->data, (int)mz_buf->header.stride, MZ_IMG, (MZ_IMG - MZ_SIDE) / 2.0f);
    lv_obj_invalidate(mz.walls);
}

static void mz_place(lv_obj_t *o, float x, float y) /* centre an object on a maze point */
{
    lv_obj_set_pos(o, (int32_t)lroundf((SCR - MZ_SIDE) / 2 + x) - lv_obj_get_width(o) / 2,
                   (int32_t)lroundf((SCR - MZ_SIDE) / 2 + y) - lv_obj_get_height(o) / 2);
}

static void mz_new(void)
{
    maze_new(&mz.m, mz_sizes[scores.maze], MZ_SIDE, lv_rand(1, 0x7FFFFFFF));
    mz.next_in = 0, mz.ms = 0;
    mz_draw();
    int d = (int)(mz.m.r * 2), g = (int)(mz.m.c * 0.44f);
    lv_obj_set_size(mz.ball, d, d);
    lv_obj_set_size(mz.goal, g, g);
    mz_place(mz.goal, (mz.m.n - 0.5f) * mz.m.c, (mz.m.n - 0.5f) * mz.m.c);
    mz_place(mz.ball, mz.m.x, mz.m.y);
    char s[48];
    snprintf(s, sizeof s, tr(TX_LEVEL), scores.maze + 1);
    lv_label_set_text(mz.label, th_label(s));
}

static const char *mz_time(char *s, size_t size, int tenths)
{
    snprintf(s, size, "%d:%02d", tenths / 600, tenths / 10 % 60);
    return s;
}

static void mz_won(void) /* sparks, how long it took and the level's best, Bib looks in; then a bigger one */
{
    uint16_t *best = &scores.maze_t[scores.maze];
    int now = mz.ms / 100 > 65000 ? 65000 : (int)(mz.ms / 100);
    bool first = !*best, record = !first && now < *best;
    char s[64], a[12], b[12];
    if (first) mz_time(s, sizeof s, now);
    else if (record) snprintf(s, sizeof s, "%s%s", mz_time(a, sizeof a, now), tr(TX_RT_RECORD));
    else snprintf(s, sizeof s, tr(TX_MAZE_BEST), mz_time(a, sizeof a, now), mz_time(b, sizeof b, *best));
    lv_label_set_text(mz.label, th_label(s));
    if (first || record) *best = (uint16_t)now;
    mz.solved++, mz.next_in = 2.4f;
    if (scores.maze < 3) scores.maze++;

    if (first || record || best != &scores.maze_t[scores.maze]) scores_keep();
    lv_obj_t *scr = lv_obj_get_screen(mz.ball);
    int x = (int)((SCR - MZ_SIDE) / 2 + mz.m.x), y = (int)((SCR - MZ_SIDE) / 2 + mz.m.y);
    fx_ring(scr, x, y, th->accent, 50);
    fx_burst(scr, x, y, th->accent, 10, 90);
    fx_burst(scr, x, y, 0xFFC04A, 8, 60);
    voice_say(VOICE_HAPPY);
    fx_peek(scr, record ? BIB_AMAZED : BIB_HAPPY, FX_PEEK_Y);
}

static void mz_tick(lv_timer_t *t)
{
    (void)t;
    uint32_t el = lv_tick_elaps(mz.last);
    float dt = fminf(el / 1000.0f, 0.05f); /* never more than half a cell a frame: see maze_test */
    mz.last = lv_tick_get();
    if (shell_covered()) return;
    if (mz.next_in > 0) { /* solved: a moment to see it, then a bigger one */
        if ((mz.next_in -= dt) <= 0) mz_new();
        return;
    }
    mz.ms += el;
    maze_step(&mz.m, mz.lean.x * MZ_PUSH, mz.lean.y * MZ_PUSH, dt);
    mz_place(mz.ball, mz.m.x, mz.m.y);
    if (maze_done(&mz.m)) mz_won();
}

void apps_maze_solve(void) /* the simulator's: the ball put on the mark */
{
    mz.m.x = mz.m.y = (mz.m.n - 0.5f) * mz.m.c;
}

static void mz_imu(float ax, float ay, float az, float dt)
{
    (void)az;
    imu_lean(&mz.lean, ax, ay, dt);
}

static bool mz_button(int id) /* top: another maze of this size */
{
    if (id != BIB_BTN_PWR) return false;
    mz_new();
    return true;
}

static void mz_open(lv_obj_t *scr)
{
    int solved = mz.solved;
    memset(&mz, 0, sizeof mz);
    mz.solved = solved;
    if (!mz_buf) mz_buf = lv_draw_buf_create(MZ_IMG, MZ_IMG, LV_COLOR_FORMAT_A8, 0);
    LV_ASSERT_MALLOC(mz_buf);
    mz.walls = lv_image_create(scr);
    lv_image_set_src(mz.walls, mz_buf);
    lv_obj_set_pos(mz.walls, (SCR - MZ_IMG) / 2, (SCR - MZ_IMG) / 2);
    lv_obj_set_style_image_recolor(mz.walls, lv_color_hex(th->text), 0);
    lv_obj_set_style_image_recolor_opa(mz.walls, LV_OPA_COVER, 0);
    mz.label = th_text(scr, th->small, th->dim, "");
    lv_obj_align(mz.label, LV_ALIGN_TOP_MID, 0, 34);
    mz.goal = dot(scr, 0, 0, 12, th->accent);
    mz.ball = dot(scr, 0, 0, 10, th->text);
    lv_obj_remove_flag(mz.ball, LV_OBJ_FLAG_CLICKABLE);
    mz_new();
    how_to(scr, tr(TX_MAZE_HELP), -1);
    mz.last = lv_tick_get();
    mz.timer = lv_timer_create(mz_tick, 16, NULL);
}

static void mz_close(void)
{
    lv_timer_delete(mz.timer);
    if (mz.solved) bib_action(BIB_ACT_PLAY); /* playing with him counts */
}

/* ================= stopwatch: a tap starts and pauses, the top button marks laps, the bottom one resets ================= */

#define MAX_LAPS 99
static struct {
    bool running;
    uint32_t start, acc; /* ms: when it last started, and what came before */
    uint32_t laps[MAX_LAPS];
    int n;
    lv_obj_t *time, *cs, *list, *hint;
    lv_timer_t *ui;
    int said; /* what the hint says now: 0 fresh, 1 running, 2 paused */
} sw;

static bool sw_held(void) { return sw.running; } /* watched while it runs */
static uint32_t sw_elapsed(void) { return sw.acc + (sw.running ? lv_tick_elaps(sw.start) : 0); }

static void sw_draw(lv_timer_t *t)
{
    (void)t;
    if (!sw.time) return;
    uint32_t e = sw_elapsed();
    char txt[16]; /* stopped, nothing changes and nothing is redrawn */
    lv_snprintf(txt, sizeof txt, "%02u:%02u", (unsigned)(e / 60000 % 100), (unsigned)(e / 1000 % 60));
    th_set_text(sw.time, txt);
    lv_snprintf(txt, sizeof txt, ".%02u", (unsigned)(e / 10 % 100));
    th_set_text(sw.cs, txt);
    char buf[160] = "", line[48];
    for (int i = sw.n - 1; i >= 0 && i >= sw.n - 3; i--) { /* the last three laps, newest first */
        uint32_t lap = sw.laps[i] - (i ? sw.laps[i - 1] : 0);
        snprintf(line, sizeof line, tr(TX_LAP), buf[0] ? "\n" : "", i + 1, (unsigned)(lap / 60000),
                 (unsigned)(lap / 1000 % 60), (unsigned)(lap / 10 % 100));
        strncat(buf, line, sizeof buf - strlen(buf) - 1);
    }
    th_set_text(sw.list, th_label(buf));
    th_set_color(sw.time, sw.running || !e ? th->text : th->dim);
    /* how to work it, for what it is doing now: a stopwatch is tapped, the buttons do the rest */
    int now = sw.running ? 1 : e ? 2 : 0;
    if (now != sw.said) {
        sw.said = now;
        lv_label_set_text(sw.hint, th_label(tr((tx_t)(TX_SW_START + now))));
    }
}

static bool sw_button(int id)
{
    if (id == BIB_BTN_PWR) { /* start (or go on), then a lap mark every press */
        if (!sw.running) sw.start = lv_tick_get(), sw.running = true;
        else if (sw.n < MAX_LAPS) sw.laps[sw.n++] = sw_elapsed();
    } else { /* reset, or leave once there is nothing to reset */
        if (!sw.running && !sw_elapsed()) return false;
        sw.running = false, sw.acc = 0, sw.n = 0;
    }
    sw_draw(NULL);
    return true;
}

static void sw_tap(lv_event_t *e) /* start, pause and go on */
{
    (void)e;
    if (sw.running) sw.acc = sw_elapsed(), sw.running = false;
    else sw.start = lv_tick_get(), sw.running = true;
    sw_draw(NULL);
}

static void sw_open(lv_obj_t *scr)
{
    sw.time = th_text(scr, th->digits, th->text, "");
    lv_obj_align(sw.time, LV_ALIGN_CENTER, 0, -60);
    sw.cs = th_text(scr, th->body, th->dim, "");
    lv_obj_align(sw.cs, LV_ALIGN_CENTER, 0, 4);
    sw.list = th_text(scr, th->small, th->text, "");
    lv_obj_align(sw.list, LV_ALIGN_CENTER, 0, 74);
    sw.hint = th_text(scr, th->tiny, th->dim, "");
    lv_obj_set_style_text_align(sw.hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(sw.hint, LV_ALIGN_TOP_MID, 0, 370);
    sw.said = -1;
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, sw_tap, LV_EVENT_SHORT_CLICKED, NULL);
    sw_draw(NULL);
    sw.ui = lv_timer_create(sw_draw, 33, NULL);
}

static void sw_close(void)
{
    lv_timer_delete(sw.ui);
    sw.time = NULL;
}

/* ================= noise: a sound level meter for the studio, the colour says how quiet it is ================= */

#define NZ_LO 20  /* the dial's range, dB */
#define NZ_HI 100
#define NZ_BARS 40 /* the last 20 s, a bar per half second */

static const struct { float below; uint32_t color; tx_t word; } nz_bands[] = {
    {30, 0x34C759, TX_NOISE_SILENT}, {40, 0x9BE15D, TX_NOISE_QUIET}, {55, 0xFFD60A, TX_NOISE_TALK}, {70, 0xFF9F0A, TX_NOISE_NOISY},
    {999, 0xFF453A, TX_NOISE_LOUD},
};

static struct {
    lv_obj_t *arc, *num, *unit, *word, *span, *bars;
    th_cell_t cells[NZ_BARS];
    lv_timer_t *timer;
    float slow, peak, lo, hi, hist[NZ_BARS];
    int n, ticks;
} nz;

static int nz_band(float db)
{
    int i = 0;
    while (db >= nz_bands[i].below) i++;
    return i;
}

static void nz_reset(void) { nz.lo = 999, nz.hi = 0, nz.n = 0, nz.slow = 0; }

static void nz_update(lv_timer_t *t)
{
    (void)t;
    if (!mic_on()) return;
    float db = mic_db();
    nz.slow = nz.slow ? nz.slow + (db - nz.slow) * 0.1f : db; /* about a second: the number holds still enough to read */
    nz.peak = fmaxf(nz.peak, db);
    int b = nz_band(nz.slow);
    uint32_t c = nz_bands[b].color;
    lv_arc_set_value(nz.arc, (int32_t)fminf(NZ_HI, fmaxf(NZ_LO, db)));
    lv_obj_set_style_arc_color(nz.arc, lv_color_hex(nz_bands[nz_band(db)].color), LV_PART_INDICATOR);
    lv_label_set_text_fmt(nz.num, "%d", (int)lroundf(nz.slow));
    th_set_text(nz.unit, tr(TX_DB)); /* the microphone may have come on since */
    lv_obj_set_style_text_color(nz.num, lv_color_hex(c), 0);
    lv_label_set_text(nz.word, th_label(tr(nz_bands[b].word)));
    lv_obj_set_style_text_color(nz.word, lv_color_hex(c), 0);
    if (++nz.ticks % 5) return;
    /* every half second: a bar of the loudest moment in it, and the session's quietest and loudest */
    nz.lo = fminf(nz.lo, nz.slow), nz.hi = fmaxf(nz.hi, nz.peak);
    memmove(nz.hist, nz.hist + 1, sizeof nz.hist - sizeof nz.hist[0]);
    nz.hist[NZ_BARS - 1] = nz.peak, nz.peak = 0, nz.n++;
    for (int i = 0; i < NZ_BARS; i++) {
        float v = nz.hist[i];
        int h = v > 0 ? 3 + (int)(fminf(1, fmaxf(0, (v - NZ_LO) / (NZ_HI - NZ_LO))) * 44) : 3;
        nz.cells[i].y = (int16_t)(352 - h), nz.cells[i].h = (int16_t)h;
        nz.cells[i].color = v > 0 ? nz_bands[nz_band(v)].color : th->faint;
    }
    lv_obj_invalidate(nz.bars);
    char s[48];
    snprintf(s, sizeof s, tr(TX_MIN_MAX), (int)lroundf(nz.lo), (int)lroundf(nz.hi));
    lv_label_set_text(nz.span, th_label(s));
}

static void nz_tap(lv_event_t *e) { (void)e; nz_reset(), memset(nz.hist, 0, sizeof nz.hist), nz.ticks = 4, nz_update(NULL); }

static void nz_close(void)
{
    if (nz.timer) lv_timer_delete(nz.timer), nz.timer = NULL;
}

static void nz_open(lv_obj_t *scr)
{
    nz_reset();
    memset(nz.hist, 0, sizeof nz.hist);
    nz.peak = 0, nz.ticks = 0;
    /* the dial: 20..100 dB over three quarters of a turn, open at the bottom */
    lv_obj_t *a = nz.arc = lv_arc_create(scr);
    lv_obj_set_size(a, 420, 420);
    lv_obj_center(a);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(a, 135);
    lv_arc_set_bg_angles(a, 0, 270);
    lv_arc_set_range(a, NZ_LO, NZ_HI);
    lv_arc_set_value(a, NZ_LO);
    lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(a, 0, LV_PART_KNOB);
    lv_obj_set_style_arc_width(a, 10, 0);
    lv_obj_set_style_arc_color(a, lv_color_hex(th->faint), 0);
    lv_obj_set_style_arc_width(a, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, th->radius > 0, 0);
    lv_obj_set_style_arc_rounded(a, th->radius > 0, LV_PART_INDICATOR);
    nz.num = th_text(scr, th->digits, th->text, "");
    lv_obj_align(nz.num, LV_ALIGN_CENTER, 0, -50);
    nz.unit = th_text(scr, th->small, th->dim, "");
    if (mic_on()) lv_label_set_text(nz.unit, tr(TX_DB)); /* the unit keeps its case */
    lv_obj_align(nz.unit, LV_ALIGN_CENTER, 0, 14);
    nz.word = th_text(scr, th->body, th->dim, mic_on() ? "" : tr(TX_NO_MIC));
    lv_obj_align(nz.word, LV_ALIGN_CENTER, 0, 52);
    for (int i = 0; i < NZ_BARS; i++) nz.cells[i] = (th_cell_t){(int16_t)(SCR / 2 - NZ_BARS * 6 / 2 + i * 6), 349, 4, 3, th->faint};
    nz.bars = th_cells(scr, nz.cells, NZ_BARS);
    nz.span = th_text(scr, th->tiny, th->dim, "");
    lv_obj_align(nz.span, LV_ALIGN_TOP_MID, 0, 364);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE); /* a tap starts the min/max and the bars over */
    lv_obj_add_event_cb(scr, nz_tap, LV_EVENT_SHORT_CLICKED, NULL);
    if (mic_on()) how_to(scr, tr(TX_NOISE_RESET), 396);
    nz.timer = lv_timer_create(nz_update, 100, NULL);
    nz_update(NULL);
}

/* ================= settings: pulled down from Bib's face ================= */
/* Like a phone's control centre: two tall sliders dragged up and down (brightness, volume), four round toggles under
   them, and a line saying what the last touch changed. Every change is kept at once. */

#define QS_W 300  /* a bar: brightness, then volume */
#define QS_H 52
#define QS_Y 80
#define QS_GAP 10
#define QS_TILE 80 /* a button: two rows of them, 5 above 4; the top row's are smaller */
#define QS_TOP 72
#define QS_TOP_PITCH 80
#define QS_TILE_Y 212
#define QS_PITCH 92
#define QS_ROW 92
enum { QS_BRIGHT, QS_VOL };
enum { QS_ECO, QS_SLEEP, QS_VOICE, QS_DND, QS_BT, QS_NIGHT, QS_TORCH, QS_FIND, QS_LOCK, QS_TILES };
static const int qs_sleeps[] = {15, 30, 60, 120, 300, 0}; /* the panel's choices too; 0: never */
static struct {
    lv_obj_t *cut[2], *icon[2], *pct[2], *tile[QS_TILES], *ink[QS_TILES], *clock;
    lv_obj_t *scr, *foot; /* foot: the version, or for a moment what the last touch changed */
    lv_timer_t *timer;
    uint32_t said_at; /* 0: the foot shows the next alarm, or the version */
    int64_t foot_alarm; /* the alarm the foot shows (local s), -1: none */
    float from;
    int y0, dnd_was; /* dnd_was: the privacy to go back to, + 1 (0: none yet) */
} qs;

static lv_obj_t *qs_glyph(lv_obj_t *parent, int glyph, int size, uint32_t color)
{
    static lv_draw_buf_t *bufs[12][2]; /* each glyph once, at the two sizes the panel uses; the last ones: app icons */
    lv_draw_buf_t **b = &bufs[glyph == ICON_FIND ? 8 : glyph == ICON_TORCH ? 9 : glyph == GLYPH_LOCK ? 10 : glyph == ICON_BT ? 11 : (glyph - GLYPH_SETTINGS) & 7][size > 34];
    if (!*b && (*b = lv_draw_buf_create((uint32_t)size, (uint32_t)size, LV_COLOR_FORMAT_A8, 0)))
        doodle_icon_mask(glyph, (*b)->data, (int)(*b)->header.stride, size);
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, *b);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_style_image_recolor(img, lv_color_hex(color), 0);
    return img;
}

static int qs_bright(void) { return night_dim() ? night.pct : host.bright(); } /* what the screen shows: the night's dim too */
static float qs_level(int s) { return s == QS_BRIGHT ? qs_bright() / 100.0f : voice_volume(); } /* 0..1 */

/* 0..1; the fill's width. The fill is a whole bar seen through a window as wide as the level (a plain rectangle clip, no
   layer): its left end keeps the bar's round, its right edge is straight, and a small level is a thin crescent. */
static int qs_fill(int s, float level)
{
    int w = (int)lroundf(fminf(1, fmaxf(0, level)) * QS_W);
    lv_obj_set_width(qs.cut[s], w);
    lv_obj_set_flag(qs.cut[s], LV_OBJ_FLAG_HIDDEN, w < 1);
    lv_obj_set_style_image_recolor(qs.icon[s], lv_color_hex(w > 52 ? th->bg : th->dim), 0); /* dark once the fill is all under it */
    return w;
}

static void qs_slider_show(int s) /* the level is the fill; its number shows inside only while the finger is on it */
{
    int w = qs_fill(s, qs_level(s));
    char t[16];
    if (s == QS_VOL && voice_volume() <= 0) snprintf(t, sizeof t, "%s", th_label(tr(TX_OFF)));
    else snprintf(t, sizeof t, "%d%%", s == QS_BRIGHT ? qs_bright() : (int)lroundf(voice_volume() * 100));
    lv_label_set_text(qs.pct[s], t);
    lv_obj_set_style_text_color(qs.pct[s], lv_color_hex(w > QS_W - 70 ? th->bg : th->text), 0);
}

static void qs_drag(lv_event_t *e) /* relative, like a phone: wherever the finger lands, right is more */
{
    int s = (int)(intptr_t)lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c != LV_EVENT_PRESSED && c != LV_EVENT_PRESSING && c != LV_EVENT_RELEASED) return;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (c == LV_EVENT_PRESSED) { qs.from = qs_level(s), qs.y0 = p.x, lv_obj_remove_flag(qs.pct[s], LV_OBJ_FLAG_HIDDEN); return; }
    float f = fminf(1, fmaxf(0, qs.from + (float)(p.x - qs.y0) / QS_W));
    if (s == QS_BRIGHT && !(night_dim() && p.x == qs.y0)) { /* the panel follows the finger from where it is (at night too:
                                                                 the dim is off till morning; a mere touch keeps it) */
        host.set_bright((int)lroundf(fmaxf(10, f * 100))); /* the panel goes no lower than 10 % */
        night.dim_off = night.now;
        bright_apply();
    }
    else voice_set_volume(f < 0.01f ? 0 : f);
    qs_slider_show(s);
    if (c == LV_EVENT_RELEASED) {
        lv_obj_add_flag(qs.pct[s], LV_OBJ_FLAG_HIDDEN);
        if (s == QS_VOL) voice_say(VOICE_HAPPY); /* how loud it is now */
        host.save();
    }
}

/* The night coming or going, or its brightness changed (here, in the app, by the clock): the screen glides from the old
   level to the new one, and the settings panel's bar with it when it is open. The end hands the panel back to
   bright_apply()'s level. The torch or a call to be found keep their full light: no glide then. */
#define GLIDE_MS 450
static int glide_at = -1; /* the level on the way, -1: not gliding */
static bool glide_again; /* a new glide replaces the one on the way: the old one's end sets nothing */
static void glide_step(void *v, int32_t pct)
{
    (void)v;
    glide_at = (int)pct, host.force((int)pct);
    if (qs.scr) qs_fill(QS_BRIGHT, pct / 100.0f);
}
static void glide_shown(lv_anim_t *a) { (void)a; if (qs.scr) qs_slider_show(QS_BRIGHT); }
static void glide_over(lv_anim_t *a)
{
    (void)a;
    glide_at = -1;
    if (!glide_again) host.force(bright_forced);
}
static void bright_glide(int from)
{
    static int token;
    if (glide_at >= 0) from = glide_at; /* again before it got there: on from where it is */
    int f = bright_target(), to = f >= 0 ? f : host.bright();
    bright_forced = f;
    glide_again = true, lv_anim_delete(&token, glide_step), glide_again = false;
    if (from == to || torch_lit || find_lit) {
        host.force(f);
        if (qs.scr) qs_slider_show(QS_BRIGHT);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &token);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, GLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_exec_cb(&a, glide_step);
    lv_anim_set_completed_cb(&a, glide_shown);
    lv_anim_set_deleted_cb(&a, glide_over);
    glide_step(NULL, from); /* the screen stays where it was until the first step */
    lv_anim_start(&a);
}

static const char *qs_sleep_text(int secs, bool short_form)
{
    static char t[24];
    if (!secs) return short_form ? "\xE2\x80\x94" : tr(TX_NEVER); /* an em dash */
    if (secs < 60) snprintf(t, sizeof t, tr(short_form ? TX_SEC_SHORT : TX_SEC), secs);
    else snprintf(t, sizeof t, tr(short_form ? TX_MIN_SHORT : TX_MIN), secs / 60);
    return t;
}

static bool qs_on(int t)
{
    return t == QS_ECO ? bib_eco_on() : t == QS_VOICE ? bib_feature_on(BIB_F_VOICE) : t == QS_DND ? phone_privacy() == PHONE_PRIV_OFF
         : t == QS_NIGHT ? night.now : t == QS_BT ? phone_bt_on() : false;
}

/* each button its own colour: the symbol wears it, and on, the whole button does */
static void qs_tile_show(int t)
{
    static const uint32_t own[QS_TILES] = {[QS_ECO] = 0x30D158, [QS_SLEEP] = 0x64D2FF, [QS_VOICE] = 0xFF9F0A, [QS_DND] = 0xFF453A,
                                           [QS_BT] = 0x0A84FF, [QS_NIGHT] = 0xBF5AF2, [QS_TORCH] = 0xFFD60A, [QS_FIND] = 0x0A84FF, [QS_LOCK] = 0x30D5C8};
    bool on = qs_on(t);
    uint32_t color = own[t];
    lv_obj_set_style_bg_color(qs.tile[t], lv_color_hex(on ? color : th->panel), 0);
    uint32_t ink = on ? th->bg : color;
    /* its units keep their case: a capital «С» reads as degrees */
    if (t == QS_SLEEP) lv_label_set_text(qs.ink[t], qs_sleep_text(bib_power_after(), true)), lv_obj_set_style_text_color(qs.ink[t], lv_color_hex(ink), 0);
    else lv_obj_set_style_image_recolor(qs.ink[t], lv_color_hex(ink), 0);
}

static void qs_foot(const char *said) /* NULL: the next alarm (an orange bell, the day and the time), else the version */
{
    char t[96] = "", w[24];
    qs.said_at = said ? lv_tick_get() | 1 : 0;
    qs.foot_alarm = said ? -1 : alarm_next();
    if (said) snprintf(t, sizeof t, "%s", th_label(said));
    else if (qs.foot_alarm >= 0) {
        int64_t at = qs.foot_alarm, days = at / 86400 - shell_local_time() / 86400;
        snprintf(w, sizeof w, "%s %02d:%02d", tr(days == 0 ? TX_TODAY : days == 1 ? TX_TOMORROW : (tx_t)(TX_WD1 + (at / 86400 + 3) % 7)),
                 (int)(at / 3600 % 24), (int)(at / 60 % 60));
        snprintf(t, sizeof t, "#%06x " LV_SYMBOL_BELL "# %s", (unsigned)th->accent, th_label(w));
    } else if (*app_version) snprintf(t, sizeof t, "%s %s", th_label(tr(TX_VERSION)), app_version);
    th_set_text(qs.foot, t);
}

const char *apps_panel_foot(void) { return !qs.scr ? "-" : qs.said_at ? "said" : qs.foot_alarm >= 0 ? "alarm" : "version"; }

static void qs_foot_tap(lv_event_t *e) /* the next alarm: its page; the version: about */
{
    (void)e;
    if (qs.foot_alarm >= 0) shell_open_from_panel("alarm");
    else if (!qs.said_at) shell_open_from_panel("about");
}

static void qs_about(lv_event_t *e) { (void)e; shell_open_from_panel("about"); }

static void qs_say(int t) /* what a button now does, in words: the symbols alone do not say */
{
    char s[64];
    const char *on = tr(qs_on(t) ? TX_ON : TX_OFF);
    if (t == QS_ECO) snprintf(s, sizeof s, tr(TX_SAY_ECO), on);
    else if (t == QS_VOICE) snprintf(s, sizeof s, tr(TX_SAY_VOICE), on);
    else if (t == QS_DND) snprintf(s, sizeof s, tr(TX_SAY_DND), on);
    else if (t == QS_BT) snprintf(s, sizeof s, "bluetooth: %s", on);
    else if (t == QS_SLEEP) snprintf(s, sizeof s, tr(TX_SAY_SLEEP), qs_sleep_text(bib_power_after(), false));
    else if (night.sched) snprintf(s, sizeof s, tr(night.now ? TX_NIGHT_ON_TILL : TX_NIGHT_OFF_TILL), night.now ? night.to : night.from);
    else snprintf(s, sizeof s, tr(TX_SAY_NIGHT), on);
    qs_foot(s);
}

static void qs_tap(lv_event_t *e)
{
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    if (t == QS_LOCK) { shell_lock(true); return; } /* the pocket lock, and back to his face */
    if (t == QS_FIND || t == QS_TORCH) { shell_open_from_panel(t == QS_FIND ? "find" : "torch"); return; } /* their own screens; back comes here */
    if (t == QS_ECO) bib_eco(!bib_eco_on());
    else if (t == QS_VOICE) bib_feature(BIB_F_VOICE, !bib_feature_on(BIB_F_VOICE));
    else if (t == QS_NIGHT) apps_night_set(!night.now);
    else if (t == QS_BT) phone_set_bt(!phone_bt_on());
    else if (t == QS_DND) {
        int p = phone_privacy();
        if (p == PHONE_PRIV_OFF) phone_set_privacy(qs.dnd_was ? qs.dnd_was - 1 : PHONE_PRIV_HIDE);
        else qs.dnd_was = p + 1, phone_set_privacy(PHONE_PRIV_OFF);
    } else {
        int s = bib_power_after(), k = 0;
        while (k < 6 && qs_sleeps[k] != s) k++;
        bib_power(qs_sleeps[(k == 6 ? 0 : k + 1) % 6]);
    }
    host.save();
    qs_tile_show(t);
    qs_say(t);
}

static void qs_bt_held(lv_event_t *e) /* held: the page behind the switch */
{
    (void)e;
    lv_indev_wait_release(lv_indev_active()); /* the finger's release is nobody's */
    shell_open_from_panel("bt");
}

void apps_save(void) { host.save(); }

static void qs_clock(lv_timer_t *t)
{
    (void)t;
    struct tm tm = local_now();
    lv_label_set_text_fmt(qs.clock, "%02d:%02d", tm.tm_hour, tm.tm_min);
    if (qs.foot && (!qs.said_at || lv_tick_elaps(qs.said_at) >= 2000)) qs_foot(NULL); /* the alarm may have changed, or the day */
}

static bool qs_button(int id) { return id == BIB_BTN_PWR; } /* top: nothing to pick; bottom: back up */

static void qs_close(void) { lv_timer_delete(qs.timer), qs.scr = NULL; }

static void qs_night_shown(void) /* the night changed while the panel is open: its moon (the bar glides by itself) */
{
    if (qs.scr) qs_tile_show(QS_NIGHT);
}

static void qs_open(lv_obj_t *scr)
{
    uint32_t well = th->panel;
    qs.scr = scr, qs.said_at = 0, qs.foot = NULL; /* made last: the clock's first tick comes before it */
    qs.clock = th_text(scr, th->body, th->text, "");
    lv_obj_align(qs.clock, LV_ALIGN_TOP_MID, 0, 36);
    qs.timer = lv_timer_create(qs_clock, 1000, NULL);
    qs_clock(NULL);
    lv_obj_t *i = th_box(scr, SCR / 2 + 68, 32, 36, 36, LV_RADIUS_CIRCLE, well); /* about this Bib */
    lv_obj_add_flag(i, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(i, 8);
    lv_obj_add_event_cb(i, qs_about, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = th_text(i, th->small, th->dim, "");
    lv_label_set_text(l, "i"); /* not in capitals */
    lv_obj_center(l);
    static const int glyphs[2] = {GLYPH_SUN, GLYPH_SPEAKER};
    int radius = QS_H / 2;
    for (int s = 0; s < 2; s++) {
        lv_obj_t *p = th_box(scr, (SCR - QS_W) / 2, QS_Y + s * (QS_H + QS_GAP), QS_W, QS_H, radius, well);
        lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_remove_flag(p, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLLABLE); /* dragging it never swipes the panel away */
        lv_obj_add_event_cb(p, qs_drag, LV_EVENT_ALL, (void *)(intptr_t)s);
        qs.cut[s] = th_box(p, 0, 0, 0, QS_H, 0, 0);
        lv_obj_set_style_bg_opa(qs.cut[s], LV_OPA_TRANSP, 0);
        lv_obj_remove_flag(qs.cut[s], LV_OBJ_FLAG_SCROLLABLE);
        th_box(qs.cut[s], 0, 0, QS_W, QS_H, radius, th->text); /* the whole bar, as much of it shown as the level */
        qs.icon[s] = qs_glyph(p, glyphs[s], 36, th->dim);
        lv_obj_align(qs.icon[s], LV_ALIGN_LEFT_MID, 16, 0);
        qs.pct[s] = th_text(p, th->mid, th->text, "");
        lv_obj_align(qs.pct[s], LV_ALIGN_RIGHT_MID, -20, 0);
        lv_obj_add_flag(qs.pct[s], LV_OBJ_FLAG_HIDDEN);
        qs_slider_show(s);
    }
    static const int tile_glyphs[QS_TILES] = {GLYPH_LEAF, 0, GLYPH_CHAT, GLYPH_BELL_OFF, ICON_BT, GLYPH_MOON, ICON_TORCH, ICON_FIND, GLYPH_LOCK};
    for (int t = 0; t < QS_TILES; t++) {
        bool low = t > QS_BT;
        int size = low ? QS_TILE : QS_TOP, y = QS_TILE_Y + (low ? QS_ROW : (QS_TILE - QS_TOP) / 2);
        int cx = SCR / 2 + (low ? (2 * (t - QS_NIGHT) - 3) * QS_PITCH / 2 : (t - 2) * QS_TOP_PITCH);
        lv_obj_t *b = qs.tile[t] = th_box(scr, cx - size / 2, y, size, size, LV_RADIUS_CIRCLE, well);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, qs_tap, t == QS_BT ? LV_EVENT_SHORT_CLICKED : LV_EVENT_CLICKED, (void *)(intptr_t)t);
        if (t == QS_BT) lv_obj_add_event_cb(b, qs_bt_held, LV_EVENT_LONG_PRESSED, NULL);
        qs.ink[t] = t == QS_SLEEP ? th_text(b, th->mid, th->text, "") : qs_glyph(b, tile_glyphs[t], 38, th->text);
        lv_obj_center(qs.ink[t]);
        qs_tile_show(t);
    }
    qs.foot = th_text(scr, th->tiny, th->dim, ""); /* small, at the foot */
    lv_obj_align(qs.foot, LV_ALIGN_TOP_MID, 0, QS_TILE_Y + QS_ROW + QS_TILE + 10);
    lv_label_set_recolor(qs.foot, true);
    lv_obj_add_flag(qs.foot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(qs.foot, 14);
    lv_obj_add_event_cb(qs.foot, qs_foot_tap, LV_EVENT_CLICKED, NULL);
    qs_foot(NULL);
}

/* ================= about: this Bib's name, battery and version, and a restart ============================= */

static struct { lv_obj_t *name, *battery, *button; lv_timer_t *timer; uint32_t sure_at; } ab; /* sure_at: the first tap */
static void (*restart_host)(void);
void apps_on_restart(void (*restart)(void)) { restart_host = restart; }

static void about_label(const char *word) { lv_label_set_text(lv_obj_get_child(ab.button, 0), th_label(word)); }

static void about_update(lv_timer_t *t)
{
    (void)t;
    char s[48];
    bool charging;
    int pct = shell_battery_level(&charging);
    const char *name = phone_bt_name();
    lv_label_set_text(ab.name, *name ? name : "-"); /* the name keeps its case */
    if (pct < 0) snprintf(s, sizeof s, "-");
    else if (charging) snprintf(s, sizeof s, "%d%% \xC2\xB7 %s", pct, tr(TX_CHARGING));
    else snprintf(s, sizeof s, "%d%%", pct);
    lv_label_set_text(ab.battery, s);
    if (ab.sure_at && lv_tick_elaps(ab.sure_at) > 3000) ab.sure_at = 0, about_label(tr(TX_RESTART));
}

static void about_restart(lv_event_t *e) /* a second tap within 3 s does it */
{
    (void)e;
    if (!ab.sure_at) { ab.sure_at = lv_tick_get() | 1; about_label(tr(TX_SURE)); return; }
    ab.sure_at = 0, about_label(tr(TX_RESTART));
    restart_host();
}

static void about_open(lv_obj_t *scr)
{
    ab.sure_at = 0;
    th_header(scr, tr(TX_ABOUT), 40);
    static const tx_t titles[3] = {TX_ABOUT_NAME, TX_ABOUT_BATTERY, TX_VERSION};
    lv_obj_t *value[3];
    for (int r = 0; r < 3; r++) {
        th_text_at(scr, th->tiny, th->dim, th_label(tr(titles[r])), -1, 96 + r * 74);
        value[r] = th_text_at(scr, th->body, th->text, *app_version ? app_version : "-", -1, 122 + r * 74);
    }
    ab.name = value[0], ab.battery = value[1];
    if (restart_host) ab.button = th_button_at(scr, SCR / 2 - 95, 340, 190, tr(TX_RESTART), false, about_restart);
    about_update(NULL);
    ab.timer = lv_timer_create(about_update, 1000, NULL);
}

static void about_close(void) { lv_timer_delete(ab.timer); }

/* ================= reaction: wait for the green, then tap as fast as you can ================= */
/* A tap or the top button starts; after 1.5..4 s at random the whole screen turns green; the time to the next tap (or
   the top button) is the result. Too soon is «рано!». A new best makes Bib glad. */

enum { RT_IDLE, RT_WAIT, RT_GO, RT_SHOW };
static struct {
    lv_obj_t *flash, *word, *num, *unit, *hint, *best;
    lv_timer_t *timer;
    int state;
    uint32_t go_at, shown_at;
    char report[16];
} rt;

static const char *rt_word(int ms)
{
    return tr(ms < 200 ? TX_RT_LIGHTNING : ms < 250 ? TX_RT_GREAT : ms < 320 ? TX_RT_GOOD : ms < 450 ? TX_RT_NOT_BAD : TX_RT_SLEEPY);
}

static void rt_paint(uint32_t bg, const char *word, const char *hint) /* the big word, the line under it, the flash */
{
    lv_obj_set_style_bg_color(rt.flash, lv_color_hex(bg), 0);
    lv_obj_set_flag(rt.flash, LV_OBJ_FLAG_HIDDEN, bg == th->bg);
    lv_obj_set_flag(rt.word, LV_OBJ_FLAG_HIDDEN, !word);
    lv_obj_set_flag(rt.num, LV_OBJ_FLAG_HIDDEN, word != NULL);
    lv_obj_set_flag(rt.unit, LV_OBJ_FLAG_HIDDEN, word != NULL);
    if (word) lv_label_set_text(rt.word, th_label(word));
    lv_label_set_text(rt.hint, th_label(hint));
    uint32_t ink = bg == th->bg ? th->text : 0x000000;
    lv_obj_set_style_text_color(rt.word, lv_color_hex(ink), 0);
    lv_obj_set_style_text_color(rt.hint, lv_color_hex(bg == th->bg ? th->dim : 0x000000), 0);
    char t[40] = "";
    if (scores.reaction) snprintf(t, sizeof t, tr(TX_BEST_MS), scores.reaction);
    lv_label_set_text(rt.best, th_label(t));
    lv_obj_set_style_text_color(rt.best, lv_color_hex(bg == th->bg ? th->dim : 0x000000), 0);
}

static void rt_press(void)
{
    if (rt.state == RT_IDLE || rt.state == RT_SHOW) { /* a new round */
        rt.state = RT_WAIT, rt.go_at = lv_tick_get() + 1500 + lv_rand(0, 2500);
        rt_paint(th->bg, tr(TX_RT_WAIT), tr(TX_RT_WHEN_GREEN));
    } else if (rt.state == RT_WAIT) { /* too soon */
        rt.state = RT_SHOW;
        snprintf(rt.report, sizeof rt.report, "early");
        rt_paint(0xFF453A, tr(TX_RT_EARLY), tr(TX_RT_AGAIN));
        voice_say(VOICE_HMPH);
    } else { /* RT_GO: the time */
        int ms = (int)lv_tick_elaps(rt.shown_at);
        bool record = !scores.reaction || ms < scores.reaction;
        if (record) scores.reaction = (uint16_t)(ms > 0 ? ms : 1), scores_keep();
        rt.state = RT_SHOW;
        snprintf(rt.report, sizeof rt.report, "%d", ms);
        lv_label_set_text_fmt(rt.num, "%d", ms);
        char hint[40];
        snprintf(hint, sizeof hint, "%s%s", rt_word(ms), record ? tr(TX_RT_RECORD) : "");
        rt_paint(th->bg, NULL, hint);
        if (record) bib_game(BIB_GAME_RECORD), voice_say(VOICE_HAPPY);
    }
}

static void rt_tick(lv_timer_t *t)
{
    (void)t;
    if (rt.state != RT_WAIT || (int32_t)(lv_tick_get() - rt.go_at) < 0) return;
    rt.state = RT_GO, rt.shown_at = lv_tick_get(); /* from here: the screen turns green this frame */
    rt_paint(0x30D158, tr(TX_RT_GO), "");
}

static void rt_touch(lv_event_t *e) { (void)e; if (rt.state == RT_GO || !shell_on_handle()) rt_press(); } /* on the press itself, not the release: no lost ms */
static bool rt_button(int id) { if (id != BIB_BTN_PWR) return false; rt_press(); return true; }
static void rt_close(void) { if (rt.timer) lv_timer_delete(rt.timer), rt.timer = NULL; }

static void rt_open(lv_obj_t *scr)
{
    memset(&rt, 0, sizeof rt);
    rt.flash = th_box(scr, 0, 0, SCR, SCR, 0, th->bg); /* a plain fill: fast to paint, unlike a big circle */
    lv_obj_add_flag(rt.flash, LV_OBJ_FLAG_HIDDEN);
    rt.word = th_text(scr, th->title, th->text, "");
    lv_obj_align(rt.word, LV_ALIGN_CENTER, 0, -24);
    rt.num = th_text(scr, th->digits, th->text, "");
    lv_obj_align(rt.num, LV_ALIGN_CENTER, 0, -40);
    rt.unit = th_text(scr, th->small, th->dim, tr(TX_MS));
    lv_obj_align(rt.unit, LV_ALIGN_CENTER, 0, 28);
    rt.hint = th_text(scr, th->small, th->dim, "");
    lv_obj_align(rt.hint, LV_ALIGN_CENTER, 0, 70);
    rt.best = th_text(scr, th->small, th->dim, "");
    lv_obj_align(rt.best, LV_ALIGN_TOP_MID, 0, 372);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, rt_touch, LV_EVENT_PRESSED, NULL);
    rt_paint(th->bg, tr(TX_RT_TITLE), tr(TX_RT_BEGIN));
    rt.timer = lv_timer_create(rt_tick, 5, NULL);
}

const char *apps_reaction_report(void) { return rt.report; }

/* a shake for the toys: the jolt over gravity, with a rest so one shake is one throw */
static bool jolt(float ax, float ay, float az, float dt, float *rest)
{
    float j = fabsf(sqrtf(ax * ax + ay * ay + az * az) - 1);
    if ((*rest -= dt) > 0 || j < 0.7f) return false;
    *rest = 1.0f;
    return true;
}

/* ================= endless noughts and crosses: three marks each, the fourth takes the oldest away ================= */
/* Against Bib (you are X and start, he is O) or with a friend, passing it over. The mark that goes next is shown faint.
   No draws: someone wins sooner or later. */

typedef struct { uint8_t b[9]; int8_t q[2][3]; uint8_t n[2]; } xo_t;

static struct {
    xo_t st;
    lv_obj_t *x[9][2], *o[9], *status, *chips[3];
    lv_timer_t *think, *poll;
    int turn, won, line, mode, wins[3][2]; /* mode 0: with Bib, 1: two on one keychain, 2: with the friend's Bib */
    int round, said;                       /* mode 2: the game being shown, its state last drawn */
    lv_obj_t *ring, *strike;               /* a nought being drawn; the line through the three */
    int inking;                            /* the cell whose mark is being drawn, -1 none */
    lv_point_precise_t ink[2][2], through[2];
} xo;
static lv_point_precise_t xo_diag[2][2] = {{{0, 0}, {48, 48}}, {{48, 0}, {0, 48}}}; /* a cross's strokes */
#define XO_FRIEND 2

static const uint8_t xo_lines[8][3] = {{0, 1, 2}, {3, 4, 5}, {6, 7, 8}, {0, 3, 6}, {1, 4, 7}, {2, 5, 8}, {0, 4, 8}, {2, 4, 6}};

static void xo_place(xo_t *s, int p, int c)
{
    if (s->n[p] == 3) { /* the oldest goes */
        s->b[s->q[p][0]] = 0;
        s->q[p][0] = s->q[p][1], s->q[p][1] = s->q[p][2], s->n[p] = 2;
    }
    s->b[c] = (uint8_t)(p + 1), s->q[p][s->n[p]++] = (int8_t)c;
}

static int xo_line(const xo_t *s, int p) /* the winning line, or -1 */
{
    for (int i = 0; i < 8; i++)
        if (s->b[xo_lines[i][0]] == p + 1 && s->b[xo_lines[i][1]] == p + 1 && s->b[xo_lines[i][2]] == p + 1) return i;
    return -1;
}

static int xo_search(const xo_t *s, int p, int depth) /* the best Bib (1) can force, looking depth moves ahead */
{
    int best = p ? -100 : 100;
    for (int c = 0; c < 9; c++) {
        if (s->b[c]) continue;
        xo_t t = *s;
        xo_place(&t, p, c);
        int v = xo_line(&t, p) >= 0 ? (p ? 50 + depth : -50 - depth) : depth ? xo_search(&t, !p, depth - 1) : 0;
        best = p ? (v > best ? v : best) : (v < best ? v : best);
    }
    return best;
}

static int xo_pick(void)
{
    int moves[9], n = 0, best = -1000, pick = -1;
    for (int c = 0; c < 9; c++) if (!xo.st.b[c]) moves[n++] = c;
    for (int i = n - 1; i > 0; i--) { int j = (int)lv_rand(0, (uint32_t)i), t = moves[i]; moves[i] = moves[j], moves[j] = t; }
    for (int i = 0; i < n; i++) {
        xo_t t = xo.st;
        xo_place(&t, 1, moves[i]);
        if (xo_line(&t, 1) >= 0) return moves[i]; /* a win is never missed */
        int v = xo_search(&t, 0, 4);
        if (v > best) best = v, pick = moves[i];
    }
    if (lv_rand(0, 99) < 20) pick = moves[lv_rand(0, (uint32_t)n - 1)]; /* he is a pet, not a computer: sometimes he slips */
    return pick;
}

static void xo_draw(void)
{
    for (int c = 0; c < 9; c++) {
        int who = xo.st.b[c];
        /* the oldest mark of whoever moves next fades: it is the one that goes */
        bool going = who && xo.won < 0 && xo.st.n[who - 1] == 3 && xo.st.q[who - 1][0] == c && who - 1 == xo.turn;
        bool lit = xo.won >= 0 && xo.line >= 0 && (xo_lines[xo.line][0] == c || xo_lines[xo.line][1] == c || xo_lines[xo.line][2] == c);
        lv_opa_t opa = going ? LV_OPA_30 : xo.won >= 0 && !lit ? LV_OPA_40 : LV_OPA_COVER;
        for (int k = 0; k < 2; k++) lv_obj_set_flag(xo.x[c][k], LV_OBJ_FLAG_HIDDEN, who != 1 || c == xo.inking), lv_obj_set_style_opa(xo.x[c][k], opa, 0);
        lv_obj_set_flag(xo.o[c], LV_OBJ_FLAG_HIDDEN, who != 2 || c == xo.inking), lv_obj_set_style_opa(xo.o[c], opa, 0);
    }
    static const tx_t say[2][4] = {{TX_YOU_WIN, TX_BIB_WINS, TX_YOUR_TURN, TX_BIB_THINKS},
                                          {TX_X_WINS, TX_O_WINS, TX_X_TURN, TX_O_TURN}};
    char s[96];
    if (xo.mode == XO_FRIEND) {
        int state = friend_game_kind() == FRIEND_KIND_XO ? friend_game() : FRIEND_GAME_NONE, me = friend_game_side();
        const char *name = friend_name();
        if (xo.won >= 0) snprintf(s, sizeof s, "%s   %d:%d", tr(xo.won == me ? TX_YOU_WIN : TX_LOSS), xo.wins[2][0], xo.wins[2][1]);
        else if (state == FRIEND_GAME_PLAYING) snprintf(s, sizeof s, "%s", tr(xo.turn == me ? (me ? TX_YOUR_O : TX_YOUR_X) : TX_FRIEND_TURN));
        else if (state == FRIEND_GAME_GONE) snprintf(s, sizeof s, "%s %s", name, friend_game_why());
        else if (state == FRIEND_GAME_INVITING) snprintf(s, sizeof s, tr(TX_WAITING_DOTS), name);
        else snprintf(s, sizeof s, "%s", friend_off() ? friend_off() : tr(TX_INVITE));
    } else
        snprintf(s, sizeof s, "%s   %d:%d", tr(say[xo.mode][xo.won >= 0 ? xo.won : 2 + xo.turn]), xo.wins[xo.mode][0], xo.wins[xo.mode][1]);
    lv_label_set_text(xo.status, th_label(s));
    for (int i = 0; i < 3; i++) {
        if (!xo.chips[i]) continue;
        bool on = i == xo.mode;
        lv_obj_set_style_bg_opa(xo.chips[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(xo.chips[i], on ? 0 : 2, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(xo.chips[i], 0), lv_color_hex(on ? th->bg : th->dim), 0);
    }
}

/* marks are drawn in by a pen: a cross stroke by stroke, a nought round; then the line through the three */
#define XO_INK_MS 240
static void xo_strike(void *l, int32_t v) /* 0..100 % of it */
{
    const uint8_t *w = xo_lines[xo.line];
    int dx = (w[2] % 3 - w[0] % 3) * 48, dy = (w[2] / 3 - w[0] / 3) * 48; /* half the way from the first to the last */
    dx += dx / 3, dy += dy / 3; /* a little past them */
    int mx = SCR / 2 - 96 + w[1] % 3 * 96, my = SCR / 2 - 96 + w[1] / 3 * 96, ox = LV_ABS(dx), oy = LV_ABS(dy);
    lv_obj_set_pos(l, mx - ox, my - oy);
    xo.through[0] = (lv_point_precise_t){ox - dx, oy - dy};
    xo.through[1] = (lv_point_precise_t){ox - dx + dx * 2 * v / 100, oy - dy + dy * 2 * v / 100};
    lv_line_set_points(l, xo.through, 2);
}

static void xo_inked(void) /* the mark is whole */
{
    int c = xo.inking;
    if (c < 0) return;
    xo.inking = -1;
    lv_anim_delete(&xo, NULL);
    for (int k = 0; k < 2; k++) lv_line_set_points(xo.x[c][k], xo_diag[k], 2);
    lv_obj_add_flag(xo.ring, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_flag(xo.o[c], LV_OBJ_FLAG_HIDDEN, xo.st.b[c] != 2);
    if (xo.line < 0) return;
    lv_obj_set_style_line_color(xo.strike, lv_color_hex(xo.won ? th->accent : th->text), 0);
    xo_strike(xo.strike, 0);
    lv_obj_remove_flag(xo.strike, LV_OBJ_FLAG_HIDDEN);
    th_move(xo.strike, xo_strike, 0, 100, 260);
}

static void xo_ink(void *var, int32_t v) /* 0..200 */
{
    (void)var;
    int c = xo.inking;
    for (int k = 0; k < 2; k++) {
        int part = LV_CLAMP(0, v - 100 * k, 100);
        for (int e = 0; e < 2; e++) {
            const lv_point_precise_t *d = xo_diag[k];
            xo.ink[k][e] = (lv_point_precise_t){d[0].x + (d[1].x - d[0].x) * part * e / 100, d[0].y + (d[1].y - d[0].y) * part * e / 100};
        }
        lv_line_set_points(xo.x[c][k], xo.ink[k], 2);
        lv_obj_set_flag(xo.x[c][k], LV_OBJ_FLAG_HIDDEN, xo.st.b[c] != 1 || !part);
    }
    lv_arc_set_angles(xo.ring, 0, v * 360 / 200);
}
static void xo_ink_done(lv_anim_t *a) { (void)a; xo_inked(); }

static void xo_put(int p, int c)
{
    xo_inked(); /* the one before, if it is still being drawn */
    xo_place(&xo.st, p, c);
    xo.inking = c;
    lv_obj_set_pos(xo.ring, SCR / 2 - 144 + c % 3 * 96 + 48 - 28, SCR / 2 - 144 + c / 3 * 96 + 48 - 28);
    lv_obj_set_flag(xo.ring, LV_OBJ_FLAG_HIDDEN, p != 1);
    th_move((lv_obj_t *)&xo, xo_ink, 0, 200, XO_INK_MS); /* its own variable: marks before it stay as they are */
    lv_anim_set_completed_cb(lv_anim_get(&xo, xo_ink), xo_ink_done);
}

static void xo_end(int p)
{
    xo.won = p, xo.line = xo_line(&xo.st, p);
    bool duo = xo.mode == XO_FRIEND;
    fx_peek(lv_obj_get_screen(xo.status), duo ? (p == friend_game_side() ? BIB_HAPPY : BIB_SAD) : xo.mode || p ? BIB_HAPPY : BIB_INDIGNANT,
            FX_PEEK_Y);
    if (xo.mode == XO_FRIEND) { /* the score is mine : the friend's */
        bool mine = p == friend_game_side();
        xo.wins[2][!mine]++;
        bib_react(mine ? BIB_HAPPY : BIB_SAD, 2.5f, mine ? "won" : "lost");
        return;
    }
    xo.wins[xo.mode][p]++;
    if (xo.mode) { voice_say(VOICE_HAPPY); return; }
    bib_game(p ? BIB_GAME_WON : BIB_GAME_LOST); /* smug for a while, or pouting: either way it was playing with you */
}

static void xo_bib(lv_timer_t *t)
{
    (void)t;
    xo.think = NULL;
    xo_put(1, xo_pick());
    voice_say(VOICE_TICK);
    if (xo_line(&xo.st, 1) >= 0) xo_end(1);
    else xo.turn = 0;
    xo_draw();
}

static void xo_new(void)
{
    xo.line = -1;
    xo_inked();
    lv_obj_add_flag(xo.strike, LV_OBJ_FLAG_HIDDEN);
    memset(&xo.st, 0, sizeof xo.st);
    xo.turn = 0, xo.won = -1;
    xo_draw();
}

static void xo_tap(lv_event_t *e)
{
    (void)e;
    if (xo.mode == XO_FRIEND) {
        int state = friend_game_kind() == FRIEND_KIND_XO ? friend_game() : FRIEND_GAME_NONE;
        if (state != FRIEND_GAME_PLAYING || xo.won >= 0) { /* over, or he left: a tap asks for another */
            if (state != FRIEND_GAME_INVITING) friend_game_invite(FRIEND_KIND_XO), xo_new();
            return;
        }
        if (xo.turn != friend_game_side()) return;
    }
    if (xo.won >= 0) { xo_new(); return; }
    if (xo.turn && !xo.mode) return; /* Bib's move */
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int cx = (p.x - (SCR / 2 - 144)) / 96, cy = (p.y - (SCR / 2 - 144)) / 96;
    if (p.x < SCR / 2 - 144 || p.y < SCR / 2 - 144 || cx > 2 || cy > 2) return;
    int c = cy * 3 + cx;
    if (xo.st.b[c]) return;
    int me = xo.mode ? xo.turn : 0;
    xo_put(me, c);
    if (xo.mode == XO_FRIEND) friend_game_moved(c);
    voice_say(VOICE_TICK);
    if (xo_line(&xo.st, me) >= 0) xo_end(me);
    else if (xo.mode) xo.turn = !xo.turn; /* hand it over */
    else xo.turn = 1, xo.think = lv_timer_create(xo_bib, 550, NULL), lv_timer_set_repeat_count(xo.think, 1);
    xo_draw();
}

static void xo_stop_think(void);
/* with the friend: his marks come in, games begin and end */
static void xo_poll(lv_timer_t *t)
{
    (void)t;
    if (xo.mode != XO_FRIEND && friend_game_on(FRIEND_KIND_XO)) { /* his invitation taken while this was open */
        xo_stop_think();
        xo.mode = XO_FRIEND, xo.said = -1, xo.round = -1;
    }
    if (xo.mode != XO_FRIEND) return;
    int state = friend_game_kind() == FRIEND_KIND_XO ? friend_game() : FRIEND_GAME_NONE, c = friend_game_take();
    bool draw = state != xo.said;
    xo.said = state;
    if (friend_game_round() != xo.round) {
        xo.round = friend_game_round();
        xo_new();
    }
    if (c >= 0 && c < 9 && xo.won < 0 && !xo.st.b[c]) {
        int other = !friend_game_side();
        xo_put(other, c);
        voice_say(VOICE_TICK);
        if (xo_line(&xo.st, other) >= 0) xo_end(other);
        else xo.turn = !other;
        draw = true;
    }
    if (draw) xo_draw();
}

static void xo_stop_think(void)
{
    if (xo.think) lv_timer_delete(xo.think), xo.think = NULL;
}

static void xo_close(void)
{
    xo_stop_think();
    lv_anim_delete(&xo, NULL);
    if (xo.poll) lv_timer_delete(xo.poll), xo.poll = NULL;
    if (xo.mode == XO_FRIEND && friend_game_kind() == FRIEND_KIND_XO) friend_game_leave();
}

const char *apps_xo_report(void) /* the board row by row: . X O, then whose turn */
{
    static char r[12];
    for (int c = 0; c < 9; c++) r[c] = ".XO"[xo.st.b[c]];
    r[9] = (char)('0' + xo.turn), r[10] = 0;
    return r;
}

static void xo_mode(lv_event_t *e)
{
    int mode = (int)(intptr_t)lv_event_get_user_data(e);
    xo_stop_think();
    if (xo.mode == XO_FRIEND && mode != XO_FRIEND) friend_game_leave();
    xo.mode = mode;
    if (mode == XO_FRIEND && !friend_game_on(FRIEND_KIND_XO)) friend_game_invite(FRIEND_KIND_XO);
    xo_new();
}

static void xo_open(lv_obj_t *scr)
{
    int x0 = SCR / 2 - 144, y0 = SCR / 2 - 144;
    uint32_t o_ink = th->accent;
    for (int i = 1; i < 3; i++) { /* the grid */
        th_box(scr, x0 + i * 96 - 2, y0 + 10, 4, 288 - 20, 2, th->faint);
        th_box(scr, x0 + 10, y0 + i * 96 - 2, 288 - 20, 4, 2, th->faint);
    }
    for (int c = 0; c < 9; c++) {
        int cx = x0 + c % 3 * 96 + 48, cy = y0 + c / 3 * 96 + 48;
        for (int k = 0; k < 2; k++) {
            lv_obj_t *l = xo.x[c][k] = lv_line_create(scr);
            lv_line_set_points(l, xo_diag[k], 2);
            lv_obj_set_style_line_width(l, 8, 0);
            lv_obj_set_style_line_rounded(l, th->radius > 0, 0);
            lv_obj_set_style_line_color(l, lv_color_hex(th->text), 0);
            lv_obj_set_pos(l, cx - 24, cy - 24);
        }
        lv_obj_t *o = xo.o[c] = th_box(scr, cx - 28, cy - 28, 56, 56, th->radius ? LV_RADIUS_CIRCLE : 0, th->bg);
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(o, 8, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(o_ink), 0);
    }
    xo.inking = -1;
    xo.ring = lv_arc_create(scr);
    lv_obj_set_size(xo.ring, 56, 56);
    lv_arc_set_bg_angles(xo.ring, 0, 0);
    lv_arc_set_rotation(xo.ring, 270);
    lv_obj_set_style_arc_opa(xo.ring, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(xo.ring, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(xo.ring, lv_color_hex(o_ink), LV_PART_INDICATOR);
    lv_obj_set_style_opa(xo.ring, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_remove_flag(xo.ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(xo.ring, LV_OBJ_FLAG_HIDDEN);
    xo.strike = lv_line_create(scr);
    lv_obj_set_style_line_width(xo.strike, 6, 0);
    lv_obj_set_style_line_rounded(xo.strike, true, 0);
    lv_obj_add_flag(xo.strike, LV_OBJ_FLAG_HIDDEN);
    xo.status = th_text_at(scr, th->small, th->dim, "", -1, 44);
    /* who you play with: Bib or a friend */
    lv_obj_t *row = lv_obj_create(scr);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 374);
    /* a third choice once a friend's Bib is known: it asks him to play (shorter words then: the screen is round) */
    bool known = *friend_name();
    const char *names[3] = {tr(known ? TX_BIB_LC : TX_WITH_BIB), tr(known ? TX_TOGETHER : TX_WITH_FRIEND), friend_name()};
    xo.chips[2] = NULL;
    if (friend_game_on(FRIEND_KIND_XO)) xo.mode = XO_FRIEND; /* the invitation was taken */
    else if (xo.mode == XO_FRIEND) xo.mode = 0;
    for (int i = 0; i < (known ? 3 : 2); i++) {
        lv_obj_t *c = xo.chips[i] = lv_obj_create(row);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(c, 12, 0);
        lv_obj_set_style_pad_ver(c, 6, 0);
        lv_obj_set_style_radius(c, th->radius, 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(th->accent), 0);
        lv_obj_set_style_border_color(c, lv_color_hex(th->faint), 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, xo_mode, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *name = th_text(c, th->tiny_bold, th->dim, names[i]);
        lv_obj_set_style_max_width(name, known ? 80 : 130, 0); /* two of them have the room for more */
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        lv_obj_set_height(name, lv_font_get_line_height(th->tiny_bold));
    }
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, xo_tap, LV_EVENT_CLICKED, NULL);
    xo.round = friend_game_round(), xo.said = -1;
    xo.poll = lv_timer_create(xo_poll, 100, NULL);
    xo_new();
}

/* ================= the magic 8 ball: shake it or tap, a triangle floats up with the answer ================= */

#define EIGHT_SAYS 20 /* TX_EIGHT_1... in a row */

static struct {
    lv_obj_t *ball, *eight, *tri, *says, *hint;
    lv_draw_buf_t *tri_buf;
    float rest;
    bool asking;
} e8;

static void e8_shake_exec(void *o, int32_t v) /* the ball rocks, less and less */
{
    lv_obj_set_style_translate_x(o, (int32_t)(sinf(v * 0.05f) * (1000 - v) / 60), 0);
}

static void e8_float_exec(void *o, int32_t v) /* up out of the dark liquid */
{
    lv_obj_set_style_opa(o, (lv_opa_t)(v * 255 / 1000), 0);
    lv_obj_set_style_translate_y(o, (1000 - v) / 50, 0);
}

static void e8_shown(lv_anim_t *a) { (void)a; e8.asking = false; }

static void e8_reveal(lv_anim_t *a)
{
    (void)a;
    lv_obj_add_flag(e8.eight, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(e8.says, th_label(tr((tx_t)(TX_EIGHT_1 + lv_rand(0, EIGHT_SAYS - 1)))));
    lv_obj_remove_flag(e8.tri, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t b;
    lv_anim_init(&b);
    lv_anim_set_var(&b, e8.tri);
    lv_anim_set_exec_cb(&b, e8_float_exec);
    lv_anim_set_values(&b, 0, 1000);
    lv_anim_set_duration(&b, 1400);
    lv_anim_set_path_cb(&b, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&b, e8_shown);
    lv_anim_start(&b);
}

static void e8_ask(void)
{
    if (e8.asking) return;
    e8.asking = true;
    lv_obj_add_flag(e8.hint, LV_OBJ_FLAG_HIDDEN); /* read: not over the answer */
    lv_obj_add_flag(e8.tri, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(e8.eight, LV_OBJ_FLAG_HIDDEN);
    voice_say(VOICE_HM);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, e8.eight); /* only the white disc rocks: moving the whole window redraws all of it */
    lv_anim_set_exec_cb(&a, e8_shake_exec);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 700);
    lv_anim_set_completed_cb(&a, e8_reveal);
    lv_anim_start(&a);
}

static void e8_tap(lv_event_t *e) { (void)e; e8_ask(); }
static bool e8_button(int id) { if (id != BIB_BTN_PWR) return false; e8_ask(); return true; }
static void e8_imu(float ax, float ay, float az, float dt) { if (jolt(ax, ay, az, dt, &e8.rest)) e8_ask(); }

static void e8_close(void)
{
    lv_anim_delete(e8.eight, e8_shake_exec);
    lv_anim_delete(e8.tri, e8_float_exec);
    e8.asking = false;
}

static float edge(float px, float py, float x1, float y1, float x2, float y2) /* signed distance, inside positive */
{
    return ((x2 - x1) * (py - y1) - (y2 - y1) * (px - x1)) / hypotf(x2 - x1, y2 - y1);
}

static void e8_open(lv_obj_t *scr)
{
    e8.rest = 0.5f, e8.asking = false;
    /* the window of the ball: a dark disc; the triangle of the die inside, point down, drawn once */
    lv_obj_t *b = e8.ball = th_box(scr, SCR / 2 - 190, SCR / 2 - 190, 380, 380, LV_RADIUS_CIRCLE, 0x0A0A1E);
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x1E1E3C), 0);
    lv_obj_t *disc = e8.eight = th_box(b, 190 - 80, 190 - 80, 160, 160, LV_RADIUS_CIRCLE, 0xF2F2F2);
    lv_obj_t *n8 = th_text(disc, th->digits, 0x0A0A1E, "8");
    lv_obj_center(n8);
    const int tw = 300, tht = 250;
    if (!e8.tri_buf) {
        e8.tri_buf = lv_draw_buf_create(tw, tht, LV_COLOR_FORMAT_ARGB8888, 0);
        uint32_t *px = (uint32_t *)e8.tri_buf->data;
        for (int y = 0; y < tht; y++)
            for (int x = 0; x < tw; x++) { /* inside all three edges, antialiased by the nearest one */
                float d = fminf(edge(x + 0.5f, y + 0.5f, 2, 2, tw - 2, 2), fminf(edge(x + 0.5f, y + 0.5f, tw - 2, 2, tw / 2.0f, tht - 2),
                                                                             edge(x + 0.5f, y + 0.5f, tw / 2.0f, tht - 2, 2, 2)));
                float a = d > 1 ? 1 : d < 0 ? 0 : d;
                px[(size_t)y * (e8.tri_buf->header.stride / 4) + x] = (uint32_t)(a * 255) << 24 | 0x2B3BBF;
            }
    }
    e8.tri = lv_image_create(b);
    lv_image_set_src(e8.tri, e8.tri_buf);
    lv_obj_align(e8.tri, LV_ALIGN_CENTER, 0, 12);
    e8.says = th_text(e8.tri, th->small, 0xFFFFFF, "");
    lv_obj_set_width(e8.says, 190);
    lv_label_set_long_mode(e8.says, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(e8.says, 2, 0);
    lv_obj_align(e8.says, LV_ALIGN_TOP_MID, 0, 26);
    lv_obj_add_flag(e8.tri, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, e8_tap, LV_EVENT_CLICKED, NULL);
    e8.hint = how_to(scr, tr(TX_EIGHT_HELP), -1);
}

/* ================= heads or tails: tossed up, turning over, lands on one side ================= */

static struct {
    lv_obj_t *coin, *heads, *tails, *eyes[2], *word, *tally;
    int face, turns, count[2];
    float rest;
    bool flying;
} cn;

static void cn_show(int face)
{
    lv_obj_set_flag(cn.heads, LV_OBJ_FLAG_HIDDEN, face != 0);
    lv_obj_set_flag(cn.tails, LV_OBJ_FLAG_HIDDEN, face != 1);
}

static void cn_exec(void *o, int32_t v)
{
    (void)o;
    float t = v / 1000.0f, th_ = t * cn.turns * 3.14159f;
    /* up and down in an arc while it turns over: seen edge-on it is a thin line, past that the other side.
       Squashed by its height, not a transform: a transform draws the coin into a layer every frame (~50 ms on the board) */
    float k = fmaxf(0.06f, fabsf(cosf(th_)));
    int h = (int)(200 * k);
    lv_obj_set_height(cn.coin, h);
    lv_obj_set_y(cn.coin, SCR / 2 - 20 - h / 2 - (int32_t)(120 * 4 * t * (1 - t)));
    for (int i = 0; i < 2; i++) lv_obj_set_height(cn.eyes[i], (int32_t)fmaxf(2, 46 * k)), lv_obj_set_y(cn.eyes[i], (int32_t)(70 * k));
    lv_obj_set_flag(cn.tails, LV_OBJ_FLAG_HIDDEN, true);
    int face = (cn.face + (int)((th_ + 1.5708f) / 3.14159f)) & 1;
    lv_obj_set_flag(cn.heads, LV_OBJ_FLAG_HIDDEN, face != 0);
    lv_obj_set_flag(cn.tails, LV_OBJ_FLAG_HIDDEN, face != 1 || k < 0.6f); /* the one only once it reads */
    if (face == 1) lv_obj_center(cn.tails);
}

static void cn_landed(lv_anim_t *a)
{
    (void)a;
    cn.face = (cn.face + cn.turns) & 1, cn.flying = false;
    cn_exec(NULL, 1000);
    cn_show(cn.face);
    cn.count[cn.face]++;
    lv_label_set_text(cn.word, th_label(tr(cn.face ? TX_TAILS : TX_HEADS)));
    char s[48];
    snprintf(s, sizeof s, tr(TX_COIN_COUNT), cn.count[0], cn.count[1]);
    lv_label_set_text(cn.tally, th_label(s));
    voice_say(VOICE_TICK);
}

static void cn_toss(void)
{
    if (cn.flying) return;
    cn.flying = true, cn.turns = (int)lv_rand(7, 12);
    lv_label_set_text(cn.word, "");
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &cn);
    lv_anim_set_exec_cb(&a, cn_exec);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 1300);
    lv_anim_set_completed_cb(&a, cn_landed);
    lv_anim_start(&a);
}

static void cn_tap(lv_event_t *e) { (void)e; cn_toss(); }
static bool cn_button(int id) { if (id != BIB_BTN_PWR) return false; cn_toss(); return true; }
static void cn_imu(float ax, float ay, float az, float dt) { if (jolt(ax, ay, az, dt, &cn.rest)) cn_toss(); }
static void cn_close(void) { lv_anim_delete(&cn, cn_exec), cn.flying = false; }

static void cn_open(lv_obj_t *scr)
{
    cn.rest = 0.5f, cn.flying = false;
    lv_obj_t *c = cn.coin = th_box(scr, SCR / 2 - 100, SCR / 2 - 120, 200, 200, LV_RADIUS_CIRCLE, 0xD9A441);
    lv_obj_set_style_border_width(c, 10, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(0xB07F2A), 0);
    /* heads: Bib's own face; tails: a one */
    cn.heads = th_box(c, 0, 0, 200, 200, 0, 0);
    lv_obj_set_style_bg_opa(cn.heads, LV_OPA_TRANSP, 0);
    for (int i = 0; i < 2; i++) cn.eyes[i] = th_box(cn.heads, 56 + i * 56, 70, 32, 46, LV_RADIUS_CIRCLE, 0x7A5517);
    cn.tails = th_text(c, th->digits, 0x7A5517, "1");
    lv_obj_center(cn.tails);
    cn_show(cn.face);
    cn.word = th_text(scr, th->body, th->text, "");
    lv_obj_align(cn.word, LV_ALIGN_TOP_MID, 0, 330);
    cn.tally = th_text(scr, th->tiny, th->dim, "");
    lv_obj_align(cn.tally, LV_ALIGN_TOP_MID, 0, 374);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, cn_tap, LV_EVENT_CLICKED, NULL);
    how_to(scr, tr(TX_COIN_HELP), 60);
}

/* ================= dice: a D&D set in a cup ================= */
/* Looking down into a cup: x right, y down, d the depth below the rim (into the screen); faces toward you have normals
   with z < 0. Nearer is bigger: scale = (F + D_REST) / (F + d). Each die is a convex polyhedron drawn by hand into its
   own ARGB image while it moves (orthographic, flat-shaded faces with a bevel). The numbers are masks drawn once from
   the UI's font and mapped onto the faces; the d6 keeps its pips. Pick the die in the picker; a shake, a tap or the
   top button throws. Under the cup: how many throws of this die and their sum (a tap there starts it over). */

#define DIE_H 40.0f      /* px per die unit at rest on the floor */
#define DIE_R 1.6f       /* every die's corners lie on this sphere, die units */
#define DIE_IMG 248
#define CUP_F 300.0f     /* perspective */
#define CUP_FLOOR 260.0f /* the floor's depth */
#define D_REST (CUP_FLOOR - DIE_H)
#define CUP_R 165.0f     /* the wall */
#define DICE_MAX 2 /* one die; the d100 is two */
#define DM_W 72          /* a number's mask */
#define DM_H 56
#define THUMB 84         /* a die in the picker */
enum { DC_SHOW, DC_FALL, DC_REST, DC_RISE };
enum { DK_D4, DK_D6, DK_D8, DK_D10, DK_D12, DK_D20, DK_D100, DK_COUNT }; /* what you pick; d100 is two d10s */
enum { SH_D4, SH_D6, SH_D8, SH_D10, SH_D12, SH_D20, SH_COUNT };          /* the shapes */
static const char *const dk_name[DK_COUNT] = {"d4", "d6", "d8", "d10", "d12", "d20", "d100"};

typedef struct {
    int nv, nf;
    float v[20][3], n[20][3], c[20][3], up[20][3]; /* corners; per face: its normal, middle, and the number's up */
    uint8_t fv[20][5], fn[20], val[20], vval[20];  /* per face: corners in order, how many, its number; d4: per corner */
    float cdir[20][3][2];                          /* d4: each face's corners as directions in its (right, up) plane */
    uint8_t cvert[20][3];
    float glyph;                                   /* the numbers' height, die units */
} shape_t;
static shape_t *shapes; /* malloc'd: over 2 KB, so in PSRAM on the board */

static struct { lv_draw_buf_t *buf; float cx, cy, w, h; } dmask[31]; /* 0..20, then "00".."90"; where the ink is */
static const lv_font_t *dmask_font;
static lv_draw_buf_t *dthumb[DK_COUNT], *dbuf[DICE_MAX], *dshadow[16]; /* dshadow: soft blobs, 8 px apart in size */
static bool dthumbs_drawn;

typedef struct {
    float x, y, d, vx, vy, vd, w[3], R[3][3], t, from[3], to[3];
    int phase, ext, kind, result; /* result: the face (d4: the corner) on top */
    bool dirty, units;            /* units: the d100's second die, 0..9 */
    lv_obj_t *img, *shadow;
    lv_draw_buf_t *buf;
} die_t;

static struct {
    die_t die[DICE_MAX];
    int n;
    lv_obj_t *scr, *chip, *picker, *tally, *tally_text, *tally_list;
    lv_timer_t *timer;
    float rest;
    bool pending; /* thrown: the result comes when they all show */
    int tally_n, tally_sum, tally_kind, hist[4]; /* this die's throws: how many, their sum, the last four (newest last) */
    char report[48], timing[64];
    uint32_t t_throw, steps, draw_ms, rr; /* the last roll: when it was thrown, frames, time drawing; rr: whose turn */
} dc;
static struct { int kind; } dc_sel = {DK_D6}; /* what the picker last chose: a d6 to start */

static float v3dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void v3norm(float *a)
{
    float l = sqrtf(v3dot(a, a));
    if (l > 0) a[0] /= l, a[1] /= l, a[2] /= l;
}
static void v3cross(const float *a, const float *b, float *o)
{
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}

/* a convex shape from its corners and its faces' directions: each face is the corners furthest along its normal */
static void sh_make(shape_t *s, int nv, const float (*v)[3], int nf, const float (*n)[3], float glyph)
{
    memset(s, 0, sizeof *s);
    s->nv = nv, s->nf = nf, s->glyph = glyph;
    float r = 0;
    for (int i = 0; i < nv; i++) r = fmaxf(r, sqrtf(v3dot(v[i], v[i])));
    for (int i = 0; i < nv; i++)
        for (int k = 0; k < 3; k++) s->v[i][k] = v[i][k] * DIE_R / r;
    for (int f = 0; f < nf; f++) {
        float *nn = s->n[f], c[3] = {0, 0, 0}, best = -1e9f;
        memcpy(nn, n[f], sizeof s->n[f]);
        v3norm(nn);
        for (int i = 0; i < nv; i++) best = fmaxf(best, v3dot(s->v[i], nn));
        uint8_t idx[5];
        int k = 0;
        for (int i = 0; i < nv && k < 5; i++)
            if (v3dot(s->v[i], nn) > best - 1e-3f) {
                idx[k++] = (uint8_t)i;
                for (int j = 0; j < 3; j++) c[j] += s->v[i][j];
            }
        for (int j = 0; j < 3; j++) c[j] /= k;
        memcpy(s->c[f], c, sizeof c);
        /* round the normal in order */
        float e1[3] = {s->v[idx[0]][0] - c[0], s->v[idx[0]][1] - c[1], s->v[idx[0]][2] - c[2]}, e2[3], ang[5];
        v3norm(e1);
        v3cross(nn, e1, e2);
        for (int i = 0; i < k; i++) {
            float d[3] = {s->v[idx[i]][0] - c[0], s->v[idx[i]][1] - c[1], s->v[idx[i]][2] - c[2]};
            ang[i] = atan2f(v3dot(d, e2), v3dot(d, e1));
        }
        for (int i = 1; i < k; i++)
            for (int j = i; j > 0 && ang[j] < ang[j - 1]; j--) {
                float ta = ang[j];
                uint8_t ti = idx[j];
                ang[j] = ang[j - 1], idx[j] = idx[j - 1], ang[j - 1] = ta, idx[j - 1] = ti;
            }
        memcpy(s->fv[f], idx, (size_t)k);
        s->fn[f] = (uint8_t)k;
    }
}

/* numbers (opposite faces add up to n + 1; the d10's 0..9 to 9) and which way each number reads */
static void sh_finish(shape_t *s, int sh)
{
    if (sh == SH_D4)
        for (int i = 0; i < s->nv; i++) s->vval[i] = (uint8_t)(i + 1);
    else {
        uint32_t done = 0;
        int k = 0, first = sh == SH_D10 ? 0 : 1, top = sh == SH_D10 ? 9 : s->nf + 1;
        for (int f = 0; f < s->nf; f++) {
            if (done >> f & 1) continue;
            int g = f;
            for (int j = 0; j < s->nf; j++)
                if (v3dot(s->n[f], s->n[j]) < -0.99f) g = j;
            s->val[f] = (uint8_t)(first + k), s->val[g] = (uint8_t)(top - first - k);
            done |= 1u << f | 1u << g, k++;
        }
    }
    for (int f = 0; f < s->nf; f++) {
        const float *c = s->c[f], *a = s->v[s->fv[f][0]], *b = s->v[s->fv[f][1]];
        float u[3] = {0, 0, 0};
        if (sh == SH_D6) /* toward an edge: the pips run square to it */
            for (int j = 0; j < 3; j++) u[j] = (a[j] + b[j]) / 2 - c[j];
        else if (sh == SH_D10) { /* toward the kite's far point */
            float far = -1;
            for (int i = 0; i < s->fn[f]; i++) {
                const float *p = s->v[s->fv[f][i]];
                float d[3] = {p[0] - c[0], p[1] - c[1], p[2] - c[2]}, l = v3dot(d, d);
                if (l > far) far = l, memcpy(u, d, sizeof u);
            }
        } else
            for (int j = 0; j < 3; j++) u[j] = a[j] - c[j];
        float along = v3dot(u, s->n[f]);
        for (int j = 0; j < 3; j++) u[j] -= along * s->n[f][j];
        v3norm(u);
        memcpy(s->up[f], u, sizeof u);
        if (sh != SH_D4) continue;
        float rt[3];
        v3cross(u, s->n[f], rt);
        for (int j = 0; j < 3; j++) {
            const float *p = s->v[s->fv[f][j]];
            float d[3] = {p[0] - c[0], p[1] - c[1], p[2] - c[2]}, x = v3dot(d, rt), y = v3dot(d, u), l = hypotf(x, y);
            s->cdir[f][j][0] = x / l, s->cdir[f][j][1] = y / l, s->cvert[f][j] = s->fv[f][j];
        }
    }
}

static void shapes_init(void)
{
    if (shapes) return;
    shapes = malloc(sizeof(shape_t) * SH_COUNT);
    LV_ASSERT_MALLOC(shapes);
    const float p = 1.6180340f, q = 0.6180340f, z = 0.1056f, c36 = 0.8090170f;
    float cube[8][3], axes[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    float dode[20][3], ico[12][3], t4[4][3] = {{1, 1, 1}, {1, -1, -1}, {-1, 1, -1}, {-1, -1, 1}}, n4[4][3];
    int k = 0, m = 0;
    for (int i = 0; i < 8; i++) cube[i][0] = i & 1 ? -1 : 1, cube[i][1] = i & 2 ? -1 : 1, cube[i][2] = i & 4 ? -1 : 1;
    for (int i = 0; i < 8; i++) memcpy(dode[k++], cube[i], sizeof cube[i]);
    for (int a = -1; a <= 1; a += 2)
        for (int b = -1; b <= 1; b += 2) {
            float d1[3] = {0, a * q, b * p}, d2[3] = {a * q, b * p, 0}, d3[3] = {a * p, 0, b * q};
            memcpy(dode[k++], d1, sizeof d1), memcpy(dode[k++], d2, sizeof d2), memcpy(dode[k++], d3, sizeof d3);
            float i1[3] = {0, a * p, (float)b}, i2[3] = {a * p, (float)b, 0}, i3[3] = {(float)a, 0, b * p}; /* the dodecahedron's dual */
            memcpy(ico[m++], i1, sizeof i1), memcpy(ico[m++], i2, sizeof i2), memcpy(ico[m++], i3, sizeof i3);
        }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 3; j++) n4[i][j] = -t4[i][j];
    /* the d10: a pentagonal trapezohedron; the apex height that makes its kites flat */
    float h = z * (1 + c36) / (1 - c36), a = c36 / (h - z), v10[12][3] = {{0, 0, h}, {0, 0, -h}}, n10[10][3];
    for (int i = 0; i < 5; i++) {
        float u = 6.2831853f * i / 5, l = u + 3.1415927f / 5;
        v10[2 + i][0] = cosf(u), v10[2 + i][1] = sinf(u), v10[2 + i][2] = z;
        v10[7 + i][0] = cosf(l), v10[7 + i][1] = sinf(l), v10[7 + i][2] = -z;
        n10[i][0] = cosf(l), n10[i][1] = sinf(l), n10[i][2] = a;
        n10[5 + i][0] = cosf(u + 1.2566371f), n10[5 + i][1] = sinf(u + 1.2566371f), n10[5 + i][2] = -a;
    }
    sh_make(&shapes[SH_D4], 4, (const float (*)[3])t4, 4, (const float (*)[3])n4, 0.42f);
    sh_make(&shapes[SH_D6], 8, (const float (*)[3])cube, 6, (const float (*)[3])axes, 0);
    sh_make(&shapes[SH_D8], 6, (const float (*)[3])axes, 8, (const float (*)[3])cube, 0.6f);
    sh_make(&shapes[SH_D10], 12, (const float (*)[3])v10, 10, (const float (*)[3])n10, 0.5f);
    sh_make(&shapes[SH_D12], 20, (const float (*)[3])dode, 12, (const float (*)[3])ico, 0.56f);
    sh_make(&shapes[SH_D20], 12, (const float (*)[3])ico, 20, (const float (*)[3])dode, 0.4f);
    for (int s = 0; s < SH_COUNT; s++) sh_finish(&shapes[s], s);
}

/* the numbers, once per font: drawn into A8 masks, with where their ink is (6 and 9 underlined) */
static void dmask_build(lv_obj_t *scr)
{
    const lv_font_t *font = th->title;
    if (dmask_font == font) return;
    dmask_font = font;
    lv_obj_t *pen = lv_canvas_create(scr);
    lv_obj_add_flag(pen, LV_OBJ_FLAG_HIDDEN);
    int lh = lv_font_get_line_height(font);
    for (int i = 0; i < 31; i++) {
        char t[4];
        if (i < 21) snprintf(t, sizeof t, "%d", i);
        else snprintf(t, sizeof t, "%d0", i - 21);
        if (!dmask[i].buf) dmask[i].buf = lv_draw_buf_create(DM_W, DM_H, LV_COLOR_FORMAT_A8, 0);
        lv_draw_buf_t *b = dmask[i].buf;
        LV_ASSERT_MALLOC(b);
        lv_draw_buf_clear(b, NULL);
        lv_canvas_set_draw_buf(pen, b);
        lv_layer_t layer;
        lv_canvas_init_layer(pen, &layer);
        lv_draw_label_dsc_t dsc;
        lv_draw_label_dsc_init(&dsc);
        dsc.font = font, dsc.text = t, dsc.color = lv_color_white(), dsc.align = LV_TEXT_ALIGN_CENTER;
        lv_area_t ar = {0, (DM_H - lh) / 2, DM_W - 1, (DM_H - lh) / 2 + lh - 1};
        lv_draw_label(&layer, &dsc, &ar);
        lv_canvas_finish_layer(pen, &layer);
        int x0 = DM_W, x1 = -1, y0 = DM_H, y1 = -1, st = (int)b->header.stride;
        for (int y = 0; y < DM_H; y++)
            for (int x = 0; x < DM_W; x++)
                if (b->data[y * st + x] > 64) x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
        if (x1 < 0) x0 = 0, x1 = DM_W - 1, y0 = 0, y1 = DM_H - 1;
        dmask[i].cx = (x0 + x1 + 1) / 2.0f, dmask[i].cy = (y0 + y1 + 1) / 2.0f, dmask[i].h = (float)(y1 - y0 + 1);
        dmask[i].w = (float)(x1 - x0 + 1);
        if (i == 6 || i == 9) /* which way up: a bar under it */
            for (int y = y1 + 3; y <= y1 + 6 && y < DM_H; y++)
                for (int x = (int)dmask[i].cx - 9; x <= (int)dmask[i].cx + 9; x++)
                    if (x >= 0 && x < DM_W) b->data[y * st + x] = 255;
    }
    lv_obj_delete(pen);
}

static inline float dmask_at(int i, float x, float y) /* bilinear, 0..1; nothing outside */
{
    int ix = (int)(x + 64) - 64, iy = (int)(y + 64) - 64;
    if (ix < 0 || iy < 0 || ix >= DM_W - 1 || iy >= DM_H - 1) return 0;
    const lv_draw_buf_t *b = dmask[i].buf;
    int st = (int)b->header.stride;
    const uint8_t *p = b->data + iy * st + ix;
    float fx = x - ix, fy = y - iy, top = p[0] + (p[1] - p[0]) * fx, bot = p[st] + (p[st + 1] - p[st]) * fx;
    return (top + (bot - top) * fy) * (1 / 255.0f);
}

static const shape_t *die_shape(const die_t *dd) { return &shapes[dd->kind == DK_D100 ? SH_D10 : dd->kind]; }
static int die_label(const die_t *dd, int v) { return dd->kind == DK_D100 && !dd->units ? 21 + v : v; }

static void die_rotate(die_t *dd, float ax, float ay, float az, float ang) /* R = rot(axis, ang) * R, axis normalised */
{
    float c = cosf(ang), s = sinf(ang), t = 1 - c;
    float M[3][3] = {{t * ax * ax + c, t * ax * ay - s * az, t * ax * az + s * ay},
                     {t * ax * ay + s * az, t * ay * ay + c, t * ay * az - s * ax},
                     {t * ax * az - s * ay, t * ay * az + s * ax, t * az * az + c}};
    float N[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) N[i][j] = M[i][0] * dd->R[0][j] + M[i][1] * dd->R[1][j] + M[i][2] * dd->R[2][j];
    for (int j = 0; j < 3; j++) { /* keep it a rotation: Gram-Schmidt on the columns */
        for (int k = 0; k < j; k++) {
            float d = N[0][j] * N[0][k] + N[1][j] * N[1][k] + N[2][j] * N[2][k];
            for (int i = 0; i < 3; i++) N[i][j] -= d * N[i][k];
        }
        float l = sqrtf(N[0][j] * N[0][j] + N[1][j] * N[1][j] + N[2][j] * N[2][j]);
        for (int i = 0; i < 3; i++) dd->R[i][j] = N[i][j] / l;
    }
    dd->dirty = true;
}

static void die_world(const die_t *dd, const float *in, float *out)
{
    for (int i = 0; i < 3; i++) out[i] = dd->R[i][0] * in[0] + dd->R[i][1] * in[1] + dd->R[i][2] * in[2];
}

static void die_colors(const die_t *dd, uint32_t *body, uint32_t *ink)
{
    static const uint32_t bodies[DK_COUNT] = {0xD8403A, 0xEEEAE0, 0x3A70D8, 0x30A868, 0x8A52D0, 0xF0A028, 0x20A8B8};
    static const uint32_t inks[DK_COUNT] = {0xFFFFFF, 0x202020, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0x281808, 0xFFFFFF};
    int k = dd->kind == DK_D100 && dd->units ? DK_D10 : dd->kind;
    *body = bodies[k], *ink = inks[k];
}

static const uint16_t dc_pips[7] = {0, 0x010, 0x101, 0x111, 0x145, 0x155, 0x16D}; /* the d6: bits (row * 3 + col) of 3x3 */

static void die_draw(die_t *dd, float H) /* H: px per die unit */
{
    const shape_t *s = die_shape(dd);
    uint32_t *px = (uint32_t *)dd->buf->data;
    int stride = (int)dd->buf->header.stride / 4, size = (int)dd->buf->header.w;
    int c0 = size / 2 - dd->ext - 2, c1 = size / 2 + dd->ext + 2; /* only where the last one was */
    c0 = c0 < 0 ? 0 : c0, c1 = c1 > size ? size : c1;
    for (int y = c0; y < c1; y++) memset(px + y * stride + c0, 0, (size_t)(c1 - c0) * 4);
    dd->ext = (int)(H * DIE_R) + 3;
    uint32_t body, ink;
    die_colors(dd, &body, &ink);
    float half = size / 2.0f, P[20][2], h6 = DIE_R * 0.57735f;
    for (int i = 0; i < s->nv; i++) {
        float w[3];
        die_world(dd, s->v[i], w);
        P[i][0] = half + w[0] * H, P[i][1] = half + w[1] * H;
    }
    for (int f = 0; f < s->nf; f++) {
        float n[3], up[3], rt[3], c[3];
        die_world(dd, s->n[f], n);
        if (n[2] > -0.05f) continue; /* facing away, or edge-on */
        die_world(dd, s->up[f], up);
        die_world(dd, s->c[f], c);
        v3cross(up, n, rt);
        /* px per die unit along the face's right and down: (s, t) on the face from a pixel's offset */
        float cx = half + c[0] * H, cy = half + c[1] * H, Rx = rt[0] * H, Ry = rt[1] * H, Dx = -up[0] * H, Dy = -up[1] * H;
        float det = Rx * Dy - Dx * Ry;
        if (fabsf(det) < 1) continue;
        float id = 1 / det;
        /* the edges as signed distances in px, inside positive */
        int k = s->fn[f];
        float ea[5], eb[5], ec[5], x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (int e = 0; e < k; e++) {
            const float *a = P[s->fv[f][e]], *b = P[s->fv[f][(e + 1) % k]];
            float dx = b[0] - a[0], dy = b[1] - a[1], l = fmaxf(1e-3f, hypotf(dx, dy));
            ea[e] = -dy / l, eb[e] = dx / l, ec[e] = -(ea[e] * a[0] + eb[e] * a[1]);
            if (ea[e] * cx + eb[e] * cy + ec[e] < 0) ea[e] = -ea[e], eb[e] = -eb[e], ec[e] = -ec[e];
            x0 = fminf(x0, a[0]), x1 = fmaxf(x1, a[0]), y0 = fminf(y0, a[1]), y1 = fmaxf(y1, a[1]);
        }
        int X0 = (int)fmaxf(0, x0 - 1), X1 = (int)fminf(size - 1, x1 + 1), Y0 = (int)fmaxf(0, y0 - 1), Y1 = (int)fminf(size - 1, y1 + 1);
        float lit = 0.58f + 0.42f * fmaxf(0, -0.4f * n[0] - 0.5f * n[1] - 0.77f * n[2]); /* a light up and to the left */
        float br = ((body >> 16) & 255) * lit, bg_ = ((body >> 8) & 255) * lit, bb = (body & 255) * lit;
        float ir = (float)((ink >> 16) & 255), ig = (float)((ink >> 8) & 255), ib = (float)(ink & 255);
        uint32_t solid = 0xFF000000u | (uint32_t)br << 16 | (uint32_t)bg_ << 8 | (uint32_t)bb; /* most of a face is just this */
        /* what is on the face: pips, one number, or (d4) a number by each corner */
        uint16_t spots = dd->kind == DK_D6 ? dc_pips[s->val[f]] : 0;
        float scale = sqrtf(fabsf(det)) * h6, r_in = fmaxf(0, 0.19f - 0.5f / scale), r_out = 0.19f + 0.5f / scale;
        int num = dd->kind != DK_D6 && dd->kind != DK_D4 ? die_label(dd, s->val[f]) : -1, cn[3] = {0, 0, 0};
        float kx = num >= 0 ? dmask[num].h / s->glyph : 0, rho = 0.82f, kc[3] = {0, 0, 0};
        float gw = num >= 0 ? (dmask[num].w / 2 + 1) / kx : 0, gh = num >= 0 ? (DM_H / 2.0f) / kx : 0; /* its box on the face */
        if (dd->kind == DK_D4)
            for (int j = 0; j < 3; j++) cn[j] = s->vval[s->cvert[f][j]], kc[j] = dmask[cn[j]].h / s->glyph;
        for (int y = Y0; y <= Y1; y++) {
            /* this row's span inside the face (to half a px out, for the smoothing), and the part of it 3 px in from
               every edge (no smoothing, no bevel: a plain write) */
            float fy = y + 0.5f, r[5], lo = (float)X0, hi = (float)X1, ilo = (float)X0, ihi = (float)X1;
            for (int e = 0; e < k; e++) {
                r[e] = eb[e] * fy + ec[e];
                if (fabsf(ea[e]) < 1e-5f) {
                    if (r[e] <= -0.5f) lo = hi + 1;
                    if (r[e] < 3) ilo = ihi + 1;
                    continue;
                }
                float xo = (-0.5f - r[e]) / ea[e] - 0.5f, xi = (3 - r[e]) / ea[e] - 0.5f;
                if (ea[e] > 0) lo = fmaxf(lo, xo), ilo = fmaxf(ilo, xi);
                else hi = fminf(hi, xo), ihi = fminf(ihi, xi);
            }
            if (lo > hi) continue;
            int xs = (int)ceilf(lo), xe = (int)floorf(hi), is = (int)ceilf(ilo), ie = (int)floorf(ihi);
            xs = xs < X0 ? X0 : xs, xe = xe > X1 ? X1 : xe;
            float fx = xs + 0.5f, ox = fx - cx, oy = fy - cy;
            float sv = (ox * Dy - Dx * oy) * id, tv = (Rx * oy - ox * Ry) * id, ds = Dy * id, dt = -Ry * id;
            uint32_t *row = px + y * stride;
            for (int x = xs; x <= xe; x++, sv += ds, tv += dt) {
                bool inner = x >= is && x <= ie;
                float a = 0;
                if (spots) { /* the nearest of the nine spots, and whether this face has a bib there */
                    float u = sv / h6, v = tv / h6;
                    int cu = u > 0.25f ? 2 : u < -0.25f ? 0 : 1, cv = v > 0.25f ? 2 : v < -0.25f ? 0 : 1;
                    if (spots >> (cv * 3 + cu) & 1) {
                        float pu = u - (cu - 1) * 0.5f, pv = v - (cv - 1) * 0.5f, dd2 = pu * pu + pv * pv;
                        if (dd2 < r_in * r_in) a = 1;
                        else if (dd2 < r_out * r_out) a = fmaxf(0, (0.19f - sqrtf(dd2)) * scale + 0.5f);
                    }
                } else if (num >= 0) {
                    if (fabsf(sv) < gw && fabsf(tv) < gh) a = dmask_at(num, dmask[num].cx + sv * kx, dmask[num].cy + tv * kx);
                } else if (dd->kind == DK_D4) { /* the corner this pixel is nearest: its number, reading toward it */
                    int j = 0;
                    float best = -1e9f;
                    for (int q = 0; q < 3; q++) {
                        float dq = sv * s->cdir[f][q][0] - tv * s->cdir[f][q][1];
                        if (dq > best) best = dq, j = q;
                    }
                    float cxr = s->cdir[f][j][0], cyu = s->cdir[f][j][1], sr = sv - rho * cxr, ur = -tv - rho * cyu;
                    float ls = sr * cyu - ur * cxr, lt = -(sr * cxr + ur * cyu);
                    a = dmask_at(cn[j], dmask[cn[j]].cx + ls * kc[j], dmask[cn[j]].cy + lt * kc[j]);
                }
                if (inner && a <= 0) { row[x] = solid; continue; }
                float de = 3;
                if (!inner)
                    for (int e = 0; e < k; e++) de = fminf(de, ea[e] * (x + 0.5f) + r[e]);
                if (de <= -0.5f) continue;
                float cov = de >= 0.5f ? 1 : de + 0.5f, bev = de < 3 ? 0.74f + 0.26f * fmaxf(0, de) / 3 : 1;
                uint32_t cr = (uint32_t)(br * bev * (1 - a) + ir * a), cg = (uint32_t)(bg_ * bev * (1 - a) + ig * a);
                uint32_t cb = (uint32_t)(bb * bev * (1 - a) + ib * a), na = (uint32_t)(cov * 255);
                if (na < 255) { /* at an edge: over a face drawn before, blend into it */
                    uint32_t old = row[x], oa = old >> 24;
                    if (oa) {
                        cr = (uint32_t)(cr * cov + ((old >> 16) & 255) * (1 - cov));
                        cg = (uint32_t)(cg * cov + ((old >> 8) & 255) * (1 - cov));
                        cb = (uint32_t)(cb * cov + (old & 255) * (1 - cov));
                        na = oa > na ? oa : na;
                    }
                }
                row[x] = na << 24 | cr << 16 | cg << 8 | cb;
            }
        }
    }
    if (dd->img) lv_obj_invalidate(dd->img);
    dd->dirty = false;
}

/* the result candidates: the faces, or the d4's corners (it is read at the top) */
static int die_aims(const die_t *dd) { return dd->kind == DK_D4 ? die_shape(dd)->nv : die_shape(dd)->nf; }
static void die_aim_dir(const die_t *dd, int i, float out[3])
{
    const shape_t *s = die_shape(dd);
    die_world(dd, dd->kind == DK_D4 ? s->v[i] : s->n[i], out);
    v3norm(out);
}
static float die_aim(die_t *dd, int i, float k) /* turn candidate i a share k of the way to you; the angle left */
{
    float w[3];
    die_aim_dir(dd, i, w);
    float ax = -w[1], ay = w[0], s = hypotf(ax, ay), ang = atan2f(s, -w[2]); /* w x (0, 0, -1) */
    if (s > 1e-4f) die_rotate(dd, ax / s, ay / s, 0, ang * k);
    return ang;
}
static float die_square(die_t *dd, float k) /* the candidate most toward you: it is the result */
{
    float bz = 2, w[3];
    for (int i = 0; i < die_aims(dd); i++) {
        die_aim_dir(dd, i, w);
        if (w[2] < bz) bz = w[2], dd->result = i;
    }
    return die_aim(dd, dd->result, k);
}
static int die_value(const die_t *dd) /* a d10's 0 counts as 10 (in a d100 it stays 0) */
{
    const shape_t *s = die_shape(dd);
    int v = dd->kind == DK_D4 ? s->vval[dd->result] : s->val[dd->result];
    return dd->kind == DK_D10 && v == 0 ? 10 : v;
}

static void die_straighten(die_t *dd, float k) /* turn it about the view so its number reads upright */
{
    const shape_t *s = die_shape(dd);
    float w[3], want = -1.5707963f;
    if (dd->kind == DK_D4) { /* the face below the top corner: its middle straight down from it */
        float best = -2;
        for (int f = 0; f < s->nf; f++) {
            bool has = false;
            for (int j = 0; j < 3; j++) has |= s->fv[f][j] == dd->result;
            if (!has) continue;
            float d[3] = {s->c[f][0] - s->v[dd->result][0], s->c[f][1] - s->v[dd->result][1], s->c[f][2] - s->v[dd->result][2]}, o[3];
            die_world(dd, d, o);
            float l = hypotf(o[0], o[1]);
            if (l > 1e-4f && o[1] / l > best) best = o[1] / l, memcpy(w, o, sizeof w);
        }
        want = 1.5707963f;
    } else die_world(dd, s->up[dd->result], w);
    float d = want - atan2f(w[1], w[0]);
    while (d > 3.1415927f) d -= 6.2831853f;
    while (d < -3.1415927f) d += 6.2831853f;
    die_rotate(dd, 0, 0, 1, d * k);
}

static void die_throw(die_t *dd, float dx, float dy)
{
    float l = hypotf(dx, dy), a = l > 0.3f ? atan2f(dy, dx) + (lv_rand(0, 1000) / 1000.0f - 0.5f) : lv_rand(0, 6283) / 1000.0f;
    float sp = 500 + lv_rand(0, 500);
    dd->vx += cosf(a) * sp, dd->vy += sinf(a) * sp;
    if (dd->phase != DC_FALL) dd->vd = 250;                                     /* out of the hand, down into the cup */
    else if (dd->d > D_REST - 4) dd->vd = -(float)(450 + lv_rand(0, 350)); /* on the floor: the cup jumps it up */
    for (int i = 0; i < 3; i++) dd->w[i] += (lv_rand(0, 2000) / 1000.0f - 1) * 16;
    dd->phase = DC_FALL;
}

/* where it ends up to be read: one die big and near; the d100's two side by side */
static void dc_layout(int i, float out[3])
{
    if (dc.n == 1) out[0] = out[1] = 0, out[2] = 12;
    else out[0] = i ? 68.0f : -68.0f, out[1] = 0, out[2] = 144;
}

static lv_draw_buf_t *shadow_blob(int ss) /* a soft dark disc, made once for each size */
{
    int k = (ss + 4) / 8;
    k = k < 4 ? 4 : k > 19 ? 19 : k;
    lv_draw_buf_t **b = &dshadow[k - 4];
    if (*b) return *b;
    int size = k * 8;
    *b = lv_draw_buf_create((uint32_t)size, (uint32_t)size, LV_COLOR_FORMAT_A8, 0);
    LV_ASSERT_MALLOC(*b);
    float R = size / 2.0f;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            float r = hypotf(x + 0.5f - R, y + 0.5f - R) / R, a = fminf(1, fmaxf(0, (1 - r) * 2.4f));
            (*b)->data[y * (*b)->header.stride + x] = (uint8_t)(255 * a * a * (3 - 2 * a));
        }
    return *b;
}

static void die_show(die_t *dd, bool draw) /* place its image and its shadow for where it is now; draw: may turn it */
{
    float sc = (CUP_F + D_REST) / (CUP_F + dd->d), fl = (CUP_F + D_REST) / (CUP_F + CUP_FLOOR);
    if (dd->dirty && draw) die_draw(dd, DIE_H * sc);
    int side = dd->ext * 2 < DIE_IMG ? dd->ext * 2 : DIE_IMG; /* only the part with the die in it goes to the screen */
    lv_obj_set_size(dd->img, side, side);
    lv_obj_set_pos(dd->img, (int32_t)(SCR / 2 + dd->x * sc - side / 2), (int32_t)(SCR / 2 + dd->y * sc - side / 2));
    float up = fmaxf(0, D_REST - dd->d) / D_REST; /* 0 on the floor, 1 at the rim */
    lv_draw_buf_t *blob = shadow_blob((int)(DIE_H * 2.9f * fl * (1 + up * 0.6f)));
    int ss = (int)blob->header.w;
    if (lv_image_get_src(dd->shadow) != blob) lv_image_set_src(dd->shadow, blob);
    lv_obj_set_pos(dd->shadow, (int32_t)(SCR / 2 + dd->x * fl - ss / 2), (int32_t)(SCR / 2 + dd->y * fl - ss / 2));
    lv_obj_set_style_image_opa(dd->shadow, (lv_opa_t)(190 * (1 - up * 0.8f)), 0);
}

static bool die_step(die_t *dd, float dt) /* true: it moved */
{
    if (dd->phase == DC_FALL) {
        dd->vd += 2600 * dt;
        dd->x += dd->vx * dt, dd->y += dd->vy * dt, dd->d += dd->vd * dt;
        bool floor = false;
        if (dd->d >= D_REST) { /* the floor: it bounces lower each time, a knock tumbles it */
            dd->d = D_REST;
            if (dd->vd > 0) {
                /* lying on it, one step of gravity is already this fast: slower than that is resting, not a knock */
                float hit = dd->vd, knock = fmaxf(150, 2600 * dt * 1.5f);
                dd->vd = hit > knock ? -0.38f * hit : 0;
                if (hit > knock)
                    for (int i = 0; i < 3; i++) dd->w[i] += (lv_rand(0, 2000) / 1000.0f - 1) * hit / 90;
                if (hit > knock + 30) voice_say(VOICE_TICK);
            }
            floor = dd->vd == 0;
        }
        float r = CUP_R - DIE_H * 1.3f, dd_ = hypotf(dd->x, dd->y);
        if (dd_ > r) { /* the wall */
            float nx = dd->x / dd_, ny = dd->y / dd_, vn = dd->vx * nx + dd->vy * ny;
            dd->x = nx * r, dd->y = ny * r;
            if (vn > 0) {
                dd->vx -= 1.6f * vn * nx, dd->vy -= 1.6f * vn * ny;
                for (int i = 0; i < 3; i++) dd->w[i] += (lv_rand(0, 2000) / 1000.0f - 1) * vn / 70;
                if (vn > 120) voice_say(VOICE_TICK);
            }
        }
        float speed = hypotf(dd->vx, dd->vy);
        if (floor) { /* on the floor it rolls the way it goes and slows down */
            float drag = expf(-dt * 2.6f), k = 1 - expf(-dt * 3.0f);
            dd->vx *= drag, dd->vy *= drag;
            float roll[3] = {dd->vy / DIE_H, -dd->vx / DIE_H, 0};
            if (speed < 70) for (int i = 0; i < 3; i++) dd->w[i] *= expf(-dt * 8); /* slow: it stops rolling and lies down */
            else for (int i = 0; i < 3; i++) dd->w[i] += (roll[i] - dd->w[i]) * k;
        }
        float wl = sqrtf(dd->w[0] * dd->w[0] + dd->w[1] * dd->w[1] + dd->w[2] * dd->w[2]);
        if (wl > 0.01f) die_rotate(dd, dd->w[0] / wl, dd->w[1] / wl, dd->w[2] / wl, wl * dt);
        if (floor && speed < 70 && die_square(dd, fminf(1, dt * 7)) < 0.02f && speed < 15)
            dd->phase = DC_REST, dd->t = 0.35f, dd->vx = dd->vy = dd->vd = 0, memset(dd->w, 0, sizeof dd->w);
        return true;
    }
    if (dd->phase == DC_REST) { dd->t -= dt; return false; }
    if (dd->phase == DC_RISE) { /* up to you, edges square: easy to read */
        dd->t = fminf(1, dd->t + dt / 0.8f);
        float e = dd->t * dd->t * (3 - 2 * dd->t);
        dd->x = dd->from[0] + (dd->to[0] - dd->from[0]) * e, dd->y = dd->from[1] + (dd->to[1] - dd->from[1]) * e;
        dd->d = dd->from[2] + (dd->to[2] - dd->from[2]) * e;
        die_straighten(dd, fminf(1, dt * 6));
        if (dd->t >= 1) dd->phase = DC_SHOW;
        dd->dirty = true; /* it grows */
        return true;
    }
    return false;
}

static void dc_tally_show(void) /* «всего 27» over «3 броска: 6+2+19» (the last four, «…» before them) */
{
    lv_obj_set_flag(dc.tally, LV_OBJ_FLAG_HIDDEN, !dc.tally_n);
    if (!dc.tally_n) return;
    char t[32], l[64];
    snprintf(t, sizeof t, tr(TX_TOTAL), dc.tally_sum);
    int n = dc.tally_n, k = n % 100, first = n < 4 ? 4 - n : 0;
    bool ru = lang_now() == LANG_RU; /* the others count one and many */
    const char *w = tr((ru ? k % 10 == 1 && k != 11 : n == 1) ? TX_ROLL_ONE
                       : ru && k % 10 >= 2 && k % 10 <= 4 && (k < 12 || k > 14) ? TX_ROLL_FEW : TX_ROLL_MANY);
    int m = snprintf(l, sizeof l, "%d %s: %s", n, w, n > 4 ? "\xE2\x80\xA6" : "");
    for (int i = first; i < 4; i++) m += snprintf(l + m, sizeof l - m, "%s%d", i > first ? "+" : "", dc.hist[i]);
    lv_label_set_text(dc.tally_text, th_label(t));
    lv_label_set_text(dc.tally_list, th_label(l));
}

static void dc_tally_reset(lv_event_t *e) /* a tap on the tally starts it over */
{
    (void)e;
    dc.tally_n = dc.tally_sum = 0;
    dc_tally_show();
    voice_say(VOICE_TICK);
}

static void dc_results(void) /* it shows: its value (the d100: tens and units), and the tally goes on */
{
    int v0 = die_value(&dc.die[0]), total = v0;
    if (dc.die[0].kind == DK_D100) {
        int v1 = die_value(&dc.die[1]);
        total = v0 * 10 + v1;
        total = total ? total : 100;
        snprintf(dc.report, sizeof dc.report, "d100:%d+%d=%d", v0 * 10, v1, total);
    } else snprintf(dc.report, sizeof dc.report, "1%s:%d=%d", dk_name[dc.die[0].kind], v0, v0);
    memmove(dc.hist, dc.hist + 1, sizeof dc.hist - sizeof dc.hist[0]);
    dc.hist[3] = total, dc.tally_n++, dc.tally_sum += total;
    dc_tally_show();
}

static void dc_throw_all(float dx, float dy)
{
    if (dc.picker) return;
    for (int i = 0; i < dc.n; i++) die_throw(&dc.die[i], dx, dy);
    dc.report[0] = 0, dc.pending = true;
    dc.t_throw = lv_tick_get(), dc.steps = dc.draw_ms = 0;
}

static void dc_step(lv_timer_t *t)
{
    (void)t;
    static uint32_t last;
    float dt = fminf(0.07f, fmaxf(0.004f, lv_tick_elaps(last) / 1000.0f)); /* by the clock: frames come when they can */
    last = lv_tick_get();
    bool moved[DICE_MAX] = {false}, rested = true, shown = true;
    for (int i = 0; i < dc.n; i++) {
        moved[i] = die_step(&dc.die[i], dt);
        rested &= dc.die[i].phase == DC_REST && dc.die[i].t <= 0;
        shown &= dc.die[i].phase == DC_SHOW;
    }
    for (int i = 0; i < dc.n; i++) /* they knock each other apart */
        for (int j = i + 1; j < dc.n; j++) {
            die_t *a = &dc.die[i], *b = &dc.die[j];
            if (a->phase != DC_FALL && b->phase != DC_FALL) continue;
            float dx = b->x - a->x, dy = b->y - a->y, l = hypotf(dx, dy), mind = DIE_H * 2.3f;
            if (l >= mind || l < 1e-3f) continue;
            float nx = dx / l, ny = dy / l, push = (mind - l) / 2;
            a->x -= nx * push, a->y -= ny * push, b->x += nx * push, b->y += ny * push;
            float vn = (b->vx - a->vx) * nx + (b->vy - a->vy) * ny;
            if (vn < 0) {
                float j_ = -0.8f * vn;
                a->vx -= j_ * nx, a->vy -= j_ * ny, b->vx += j_ * nx, b->vy += j_ * ny;
                for (int k = 0; k < 3; k++) a->w[k] += (lv_rand(0, 2000) / 1000.0f - 1) * 4, b->w[k] += (lv_rand(0, 2000) / 1000.0f - 1) * 4;
                if (vn < -120) voice_say(VOICE_TICK);
                if (a->phase != DC_FALL) a->phase = DC_FALL;
                if (b->phase != DC_FALL) b->phase = DC_FALL;
            }
            moved[i] = moved[j] = true;
        }
    if (rested) /* all still: up they come together */
        for (int i = 0; i < dc.n; i++) {
            die_t *dd = &dc.die[i];
            dd->phase = DC_RISE, dd->t = 0, dd->from[0] = dd->x, dd->from[1] = dd->y, dd->from[2] = dd->d;
            dc_layout(i, dd->to);
        }
    if (shown && dc.pending) {
        dc.pending = false, dc_results();
        uint32_t ms = lv_tick_elaps(dc.t_throw);
        snprintf(dc.timing, sizeof dc.timing, "%u steps in %u ms (%u/s), drawing dice %u ms", (unsigned)dc.steps, (unsigned)ms,
                 (unsigned)(ms ? dc.steps * 1000 / ms : 0), (unsigned)dc.draw_ms);
    }
    uint32_t t0 = lv_tick_get();
    int turn = dc.rr++;
    for (int i = 0; i < dc.n; i++)
        if (moved[i] || dc.die[i].dirty) die_show(&dc.die[i], dc.n <= 2 || (i + turn) % dc.n < 2);
    if (dc.pending) dc.steps++, dc.draw_ms += lv_tick_elaps(t0);
}

/* ---- the picker: which die, how many, advantage ---- */

static void dthumbs_build(void) /* each die once, straight on, its top number toward you */
{
    if (dthumbs_drawn) return;
    dthumbs_drawn = true;
    die_t t;
    memset(&t, 0, sizeof t);
    for (int k = 0; k < DK_COUNT; k++) {
        if (!dthumb[k]) dthumb[k] = lv_draw_buf_create(THUMB, THUMB, LV_COLOR_FORMAT_ARGB8888, 0);
        LV_ASSERT_MALLOC(dthumb[k]);
        lv_draw_buf_clear(dthumb[k], NULL);
        memset(t.R, 0, sizeof t.R);
        t.R[0][0] = t.R[1][1] = t.R[2][2] = 1;
        t.kind = k, t.units = false, t.buf = dthumb[k], t.ext = THUMB / 2, t.img = NULL;
        int best = 0;
        for (int i = 0; i < die_aims(&t); i++) {
            int v = k == DK_D4 ? die_shape(&t)->vval[i] : die_shape(&t)->val[i];
            int bv = k == DK_D4 ? die_shape(&t)->vval[best] : die_shape(&t)->val[best];
            if (v > bv) best = i;
        }
        for (int i = 0; i < 30 && die_aim(&t, best, 1) > 0.001f; i++) {}
        t.result = best;
        for (int i = 0; i < 30; i++) die_straighten(&t, 1);
        die_draw(&t, THUMB / 2.0f / DIE_R * 0.88f);
    }
}

static void dc_chip_show(void)
{
    char t[40];
    int k = dc_sel.kind;
    snprintf(t, sizeof t, "%s", dk_name[k]);
    lv_label_set_text(lv_obj_get_child(dc.chip, 0), th_label(t)); /* capitals, as in the picker */
}

static void dc_apply(void) /* the dice in the cup for what is picked */
{
    int k = dc_sel.kind;
    dc.n = k == DK_D100 ? 2 : 1;
    if (k != dc.tally_kind) dc.tally_n = dc.tally_sum = 0, dc.tally_kind = k; /* another die: its own tally */
    for (int i = 0; i < DICE_MAX; i++) {
        die_t *dd = &dc.die[i];
        bool on = i < dc.n;
        lv_obj_set_flag(dd->img, LV_OBJ_FLAG_HIDDEN, !on);
        lv_obj_set_flag(dd->shadow, LV_OBJ_FLAG_HIDDEN, !on);
        if (!on) continue;
        dd->kind = k, dd->units = k == DK_D100 && i == 1, dd->dirty = true;
        if (dd->phase == DC_FALL) continue;
        /* it starts up near you, showing a random face square on */
        memset(dd->R, 0, sizeof dd->R);
        dd->R[0][0] = dd->R[1][1] = dd->R[2][2] = 1;
        for (int r = 0; r < 4; r++) {
            float ax = lv_rand(0, 1000) / 1000.0f, ay = lv_rand(0, 1000) / 1000.0f, l = sqrtf(ax * ax + ay * ay + 0.25f);
            die_rotate(dd, ax / l, ay / l, 0.5f / l, lv_rand(0, 6283) / 1000.0f);
        }
        for (int r = 0; r < 40 && die_square(dd, 1) > 0.001f; r++) {}
        for (int r = 0; r < 40; r++) die_straighten(dd, 1);
        float to[3];
        dc_layout(i, to);
        dd->x = to[0], dd->y = to[1], dd->d = to[2], dd->phase = DC_SHOW;
        die_show(dd, true);
    }
    dc.report[0] = 0, dc.pending = false;
    dc_tally_show();
    dc_chip_show();
}

static void dc_pick_fill(void);
static void dc_pick_refresh(void *p) { (void)p; if (dc.picker) lv_obj_clean(dc.picker), dc_pick_fill(); }
static void dc_pick_kind(lv_event_t *e)
{
    dc_sel.kind = (int)(intptr_t)lv_event_get_user_data(e);
    lv_async_call(dc_pick_refresh, NULL); /* not from inside the object being rebuilt */
}
static void dc_pick_close(bool roll)
{
    if (!dc.picker) return;
    lv_obj_delete_async(dc.picker), dc.picker = NULL;
    dc_apply();
    if (roll) dc_throw_all(0, 0);
}
static void dc_pick_roll(lv_event_t *e) { (void)e; dc_pick_close(true); }

static void dc_pick_fill(void) /* the dice in two rows, «бросить» under them */
{
    lv_obj_t *o = dc.picker;
    int kind = dc_sel.kind;
    for (int k = 0; k < DK_COUNT; k++) {
        int row = k < 4 ? 0 : 1, col = row ? k - 4 : k;
        int x = row ? SCR / 2 + (col - 1) * 92 : SCR / 2 + (int)((col - 1.5f) * 92), y = row ? 214 : 106;
        if (k == kind) {
            lv_obj_t *ring = th_box(o, x - 46, y - 46, 92, 92, LV_RADIUS_CIRCLE, th->bg);
            lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(ring, 3, 0);
            lv_obj_set_style_border_color(ring, lv_color_hex(th->accent), 0);
        }
        lv_obj_t *img = lv_image_create(o);
        lv_image_set_src(img, dthumb[k]);
        lv_obj_set_pos(img, x - THUMB / 2, y - THUMB / 2);
        lv_obj_add_flag(img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(img, dc_pick_kind, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        lv_obj_t *l = th_text(o, th->small, k == kind ? th->text : th->dim, dk_name[k]);
        lv_obj_align(l, LV_ALIGN_TOP_MID, x - SCR / 2, y + 42);
    }
    th_button_at(o, 153, 290, 160, th_label(tr(TX_ROLL)), true, dc_pick_roll);
}

static void dc_pick_open(lv_event_t *e)
{
    (void)e;
    if (dc.picker) return;
    dthumbs_build();
    dc.picker = th_box(dc.scr, 0, 0, SCR, SCR, 0, th->bg);
    lv_obj_add_flag(dc.picker, LV_OBJ_FLAG_CLICKABLE);         /* swallows touches meant for the cup */
    lv_obj_remove_flag(dc.picker, LV_OBJ_FLAG_GESTURE_BUBBLE); /* and its swipes */
    dc_pick_fill();
}

static void dc_tap(lv_event_t *e) { (void)e; dc_throw_all(0, 0); }

static bool dc_gesture(int dir) /* a pull down: the picker closes first */
{
    if (dir != LV_DIR_BOTTOM || !dc.picker) return false;
    dc_pick_close(false);
    return true;
}

static bool dc_button(int id) /* top: throw (or roll what the picker shows); bottom: the picker closes first */
{
    if (dc.picker) { dc_pick_close(id == BIB_BTN_PWR); return true; }
    if (id != BIB_BTN_PWR) return false;
    dc_throw_all(0, 0);
    return true;
}

static void dc_imu(float ax, float ay, float az, float dt)
{
    /* only a shake throws: tilting does nothing */
    float j = fabsf(sqrtf(ax * ax + ay * ay + az * az) - 1);
    if ((dc.rest -= dt) <= 0 && j > 0.6f) dc.rest = 0.3f, dc_throw_all(-ax, ay); /* the way the hand jerked */
}

static void dc_close(void) { if (dc.timer) lv_timer_delete(dc.timer), dc.timer = NULL; dc.picker = NULL; }

static void dc_open(lv_obj_t *scr)
{
    memset(&dc, 0, sizeof dc);
    dc.scr = scr;
    shapes_init();
    dmask_build(scr);
    /* the cup, drawn once into the screen's background: the floor lit a little, the wall darkening up to the rim
       (dithered so the dark steps do not band; big circles as objects cost the board ~20 ms a frame under the die) */
    static lv_draw_buf_t *cup;
    static uint32_t cup_for = 0xFFFFFFFF;
    if (!cup) cup = lv_draw_buf_create(SCR, SCR, LV_COLOR_FORMAT_RGB565, 0);
    if (cup_for != (th->bg ^ th->panel << 1)) {
        cup_for = th->bg ^ th->panel << 1;
        static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
        uint16_t *px = (uint16_t *)cup->data;
        uint32_t stride = cup->header.stride / 2;
        for (int y = 0; y < SCR; y++)
            for (int x = 0; x < SCR; x++) {
                float r = hypotf(x + 0.5f - SCR / 2.0f, y + 0.5f - SCR / 2.0f), t = fmaxf(0, fminf(1, (r - 150) / 83));
                t = powf(t, 0.7f);
                uint32_t q[3]; /* 5 bits a channel, green too: its sixth bit alone tints the dark greys green */
                for (int k = 0; k < 3; k++) {
                    float v = ((th->panel >> (16 - k * 8)) & 255) * (1 - t) + ((th->bg >> (16 - k * 8)) & 255) * t + bayer[y & 3][x & 3] / 2.0f;
                    q[k] = (uint32_t)fminf(255, v) >> 3;
                }
                px[y * stride + x] = (uint16_t)(q[0] << 11 | (q[1] << 1 | q[1] >> 4) << 5 | q[2]);
            }
    }
    lv_obj_set_style_bg_image_src(scr, cup, 0);
    for (int i = 0; i < DICE_MAX; i++) {
        die_t *dd = &dc.die[i];
        if (!dbuf[i]) dbuf[i] = lv_draw_buf_create(DIE_IMG, DIE_IMG, LV_COLOR_FORMAT_ARGB8888, 0);
        LV_ASSERT_MALLOC(dbuf[i]);
        lv_draw_buf_clear(dbuf[i], NULL);
        dd->buf = dbuf[i], dd->ext = DIE_IMG / 2;
        dd->shadow = lv_image_create(scr);
        lv_obj_set_style_image_recolor(dd->shadow, lv_color_black(), 0);
        lv_obj_set_style_image_recolor_opa(dd->shadow, LV_OPA_COVER, 0);
    }
    for (int i = 0; i < DICE_MAX; i++) { /* over every shadow */
        dc.die[i].img = lv_image_create(scr);
        lv_image_set_src(dc.die[i].img, dc.die[i].buf);
        lv_image_set_inner_align(dc.die[i].img, LV_IMAGE_ALIGN_CENTER);
    }
    /* what is in the cup, at the top: a tap opens the picker */
    dc.chip = th_box(scr, SCR / 2 - 110, 26, 220, 40, 20, th->panel);
    lv_obj_add_flag(dc.chip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(dc.chip, dc_pick_open, LV_EVENT_CLICKED, NULL);
    lv_obj_center(th_text(dc.chip, th->small, th->text, ""));
    /* the tally, under the cup: a tap starts it over */
    dc.tally = th_box(scr, SCR / 2 - 145, 346, 290, 64, 22, th->panel);
    lv_obj_add_flag(dc.tally, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(dc.tally, dc_tally_reset, LV_EVENT_CLICKED, NULL);
    dc.tally_text = th_text(dc.tally, th->body, th->text, "");
    lv_obj_align(dc.tally_text, LV_ALIGN_TOP_MID, 0, 4);
    dc.tally_list = th_text(dc.tally, th->small, th->dim, "");
    lv_obj_align(dc.tally_list, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE); /* a tap in the cup throws too */
    lv_obj_add_event_cb(scr, dc_tap, LV_EVENT_CLICKED, NULL);
    how_to(scr, tr(TX_DICE_HELP), 78);
    dc_apply();
    dc.timer = lv_timer_create(dc_step, 16, NULL);
}


const char *apps_dice_report(void) { return dc.report; }
const char *apps_dice_timing(void) { return dc.timing; }

const char *apps_dice_tally(void)
{
    static char t[24];
    snprintf(t, sizeof t, "%d:%d", dc.tally_n, dc.tally_sum);
    return t;
}

void apps_dice_roll(int sides)
{
    static const int all[DK_COUNT] = {4, 6, 8, 10, 12, 20, 100};
    for (int k = 0; k < DK_COUNT; k++)
        if (all[k] == sides) dc_sel.kind = k;
    if (strcmp(shell_where(), "dice")) shell_open("dice"); /* already there: the tally goes on */
    dc_apply();
    dc_throw_all(0, 0);
}

/* ================= the list of apps ================= */

const app_t apps[] = {
    {.id = "clock", .title = TX_APP_CLOCK, .icon = ICON_CLOCK, .open = clock_open, .close = clock_close},
    {.id = "weather", .title = TX_APP_WEATHER, .icon = ICON_WEATHER, .open = weather_open, .close = weather_close,
     .button = weather_button, .gesture = weather_gesture},
    {.id = "list", .title = TX_APP_LIST, .icon = ICON_LIST, .open = todo_open, .close = todo_close,
     .button = todo_button, .vertical = true, .strip = true, .gesture = todo_gesture},
    {.id = "cal", .title = TX_APP_CAL, .icon = ICON_CAL, .open = cal_open, .close = cal_close, .button = cal_button,
     .horizontal = true, .gesture = cal_gesture},
    {.id = "friend", .name = friend_label, .title = TX_FRIEND, .icon = ICON_FRIEND, .open = friend_open, .close = friend_close,
     .button = friend_button, .held = friend_meeting},
    {.id = "ask", .title = TX_APP_ASK, .icon = ICON_ASK, .open = ask_open, .close = ask_close,
     .button = ask_button, .held = ask_held, .vertical = true, .strip = true},
    {.id = "noise", .title = TX_APP_NOISE, .icon = ICON_NOISE, .open = nz_open, .close = nz_close, .awake = true},
    {.id = "alarm", .title = TX_APP_ALARM, .icon = ICON_ALARM, .open = alarm_open, .close = alarm_close,
     .button = alarm_page_button, .vertical = true, .strip = true, .gesture = alarm_gesture},
    {.id = "timer", .title = TX_APP_TIMER, .icon = ICON_TIMER, .open = timer_open, .close = timer_close,
     .button = timer_button, .horizontal = true, .gesture = timer_gesture},
    {.id = "stopwatch", .title = TX_APP_STOPWATCH, .icon = ICON_STOPWATCH, .open = sw_open, .close = sw_close,
     .button = sw_button, .held = sw_held},
    {.id = "games", .title = TX_APP_GAMES, .icon = ICON_GAME}, /* a group: the menu lists its games */
    {.id = "music", .title = TX_APP_MUSIC, .icon = ICON_MUSIC, .open = phone_music_open, .close = phone_music_close,
     .button = phone_music_button, .vertical = true, .strip = true, .horizontal = true},
    {.id = "camera", .title = TX_APP_CAMERA, .icon = ICON_CAMERA, .open = phone_camera_open, .close = phone_camera_close,
     .button = phone_camera_button, .awake = true},
    {.id = "remote", .title = TX_APP_REMOTE, .icon = ICON_REMOTE, .open = phone_remote_open, .close = phone_remote_close,
     .button = phone_remote_button, .vertical = true, .strip = true},
    {.id = "qr", .title = TX_APP_QR, .icon = ICON_QR, .open = qr_open, .close = qr_close, .button = qr_button,
     .held = qr_held, .horizontal = true, .gesture = qr_gesture},
    {.id = "gallery", .title = TX_APP_GALLERY, .icon = ICON_GALLERY, .open = gal_open, .close = gal_close, .button = gal_button,
     .held = gal_held, .vertical = true, .horizontal = true, .gesture = gal_gesture},
    /* the menu's last row when the owner put apps away under it: a group the shell fills (never opened itself) */
    {.id = "other", .title = TX_APP_OTHER, .icon = ICON_LIST},
    /* the games, listed by "games" and not in the menu */
    {.id = "ball", .title = TX_APP_BALL, .icon = ICON_GAME, .open = game_open, .close = game_close, .imu = game_imu,
     .button = game_button, .group = "games"},
    {.id = "xo", .title = TX_APP_XO, .icon = ICON_XO, .open = xo_open, .close = xo_close, .group = "games"},
    {.id = "eight", .title = TX_APP_EIGHT, .icon = ICON_EIGHT, .open = e8_open, .close = e8_close, .imu = e8_imu, .button = e8_button,
     .group = "games"},
    {.id = "coin", .title = TX_APP_COIN, .icon = ICON_COIN, .open = cn_open, .close = cn_close, .imu = cn_imu, .button = cn_button,
     .group = "games"},
    {.id = "dice", .title = TX_APP_DICE, .icon = ICON_DICE, .open = dc_open, .close = dc_close, .imu = dc_imu, .button = dc_button,
     .gesture = dc_gesture, .group = "games"},
    {.id = "maze", .title = TX_APP_MAZE, .icon = ICON_MAZE, .open = mz_open, .close = mz_close, .imu = mz_imu, .button = mz_button,
     .group = "games"},
    {.id = "reaction", .title = TX_APP_REACTION, .icon = GLYPH_BOLT, .open = rt_open, .close = rt_close, .button = rt_button,
     .vertical = true, .strip = true, .group = "games"},
    {.id = "rps", .title = TX_APP_RPS, .icon = ICON_RPS, .open = rps_open, .close = rps_close, .group = "games"},
    {.id = "sea", .title = TX_APP_SEA, .icon = ICON_SEA, .open = sea_open, .close = sea_close, .group = "games"},
    {.id = "tower", .title = TX_APP_TOWER, .icon = ICON_TOWER, .open = tower_open, .close = tower_close, .button = tower_button,
     .vertical = true, .strip = true, .group = "games"},
    {.id = "runner", .title = TX_APP_RUNNER, .icon = ICON_RUNNER, .open = runner_open, .close = runner_close, .button = runner_button,
     .vertical = true, .strip = true, .group = "games"},
    /* the settings: pulled down from Bib's face, not in the menu */
    {.id = "settings", .title = TX_APP_SETTINGS, .icon = GLYPH_SETTINGS, .open = qs_open, .close = qs_close,
     .button = qs_button, .panel = true},
    /* the notifications: a flick right on Bib's face, or a banner */
    {.id = "notify", .title = TX_APP_NOTIFY, .icon = ICON_BELL, .open = phone_notify_open, .close = phone_notify_close,
     .button = phone_notify_button, .vertical = true, .strip = true, .gesture = phone_notify_gesture},
    /* from the settings panel, not in the menu */
    {.id = "find", .title = TX_APP_FIND, .icon = ICON_FIND, .open = phone_find_open, .close = phone_find_close,
     .button = phone_find_button, .awake = true},
    /* held on the settings panel's Bluetooth button, not in the menu */
    {.id = "bt", .name = "Bluetooth", .icon = ICON_BT, .open = phone_bt_open, .close = phone_bt_close},
    /* the settings panel's «i» (or its version) */
    {.id = "about", .title = TX_ABOUT, .icon = ICON_BIB, .open = about_open, .close = about_close},
    /* a flick left on Bib (care) and the settings panel (torch): not in the menu */
    {.id = "care", .title = TX_BIB, .icon = ICON_BIB, .open = care_open, .close = care_close, .vertical = true}, /* back by the side flick only */
    {.id = "torch", .title = TX_APP_TORCH, .icon = ICON_TORCH, .open = torch_open, .close = torch_close,
     .button = torch_button, .awake = true, .vertical = true, .strip = true},
};
const int app_total = sizeof apps / sizeof apps[0];
const int app_count = app_total - 19; /* not the menu's own: other, the 11 games, settings, notifications, find, bt, about, care, torch */

void apps_init(void)
{
    timer_foot_create(lv_screen_active()); /* called by shell_create while Bib's screen is the active one */
    cal_foot_create(lv_screen_active());
    lv_timer_create(timer_watch, 250, NULL);
    lv_timer_create(night_check, 1000, NULL); /* the night begins and ends by the clock */
    alarm_init();
    day_create();
}

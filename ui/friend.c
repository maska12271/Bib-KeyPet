/* Boba and Biba: see friend.h for the marker. Here: how near the friend is, what Pip makes of it, the feelings sent
   and got, being introduced, and the app (named after the friend) to pick a feeling. */
#include "friend.h"
#include "pet.h"
#include "phone.h"
#include "pip.h"
#include "shell.h"
#include "theme.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define MAGIC 'p'
#define TICK_MS 250
#define WAIT_MS (60u * 60 * 1000) /* a feeling waits this long for the friend to come near */
#define MEET_MS 60000u            /* looking for a Pip to be introduced to */
#define SLOT 88                   /* the ring's portraits, px */
#define RING_R 172
#define BIG 140                   /* the feeling picked, in the middle */
#define BIG_Y 215
#define CHIP_Y 108                /* «забыть», between the top face and the middle one */

static const struct { const char *word; int mood; } feelings[FRIEND_FEELINGS + 1] = {
    {"", PIP_NEUTRAL},      {"люблю", PIP_LOVE}, {"скучаю", PIP_LONELY}, {"обнимаю", PIP_CONTENT}, {"привет", PIP_HAPPY},
    {"грущу", PIP_SAD},     {"злюсь", PIP_ANGRY}, {"без сил", PIP_TIRED}, {"спокойной ночи", PIP_SLEEPY}};

typedef struct { /* kept: who the friend is */
    uint8_t version, id[3];
    char name[20];
    uint8_t got_seq, sent_seq, pad[2]; /* the number of the last feeling got, and of the last one sent */
    int64_t last_seen;                 /* local seconds: when they were last together */
} keep_t;

char friend_label[24] = "Друг";

static struct {
    uint8_t self[3];
    keep_t k;
    bool paired;
    /* the friend, as last heard */
    float rssi;
    bool heard, together;
    uint32_t heard_at, together_at;
    int near;
    uint8_t mood, flags;
    /* a feeling on its way, and the last one got */
    int out, last_sent, got;
    uint32_t out_at, done_at;
    bool delivered;
    /* being introduced */
    bool meeting, cand_ok;
    uint32_t meet_at;
    uint8_t cand[3];
    char cand_name[20];
    int cand_rssi;
    /* what he makes of it */
    int pending, pending_feeling; /* kept for when the screen comes on: a greeting (PET_FRIEND_*), a feeling got while hushed */
    float jealous, worried_t, glance_t, close_t, touch_t;
    bool was_lit;
    uint8_t aired[FRIEND_MARKER];
    int aired_n;
    uint32_t aired_at;
    void (*changed)(void);
    void (*save)(const void *, size_t);
    /* the app */
    lv_obj_t *scr, *status, *word, *big, *ring, *hint, *btn;
    lv_draw_buf_t *pic[FRIEND_FEELINGS], *big_pic;
    int pick, view, big_mood; /* view: 1 introduce, 2 the feelings, 3 forget */
    lv_obj_t *toast;
    lv_timer_t *toast_timer;
} fr = {.pending = -1, .pick = 1, .big_mood = -1, .worried_t = -1000, .close_t = -1000, .touch_t = -1000};

static void keep(void)
{
    if (fr.save) fr.save(&fr.k, fr.paired ? sizeof fr.k : 0);
}

static void cut(char *to, size_t size, const char *from) /* whole letters only, and only what the fonts draw */
{
    size_t k = strlen(from);
    if (k >= size) {
        k = size - 1;
        while (k && ((unsigned char)from[k] & 0xC0) == 0x80) k--;
    }
    memcpy(to, from, k), to[k] = 0;
    phone_drawable_only(to);
}

static void named(void)
{
    snprintf(friend_label, sizeof friend_label, "%s", fr.paired && *fr.k.name ? fr.k.name : "Друг");
    shell_names_changed();
}

/* ---------- the toast: «Боба: люблю» over whatever is on screen ---------- */
static void toast_end(lv_timer_t *t)
{
    (void)t;
    if (fr.toast) lv_obj_delete(fr.toast);
    fr.toast = NULL, fr.toast_timer = NULL;
}

static void toast(const char *text)
{
    if (!fr.toast) {
        lv_obj_t *l = fr.toast = lv_label_create(lv_layer_top());
        lv_obj_set_style_text_font(l, th->body, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_bg_color(l, lv_color_hex(0x1C1C1E), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(l, 28, 0);
        lv_obj_set_style_pad_hor(l, 24, 0);
        lv_obj_set_style_pad_ver(l, 12, 0);
        lv_obj_set_style_max_width(l, 340, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        fr.toast_timer = lv_timer_create(toast_end, 6000, NULL);
        lv_timer_set_repeat_count(fr.toast_timer, 1);
    } else lv_timer_reset(fr.toast_timer);
    lv_label_set_text(fr.toast, text);
    lv_obj_align(fr.toast, LV_ALIGN_BOTTOM_MID, 0, -58);
}

/* ---------- what he makes of it ---------- */
static bool lit(void) { return pip_display_level() > 0; }

static void greet(int ev)
{
    int r = pet_event(pip_pet(), ev);
    if (r >= 0) pip_react(r, 3.0f, ev == PET_FRIEND_HI_LONG ? "reunion" : "friend");
}

static void show_feeling(int f)
{
    char t[64];
    bool dark = !lit();
    pip_wake();
    if (dark || !strcmp(shell_where(), "menu")) shell_home(); /* nobody was looking, or just the menu: to Pip */
    if (!((pet_t *)pip_pet())->asleep) pip_react(feelings[f].mood, 8.0f, "feeling");
    snprintf(t, sizeof t, "%s: %s", fr.k.name, feelings[f].word);
    toast(t);
}

static void arrived(int f) /* a feeling from the friend */
{
    fr.got = f;
    pet_feeling(pip_pet(), feelings[f].mood);
    if (apps_night_now() || phone_privacy() == PHONE_PRIV_OFF) fr.pending_feeling = f; /* hushed: shown when he is looked at */
    else show_feeling(f);
}

static void paint(void);
static void build(int view);

void friend_heard(const uint8_t *m, int len, int rssi, const char *name)
{
    if (len < FRIEND_MARKER || m[0] != MAGIC || !memcmp(m + 1, fr.self, 3) || !pip_feature_on(PIP_F_FRIEND)) return;
    if (fr.meeting && (m[5] & FRIEND_F_MEETING) && rssi >= pet_tune.near_close) { /* held near, looking too */
        bool same = fr.cand_ok && !memcmp(m + 1, fr.cand, 3);
        if (!fr.cand_ok || same || rssi > fr.cand_rssi + 6) {
            bool news = !same;
            memcpy(fr.cand, m + 1, 3), fr.cand_rssi = rssi, fr.cand_ok = true;
            cut(fr.cand_name, sizeof fr.cand_name, name && *name ? name : "Пип");
            if (news && fr.scr) paint();
        }
    }
    if (!fr.paired || memcmp(m + 1, fr.k.id, 3)) return; /* a stranger */
    if (name && *name) {
        char n[sizeof fr.k.name];
        cut(n, sizeof n, name);
        if (*n && strcmp(n, fr.k.name)) strcpy(fr.k.name, n), keep(), named(); /* renamed on the web panel */
    }
    uint32_t now = lv_tick_get();
    fr.rssi = fr.heard && now - fr.heard_at < 30000 ? fr.rssi + (rssi - fr.rssi) * 0.4f : (float)rssi;
    fr.heard = true, fr.heard_at = now, fr.mood = m[4], fr.flags = m[5];
    int f = m[6] & 15, seq = m[6] >> 4;
    if (f && f <= FRIEND_FEELINGS && seq && seq != fr.k.got_seq) fr.k.got_seq = (uint8_t)seq, keep(), arrived(f);
    if (fr.out && (m[7] >> 4) == fr.k.sent_seq) { /* ours got there */
        fr.out = 0, fr.delivered = true, fr.done_at = now;
        if (fr.scr) paint();
    }
}

int friend_marker(uint8_t o[FRIEND_MARKER])
{
    if (!pip_feature_on(PIP_F_FRIEND)) return 0;
    pip_info_t in;
    pip_get_info(&in);
    o[0] = MAGIC;
    memcpy(o + 1, fr.self, 3);
    o[4] = (uint8_t)in.mood_id;
    o[5] = (uint8_t)((in.petting ? FRIEND_F_PETTED : 0) | (fr.meeting ? FRIEND_F_MEETING : 0) | (lit() ? 0 : FRIEND_F_ASLEEP));
    o[6] = fr.out ? (uint8_t)(fr.k.sent_seq << 4 | fr.out) : 0;
    o[7] = (uint8_t)(fr.k.got_seq << 4);
    return FRIEND_MARKER;
}

void friend_listen(int *every, int *window)
{
    *every = *window = 0;
    if (!pip_feature_on(PIP_F_FRIEND) || (!fr.paired && !fr.meeting)) return;
    if (fr.meeting) *every = 400, *window = 300;               /* being introduced: all ears, for a minute at most */
    else if (fr.scr) *every = 1000, *window = 150;             /* the app is open */
    else if (!lit()) *every = 20000, *window = 120;            /* the screen sleeps */
    else *every = fr.near >= PET_NEAR_ROOM ? 2000 : 4000, *window = 120;
}

static int zone(float r, int was) /* from the signal, with a 4 dB step back so the edge does not flicker */
{
    const float line[3] = {pet_tune.near_room, pet_tune.near_close, pet_tune.near_touch};
    int z = PET_NEAR_FAR;
    for (int i = 0; i < 3; i++)
        if (r >= line[i] - (was >= i + 2 ? 4 : 0)) z = i + 2;
    return z;
}

static bool sad(int mood)
{
    return mood == PIP_SAD || mood == PIP_HURT || mood == PIP_DESPONDENT || mood == PIP_LONELY || mood == PIP_GLOOMY ||
           mood == PIP_AFRAID || mood == PIP_SICK;
}

static void moved(int was, int near, uint32_t now)
{
    pet_t *p = pip_pet();
    int64_t wall = shell_local_time();
    float t = now / 1000.0f;
    if (near >= PET_NEAR_ROOM && !fr.together) { /* came into the room */
        int64_t apart = fr.k.last_seen ? wall - fr.k.last_seen : INT32_MAX;
        fr.together = true, fr.together_at = now;
        if (apart > 180) { /* back within a few minutes: just carry on */
            int ev = apart > pet_tune.near_apart_h * 3600 ? PET_FRIEND_HI_LONG : PET_FRIEND_HI;
            if (lit()) greet(ev);
            else fr.pending = ev;
        }
        fr.k.last_seen = wall, keep();
    }
    if (near == PET_NEAR_NONE && fr.together) { /* gone */
        fr.together = false, fr.pending = -1;
        fr.k.last_seen = wall - (int64_t)(now - fr.heard_at) / 1000, keep();
        int r = now - fr.together_at > 120000 ? pet_event(p, PET_FRIEND_BYE) : -1;
        if (r >= 0 && lit()) pip_react(r, 2.5f, "bye");
    }
    if (!lit() || p->asleep) return;
    if (near == PET_NEAR_CLOSE && was == PET_NEAR_ROOM && t - fr.close_t > 30) pip_react(PIP_SHY, 2.5f, "close"), fr.close_t = t;
    if (near == PET_NEAR_TOUCH && was < PET_NEAR_TOUCH && t - fr.touch_t > 20) pip_react(PIP_LOVE, 4.0f, "touching"), fr.touch_t = t;
}

static void behave(float dt, uint32_t now)
{
    pet_t *p = pip_pet();
    bool on = lit();
    float t = now / 1000.0f;
    if (on && !fr.was_lit) { /* the screen came on: what happened while it slept */
        if (fr.pending >= 0) greet(fr.pending), fr.pending = -1;
        if (fr.pending_feeling) show_feeling(fr.pending_feeling), fr.pending_feeling = 0;
    }
    fr.was_lit = on;
    if (!on || p->asleep) { fr.jealous = 0; return; }
    pip_info_t in;
    pip_get_info(&in);
    /* the friend is stroked and he is not: jealous, then indignant */
    if (fr.near >= PET_NEAR_ROOM && (fr.flags & FRIEND_F_PETTED) && !in.petting) {
        float was = fr.jealous;
        fr.jealous += dt;
        if (was < 0.6f && fr.jealous >= 0.6f) pip_react(PIP_SUSPICIOUS, 3.0f, "jealous");
        if (was < 5 && fr.jealous >= 5) pip_react(PIP_INDIGNANT, 3.0f, "jealous");
    } else fr.jealous = 0;
    /* the friend is down: he worries */
    if (fr.near >= PET_NEAR_CLOSE && fr.mood < PIP_MOOD_COUNT && sad(fr.mood) && t - fr.worried_t > 180)
        pip_react(PIP_DISMAYED, 2.5f, "worried"), fr.worried_t = t;
    /* somewhere about: now and then a look round */
    if (fr.near == PET_NEAR_FAR && !strcmp(shell_where(), "pip") && (fr.glance_t -= dt) <= 0) {
        float a = (float)lv_rand(0, 628) / 100.0f;
        pip_glance(SCR / 2 + 200 * cosf(a), SCR / 2 + 200 * sinf(a), 1.2f);
        fr.glance_t = (float)lv_rand(25, 45);
    }
}

static void tick(lv_timer_t *tm)
{
    (void)tm;
    uint32_t now = lv_tick_get();
    int every, window, near = PET_NEAR_NONE;
    friend_listen(&every, &window);
    float gone_s = fmaxf(pet_tune.near_gone_s, 3.5f * (every ? every : 20000) / 1000.0f);
    if (pip_feature_on(PIP_F_FRIEND) && fr.paired && fr.heard && now - fr.heard_at < gone_s * 1000) near = zone(fr.rssi, fr.near);
    if (near != fr.near) {
        int was = fr.near;
        fr.near = near;
        moved(was, near, now);
        if (fr.scr) paint();
    }
    pip_friend(near);
    if (fr.together && shell_local_time() - fr.k.last_seen > 600) fr.k.last_seen = shell_local_time(), keep();
    if (fr.meeting && now - fr.meet_at > MEET_MS) friend_meet(false);
    if (fr.out && now - fr.out_at > WAIT_MS) {
        fr.out = 0;
        if (fr.scr) paint();
    }
    if (fr.delivered && now - fr.done_at > 20000) {
        fr.delivered = false;
        if (fr.scr) paint();
    }
    behave(TICK_MS / 1000.0f, now);
    /* on the air: a feeling, a flag or the ack at once, a new mood at most once a second */
    uint8_t m[FRIEND_MARKER];
    int n = friend_marker(m);
    bool changed = n != fr.aired_n || memcmp(m, fr.aired, (size_t)n);
    bool urgent = n != fr.aired_n || memcmp(m + 5, fr.aired + 5, FRIEND_MARKER - 5);
    if (changed && (urgent || now - fr.aired_at >= 1000)) {
        memcpy(fr.aired, m, sizeof fr.aired), fr.aired_n = n, fr.aired_at = now;
        if (fr.changed) fr.changed();
    }
}

/* ---------- the host ---------- */
void friend_self(const uint8_t id[3]) { memcpy(fr.self, id, 3); }
void friend_on_marker(void (*changed)(void)) { fr.changed = changed; }
void friend_on_save(void (*save)(const void *, size_t)) { fr.save = save; }

void friend_restore(const void *data, size_t size)
{
    const keep_t *k = data;
    if (size != sizeof *k || k->version != 1) return;
    fr.k = *k;
    fr.k.name[sizeof fr.k.name - 1] = 0;
    fr.paired = true;
    named();
}

const char *friend_name(void) { return fr.paired ? fr.k.name : ""; }

void friend_forget(void)
{
    memset(&fr.k, 0, sizeof fr.k);
    fr.paired = fr.heard = fr.together = false, fr.out = 0, fr.near = PET_NEAR_NONE, fr.pending = -1, fr.pending_feeling = 0;
    fr.delivered = false, fr.got = fr.last_sent = 0;
    pip_friend(PET_NEAR_NONE);
    keep();
    named();
    if (fr.scr && fr.view == 2) build(1); /* forgotten from the web page while the app was open */
}

void friend_init(void) { lv_timer_create(tick, TICK_MS, NULL); }

void friend_send(int f)
{
    if (f < 1 || f > FRIEND_FEELINGS || !fr.paired) return;
    fr.k.sent_seq = (uint8_t)(fr.k.sent_seq % 15 + 1), keep();
    fr.out = fr.last_sent = f, fr.out_at = lv_tick_get(), fr.delivered = false;
    pip_react(feelings[f].mood, 2.0f, "sent");
    if (fr.scr) paint();
}

void friend_meet(bool on)
{
    if (on) fr.meet_at = lv_tick_get(), fr.cand_ok = false;
    if (on == fr.meeting) return;
    fr.meeting = on;
    if (fr.scr) paint();
}

static void introduce(bool show)
{
    memset(&fr.k, 0, sizeof fr.k);
    fr.k.version = 1;
    memcpy(fr.k.id, fr.cand, 3);
    strcpy(fr.k.name, fr.cand_name);
    fr.k.last_seen = shell_local_time(); /* together now: no "long time no see" */
    fr.paired = true, fr.heard = fr.together = false;
    keep();
    named();
    fr.meet_at = lv_tick_get() - MEET_MS + 15000; /* still looking for 15 s, so the other one can say yes too */
    if (!show) return;
    char t[64];
    snprintf(t, sizeof t, "%s теперь друг", fr.k.name);
    toast(t);
    pip_react(PIP_LOVE, 3.0f, "friend");
}

void friend_pair(const uint8_t id[3], const char *name)
{
    memcpy(fr.cand, id, 3);
    cut(fr.cand_name, sizeof fr.cand_name, name && *name ? name : "Пип");
    introduce(false);
    fr.meet_at = lv_tick_get() - MEET_MS; /* and not looking any more */
}

const char *friend_report(void)
{
    static char r[112];
    char name[sizeof fr.k.name];
    strcpy(name, fr.paired ? fr.k.name : "-");
    for (char *c = name; *c; c++)
        if (*c == ' ') *c = '_';
    snprintf(r, sizeof r, "friend=%s near=%d rssi=%d fsent=%d%c fgot=%d meeting=%d fview=%d", name, fr.near,
             fr.near ? (int)fr.rssi : 0, fr.out ? fr.out : fr.last_sent,
             fr.out ? '~' : fr.delivered ? '+' : '-', fr.got, fr.meeting, fr.scr ? fr.view : 0);
    return r;
}

/* ---------- the app ---------- */
static lv_draw_buf_t *portrait(int mood, int size)
{
    lv_color_format_t cf = lv_display_get_color_format(NULL) == LV_COLOR_FORMAT_RGB565_SWAPPED ? LV_COLOR_FORMAT_RGB565_SWAPPED
                                                                                               : LV_COLOR_FORMAT_RGB565;
    lv_draw_buf_t *b = lv_draw_buf_create(size, size, cf, 0);
    if (b) pip_portrait(mood, (uint16_t *)b->data, size);
    return b;
}

static void slot_tap(lv_event_t *e)
{
    fr.pick = (int)(intptr_t)lv_event_get_user_data(e);
    paint();
}
static void big_tap(lv_event_t *e)
{
    (void)e;
    friend_send(fr.pick);
}
static void forget_tap(lv_event_t *e)
{
    (void)e;
    build(3); /* asks first */
}
static void meet_tap(lv_event_t *e)
{
    (void)e;
    if (fr.view == 3) { friend_forget(); build(1); return; }
    if (!fr.meeting) friend_meet(true);
    else if (fr.cand_ok) introduce(true), build(2);
    else friend_meet(false);
}
static void cancel_tap(lv_event_t *e)
{
    (void)e;
    build(2);
}

static void status_text(char *t, size_t size)
{
    if (!pip_feature_on(PIP_F_FRIEND)) snprintf(t, size, "выключено");
    else if (fr.out) snprintf(t, size, fr.near ? "летит…" : "ждёт встречи");
    else if (fr.delivered) snprintf(t, size, "доставлено");
    else snprintf(t, size, fr.near >= PET_NEAR_ROOM ? "рядом" : fr.near ? "где-то рядом" : "нет рядом");
}

static void paint(void)
{
    if (!fr.scr) return;
    char t[80];
    if (fr.view == 2) {
        if (fr.big_mood != feelings[fr.pick].mood) {
            lv_draw_buf_t *old = fr.big_pic;
            fr.big_pic = portrait(fr.big_mood = feelings[fr.pick].mood, BIG);
            lv_image_set_src(fr.big, fr.big_pic);
            if (old) lv_draw_buf_destroy(old);
        }
        lv_label_set_text(fr.word, th_label(feelings[fr.pick].word));
        float a = (fr.pick - 1) * 3.14159265f / 4;
        lv_obj_set_pos(fr.ring, (int)lroundf(SCR / 2 + RING_R * sinf(a)) - SLOT / 2 - 8, (int)lroundf(SCR / 2 - RING_R * cosf(a)) - SLOT / 2 - 8);
        status_text(t, sizeof t);
        lv_label_set_text(fr.status, th_label(t));
    } else if (fr.view == 1) {
        const char *hint = !fr.meeting ? "Открой это и на втором Пипе, сложи их и нажми"
                           : !fr.cand_ok ? "Ищу второго Пипа…" : NULL;
        if (!hint) snprintf(t, sizeof t, "Это %s?", fr.cand_name);
        lv_label_set_text(fr.hint, hint ? hint : t);
        lv_label_set_text(lv_obj_get_child(fr.btn, 0), th_label(!fr.meeting ? "Познакомить" : fr.cand_ok ? "Да" : "Отмена"));
    }
}

static void build(int view)
{
    lv_obj_t *scr = fr.scr;
    lv_obj_clean(scr);
    fr.status = fr.word = fr.big = fr.ring = fr.hint = fr.btn = NULL;
    fr.view = view;
    if (fr.big_pic) lv_draw_buf_destroy(fr.big_pic), fr.big_pic = NULL;
    fr.big_mood = -1;
    if (view == 2) { /* the feelings round the edge, the one picked in the middle: a tap sends it */
        fr.ring = lv_obj_create(scr);
        lv_obj_remove_style_all(fr.ring);
        lv_obj_set_size(fr.ring, SLOT + 16, SLOT + 16);
        lv_obj_set_style_radius(fr.ring, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(fr.ring, 3, 0);
        lv_obj_set_style_border_color(fr.ring, lv_color_hex(th->accent), 0);
        for (int i = 0; i < FRIEND_FEELINGS; i++) {
            if (!fr.pic[i]) fr.pic[i] = portrait(feelings[i + 1].mood, SLOT);
            float a = i * 3.14159265f / 4;
            lv_obj_t *img = lv_image_create(scr);
            lv_image_set_src(img, fr.pic[i]);
            lv_obj_set_pos(img, (int)lroundf(SCR / 2 + RING_R * sinf(a)) - SLOT / 2, (int)lroundf(SCR / 2 - RING_R * cosf(a)) - SLOT / 2);
            lv_obj_add_flag(img, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_ext_click_area(img, 8);
            lv_obj_add_event_cb(img, slot_tap, LV_EVENT_CLICKED, (void *)(intptr_t)(i + 1));
        }
        fr.big = lv_image_create(scr);
        lv_obj_set_pos(fr.big, SCR / 2 - BIG / 2, BIG_Y - BIG / 2);
        lv_obj_set_size(fr.big, BIG, BIG);
        lv_obj_add_flag(fr.big, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(fr.big, big_tap, LV_EVENT_CLICKED, NULL);
        lv_obj_t *chip = th_box(scr, 0, 0, LV_SIZE_CONTENT, 30, 15, th->panel);
        lv_obj_set_style_pad_hor(chip, 12, 0);
        lv_obj_center(th_text(chip, th->tiny ? th->tiny : th->small, th->dim, "забыть"));
        lv_obj_align(chip, LV_ALIGN_TOP_MID, 0, CHIP_Y);
        lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(chip, 6);
        lv_obj_add_event_cb(chip, forget_tap, LV_EVENT_CLICKED, NULL);
        fr.word = th_text(scr, th->body, th->text, "");
        lv_obj_set_width(fr.word, 200);
        lv_obj_align(fr.word, LV_ALIGN_TOP_MID, 0, BIG_Y + BIG / 2 + 4);
        fr.status = th_text(scr, th->small, th->dim, "");
        lv_obj_set_width(fr.status, 170);
        lv_obj_align(fr.status, LV_ALIGN_TOP_MID, 0, BIG_Y + BIG / 2 + 40);
    } else { /* being introduced, or forgetting the friend */
        fr.big_pic = portrait(view == 3 ? PIP_SAD : PIP_CURIOUS, BIG);
        fr.big = lv_image_create(scr);
        lv_image_set_src(fr.big, fr.big_pic);
        lv_obj_set_pos(fr.big, SCR / 2 - BIG / 2, 150 - BIG / 2);
        char t[64];
        snprintf(t, sizeof t, "Забыть %s?", fr.k.name);
        lv_obj_t *title = th_text(scr, th->body, th->text, view == 3 ? t : "Друг");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 36);
        fr.hint = th_text(scr, th->small, th->dim, view == 3 ? "Забудь и на втором, если нужен новый друг" : "");
        lv_obj_set_width(fr.hint, 330);
        lv_label_set_long_mode(fr.hint, LV_LABEL_LONG_WRAP);
        lv_obj_align(fr.hint, LV_ALIGN_TOP_MID, 0, 236);
        fr.btn = th_button(scr, view == 3 ? "Забыть" : "Познакомить", true, meet_tap);
        lv_obj_align(fr.btn, LV_ALIGN_TOP_MID, 0, view == 3 ? 304 : 326);
        if (view == 3) lv_obj_align(th_button(scr, "Отмена", false, cancel_tap), LV_ALIGN_TOP_MID, 0, 372);
    }
    paint();
}

void friend_open(lv_obj_t *scr)
{
    fr.scr = scr;
    build(fr.paired ? 2 : 1);
}

void friend_close(void)
{
    fr.scr = NULL;
    if (!fr.paired) friend_meet(false); /* just introduced: still looking a few seconds, for the other one's yes */
    for (int i = 0; i < FRIEND_FEELINGS; i++)
        if (fr.pic[i]) lv_draw_buf_destroy(fr.pic[i]), fr.pic[i] = NULL;
    if (fr.big_pic) lv_draw_buf_destroy(fr.big_pic), fr.big_pic = NULL;
}

bool friend_button(int id)
{
    if (id != PIP_BTN_PWR) return false; /* the bottom one: back */
    if (fr.view == 2) friend_send(fr.pick);
    else if (fr.view == 1) meet_tap(NULL);
    return true;
}

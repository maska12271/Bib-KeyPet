/* More games: rock paper scissors and sea battle, with Bib or with the friend's Bib (friend.h carries the moves: a
   move is made only once the friend has taken the one before); the tower and the rim runner, for one. */
#include "games.h"
#include "friend.h"
#include "bib.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

scores_t scores;
static void (*scores_save)(const void *, size_t);
void scores_on_save(void (*save)(const void *, size_t)) { scores_save = save; }
void scores_keep(void) { if (scores_save) scores_save(&scores, sizeof scores); }
void scores_restore(const void *data, size_t size)
{
    memcpy(&scores, data, size < sizeof scores ? size : sizeof scores);
    if (scores.maze > 3) scores.maze = 3;
}

#define SCR 466
#define PI_F 3.14159265f

/* ---------- with whom: Bib, or the friend's Bib (a chip each, under the board; only once there is a friend) ---------- */
static void who_build(lv_obj_t *scr, lv_obj_t **chips, int y, lv_event_cb_t cb)
{
    chips[0] = chips[1] = NULL;
    if (!*friend_name()) return;
    lv_obj_t *row = lv_obj_create(scr);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, y);
    const char *names[2] = {tr(TX_WITH_BIB), friend_name()};
    for (int i = 0; i < 2; i++) {
        lv_obj_t *c = chips[i] = lv_obj_create(row);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(c, 12, 0);
        lv_obj_set_style_pad_ver(c, 6, 0);
        lv_obj_set_style_radius(c, th->radius, 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(th->accent), 0);
        lv_obj_set_style_border_color(c, lv_color_hex(th->faint), 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = th_text(c, th->tiny_bold, th->dim, names[i]);
        lv_obj_set_style_max_width(l, 110, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_height(l, lv_font_get_line_height(th->tiny_bold));
    }
}

static void who_paint(lv_obj_t **chips, int mode)
{
    for (int i = 0; i < 2; i++) {
        if (!chips[i]) continue;
        bool on = i == mode;
        if (lv_obj_get_style_bg_opa(chips[i], 0) == (on ? LV_OPA_COVER : LV_OPA_TRANSP) && lv_obj_get_style_border_width(chips[i], 0) == (on ? 0 : 2)) continue;
        lv_obj_set_style_bg_opa(chips[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(chips[i], on ? 0 : 2, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(chips[i], 0), lv_color_hex(on ? th->bg : th->dim), 0);
    }
}

/* the status of a game with the friend that is not being played: asked, gone, or how to ask */
static void duo_waiting(char *s, size_t n, int kind)
{
    int state = friend_game_kind() == kind ? friend_game() : FRIEND_GAME_NONE;
    if (state == FRIEND_GAME_INVITING) snprintf(s, n, tr(TX_WAITING_DOTS), friend_name());
    else if (state == FRIEND_GAME_GONE) snprintf(s, n, "%s %s", friend_name(), friend_game_why());
    else snprintf(s, n, "%s", friend_off() ? friend_off() : tr(TX_INVITE));
}

static void duo_leave(int kind) /* leaving the app: the game with the friend ends (another kind is not ours) */
{
    if (friend_game_kind() == kind) friend_game_leave();
}

/* ================= small effects for the games ================= */
static void fx_x(void *o, int32_t v) { lv_obj_set_style_translate_x(o, v, 0); }
static void fx_y(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void fx_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
static void fx_anim(lv_obj_t *o, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t ms, bool last)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    if (last) lv_anim_set_completed_cb(&a, lv_obj_delete_anim_completed_cb); /* gone with its fade */
    lv_anim_start(&a);
}

/* a few dots fly out from (x, y) and fade: a crash, a perfect landing */
void fx_burst(lv_obj_t *scr, int x, int y, uint32_t color, int n, int reach)
{
    for (int i = 0; i < n; i++) {
        float a = i * 2 * PI_F / n + lv_rand(0, 50) / 100.0f;
        int r = reach * (60 + (int)lv_rand(0, 40)) / 100, s = 5 + (int)lv_rand(0, 4);
        lv_obj_t *d = th_box(scr, x - s / 2, y - s / 2, s, s, LV_RADIUS_CIRCLE, color);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
        fx_anim(d, fx_x, 0, (int32_t)(r * cosf(a)), 480, false);
        fx_anim(d, fx_y, 0, (int32_t)(r * sinf(a)), 480, false);
        fx_anim(d, fx_opa, 255, 0, 480, true);
    }
}

static void fx_grow(void *o, int32_t v) { lv_obj_set_style_outline_pad(o, v, 0); }
void fx_ring(lv_obj_t *scr, int x, int y, uint32_t color, int reach) /* a ring spreads from (x, y) and fades: water, a heart taken */
{
    lv_obj_t *d = th_box(scr, x - 5, y - 5, 10, 10, LV_RADIUS_CIRCLE, color);
    lv_obj_set_style_bg_opa(d, LV_OPA_TRANSP, 0);
    lv_obj_set_style_outline_color(d, lv_color_hex(color), 0);
    lv_obj_set_style_outline_width(d, 4, 0);
    fx_anim(d, fx_grow, 0, reach, 480, false);
    fx_anim(d, fx_opa, 255, 0, 480, true);
}

/* Bib looks in from below: his eyes rise with their middle at y, stay a moment and go down again */
#define PEEK 120  /* his whole picture; the eyes are the middle of it */
#define PEEK_H 58
static lv_obj_t *peek;
static void peek_gone(lv_event_t *e)
{
    lv_draw_buf_destroy(lv_event_get_user_data(e));
    peek = NULL;
}
static void peek_y(void *o, int32_t v) { lv_obj_set_y(lv_obj_get_child(o, 0), (PEEK_H - PEEK) / 2 + v); }
void fx_peek(lv_obj_t *scr, int mood, int y)
{
    if (peek) lv_obj_delete(peek);
    lv_draw_buf_t *b = lv_draw_buf_create(PEEK, PEEK, LV_COLOR_FORMAT_ARGB8888, 0); /* see-through: the game goes on behind */
    if (!b) return;
    bib_portrait_cut(mood, (uint32_t *)b->data, PEEK);
    peek = th_box(scr, (SCR - PEEK) / 2, y - PEEK_H / 2, PEEK, PEEK_H, 0, 0);
    lv_obj_set_style_bg_opa(peek, LV_OPA_TRANSP, 0);
    lv_obj_t *im = lv_image_create(peek);
    lv_image_set_src(im, b);
    lv_obj_add_event_cb(im, peek_gone, LV_EVENT_DELETE, b);
    peek_y(peek, PEEK_H * 2);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, peek);
    lv_anim_set_exec_cb(&a, peek_y);
    lv_anim_set_values(&a, PEEK_H * 3 / 2, 0);
    lv_anim_set_delay(&a, 300); /* after what brought him */
    lv_anim_set_duration(&a, 320);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_set_reverse_delay(&a, 2000);
    lv_anim_set_reverse_duration(&a, 220);
    lv_anim_set_completed_cb(&a, lv_obj_delete_anim_completed_cb);
    lv_anim_start(&a);
}

/* ================= rock paper scissors ================= */
enum { R_NONE, R_ROCK, R_SCISSORS, R_PAPER };
static const char *rps_word(int pick) { return pick ? tr((tx_t)(TX_ROCK + pick - 1)) : ""; }
static bool rps_beats(int a, int b) { return (a == R_ROCK && b == R_SCISSORS) || (a == R_SCISSORS && b == R_PAPER) || (a == R_PAPER && b == R_ROCK); }

#define RPS_BIG 104
#define RPS_BTN 98
#define RPS_BTN_W 112

static struct {
    lv_obj_t *scr, *status, *score, *big[2], *names[2], *btn[3], *chips[2];
    lv_timer_t *poll, *reveal;
    int mode;                   /* 0 Bib, 1 the friend */
    int mine, theirs;           /* the picks shown, R_NONE: not yet */
    int my_n, their_n, shown_n; /* the friend: my picks made, his taken, rounds shown */
    int their_last;
    int wins[2][2];             /* per mode: mine, theirs */
    int round, said;            /* friend_game_round() seen, the state last drawn */
    bool waiting;               /* Bib is thinking */
    const char *result;
} rps;

static lv_point_precise_t blades[5][2][2]; /* each drawn hand's scissor blades */

/* a hand, drawn plainly into a box: a stone, a sheet, a pair of scissors; kind < 0: a question mark */
static void hand(lv_obj_t *box, int slot, int kind, int s, uint32_t ink)
{
    lv_obj_clean(box);
    if (kind == R_ROCK) th_box(box, s * 17 / 100, s * 22 / 100, s * 66 / 100, s * 58 / 100, s * 28 / 100, ink);
    else if (kind == R_PAPER) {
        th_box(box, s * 24 / 100, s * 12 / 100, s * 52 / 100, s * 76 / 100, s / 16, ink);
        for (int k = 0; k < 3; k++) th_box(box, s * 32 / 100, s * (30 + 14 * k) / 100, s * 36 / 100, s > 60 ? 4 : 3, 1, th->bg);
    } else if (kind == R_SCISSORS) {
        static const float ends[2][4] = {{.30f, .72f, .74f, .10f}, {.70f, .72f, .26f, .10f}};
        for (int k = 0; k < 2; k++) {
            blades[slot][k][0] = (lv_point_precise_t){ends[k][0] * s, ends[k][1] * s};
            blades[slot][k][1] = (lv_point_precise_t){ends[k][2] * s, ends[k][3] * s};
            lv_obj_t *l = lv_line_create(box);
            lv_line_set_points(l, blades[slot][k], 2);
            lv_obj_set_style_line_width(l, s / 13 + 1, 0);
            lv_obj_set_style_line_rounded(l, true, 0);
            lv_obj_set_style_line_color(l, lv_color_hex(ink), 0);
            lv_obj_t *ring = th_box(box, (k ? 74 : 26) * s / 100 - s / 8, 80 * s / 100 - s / 8, s / 4, s / 4, LV_RADIUS_CIRCLE, th->bg);
            lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(ring, s / 18 + 1, 0);
            lv_obj_set_style_border_color(ring, lv_color_hex(ink), 0);
        }
    } else {
        lv_obj_center(th_text(box, th->title, th->dim, kind == -2 ? "…" : "?"));
    }
}

static lv_obj_t *hand_box(lv_obj_t *parent, int x, int y, int s)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(b, s, s);
    lv_obj_set_pos(b, x, y);
    return b;
}

static void rps_paint(void)
{
    char s[64];
    bool duo = rps.mode == 1, on = duo && friend_game_on(FRIEND_KIND_RPS);
    int shown = rps.theirs ? rps.theirs : duo && on && rps.my_n > rps.their_n ? -2 : -1;
    hand(rps.big[0], 0, rps.waiting ? R_ROCK : rps.mine ? rps.mine : -1, RPS_BIG, th->text); /* fists till the reveal */
    hand(rps.big[1], 1, rps.waiting ? R_ROCK : shown, RPS_BIG, th->accent);
    fx_opa(rps.big[0], !rps.waiting && rps_beats(rps.theirs, rps.mine) ? LV_OPA_40 : LV_OPA_COVER); /* the beaten one fades */
    fx_opa(rps.big[1], !rps.waiting && rps_beats(rps.mine, rps.theirs) ? LV_OPA_40 : LV_OPA_COVER);
    lv_label_set_text(rps.names[1], th_label(duo ? friend_name() : tr(TX_BIB_LC)));
    if (duo && !on) duo_waiting(s, sizeof s, FRIEND_KIND_RPS);
    else if (rps.result && !rps.waiting && (!duo || rps.shown_n == rps.my_n)) snprintf(s, sizeof s, "%s", rps.result);
    else if (rps.waiting) snprintf(s, sizeof s, "%s", tr(TX_ONE_TWO_THREE));
    else if (duo && rps.my_n > rps.their_n) snprintf(s, sizeof s, tr(TX_WAITING), friend_name());
    else if (duo && rps.their_n > rps.my_n) snprintf(s, sizeof s, tr(TX_IS_READY), friend_name());
    else snprintf(s, sizeof s, "%s", tr(TX_CHOOSE));
    lv_label_set_text(rps.status, th_label(s));
    snprintf(s, sizeof s, "%d : %d", rps.wins[rps.mode][0], rps.wins[rps.mode][1]);
    lv_label_set_text(rps.score, s);
    who_paint(rps.chips, rps.mode);
}

static void rps_still(void) /* the fists stop */
{
    if (rps.reveal) lv_timer_delete(rps.reveal), rps.reveal = NULL;
    rps.waiting = false;
    for (int i = 0; i < 2 && rps.big[i]; i++) lv_anim_delete(rps.big[i], NULL), fx_x(rps.big[i], 0), fx_y(rps.big[i], 0);
}

static void rps_reveal(void)
{
    rps_still();
    int me = rps.mine, him = rps.theirs;
    bool won = rps_beats(me, him), lost = rps_beats(him, me);
    rps.wins[rps.mode][0] += won, rps.wins[rps.mode][1] += lost;
    rps.result = tr(won ? TX_YOU_WIN : lost ? (rps.mode ? TX_LOSS : TX_BIB_WINS) : TX_DRAW);
    if (rps.mode) {
        rps.shown_n = rps.my_n;
        if (won || lost) bib_react(won ? BIB_HAPPY : BIB_SAD, 2.0f, won ? "won" : "lost");
        else voice_say(VOICE_TICK);
    } else if (won || lost) bib_game(won ? BIB_GAME_LOST : BIB_GAME_WON); /* his side of it */
    else voice_say(VOICE_HM);
    rps_paint();
    if (!won && !lost) return;
    lv_anim_t a; /* the winner pushes the other one */
    lv_anim_init(&a);
    lv_anim_set_var(&a, rps.big[lost]);
    lv_anim_set_exec_cb(&a, fx_x);
    lv_anim_set_values(&a, 0, won ? 26 : -26);
    lv_anim_set_duration(&a, 110);
    lv_anim_set_reverse_duration(&a, 200);
    lv_anim_start(&a);
    fx_peek(rps.scr, rps.mode ? (won ? BIB_HAPPY : BIB_SAD) : won ? BIB_INDIGNANT : BIB_HAPPY, FX_PEEK_Y);
}

static void rps_shown(lv_timer_t *t)
{
    (void)t;
    rps.reveal = NULL; /* it ran its one time: LVGL deletes it */
    if (rps.mode == 0) rps.theirs = (int)lv_rand(R_ROCK, R_PAPER);
    rps_reveal();
}

static void rps_shake(void) /* one, two, three: both fists, then the hands */
{
    rps.waiting = true;
    rps.reveal = lv_timer_create(rps_shown, 750, NULL);
    lv_timer_set_repeat_count(rps.reveal, 1);
    for (int i = 0; i < 2; i++) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, rps.big[i]);
        lv_anim_set_exec_cb(&a, fx_y);
        lv_anim_set_values(&a, 0, -24);
        lv_anim_set_duration(&a, 130);
        lv_anim_set_reverse_duration(&a, 110);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_repeat_count(&a, 3);
        lv_anim_start(&a);
    }
    rps_paint();
}

static void rps_new(void) /* a fresh game with the friend */
{
    rps_still();
    rps.mine = rps.theirs = rps.my_n = rps.their_n = rps.shown_n = 0;
    rps.result = NULL;
}

static void rps_pick(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (rps.mode == 0) {
        if (rps.waiting) return;
        rps.mine = k, rps.theirs = R_NONE;
        voice_say(VOICE_TICK);
        rps_shake();
        return;
    }
    if (!friend_game_on(FRIEND_KIND_RPS)) { friend_game_invite(FRIEND_KIND_RPS); rps_paint(); return; }
    /* a new round only once the last one is shown and he has taken my pick */
    if (rps.my_n > rps.their_n || rps.shown_n != rps.my_n || !friend_game_seen()) return;
    rps.my_n++, rps.mine = k, rps.theirs = R_NONE;
    friend_game_moved(k);
    voice_say(VOICE_TICK);
    if (rps.their_n == rps.my_n) rps.theirs = rps.their_last, rps_shake(); /* he had picked already */
    else rps_paint();
}

static void rps_poll(lv_timer_t *t)
{
    (void)t;
    if (rps.mode == 0 && friend_game_on(FRIEND_KIND_RPS)) rps.mode = 1, rps.round = -1; /* his invitation taken here */
    if (rps.mode != 1) return;
    int state = friend_game_kind() == FRIEND_KIND_RPS ? friend_game() : FRIEND_GAME_NONE;
    bool draw = state != rps.said;
    rps.said = state;
    if (friend_game_round() != rps.round) rps.round = friend_game_round(), rps_new(), draw = true;
    int v = friend_game_take();
    if (v >= R_ROCK && v <= R_PAPER) {
        rps.their_n++, rps.their_last = v, draw = true;
        if (rps.their_n == rps.my_n && rps.shown_n < rps.my_n) { rps.theirs = v; rps_shake(); return; }
    }
    if (draw) rps_paint();
}

static void rps_mode(lv_event_t *e)
{
    int mode = (int)(intptr_t)lv_event_get_user_data(e);
    rps_still();
    if (rps.mode == 1 && mode == 0) duo_leave(FRIEND_KIND_RPS);
    rps.mode = mode;
    rps.mine = rps.theirs = 0, rps.result = NULL;
    if (mode == 1) {
        rps.round = friend_game_round(), rps_new();
        if (!friend_game_on(FRIEND_KIND_RPS)) friend_game_invite(FRIEND_KIND_RPS);
    }
    rps_paint();
}

static void rps_tap(lv_event_t *e) /* off the buttons: with the friend gone or not asked, ask him */
{
    (void)e;
    if (rps.mode == 1 && !friend_game_on(FRIEND_KIND_RPS)) friend_game_invite(FRIEND_KIND_RPS), rps_paint();
}

void rps_open(lv_obj_t *scr)
{
    memset(rps.big, 0, sizeof rps.big);
    rps.scr = scr;
    rps.mode = friend_game_on(FRIEND_KIND_RPS) ? 1 : 0;
    rps.mine = rps.theirs = 0, rps.result = NULL, rps.waiting = false;
    rps.round = friend_game_round(), rps.said = -1;
    if (rps.mode) rps_new();
    rps.status = th_text_at(scr, th->small, th->dim, "", -1, 40);
    for (int i = 0; i < 2; i++) {
        rps.big[i] = hand_box(scr, SCR / 2 + (i ? 22 : -22 - RPS_BIG), 84, RPS_BIG);
        rps.names[i] = th_text(scr, th->tiny, th->dim, tr(i ? TX_BIB_LC : TX_YOU));
        lv_obj_set_width(rps.names[i], RPS_BIG + 20);
        lv_label_set_long_mode(rps.names[i], LV_LABEL_LONG_DOT);
        lv_obj_set_pos(rps.names[i], SCR / 2 + (i ? 12 : -32 - RPS_BIG), 194);
    }
    rps.score = th_text_at(scr, th->body, th->text, "", -1, 222);
    for (int k = 0; k < 3; k++) {
        lv_obj_t *b = rps.btn[k] = th_box(scr, SCR / 2 - 176 + k * 120, 268, RPS_BTN_W, RPS_BTN, th->radius ? 22 : 0, th->panel);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, rps_pick, LV_EVENT_CLICKED, (void *)(intptr_t)(k + 1));
        lv_obj_t *box = hand_box(b, (RPS_BTN_W - 54) / 2, 4, 54);
        hand(box, 2 + k, k + 1, 54, th->text);
        lv_obj_t *w = th_text(b, th->tiny, th->dim, rps_word(k + 1));
        lv_obj_set_style_text_letter_space(w, 0, 0); /* «scissors» is the widest */
        lv_obj_align(w, LV_ALIGN_BOTTOM_MID, 0, -4);
    }
    who_build(scr, rps.chips, 376, rps_mode);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, rps_tap, LV_EVENT_CLICKED, NULL);
    rps.poll = lv_timer_create(rps_poll, 100, NULL);
    rps_paint();
}

void rps_close(void)
{
    if (rps.reveal) lv_timer_delete(rps.reveal), rps.reveal = NULL;
    if (rps.poll) lv_timer_delete(rps.poll), rps.poll = NULL;
    if (rps.mode == 1) duo_leave(FRIEND_KIND_RPS);
    rps.scr = NULL;
}

/* ================= sea battle: 5x5, three ships (3, 2, 2) that never touch; shots take turns ================= */
#define SEA_N 5
#define SEA_CELL 50
#define SEA_X0 (SCR / 2 - SEA_N * SEA_CELL / 2)
#define SEA_Y0 110
#define SEA_FLEET 7 /* cells of ship */
#define SEA_WATER 0x6FA8DC
enum { SH_NONE, SH_MISS, SH_HIT, SH_SUNK };
static const int sea_lens[3] = {3, 2, 2};

static struct {
    lv_obj_t *scr, *status, *view, *cell[25], *dot[25], *chips[2];
    lv_timer_t *poll, *bib_t;
    int mode;
    int8_t fleet[25], bib_fleet[25]; /* ship number + 1, 0 water: mine, and Bib's */
    uint8_t on_me[25], on_them[25];  /* the shots: theirs at me, mine at them (SH_*) */
    int my_n, their_n;               /* shots made, shots taken */
    int pending;                     /* my shot waiting for its answer, -1 */
    int hits_mine, hits_theirs;
    int over;                        /* -1 playing, 0 I won, 1 they did */
    bool theirs_shown;
    uint32_t hold_until;             /* the board shown stays till then: a shot to look at */
    const char *flash;               /* what that shot did */
    int last_mine, last_theirs;
    int wins[2][2];
    int round, said;
    uint8_t shown[25];          /* how each cell was last painted (sea_paint), 0: not yet */
} sea = {.pending = -1, .over = -1, .last_mine = -1, .last_theirs = -1};

static void sea_place(int8_t *b)
{
    for (;;) {
        memset(b, 0, 25);
        bool all = true;
        for (int s = 0; s < 3 && all; s++) {
            int len = sea_lens[s];
            bool placed = false;
            for (int k = 0; k < 200 && !placed; k++) {
                bool down = lv_rand(0, 1);
                int x = (int)lv_rand(0, down ? SEA_N - 1 : SEA_N - len), y = (int)lv_rand(0, down ? SEA_N - len : SEA_N - 1);
                bool free_ = true;
                for (int i = 0; i < len && free_; i++) {
                    int cx = x + (down ? 0 : i), cy = y + (down ? i : 0);
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++) {
                            int nx = cx + dx, ny = cy + dy;
                            if (nx >= 0 && nx < SEA_N && ny >= 0 && ny < SEA_N && b[ny * SEA_N + nx]) free_ = false;
                        }
                }
                if (!free_) continue;
                for (int i = 0; i < len; i++) b[(y + (down ? i : 0)) * SEA_N + x + (down ? 0 : i)] = (int8_t)(s + 1);
                placed = true;
            }
            all = placed;
        }
        if (all) return;
    }
}

static int sea_shoot(const int8_t *fleet, uint8_t *marks, int c) /* a shot at a fleet: SH_* */
{
    if (!fleet[c]) return marks[c] = SH_MISS;
    marks[c] = SH_HIT;
    for (int i = 0; i < 25; i++)
        if (fleet[i] == fleet[c] && marks[i] != SH_HIT) return SH_HIT;
    for (int i = 0; i < 25; i++)
        if (fleet[i] == fleet[c]) marks[i] = SH_SUNK;
    return SH_SUNK;
}

static void sea_sink(int c) /* told "sunk": the hits joined to this one are that ship */
{
    if (c < 0 || c >= 25 || sea.on_them[c] != SH_HIT) return;
    sea.on_them[c] = SH_SUNK;
    int x = c % SEA_N, y = c / SEA_N;
    if (x > 0) sea_sink(c - 1);
    if (x < SEA_N - 1) sea_sink(c + 1);
    if (y > 0) sea_sink(c - SEA_N);
    if (y < SEA_N - 1) sea_sink(c + SEA_N);
}

static bool sea_near_sunk(int c)
{
    int x = c % SEA_N, y = c / SEA_N;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int nx = x + dx, ny = y + dy;
            if (nx >= 0 && nx < SEA_N && ny >= 0 && ny < SEA_N && sea.on_me[ny * SEA_N + nx] == SH_SUNK) return true;
        }
    return false;
}

static int sea_bib_aim(void) /* next to a ship he has hit; else anywhere a ship may still be */
{
    int cand[25], n = 0;
    for (int c = 0; c < 25; c++) {
        if (sea.on_me[c] != SH_HIT) continue;
        int x = c % SEA_N, y = c / SEA_N;
        const int nb[4] = {x > 0 ? c - 1 : -1, x < SEA_N - 1 ? c + 1 : -1, y > 0 ? c - SEA_N : -1, y < SEA_N - 1 ? c + SEA_N : -1};
        for (int i = 0; i < 4; i++)
            if (nb[i] >= 0 && !sea.on_me[nb[i]]) cand[n++] = nb[i];
    }
    for (int pass = 0; pass < 2 && !n; pass++)
        for (int c = 0; c < 25; c++)
            if (!sea.on_me[c] && (pass || !sea_near_sunk(c))) cand[n++] = c;
    return cand[lv_rand(0, (uint32_t)n - 1)];
}

static bool sea_my_turn(void)
{
    if (sea.over >= 0 || sea.pending >= 0) return false;
    if (sea.mode == 0) return sea.my_n == sea.their_n && !sea.bib_t;
    return friend_game_on(FRIEND_KIND_SEA) && (sea.my_n + sea.their_n) % 2 == friend_game_side() && friend_game_seen();
}

static void sea_paint(void)
{
    bool theirs = sea.theirs_shown;
    for (int c = 0; c < 25; c++) {
        int mark = theirs ? sea.on_them[c] : sea.on_me[c];
        bool last = c == (theirs ? sea.last_mine : sea.last_theirs);
        uint8_t key = (uint8_t)(1 | mark << 1 | last << 4 | (!theirs && sea.fleet[c]) << 5);
        if (sea.shown[c] == key) continue; /* polled ten times a second: only what changed is drawn */
        sea.shown[c] = key;
        uint32_t col = th->panel;
        if (mark == SH_HIT) col = th->accent;
        else if (mark == SH_SUNK) col = 0x8A3A1E;
        else if (!theirs && sea.fleet[c]) col = 0x58585E;
        if (mark == SH_MISS) col = th->bg;
        lv_obj_set_style_bg_color(sea.cell[c], lv_color_hex(col), 0);
        lv_obj_set_style_border_width(sea.cell[c], last || mark == SH_MISS ? 2 : 0, 0);
        lv_obj_set_style_border_color(sea.cell[c], lv_color_hex(last ? th->text : th->faint), 0);
        lv_obj_set_flag(sea.dot[c], LV_OBJ_FLAG_HIDDEN, mark != SH_MISS);
    }
    char s[64];
    bool duo = sea.mode == 1, on = duo && friend_game_on(FRIEND_KIND_SEA);
    const char *them = duo ? friend_name() : tr(TX_BIB_LC);
    if (duo && !on && sea.over < 0) duo_waiting(s, sizeof s, FRIEND_KIND_SEA);
    else if (sea.over >= 0)
        snprintf(s, sizeof s, "%s   %d:%d", tr(sea.over == 0 ? TX_YOU_WON : duo ? TX_LOSS : TX_BIB_WON), sea.wins[sea.mode][0], sea.wins[sea.mode][1]);
    else if (sea.flash && lv_tick_get() < sea.hold_until) snprintf(s, sizeof s, "%s", sea.flash);
    else if (sea.pending >= 0) snprintf(s, sizeof s, "…");
    else if (sea_my_turn()) snprintf(s, sizeof s, "%s", tr(TX_YOUR_SHOT));
    else {
        if (duo) snprintf(s, sizeof s, tr(TX_SHOOTS), them);
        else snprintf(s, sizeof s, "%s", tr(TX_BIB_AIMS));
    }
    th_set_text(sea.status, th_label(s));
    th_set_text(sea.view, th_label(tr(theirs ? TX_THEIR_SEA : TX_YOUR_SEA)));
    who_paint(sea.chips, sea.mode);
}

static void sea_new(void)
{
    sea_place(sea.fleet);
    if (sea.mode == 0) sea_place(sea.bib_fleet);
    memset(sea.on_me, 0, sizeof sea.on_me), memset(sea.on_them, 0, sizeof sea.on_them);
    sea.my_n = sea.their_n = sea.hits_mine = sea.hits_theirs = 0;
    sea.pending = sea.over = sea.last_mine = sea.last_theirs = -1;
    sea.flash = NULL, sea.hold_until = 0, sea.theirs_shown = true;
    if (sea.bib_t) lv_timer_delete(sea.bib_t), sea.bib_t = NULL;
}

static const char *sea_said(int r) { return tr(r == SH_MISS ? TX_MISS : r == SH_HIT ? TX_HIT : TX_SUNK); }

static void sea_down(const uint8_t *marks, int c, uint32_t *seen) /* each cell of the ship slides under, bubbles over it */
{
    if (c < 0 || c >= 25 || marks[c] != SH_SUNK || *seen >> c & 1) return;
    *seen |= 1u << c;
    int x = c % SEA_N, y = c / SEA_N, px = SEA_X0 + x * SEA_CELL, py = SEA_Y0 + y * SEA_CELL;
    lv_obj_t *o = th_box(sea.scr, px + 2, py + 2, SEA_CELL - 4, SEA_CELL - 4, 8, th->accent);
    fx_anim(o, fx_y, 0, 30, 900, false);
    fx_anim(o, fx_opa, 255, 0, 900, true);
    fx_burst(sea.scr, px + SEA_CELL / 2, py + SEA_CELL / 2, SEA_WATER, 4, 40);
    if (x > 0) sea_down(marks, c - 1, seen);
    if (x < SEA_N - 1) sea_down(marks, c + 1, seen);
    sea_down(marks, c - SEA_N, seen);
    sea_down(marks, c + SEA_N, seen);
}

static void sea_fx(const uint8_t *marks, int c, int r) /* what a shot does there: a splash, a hit, a ship going down */
{
    int x = SEA_X0 + c % SEA_N * SEA_CELL + SEA_CELL / 2, y = SEA_Y0 + c / SEA_N * SEA_CELL + SEA_CELL / 2;
    uint32_t seen = 0;
    if (r == SH_SUNK) { sea_down(marks, c, &seen); return; }
    fx_ring(sea.scr, x, y, r == SH_MISS ? SEA_WATER : th->accent, r == SH_MISS ? 34 : 22);
    fx_burst(sea.scr, x, y, r == SH_MISS ? SEA_WATER : 0xFFC04A, r == SH_MISS ? 5 : 10, r == SH_MISS ? 30 : 58);
}

static void sea_hold(const char *what, bool theirs, uint32_t ms)
{
    sea.flash = what, sea.theirs_shown = theirs, sea.hold_until = lv_tick_get() + ms;
}

static void sea_end(int who)
{
    sea.over = who;
    sea.wins[sea.mode][who]++;
    if (sea.mode) bib_react(who ? BIB_SAD : BIB_HAPPY, 2.5f, who ? "lost" : "won");
    else bib_game(who ? BIB_GAME_WON : BIB_GAME_LOST);
    fx_peek(sea.scr, sea.mode ? (who ? BIB_SAD : BIB_HAPPY) : who ? BIB_HAPPY : BIB_INDIGNANT, FX_PEEK_Y);
}

static void sea_answered(int r) /* my shot's result */
{
    int c = sea.pending;
    sea.pending = -1;
    sea.on_them[c] = (uint8_t)r;
    if (r == SH_SUNK) sea.on_them[c] = SH_HIT, sea_sink(c);
    sea.hits_mine += r >= SH_HIT;
    voice_say(r == SH_MISS ? VOICE_TICK : VOICE_OH);
    sea_hold(sea_said(r), true, 1200);
    sea_fx(sea.on_them, c, r);
    if (sea.hits_mine == SEA_FLEET) sea_end(0);
}

static void sea_hit_me(int c) /* their shot */
{
    int r = sea_shoot(sea.fleet, sea.on_me, c);
    sea.their_n++, sea.last_theirs = c;
    sea.hits_theirs += r >= SH_HIT;
    if (sea.mode) friend_game_reply(r);
    voice_say(r == SH_MISS ? VOICE_TICK : VOICE_SAD);
    sea_hold(sea_said(r), false, 1400);
    sea_fx(sea.on_me, c, r);
    if (sea.hits_theirs == SEA_FLEET) sea_end(1);
}

static void sea_bib(lv_timer_t *t)
{
    (void)t;
    sea.bib_t = NULL;
    if (sea.over < 0) sea_hit_me(sea_bib_aim());
    sea_paint();
}

static void sea_poll(lv_timer_t *t)
{
    (void)t;
    if (sea.mode == 0 && friend_game_on(FRIEND_KIND_SEA)) sea.mode = 1, sea.round = -1; /* his invitation taken here */
    if (sea.mode == 1) {
        int state = friend_game_kind() == FRIEND_KIND_SEA ? friend_game() : FRIEND_GAME_NONE;
        if (state != sea.said) sea.said = state;
        if (friend_game_round() != sea.round) sea.round = friend_game_round(), sea_new();
        if (sea.pending >= 0) {
            int r = friend_game_answer_for_me();
            if (r >= SH_MISS && r <= SH_SUNK) sea_answered(r);
        }
        int v = friend_game_take();
        if (v >= 0 && v < 25 && sea.over < 0) sea_hit_me(v);
    } else if (sea.over < 0 && !sea.bib_t && sea.their_n < sea.my_n && lv_tick_get() >= sea.hold_until) {
        sea.bib_t = lv_timer_create(sea_bib, 700, NULL); /* his turn, after a look at mine */
        lv_timer_set_repeat_count(sea.bib_t, 1);
        sea_hold(NULL, false, 900);
    }
    if (lv_tick_get() >= sea.hold_until) sea.theirs_shown = sea.over >= 0 || sea.pending >= 0 || sea_my_turn() || (sea.mode == 1 && !friend_game_on(FRIEND_KIND_SEA));
    sea_paint();
}

static void sea_tap(lv_event_t *e)
{
    (void)e;
    if (sea.mode == 1 && (!friend_game_on(FRIEND_KIND_SEA) || sea.over >= 0)) { /* gone or over: ask for another */
        if (!(friend_game_kind() == FRIEND_KIND_SEA && friend_game() == FRIEND_GAME_INVITING)) friend_game_invite(FRIEND_KIND_SEA);
        sea_paint();
        return;
    }
    if (sea.over >= 0) { sea_new(), sea_paint(); return; }
    if (!sea_my_turn() || !sea.theirs_shown) return;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (p.x < SEA_X0 || p.y < SEA_Y0) return;
    int cx = (p.x - SEA_X0) / SEA_CELL, cy = (p.y - SEA_Y0) / SEA_CELL;
    if (cx >= SEA_N || cy >= SEA_N) return;
    int c = cy * SEA_N + cx;
    if (sea.on_them[c]) return;
    sea.my_n++, sea.pending = c, sea.last_mine = c;
    if (sea.mode == 1) friend_game_moved(c);
    else sea_answered(sea_shoot(sea.bib_fleet, sea.on_them, c));
    sea_paint();
}

static void sea_mode(lv_event_t *e)
{
    int mode = (int)(intptr_t)lv_event_get_user_data(e);
    if (sea.mode == 1 && mode == 0) duo_leave(FRIEND_KIND_SEA);
    sea.mode = mode;
    sea.round = friend_game_round();
    sea_new();
    if (mode == 1 && !friend_game_on(FRIEND_KIND_SEA)) friend_game_invite(FRIEND_KIND_SEA);
    sea_paint();
}

void sea_open(lv_obj_t *scr)
{
    sea.scr = scr;
    memset(sea.shown, 0, sizeof sea.shown);
    sea.mode = friend_game_on(FRIEND_KIND_SEA) ? 1 : 0;
    sea.round = friend_game_round(), sea.said = -1;
    sea_new();
    sea.status = th_text_at(scr, th->small, th->dim, "", -1, 40);
    sea.view = th_text_at(scr, th->tiny, th->dim, "", -1, 78);
    for (int c = 0; c < 25; c++) {
        lv_obj_t *o = sea.cell[c] = th_box(scr, SEA_X0 + c % SEA_N * SEA_CELL + 2, SEA_Y0 + c / SEA_N * SEA_CELL + 2, SEA_CELL - 4,
                                           SEA_CELL - 4, th->radius ? 8 : 0, th->panel);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        sea.dot[c] = th_box(o, (SEA_CELL - 4) / 2 - 5, (SEA_CELL - 4) / 2 - 5, 10, 10, LV_RADIUS_CIRCLE, th->dim);
    }
    who_build(scr, sea.chips, 376, sea_mode);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, sea_tap, LV_EVENT_CLICKED, NULL);
    sea.poll = lv_timer_create(sea_poll, 100, NULL);
    sea_paint();
}

void sea_close(void)
{
    if (sea.bib_t) lv_timer_delete(sea.bib_t), sea.bib_t = NULL;
    if (sea.poll) lv_timer_delete(sea.poll), sea.poll = NULL;
    if (sea.mode == 1) duo_leave(FRIEND_KIND_SEA);
    sea.scr = NULL;
}

/* ================= tower: a block swings over the tower; tap to drop it, what hangs over is cut off ================= */
#define TW_H 26
#define TW_FLOOR 400 /* the base's bottom edge */
#define TW_BASE 180
#define TW_SWING 150
#define TW_N 18      /* blocks kept: the older ones have sunk off the screen */
#define TW_TOP 150   /* the swinging block never rises above this */

static struct {
    lv_obj_t *scr, *score, *best_l, *hint, *blk[TW_N], *moving, *piece;
    lv_timer_t *t;
    float x[TW_N];
    int w[TW_N];
    int level, state; /* state 0 playing, 1 over */
    float phase, speed, mx, cam, piece_x, piece_y, piece_v;
    int mw, piece_w;
    uint32_t last, over_at;
} tw;

static lv_color_t tw_color(int level) { return lv_color_hsv_to_rgb((uint16_t)((18 + level * 11) % 360), 60, 96); }

static void tw_place(lv_obj_t *o, float x, int w, int level)
{
    lv_obj_set_size(o, w, TW_H - 2);
    lv_obj_set_pos(o, (int32_t)lroundf(SCR / 2 + x - w / 2.0f), (int32_t)lroundf(TW_FLOOR - (level + 1) * TW_H + tw.cam));
}

static void tw_layout(void)
{
    for (int k = tw.level - TW_N + 1; k <= tw.level; k++)
        if (k >= 0) tw_place(tw.blk[k % TW_N], tw.x[k % TW_N], tw.w[k % TW_N], k);
}

static void tw_text(void)
{
    char s[32];
    snprintf(s, sizeof s, "%d", tw.level);
    lv_label_set_text(tw.score, s);
    snprintf(s, sizeof s, tr(TX_BEST), scores.tower);
    lv_label_set_text(tw.best_l, th_label(s));
}

static void tw_new(void)
{
    tw.level = 0, tw.state = 0, tw.cam = 0;
    tw.x[0] = 0, tw.w[0] = TW_BASE;
    for (int i = 0; i < TW_N; i++) lv_obj_add_flag(tw.blk[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(tw.blk[0], LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(tw.blk[0], tw_color(0), 0);
    tw.mw = TW_BASE, tw.phase = -PI_F / 2, tw.speed = 2.0f;
    lv_obj_remove_flag(tw.moving, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(tw.moving, tw_color(1), 0);
    lv_obj_add_flag(tw.piece, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(tw.hint, th_label(tr(TX_TOWER_HELP)));
    tw_layout();
    tw_text();
}

static void tw_cut(float x, int w) /* a piece falls away */
{
    tw.piece_x = x, tw.piece_w = w, tw.piece_y = TW_FLOOR - (tw.level + 2) * TW_H + tw.cam, tw.piece_v = 0;
    lv_obj_set_size(tw.piece, w, TW_H - 2);
    lv_obj_set_style_bg_color(tw.piece, tw_color(tw.level + 1), 0);
    lv_obj_remove_flag(tw.piece, LV_OBJ_FLAG_HIDDEN);
}

static void tw_glow(void *o, int32_t v) /* 0..255: the ring grows out and fades */
{
    lv_obj_set_style_outline_pad(o, v * 14 / 255, 0);
    lv_obj_set_style_outline_opa(o, (lv_opa_t)(255 - v), 0);
}

static void tw_drop(void)
{
    if (tw.state) {
        if (lv_tick_elaps(tw.over_at) > 600) tw_new();
        return;
    }
    int k = tw.level % TW_N;
    float px = tw.x[k], pw = (float)tw.w[k];
    float l = fmaxf(tw.mx - tw.mw / 2.0f, px - pw / 2), r = fminf(tw.mx + tw.mw / 2.0f, px + pw / 2);
    lv_label_set_text(tw.hint, "");
    if (r - l < 2) { /* missed it all: the end */
        tw_cut(tw.mx, tw.mw);
        lv_obj_add_flag(tw.moving, LV_OBJ_FLAG_HIDDEN);
        tw.state = 1, tw.over_at = lv_tick_get();
        bool record = tw.level > scores.tower && scores.tower > 0;
        if (tw.level > scores.tower) scores.tower = (uint16_t)tw.level, scores_keep();
        if (record) bib_game(BIB_GAME_RECORD);
        else voice_say(VOICE_SAD);
        fx_peek(tw.scr, record ? BIB_AMAZED : BIB_SAD, FX_PEEK_Y);
        lv_label_set_text(tw.hint, th_label(tr(TX_TOWER_FELL)));
        tw_text();
        return;
    }
    bool perfect = fabsf(tw.mx - px) < 4;
    float nx = perfect ? px : (l + r) / 2;
    int nw = perfect ? tw.mw : (int)lroundf(r - l);
    if (!perfect) { /* what hangs over */
        float cut_l = tw.mx > px ? r : tw.mx - tw.mw / 2.0f, cut_r = tw.mx > px ? tw.mx + tw.mw / 2.0f : l;
        if (cut_r - cut_l >= 1) tw_cut((cut_l + cut_r) / 2, (int)lroundf(cut_r - cut_l));
    }
    tw.level++;
    k = tw.level % TW_N;
    tw.x[k] = nx, tw.w[k] = nw;
    lv_obj_set_style_bg_color(tw.blk[k], tw_color(tw.level), 0);
    lv_obj_remove_flag(tw.blk[k], LV_OBJ_FLAG_HIDDEN);
    tw.mw = nw, tw.phase = tw.level % 2 ? PI_F / 2 : -PI_F / 2; /* the next comes from the other side */
    tw.speed = fminf(2.0f + tw.level * 0.09f, 4.6f);
    lv_obj_set_style_bg_color(tw.moving, tw_color(tw.level + 1), 0);
    voice_say(perfect ? VOICE_HAPPY : VOICE_TICK);
    if (perfect) lv_label_set_text(tw.hint, th_label(tr(TX_PERFECT)));
    tw_layout();
    tw_text();
    if (perfect) { /* a ring of light round the block, and sparks off its ends */
        lv_obj_t *b = tw.blk[k];
        lv_obj_set_style_outline_color(b, lv_color_white(), 0);
        lv_obj_set_style_outline_width(b, 3, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, b);
        lv_anim_set_exec_cb(&a, tw_glow);
        lv_anim_set_values(&a, 0, 255);
        lv_anim_set_duration(&a, 450);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
        int y = (int)lroundf(TW_FLOOR - (tw.level + 1) * TW_H + tw.cam + TW_H / 2.0f);
        fx_burst(tw.scr, (int)lroundf(SCR / 2 + nx - nw / 2.0f), y, 0xFFFFFF, 5, 34);
        fx_burst(tw.scr, (int)lroundf(SCR / 2 + nx + nw / 2.0f), y, 0xFFFFFF, 5, 34);
    }
}

static void tw_tick(lv_timer_t *t)
{
    (void)t;
    float dt = fminf(lv_tick_elaps(tw.last) / 1000.0f, 0.05f);
    tw.last = lv_tick_get();
    if (shell_covered()) return;
    float cam_to = fmaxf(0, TW_TOP - (TW_FLOOR - (tw.level + 2) * TW_H));
    if (fabsf(cam_to - tw.cam) > 0.5f) tw.cam += (cam_to - tw.cam) * fminf(1, dt * 6), tw_layout();
    if (!tw.state) {
        tw.phase += tw.speed * dt;
        tw.mx = TW_SWING * sinf(tw.phase);
        lv_obj_set_size(tw.moving, tw.mw, TW_H - 2);
        lv_obj_set_pos(tw.moving, (int32_t)lroundf(SCR / 2 + tw.mx - tw.mw / 2.0f), (int32_t)lroundf(TW_FLOOR - (tw.level + 2) * TW_H + tw.cam));
    }
    if (!lv_obj_has_flag(tw.piece, LV_OBJ_FLAG_HIDDEN)) {
        tw.piece_v += 1500 * dt, tw.piece_y += tw.piece_v * dt;
        if (tw.piece_y > SCR) lv_obj_add_flag(tw.piece, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_set_pos(tw.piece, (int32_t)lroundf(SCR / 2 + tw.piece_x - tw.piece_w / 2.0f), (int32_t)tw.piece_y);
    }
}

static void tw_tap(lv_event_t *e) { (void)e; if (!shell_on_handle()) tw_drop(); }

void tower_open(lv_obj_t *scr)
{
    tw.scr = scr;
    for (int i = 0; i < TW_N; i++) tw.blk[i] = th_box(scr, 0, 0, 10, TW_H - 2, th->radius ? 4 : 0, th->accent);
    tw.moving = th_box(scr, 0, 0, 10, TW_H - 2, th->radius ? 4 : 0, th->accent);
    tw.piece = th_box(scr, 0, 0, 10, TW_H - 2, th->radius ? 4 : 0, th->accent);
    for (int i = 0; i < TW_N; i++) lv_obj_remove_flag(tw.blk[i], LV_OBJ_FLAG_CLICKABLE);
    tw.score = th_text_at(scr, th->title, th->text, "", -1, 34);
    tw.best_l = th_text_at(scr, th->tiny, th->dim, "", -1, 84);
    tw.hint = th_text_at(scr, th->small, th->dim, "", -1, 112);
    lv_obj_set_style_text_align(tw.hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, tw_tap, LV_EVENT_PRESSED, NULL); /* on the touch, not the lift: timing is the game */
    tw.last = lv_tick_get();
    tw_new();
    tw.t = lv_timer_create(tw_tick, 16, NULL);
}

void tower_close(void)
{
    if (tw.t) lv_timer_delete(tw.t), tw.t = NULL;
    tw.scr = NULL;
}

bool tower_button(int id)
{
    if (id != BIB_BTN_PWR) return false;
    tw_drop();
    return true;
}

/* ================= rim runner: Bib stays at the bottom of the rim and the world turns under him; tap to jump the
   spikes, and from 15 on stay down under the birds ================= */
#define RR_R 214     /* the ground: px from the middle to Bib's feet */
#define RR_BIB 30
#define RR_SPIKE 22  /* a spike's base and height */
#define RR_N 8
#define RR_JUMP 560.0f
#define RR_FALL 1900.0f
#define RR_BIRDS 15  /* from this score some of what comes flies */
#define RR_BIRD_H 48 /* a bird's middle above the ground: standing clears it, a jump flies into it */
#define RR_STEPS 64  /* turned copies of each shape */
#define RR_MASK 30
#define RR_SEEN 4.9f /* rad ahead where things come into view, fading in */
#define RR_GONE 0.9f /* rad behind where they are gone, */
#define RR_PASS 0.25f /* fading from here */
#define RR_IN 0.9f   /* rad they take to come into view */
#define RR_SINK 16   /* px they rise out of the ground meanwhile, and sink back */
#define RR_DOTS 30   /* the ground's pebbles, turning with it */

static struct {
    lv_obj_t *scr, *bib, *eye[2], *score_l, *best_l, *hint, *thing[RR_N], *dot[RR_DOTS];
    lv_timer_t *t;
    float in; /* a new round: what is there already comes into view, 0..1 */
    float a, h, v, speed, ahead; /* how far the world has turned (rad), Bib's height and climb, px/s along the ground */
    float thing_a[RR_N];
    bool on[RR_N], bird[RR_N], passed[RR_N];
    int score, state; /* state 0 ready, 1 running, 2 over */
    uint32_t last, over_at;
} rr;

static lv_draw_buf_t *rr_masks; /* [2][RR_STEPS]: spikes, then birds; one block, as are their pixels */

static float rr_edge(float px, float py, float ax, float ay, float bx, float by) /* > 0 left of a->b (y up) */
{
    return ((bx - ax) * (py - ay) - (by - ay) * (px - ax)) / sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
}
static float rr_arc(float x, float y, float cx) /* from the upper half of a 6.5 px circle round (cx, -2): a wing */
{
    if (y >= -2) return fabsf(sqrtf((x - cx) * (x - cx) + (y + 2) * (y + 2)) - 6.5f);
    return fminf(sqrtf((x - cx + 6.5f) * (x - cx + 6.5f) + (y + 2) * (y + 2)), sqrtf((x - cx - 6.5f) * (x - cx - 6.5f) + (y + 2) * (y + 2)));
}

/* how much of a pixel a shape covers, in its own frame: x along the ground, y up away from it */
static float rr_cover(int bird, float x, float y)
{
    float d;
    if (!bird) d = fminf(rr_edge(x, y, -8, -12, 8, -12), fminf(rr_edge(x, y, 8, -12, 0, 13), rr_edge(x, y, 0, 13, -8, -12))); /* narrow: the point reads whichever way it turns */
    else d = fmaxf(2.6f - fminf(rr_arc(x, y, -6.5f), rr_arc(x, y, 6.5f)), 3.2f - sqrtf(x * x + (y + 1) * (y + 1))); /* a gull */
    return d + 0.5f > 1 ? 1 : d + 0.5f < 0 ? 0 : d + 0.5f;
}

/* Every shape at every turn, drawn once (on the board ~20 ms): turning images live costs every frame. */
static void rr_masks_make(void)
{
    if (rr_masks) return;
    uint32_t stride = lv_draw_buf_width_to_stride(RR_MASK, LV_COLOR_FORMAT_A8), size = stride * RR_MASK;
    uint8_t *px = lv_malloc(2 * RR_STEPS * size);
    lv_draw_buf_t *m = lv_malloc(2 * RR_STEPS * sizeof *m);
    if (!px || !m) { lv_free(px), lv_free(m); return; }
    for (int i = 0; i < 2 * RR_STEPS; i++) {
        lv_draw_buf_init(&m[i], RR_MASK, RR_MASK, LV_COLOR_FORMAT_A8, stride, px + (size_t)i * size, size);
        float th = (i % RR_STEPS) * 2 * PI_F / RR_STEPS; /* where on the rim: clockwise from the top */
        float ux = -sinf(th), uy = cosf(th), tx = cosf(th), ty = sinf(th); /* up (to the middle) and along, on the glass */
        for (int y = 0; y < RR_MASK; y++)
            for (int x = 0; x < RR_MASK; x++) {
                float sx = x + 0.5f - RR_MASK / 2.0f, sy = y + 0.5f - RR_MASK / 2.0f;
                px[(size_t)i * size + y * stride + x] = (uint8_t)(255 * rr_cover(i >= RR_STEPS, sx * tx + sy * ty, sx * ux + sy * uy));
            }
    }
    rr_masks = m;
}

static void rr_at(lv_obj_t *o, float a, float r, int size) /* a: clockwise from the top */
{
    lv_obj_set_pos(o, (int32_t)lroundf(SCR / 2 + r * sinf(a) - size / 2.0f), (int32_t)lroundf(SCR / 2 - r * cosf(a) - size / 2.0f));
}

static void rr_text(void)
{
    char s[32];
    snprintf(s, sizeof s, "%d", rr.score);
    lv_label_set_text(rr.score_l, s);
    snprintf(s, sizeof s, tr(TX_BEST), scores.runner);
    lv_label_set_text(rr.best_l, th_label(s));
}

/* a thing `ahead` rad in front of Bib: on the glass at PI - ahead (he stands at the bottom, the world comes round
   from his right) */
static void rr_show(int k)
{
    float d = rr.thing_a[k] - rr.a, th = PI_F - d;
    int step = ((int)lroundf(th / (2 * PI_F) * RR_STEPS) % RR_STEPS + RR_STEPS) % RR_STEPS;
    if (rr_masks) {
        lv_draw_buf_t *m = &rr_masks[(rr.bird[k] ? RR_STEPS : 0) + step];
        if (lv_image_get_src(rr.thing[k]) != m) lv_image_set_src(rr.thing[k], m);
    }
    float in = fminf(rr.in, fminf((RR_SEEN - d) / RR_IN, (d + RR_GONE) / (RR_GONE - RR_PASS)));
    in = in > 1 ? 1 : in < 0 ? 0 : in * in * (3 - 2 * in);
    float r = rr.bird[k] ? RR_R - RR_BIRD_H + 3 * sinf(rr.a * 9 + k) - RR_SINK * (1 - in) : RR_R - RR_SPIKE / 2.0f + RR_SINK * (1 - in);
    rr_at(rr.thing[k], th, r, RR_MASK);
    lv_obj_set_style_opa(rr.thing[k], (lv_opa_t)(255 * in), 0);
}

static void rr_spawn(void)
{
    while (rr.ahead < rr.a + RR_SEEN) {
        int k = 0;
        while (k < RR_N && rr.on[k]) k++;
        if (k == RR_N) return;
        bool bird = rr.score >= RR_BIRDS && lv_rand(0, 99) < 35;
        float gap = lv_rand(170, 290) + rr.speed * 0.3f;
        if (bird || (k > 0 && rr.bird[(k + RR_N - 1) % RR_N])) gap += 70; /* room to land before a bird, and after it */
        rr.ahead += gap / RR_R;
        rr.thing_a[k] = rr.ahead, rr.on[k] = true, rr.bird[k] = bird, rr.passed[k] = false;
        lv_obj_set_style_image_recolor(rr.thing[k], lv_color_hex(bird ? 0x9FD3FF : 0xC8CDD6), 0);
        lv_obj_remove_flag(rr.thing[k], LV_OBJ_FLAG_HIDDEN);
        rr_show(k);
    }
}

static void rr_ground(void) /* the pebbles go by: the world turns, Bib stays */
{
    for (int i = 0; i < RR_DOTS; i++) rr_at(rr.dot[i], PI_F - (i * 2 * PI_F / RR_DOTS - fmodf(rr.a, 2 * PI_F / RR_DOTS)), RR_R + 9, 5);
}

static void rr_eyes(bool dazed) /* round, or squeezed shut when he hits */
{
    for (int i = 0; i < 2; i++) {
        lv_obj_set_size(rr.eye[i], 6, dazed ? 3 : 9);
        lv_obj_set_y(rr.eye[i], dazed ? 13 : 10);
    }
}

static void rr_new(void)
{
    rr.a = 0, rr.h = rr.v = 0, rr.speed = 150, rr.score = 0, rr.state = 0;
    rr.in = 0;
    rr.ahead = 1.4f; /* the first spike well ahead */
    for (int k = 0; k < RR_N; k++) rr.on[k] = false, lv_obj_add_flag(rr.thing[k], LV_OBJ_FLAG_HIDDEN);
    rr_spawn();
    rr_ground();
    rr_eyes(false);
    lv_obj_set_style_translate_x(rr.bib, 0, 0);
    rr_at(rr.bib, PI_F, RR_R - RR_BIB / 2.0f, RR_BIB);
    lv_label_set_text(rr.hint, th_label(tr(TX_JUMP)));
    rr_text();
}

static void rr_jump(void)
{
    if (rr.state == 2) {
        if (lv_tick_elaps(rr.over_at) > 600) rr_new();
        return;
    }
    if (rr.state == 0) rr.state = 1, lv_label_set_text(rr.hint, "");
    if (rr.h <= 0) rr.v = RR_JUMP, voice_say(VOICE_TICK);
}

static void rr_shake(void *o, int32_t v) { lv_obj_set_style_translate_x(o, v, 0); }

static void rr_over(void)
{
    rr.state = 2, rr.over_at = lv_tick_get();
    bool record = rr.score > scores.runner && scores.runner > 0;
    if (rr.score > scores.runner) scores.runner = (uint16_t)rr.score, scores_keep();
    if (record) bib_game(BIB_GAME_RECORD);
    else voice_say(VOICE_POKE);
    rr_eyes(true);
    int py = (int)(SCR / 2 + RR_R - RR_BIB / 2.0f - rr.h); /* bits fly off him */
    fx_burst(rr.scr, SCR / 2, py, 0xFFFFFF, 9, 62);
    fx_burst(rr.scr, SCR / 2, py, th->accent, 7, 44);
    lv_anim_t s; /* and he wobbles */
    lv_anim_init(&s);
    lv_anim_set_var(&s, rr.bib);
    lv_anim_set_exec_cb(&s, rr_shake);
    lv_anim_set_values(&s, -6, 6);
    lv_anim_set_duration(&s, 60);
    lv_anim_set_reverse_duration(&s, 60);
    lv_anim_set_repeat_count(&s, 3);
    lv_anim_start(&s);
    lv_label_set_text(rr.hint, th_label(tr(TX_BOOM)));
    rr_text();
}

static void rr_tick(lv_timer_t *t)
{
    (void)t;
    float dt = fminf(lv_tick_elaps(rr.last) / 1000.0f, 0.05f);
    rr.last = lv_tick_get();
    if (rr.in < 1) {
        rr.in = fminf(1, rr.in + dt / 0.45f);
        for (int k = 0; k < RR_N; k++)
            if (rr.on[k]) rr_show(k);
    }
    if (rr.state != 1 || shell_covered()) return;
    rr.a += rr.speed / RR_R * dt;
    if (rr.h > 0 || rr.v > 0) {
        rr.h += rr.v * dt, rr.v -= RR_FALL * dt;
        if (rr.h <= 0) rr.h = rr.v = 0;
    }
    for (int k = 0; k < RR_N; k++) {
        if (!rr.on[k]) continue;
        float d = (rr.thing_a[k] - rr.a) * RR_R; /* along the ground, px: > 0 ahead */
        bool near = fabsf(d) < (RR_BIB + RR_SPIKE) / 2.0f - 6;
        /* a spike gets him low, a bird high: he spans h .. h + RR_BIB, a bird RR_BIRD_H -/+ 7 */
        if (near && (rr.bird[k] ? rr.h + RR_BIB - 4 > RR_BIRD_H - 7 : rr.h < RR_SPIKE - 6)) { rr_over(); return; }
        if (d < -RR_BIB && !rr.passed[k]) { /* cleared */
            rr.passed[k] = true;
            rr.score++, rr.speed = fminf(150 + rr.score * 7.0f, 330);
            rr_text();
        }
        if (d < -RR_GONE * RR_R) rr.on[k] = false, lv_obj_add_flag(rr.thing[k], LV_OBJ_FLAG_HIDDEN);
        else rr_show(k);
    }
    rr_spawn();
    rr_ground();
    rr_at(rr.bib, PI_F, RR_R - RR_BIB / 2.0f - rr.h, RR_BIB);
}

static void rr_tap(lv_event_t *e) { (void)e; if (!shell_on_handle()) rr_jump(); }

void runner_open(lv_obj_t *scr)
{
    rr.scr = scr;
    rr_masks_make();
    for (int i = 0; i < RR_DOTS; i++) {
        rr.dot[i] = th_box(scr, 0, 0, 5, 5, LV_RADIUS_CIRCLE, th->faint);
        lv_obj_remove_flag(rr.dot[i], LV_OBJ_FLAG_CLICKABLE);
    }
    for (int k = 0; k < RR_N; k++) {
        rr.thing[k] = lv_image_create(scr);
        lv_obj_set_style_image_recolor_opa(rr.thing[k], LV_OPA_COVER, 0);
        lv_obj_remove_flag(rr.thing[k], LV_OBJ_FLAG_CLICKABLE);
    }
    rr.bib = th_box(scr, 0, 0, RR_BIB, RR_BIB, LV_RADIUS_CIRCLE, 0xFFFFFF); /* a little Bib: white, two eyes */
    lv_obj_remove_flag(rr.bib, LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < 2; i++) rr.eye[i] = th_box(rr.bib, 7 + i * 10, 10, 6, 9, 3, 0x1C1C1C);
    rr.score_l = th_text_at(scr, th->title, th->text, "", -1, 150);
    rr.best_l = th_text_at(scr, th->tiny, th->dim, "", -1, 202);
    rr.hint = th_text_at(scr, th->small, th->dim, "", -1, 236);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, rr_tap, LV_EVENT_PRESSED, NULL);
    rr.last = lv_tick_get();
    rr_new();
    rr.t = lv_timer_create(rr_tick, 16, NULL);
}

void runner_close(void)
{
    if (rr.t) lv_timer_delete(rr.t), rr.t = NULL;
    rr.scr = NULL;
}

bool runner_button(int id)
{
    if (id != BIB_BTN_PWR) return false;
    rr_jump();
    return true;
}

const char *games_report(void)
{
    static char r[128];
    int turn = sea.scr ? sea_my_turn() : 0;
    snprintf(r, sizeof r, "rps=%d:%d:%d-%d sea=%d:%d/%d:%c:%d tower=%d:%d:%d:%d run=%d:%d:%d:%d", rps.mine, rps.theirs,
             rps.wins[rps.mode][0], rps.wins[rps.mode][1], turn, sea.hits_mine, sea.hits_theirs, sea.theirs_shown ? 'T' : 'M', sea.over,
             tw.level, tw.mw, scores.tower, tw.state, rr.score, scores.runner, rr.state, (int)rr.h);
    return r;
}

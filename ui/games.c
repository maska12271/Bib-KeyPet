/* More games: rock paper scissors and sea battle, with Pip or with the friend's Pip (friend.h carries the moves: a
   move is made only once the friend has taken the one before); the tower and the rim runner, for one. */
#include "games.h"
#include "friend.h"
#include "pip.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define SCR 466
#define PI_F 3.14159265f

/* ---------- with whom: Pip, or the friend's Pip (a chip each, under the board; only once there is a friend) ---------- */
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
    const char *names[2] = {"с пипом", friend_name()};
    for (int i = 0; i < 2; i++) {
        lv_obj_t *c = chips[i] = lv_obj_create(row);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(c, 12, 0);
        lv_obj_set_style_pad_ver(c, 6, 0);
        lv_obj_set_style_radius(c, th->radius, 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(TH_TERMINAL ? th->text : th->accent), 0);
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
        lv_obj_set_style_bg_opa(chips[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(chips[i], on ? 0 : 2, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(chips[i], 0), lv_color_hex(on ? th->bg : th->dim), 0);
    }
}

/* the status of a game with the friend that is not being played: asked, gone, or how to ask */
static void duo_waiting(char *s, size_t n, int kind)
{
    int state = friend_game_kind() == kind ? friend_game() : FRIEND_GAME_NONE;
    if (state == FRIEND_GAME_INVITING) snprintf(s, n, "ждём %s…", friend_name());
    else if (state == FRIEND_GAME_GONE) snprintf(s, n, "%s %s", friend_name(), friend_game_why());
    else snprintf(s, n, "нажми: позвать");
}

static void duo_leave(int kind) /* leaving the app: the game with the friend ends (another kind is not ours) */
{
    if (friend_game_kind() == kind) friend_game_leave();
}

/* ================= rock paper scissors ================= */
enum { R_NONE, R_ROCK, R_SCISSORS, R_PAPER };
static const char *const rps_word[4] = {"", "камень", "ножницы", "бумага"};
static bool rps_beats(int a, int b) { return (a == R_ROCK && b == R_SCISSORS) || (a == R_SCISSORS && b == R_PAPER) || (a == R_PAPER && b == R_ROCK); }

#define RPS_BIG 104
#define RPS_BTN 98

static struct {
    lv_obj_t *scr, *status, *score, *big[2], *names[2], *btn[3], *chips[2];
    lv_timer_t *poll, *reveal;
    int mode;                   /* 0 Pip, 1 the friend */
    int mine, theirs;           /* the picks shown, R_NONE: not yet */
    int my_n, their_n, shown_n; /* the friend: my picks made, his taken, rounds shown */
    int their_last;
    int wins[2][2];             /* per mode: mine, theirs */
    int round, said;            /* friend_game_round() seen, the state last drawn */
    bool waiting;               /* Pip is thinking */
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
        lv_obj_center(th_text(box, th->title ? th->title : th->body, th->dim, kind == -2 ? "…" : "?"));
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
    hand(rps.big[0], 0, rps.mine ? rps.mine : -1, RPS_BIG, th->text);
    int shown = rps.theirs ? rps.theirs : rps.waiting || (duo && on && rps.my_n > rps.their_n) ? -2 : -1;
    hand(rps.big[1], 1, shown, RPS_BIG, TH_TERMINAL ? th->dim : th->accent);
    lv_label_set_text(rps.names[1], th_label(duo ? friend_name() : "пип"));
    if (duo && !on) duo_waiting(s, sizeof s, FRIEND_KIND_RPS);
    else if (rps.result && !rps.waiting && (!duo || rps.shown_n == rps.my_n)) snprintf(s, sizeof s, "%s", rps.result);
    else if (rps.waiting) snprintf(s, sizeof s, "раз, два, три…");
    else if (duo && rps.my_n > rps.their_n) snprintf(s, sizeof s, "ждём %s", friend_name());
    else if (duo && rps.their_n > rps.my_n) snprintf(s, sizeof s, "%s: готово", friend_name());
    else snprintf(s, sizeof s, "выбери");
    lv_label_set_text(rps.status, th_label(s));
    snprintf(s, sizeof s, "%d : %d", rps.wins[rps.mode][0], rps.wins[rps.mode][1]);
    lv_label_set_text(rps.score, s);
    who_paint(rps.chips, rps.mode);
}

static void rps_reveal(void)
{
    rps.waiting = false;
    int me = rps.mine, him = rps.theirs;
    bool won = rps_beats(me, him), lost = rps_beats(him, me);
    rps.wins[rps.mode][0] += won, rps.wins[rps.mode][1] += lost;
    rps.result = won ? "ты выиграл" : lost ? (rps.mode ? "проигрыш" : "пип выиграл") : "ничья";
    if (rps.mode) {
        rps.shown_n = rps.my_n;
        if (won || lost) pip_react(won ? PIP_HAPPY : PIP_SAD, 2.0f, won ? "won" : "lost");
        else voice_say(VOICE_TICK);
    } else if (won || lost) pip_game(won ? PIP_GAME_LOST : PIP_GAME_WON); /* his side of it */
    else voice_say(VOICE_HM);
    rps_paint();
}

static void rps_pip(lv_timer_t *t)
{
    (void)t;
    rps.reveal = NULL;
    rps.theirs = (int)lv_rand(R_ROCK, R_PAPER);
    rps_reveal();
}

static void rps_new(void) /* a fresh game with the friend */
{
    rps.mine = rps.theirs = rps.my_n = rps.their_n = rps.shown_n = 0;
    rps.result = NULL, rps.waiting = false;
}

static void rps_pick(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (rps.mode == 0) {
        if (rps.waiting) return;
        rps.mine = k, rps.theirs = R_NONE, rps.waiting = true;
        rps.reveal = lv_timer_create(rps_pip, 700, NULL);
        lv_timer_set_repeat_count(rps.reveal, 1);
        voice_say(VOICE_TICK);
        rps_paint();
        return;
    }
    if (!friend_game_on(FRIEND_KIND_RPS)) { friend_game_invite(FRIEND_KIND_RPS); rps_paint(); return; }
    /* a new round only once the last one is shown and he has taken my pick */
    if (rps.my_n > rps.their_n || rps.shown_n != rps.my_n || !friend_game_seen()) return;
    rps.my_n++, rps.mine = k, rps.theirs = R_NONE;
    friend_game_moved(k);
    voice_say(VOICE_TICK);
    if (rps.their_n == rps.my_n) rps.theirs = rps.their_last, rps_reveal(); /* he had picked already */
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
        if (rps.their_n == rps.my_n && rps.shown_n < rps.my_n) { rps.theirs = v; rps_reveal(); return; }
    }
    if (draw) rps_paint();
}

static void rps_mode(lv_event_t *e)
{
    int mode = (int)(intptr_t)lv_event_get_user_data(e);
    if (rps.reveal) lv_timer_delete(rps.reveal), rps.reveal = NULL;
    if (rps.mode == 1 && mode == 0) duo_leave(FRIEND_KIND_RPS);
    rps.mode = mode;
    rps.mine = rps.theirs = 0, rps.result = NULL, rps.waiting = false;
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
        rps.names[i] = th_text(scr, th->tiny, th->dim, i ? "пип" : "ты");
        lv_obj_set_width(rps.names[i], RPS_BIG + 20);
        lv_label_set_long_mode(rps.names[i], LV_LABEL_LONG_DOT);
        lv_obj_set_pos(rps.names[i], SCR / 2 + (i ? 12 : -32 - RPS_BIG), 194);
    }
    rps.score = th_text_at(scr, th->body, th->text, "", -1, 222);
    for (int k = 0; k < 3; k++) {
        lv_obj_t *b = rps.btn[k] = th_box(scr, SCR / 2 - 157 + k * 108, 268, RPS_BTN, RPS_BTN, th->radius ? 22 : 0, th->panel);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, rps_pick, LV_EVENT_CLICKED, (void *)(intptr_t)(k + 1));
        lv_obj_t *box = hand_box(b, (RPS_BTN - 54) / 2, 4, 54);
        hand(box, 2 + k, k + 1, 54, th->text);
        lv_obj_t *w = th_text(b, th->tiny, th->dim, rps_word[k + 1]);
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
enum { SH_NONE, SH_MISS, SH_HIT, SH_SUNK };
static const int sea_lens[3] = {3, 2, 2};

static struct {
    lv_obj_t *scr, *status, *view, *cell[25], *dot[25], *chips[2];
    lv_timer_t *poll, *pip_t;
    int mode;
    int8_t fleet[25], pip_fleet[25]; /* ship number + 1, 0 water: mine, and Pip's */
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

static int sea_pip_aim(void) /* next to a ship he has hit; else anywhere a ship may still be */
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
    if (sea.mode == 0) return sea.my_n == sea.their_n && !sea.pip_t;
    return friend_game_on(FRIEND_KIND_SEA) && (sea.my_n + sea.their_n) % 2 == friend_game_side() && friend_game_seen();
}

static void sea_paint(void)
{
    bool theirs = sea.theirs_shown;
    for (int c = 0; c < 25; c++) {
        int mark = theirs ? sea.on_them[c] : sea.on_me[c];
        uint32_t col = th->panel;
        if (mark == SH_HIT) col = TH_TERMINAL ? th->text : th->accent;
        else if (mark == SH_SUNK) col = TH_TERMINAL ? th->dim : 0x8A3A1E;
        else if (!theirs && sea.fleet[c]) col = 0x58585E;
        if (mark == SH_MISS) col = th->bg;
        lv_obj_set_style_bg_color(sea.cell[c], lv_color_hex(col), 0);
        bool last = c == (theirs ? sea.last_mine : sea.last_theirs);
        lv_obj_set_style_border_width(sea.cell[c], last || mark == SH_MISS ? 2 : 0, 0);
        lv_obj_set_style_border_color(sea.cell[c], lv_color_hex(last ? th->text : th->faint), 0);
        lv_obj_set_flag(sea.dot[c], LV_OBJ_FLAG_HIDDEN, mark != SH_MISS);
    }
    char s[64];
    bool duo = sea.mode == 1, on = duo && friend_game_on(FRIEND_KIND_SEA);
    const char *them = duo ? friend_name() : "пип";
    if (duo && !on && sea.over < 0) duo_waiting(s, sizeof s, FRIEND_KIND_SEA);
    else if (sea.over >= 0)
        snprintf(s, sizeof s, "%s   %d:%d", sea.over == 0 ? "ты победил" : duo ? "проигрыш" : "пип победил", sea.wins[sea.mode][0], sea.wins[sea.mode][1]);
    else if (sea.flash && lv_tick_get() < sea.hold_until) snprintf(s, sizeof s, "%s", sea.flash);
    else if (sea.pending >= 0) snprintf(s, sizeof s, "…");
    else if (sea_my_turn()) snprintf(s, sizeof s, "твой выстрел");
    else snprintf(s, sizeof s, duo ? "стреляет %s" : "пип целится", them);
    lv_label_set_text(sea.status, th_label(s));
    lv_label_set_text(sea.view, th_label(theirs ? "их поле" : "твоё поле"));
    who_paint(sea.chips, sea.mode);
}

static void sea_new(void)
{
    sea_place(sea.fleet);
    if (sea.mode == 0) sea_place(sea.pip_fleet);
    memset(sea.on_me, 0, sizeof sea.on_me), memset(sea.on_them, 0, sizeof sea.on_them);
    sea.my_n = sea.their_n = sea.hits_mine = sea.hits_theirs = 0;
    sea.pending = sea.over = sea.last_mine = sea.last_theirs = -1;
    sea.flash = NULL, sea.hold_until = 0, sea.theirs_shown = true;
    if (sea.pip_t) lv_timer_delete(sea.pip_t), sea.pip_t = NULL;
}

static const char *sea_said(int r) { return r == SH_MISS ? "мимо" : r == SH_HIT ? "ранил!" : "потопил!"; }

static void sea_hold(const char *what, bool theirs, uint32_t ms)
{
    sea.flash = what, sea.theirs_shown = theirs, sea.hold_until = lv_tick_get() + ms;
}

static void sea_end(int who)
{
    sea.over = who;
    sea.wins[sea.mode][who]++;
    if (sea.mode) pip_react(who ? PIP_SAD : PIP_HAPPY, 2.5f, who ? "lost" : "won");
    else pip_game(who ? PIP_GAME_WON : PIP_GAME_LOST);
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
    if (sea.hits_theirs == SEA_FLEET) sea_end(1);
}

static void sea_pip(lv_timer_t *t)
{
    (void)t;
    sea.pip_t = NULL;
    if (sea.over < 0) sea_hit_me(sea_pip_aim());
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
    } else if (sea.over < 0 && !sea.pip_t && sea.their_n < sea.my_n && lv_tick_get() >= sea.hold_until) {
        sea.pip_t = lv_timer_create(sea_pip, 700, NULL); /* his turn, after a look at mine */
        lv_timer_set_repeat_count(sea.pip_t, 1);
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
    else sea_answered(sea_shoot(sea.pip_fleet, sea.on_them, c));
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
    sea.mode = friend_game_on(FRIEND_KIND_SEA) ? 1 : 0;
    sea.round = friend_game_round(), sea.said = -1;
    sea_new();
    sea.status = th_text_at(scr, th->small, th->dim, "", -1, 40);
    sea.view = th_text_at(scr, th->tiny, th_mute(), "", -1, 78);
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
    if (sea.pip_t) lv_timer_delete(sea.pip_t), sea.pip_t = NULL;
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
    int level, best, state; /* state 0 playing, 1 over */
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
    snprintf(s, sizeof s, "лучший %d", tw.best);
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
    lv_label_set_text(tw.hint, th_label("нажми, когда блок\nнад башней"));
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
        bool record = tw.level > tw.best && tw.best > 0;
        if (tw.level > tw.best) tw.best = tw.level;
        if (record) pip_game(PIP_GAME_RECORD);
        else voice_say(VOICE_SAD);
        lv_label_set_text(tw.hint, th_label("упала! нажми — заново"));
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
    if (perfect) lv_label_set_text(tw.hint, th_label("идеально!"));
    tw_layout();
    tw_text();
}

static void tw_tick(lv_timer_t *t)
{
    (void)t;
    float dt = fminf(lv_tick_elaps(tw.last) / 1000.0f, 0.05f);
    tw.last = lv_tick_get();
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

static void tw_tap(lv_event_t *e) { (void)e; tw_drop(); }

void tower_open(lv_obj_t *scr)
{
    tw.scr = scr;
    for (int i = 0; i < TW_N; i++) tw.blk[i] = th_box(scr, 0, 0, 10, TW_H - 2, th->radius ? 4 : 0, th->accent);
    tw.moving = th_box(scr, 0, 0, 10, TW_H - 2, th->radius ? 4 : 0, th->accent);
    tw.piece = th_box(scr, 0, 0, 10, TW_H - 2, th->radius ? 4 : 0, th->accent);
    for (int i = 0; i < TW_N; i++) lv_obj_remove_flag(tw.blk[i], LV_OBJ_FLAG_CLICKABLE);
    tw.score = th_text_at(scr, th->title ? th->title : th->body, th->text, "", -1, 34);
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
    if (id != PIP_BTN_PWR) return false;
    tw_drop();
    return true;
}

/* ================= rim runner: Pip runs round the edge of the screen; tap to jump the stones ================= */
#define RR_R 214   /* the ground: px from the middle to Pip's feet */
#define RR_PIP 30
#define RR_ROCK 20
#define RR_N 8
#define RR_JUMP 560.0f
#define RR_FALL 1900.0f

static struct {
    lv_obj_t *scr, *pip, *score_l, *best_l, *hint, *rock[RR_N];
    lv_timer_t *t;
    float a, h, v, speed, ahead; /* Pip's angle (clockwise from the top), how high he is and going up, px/s round */
    float rock_a[RR_N];
    bool rock_on[RR_N];
    int score, best, state;      /* state 0 ready, 1 running, 2 over */
    uint32_t last, over_at;
} rr;

static void rr_at(lv_obj_t *o, float a, float r, int size)
{
    lv_obj_set_pos(o, (int32_t)lroundf(SCR / 2 + r * sinf(a) - size / 2.0f), (int32_t)lroundf(SCR / 2 - r * cosf(a) - size / 2.0f));
}

static void rr_text(void)
{
    char s[32];
    snprintf(s, sizeof s, "%d", rr.score);
    lv_label_set_text(rr.score_l, s);
    snprintf(s, sizeof s, "лучший %d", rr.best);
    lv_label_set_text(rr.best_l, th_label(s));
}

static void rr_spawn(void) /* stones ahead, most of the way round */
{
    while (rr.ahead < rr.a + 4.2f) {
        int k = 0;
        while (k < RR_N && rr.rock_on[k]) k++;
        if (k == RR_N) return;
        rr.ahead += (lv_rand(170, 290) + rr.speed * 0.3f) / RR_R;
        rr.rock_a[k] = rr.ahead, rr.rock_on[k] = true;
        rr_at(rr.rock[k], rr.ahead, RR_R - RR_ROCK / 2.0f, RR_ROCK);
        lv_obj_remove_flag(rr.rock[k], LV_OBJ_FLAG_HIDDEN);
    }
}

static void rr_new(void)
{
    rr.a = 0, rr.h = rr.v = 0, rr.speed = 150, rr.score = 0, rr.state = 0;
    rr.ahead = 1.2f; /* the first stone well ahead */
    for (int k = 0; k < RR_N; k++) rr.rock_on[k] = false, lv_obj_add_flag(rr.rock[k], LV_OBJ_FLAG_HIDDEN);
    rr_spawn();
    rr_at(rr.pip, rr.a, RR_R - RR_PIP / 2.0f, RR_PIP);
    lv_label_set_text(rr.hint, th_label("нажми — прыжок"));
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

static void rr_tick(lv_timer_t *t)
{
    (void)t;
    float dt = fminf(lv_tick_elaps(rr.last) / 1000.0f, 0.05f);
    rr.last = lv_tick_get();
    if (rr.state != 1) return;
    rr.a += rr.speed / RR_R * dt;
    if (rr.h > 0 || rr.v > 0) {
        rr.h += rr.v * dt, rr.v -= RR_FALL * dt;
        if (rr.h <= 0) rr.h = rr.v = 0;
    }
    for (int k = 0; k < RR_N; k++) {
        if (!rr.rock_on[k]) continue;
        float d = (rr.rock_a[k] - rr.a) * RR_R; /* along the ground, px: > 0 ahead */
        if (d < -RR_PIP) { /* cleared */
            rr.rock_on[k] = false, lv_obj_add_flag(rr.rock[k], LV_OBJ_FLAG_HIDDEN);
            rr.score++, rr.speed = fminf(150 + rr.score * 7.0f, 330);
            rr_text();
        } else if (fabsf(d) < (RR_PIP + RR_ROCK) / 2.0f - 5 && rr.h < RR_ROCK - 3) { /* bump */
            rr.state = 2, rr.over_at = lv_tick_get();
            bool record = rr.score > rr.best && rr.best > 0;
            if (rr.score > rr.best) rr.best = rr.score;
            if (record) pip_game(PIP_GAME_RECORD);
            else voice_say(VOICE_POKE);
            lv_label_set_text(rr.hint, th_label("бум! нажми — заново"));
            rr_text();
            return;
        }
    }
    rr_spawn();
    rr_at(rr.pip, rr.a, RR_R - RR_PIP / 2.0f - rr.h, RR_PIP);
}

static void rr_tap(lv_event_t *e) { (void)e; rr_jump(); }

void runner_open(lv_obj_t *scr)
{
    rr.scr = scr;
    for (int k = 0; k < RR_N; k++) {
        rr.rock[k] = th_box(scr, 0, 0, RR_ROCK, RR_ROCK, LV_RADIUS_CIRCLE, TH_TERMINAL ? th->dim : th->accent);
        lv_obj_remove_flag(rr.rock[k], LV_OBJ_FLAG_CLICKABLE);
    }
    rr.pip = th_box(scr, 0, 0, RR_PIP, RR_PIP, LV_RADIUS_CIRCLE, 0xFFFFFF); /* a little Pip: white, two eyes */
    lv_obj_remove_flag(rr.pip, LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < 2; i++) th_box(rr.pip, 7 + i * 10, 10, 6, 9, 3, 0x1C1C1C);
    rr.score_l = th_text_at(scr, th->title ? th->title : th->body, th->text, "", -1, 176);
    rr.best_l = th_text_at(scr, th->tiny, th->dim, "", -1, 228);
    rr.hint = th_text_at(scr, th->small, th->dim, "", -1, 262);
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
    if (id != PIP_BTN_PWR) return false;
    rr_jump();
    return true;
}

const char *games_report(void)
{
    static char r[128];
    int turn = sea.scr ? sea_my_turn() : 0;
    snprintf(r, sizeof r, "rps=%d:%d:%d-%d sea=%d:%d/%d:%c:%d tower=%d:%d:%d:%d run=%d:%d:%d:%d", rps.mine, rps.theirs,
             rps.wins[rps.mode][0], rps.wins[rps.mode][1], turn, sea.hits_mine, sea.hits_theirs, sea.theirs_shown ? 'T' : 'M', sea.over,
             tw.level, tw.mw, tw.best, tw.state, rr.score, rr.best, rr.state, (int)rr.h);
    return r;
}

/* Boba and Biba: see friend.h for the marker. Here: how near the friend is, what Bib makes of it, the feelings sent
   and got, being introduced, and the app (named after the friend) to pick a feeling. */
#include "friend.h"
#include "doodle.h"
#include "pet.h"
#include "phone.h"
#include "bib.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define MAGIC 'p'
#define KEY_MAGIC 'k'
#define CAND_WAIT_MS 10000u       /* a Bib found whose key does not come (an older one): it can be introduced without */
#define KEY_PARTS (FRIEND_KEY / 16)
#define KEY_ALL ((1 << KEY_PARTS) - 1)
#define TICK_MS 250
#define WAIT_MS (60u * 60 * 1000) /* a feeling waits this long for the friend to come near */
#define MEET_MS 60000u            /* looking for a Bib to be introduced to */
#define SLOT 88                   /* the ring's portraits, px */
#define RING_R 172
#define BIG 140                   /* the feeling picked, in the middle */
#define BIG_Y 215
#define CHIP_Y 108                /* «забыть», between the top face and the middle one */
#define FAR_MS 150000u            /* the phone silent about its relay this long: it is not relaying */
#define FAR_BEAT_MS 15000u        /* a game carried by the phones: said again this often */
#define FAR_AGAIN_MS 60000u       /* a feeling not yet answered for: said again (the friend may have missed it) */
#define FAR_MOOD_MS 300000u       /* a new mood alone goes to a far friend at most this often */

static const int feelings[FRIEND_FEELINGS + 1] = { /* the mood of each; the words: TX_FEEL_LOVE... in a row */
    BIB_NEUTRAL, BIB_LOVE, BIB_LONELY, BIB_CONTENT, BIB_HAPPY, BIB_SAD, BIB_ANGRY, BIB_TIRED, BIB_SLEEPY};
static const char *word_of(int f) { return tr((tx_t)(TX_FEEL_LOVE + f - 1)); } /* 1..FRIEND_FEELINGS */

typedef struct { /* kept: who the friend is */
    uint8_t version, id[3];
    char name[20];
    uint8_t got_seq, sent_seq, pad[2]; /* the number of the last feeling got, and of the last one sent */
    int64_t last_seen;                 /* local seconds: when they were last together */
    uint8_t has_secret, secret[FRIEND_SECRET]; /* shared with the friend (the keys swapped at the introduction) */
} keep_t;
#define KEEP_BEFORE offsetof(keep_t, has_secret) /* what a friendship from before the secret kept */
_Static_assert(KEEP_BEFORE == 40, "friendships kept by older firmware must still be read");

char friend_label[24]; /* "" until introduced: the app is «Friend» then */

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
    uint8_t aired[FRIEND_AIR];
    int aired_n;
    uint32_t aired_at;
    void (*changed)(void);
    void (*save)(const void *, size_t);
    /* the key exchange, while being introduced */
    bool (*keypair)(uint8_t *);
    bool (*agree)(const uint8_t *, uint8_t *);
    bool have_pub, secret_ok, ready_shown;
    uint8_t pub[FRIEND_KEY], their_id[3], their_pub[FRIEND_KEY], their_parts, secret[FRIEND_SECRET];
    uint32_t cand_at;
    /* far apart: the phones carry the markers */
    bool far_up, far_peer;
    uint32_t far_at, far_sent_at;
    uint8_t far_sent[FRIEND_MARKER]; /* [0] 0: nothing sent yet */
    void (*far_send)(const uint8_t *);
    /* the app */
    lv_obj_t *scr, *status, *word, *big, *ring, *hint, *btn;
    lv_draw_buf_t *pic[FRIEND_FEELINGS], *big_pic;
    int pick, view, big_mood; /* view: 1 introduce, 2 the feelings, 3 forget */
    lv_obj_t *toast;
    lv_timer_t *toast_timer;
} fr = {.pending = -1, .pick = 1, .big_mood = -1, .worried_t = -1000, .close_t = -1000, .touch_t = -1000};

static bool lit(void) { return bib_display_level() > 0; }
static bool heard_now(void) { return fr.heard && lv_tick_get() - fr.heard_at < (lit() ? 8000u : 50000u); } /* by radio */
static bool far_up(void) { return fr.far_up && lv_tick_get() - fr.far_at < FAR_MS; }
static bool far_online(void) { return far_up() && fr.far_peer; }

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
    snprintf(friend_label, sizeof friend_label, "%s", fr.paired ? fr.k.name : "");
    shell_names_changed();
}

/* ---------- the toast: «Боба: люблю» over whatever is on screen ---------- */
#define OFF_FOOT 200 /* px down: off the glass */
static void toast_end(lv_timer_t *t)
{
    (void)t;
    if (fr.toast) th_pop_out(fr.toast, th_exec_y, 0, OFF_FOOT);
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
        th_move(l, th_exec_y, OFF_FOOT, 0, 220);
    } else lv_timer_reset(fr.toast_timer);
    lv_label_set_text(fr.toast, text);
    lv_obj_align(fr.toast, LV_ALIGN_BOTTOM_MID, 0, -58);
}

/* ---------- what he makes of it ---------- */
static void greet(int ev)
{
    int r = pet_event(bib_pet(), ev);
    if (r >= 0) bib_react(r, 3.0f, ev == PET_FRIEND_HI_LONG ? "reunion" : "friend");
}

static void show_feeling(int f)
{
    char t[64];
    bool dark = !lit();
    bib_wake();
    if (dark || !strcmp(shell_where(), "menu")) shell_home(); /* nobody was looking, or just the menu: to Bib */
    if (!((pet_t *)bib_pet())->asleep) bib_react(feelings[f], 8.0f, "feeling");
    snprintf(t, sizeof t, "%s: %s", fr.k.name, word_of(f));
    toast(t);
}

static void arrived(int f) /* a feeling from the friend */
{
    fr.got = f;
    pet_feeling(bib_pet(), feelings[f]);
    if (apps_night_now() || phone_privacy() == PHONE_PRIV_OFF) fr.pending_feeling = f; /* hushed: shown when he is looked at */
    else show_feeling(f);
}

static void paint(void);
static void build(int view);
static bool cand_ready(void);

/* ---------- games with the friend (the boards are the apps': noughts and crosses, rock paper scissors, sea battle) ----
   While inviting or playing, the marker is a game one instead: [0] 'g' [1..3] id
     [4] phase (high 4 bits), the game's number   [5] how many moves I have made (mod 16), my answer to their newest
     [6] which game (high 4 bits), the count of theirs that answer is for   [7] my newest move (a cell, a pick...)
   Said over and over, so a lost packet costs nothing. Moves are counted one at a time: a move is only made once the
   other has taken the one before (friend_game_seen), or the count would skip and the move be lost. */
#define GAME_MAGIC 'g'
enum { GP_INVITE = 1, GP_PLAY, GP_OFF }; /* OFF: said no, or left; kept up for a few seconds */
#define GAME_ASK_MS 60000u  /* an invitation waits this long */
#define GAME_LOST_MS 45000u /* the other one unheard this long: it is gone */
#define GAME_FAR_MS 100000u /* the same when the phones carry it (it is said every FAR_BEAT_MS) */

static const char *const game_app[FRIEND_KINDS] = {"xo", "rps", "sea"};

static struct {
    int state, kind;
    uint8_t num, side, mine, value, theirs; /* my moves' count and newest move; their count */
    uint8_t ack, reply;                     /* the count of theirs I have taken, my answer to it */
    uint8_t their_ack, their_reply;         /* the same, of mine, as they said last */
    int move;                               /* their move not yet taken, -1 */
    int round;                             /* counts the games begun: the board starts afresh */
    uint8_t done;                          /* the invitation already answered or ended: not asked again */
    uint8_t off_num;
    bool off;
    uint32_t since, heard, off_at;
    bool far; /* the other one was last heard through the phones */
    tx_t why;
    lv_obj_t *card;
} game = {.move = -1};

static void card_close(void)
{
    if (game.card) th_pop_out(game.card, th_exec_y, 0, 360);
    game.card = NULL;
}

static void game_off(uint8_t num) /* tell the other one: no, or I have left */
{
    game.off = true, game.off_num = num, game.off_at = lv_tick_get(), game.done = num;
}

static void game_begin(uint8_t num, int side)
{
    card_close();
    game.state = FRIEND_GAME_PLAYING, game.num = num, game.side = (uint8_t)side;
    game.mine = game.value = game.theirs = game.ack = game.reply = game.their_ack = game.their_reply = 0;
    game.move = -1, game.off = false;
    game.heard = lv_tick_get();
    game.round++;
}

static void game_gone(tx_t why)
{
    card_close();
    game.state = FRIEND_GAME_GONE, game.why = why, game.done = game.num;
}

void friend_game_invite(int kind)
{
    if (!fr.paired || friend_off() || (game.state == FRIEND_GAME_INVITING && game.kind == kind)) return;
    card_close();
    game.kind = kind;
    game.num = (uint8_t)(game.num % 15 + 1);
    if (game.num == game.done) game.num = (uint8_t)(game.num % 15 + 1);
    game.state = FRIEND_GAME_INVITING, game.since = lv_tick_get(), game.off = false;
}

void friend_game_answer(bool yes)
{
    if (game.state != FRIEND_GAME_ASKED) return;
    if (!yes) {
        card_close();
        game_off(game.num);
        game.state = FRIEND_GAME_NONE;
        return;
    }
    game_begin(game.num, 1);
    if (strcmp(shell_where(), game_app[game.kind])) shell_open(game_app[game.kind]); /* open already: it takes it */
}

void friend_game_leave(void)
{
    if (game.state == FRIEND_GAME_INVITING || game.state == FRIEND_GAME_PLAYING) game_off(game.num);
    card_close();
    game.state = FRIEND_GAME_NONE;
}

int friend_game(void) { return game.state; }
int friend_game_side(void) { return game.side; }
int friend_game_kind(void) { return game.kind; }
bool friend_game_on(int kind) { return game.state == FRIEND_GAME_PLAYING && game.kind == kind; }
bool friend_game_seen(void) { return game.their_ack == game.mine; }
int friend_game_answer_for_me(void) { return game.mine && game.their_ack == game.mine ? game.their_reply : -1; }
void friend_game_reply(int r) { game.reply = (uint8_t)(r & 15); }
int friend_game_round(void) { return game.round; }
const char *friend_game_why(void) { return game.state == FRIEND_GAME_GONE ? tr(game.why) : ""; }

void friend_game_moved(int value)
{
    if (game.state != FRIEND_GAME_PLAYING) return;
    game.mine = (uint8_t)((game.mine + 1) & 15), game.value = (uint8_t)value;
}

int friend_game_take(void) /* and say it was taken (with no answer yet: friend_game_reply gives one) */
{
    int m = game.move;
    if (m >= 0) game.ack = game.theirs, game.reply = 0;
    game.move = -1;
    return m;
}

bool friend_card_button(int id) /* the invitation takes the side buttons: top yes, bottom no */
{
    if (!game.card) return false;
    friend_game_answer(id == BIB_BTN_PWR);
    return true;
}

static void card_answer(void *yes) { friend_game_answer(yes != NULL); }
static void card_tap(lv_event_t *e) /* the answer, after this event: it deletes the card */
{
    lv_async_call(card_answer, lv_obj_get_user_data(lv_event_get_current_target(e)));
}

static void card_show(void)
{
    card_close();
    bool dark = !lit();
    if (!apps_night_now() && phone_privacy() != PHONE_PRIV_OFF) { /* hushed: it waits on the screen, unlit */
        bib_wake();
        if (dark || !strcmp(shell_where(), "menu")) shell_home();
        if (!((pet_t *)bib_pet())->asleep) bib_react(BIB_CURIOUS, 3.0f, "invited");
        voice_say(VOICE_HM);
    }
    lv_obj_t *c = game.card = th_box(lv_layer_top(), 63, 108, 340, 250, 32, th->panel);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE); /* nothing under it is touched through it */
    lv_obj_t *l = th_text(c, th->body, th->text, fr.k.name);
    lv_obj_set_width(l, 300), lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(th->body));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 24);
    lv_obj_align(th_text(c, th->small, th->dim, tr((tx_t)(TX_WANTS_XO + game.kind))), LV_ALIGN_TOP_MID, 0, 72);
    for (int yes = 0; yes < 2; yes++) {
        lv_obj_t *b = th_button(c, tr(yes ? TX_YES : TX_NO), yes, card_tap);
        lv_obj_set_user_data(b, yes ? &game : NULL);
        lv_obj_set_size(b, 130, 64);
        lv_obj_align(b, LV_ALIGN_TOP_MID, yes ? 74 : -74, 154);
    }
    th_move(c, th_exec_y, 360, 0, 220); /* up from the foot, and back there */
}

static void game_theirs(uint8_t count, uint8_t value)
{
    if (count == ((game.theirs + 1) & 15)) game.theirs = count, game.move = value;
}

static void game_heard(const uint8_t *p)
{
    int phase = p[0] >> 4, kind = p[2] >> 4;
    uint8_t num = p[0] & 15, count = p[1] >> 4, value = p[3];
    uint32_t now = lv_tick_get();
    if (kind >= FRIEND_KINDS) return; /* a game from a newer Bib */
    if (phase == GP_PLAY || phase == GP_OFF) game.their_reply = p[1] & 15, game.their_ack = p[2] & 15;
    if (phase == GP_INVITE) {
        if (num == game.done) return;
        if (game.state == FRIEND_GAME_INVITING) { /* both asked at once: one of the two takes the other's */
            if (memcmp(fr.self, fr.k.id, 3) > 0) {
                game.kind = kind, game_begin(num, 1);
                if (strcmp(shell_where(), game_app[kind])) shell_open(game_app[kind]);
            }
            return;
        }
        if (game.state == FRIEND_GAME_PLAYING && num == game.num) return;
        game.heard = now;
        if (game.state == FRIEND_GAME_ASKED && num == game.num) return;
        game.state = FRIEND_GAME_ASKED, game.num = num, game.kind = kind;
        card_show();
    } else if (phase == GP_PLAY) {
        if (num != game.num) return;
        if (game.state == FRIEND_GAME_INVITING) game_begin(num, 0);
        if (game.state == FRIEND_GAME_PLAYING) game.heard = now, game_theirs(count, value);
    } else if (phase == GP_OFF && num == game.num) {
        if (game.state == FRIEND_GAME_PLAYING) game_theirs(count, value), game_gone(TX_LEFT_GAME);
        else if (game.state == FRIEND_GAME_INVITING) game_gone(TX_DECLINED);
        else if (game.state == FRIEND_GAME_ASKED) card_close(), game.state = FRIEND_GAME_NONE, game.done = num;
    }
}

static bool game_marker(uint8_t *o) /* fills [4..7]; false: the ordinary marker */
{
    int phase = game.state == FRIEND_GAME_INVITING ? GP_INVITE : game.state == FRIEND_GAME_PLAYING ? GP_PLAY : game.off ? GP_OFF : 0;
    if (!phase) return false;
    o[0] = GAME_MAGIC;
    o[4] = (uint8_t)(phase << 4 | (phase == GP_OFF ? game.off_num : game.num));
    o[5] = (uint8_t)(game.mine << 4 | game.reply);
    o[6] = (uint8_t)(game.kind << 4 | game.ack);
    o[7] = game.value;
    return true;
}

static void game_tick(uint32_t now)
{
    if (game.off && now - game.off_at > 5000) game.off = false;
    if (!bib_feature_on(BIB_F_FRIEND) && game.state != FRIEND_GAME_NONE) friend_game_leave();
    if (game.state == FRIEND_GAME_INVITING && now - game.since > GAME_ASK_MS) game_off(game.num), game_gone(TX_NOT_ANSWERING);
    if (game.state == FRIEND_GAME_ASKED && now - game.heard > (game.far ? GAME_LOST_MS : 25000)) card_close(), game.state = FRIEND_GAME_NONE;
    if (game.state == FRIEND_GAME_PLAYING && now - game.heard > (game.far ? GAME_FAR_MS : GAME_LOST_MS))
        game_off(game.num), game_gone(game.far ? TX_WENT_OFFLINE : TX_TOO_FAR);
}

static void said(const uint8_t *m);

static void key_heard(const uint8_t *m) /* part of the key of a Bib looking to be introduced, as near as one must be */
{
    int part = m[4];
    if (part >= KEY_PARTS) return;
    if (memcmp(m + 1, fr.their_id, 3)) {
        if (fr.cand_ok && memcmp(m + 1, fr.cand, 3)) return; /* not the one found */
        memcpy(fr.their_id, m + 1, 3), fr.their_parts = 0, fr.secret_ok = false;
    }
    uint8_t *to = fr.their_pub + 16 * part;
    if (fr.their_parts & 1 << part && memcmp(to, m + 5, 16)) fr.their_parts = 0, fr.secret_ok = false; /* a new key */
    memcpy(to, m + 5, 16);
    fr.their_parts |= (uint8_t)(1 << part);
}

static void key_tick(void) /* the UI task: the sums, and the secret kept once they are friends */
{
    if (!fr.meeting) return;
    if (!fr.have_pub) fr.have_pub = fr.keypair && fr.keypair(fr.pub);
    if (fr.have_pub && fr.their_parts == KEY_ALL && !fr.secret_ok && fr.agree) {
        fr.secret_ok = fr.agree(fr.their_pub, fr.secret);
        if (!fr.secret_ok) fr.their_parts = 0;
    }
    if (fr.secret_ok && fr.paired && !memcmp(fr.their_id, fr.k.id, 3) &&
        (!fr.k.has_secret || memcmp(fr.k.secret, fr.secret, FRIEND_SECRET)))
        fr.k.has_secret = 1, memcpy(fr.k.secret, fr.secret, FRIEND_SECRET), keep();
}

/* the one found can be asked about: with its key in, so the two get a secret; an older Bib after a wait, without */
static bool cand_ready(void)
{
    return fr.cand_ok && ((fr.secret_ok && !memcmp(fr.their_id, fr.cand, 3)) || lv_tick_get() - fr.cand_at > CAND_WAIT_MS);
}

void friend_heard(const uint8_t *m, int len, int rssi, const char *name)
{
    if (len >= FRIEND_AIR && m[0] == KEY_MAGIC) {
        if (fr.meeting && rssi >= pet_tune.near_close && memcmp(m + 1, fr.self, 3) && bib_feature_on(BIB_F_FRIEND)) key_heard(m);
        return;
    }
    if (len < FRIEND_MARKER || (m[0] != MAGIC && m[0] != GAME_MAGIC) || !memcmp(m + 1, fr.self, 3) || !bib_feature_on(BIB_F_FRIEND))
        return;
    if (fr.meeting && m[0] == MAGIC && (m[5] & FRIEND_F_MEETING) && rssi >= pet_tune.near_close) { /* held near, looking too */
        bool same = fr.cand_ok && !memcmp(m + 1, fr.cand, 3);
        if (!fr.cand_ok || same || rssi > fr.cand_rssi + 6) {
            bool news = !same;
            memcpy(fr.cand, m + 1, 3), fr.cand_rssi = rssi, fr.cand_ok = true;
            if (news) fr.cand_at = lv_tick_get();
            cut(fr.cand_name, sizeof fr.cand_name, name && *name ? name : tr(TX_BIB));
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
    fr.heard = true, fr.heard_at = now;
    game.far = false;
    if (m[0] == MAGIC) fr.mood = m[4], fr.flags = m[5];
    said(m);
}

static void said(const uint8_t *m) /* what the friend's marker says, by radio or through the phones */
{
    uint32_t now = lv_tick_get();
    if (m[0] == GAME_MAGIC) { game_heard(m + 4); return; }
    game.done = game.state == FRIEND_GAME_NONE ? 0 : game.done; /* back to its ordinary self: a new invitation is new */
    int f = m[6] & 15, seq = m[6] >> 4;
    if (f && f <= FRIEND_FEELINGS && seq && seq != fr.k.got_seq) fr.k.got_seq = (uint8_t)seq, keep(), arrived(f);
    if (fr.out && (m[7] >> 4) == fr.k.sent_seq) { /* ours got there */
        fr.out = 0, fr.delivered = true, fr.done_at = now;
        if (fr.scr) paint();
    }
}

void friend_far_heard(const uint8_t *m)
{
    if ((m[0] != MAGIC && m[0] != GAME_MAGIC) || !bib_feature_on(BIB_F_FRIEND) || !fr.paired || memcmp(m + 1, fr.k.id, 3)) return;
    if (heard_now()) return; /* the radio has it newer */
    game.far = true;
    if (m[0] == MAGIC && (m[6] & 15) && m[6] >> 4 == fr.k.got_seq && lv_tick_get() - fr.far_sent_at > 5000)
        fr.far_sent[0] = 0; /* a feeling we have, said again: our answer got lost, give it again */
    said(m);
}

void friend_far(bool up, bool peer)
{
    bool was = far_online();
    if (up && (!far_up() || (peer && !was))) fr.far_sent[0] = 0; /* just back, or the friend just came: say where we are */
    fr.far_up = up, fr.far_peer = up && peer, fr.far_at = lv_tick_get();
    if (was != far_online() && fr.scr) paint();
}

static void far_tick(uint32_t now) /* what a far friend should know: a feeling, the ack, a game; the mood now and then */
{
    uint8_t m[FRIEND_MARKER];
    if (!fr.far_send || !far_up() || !fr.paired || friend_marker(m) != FRIEND_MARKER) return;
    bool playing = m[0] == GAME_MAGIC;
    int from = playing ? 4 : 6;
    bool news = m[0] != fr.far_sent[0] || memcmp(m + from, fr.far_sent + from, (size_t)(FRIEND_MARKER - from));
    uint32_t since = now - fr.far_sent_at;
    bool due = playing ? since >= FAR_BEAT_MS
                       : (fr.out && since >= FAR_AGAIN_MS) || (m[4] != fr.far_sent[4] && since >= FAR_MOOD_MS);
    if (!news && !due) return;
    memcpy(fr.far_sent, m, sizeof m), fr.far_sent_at = now;
    fr.far_send(m);
}

int friend_marker(uint8_t o[FRIEND_MARKER])
{
    if (!bib_feature_on(BIB_F_FRIEND)) return 0;
    bib_info_t in;
    bib_get_info(&in);
    o[0] = MAGIC;
    memcpy(o + 1, fr.self, 3);
    if (game_marker(o)) return FRIEND_MARKER;
    o[4] = (uint8_t)in.mood_id;
    o[5] = (uint8_t)((in.petting ? FRIEND_F_PETTED : 0) | (fr.meeting ? FRIEND_F_MEETING : 0) | (lit() ? 0 : FRIEND_F_ASLEEP));
    o[6] = fr.out ? (uint8_t)(fr.k.sent_seq << 4 | fr.out) : 0;
    o[7] = (uint8_t)(fr.k.got_seq << 4);
    return FRIEND_MARKER;
}

int friend_air(uint8_t o[FRIEND_AIR])
{
    int turn = (int)(lv_tick_get() / 300 % (KEY_PARTS + 1)); /* being introduced: the marker, then each part of the key */
    if (!turn || !fr.meeting || !fr.have_pub || !bib_feature_on(BIB_F_FRIEND)) return friend_marker(o);
    o[0] = KEY_MAGIC;
    memcpy(o + 1, fr.self, 3);
    o[4] = (uint8_t)(turn - 1);
    memcpy(o + 5, fr.pub + 16 * (turn - 1), 16);
    return FRIEND_AIR;
}

const char *friend_code(void)
{
    static const char letters[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"; /* the phones' (docs/far.js) */
    static char c[17];
    c[0] = 0;
    if (!fr.paired || !fr.k.has_secret) return c;
    for (int i = 0; i < 16; i++) { /* 5 bits a letter, 80 bits in all */
        int bit = i * 5, two = fr.k.secret[bit / 8] << 8 | (bit / 8 + 1 < FRIEND_SECRET ? fr.k.secret[bit / 8 + 1] : 0);
        c[i] = letters[two >> (11 - bit % 8) & 31];
    }
    c[16] = 0;
    return c;
}

void friend_listen(int *every, int *window)
{
    *every = *window = 0;
    if (!bib_feature_on(BIB_F_FRIEND) || (!fr.paired && !fr.meeting)) return;
    if (fr.meeting) *every = 400, *window = 300;               /* being introduced: all ears, for a minute at most */
    else if (game.state == FRIEND_GAME_INVITING || game.state == FRIEND_GAME_PLAYING || game.off) {
        if (far_online() && !heard_now()) *every = 2000, *window = 200; /* carried by the phones: only watch for it */
        else *every = 500, *window = 300;
    }
    else if (game.state == FRIEND_GAME_ASKED) *every = 1000, *window = 200;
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
    return mood == BIB_SAD || mood == BIB_HURT || mood == BIB_DESPONDENT || mood == BIB_LONELY || mood == BIB_GLOOMY ||
           mood == BIB_AFRAID || mood == BIB_SICK;
}

static void moved(int was, int near, uint32_t now)
{
    pet_t *p = bib_pet();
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
        if (r >= 0 && lit()) bib_react(r, 2.5f, "bye");
    }
    if (!lit() || p->asleep) return;
    if (near == PET_NEAR_CLOSE && was == PET_NEAR_ROOM && t - fr.close_t > 30) bib_react(BIB_SHY, 2.5f, "close"), fr.close_t = t;
    if (near == PET_NEAR_TOUCH && was < PET_NEAR_TOUCH && t - fr.touch_t > 20) bib_react(BIB_LOVE, 4.0f, "touching"), fr.touch_t = t;
}

static void behave(float dt, uint32_t now)
{
    pet_t *p = bib_pet();
    bool on = lit();
    float t = now / 1000.0f;
    if (on && !fr.was_lit) { /* the screen came on: what happened while it slept */
        if (fr.pending >= 0) greet(fr.pending), fr.pending = -1;
        if (fr.pending_feeling) show_feeling(fr.pending_feeling), fr.pending_feeling = 0;
    }
    fr.was_lit = on;
    if (!on || p->asleep) { fr.jealous = 0; return; }
    bib_info_t in;
    bib_get_info(&in);
    /* the friend is stroked and he is not: jealous, then indignant */
    if (fr.near >= PET_NEAR_ROOM && (fr.flags & FRIEND_F_PETTED) && !in.petting) {
        float was = fr.jealous;
        fr.jealous += dt;
        if (was < 0.6f && fr.jealous >= 0.6f) bib_react(BIB_SUSPICIOUS, 3.0f, "jealous");
        if (was < 5 && fr.jealous >= 5) bib_react(BIB_INDIGNANT, 3.0f, "jealous");
    } else fr.jealous = 0;
    /* the friend is down: he worries */
    if (fr.near >= PET_NEAR_CLOSE && fr.mood < BIB_MOOD_COUNT && sad(fr.mood) && t - fr.worried_t > 180)
        bib_react(BIB_DISMAYED, 2.5f, "worried"), fr.worried_t = t;
    /* somewhere about: now and then a look round */
    if (fr.near == PET_NEAR_FAR && !strcmp(shell_where(), "bib") && (fr.glance_t -= dt) <= 0) {
        float a = (float)lv_rand(0, 628) / 100.0f;
        bib_glance(SCR / 2 + 200 * cosf(a), SCR / 2 + 200 * sinf(a), 1.2f);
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
    if (bib_feature_on(BIB_F_FRIEND) && fr.paired && fr.heard && now - fr.heard_at < gone_s * 1000) near = zone(fr.rssi, fr.near);
    if (near != fr.near) {
        int was = fr.near;
        fr.near = near;
        moved(was, near, now);
        if (fr.scr) paint();
    }
    bib_friend(near);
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
    key_tick();
    if (fr.scr && fr.view == 1 && cand_ready() != fr.ready_shown) paint();
    game_tick(now);
    behave(TICK_MS / 1000.0f, now);
    far_tick(now);
    /* on the air: a feeling, a flag or the ack at once, a new mood at most once a second */
    uint8_t m[FRIEND_AIR] = {0};
    int n = friend_air(m);
    bool changed = n != fr.aired_n || memcmp(m, fr.aired, (size_t)n);
    bool urgent = n != fr.aired_n || memcmp(m + 5, fr.aired + 5, FRIEND_MARKER - 5) || m[0] != fr.aired[0] ||
                  (m[0] != MAGIC && m[4] != fr.aired[4]);
    if (changed && (urgent || now - fr.aired_at >= 1000)) {
        memcpy(fr.aired, m, sizeof fr.aired), fr.aired_n = n, fr.aired_at = now;
        if (fr.changed) fr.changed();
    }
}

/* ---------- the host ---------- */
void friend_self(const uint8_t id[3]) { memcpy(fr.self, id, 3); }
void friend_on_marker(void (*changed)(void)) { fr.changed = changed; }
void friend_on_save(void (*save)(const void *, size_t)) { fr.save = save; }
void friend_on_far(void (*send)(const uint8_t *)) { fr.far_send = send; }
void friend_on_crypto(bool (*keypair)(uint8_t *), bool (*agree)(const uint8_t *, uint8_t *)) { fr.keypair = keypair, fr.agree = agree; }

void friend_restore(const void *data, size_t size)
{
    const keep_t *k = data;
    if ((size != sizeof *k && size != KEEP_BEFORE) || k->version != 1) return;
    memset(&fr.k, 0, sizeof fr.k);
    memcpy(&fr.k, data, size);
    fr.k.name[sizeof fr.k.name - 1] = 0;
    fr.paired = true;
    named();
}

const char *friend_name(void) { return fr.paired ? fr.k.name : ""; }
const char *friend_off(void)
{
    return !phone_bt_on() ? tr(TX_BT_IS_OFF) : !bib_feature_on(BIB_F_FRIEND) ? tr(TX_FRIEND_FEATURE_OFF) : NULL;
}
bool friend_line(char *t, size_t size)
{
    if (!fr.paired) { snprintf(t, size, "%s", tr(TX_NOT_MET)); return false; }
    bool on = bib_feature_on(BIB_F_FRIEND), radio = on && phone_bt_on(), near = radio && fr.near, far = on && far_online();
    snprintf(t, size, "%s · %s", fr.k.name, tr(!on ? TX_ST_OFF : near ? TX_ST_NEAR : far ? TX_ST_ONLINE : radio ? TX_ST_NOT_NEAR : TX_ST_UNHEARD));
    return near || far;
}

void friend_forget(void)
{
    memset(&fr.k, 0, sizeof fr.k);
    fr.paired = fr.heard = fr.together = false, fr.out = 0, fr.near = PET_NEAR_NONE, fr.pending = -1, fr.pending_feeling = 0;
    fr.delivered = false, fr.got = fr.last_sent = 0, fr.far_sent[0] = 0;
    friend_game_leave();
    game.off = false, game.done = 0;
    bib_friend(PET_NEAR_NONE);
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
    bib_react(feelings[f], 2.0f, "sent");
    if (fr.scr) paint();
}

void friend_meet(bool on)
{
    if (on) fr.meet_at = lv_tick_get(), fr.cand_ok = false;
    if (on && !fr.meeting) fr.have_pub = fr.secret_ok = false, fr.their_parts = 0, memset(fr.their_id, 0, 3); /* fresh keys */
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
    if (fr.secret_ok && !memcmp(fr.their_id, fr.cand, 3)) fr.k.has_secret = 1, memcpy(fr.k.secret, fr.secret, FRIEND_SECRET);
    fr.k.last_seen = shell_local_time(); /* together now: no "long time no see" */
    fr.paired = true, fr.heard = fr.together = false;
    keep();
    named();
    fr.meet_at = lv_tick_get() - MEET_MS + 15000; /* still looking for 15 s, so the other one can say yes too */
    if (!show) return;
    char t[64];
    snprintf(t, sizeof t, tr(TX_IS_FRIEND_NOW), fr.k.name);
    toast(t);
    bib_react(BIB_LOVE, 3.0f, "friend");
}

void friend_pair(const uint8_t id[3], const char *name)
{
    memcpy(fr.cand, id, 3);
    cut(fr.cand_name, sizeof fr.cand_name, name && *name ? name : tr(TX_BIB));
    introduce(false);
    fr.meet_at = lv_tick_get() - MEET_MS; /* and not looking any more */
}

bool friend_meeting(void) { return fr.meeting; }

const char *friend_report(void)
{
    static char r[160];
    char name[sizeof fr.k.name];
    strcpy(name, fr.paired ? fr.k.name : "-");
    for (char *c = name; *c; c++)
        if (*c == ' ') *c = '_';
    snprintf(r, sizeof r, "friend=%s near=%d rssi=%d fsent=%d%c fgot=%d meeting=%d fview=%d game=%d far=%d fcode=%s", name, fr.near,
             fr.near ? (int)fr.rssi : 0, fr.out ? fr.out : fr.last_sent,
             fr.out ? '~' : fr.delivered ? '+' : '-', fr.got, fr.meeting, fr.scr ? fr.view : 0, game.state,
             far_online() ? 2 : far_up() ? 1 : 0, *friend_code() ? friend_code() : "-");
    return r;
}

/* ---------- the app ---------- */
static lv_draw_buf_t *portrait(int mood, int size)
{
    lv_color_format_t cf = lv_display_get_color_format(NULL) == LV_COLOR_FORMAT_RGB565_SWAPPED ? LV_COLOR_FORMAT_RGB565_SWAPPED
                                                                                               : LV_COLOR_FORMAT_RGB565;
    lv_draw_buf_t *b = lv_draw_buf_create(size, size, cf, 0);
    if (b) bib_portrait(mood, (uint16_t *)b->data, size);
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
    if (!bib_feature_on(BIB_F_FRIEND)) return; /* nothing would be heard: the screen says why */
    if (!fr.meeting) friend_meet(true);
    else if (cand_ready()) introduce(true), build(2);
    else friend_meet(false);
}
static void cancel_tap(lv_event_t *e)
{
    (void)e;
    build(2);
}

static void status_text(char *t, size_t size)
{
    if (!bib_feature_on(BIB_F_FRIEND)) snprintf(t, size, "%s", tr(TX_FEATURE_OFF));
    else if (fr.out) snprintf(t, size, "%s", tr(fr.near || far_online() ? TX_FLYING : TX_WAITS_TO_MEET));
    else if (fr.delivered) snprintf(t, size, "%s", tr(TX_DELIVERED));
    else snprintf(t, size, "%s", tr(fr.near >= PET_NEAR_ROOM ? TX_ST_NEAR : fr.near ? TX_SOMEWHERE_NEAR : far_online() ? TX_ST_ONLINE : TX_NOT_NEARBY));
}

static void paint(void)
{
    if (!fr.scr) return;
    char t[80];
    if (fr.view == 2) {
        if (fr.big_mood != feelings[fr.pick]) {
            lv_draw_buf_t *old = fr.big_pic;
            fr.big_pic = portrait(fr.big_mood = feelings[fr.pick], BIG);
            lv_image_set_src(fr.big, fr.big_pic);
            if (old) lv_draw_buf_destroy(old);
        }
        lv_label_set_text(fr.word, th_label(word_of(fr.pick)));
        float a = (fr.pick - 1) * 3.14159265f / 4;
        lv_obj_set_pos(fr.ring, (int)lroundf(SCR / 2 + RING_R * sinf(a)) - SLOT / 2 - 8, (int)lroundf(SCR / 2 - RING_R * cosf(a)) - SLOT / 2 - 8);
        status_text(t, sizeof t);
        lv_label_set_text(fr.status, th_label(t));
    } else if (fr.view == 1) {
        bool off = !bib_feature_on(BIB_F_FRIEND), ready = fr.ready_shown = !off && cand_ready();
        lv_obj_set_flag(fr.btn, LV_OBJ_FLAG_HIDDEN, off);
        const char *hint = off ? tr(TX_FRIEND_OFF_HINT)
                           : !fr.meeting ? tr(TX_MEET_HINT)
                           : !ready ? tr(TX_SEARCHING) : NULL;
        if (!hint) snprintf(t, sizeof t, tr(TX_IS_IT), fr.cand_name);
        lv_label_set_text(fr.hint, hint ? hint : t);
        lv_label_set_text(lv_obj_get_child(fr.btn, 0), th_label(tr(!fr.meeting ? TX_INTRODUCE : ready ? TX_YES : TX_CANCEL)));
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
            if (!fr.pic[i]) fr.pic[i] = portrait(feelings[i + 1], SLOT);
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
        lv_obj_center(th_text(chip, th->tiny ? th->tiny : th->small, th->dim, tr(TX_FORGET_CHIP)));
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
        fr.big_pic = portrait(view == 3 ? BIB_SAD : BIB_CURIOUS, BIG);
        fr.big = lv_image_create(scr);
        lv_image_set_src(fr.big, fr.big_pic);
        lv_obj_set_pos(fr.big, SCR / 2 - BIG / 2, 150 - BIG / 2);
        char t[64];
        snprintf(t, sizeof t, tr(TX_FORGET_Q), fr.k.name);
        lv_obj_t *title = th_text(scr, th->body, th->text, view == 3 ? t : tr(TX_FRIEND));
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 36);
        fr.hint = th_text(scr, th->small, th->dim, view == 3 ? tr(TX_FORGET_BOTH) : "");
        lv_obj_set_width(fr.hint, 330);
        lv_label_set_long_mode(fr.hint, LV_LABEL_LONG_WRAP);
        lv_obj_align(fr.hint, LV_ALIGN_TOP_MID, 0, 236);
        fr.btn = th_button(scr, tr(view == 3 ? TX_FORGET : TX_INTRODUCE), true, meet_tap);
        lv_obj_align(fr.btn, LV_ALIGN_TOP_MID, 0, view == 3 ? 304 : 326);
        if (view == 3) lv_obj_align(th_button(scr, tr(TX_CANCEL), false, cancel_tap), LV_ALIGN_TOP_MID, 0, 372);
    }
    paint();
}

void friend_open(lv_obj_t *scr)
{
    if (phone_missing(scr, NEED_BT, ICON_FRIEND, "friend")) return;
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
    if (id != BIB_BTN_PWR) return false; /* the bottom one: back */
    if (!fr.scr) return true; /* the notice is up */
    if (fr.view == 2) friend_send(fr.pick);
    else if (fr.view == 1) meet_tap(NULL);
    return true;
}

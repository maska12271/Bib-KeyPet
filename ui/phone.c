/* The phone's apps and overlays.
   The model is filled by the host through phone.h; commands go back through phone_on_command(). */
#include "phone.h"
#include "call_icons.h"
#include "doodle.h"
#include "friend.h"
#include "bib.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define MAX_NOTES 16
#define ROW_H 100 /* notification list: px between rows */
#define NOTE_H 80 /* and the height of one */
#define NOTE_W 412 /* its width: as wide as the glass allows round the middle row */
#define LIST_TOP 84 /* the list shows between the header and the footer */
#define LIST_BOTTOM 384

typedef struct {
    uint32_t uid;
    char app[24], title[48], text[480]; /* what ANCS sends at most */
    uint8_t hour, min;
    bool unread, secret; /* secret: a code, a password or a bank: only the app is kept */
} note_t;

static struct {
    int link;
    uint32_t code;
    note_t *notes; /* newest first; on the heap: long texts, and the board puts big blocks in PSRAM */
    int n;
    struct { bool on, talk, hushed; uint32_t uid, since; char name[48], kind[24]; } call; /* talk: answered on Bib, going on since */
    struct { bool has, playing; char title[64], artist[48]; int dur; float pos; uint32_t at; int shuffle, repeat; } tr;
    float vol, vol_phone; /* vol: shown; vol_phone: what the phone last said */
    void (*cb)(int cmd, uint32_t uid);
    /* overlays on the top layer */
    lv_obj_t *banner, *call_o, *pair_o, *call_time, *call_hush, *call_halo, *call_icon;
    lv_timer_t *banner_t, *call_t;
    uint32_t banner_uid, open_uid;
    void (*banner_cb)(void); /* the banner is Bib's own card: what opens it */
    uint32_t call_born; /* when the call screen came up */
    const char *app; /* the phone app on screen, NULL if none */
    int host;        /* HOST_*: a computer, for the remote */
    bool pair_host;  /* the pairing overlay is the computer's */
    void (*host_cb)(int what, int dx, int dy);
} ph = {.vol = 0.5f, .tr = {.shuffle = -1, .repeat = -1}};

static void send(int cmd, uint32_t uid)
{
    if (ph.cb) ph.cb(cmd, uid);
}

void phone_on_command(void (*cb)(int, uint32_t)) { ph.cb = cb; }

const char *phone_command_name(int cmd)
{
    static const char *const names[PHONE_CMD_COUNT] = {"note_dismiss", "call_answer", "call_decline", "play_pause", "next",
                                                       "prev", "vol_up", "vol_down", "shutter", "pair_ok", "pair_cancel",
                                                       "find_phone", "find_stop", "found", "list_done", "list_undone",
                                                       "seek", "shuffle", "repeat", "call_end", "call_phone", "call_mute"};
    return cmd >= 0 && cmd < PHONE_CMD_COUNT ? names[cmd] : "";
}

/* drop what the UI's fonts cannot draw (emoji, their joiners and variation selectors, rare symbols):
   a missing glyph would show as a gap or a box */
static void drawable_only(char *s)
{
    const lv_font_t *font = th->small;
    char *out = s;
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        uint32_t cp = *p;
        int n = cp < 0x80 ? 1 : cp >= 0xF0 ? 4 : cp >= 0xE0 ? 3 : cp >= 0xC0 ? 2 : 1;
        if (n > 1) {
            cp &= 0xFF >> (n + 1);
            for (int k = 1; k < n && p[k]; k++) cp = cp << 6 | (p[k] & 0x3F);
        }
        lv_font_glyph_dsc_t g;
        bool keep = cp == '\n' || (cp != 0x200D && !(cp >= 0xFE00 && cp <= 0xFE0F) && lv_font_get_glyph_dsc(font, &g, cp, 0));
        if (cp == ' ' && (out == s || out[-1] == ' ')) keep = false; /* the gap a dropped emoji leaves */
        if (keep) memmove(out, p, (size_t)n), out += n;
        p += n;
    }
    while (out > s && out[-1] == ' ') out--;
    *out = 0;
}

/* copy UTF-8 without cutting a character in half */
static void copy(char *d, size_t n, const char *s)
{
    size_t k = 0;
    while (s && s[k] && k + 1 < n) k++;
    while (k > 0 && s[k] && ((unsigned char)s[k] & 0xC0) == 0x80) k--; /* stopped inside a character: drop it */
    memcpy(d, s ? s : "", k);
    d[k] = 0;
}

static lv_obj_t *layer(void) /* a full-screen overlay that swallows touches */
{
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, SCR, SCR);
    th_screen(o);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *ring_arc(lv_obj_t *parent, int d, int w) /* the cell rings' counterpart: a faint track, an accent run */
{
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, d, d);
    lv_obj_align(a, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_bg_angles(a, 0, 360);
    lv_arc_set_rotation(a, 270);
    lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(a, 0, LV_PART_KNOB);
    lv_obj_set_style_arc_width(a, w, 0);
    lv_obj_set_style_arc_color(a, lv_color_hex(th->faint), 0);
    lv_obj_set_style_arc_width(a, w, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(th->accent), LV_PART_INDICATOR);
    return a;
}

static void reopen_app(void) /* the link came or went: build the open phone app again */
{
    if (ph.app) shell_open(ph.app);
}

/* ================= pairing ================= */

static void pair_hide(void)
{
    if (ph.pair_o) lv_obj_delete(ph.pair_o), ph.pair_o = NULL;
}

static void pair_answer(bool ok)
{
    pair_hide();
    send(ok ? PHONE_PAIR_OK : PHONE_PAIR_CANCEL, 0);
    if (ok) bib_phone(BIB_PAIRED); /* a nod */
}

static void pair_ok_cb(lv_event_t *e) { (void)e; pair_answer(true); }

static void pair_show(void)
{
    pair_hide();
    lv_obj_t *o = ph.pair_o = layer();
    th_header(o, tr(TX_LINK), 40);
    /* the Bluetooth rune as one line */
    static const lv_point_precise_t pts[] = {{0, 18}, {34, 48}, {17, 64}, {17, 0}, {34, 16}, {0, 46}};
    lv_obj_t *ln = lv_line_create(o);
    lv_line_set_points(ln, pts, 6);
    lv_obj_set_style_line_width(ln, 4, 0);
    lv_obj_set_style_line_color(ln, lv_color_hex(th->text), 0);
    lv_obj_set_style_line_rounded(ln, true, 0);
    lv_obj_set_pos(ln, SCR / 2 - 17, 92);
    th_text_at(o, th->tiny, th->dim, tr(ph.pair_host ? TX_PAIR_PC : TX_PAIR_BT), -1, 177);
    char code[16];
    snprintf(code, sizeof code, "%03u %03u", (unsigned)(ph.code / 1000 % 1000), (unsigned)(ph.code % 1000));
    th_plate(o, 118, 204, 230, 52, th->body, code, false, NULL);
    th_text_at(o, th->tiny, th->dim, tr(ph.pair_host ? TX_CHECK_CODE_PC : TX_CODES_MATCH), -1, 273);
    th_button_at(o, 128, 306, 210, tr(TX_CONFIRM), true, pair_ok_cb);
}

void phone_link(int state, uint32_t code)
{
    int was = ph.link;
    ph.link = state, ph.code = code;
    if (state == PHONE_PAIRING) ph.pair_host = false, pair_show();
    else if (!ph.pair_host) pair_hide();
    if (state != PHONE_ON) { /* whatever the phone told us is stale now */
        ph.n = 0, ph.tr.has = false, ph.tr.shuffle = ph.tr.repeat = -1;
        if (ph.call.on) phone_call(0, NULL, NULL);
    }
    if (was != state) reopen_app();
}

/* ================= the banner over whatever is on screen ================= */

static void height_exec(void *o, int32_t v) { lv_obj_set_height(o, v); }

static void banner_hide(void) /* back up, as it came */
{
    if (ph.banner_t) lv_timer_delete(ph.banner_t), ph.banner_t = NULL;
    if (ph.banner) {
        th_pop_out(ph.banner, height_exec, lv_obj_get_height(ph.banner), 0), ph.banner = NULL, bib_glance(0, 0, 0);
    }
}

static void banner_open(void)
{
    void (*cb)(void) = ph.banner_cb;
    if (!cb) ph.open_uid = ph.banner_uid;
    banner_hide();
    if (cb) { cb(); return; }
    shell_open("notify");
}

static void banner_tap(lv_event_t *e) { (void)e; banner_open(); }
static void banner_timeout(lv_timer_t *t) { (void)t; ph.banner_t = NULL; banner_hide(); }

/* ---------- privacy ---------- */
static int privacy = PHONE_PRIV_HIDE;
int phone_privacy(void) { return privacy; }

static void lower(char *d, size_t n, const char *s) /* UTF-8 lower case for Latin and Russian, to search in */
{
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && k + 2 < n;) {
        if (*p >= 'A' && *p <= 'Z') d[k++] = (char)(*p++ + 32);
        else if (p[0] == 0xD0 && p[1] >= 0x90 && p[1] <= 0x9F) d[k++] = (char)0xD0, d[k++] = (char)(p[1] + 0x20), p += 2;
        else if (p[0] == 0xD0 && p[1] >= 0xA0 && p[1] <= 0xAF) d[k++] = (char)0xD1, d[k++] = (char)(p[1] - 0x20), p += 2;
        else if (p[0] == 0xD0 && p[1] == 0x81) d[k++] = (char)0xD1, d[k++] = (char)0x91, p += 2;
        else d[k++] = (char)*p++;
    }
    d[k] = 0;
}

static bool letter_at(const char *p) /* does a letter start here: Latin (accented too) or Cyrillic, lower case */
{
    unsigned char c = (unsigned char)*p;
    return (c >= 'a' && c <= 'z') || (c >= 0xC3 && c <= 0xC5) || (c >= 0xD0 && c <= 0xD3);
}

/* a word of the list in the text: it starts a word ("парол" in "паролем"); "=" a whole word only ("pin" is not in
   "shipping"); "*" anywhere ("банк" in "сбербанк") */
static bool has_word(const char *text, const char *word)
{
    bool whole = *word == '=', any = *word == '*';
    if (whole || any) word++;
    size_t n = strlen(word);
    for (const char *p = text; (p = strstr(p, word)); p++) {
        if (any) return true;
        const char *before = p;
        while (before > text && ((unsigned char)*--before & 0xC0) == 0x80) {} /* back to the letter's first byte */
        if (before < p && letter_at(before)) continue;
        if (!whole || !letter_at(p + n)) return true;
    }
    return false;
}

static bool sensitive(const char *app, const char *title, const char *text)
{
    static const char *const words[] = {
        "=код", "=кода", "=коду", "=кодом", "=коды", "кодов", "=code", "=codes", "парол", "password", "passcode", "=pin",
        "=otp", "2fa", "одноразов", "подтвержд", "verif", "құпиясөз", "*банк", "*bank", "kaspi", "каспи", "halyk",
        "халык", "jusan", "=freedom", "=forte", "=форте", "=bcc", "*центркредит", "bereke", "береке", "eurasian",
        "евразийск", "home credit", "хоум кредит", "egov", "revolut", "paypal", "=wise", "=lhv", "=seb", "smart-id",
        "списан", "зачислен", "перевод", "баланс", "покупка", "оплата", "*₸", "тенге", "=kzt",
        "=kood", "=koodi", "koodid", "parool", "salasõna", "kinnitus", "*pank", "*panga", "ülekanne", "=swedbank",
    };
    char all[600], low[600];
    snprintf(all, sizeof all, "%s\n%s\n%s", app, title, text);
    lower(low, sizeof low, all);
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        if (has_word(low, words[i])) return true;
    return false;
}

/* the sender and the line under it, as a glance may show them */
static const char *glance_title(const note_t *n) { return privacy == PHONE_PRIV_OPEN && !n->secret ? n->title : tr(TX_NEW_NOTE); }
static const char *glance_text(const note_t *n) { return privacy == PHONE_PRIV_OPEN && !n->secret ? n->text : ""; }

static void banner_put(const char *app, const char *title, const char *text, int lines, uint32_t ms)
{
    banner_hide();
    lv_obj_t *b = ph.banner = th_box(lv_layer_top(), 93, 52, 280, 100, 16, th->panel);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, banner_tap, LV_EVENT_CLICKED, NULL);
    th_box(b, 12, 12, 9, 9, LV_RADIUS_CIRCLE, th->accent); /* unread */
    char t[64];
    snprintf(t, sizeof t, ph.banner_cb ? "%s" : tr(TX_NOTE_NOW), app);
    /* one line each, cut with "…": without a height a long one wraps onto the line below (a long app name did) */
    lv_obj_t *l = th_text_at(b, th->tiny_bold, th->dim, t, 29, 6);
    lv_obj_set_size(l, 240, lv_font_get_line_height(th->tiny_bold)), lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    const lv_font_t *tf = th->small;
    l = th_text_at(b, tf, th->text, title, 12, 30);
    int line = lv_font_get_line_height(tf), gap = lv_obj_get_style_text_line_space(l, 0), more = 0; /* more: of the lines after the first */
    lv_obj_set_width(l, 254);
    if (lines > 1) {
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_update_layout(b);
        more = lv_obj_get_height(l) - line;
        if (more > (lines - 1) * (line + gap)) more = (lines - 1) * (line + gap);
    }
    lv_obj_set_height(l, line + more), lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    l = th_text_at(b, th->tiny, th->dim, text, 12, 60 + more);
    lv_obj_set_width(l, 254), lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(th->tiny));
    /* drops in like a scan, top down */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, b);
    lv_anim_set_exec_cb(&a, height_exec);
    lv_anim_set_values(&a, 0, 100 + more);
    lv_anim_set_duration(&a, 180);
    lv_anim_start(&a);
    ph.banner_t = lv_timer_create(banner_timeout, ms, NULL);
    lv_timer_set_repeat_count(ph.banner_t, 1);
    bib_glance(SCR / 2, 330, 6); /* Bib lowers his eyes and makes room */
    voice_say(VOICE_HM);
}

static void banner_show(const note_t *n)
{
    ph.banner_uid = n->uid, ph.banner_cb = NULL;
    banner_put(n->app, glance_title(n), glance_text(n), 1, 6000);
}

/* ================= incoming call ================= */

static void call_hide(void)
{
    if (ph.call_t) lv_timer_delete(ph.call_t), ph.call_t = NULL;
    if (ph.call_o) lv_obj_delete(ph.call_o), ph.call_o = NULL;
}

static void call_answer(bool yes)
{
    bool talk = ph.call.talk; /* then yes is "to the phone", no hangs up */
    ph.call.on = ph.call.talk = false; /* first: the phone ends the call while we tell it, and that is no missed call */
    call_hide();
    if (yes || !talk) bib_phone(yes ? BIB_CALL_ANSWERED : BIB_CALL_DECLINED); /* he nods it through, or shakes his head */
    send(talk ? (yes ? PHONE_CALL_PHONE : PHONE_CALL_END) : yes ? PHONE_CALL_ANSWER : PHONE_CALL_DECLINE, ph.call.uid);
}

static bool call_early(void) { return lv_tick_elaps(ph.call_born) < 350; } /* a tap meant for what was there before it */
static void call_yes(lv_event_t *e) { (void)e; if (!call_early()) call_answer(true); }
static void call_no(lv_event_t *e) { (void)e; if (!call_early()) call_answer(false); }

static void call_move_x(void *o, int32_t v) { lv_obj_set_style_translate_x(o, v, 0); }
static void call_move_y(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }

static void call_slide(lv_obj_t *o, lv_anim_exec_xcb_t move, int from, int to)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, move);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, 350);
    lv_anim_set_path_cb(&a, to ? lv_anim_path_ease_in : lv_anim_path_overshoot);
    lv_anim_start(&a);
}

#define CALL_GREEN 0x34C759
#define CALL_RED 0xFF3B30
#define CALL_D 132 /* the two big buttons, their middles at CALL_L / CALL_R, CALL_Y */
#define CALL_L 110
#define CALL_R 356
#define CALL_Y 290

static void call_ring(void *o, int32_t v) /* a ring of the phone, v 0..1000: the handset shakes, a glow leaves the green button */
{
    (void)o;
    static const lv_image_dsc_t *const tilt[] = {&icon_answer_l2, &icon_answer_l1, &icon_answer, &icon_answer_r1, &icon_answer_r2};
    int s = v < 500 ? lv_trigo_sin(v * 1080 / 500 % 360) : 0;
    const lv_image_dsc_t *icon = tilt[(s * 5 / 2 + 5 * 32768 / 2) / 32769];
    if (lv_image_get_src(ph.call_icon) != icon) lv_image_set_src(ph.call_icon, icon);
    int d = CALL_D + 44 * v / 1000;
    lv_obj_set_size(ph.call_halo, d, d);
    lv_obj_set_pos(ph.call_halo, CALL_L - d / 2, CALL_Y - d / 2);
    lv_obj_set_style_bg_color(ph.call_halo, lv_color_mix(lv_color_hex(CALL_GREEN), lv_color_hex(th->bg), 130 * (1000 - v) / 1000), 0);
}

static void call_mute(lv_event_t *e) /* the ringing stops, here and on the phone; the call still waits */
{
    (void)e;
    if (ph.call.hushed || ph.call.talk || call_early()) return;
    ph.call.hushed = true;
    lv_anim_delete(ph.call_o, call_ring); /* the green button calms down, the cross leaves */
    lv_image_set_src(ph.call_icon, &icon_answer);
    lv_obj_add_flag(ph.call_halo, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(ph.call_hush, LV_OBJ_FLAG_CLICKABLE);
    call_slide(ph.call_hush, call_move_y, 0, 140);
    send(PHONE_CALL_MUTE, ph.call.uid);
}

static void call_clock(lv_timer_t *t) /* how long the talk is */
{
    (void)t;
    char s[16];
    unsigned secs = lv_tick_elaps(ph.call.since) / 1000;
    if (secs < 3600) snprintf(s, sizeof s, "%u:%02u", secs / 60, secs % 60);
    else snprintf(s, sizeof s, "%u:%02u:%02u", secs / 3600, secs / 60 % 60, secs % 60);
    th_set_text(ph.call_time, s);
}

/* a round button as on a phone: an icon (call_icons.h) on a disc, d across, its middle at cx, cy */
static lv_obj_t *call_button(lv_obj_t *parent, int cx, int cy, int d, uint32_t color, const lv_image_dsc_t *icon, lv_event_cb_t cb)
{
    lv_obj_t *b = th_box(parent, cx - d / 2, cy - d / 2, d, d, LV_RADIUS_CIRCLE, color);
    lv_obj_set_style_bg_color(b, lv_color_mix(lv_color_hex(color), lv_color_black(), 170), LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b, 10);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *img = lv_image_create(b);
    lv_image_set_src(img, icon);
    lv_obj_center(img);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_style_image_recolor(img, lv_color_hex(color == th->panel ? th->text : 0xFFFFFF), 0);
    return b;
}

static void call_show(bool fresh) /* fresh: a new screen, not the same call told again */
{
    bib_wake();
    call_hide();
    banner_hide();
    if (fresh) ph.call_born = lv_tick_get();
    lv_obj_t *o = ph.call_o = layer();
    bool talk = ph.call.talk;
    th_header(o, tr(talk ? TX_ON_CALL : TX_INCOMING_CALL), 68);
    lv_obj_t *l = th_text_at(o, th->body, th->text, ph.call.name, -1, 118);
    lv_obj_set_size(l, 384, lv_font_get_line_height(th->body)), lv_label_set_long_mode(l, LV_LABEL_LONG_DOT); /* a long name: inside the round */
    l = ph.call_time = th_text_at(o, th->tiny, th->dim, talk ? "" : ph.call.kind, -1, 164);
    lv_obj_set_style_text_letter_space(l, 2, 0);
    if (!talk) ph.call_halo = th_box(o, 0, 0, 0, 0, LV_RADIUS_CIRCLE, th->bg); /* under the green button */
    /* answer, or the talk to the phone's ear, at the left; no at the right */
    lv_obj_t *yes = call_button(o, CALL_L, CALL_Y, CALL_D, talk ? th->panel : CALL_GREEN, talk ? &icon_to_phone : &icon_answer, call_yes);
    lv_obj_t *no = call_button(o, CALL_R, CALL_Y, CALL_D, CALL_RED, &icon_hang_up, call_no);
    if (fresh) call_slide(yes, call_move_x, -190, 0), call_slide(no, call_move_x, 190, 0);
    if (talk) {
        ph.call_t = lv_timer_create(call_clock, 1000, NULL);
        call_clock(NULL);
        return;
    }
    ph.call_icon = lv_obj_get_child(yes, 0);
    if (ph.call.hushed) return;
    ph.call_hush = call_button(o, SCR / 2, 392, 84, th->panel, &icon_silence, call_mute); /* lower, well apart: it only silences */
    if (fresh) call_slide(ph.call_hush, call_move_y, 140, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, call_ring);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 1300);
    lv_anim_set_delay(&a, fresh ? 400 : 0);
    lv_anim_set_early_apply(&a, false);
    lv_anim_set_repeat_delay(&a, 300);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

void phone_call(uint32_t uid, const char *name, const char *kind)
{
    bool rang = ph.call.on && !ph.call.talk;
    ph.call.on = name != NULL, ph.call.talk = false;
    if (!name) {
        call_hide();
        if (rang && ph.link == PHONE_ON) bib_phone(BIB_CALL_MISSED); /* it stopped ringing before anyone answered here */
        return;
    }
    bool fresh = !rang || uid != ph.call.uid;
    if (fresh) ph.call.hushed = false; /* the same call told again (a name found): still silenced */
    ph.call.uid = uid;
    copy(ph.call.name, sizeof ph.call.name, name);
    drawable_only(ph.call.name);
    copy(ph.call.kind, sizeof ph.call.kind, kind ? kind : "");
    call_show(fresh);
}

void phone_call_talk(uint32_t uid, const char *name, int secs)
{
    bool fresh = !ph.call.talk || uid != ph.call.uid;
    ph.call.on = ph.call.talk = true;
    ph.call.uid = uid, ph.call.since = lv_tick_get() - (uint32_t)secs * 1000;
    copy(ph.call.name, sizeof ph.call.name, name);
    drawable_only(ph.call.name);
    call_show(fresh);
}

void phone_call_gone(void)
{
    ph.call.on = ph.call.talk = false;
    call_hide();
}

/* ================= the side buttons and where we are ================= */

bool phone_button(int id)
{
    bool top = id == BIB_BTN_PWR;
    if (ph.pair_o) pair_answer(top);
    else if (ph.call_o) call_answer(top);
    else if (ph.banner) top ? banner_open() : banner_hide();
    else return false;
    return true;
}

const char *phone_where(void) { return ph.pair_o ? "pair" : ph.call_o ? (ph.call.talk ? "talk" : "call") : ph.banner ? "banner" : NULL; }

/* ================= notifications: a wheel of two-line rows, then the whole text ================= */

static struct {
    lv_obj_t *scr, *list, *rows[MAX_NOTES], *clear; /* clear: "удалить все", after the last one */
    float pos, drag_from, vy;
    int focus, tick;
    bool detail;
    uint32_t detail_uid;
    lv_point_t press, last;
    uint32_t press_tick, last_tick;
} nt;

static int note_find(uint32_t uid)
{
    for (int i = 0; i < ph.n; i++)
        if (ph.notes[i].uid == uid) return i;
    return -1;
}

/* a list row's letters: the app and time on top, the title under it */
static int nt_items(void) { return ph.n + (ph.n >= 2); } /* the notes, then "удалить все" when there are two or more */

static const lv_font_t *note_font(bool top)
{
    return top ? th->small : th->mid;
}

static void nt_layout(void)
{
    int mid = (int)fmaxf(0, fminf(nt_items() - 1, roundf(nt.pos)));
    if (mid != nt.tick) { nt.tick = mid; voice_say(VOICE_TICK); }
    nt.focus = mid;
    for (int i = 0; i < ph.n; i++) {
        float d = i - nt.pos;
        lv_obj_set_flag(nt.rows[i], LV_OBJ_FLAG_HIDDEN, fabsf(d) > 1.6f);
        lv_obj_set_y(nt.rows[i], (int32_t)lroundf(SCR / 2 - NOTE_H / 2 - LIST_TOP + d * ROW_H));
        /* the row in the middle wears the plate */
        bool f = i == mid && fabsf(d) < 0.5f;
        lv_obj_t *plate = lv_obj_get_child(nt.rows[i], 0), *top = lv_obj_get_child(nt.rows[i], 2), *bottom = lv_obj_get_child(nt.rows[i], 3);
        lv_obj_set_style_bg_opa(plate, f ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(top, lv_color_hex(th->dim), 0);
        lv_obj_set_style_text_color(bottom, lv_color_hex(f ? th->text : th->dim), 0);
        lv_obj_set_style_text_font(top, note_font(true), 0);
        lv_obj_set_style_text_font(bottom, note_font(false), 0);
    }
    if (nt.clear) {
        float d = ph.n - nt.pos;
        bool f = mid == ph.n && fabsf(d) < 0.5f;
        lv_obj_set_flag(nt.clear, LV_OBJ_FLAG_HIDDEN, fabsf(d) > 1.6f);
        lv_obj_set_y(nt.clear, (int32_t)lroundf(SCR / 2 - NOTE_H / 2 - LIST_TOP + d * ROW_H));
        lv_obj_set_style_bg_opa(lv_obj_get_child(nt.clear, 0), f ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(nt.clear, 1), lv_color_hex(f ? th->accent : th->dim), 0);
    }
}

static void nt_exec(void *v, int32_t x) { (void)v; nt.pos = x / 1000.0f; nt_layout(); }

static void nt_snap(float target, uint32_t ms)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &nt);
    lv_anim_set_exec_cb(&a, nt_exec);
    lv_anim_set_values(&a, (int32_t)(nt.pos * 1000), (int32_t)(target * 1000));
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void nt_build(void);

static void nt_read(lv_event_t *e) /* «read»: gone here and on the phone */
{
    (void)e;
    int i = note_find(nt.detail_uid);
    send(PHONE_NOTE_DISMISS, nt.detail_uid);
    if (i >= 0) phone_note_gone(nt.detail_uid); /* rebuilds the list */
    else nt.detail = false, nt_build();
}

static void nt_build(void)
{
    lv_obj_t *scr = nt.scr;
    lv_obj_clean(scr);
    shell_handle();
    lv_anim_delete(&nt, nt_exec);
    if (phone_missing(scr, NEED_PHONE, ICON_BELL, "notify")) return;
    int di = nt.detail ? note_find(nt.detail_uid) : -1;
    if (di >= 0) {
        note_t *n = &ph.notes[di];
        n->unread = false;
        char t[64];
        snprintf(t, sizeof t, "%s // %02d:%02d", n->app, n->hour, n->min);
        th_header(scr, t, 40);
        lv_obj_t *l = th_text_at(scr, th->body, th->text, n->secret ? tr(TX_HIDDEN) : n->title, 83, 86); /* one column of 300 px, centred */
        lv_obj_set_width(l, 300), lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_update_layout(l);
        int two = 2 * lv_font_get_line_height(th->body) + lv_obj_get_style_text_line_space(l, 0);
        int title_h = lv_obj_get_height(l) > two ? two : lv_obj_get_height(l);
        lv_obj_set_height(l, title_h); /* a long title: two lines, then "…" */
        /* the whole text under it, in a window that scrolls with the finger; a thin bar shows where you are */
        int y = 86 + title_h + 12, row = lv_font_get_line_height(th->small) + 6, lines = (300 - 18 - y + 6) / row;
        lv_obj_t *win = lv_obj_create(scr);
        lv_obj_remove_style_all(win);
        lv_obj_set_pos(win, 83, y);
        lv_obj_set_size(win, 310, (lines < 2 ? 2 : lines) * row - 6 + 2); /* whole lines, down to the button */
        lv_obj_set_scroll_dir(win, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(win, LV_SCROLLBAR_MODE_ACTIVE);
        lv_obj_set_style_width(win, 3, LV_PART_SCROLLBAR);
        lv_obj_set_style_bg_opa(win, LV_OPA_COVER, LV_PART_SCROLLBAR);
        lv_obj_set_style_bg_color(win, lv_color_hex(th->dim), LV_PART_SCROLLBAR);
        lv_obj_set_style_radius(win, th->radius ? 2 : 0, LV_PART_SCROLLBAR);
        lv_obj_set_style_pad_right(win, 8, 0);
        l = th_text_at(win, th->small, n->secret ? th->dim : th->text, n->secret ? tr(TX_SECRET_NOTE) : n->text, 0, 2);
        lv_obj_set_width(l, 292);
        lv_obj_set_style_text_line_space(l, 6, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        th_button_at(scr, 128, 300, 210, tr(TX_READ), true, nt_read);
        return;
    }
    nt.detail = false;
    th_header(scr, tr(TX_NOTIFICATIONS), 40); /* what a note shows is chosen in the app (and the panel), not here */
    if (privacy == PHONE_PRIV_OFF) {
        th_text_at(scr, th->body, th->dim, tr(TX_NOTES_OFF), -1, 196);
        lv_obj_set_style_text_letter_space(th_text_at(scr, th->tiny, th->dim, tr(TX_TAKE_NOTHING), -1, 240), 2, 0);
        return;
    }
    if (!ph.n) {
        th_text_at(scr, th->body, th->dim, tr(TX_EMPTY), -1, 196);
        lv_obj_set_style_text_letter_space(th_text_at(scr, th->tiny, th->dim, tr(TX_NOTHING_NEW), -1, 240), 2, 0);
        return;
    }
    nt.list = lv_obj_create(scr); /* clips the rows that pass under the chip or the footer */
    lv_obj_remove_style_all(nt.list);
    lv_obj_set_pos(nt.list, 0, LIST_TOP);
    lv_obj_set_size(nt.list, SCR, LIST_BOTTOM - LIST_TOP);
    lv_obj_remove_flag(nt.list, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(nt.list, LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < ph.n; i++) {
        note_t *n = &ph.notes[i];
        lv_obj_t *r = nt.rows[i] = lv_obj_create(nt.list);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, NOTE_W, NOTE_H);
        lv_obj_set_x(r, (SCR - NOTE_W) / 2);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
        th_box(r, 0, 0, NOTE_W, NOTE_H, 16, th->panel); /* child 0 */
        th_box(r, 18, 19, 10, 10, LV_RADIUS_CIRCLE, th->accent); /* child 1: unread, inside the plate */
        if (!n->unread) lv_obj_add_flag(lv_obj_get_child(r, 1), LV_OBJ_FLAG_HIDDEN);
        char t[64];
        snprintf(t, sizeof t, "%s // %02d:%02d", n->app, n->hour, n->min);
        const lv_font_t *tf = note_font(true), *bf = note_font(false);
        lv_obj_t *top = th_text_at(r, tf, th->dim, t, 36, 8); /* child 2 */
        lv_obj_set_size(top, NOTE_W - 36 - 18, lv_font_get_line_height(note_font(true))), lv_label_set_long_mode(top, LV_LABEL_LONG_DOT);
        lv_obj_t *bottom = th_text_at(r, bf, th->dim, glance_title(n), 36, 8 + lv_font_get_line_height(tf) + 4); /* child 3 */
        lv_obj_set_size(bottom, NOTE_W - 36 - 18, lv_font_get_line_height(bf)), lv_label_set_long_mode(bottom, LV_LABEL_LONG_DOT);
    }
    nt.clear = NULL;
    if (ph.n >= 2) { /* the last row: every one gone, here and on the phone */
        lv_obj_t *r = nt.clear = lv_obj_create(nt.list);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, NOTE_W, NOTE_H);
        lv_obj_set_x(r, (SCR - NOTE_W) / 2);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
        th_box(r, 0, 0, NOTE_W, NOTE_H, 16, th->panel); /* child 0: the plate */
        lv_obj_t *l = th_text(r, note_font(false), th->dim, th_label(tr(TX_CLEAR_ALL))); /* child 1 */
        lv_obj_center(l);
    }
    nt.pos = (float)(nt.focus < nt_items() ? nt.focus : nt_items() - 1);
    nt.tick = (int)nt.pos;
    nt_layout();
}

static void nt_clear_all(void) /* "удалить все": gone here and on the phone */
{
    for (int i = 0; i < ph.n; i++) send(PHONE_NOTE_DISMISS, ph.notes[i].uid);
    ph.n = 0; /* the phone's answers find nothing left to remove */
    if (ph.banner) banner_hide();
    nt.focus = 0;
    nt_build();
}

static void nt_open_focused(void)
{
    if (!ph.n) return;
    if (nt.focus >= ph.n) { nt_clear_all(); return; }
    nt.detail = true;
    nt.detail_uid = ph.notes[nt.focus].uid;
    nt_build();
}

static void nt_input(lv_event_t *e)
{
    if (nt.detail || !ph.n || ph.link != PHONE_ON || shell_on_handle()) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int dx = p.x - nt.press.x, dy = p.y - nt.press.y;
    if (code == LV_EVENT_PRESSED) {
        nt.press = p, nt.press_tick = lv_tick_get(), nt.vy = 0;
        lv_anim_delete(&nt, nt_exec);
        nt.drag_from = nt.pos;
    } else if (code == LV_EVENT_PRESSING) {
        uint32_t el = lv_tick_elaps(nt.last_tick);
        if (el > 0) nt.vy = 0.6f * nt.vy + 0.4f * (p.y - nt.last.y) / el;
        nt.pos = fmaxf(-0.3f, fminf(nt_items() - 0.7f, nt.drag_from - dy / (float)ROW_H));
        nt_layout();
    } else if (code == LV_EVENT_RELEASED) {
        if (abs(dx) < 12 && abs(dy) < 12) { /* tap: the plate opens, a neighbour comes to the middle */
            int row = (int)roundf(nt.pos + (p.y - SCR / 2) / (float)ROW_H);
            if (row == nt.focus) nt_open_focused();
            else if (row >= 0 && row < nt_items()) nt_snap((float)row, 220);
        } else {
            float target = fmaxf(0, fminf(nt_items() - 1, roundf(nt.pos - nt.vy * 330 / ROW_H)));
            nt_snap(target, (uint32_t)fminf(1000, 240 + 110 * fabsf(target - nt.pos)));
        }
    }
    nt.last = p, nt.last_tick = lv_tick_get();
}

void phone_notify_open(lv_obj_t *scr)
{
    ph.app = "notify";
    banner_hide(); /* it is all here now */
    nt.scr = scr;
    nt.detail = false;
    nt.focus = 0;
    int i = ph.open_uid ? note_find(ph.open_uid) : -1; /* came from the banner: straight to that one */
    if (i >= 0) nt.detail = true, nt.detail_uid = ph.open_uid, nt.focus = i;
    ph.open_uid = 0;
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, nt_input, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, nt_input, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(scr, nt_input, LV_EVENT_RELEASED, NULL);
    nt_build();
}

void phone_notify_close(void)
{
    lv_anim_delete(&nt, nt_exec);
    ph.app = NULL, nt.scr = NULL;
}

bool phone_notify_button(int id)
{
    if (ph.link != PHONE_ON) return false;
    if (nt.detail) {
        if (id == BIB_BTN_PWR) nt_read(NULL);
        else nt.detail = false, nt_build();
        return true;
    }
    if (id != BIB_BTN_PWR) return false;
    nt_open_focused();
    return true;
}

int phone_note_count(void) { return ph.n; }
int phone_secret_count(void)
{
    int n = 0;
    for (int i = 0; i < ph.n; i++) n += ph.notes[i].secret;
    return n;
}

bool phone_notify_gesture(int dir)
{
    if (!nt.detail || !(dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT || dir == LV_DIR_BOTTOM)) return false;
    nt.detail = false;
    nt_build();
    return true;
}

void phone_set_privacy(int mode)
{
    privacy = mode >= 0 && mode < PHONE_PRIV_COUNT ? mode : PHONE_PRIV_HIDE;
    if (privacy == PHONE_PRIV_OFF) banner_hide(); /* off: what was here is kept, out of sight until it is on again */
    if (nt.scr) nt.detail = false, nt_build();
}

static bool hush;
void phone_hush(bool h) { hush = h; }

void phone_note(uint32_t uid, const char *app, const char *title, const char *text, int hour, int min, bool quiet)
{
    if (privacy == PHONE_PRIV_OFF) return;
    if (!ph.notes && !(ph.notes = calloc(MAX_NOTES, sizeof *ph.notes))) return;
    int i = note_find(uid);
    if (i < 0) { /* newest first; the oldest falls off the end */
        memmove(&ph.notes[1], &ph.notes[0], sizeof ph.notes[0] * (size_t)(ph.n < MAX_NOTES ? ph.n : MAX_NOTES - 1));
        if (ph.n < MAX_NOTES) ph.n++;
        i = 0;
        if (nt.scr && !nt.detail) nt.focus = nt.focus + 1 < ph.n ? nt.focus + 1 : nt.focus; /* keep the same one in focus */
        if (!quiet && !hush) bib_note();
    }
    note_t *n = &ph.notes[i];
    n->uid = uid, n->hour = (uint8_t)hour, n->min = (uint8_t)min, n->unread = true;
    copy(n->app, sizeof n->app, app);
    n->secret = sensitive(app ? app : "", title ? title : "", text ? text : "");
    copy(n->title, sizeof n->title, n->secret ? "" : title); /* a code or a bank is not even kept */
    copy(n->text, sizeof n->text, n->secret ? "" : text);
    drawable_only(n->app), drawable_only(n->title), drawable_only(n->text);
    if (nt.scr) { if (!nt.detail) nt_build(); }
    else if (!quiet && !hush && !ph.call_o && !ph.pair_o) banner_show(n);
}

void phone_card(const char *app, const char *title, const char *text, void (*open)(void))
{
    if (privacy == PHONE_PRIV_OFF || hush) return;
    bib_note();
    ph.banner_uid = 0, ph.banner_cb = open;
    banner_put(app, title, text, 3, 10000);
}

void phone_note_gone(uint32_t uid)
{
    int i = note_find(uid);
    if (i < 0) return;
    memmove(&ph.notes[i], &ph.notes[i + 1], sizeof ph.notes[0] * (size_t)(ph.n - i - 1));
    ph.n--;
    if (ph.banner && !ph.banner_cb && ph.banner_uid == uid) banner_hide();
    if (nt.scr) {
        if (nt.detail && nt.detail_uid == uid) nt.detail = false;
        if (nt.focus >= ph.n) nt.focus = ph.n ? ph.n - 1 : 0;
        nt_build();
    }
}

/* ================= music: what plays, buttons, volume by dragging ================= */
/* Both phones: buttons for the last track, play / pause and the next one (and the side key, swipes, the volume drag).
   The Android app also takes a place in the track: drag (or tap) the bar, its knob shows where. The iPhone also tells and
   takes its shuffle and repeat modes (AMS), so those two buttons are there for it alone. Only the phone's music: a
   computer connected for the remote is left alone here. */

static bool app_here(void);
enum { MB_SHUFFLE, MB_PREV, MB_PLAY, MB_NEXT, MB_REPEAT, MB_N };
static struct {
    lv_obj_t *scr, *head, *title, *artist, *time, *bar, *knob, *vol, *vol_label, *vol_fill;
    lv_obj_t *btn[MB_N], *ico[MB_N], *rep1; /* rep1: the little "1" of repeat-one */
    lv_timer_t *timer;
    lv_point_t press;
    int drag_y;
    uint32_t vol_until;
    bool seeking; /* a finger on the bar: where it would play from (the Android app) */
    float seek_to;
    char shown[112];
} mu;

#define BAR_W 300
#define BAR_Y 250  /* the bar's middle */
#define BAR_H 10
#define KNOB 20    /* the knob on the bar where it plays (where it would, under a finger: KNOB_HELD) */
#define KNOB_HELD 30
#define VOL_W 220
#define BTN_Y 344

static float track_pos(void)
{
    float p = ph.tr.pos + (ph.tr.playing ? lv_tick_elaps(ph.tr.at) / 1000.0f : 0);
    return ph.tr.dur > 0 && p > ph.tr.dur ? (float)ph.tr.dur : p;
}

static void width_exec(void *o, int32_t v) { lv_obj_set_width(o, v); }

static void mu_update(lv_timer_t *t)
{
    (void)t;
    if (!mu.title) return;
    bool has = ph.tr.has, playing = has && ph.tr.playing;
    char s[112];
    snprintf(s, sizeof s, "%d%s%s", playing, has ? ph.tr.title : "", ph.tr.artist);
    if (strcmp(s, mu.shown)) { /* the text only when it changes: a new text restarts the running line */
        strcpy(mu.shown, s);
        lv_label_set_text(mu.head, th_label(tr(!(playing || !has) ? TX_MUSIC_PAUSED : TX_MUSIC)));
        lv_label_set_text(mu.title, th_label(has ? ph.tr.title : tr(TX_NOTHING_PLAYING)));
        lv_label_set_text(mu.artist, has ? th_label(ph.tr.artist) : "");
        lv_obj_set_style_text_color(mu.title, lv_color_hex(playing || !has ? th->text : th->dim), 0);
    }
    float pos = mu.seeking ? mu.seek_to : track_pos();
    int32_t bar = has && ph.tr.dur > 0 ? (int32_t)(pos / ph.tr.dur * BAR_W) : 0;
    if (lv_obj_get_width(mu.bar) != bar) lv_obj_set_width(mu.bar, bar); /* polled four times a second, redrawn on a change */
    bool knob = has && ph.tr.dur > 0 && app_here(); /* only where a finger can move it */
    lv_obj_set_flag(mu.knob, LV_OBJ_FLAG_HIDDEN, !knob);
    if (knob) {
        int32_t k = mu.seeking ? KNOB_HELD : KNOB, x = SCR / 2 - BAR_W / 2 + bar - k / 2, y = BAR_Y - k / 2;
        if (lv_obj_get_width(mu.knob) != k) lv_obj_set_size(mu.knob, k, k);
        if (lv_obj_get_x(mu.knob) != x || lv_obj_get_y(mu.knob) != y) lv_obj_set_pos(mu.knob, x, y);
    }
    if (mu.btn[MB_PLAY]) th_set_text(mu.ico[MB_PLAY], playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    bool modes = ph.link == PHONE_ON && ph.tr.shuffle >= 0; /* only the iPhone says, and takes, its modes */
    for (int i = MB_SHUFFLE; i <= MB_REPEAT; i += MB_REPEAT - MB_SHUFFLE) {
        if (!mu.btn[i]) continue;
        int mode = i == MB_SHUFFLE ? ph.tr.shuffle : ph.tr.repeat;
        lv_obj_set_flag(mu.btn[i], LV_OBJ_FLAG_HIDDEN, !modes);
        th_set_color(mu.ico[i], mode > 0 ? th->accent : th->dim);
    }
    if (mu.rep1) lv_obj_set_flag(mu.rep1, LV_OBJ_FLAG_HIDDEN, !modes || ph.tr.repeat != 1);
    lv_color_t bc = lv_color_hex(!playing ? th->dim : th->accent);
    if (!lv_color_eq(lv_obj_get_style_bg_color(mu.bar, 0), bc)) lv_obj_set_style_bg_color(mu.bar, bc, 0);
    char a[16], b[16];
    if (has) {
        int p = (int)pos, left = ph.tr.dur - p > 0 ? ph.tr.dur - p : 0;
        snprintf(a, sizeof a, "%02d:%02d", p / 60, p % 60);
        snprintf(b, sizeof b, "-%02d:%02d", left / 60, left % 60);
    } else strcpy(a, "--:--"), strcpy(b, "--:--");
    th_leader(mu.time, a, b, BAR_W);
    /* the volume plate while it is being changed; the phone's own word again once the finger is off */
    bool vol = mu.vol_until && (int32_t)(mu.vol_until - lv_tick_get()) > 0;
    if (!vol) ph.vol = ph.vol_phone;
    lv_obj_set_flag(mu.vol, LV_OBJ_FLAG_HIDDEN, !vol);
    if (vol) lv_label_set_text_fmt(mu.vol_label, "%s %d%%", th_label(tr(TX_VOLUME)), (int)lroundf(ph.vol * 100));
}

static void mu_volume_step(bool up)
{
    send(up ? PHONE_VOL_UP : PHONE_VOL_DOWN, 0);
    ph.vol = fmaxf(0, fminf(1, ph.vol + (up ? 1 : -1) / 16.0f)); /* iOS moves in sixteenths */
    mu.vol_until = lv_tick_get() + 1500;
    voice_say(VOICE_TICK);
    lv_anim_t an; /* the fill glides to the new step */
    lv_anim_init(&an);
    lv_anim_set_var(&an, mu.vol_fill);
    lv_anim_set_exec_cb(&an, width_exec);
    lv_anim_set_values(&an, lv_obj_get_width(mu.vol_fill), (int32_t)lroundf(ph.vol * VOL_W));
    lv_anim_set_duration(&an, 120);
    lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
    lv_anim_start(&an);
    mu_update(NULL);
}

static void mu_play_pause(void) /* the phone's: shown at once, the phone confirms (or corrects) right after */
{
    if (ph.tr.has) ph.tr.pos = track_pos(), ph.tr.at = lv_tick_get(), ph.tr.playing = !ph.tr.playing;
    send(PHONE_PLAY_PAUSE, 0);
    mu_update(NULL);
}

static void mu_button(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    voice_say(VOICE_TICK);
    if (ph.link != PHONE_ON) return;
    if (i == MB_PLAY) mu_play_pause();
    else send(i == MB_NEXT ? PHONE_NEXT : i == MB_PREV ? PHONE_PREV : i == MB_SHUFFLE ? PHONE_SHUFFLE : PHONE_REPEAT, 0);
}

static bool mu_on_bar(lv_point_t p) /* the Android app takes a place in the track: a finger on its bar */
{
    return ph.tr.has && ph.tr.dur > 0 && app_here() && abs(p.y - BAR_Y) < 30 && abs(p.x - SCR / 2) < BAR_W / 2 + 20;
}

static float mu_bar_at(int x) { return fmaxf(0, fminf(1, (x - (SCR / 2 - BAR_W / 2)) / (float)BAR_W)) * ph.tr.dur; }

static void mu_input(lv_event_t *e)
{
    if (ph.link != PHONE_ON || shell_on_handle()) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSED) {
        mu.press = p, mu.drag_y = p.y;
        if ((mu.seeking = mu_on_bar(p))) mu.seek_to = mu_bar_at(p.x), mu_update(NULL);
    } else if (mu.seeking) { /* the bar follows the finger; let go and it plays from there */
        mu.seek_to = mu_bar_at(p.x);
        if (code == LV_EVENT_RELEASED) {
            mu.seeking = false;
            ph.tr.pos = mu.seek_to, ph.tr.at = lv_tick_get();
            send(PHONE_SEEK, (uint32_t)lroundf(mu.seek_to));
            voice_say(VOICE_TICK);
        }
        mu_update(NULL);
    } else if (code == LV_EVENT_PRESSING) {
        /* up or down: a volume step every 18 px, like turning a knob */
        if (abs(p.y - mu.press.y) > abs(p.x - mu.press.x))
            while (abs(p.y - mu.drag_y) >= 18) {
                bool up = p.y < mu.drag_y;
                mu.drag_y += up ? -18 : 18;
                if (!(mu.vol_until && (int32_t)(mu.vol_until - lv_tick_get()) > 0)) lv_obj_set_width(mu.vol_fill, (int32_t)lroundf(ph.vol * VOL_W)); /* the plate was down */
                mu_volume_step(up);
            }
    } else if (code == LV_EVENT_RELEASED) {
        int dx = p.x - mu.press.x, dy = p.y - mu.press.y;
        if (abs(dx) > 90 && abs(dy) < abs(dx) / 2) send(dx < 0 ? PHONE_NEXT : PHONE_PREV, 0); /* swipe: the next or last track */
    }
}

void phone_music_open(lv_obj_t *scr)
{
    ph.app = "music";
    mu.scr = scr, mu.title = NULL, mu.vol_fill = NULL, mu.vol_until = 0, mu.shown[0] = 1, mu.seeking = false;
    if (phone_missing(scr, NEED_PHONE, ICON_MUSIC, "music")) return;
    mu.head = th_header(scr, "", 40);
    /* the title big; a long one runs */
    const lv_font_t *big = th->title;
    mu.title = th_text(scr, big, th->text, "");
    lv_obj_set_width(mu.title, 420), lv_label_set_long_mode(mu.title, LV_LABEL_LONG_SCROLL_CIRCULAR); /* clipped near the rim */
    lv_obj_align(mu.title, LV_ALIGN_TOP_MID, 0, 128);
    mu.artist = th_text_at(scr, th->small, th->dim, "", -1, 0);
    lv_obj_set_style_text_letter_space(mu.artist, 2, 0);
    lv_obj_set_width(mu.artist, 300), lv_label_set_long_mode(mu.artist, LV_LABEL_LONG_DOT);
    lv_obj_align(mu.artist, LV_ALIGN_TOP_MID, 0, 190);
    th_box(scr, SCR / 2 - BAR_W / 2, BAR_Y - BAR_H / 2, BAR_W, BAR_H, BAR_H / 2, th->faint); /* the track's run */
    mu.bar = th_box(scr, SCR / 2 - BAR_W / 2, BAR_Y - BAR_H / 2, 0, BAR_H, BAR_H / 2, th->accent);
    mu.knob = th_box(scr, 0, 0, KNOB, KNOB, LV_RADIUS_CIRCLE, th->text);
    lv_obj_add_flag(mu.knob, LV_OBJ_FLAG_HIDDEN);
    mu.time = th_text_at(scr, th->tiny, th->dim, "", SCR / 2 - BAR_W / 2, BAR_Y + 22);
    /* the buttons along the bottom: shuffle and repeat at the ends (the iPhone's), the last, play / pause, the next */
    static const int bx[MB_N] = {-152, -88, 0, 88, 152}, bs[MB_N] = {46, 64, 84, 64, 46};
    static const char *const sym[MB_N] = {LV_SYMBOL_SHUFFLE, LV_SYMBOL_PREV, LV_SYMBOL_PLAY, LV_SYMBOL_NEXT, LV_SYMBOL_LOOP};
    mu.rep1 = NULL;
    for (int i = 0; i < MB_N; i++) {
        mu.btn[i] = mu.ico[i] = NULL;
        lv_obj_t *b = mu.btn[i] = lv_obj_create(scr);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, bs[i], bs[i]);
        lv_obj_set_pos(b, SCR / 2 + bx[i] - bs[i] / 2, BTN_Y - bs[i] / 2 - (i == MB_SHUFFLE || i == MB_REPEAT ? 14 : 0));
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(i == MB_PLAY ? th->accent : th->panel), 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(i == MB_PLAY ? th->text : th->faint), LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(b, mu_button, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *ic = mu.ico[i] = lv_label_create(b);
        lv_obj_set_style_text_font(ic, i == MB_PLAY ? &lv_font_montserrat_48 : &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(ic, lv_color_hex(i == MB_PLAY ? th->bg : th->text), 0);
        lv_label_set_text(ic, sym[i]);
        lv_obj_center(ic);
        if (i == MB_PLAY) lv_obj_set_style_translate_x(ic, 2, 0); /* the triangle's weight sits left of its box */
    }
    if (mu.btn[MB_REPEAT]) {
        mu.rep1 = th_text(mu.btn[MB_REPEAT], th->tiny, th->accent, "1");
        lv_obj_align(mu.rep1, LV_ALIGN_TOP_RIGHT, -4, 2);
    }
    /* the volume plate over the title while it changes */
    uint32_t plate = th->panel, ink = th->text;
    mu.vol = th_box(scr, SCR / 2 - 130, 108, 260, 92, th->radius ? 18 : 0, plate);
    mu.vol_label = th_text_at(mu.vol, th->small, ink, "", -1, 14);
    th_box(mu.vol, 20, 58, VOL_W, 10, th->radius ? 5 : 0, th->faint);
    mu.vol_fill = th_box(mu.vol, 20, 58, 0, 10, th->radius ? 5 : 0, th->accent);
    lv_obj_add_flag(mu.vol, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, mu_input, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, mu_input, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(scr, mu_input, LV_EVENT_RELEASED, NULL);
    mu_update(NULL);
    mu.timer = lv_timer_create(mu_update, 250, NULL);
}

void phone_music_close(void)
{
    if (mu.timer) lv_timer_delete(mu.timer), mu.timer = NULL;
    if (mu.vol_fill) lv_anim_delete(mu.vol_fill, width_exec);
    mu.title = NULL, mu.vol_fill = NULL, ph.app = NULL;
}

bool phone_music_button(int id)
{
    if (ph.link != PHONE_ON || id != BIB_BTN_PWR) return false;
    mu_play_pause();
    return true;
}

void phone_track(const char *title, const char *artist, int dur_s, float pos_s, bool playing)
{
    ph.tr.has = title != NULL;
    copy(ph.tr.title, sizeof ph.tr.title, title);
    copy(ph.tr.artist, sizeof ph.tr.artist, artist);
    drawable_only(ph.tr.title), drawable_only(ph.tr.artist);
    ph.tr.dur = dur_s, ph.tr.pos = pos_s, ph.tr.playing = playing, ph.tr.at = lv_tick_get();
    mu_update(NULL);
}

void phone_queue(int shuffle, int repeat)
{
    ph.tr.shuffle = shuffle, ph.tr.repeat = repeat;
    mu_update(NULL);
}

void phone_volume(float v) /* while the finger is on it ours wins: the phone's echoes of the last steps come late */
{
    ph.vol_phone = fmaxf(0, fminf(1, v));
    if (!(mu.vol_until && (int32_t)(mu.vol_until - lv_tick_get()) > 0)) ph.vol = ph.vol_phone;
    mu_update(NULL);
}

/* ================= camera: the phone's shutter, now or after a countdown ================= */

static struct {
    lv_obj_t *scr, *ready, *count, *chips[3], *num, *arc, *hint;
    lv_timer_t *timer, *hint_t;
    int delay, left_ms, total_ms;
    uint32_t start;
} cam = {.delay = 1};
static int (*input_cb)(void); /* does the phone listen to Bib's keys: 1 yes, 0 not yet, -1 not asked (host) */
void phone_on_input(int (*ready)(void)) { input_cb = ready; }

/* Android listens to the shutter's key only once «Ввод» is on for Bib in its Bluetooth settings: say so while it is not */
static void cam_hint(lv_timer_t *t)
{
    (void)t;
    bool off = input_cb && input_cb() == 0;
    lv_label_set_text(cam.hint, off ? th_label(tr(TX_CAMERA_HELP)) : "");
}

static const int cam_delays[3] = {0, 3, 10};

static void cam_chips(void)
{
    for (int i = 0; i < 3; i++) {
        bool on = i == cam.delay;
        lv_obj_set_style_bg_opa(cam.chips[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(cam.chips[i], lv_color_hex(th->accent), 0);
        lv_obj_set_style_border_width(cam.chips[i], on ? 0 : 2, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(cam.chips[i], 0), lv_color_hex(on ? th->bg : th->dim), 0);
    }
}

static void cam_chip(lv_event_t *e)
{
    cam.delay = (int)(intptr_t)lv_event_get_user_data(e);
    cam_chips();
}

static void cam_shoot(void)
{
    send(PHONE_SHUTTER, 0);
    /* one frame of ink over everything: the "flash" */
    lv_obj_t *f = th_box(cam.scr, 0, 0, SCR, SCR, 0, th->text);
    lv_obj_delete_delayed(f, 80);
    voice_say(VOICE_TICK);
}

static void cam_show_count(bool on)
{
    lv_obj_set_flag(cam.ready, LV_OBJ_FLAG_HIDDEN, on);
    lv_obj_set_flag(cam.count, LV_OBJ_FLAG_HIDDEN, !on);
}

static void cam_tick(lv_timer_t *t)
{
    (void)t;
    cam.left_ms = cam.total_ms - (int)lv_tick_elaps(cam.start); /* by the clock: timer ticks can come late */
    if (cam.left_ms <= 0) {
        lv_timer_delete(cam.timer), cam.timer = NULL;
        cam_show_count(false);
        cam_shoot();
        return;
    }
    int sec = (cam.left_ms + 999) / 1000;
    char d[12];
    snprintf(d, sizeof d, "%d", sec);
    lv_label_set_text(cam.num, d);
    lv_arc_set_angles(cam.arc, 0, (lv_value_precise_t)(360 * cam.left_ms / cam.total_ms));
}

static void cam_go(void)
{
    if (cam.timer) return;
    if (!cam_delays[cam.delay]) { cam_shoot(); return; }
    cam.total_ms = cam.left_ms = cam_delays[cam.delay] * 1000;
    cam.start = lv_tick_get();
    cam_show_count(true);
    cam.timer = lv_timer_create(cam_tick, 50, NULL);
    cam_tick(NULL);
}

static void cam_tap(lv_event_t *e)
{
    (void)e;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (hypotf(p.x - SCR / 2, p.y - 176) < 92) cam_go(); /* the shutter itself */
}

void phone_camera_open(lv_obj_t *scr)
{
    ph.app = "camera";
    cam.scr = scr, cam.timer = NULL, cam.hint_t = NULL;
    if (phone_missing(scr, NEED_PHONE, ICON_CAMERA, "camera")) return;
    /* ready: the shutter button (an ink ring round an accent disc) and the timer chips */
    lv_obj_t *r = cam.ready = th_box(scr, 0, 0, SCR, SCR, 0, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    th_header(r, tr(TX_CAMERA), 40);
    lv_obj_t *ring = th_box(r, SCR / 2 - 80, 96, 160, 160, LV_RADIUS_CIRCLE, th->bg);
    lv_obj_set_style_border_width(ring, 6, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(th->text), 0);
    th_box(r, SCR / 2 - 62, 114, 124, 124, LV_RADIUS_CIRCLE, th->accent);
    lv_obj_set_style_text_letter_space(th_text_at(r, th->tiny, th->dim, tr(TX_TIMER), -1, 273), 2, 0);
    lv_obj_t *row = lv_obj_create(r);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 300);
    static const tx_t names[3] = {TX_OFF, TX_3S, TX_10S};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *c = cam.chips[i] = lv_obj_create(row);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(c, 10, 0);
        lv_obj_set_style_pad_ver(c, 4, 0);
        lv_obj_set_style_radius(c, th->radius, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(th->faint), 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, cam_chip, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        th_text(c, th->tiny_bold, th->dim, tr(names[i]));
    }
    cam_chips();
    cam.hint = th_text_at(r, th->tiny, th->accent, "", -1, 334);
    lv_obj_set_style_text_align(cam.hint, LV_TEXT_ALIGN_CENTER, 0);
    cam.hint_t = lv_timer_create(cam_hint, 1000, NULL);
    cam_hint(NULL);
    /* the countdown: one big digit (or two), the ring running out */
    lv_obj_t *k = cam.count = th_box(scr, 0, 0, SCR, SCR, 0, 0);
    lv_obj_set_style_bg_opa(k, LV_OPA_TRANSP, 0);
    th_header(k, tr(TX_CAMERA_TIMER), 92);
    lv_obj_set_y(cam.arc = ring_arc(k, 404, 8), 31);
    cam.num = th_text(k, th->digits, th->text, "");
    lv_obj_align(cam.num, LV_ALIGN_TOP_MID, 0, 150);
    lv_obj_set_style_text_letter_space(th_text_at(k, th->tiny, th->dim, tr(TX_SEC_TO_SHOT), -1, 283), 2, 0);
    cam_show_count(false);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, cam_tap, LV_EVENT_CLICKED, NULL);
}

void phone_camera_close(void)
{
    if (cam.timer) lv_timer_delete(cam.timer), cam.timer = NULL;
    if (cam.hint_t) lv_timer_delete(cam.hint_t), cam.hint_t = NULL;
    ph.app = NULL;
}

bool phone_camera_button(int id)
{
    if (ph.link != PHONE_ON) return false;
    if (id == BIB_BTN_PWR) { cam_go(); return true; }
    if (!cam.timer) return false;
    lv_timer_delete(cam.timer), cam.timer = NULL; /* bottom during the countdown: cancel */
    cam_show_count(false);
    return true;
}

/* ================= the remote: a touchpad for a computer ================= */
/* The finger moves the pointer (faster the quicker it goes), a finger sliding round the rim scrolls, a tap clicks, two
   taps double-click, a tap then a touch that moves drags (the button stays down). The top button is the right click,
   the bottom one goes back, as in every app. */

#define RM_TAP_MS 250    /* a touch shorter than this is a click */
#define RM_DOUBLE_MS 300 /* a second touch this soon after a tap: a double click, or moved, a drag */
#define RM_PAD_GAIN 1.4f /* pointer px per finger px, slowly; up to 4x more for a quick stroke */
#define RM_RIM 150       /* a touch starting outside the circle drawn (140) scrolls */
#define RM_NOTCH 0.21f   /* rad round the rim for one wheel notch */
static struct {
    lv_obj_t *scr, *pad_text, *flash;
    lv_timer_t *flash_t, *click_t; /* click_t: a tap's click, held back in case a second touch makes it a drag */
    bool down;                     /* a finger on the glass */
    bool second, dragging;         /* this touch came right after a tap; the button is held for it */
    uint32_t down_at;
    float fx, fy;                  /* fractions of a px */
    float px, py, travel, angle, notch; /* the finger's last point, how far it went; on the rim, its angle */
    bool rim;
    uint32_t last_at;
} rm;

void phone_on_host(void (*cb)(int, int, int)) { ph.host_cb = cb; }
int phone_host_state(void) { return ph.host; }

void phone_host(int state, uint32_t code)
{
    int was = ph.host;
    if (state == HOST_PAIRING) ph.code = code, ph.pair_host = true, pair_show();
    else if (ph.pair_host) ph.pair_host = false, pair_hide();
    ph.host = state;
    if (was != state && ph.app && !strcmp(ph.app, "remote")) reopen_app();
}

static void host_send(int what, int dx, int dy)
{
    if (ph.host_cb && ph.host == HOST_ON) ph.host_cb(what, dx, dy);
}

static void rm_flash_off(lv_timer_t *t)
{
    (void)t;
    rm.flash_t = NULL;
    lv_label_set_text(rm.flash, "");
}

static void rm_flash(const char *text) /* what the last press did, for a moment */
{
    lv_label_set_text(rm.flash, th_label(text));
    if (rm.flash_t) lv_timer_reset(rm.flash_t);
    else rm.flash_t = lv_timer_create(rm_flash_off, 700, NULL), lv_timer_set_repeat_count(rm.flash_t, 1);
}

static void rm_label(const char *doing) /* in the middle of the pad */
{
    lv_label_set_text(rm.pad_text, th_label(doing));
}

static void rm_click_now(lv_timer_t *t) /* no second touch came: it was a plain click */
{
    (void)t;
    rm.click_t = NULL;
    host_send(HOST_CLICK, 0, 0), rm_flash(tr(TX_CLICK));
}

static void rm_drag(bool on)
{
    if (rm.dragging == on) return;
    rm.dragging = on;
    host_send(on ? HOST_DOWN : HOST_UP, 0, 0);
    rm_label(tr(on ? TX_DRAGGING : TX_TOUCHPAD));
}

/* the finger leads the pointer, or round the rim the page */
static void rm_stroke(void)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    float dx = p.x - rm.px, dy = p.y - rm.py;
    uint32_t ms = lv_tick_elaps(rm.last_at);
    rm.px = (float)p.x, rm.py = (float)p.y, rm.last_at = lv_tick_get();
    rm.travel += fabsf(dx) + fabsf(dy);
    if (rm.rim) { /* round the rim: clockwise, the page goes down */
        if (shell_on_handle() && hypotf(p.x - SCR / 2.0f, p.y - SCR / 2.0f) < 120) { rm.down = false; return; } /* off the rim, into the pad: the pull back */
        float a = atan2f(p.y - SCR / 2.0f, p.x - SCR / 2.0f), da = a - rm.angle;
        if (da > 3.14159f) da -= 6.28318f;
        if (da < -3.14159f) da += 6.28318f;
        rm.angle = a, rm.notch += da / RM_NOTCH;
        int n = (int)rm.notch;
        if (n) host_send(HOST_SCROLL, 0, n), rm.notch -= n;
        return;
    }
    if (rm.second && !rm.dragging && rm.travel > 6) rm_drag(true); /* tapped, then touched and moved: a drag */
    float speed = (fabsf(dx) + fabsf(dy)) / (ms ? ms : 1); /* px per ms */
    float gain = RM_PAD_GAIN * (1 + 3 * fminf(1, speed / 1.5f));
    rm.fx += dx * gain, rm.fy += dy * gain;
    int mx = (int)rm.fx, my = (int)rm.fy;
    if (mx || my) host_send(HOST_MOVE, mx, my), rm.fx -= mx, rm.fy -= my;
}

/* tap: a click (a moment late: a second touch may follow); tap twice: a double click; tap, then touch and hold:
   the button stays down while the hand moves the pointer, and lets go with the finger - drag a window, files */
static void rm_touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSING) {
        if (rm.down) rm_stroke();
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        rm.down = true, rm.down_at = lv_tick_get(), rm.fx = rm.fy = 0;
        rm.second = rm.click_t != NULL;
        if (rm.click_t) lv_timer_delete(rm.click_t), rm.click_t = NULL;
        lv_point_t p;
        lv_indev_get_point(lv_indev_active(), &p);
        rm.px = (float)p.x, rm.py = (float)p.y, rm.last_at = lv_tick_get(), rm.travel = rm.notch = 0;
        rm.rim = hypotf(p.x - SCR / 2.0f, p.y - SCR / 2.0f) > RM_RIM;
        rm.angle = atan2f(p.y - SCR / 2.0f, p.x - SCR / 2.0f);
        rm_label(tr(rm.rim ? TX_SCROLLING : TX_TOUCHPAD));
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        /* a stroke round the rim was the wheel, one that moved was the pointer: neither is a tap */
        bool tap = code == LV_EVENT_RELEASED && lv_tick_elaps(rm.down_at) < RM_TAP_MS && rm.travel < 12 && !rm.rim;
        rm.down = false;
        rm_label(tr(TX_TOUCHPAD));
        if (rm.dragging) rm_drag(false), rm_flash(tr(TX_RELEASED));
        else if (rm.second && tap) host_send(HOST_CLICK, 0, 0), host_send(HOST_CLICK, 0, 0), rm_flash(tr(TX_DOUBLE_CLICK));
        else if (tap) rm.click_t = lv_timer_create(rm_click_now, RM_DOUBLE_MS, NULL), lv_timer_set_repeat_count(rm.click_t, 1);
        rm.second = false;
    }
}

void phone_remote_open(lv_obj_t *scr)
{
    ph.app = "remote";
    memset(&rm, 0, sizeof rm);
    rm.scr = scr;
    if (phone_missing(scr, NEED_BT, ICON_REMOTE, "remote")) return;
    if (ph.host != HOST_ON) { /* how to get a computer here */
        th_header(scr, tr(TX_REMOTE), 40);
        lv_obj_t *img = lv_image_create(scr);
        lv_image_set_src(img, shell_icon(ICON_REMOTE));
        lv_obj_align(img, LV_ALIGN_CENTER, 0, -60);
        lv_obj_t *l = th_text_at(scr, th->tiny, th->dim,
                                 ph.host == HOST_PAIRING ? tr(TX_CHECK_CODE_PC)
                                                         : tr(TX_REMOTE_PAIR_HELP),
                                 -1, 260);
        lv_obj_set_style_text_line_space(l, 4, 0);
        return;
    }
    int pad_r = 140; /* inside moves the pointer, outside it scrolls */
    lv_obj_t *pad = th_box(scr, SCR / 2 - pad_r, SCR / 2 - pad_r, 2 * pad_r, 2 * pad_r, LV_RADIUS_CIRCLE, th->bg);
    lv_obj_set_style_bg_opa(pad, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(pad, 6, 0);
    lv_obj_set_style_border_color(pad, lv_color_hex(th->faint), 0);
    lv_obj_remove_flag(pad, LV_OBJ_FLAG_CLICKABLE);
    rm.pad_text = th_text_at(scr, th->small, th->dim, "", -1, SCR / 2 - 30);
    lv_obj_set_style_text_align(rm.pad_text, LV_TEXT_ALIGN_CENTER, 0);
    rm.flash = th_text_at(scr, th->body, th->text, "", -1, SCR / 2 + 30);
    rm_label(tr(TX_TOUCHPAD));
    lv_obj_set_style_text_line_space(th_text_at(scr, th->tiny, th->dim, tr(TX_REMOTE_HELP), -1, 368), 4, 0);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(scr, rm_touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, rm_touch, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(scr, rm_touch, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(scr, rm_touch, LV_EVENT_PRESS_LOST, NULL);
}

void phone_remote_close(void)
{
    if (rm.flash_t) lv_timer_delete(rm.flash_t), rm.flash_t = NULL;
    if (rm.click_t) lv_timer_delete(rm.click_t), rm.click_t = NULL;
    if (rm.dragging) rm_drag(false); /* never leave the computer's button held */
    rm.scr = NULL, rm.down = false;
    ph.app = NULL;
}

bool phone_remote_button(int id) /* top: the right click (nothing with no computer); bottom: back */
{
    if (ph.host != HOST_ON || id != BIB_BTN_PWR) return false;
    host_send(HOST_RIGHT, 0, 0), rm_flash(tr(TX_RIGHT_CLICK));
    return true;
}

/* ================= Bluetooth: the switch, and the page behind it (who is connected, forgetting everyone) ================= */

static struct {
    void (*query)(phone_bt_t *);
    void (*act)(int);
    lv_obj_t *sw, *sw_word, *title[3], *line[3], *name, *forget;
    lv_timer_t *timer;
    uint32_t forget_at; /* the first tap on "забыть всё": a second within 3 s does it */
} bt;
static bool bt_off;

void phone_on_bt(void (*query)(phone_bt_t *), void (*act)(int)) { bt.query = query, bt.act = act; }
bool phone_bt_on(void) { return !bt_off; }
const char *phone_bt_name(void)
{
    static phone_bt_t s;
    s.name[0] = 0;
    if (bt.query) bt.query(&s);
    return s.name;
}
void phone_set_bt(bool on)
{
    if (on == !bt_off) return;
    bt_off = !on;
    if (bt.act) bt.act(on ? BT_ON : BT_OFF);
}

static void bt_row(int row, const char *line, bool good)
{
    lv_obj_set_style_text_color(bt.title[row], lv_color_hex(good ? th->text : th->dim), 0);
    lv_label_set_text(bt.line[row], th_label(line));
}

static void bt_update(lv_timer_t *t)
{
    (void)t;
    phone_bt_t s = {0};
    if (bt.query) bt.query(&s);
    const phone_peer_t *by[PEER_UNKNOWN + 1] = {0};
    for (int i = 0; i < s.n; i++)
        if (s.peer[i].role >= 0 && s.peer[i].role <= PEER_UNKNOWN) by[s.peer[i].role] = &s.peer[i];
    const phone_peer_t *p = by[PEER_PHONE], *app = by[PEER_APP], *pc = by[PEER_COMPUTER];
    bool ready = p && p->encrypted && p->ready;
    if (p) bt_row(0, tr(!ready ? TX_IPHONE_CONNECTING : p->ancs ? TX_IPHONE_ON : TX_IPHONE_NO_NOTES), ready);
    else bt_row(0, tr(app ? TX_APP_CONNECTED : TX_NOT_CONNECTED), app != NULL);
    bt_row(1, tr(!pc ? TX_NOT_CONNECTED : pc->encrypted ? TX_CONNECTED : TX_CONNECTING), pc && pc->encrypted);
    char text[64];
    bool near = friend_line(text, sizeof text);
    bt_row(2, text, near);
    bool on = phone_bt_on();
    lv_obj_set_style_bg_color(bt.sw, lv_color_hex(on ? 0x0A84FF : th->panel), 0);
    lv_obj_set_style_text_color(bt.sw_word, lv_color_hex(on ? th->bg : th->text), 0);
    lv_label_set_text(bt.sw_word, th_label(tr(on ? TX_SWITCHED_ON : TX_SWITCHED_OFF)));
    snprintf(text, sizeof text, "%s %s", th_label(tr(TX_NAME)), s.name);
    lv_label_set_text(bt.name, text); /* the name itself keeps its case */
    if (bt.forget_at && lv_tick_elaps(bt.forget_at) > 3000)
        bt.forget_at = 0, lv_label_set_text(lv_obj_get_child(bt.forget, 0), th_label(tr(TX_FORGET_ALL)));
}

static void bt_switch(lv_event_t *e)
{
    (void)e;
    phone_set_bt(!phone_bt_on());
    apps_save();
    bt_update(NULL);
}

static void bt_forget(lv_event_t *e)
{
    (void)e;
    if (!bt.forget_at) { bt.forget_at = lv_tick_get() | 1; lv_label_set_text(lv_obj_get_child(bt.forget, 0), th_label(tr(TX_SURE))); return; }
    bt.forget_at = 0;
    lv_label_set_text(lv_obj_get_child(bt.forget, 0), th_label(tr(TX_FORGET_ALL)));
    if (bt.act) bt.act(BT_FORGET_ALL);
}

void phone_bt_open(lv_obj_t *scr)
{
    bt.forget_at = 0;
    th_header(scr, "bluetooth", 40);
    bt.sw = th_box(scr, SCR / 2 - 90, 76, 180, 44, th->radius ? 22 : 0, th->panel);
    lv_obj_add_flag(bt.sw, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bt.sw, bt_switch, LV_EVENT_CLICKED, NULL);
    bt.sw_word = th_text(bt.sw, th->small, th->text, "");
    lv_obj_center(bt.sw_word);
    static const tx_t who[3] = {TX_PHONE, TX_COMPUTER, TX_FRIEND_LC};
    for (int r = 0; r < 3; r++) {
        bt.title[r] = th_text_at(scr, th->small, th->dim, tr(who[r]), 66, 134 + r * 58);
        lv_obj_t *l = bt.line[r] = th_text_at(scr, th->tiny, th->dim, "", 66, 160 + r * 58);
        lv_obj_set_size(l, 360, lv_font_get_line_height(th->tiny)), lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    }
    bt.name = th_text_at(scr, th->tiny, th->dim, "", -1, 312);
    bt.forget = th_button_at(scr, SCR / 2 - 95, 346, 190, tr(TX_FORGET_ALL), false, bt_forget);
    bt_update(NULL);
    bt.timer = lv_timer_create(bt_update, 1000, NULL);
}

void phone_bt_close(void)
{
    if (bt.timer) lv_timer_delete(bt.timer), bt.timer = NULL;
}

/* ================= what is missing: shown in place of a page that cannot work ================= */
/* Bluetooth switched off (with a button that switches it on), nobody connected, or not the phone it needs. It looks
   again twice a second and opens the page anew once what it says is no longer so. */

static bool app_here(void)
{
    phone_bt_t s = {0};
    if (bt.query) bt.query(&s);
    for (int i = 0; i < s.n; i++)
        if (s.peer[i].role == PEER_APP) return true;
    return false;
}

static const char *missing(int need) /* NULL: nothing */
{
    if (!phone_bt_on()) return tr(TX_BT_IS_OFF);
    if (need == NEED_APP) return app_here() ? NULL : tr(TX_NEED_ANDROID);
    if (need == NEED_BT || ph.link == PHONE_ON) return NULL;
    if (ph.link == PHONE_PAIRING) return tr(TX_PAIRING);
    return tr(TX_NO_PHONE);
}

typedef struct { int need; const char *id, *shown; lv_timer_t *timer; } missing_t;

static void missing_watch(lv_timer_t *t)
{
    missing_t *m = lv_timer_get_user_data(t);
    if (missing(m->need) == m->shown || strcmp(shell_where(), m->id)) return;
    lv_timer_delete(t), m->timer = NULL; /* once: the old screen stays a moment while the new one slides in */
    shell_open(m->id);
}

static void missing_gone(lv_event_t *e)
{
    missing_t *m = lv_event_get_user_data(e);
    if (m->timer) lv_timer_delete(m->timer);
    lv_free(m);
}

static void missing_switch(lv_event_t *e)
{
    (void)e;
    phone_set_bt(true);
    apps_save();
}

bool phone_missing(lv_obj_t *scr, int need, int icon, const char *id)
{
    const char *why = missing(need);
    missing_t *m = why ? lv_malloc(sizeof *m) : NULL;
    if (!m) return false;
    lv_obj_t *box = lv_obj_create(scr); /* its end is the timer's too */
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, SCR, SCR);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    *m = (missing_t){need, id, why, lv_timer_create(missing_watch, 500, m)};
    lv_obj_add_event_cb(box, missing_gone, LV_EVENT_DELETE, m);
    lv_obj_t *img = lv_image_create(box);
    lv_image_set_src(img, shell_icon(phone_bt_on() ? icon : ICON_BT));
    lv_obj_align(img, LV_ALIGN_CENTER, 0, -60);
    lv_obj_t *l = th_text(box, th->small, th->dim, why);
    lv_obj_set_style_text_line_space(l, 4, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 70);
    if (!phone_bt_on()) th_button_at(box, SCR / 2 - 85, 340, 170, tr(TX_TURN_ON), true, missing_switch);
    return true;
}

/* ================= find the phone: only the Android app can ring it ================= */
/* A tap or the top button calls it; the app answers ("findack") or it is not there. Again: stop. */

enum { FIND_IDLE, FIND_CALLING, FIND_RINGING, FIND_NOAPP };
static struct { lv_obj_t *button, *word, *note; lv_timer_t *timer; int state; uint32_t since; } fd;

static void find_show(int state)
{
    fd.state = state, fd.since = lv_tick_get();
    if (!fd.button) return;
    static const tx_t note[] = {TX_FIND_WILL_RING, TX_FIND_CALLING, TX_FIND_RINGING, TX_FIND_NO_APP};
    const char *word = state == FIND_IDLE ? tr(TX_FIND_CALL) : state == FIND_CALLING ? "..."
                       : tr(state == FIND_RINGING ? TX_FIND_STOP : TX_FIND_AGAIN);
    lv_label_set_text(fd.word, th_label(word));
    lv_label_set_text(fd.note, th_label(tr(note[state])));
    lv_obj_set_style_bg_color(fd.button, lv_color_hex(state == FIND_RINGING ? 0xFF453A : th->accent), 0);
}

static void find_press(void)
{
    if (fd.state == FIND_CALLING || fd.state == FIND_RINGING) send(PHONE_FIND_STOP, 0), find_show(FIND_IDLE);
    else find_show(FIND_CALLING), send(PHONE_FIND_PHONE, 0); /* shown first: a pretend phone answers at once */
}

static void find_tapped(lv_event_t *e) { (void)e; find_press(); }

static void find_clock(lv_timer_t *t)
{
    (void)t;
    uint32_t for_ms = lv_tick_elaps(fd.since);
    if (fd.state == FIND_CALLING && for_ms > 4000) find_show(FIND_NOAPP);
    if (fd.state == FIND_RINGING && for_ms > 30000) find_show(FIND_IDLE); /* the phone gives up then too */
}

void phone_find_open(lv_obj_t *scr)
{
    if (phone_missing(scr, NEED_APP, ICON_FIND, "find")) return;
    th_header(scr, tr(TX_FIND_TITLE), 56);
    fd.button = th_box(scr, (SCR - 200) / 2, 128, 200, 200, th->radius ? LV_RADIUS_CIRCLE : 0, th->accent);
    lv_obj_add_flag(fd.button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(fd.button, find_tapped, LV_EVENT_CLICKED, NULL);
    fd.word = th_text(fd.button, th->body, 0x000000, "");
    lv_obj_center(fd.word);
    fd.note = th_text(scr, th->small, th->dim, "");
    lv_obj_set_style_text_align(fd.note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(fd.note, LV_ALIGN_TOP_MID, 0, 352);
    fd.timer = lv_timer_create(find_clock, 250, NULL);
    find_show(FIND_IDLE);
}

void phone_find_close(void) /* the phone goes on ringing: it may be what is being looked for */
{
    if (fd.timer) lv_timer_delete(fd.timer);
    fd.timer = NULL, fd.button = fd.word = fd.note = NULL, fd.state = FIND_IDLE;
}

bool phone_find_button(int id)
{
    if (id != BIB_BTN_PWR) return false;
    if (fd.button) find_press(); /* not over the notice */
    return true;
}

void phone_find_ack(void) { if (fd.state == FIND_CALLING || fd.state == FIND_NOAPP) find_show(FIND_RINGING); }
void phone_find_over(void) { if (fd.state != FIND_IDLE) find_show(FIND_IDLE); }
void phone_found(void) { send(PHONE_FOUND, 0); }
void phone_list_tick(uint32_t id, bool done) { send(done ? PHONE_LIST_DONE : PHONE_LIST_UNDONE, id); }
void phone_drawable_only(char *s) { drawable_only(s); }
const char *phone_find_state(void)
{
    static const char *const names[] = {"idle", "calling", "ringing", "noapp"};
    return names[fd.state];
}

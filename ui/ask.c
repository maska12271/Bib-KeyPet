/* «Спросить»: see ask.h. A finger held on the screen records; let go, and the recording goes to the phone. Bib thinks
   until the question and the answer come back; they are read by dragging, and a finger held still asks again. */
#include "ask.h"
#include "mic.h"
#include "doodle.h"
#include "phone.h"
#include "bib.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define MIN_SAMPLES (ASK_RATE * 4 / 10) /* shorter is a tap, not a question */
#define WAIT_MS 30000                   /* the phone has this long to understand */
#define THINK_MS 40000                  /* and then to bring the answer */
#define ANSWER_BYTES 2048               /* 2 KB and up goes to PSRAM */
#define CIRCLE 220
#define EYES 240                        /* the thinking face */
#define TEXT_W 340
#define FOOT 390                        /* a typed line is kept above this: the round edge */
#define SAY_MAX (ASK_RATE / 2 * 45)     /* bytes: 45 s of speech */
#define SAY_LEAD ASK_RATE               /* bytes in before the first sound: two seconds */
#define SAY_WAIT_MS 10000               /* the phone has this long to begin */

enum { A_IDLE, A_REC, A_WAIT, A_THINK, A_HEARD, A_ANSWER, A_ERROR };
static const char *const state_name[] = {"idle", "rec", "wait", "think", "heard", "answer", "error"};

static struct {
    bool (*send)(const uint8_t *, int, int);
    lv_obj_t *scr, *circle, *inside, *title, *hint, *level;
    lv_obj_t *eyes, *asked;                /* while waiting: the thinking face, the question under it */
    lv_obj_t *box, *q, *a, *from, *again;  /* the question, the answer and where it is from, scrolled */
    lv_obj_t *cover[2];                    /* over what of the answer is not typed yet: the line's rest, the lines below */
    lv_draw_buf_t *pic[2];                 /* the thinking face looks one way, then another */
    lv_timer_t *t;
    int16_t *pcm;    /* the recording, while the app is open */
    uint8_t *adpcm;  /* what was sent: kept, the host may still be sending it after the app closed */
    int state, before, samples;
    bool from_box, coming; /* recording began on the text; an answer will follow the question */
    bool follow;           /* the text scrolls after the typing, until a finger takes it */
    int typed;             /* how many bytes of the answer are uncovered */
    uint32_t since;
    char said[320], why[160], site[64]; /* site: where a searched answer was found */
    char *answer;
} ak;

/* ---------- IMA ADPCM: 4 bits a sample, a step size that follows the signal ---------- */
static const int16_t steps[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
    1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132,
    7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t index_step[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

void ask_adpcm(const int16_t *in, int n, uint8_t *out)
{
    int pred = 0, index = 0;
    for (int i = 0; i < n; i++) {
        int step = steps[index], diff = in[i] - pred, code = 0;
        if (diff < 0) code = 8, diff = -diff;
        int delta = step >> 3;
        if (diff >= step) code |= 4, diff -= step, delta += step;
        step >>= 1;
        if (diff >= step) code |= 2, diff -= step, delta += step;
        step >>= 1;
        if (diff >= step) code |= 1, delta += step;
        pred += code & 8 ? -delta : delta;
        pred = pred > 32767 ? 32767 : pred < -32768 ? -32768 : pred;
        index += index_step[code & 7];
        index = index < 0 ? 0 : index > 88 ? 88 : index;
        if (i & 1) out[i / 2] |= (uint8_t)(code << 4);
        else out[i / 2] = (uint8_t)code;
    }
}

static void normalize(int16_t *s, int n) /* the voice up to about -2 dBFS at its loudest, at most 8x */
{
    int peak = 1;
    for (int i = 0; i < n; i++) peak = abs(s[i]) > peak ? abs(s[i]) : peak;
    float g = 26000.0f / peak;
    g = g > 8 ? 8 : g;
    if (g <= 1.05f) return;
    for (int i = 0; i < n; i++) s[i] = (int16_t)(s[i] * g);
}

/* ---------- the answer read aloud: the phone's voice comes in as ADPCM and plays as it comes ---------- */
enum { SAY_OFF, SAY_ASKED, SAY_ON, SAY_FAILED };
static struct {
    void (*ask)(bool);
    uint8_t *data;          /* kept once there: the speaker's task reads it */
    volatile int total, have;
    int at, pred, index, starved; /* the speaker's side: samples played, the decoder, samples waited for */
    bool gap;               /* told to send again from have */
    int state;
    uint32_t since;
    char why[96];
    lv_obj_t *pill;
} say;

static bool say_next(int16_t *out) /* the speaker's task */
{
    int byte = say.at / 2, lead = say.total < SAY_LEAD ? say.total : SAY_LEAD;
    if (byte >= say.total) return false;
    if (byte >= say.have || (!say.at && say.have < lead)) {
        *out = 0;
        return ++say.starved < ASK_RATE * 5; /* five seconds of nothing: the link is gone */
    }
    say.starved = 0;
    int code = say.data[byte] >> (say.at & 1 ? 4 : 0) & 15, step = steps[say.index], delta = step >> 3;
    if (code & 4) delta += step;
    if (code & 2) delta += step >> 1;
    if (code & 1) delta += step >> 2;
    say.pred += code & 8 ? -delta : delta;
    say.pred = say.pred > 32767 ? 32767 : say.pred < -32768 ? -32768 : say.pred;
    say.index += index_step[code & 7];
    say.index = say.index < 0 ? 0 : say.index > 88 ? 88 : say.index;
    say.at++;
    *out = (int16_t)say.pred;
    return true;
}

int ask_say_data(const uint8_t *p, int n)
{
    if (say.state != SAY_ON || n <= 4) return -1;
    int at = (int)(p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24), len = n - 4;
    if (at != say.have) {
        if (say.gap || at < say.have) return -1;
        say.gap = true;
        return say.have;
    }
    if (len > say.total - at) len = say.total - at;
    if (len > 0) memcpy(say.data + at, p + 4, (size_t)len), say.have = at + len, say.gap = false;
    return -1;
}

static void say_show(void) /* the line at the top of an answer: that it can be heard, what the voice is doing */
{
    if (!say.pill) return;
    bool on = ak.state == A_ANSWER && say.ask;
    lv_obj_set_flag(say.pill, LV_OBJ_FLAG_HIDDEN, !on);
    if (on) lv_label_set_text(say.pill, th_label(say.state == SAY_ASKED ? "…" : say.state == SAY_ON ? tr(TX_ASK_TAP_STOP)
                                                 : say.state == SAY_FAILED ? say.why : tr(TX_ASK_TAP_LISTEN)));
}

static void say_stop(void)
{
    if (say.state == SAY_OFF) return;
    voice_stream(NULL);
    if (say.state != SAY_FAILED && say.ask) say.ask(false);
    say.state = SAY_OFF;
    say_show();
}

static void say_failed(const char *why)
{
    voice_stream(NULL);
    say.state = SAY_FAILED, say.since = lv_tick_get();
    snprintf(say.why, sizeof say.why, "%s", why);
    phone_drawable_only(say.why);
    say_show();
}

static void say_tapped(void)
{
    if (say.state == SAY_ASKED || say.state == SAY_ON) { say_stop(); return; }
    if (!say.ask) return;
    if (voice_volume() <= 0) { say_failed(tr(TX_ASK_VOLUME_OFF)); return; }
    say.state = SAY_ASKED, say.since = lv_tick_get();
    say_show();
    say.ask(true);
}

static void say_line(const char *line) /* "say <bytes>", "nosay <why>" */
{
    if (say.state != SAY_ASKED) return;
    if (!strncmp(line, "nosay ", 6)) { say_failed(line + 6); return; }
    int bytes = atoi(line + 4);
    if (bytes <= 0) return;
    if (!say.data) say.data = malloc(SAY_MAX); /* PSRAM on the board */
    if (!say.data) { say_stop(); return; }
    say.total = bytes > SAY_MAX ? SAY_MAX : bytes;
    say.have = say.at = say.pred = say.index = say.starved = 0, say.gap = false;
    say.state = SAY_ON;
    say_show();
    voice_stream(say_next);
}

static void say_tick(void)
{
    if (say.state == SAY_ON && !voice_streaming()) say_stop(); /* said, or cut off */
    if (say.state == SAY_ASKED && lv_tick_elaps(say.since) > SAY_WAIT_MS) say_failed(tr(TX_ASK_PHONE_SILENT));
    if (say.state == SAY_FAILED && lv_tick_elaps(say.since) > 3000) say.state = SAY_OFF, say_show();
}

/* ---------- the screen ---------- */
static bool waiting(void) { return ak.state == A_WAIT || ak.state == A_THINK; }
static bool reading(void) { return ak.state >= A_HEARD; }

static void quoted(lv_obj_t *label, const char *text)
{
    char s[340];
    snprintf(s, sizeof s, "«%s»", text);
    lv_label_set_text(label, s);
}

/* The answer is laid out whole and uncovered a word at a time: no line moves, and only the new word is drawn. */
static void uncover(void)
{
    bool more = ak.state == A_ANSWER && ak.answer[ak.typed];
    for (int i = 0; i < 2; i++) lv_obj_set_flag(ak.cover[i], LV_OBJ_FLAG_HIDDEN, !more);
    lv_obj_set_style_text_opa(ak.from, more ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_text_opa(ak.again, more ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    if (ak.state != A_ANSWER) return;
    int letters = 0;
    for (int i = 0; i < ak.typed; i++) letters += (ak.answer[i] & 0xC0) != 0x80;
    lv_point_t p;
    lv_label_get_letter_pos(ak.a, letters, &p);
    int line = lv_font_get_line_height(th->body), below = lv_obj_get_height(ak.a) - p.y - line;
    if (more) {
        int x = ak.typed ? p.x : 0;
        lv_obj_set_pos(ak.cover[0], x, p.y), lv_obj_set_size(ak.cover[0], TEXT_W - x, line);
        lv_obj_set_pos(ak.cover[1], 0, p.y + line), lv_obj_set_size(ak.cover[1], TEXT_W, below > 0 ? below : 0);
    }
    if (ak.follow && ak.typed) {
        lv_area_t at;
        lv_obj_get_coords(ak.a, &at);
        int over = at.y1 + p.y + line - FOOT;
        if (over > 0) lv_obj_scroll_by(ak.box, 0, -over, LV_ANIM_ON);
    }
}

/* the question (dim) and what came of it: in the middle if they are short, from near the top if not */
static void lay_out(void)
{
    bool q = ak.state != A_HEARD && *ak.said;
    lv_obj_set_flag(ak.q, LV_OBJ_FLAG_HIDDEN, !q);
    if (q) quoted(ak.q, ak.said);
    if (ak.state == A_HEARD) quoted(ak.a, ak.said);
    else lv_label_set_text(ak.a, ak.state == A_ANSWER ? ak.answer : ak.why);
    bool from = ak.state == A_ANSWER && *ak.site;
    lv_obj_set_flag(ak.from, LV_OBJ_FLAG_HIDDEN, !from);
    if (from) lv_label_set_text(ak.from, ak.site);
    lv_obj_set_style_text_color(ak.a, lv_color_hex(ak.state == A_ERROR && !q ? th->dim : th->text), 0);
    lv_obj_set_style_pad_top(ak.box, 0, 0);
    lv_obj_update_layout(ak.box);
    int h = lv_obj_get_height(ak.a) + (q ? lv_obj_get_height(ak.q) + 20 : 0) + (from ? lv_obj_get_height(ak.from) + 20 : 0);
    int top = (SCR - h) / 2 - 10;
    lv_obj_set_style_pad_top(ak.box, top < 76 ? 76 : top, 0);
    lv_obj_set_style_margin_top(ak.again, 0, 0);
    lv_obj_scroll_to_y(ak.box, 0, LV_ANIM_OFF);
    lv_obj_update_layout(ak.box);
    lv_area_t box, hint;
    lv_obj_get_coords(ak.box, &box), lv_obj_get_coords(ak.again, &hint);
    int y = hint.y1 - box.y1; /* where on the screen: the padding above counted */
    if (y + lv_obj_get_height(ak.again) > 420 && y < SCR) /* the round edge would slice it: below the screen then */
        lv_obj_set_style_margin_top(ak.again, SCR - y, 0), lv_obj_update_layout(ak.box);
    uncover();
}

static void paint(void)
{
    if (!ak.scr) return;
    bool rec = ak.state == A_REC, circle = rec || ak.state == A_IDLE, held = rec && ak.from_box;
    lv_obj_set_flag(ak.title, LV_OBJ_FLAG_HIDDEN, !circle);
    lv_obj_set_flag(ak.circle, LV_OBJ_FLAG_HIDDEN, !circle);
    lv_obj_set_flag(ak.level, LV_OBJ_FLAG_HIDDEN, !rec);
    lv_obj_set_style_bg_color(ak.circle, lv_color_hex(rec ? (th->accent) : th->panel), 0);
    lv_obj_set_style_text_color(ak.inside, lv_color_hex(rec ? th->bg : th->text), 0);
    char t[48];
    if (rec) snprintf(t, sizeof t, "0:%02d", ak.samples / ASK_RATE);
    lv_label_set_text(ak.inside, th_label(rec ? t : tr(TX_ASK_HOLD)));

    if (ak.eyes) lv_obj_set_flag(ak.eyes, LV_OBJ_FLAG_HIDDEN, !waiting());
    lv_obj_set_flag(ak.asked, LV_OBJ_FLAG_HIDDEN, ak.state != A_THINK);
    if (ak.state == A_THINK) quoted(ak.asked, ak.said);

    /* the text stays under the finger that began a new question on it, so that it gets the release */
    lv_obj_set_flag(ak.box, LV_OBJ_FLAG_HIDDEN, !reading() && !held);
    lv_obj_set_flag(ak.box, LV_OBJ_FLAG_SCROLLABLE, !held);
    lv_obj_set_flag(ak.a, LV_OBJ_FLAG_HIDDEN, held);
    lv_obj_set_flag(ak.again, LV_OBJ_FLAG_HIDDEN, held);
    if (held) lv_obj_add_flag(ak.from, LV_OBJ_FLAG_HIDDEN);
    if (held) lv_obj_add_flag(ak.q, LV_OBJ_FLAG_HIDDEN);
    if (reading()) lay_out();
    say_show();

    lv_label_set_text(ak.hint, th_label(rec ? tr(TX_ASK_RELEASE) : ak.state == A_WAIT ? tr(TX_ASK_LISTENING)
                                        : ak.state == A_THINK ? tr(TX_ASK_THINKING) : ""));
}

/* looking up to one side, then the other, while waiting; made on the LVGL task (the face renderer), kept while the app is open */
static void think_face(void)
{
    lv_color_format_t cf = lv_display_get_color_format(NULL) == LV_COLOR_FORMAT_RGB565_SWAPPED ? LV_COLOR_FORMAT_RGB565_SWAPPED
                                                                                               : LV_COLOR_FORMAT_RGB565;
    for (int i = 0; i < 2; i++) {
        if (ak.pic[i]) continue;
        ak.pic[i] = lv_draw_buf_create(EYES, EYES, cf, 0);
        if (ak.pic[i]) bib_portrait_look(BIB_CURIOUS, (uint16_t *)ak.pic[i]->data, EYES, i ? 0.45f : -0.45f, -0.45f);
    }
    if (ak.eyes || !ak.pic[0] || !ak.pic[1]) return;
    ak.eyes = lv_image_create(ak.scr);
    lv_image_set_src(ak.eyes, ak.pic[0]);
    lv_obj_set_pos(ak.eyes, SCR / 2 - EYES / 2, 30);
    lv_obj_move_background(ak.eyes);
}

static void finish(void) /* the finger lifted, or the time is up: off it goes */
{
    mic_record(NULL, 0);
    int n = ak.samples & ~1;
    if (n < MIN_SAMPLES) {
        ak.state = ak.before; /* back to what was there */
        paint();
        if (ak.state == A_IDLE) lv_label_set_text(ak.hint, th_label(tr(TX_ASK_KEEP_HOLDING)));
        return;
    }
    normalize(ak.pcm, n);
    if (!ak.adpcm) ak.adpcm = lv_malloc(ASK_RATE * ASK_MAX_S / 2);
    if (!ak.adpcm) return;
    ask_adpcm(ak.pcm, n, ak.adpcm);
    ak.said[0] = 0, ak.answer[0] = 0, ak.site[0] = 0, ak.coming = false;
    if (!ak.send || !ak.send(ak.adpcm, n / 2, n)) {
        ak.state = A_ERROR;
        snprintf(ak.why, sizeof ak.why, "%s", tr(TX_ASK_NEED_APP));
    } else {
        think_face();
        ak.state = A_WAIT, ak.since = lv_tick_get();
        voice_say(VOICE_HM);
    }
    paint();
}

static void fail(const char *why)
{
    ak.state = A_ERROR;
    snprintf(ak.why, sizeof ak.why, "%s", why);
    phone_drawable_only(ak.why);
    paint();
}

static void tick(lv_timer_t *t)
{
    (void)t;
    say_tick();
    if (ak.state == A_REC) {
        ak.samples = mic_recorded();
        float db = mic_db(); /* the level: 40 dB nothing, 85 a shout */
        int w = (int)((db - 40) * 4);
        lv_obj_set_width(ak.level, w < 4 ? 4 : w > 180 ? 180 : w);
        if (ak.samples >= ASK_RATE * ASK_MAX_S) finish();
        else {
            char s[16];
            snprintf(s, sizeof s, "0:%02d", ak.samples / ASK_RATE);
            lv_label_set_text(ak.inside, s);
        }
        return;
    }
    if (ak.state == A_ANSWER && ak.answer[ak.typed]) { /* the next word */
        const char *c = ak.answer + ak.typed;
        c += strspn(c, " ");
        c += strcspn(c, " ");
        ak.typed = (int)(c - ak.answer);
        uncover();
    }
    if (!waiting()) return;
    if (lv_tick_elaps(ak.since) > (ak.state == A_WAIT ? WAIT_MS : THINK_MS)) {
        fail(tr(ak.state == A_WAIT ? TX_ASK_PHONE_SILENT : TX_ASK_NO_ANSWER));
    } else if (ak.eyes) {
        const void *look = ak.pic[(lv_tick_get() / 900) & 1];
        if (lv_image_get_src(ak.eyes) != look) lv_image_set_src(ak.eyes, look);
    }
}

static void touch(lv_event_t *e)
{
    if (shell_on_handle()) return; /* the way back, no question */
    lv_event_code_t code = lv_event_get_code(e);
    bool on_box = lv_event_get_current_target(e) == ak.box; /* on the text a drag scrolls: only a held finger asks */
    if (code == LV_EVENT_PRESSED && on_box) ak.follow = false;
    if (code == LV_EVENT_SHORT_CLICKED && on_box && ak.state == A_ANSWER) say_tapped(); /* a tap: read it aloud, or stop */
    if (code == (on_box ? LV_EVENT_LONG_PRESSED : LV_EVENT_PRESSED) && ak.state != A_REC && !waiting() && ak.pcm && ak.answer) {
        say_stop();
        ak.before = ak.state, ak.from_box = on_box;
        if (ak.state == A_ANSWER) ak.typed = (int)strlen(ak.answer); /* back to it, it is all there */
        ak.state = A_REC, ak.samples = 0;
        mic_record(ak.pcm, ASK_RATE * ASK_MAX_S);
        lv_obj_set_width(ak.level, 4);
        paint();
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && ak.state == A_REC) {
        ak.samples = mic_recorded();
        finish();
    }
}

static void listen_touch(lv_obj_t *o)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(o, touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, touch, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_add_event_cb(o, touch, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(o, touch, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, touch, LV_EVENT_PRESS_LOST, NULL);
}

void ask_on_send(bool (*send)(const uint8_t *, int, int)) { ak.send = send; }
void ask_on_say(void (*cb)(bool)) { say.ask = cb; }

void ask_line(const char *line)
{
    if (!strncmp(line, "say ", 4) || !strncmp(line, "nosay ", 6)) {
        if (ak.scr && ak.state == A_ANSWER) say_line(line);
        return;
    }
    if (!ak.scr || !waiting()) return; /* nobody is waiting for it any more */
    if (!strcmp(line, "think")) {
        ak.coming = true;
    } else if (!strncmp(line, "heard ", 6) && ak.state == A_WAIT) {
        snprintf(ak.said, sizeof ak.said, "%s", line[6] ? line + 6 : "…");
        phone_drawable_only(ak.said);
        ak.state = ak.coming ? A_THINK : A_HEARD, ak.since = lv_tick_get();
        if (!ak.coming) voice_say(VOICE_HAPPY);
        paint();
    } else if (!strncmp(line, "part ", 5) && ak.state == A_THINK) {
        size_t have = strlen(ak.answer), n = strlen(line + 5);
        if (have + n < ANSWER_BYTES) memcpy(ak.answer + have, line + 5, n + 1); /* whole pieces only */
        ak.since = lv_tick_get();
    } else if (!strcmp(line, "done") && ak.state == A_THINK) {
        char *mark = strstr(ak.answer, " ¦ "); /* " ¦ <site>": the source, on its own line */
        if (mark) {
            snprintf(ak.site, sizeof ak.site, "%s", mark + 4);
            phone_drawable_only(ak.site);
            *mark = 0;
        }
        phone_drawable_only(ak.answer); /* whole, not by pieces: it would eat the spaces between them */
        if (!*ak.answer) {
            fail(tr(TX_ASK_EMPTY));
            return;
        }
        ak.state = A_ANSWER, ak.typed = 0, ak.follow = true;
        voice_say(VOICE_HAPPY);
        paint();
    } else if (!strncmp(line, "error ", 6)) {
        fail(line + 6);
    }
}

void ask_open(lv_obj_t *scr)
{
    if (phone_missing(scr, NEED_APP, ICON_ASK, "ask")) return;
    ak.scr = scr;
    ak.state = A_IDLE, ak.samples = 0;
    if (!ak.pcm) ak.pcm = lv_malloc(ASK_RATE * ASK_MAX_S * sizeof *ak.pcm); /* 256 KB: PSRAM on the board */
    if (!ak.answer) ak.answer = lv_malloc(ANSWER_BYTES);
    if (ak.answer) ak.answer[0] = 0;
    ak.title = th_text_at(scr, th->small, th->dim, tr(TX_ASK_TITLE), -1, 40);
    ak.circle = th_box(scr, SCR / 2 - CIRCLE / 2, SCR / 2 - CIRCLE / 2 - 10, CIRCLE, CIRCLE, LV_RADIUS_CIRCLE, th->panel);
    lv_obj_remove_flag(ak.circle, LV_OBJ_FLAG_CLICKABLE);
    ak.inside = th_text(ak.circle, th->body, th->text, "");
    lv_obj_set_style_text_align(ak.inside, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(ak.inside);
    ak.level = th_box(scr, SCR / 2 - 90, 352, 4, 8, 4, th->accent);
    lv_obj_remove_flag(ak.level, LV_OBJ_FLAG_CLICKABLE);
    ak.asked = th_text(scr, th->body, th->dim, "");
    lv_obj_set_size(ak.asked, TEXT_W, 3 * lv_font_get_line_height(th->body));
    lv_label_set_long_mode(ak.asked, LV_LABEL_LONG_DOT);
    lv_obj_align(ak.asked, LV_ALIGN_TOP_MID, 0, 250);
    ak.hint = th_text_at(scr, th->tiny, th->dim, "", -1, 384);

    ak.box = lv_obj_create(scr);
    lv_obj_remove_style_all(ak.box);
    lv_obj_set_size(ak.box, SCR, SCR);
    lv_obj_set_flex_flow(ak.box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ak.box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(ak.box, 20, 0);
    lv_obj_set_style_pad_bottom(ak.box, 76, 0);
    lv_obj_set_scroll_dir(ak.box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(ak.box, LV_SCROLLBAR_MODE_OFF);
    lv_obj_t **labels[] = {&ak.q, &ak.a};
    for (int i = 0; i < 2; i++) {
        *labels[i] = th_text(ak.box, !i && th->mid ? th->mid : th->body, i ? th->text : th->dim, "");
        lv_obj_set_width(*labels[i], TEXT_W);
        lv_label_set_long_mode(*labels[i], LV_LABEL_LONG_WRAP);
    }
    ak.from = th_text(ak.box, th->tiny, th->dim, "");
    lv_obj_set_width(ak.from, TEXT_W), lv_label_set_long_mode(ak.from, LV_LABEL_LONG_DOT);
    lv_obj_set_height(ak.from, lv_font_get_line_height(th->tiny));
    ak.again = th_text(ak.box, th->tiny, th->dim, tr(TX_ASK_AGAIN));
    for (int i = 0; i < 2; i++) {
        ak.cover[i] = th_box(ak.a, 0, 0, 0, 0, 0, th->bg);
        lv_obj_remove_flag(ak.cover[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(ak.cover[i], LV_OBJ_FLAG_HIDDEN);
    }
    say.pill = th_text_at(scr, th->tiny, th->dim, "", -1, 24); /* over the text, which scrolls under it */
    lv_obj_set_width(say.pill, 230), lv_label_set_long_mode(say.pill, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(say.pill, LV_TEXT_ALIGN_CENTER, 0), lv_obj_align(say.pill, LV_ALIGN_TOP_MID, 0, 28);
    lv_obj_set_style_bg_color(say.pill, lv_color_hex(th->bg), 0), lv_obj_set_style_bg_opa(say.pill, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_ver(say.pill, 6, 0);
    lv_obj_add_flag(say.pill, LV_OBJ_FLAG_HIDDEN);

    listen_touch(scr);
    listen_touch(ak.box);
    ak.t = lv_timer_create(tick, 100, NULL);
    paint();
}

void ask_close(void)
{
    say_stop();
    say.pill = NULL;
    mic_record(NULL, 0);
    if (ak.t) lv_timer_delete(ak.t), ak.t = NULL;
    if (ak.eyes) lv_obj_delete(ak.eyes), ak.eyes = NULL; /* the screen may still be sliding away: not from freed pixels */
    for (int i = 0; i < 2; i++)
        if (ak.pic[i]) lv_draw_buf_destroy(ak.pic[i]), ak.pic[i] = NULL;
    lv_free(ak.pcm), ak.pcm = NULL;
    lv_free(ak.answer), ak.answer = NULL;
    ak.state = A_IDLE;
    ak.scr = NULL;
}

/* left on a whole answer, the page sleeps like any other */
bool ask_held(void) { return ak.scr && (ak.state == A_REC || waiting() || say.state != SAY_OFF || (ak.state == A_ANSWER && ak.answer[ak.typed])); }

bool ask_button(int id) { return id == BIB_BTN_PWR; } /* top: nothing (a key cannot be held); bottom: back */

const char *ask_report(void)
{
    static char r[216];
    char t[40];
    snprintf(t, sizeof t, "%.36s", ak.state == A_ERROR ? ak.why : ak.said);
    for (int k = (int)strlen(t); k > 0 && ((unsigned char)t[k - 1] & 0xC0) == 0x80;) t[--k] = 0; /* whole letters */
    if (*t && ((unsigned char)t[strlen(t) - 1] & 0xC0) == 0xC0) t[strlen(t) - 1] = 0;
    for (char *c = t; *c; c++)
        if (*c == ' ') *c = '_';
    /* "reply": the answer's bytes and how far the text is scrolled; "typed": the bytes of it uncovered */
    snprintf(r, sizeof r, "%s:%d:%s reply=%d@%d typed=%d from=%s say=%s", state_name[ak.state], ak.samples, *t ? t : "-",
             ak.state == A_ANSWER ? (int)strlen(ak.answer) : 0, ak.scr && reading() ? (int)lv_obj_get_scroll_y(ak.box) : 0,
             ak.state == A_ANSWER ? ak.typed : 0, ak.state == A_ANSWER && *ak.site ? ak.site : "-",
             (const char *[]){"off", "asked", "on", "failed"}[say.state]);
    return r;
}

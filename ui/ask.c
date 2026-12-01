/* «Спросить»: see ask.h. A finger held on the screen records; let go, and the recording goes to the phone. */
#include "ask.h"
#include "mic.h"
#include "phone.h"
#include "pip.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define MIN_SAMPLES (ASK_RATE * 4 / 10) /* shorter is a tap, not a question */
#define WAIT_MS 30000                   /* the phone has this long to answer */
#define CIRCLE 220

enum { A_IDLE, A_REC, A_WAIT, A_HEARD, A_ERROR };
static const char *const state_name[] = {"idle", "rec", "wait", "heard", "error"};

static struct {
    bool (*send)(const uint8_t *, int, int);
    lv_obj_t *scr, *circle, *inside, *title, *text, *hint, *level;
    lv_timer_t *t;
    int16_t *pcm;    /* the recording, while the app is open */
    uint8_t *adpcm;  /* what was sent: kept, the host may still be sending it after the app closed */
    int state, samples;
    uint32_t since;
    char said[320];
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

/* ---------- the screen ---------- */
static void paint(void)
{
    if (!ak.scr) return;
    bool rec = ak.state == A_REC, shown = ak.state == A_HEARD || ak.state == A_ERROR;
    lv_obj_set_flag(ak.circle, LV_OBJ_FLAG_HIDDEN, shown);
    lv_obj_set_flag(ak.text, LV_OBJ_FLAG_HIDDEN, !shown);
    lv_obj_set_flag(ak.level, LV_OBJ_FLAG_HIDDEN, !rec);
    lv_obj_set_style_bg_color(ak.circle, lv_color_hex(rec ? (TH_TERMINAL ? th->text : th->accent) : th->panel), 0);
    lv_obj_set_style_text_color(ak.inside, lv_color_hex(rec ? th->bg : th->text), 0);
    char t[48];
    if (rec) snprintf(t, sizeof t, "0:%02d", ak.samples / ASK_RATE);
    lv_label_set_text(ak.inside, th_label(rec ? t : ak.state == A_WAIT ? "слушаю…" : "держи\nи говори"));
    if (shown) {
        char s[340];
        if (ak.state == A_HEARD) snprintf(s, sizeof s, "«%s»", ak.said);
        else snprintf(s, sizeof s, "%s", ak.said);
        lv_label_set_text(ak.text, s);
        lv_obj_set_style_text_color(ak.text, lv_color_hex(ak.state == A_ERROR ? th->dim : th->text), 0);
    }
    lv_label_set_text(ak.hint, th_label(shown ? "держи палец: ещё вопрос" : rec ? "отпусти — отправлю" : ""));
}

static void finish(void) /* the finger lifted, or the time is up: off it goes */
{
    mic_record(NULL, 0);
    int n = ak.samples & ~1;
    if (n < MIN_SAMPLES) {
        ak.state = A_IDLE;
        paint();
        lv_label_set_text(ak.hint, th_label("держи палец, пока говоришь"));
        return;
    }
    normalize(ak.pcm, n);
    if (!ak.adpcm) ak.adpcm = lv_malloc(ASK_RATE * ASK_MAX_S / 2);
    if (!ak.adpcm) return;
    ask_adpcm(ak.pcm, n, ak.adpcm);
    if (!ak.send || !ak.send(ak.adpcm, n / 2, n)) {
        ak.state = A_ERROR;
        snprintf(ak.said, sizeof ak.said, "нужен телефон с приложением «Пип»");
    } else {
        ak.state = A_WAIT, ak.since = lv_tick_get();
        voice_say(VOICE_HM);
    }
    paint();
}

static void tick(lv_timer_t *t)
{
    (void)t;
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
    } else if (ak.state == A_WAIT && lv_tick_elaps(ak.since) > WAIT_MS) {
        ak.state = A_ERROR;
        snprintf(ak.said, sizeof ak.said, "телефон не ответил");
        paint();
    }
}

static void touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED && ak.state != A_REC && ak.state != A_WAIT && ak.pcm) {
        ak.state = A_REC, ak.samples = 0;
        mic_record(ak.pcm, ASK_RATE * ASK_MAX_S);
        lv_obj_set_width(ak.level, 4);
        paint();
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && ak.state == A_REC) {
        ak.samples = mic_recorded();
        finish();
    }
}

void ask_on_send(bool (*send)(const uint8_t *, int, int)) { ak.send = send; }

static void answered(int state, const char *text)
{
    if (ak.state != A_WAIT) return; /* nobody is waiting for it any more */
    snprintf(ak.said, sizeof ak.said, "%s", text);
    phone_drawable_only(ak.said);
    ak.state = state;
    if (state == A_HEARD) voice_say(VOICE_HAPPY);
    paint();
}

void ask_heard(const char *text) { answered(A_HEARD, *text ? text : "…"); }
void ask_error(const char *why) { answered(A_ERROR, why); }

void ask_open(lv_obj_t *scr)
{
    ak.scr = scr;
    ak.state = A_IDLE, ak.samples = 0;
    if (!ak.pcm) ak.pcm = lv_malloc(ASK_RATE * ASK_MAX_S * sizeof *ak.pcm); /* 256 KB: PSRAM on the board */
    ak.title = th_text_at(scr, th->small, th->dim, "спросить", -1, 40);
    ak.circle = th_box(scr, SCR / 2 - CIRCLE / 2, SCR / 2 - CIRCLE / 2 - 10, CIRCLE, CIRCLE, LV_RADIUS_CIRCLE, th->panel);
    lv_obj_remove_flag(ak.circle, LV_OBJ_FLAG_CLICKABLE);
    ak.inside = th_text(ak.circle, th->body, th->text, "");
    lv_obj_set_style_text_align(ak.inside, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(ak.inside);
    ak.level = th_box(scr, SCR / 2 - 90, 352, 4, 8, 4, TH_TERMINAL ? th->text : th->accent);
    lv_obj_remove_flag(ak.level, LV_OBJ_FLAG_CLICKABLE);
    ak.text = th_text(scr, th->body, th->text, "");
    lv_obj_set_width(ak.text, 330);
    lv_label_set_long_mode(ak.text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(ak.text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ak.text, LV_ALIGN_CENTER, 0, -10);
    ak.hint = th_text_at(scr, th->tiny, th->dim, "", -1, 384);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(scr, touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, touch, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(scr, touch, LV_EVENT_PRESS_LOST, NULL);
    ak.t = lv_timer_create(tick, 100, NULL);
    paint();
}

void ask_close(void)
{
    mic_record(NULL, 0);
    if (ak.t) lv_timer_delete(ak.t), ak.t = NULL;
    lv_free(ak.pcm), ak.pcm = NULL;
    if (ak.state == A_REC) ak.state = A_IDLE;
    ak.scr = NULL;
}

bool ask_button(int id) { return id == PIP_BTN_PWR; } /* top: nothing (a key cannot be held); bottom: back */

const char *ask_report(void)
{
    static char r[96];
    char t[40];
    snprintf(t, sizeof t, "%.36s", ak.said);
    for (int k = (int)strlen(t); k > 0 && ((unsigned char)t[k - 1] & 0xC0) == 0x80;) t[--k] = 0; /* whole letters */
    if (*t && ((unsigned char)t[strlen(t) - 1] & 0xC0) == 0xC0) t[strlen(t) - 1] = 0;
    for (char *c = t; *c; c++)
        if (*c == ' ') *c = '_';
    snprintf(r, sizeof r, "%s:%d:%s", state_name[ak.state], ak.samples, *t ? t : "-");
    return r;
}

#include "qr.h"
#include "doodle.h"
#include "phone.h"
#include "bib.h"
#include "shell.h"
#include "theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define CARD 320                /* the white card's side: its corners stay inside the round screen */
#define CODE 288                /* the code's, on it: the densest one still gets 5 px a module */
#define LIT_MS (2 * 60 * 1000)  /* held up to be scanned: the screen stays on this long */

typedef struct { char name[QR_NAME + 1], data[QR_DATA + 1]; } code_t;
typedef struct { code_t code[QR_MAX]; int n; } set_t;

static struct {
    set_t *now, *next; /* what is shown, and what is coming in from the phone */
    void (*save)(const char *, const void *, size_t);
    int shown;
    uint32_t since; /* when this code came up */
    lv_obj_t *page;
} qr;

static bool ready(void) /* one block, over 2 KB: the board puts it in PSRAM */
{
    if (!qr.now && (qr.now = calloc(2, sizeof *qr.now))) qr.next = qr.now + 1;
    return qr.now != NULL;
}

static int count(void) { return qr.now ? qr.now->n : 0; }

static void paint(void);

void qr_begin(void)
{
    if (ready()) qr.next->n = 0;
}

void qr_add(const char *line)
{
    const char *bar = strchr(line, '|');
    if (!ready() || qr.next->n >= QR_MAX || !bar || !bar[1] || strlen(bar + 1) > QR_DATA) return; /* cut, it would lie */
    code_t *c = &qr.next->code[qr.next->n++];
    memset(c, 0, sizeof *c);
    size_t k = (size_t)(bar - line);
    if (k > QR_NAME) {
        k = QR_NAME;
        while (k && ((unsigned char)line[k] & 0xC0) == 0x80) k--; /* whole letters */
    }
    memcpy(c->name, line, k);
    phone_drawable_only(c->name);
    strcpy(c->data, bar + 1);
}

void qr_end(void)
{
    static const char none[1];
    if (!ready()) return;
    *qr.now = *qr.next;
    if (qr.shown >= qr.now->n) qr.shown = 0;
    if (qr.save) qr.save("qr", qr.now->n ? (const void *)qr.now->code : none, (size_t)qr.now->n * sizeof *qr.now->code);
    if (qr.page) paint();
}

void qr_each(void (*line)(const char *name, const char *data))
{
    for (int i = 0; i < count(); i++) line(qr.now->code[i].name, qr.now->code[i].data);
}

void qr_on_save(void (*save)(const char *, const void *, size_t)) { qr.save = save; }

void qr_restore(const void *data, size_t size)
{
    if (!ready() || size % sizeof *qr.now->code || size / sizeof *qr.now->code > QR_MAX) return;
    memcpy(qr.now->code, data, size);
    qr.now->n = (int)(size / sizeof *qr.now->code);
    for (int i = 0; i < qr.now->n; i++) qr.now->code[i].name[QR_NAME] = 0, qr.now->code[i].data[QR_DATA] = 0;
}

const char *qr_report(void)
{
    static char t[16];
    snprintf(t, sizeof t, "%d/%d", count() ? qr.shown + 1 : 0, count());
    return t;
}

/* black on a white card, dark around it: read like any printed code, at half a white screen's light */
static void paint(void)
{
    lv_obj_clean(qr.page);
    qr.since = lv_tick_get();
    bool none = !count();
    if (none) {
        if (phone_missing(qr.page, NEED_BT, ICON_QR, "qr")) return;
        lv_obj_t *img = lv_image_create(qr.page);
        lv_image_set_src(img, shell_icon(ICON_QR));
        lv_obj_align(img, LV_ALIGN_CENTER, 0, -60);
        lv_obj_t *l = th_text(qr.page, th->small, th->dim, th_label(tr(TX_QR_EMPTY)));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 70);
        return;
    }
    const code_t *c = &qr.now->code[qr.shown];
    lv_obj_t *name = th_text(qr.page, th->small, 0xFFFFFF, th_label(c->name));
    lv_obj_set_size(name, 260, lv_font_get_line_height(th->small));
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(name, LV_ALIGN_TOP_MID, 0, 44);
    th_box(qr.page, (SCR - CARD) / 2, (SCR - CARD) / 2, CARD, CARD, 18, 0xFFFFFF);
    lv_obj_t *code = lv_qrcode_create(qr.page);
    lv_qrcode_set_size(code, CODE);
    lv_qrcode_set_dark_color(code, lv_color_black());
    lv_qrcode_set_light_color(code, lv_color_white());
    lv_qrcode_update(code, c->data, (uint32_t)strlen(c->data));
    lv_obj_remove_flag(code, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(code);
    int n = count();
    for (int i = 0; n > 1 && i < n; i++) /* which one of them: swipe sideways */
        th_box(qr.page, SCR / 2 - n * 9 + i * 18 + 4, 426, 10, 10, LV_RADIUS_CIRCLE, i == qr.shown ? 0xFFFFFF : 0x383838);
}

void qr_open(lv_obj_t *scr)
{
    ready();
    qr.shown = 0;
    qr.page = lv_obj_create(scr); /* repainted on its own: the shell's handle on the screen stays */
    lv_obj_remove_style_all(qr.page);
    lv_obj_set_size(qr.page, SCR, SCR);
    lv_obj_remove_flag(qr.page, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    paint();
}

void qr_close(void) { qr.page = NULL; }

static void turn(int step) /* round and round */
{
    int n = count();
    if (n < 2) return;
    qr.shown = (qr.shown + step + n) % n;
    th_cover(lv_obj_get_screen(qr.page), paint, step > 0 ? LV_DIR_LEFT : LV_DIR_RIGHT);
}

bool qr_button(int id) /* top: the next code */
{
    if (id != BIB_BTN_PWR) return false;
    turn(1);
    return true;
}

bool qr_gesture(int dir)
{
    if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return false;
    lv_indev_wait_release(lv_indev_active());
    if (dir == LV_DIR_RIGHT && qr.shown == 0) shell_button(BIB_BTN_BOOT); /* back */
    else if (dir == LV_DIR_RIGHT || qr.shown + 1 < count()) turn(dir == LV_DIR_LEFT ? 1 : -1);
    return true;
}

bool qr_held(void) { return count() && lv_tick_elaps(qr.since) < LIT_MS; }

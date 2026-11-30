#include "todo.h"
#include "phone.h"
#include "pip.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define MAX_ITEMS 30
#define ROW_H 68
#define HEAD_H 108
#define LIST_W 340
#define BOX 30

typedef struct { uint32_t id; uint8_t done, dirty; char text[64]; } item_t;

static struct {
    item_t *item, *next; /* what is shown, and the one coming in from the phone */
    int n, next_n;
    void (*save)(const void *, size_t);
    lv_obj_t *scr, *rows, *count, *empty;
} td;

static bool ready(void) /* both lists at once: over 2 KB each, so the board puts them in PSRAM */
{
    if (!td.item) td.item = calloc(MAX_ITEMS, sizeof *td.item);
    if (!td.next) td.next = calloc(MAX_ITEMS, sizeof *td.next);
    return td.item && td.next;
}

static void keep(void)
{
    static const item_t none;
    if (td.save) td.save(td.n ? td.item : &none, td.n ? (size_t)td.n * sizeof *td.item : 0);
}

static void paint(void);

void todo_begin(void)
{
    if (ready()) td.next_n = 0;
}

void todo_add(uint32_t id, bool done, const char *text)
{
    if (!ready() || td.next_n >= MAX_ITEMS) return;
    item_t *it = &td.next[td.next_n++];
    *it = (item_t){.id = id, .done = done};
    size_t k = strlen(text);
    if (k >= sizeof it->text) { /* cut whole letters */
        k = sizeof it->text - 1;
        while (k && ((unsigned char)text[k] & 0xC0) == 0x80) k--;
    }
    memcpy(it->text, text, k), it->text[k] = 0;
    phone_drawable_only(it->text);
}

void todo_end(void)
{
    if (!ready()) return;
    memcpy(td.item, td.next, sizeof *td.item * MAX_ITEMS);
    td.n = td.next_n;
    keep();
    if (td.scr) paint();
}

void todo_ticks(void (*tell)(uint32_t, bool))
{
    for (int i = 0; i < td.n; i++)
        if (td.item[i].dirty) tell(td.item[i].id, td.item[i].done);
}

void todo_seen(uint32_t id)
{
    for (int i = 0; i < td.n; i++)
        if (td.item[i].id == id && td.item[i].dirty) td.item[i].dirty = 0, keep();
}

void todo_on_save(void (*save)(const void *, size_t)) { td.save = save; }

void todo_restore(const void *data, size_t size)
{
    if (!ready() || size % sizeof *td.item || size / sizeof *td.item > MAX_ITEMS) return;
    memcpy(td.item, data, size);
    td.n = (int)(size / sizeof *td.item);
    for (int i = 0; i < td.n; i++) td.item[i].text[sizeof td.item[i].text - 1] = 0;
}

static int done_count(void)
{
    int d = 0;
    for (int i = 0; i < td.n; i++) d += td.item[i].done;
    return d;
}

const char *todo_report(void)
{
    static char t[16];
    snprintf(t, sizeof t, "%d/%d", done_count(), td.n);
    return t;
}

/* ---------- the app: one tall object that draws only the rows on screen (as the weather's hours: objects for every
   row would eat the board's internal RAM) ---------- */
static void rows_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(lv_event_get_target(e), &c);
    for (int i = 0; i < td.n; i++) {
        int y = c.y1 + HEAD_H + i * ROW_H;
        if (y + ROW_H <= 0 || y >= SCR) continue;
        const item_t *it = &td.item[i];
        lv_draw_rect_dsc_t box;
        lv_draw_rect_dsc_init(&box);
        box.radius = TH_TERMINAL ? 0 : 9;
        box.bg_color = lv_color_hex(th->accent), box.bg_opa = it->done ? LV_OPA_COVER : LV_OPA_TRANSP;
        box.border_color = lv_color_hex(it->done ? th->accent : th->dim), box.border_width = 3;
        lv_area_t b = {c.x1 + 6, y + (ROW_H - BOX) / 2, c.x1 + 6 + BOX - 1, y + (ROW_H - BOX) / 2 + BOX - 1};
        lv_draw_rect(layer, &box, &b);
        if (it->done) { /* the tick */
            lv_draw_line_dsc_t l;
            lv_draw_line_dsc_init(&l);
            l.color = lv_color_hex(th->bg), l.width = 4, l.round_start = l.round_end = 1;
            l.p1 = (lv_point_precise_t){b.x1 + 7, b.y1 + 15}, l.p2 = (lv_point_precise_t){b.x1 + 13, b.y1 + 21};
            lv_draw_line(layer, &l);
            l.p1 = l.p2, l.p2 = (lv_point_precise_t){b.x1 + 23, b.y1 + 9};
            lv_draw_line(layer, &l);
        }
        const lv_font_t *font = th->mid ? th->mid : th->small;
        lv_draw_label_dsc_t d;
        lv_draw_label_dsc_init(&d);
        d.font = font, d.color = lv_color_hex(it->done ? th->dim : th->text), d.text = th_label(it->text), d.text_local = 1;
        d.decor = it->done ? LV_TEXT_DECOR_STRIKETHROUGH : LV_TEXT_DECOR_NONE;
        int width = LIST_W - BOX - 24, line = lv_font_get_line_height(font);
        lv_point_t size;
        lv_text_get_size(&size, d.text, font, 0, 0, width, LV_TEXT_FLAG_NONE);
        int h = size.y > line ? 2 * line : line; /* up to two lines, centred on the box */
        lv_area_t a = {c.x1 + BOX + 20, y + (ROW_H - h) / 2, c.x1 + BOX + 20 + width - 1, y + (ROW_H - h) / 2 + h - 1};
        lv_draw_label(layer, &d, &a);
    }
}

static void counted(void)
{
    char t[48];
    snprintf(t, sizeof t, "%d из %d", done_count(), td.n);
    lv_label_set_text(td.count, td.n ? th_label(t) : "");
}

static void tapped(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t c;
    lv_obj_get_coords(o, &c);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int i = p.y - c.y1 - HEAD_H;
    i = i < 0 ? -1 : i / ROW_H;
    if (i < 0 || i >= td.n) return;
    item_t *it = &td.item[i];
    it->done = !it->done, it->dirty = 1;
    keep();
    phone_list_tick(it->id, it->done);
    voice_say(VOICE_TICK);
    counted();
    lv_obj_invalidate(o);
}

static void paint(void)
{
    lv_obj_clean(td.scr);
    lv_obj_t *list = lv_obj_create(td.scr);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, LIST_W, SCR);
    lv_obj_set_pos(list, (SCR - LIST_W) / 2, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    td.rows = th_box(list, 0, 0, LIST_W, td.n ? HEAD_H + td.n * ROW_H + 130 : SCR, 0, th->bg); /* the last can reach the middle */
    lv_obj_set_style_bg_opa(td.rows, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(td.rows, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(td.rows, rows_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(td.rows, tapped, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t *head = th_text(td.rows, th->small, th->text, th_label("список"));
    lv_obj_align(head, LV_ALIGN_TOP_MID, 0, 42);
    td.count = th_text(td.rows, th->tiny, th_mute(), "");
    lv_obj_align(td.count, LV_ALIGN_TOP_MID, 0, 74);
    counted();
    if (!td.n) {
        lv_obj_t *l = th_text(td.rows, th->small, th->dim, th_label("пусто\nдобавь в приложении\n«Пип» на телефоне"));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 180);
    }
}

void todo_open(lv_obj_t *scr)
{
    ready();
    td.scr = scr;
    paint();
}

void todo_close(void) { td.scr = td.rows = td.count = NULL; }

bool todo_button(int id) { return id == PIP_BTN_PWR; } /* top: nothing to do; bottom: back */

bool todo_gesture(int dir)
{
    if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return false;
    lv_indev_wait_release(lv_indev_active());
    shell_button(PIP_BTN_BOOT);
    return true;
}

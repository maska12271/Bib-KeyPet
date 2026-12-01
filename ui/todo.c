#include "todo.h"
#include "doodle.h"
#include "phone.h"
#include "pip.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define MAX_LISTS 3
#define MAX_ITEMS 60 /* in all of them together */
#define ROW_H 68
#define HEAD_H 108
#define LIST_W 340
#define BOX 30

/* the list byte sits after the text, in what was padding: lines kept by the one-list version still read */
typedef struct { uint32_t id; uint8_t done, dirty; char text[64]; uint8_t list; } item_t;
typedef struct { item_t item[MAX_ITEMS]; int n; char name[MAX_LISTS][40]; int lists; } book_t;

static struct {
    book_t *now, *next; /* what is shown, and what is coming in from the phone */
    int shown;
    void (*save)(const char *, const void *, size_t);
    lv_obj_t *scr, *rows, *count;
} td;

static bool ready(void) /* each over 2 KB, so the board puts them in PSRAM */
{
    if (!td.now) td.now = calloc(1, sizeof *td.now);
    if (!td.next) td.next = calloc(1, sizeof *td.next);
    return td.now && td.next;
}

static void keep(void)
{
    static const char none[1];
    if (!td.save) return;
    td.save("todo", td.now->n ? (const void *)td.now->item : none, (size_t)td.now->n * sizeof *td.now->item);
    td.save("todon", td.now->lists ? (const void *)td.now->name : none, (size_t)td.now->lists * sizeof td.now->name[0]);
}

static void cut(char *to, size_t size, const char *from) /* cut whole letters; drop what the fonts cannot draw */
{
    size_t k = strlen(from);
    if (k >= size) {
        k = size - 1;
        while (k && ((unsigned char)from[k] & 0xC0) == 0x80) k--;
    }
    memcpy(to, from, k), to[k] = 0;
    phone_drawable_only(to);
}

static void paint(void);

void todo_begin(void)
{
    if (ready()) td.next->n = td.next->lists = 0;
}

void todo_name(const char *name)
{
    if (!ready() || td.next->lists >= MAX_LISTS) return;
    cut(td.next->name[td.next->lists], sizeof td.next->name[0], name);
    td.next->lists++;
}

void todo_add(uint32_t id, bool done, const char *text)
{
    if (!ready() || td.next->n >= MAX_ITEMS) return;
    item_t *it = &td.next->item[td.next->n++];
    memset(it, 0, sizeof *it);
    it->id = id, it->done = done, it->list = (uint8_t)(td.next->lists ? td.next->lists - 1 : 0);
    cut(it->text, sizeof it->text, text);
}

void todo_end(void)
{
    if (!ready()) return;
    memcpy(td.now, td.next, sizeof *td.now);
    if (td.shown >= td.now->lists) td.shown = 0;
    keep();
    if (td.scr) paint();
}

void todo_ticks(void (*tell)(uint32_t, bool))
{
    for (int i = 0; td.now && i < td.now->n; i++)
        if (td.now->item[i].dirty) tell(td.now->item[i].id, td.now->item[i].done);
}

void todo_seen(uint32_t id)
{
    for (int i = 0; td.now && i < td.now->n; i++)
        if (td.now->item[i].id == id && td.now->item[i].dirty) td.now->item[i].dirty = 0, keep();
}

void todo_on_save(void (*save)(const char *, const void *, size_t)) { td.save = save; }

void todo_restore(const char *key, const void *data, size_t size)
{
    if (!ready()) return;
    book_t *b = td.now;
    if (!strcmp(key, "todo")) {
        if (size % sizeof *b->item || size / sizeof *b->item > MAX_ITEMS) return;
        memcpy(b->item, data, size);
        b->n = (int)(size / sizeof *b->item);
        for (int i = 0; i < b->n; i++) {
            b->item[i].text[sizeof b->item[i].text - 1] = 0;
            if (b->item[i].list >= MAX_LISTS) b->item[i].list = 0;
        }
    } else if (!strcmp(key, "todon")) {
        if (size % sizeof b->name[0] || size / sizeof b->name[0] > MAX_LISTS) return;
        memcpy(b->name, data, size);
        b->lists = (int)(size / sizeof b->name[0]);
        for (int i = 0; i < b->lists; i++) b->name[i][sizeof b->name[i] - 1] = 0;
    }
}

static int list_count(void) { return td.now && td.now->lists > 1 ? td.now->lists : 1; }

/* the i-th line of the list shown, or NULL */
static item_t *line_at(int i)
{
    for (int k = 0; td.now && k < td.now->n; k++)
        if (td.now->item[k].list == td.shown && i-- == 0) return &td.now->item[k];
    return NULL;
}

static void tally(int *done, int *all)
{
    item_t *it;
    *done = *all = 0;
    for (; (it = line_at(*all)); (*all)++) *done += it->done;
}

const char *todo_report(void)
{
    static char t[32];
    int done, all;
    tally(&done, &all);
    int k = snprintf(t, sizeof t, "%d/%d", done, all);
    if (list_count() > 1) snprintf(t + k, sizeof t - k, "@%d/%d", td.shown + 1, list_count());
    return t;
}

/* ---------- the app: one tall object that draws only the rows on screen (as the weather's hours: objects for every
   row would eat the board's internal RAM) ---------- */
static void rows_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(lv_event_get_target(e), &c);
    item_t *it;
    for (int i = 0; (it = line_at(i)); i++) {
        int y = c.y1 + HEAD_H + i * ROW_H;
        if (y + ROW_H <= 0 || y >= SCR) continue;
        lv_draw_rect_dsc_t box;
        lv_draw_rect_dsc_init(&box);
        box.radius = 9;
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
        const lv_font_t *font = th->mid;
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
    int done, all;
    tally(&done, &all);
    char t[48];
    snprintf(t, sizeof t, "%d из %d", done, all);
    lv_label_set_text(td.count, all ? th_label(t) : "");
}

static void tapped(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t c;
    lv_obj_get_coords(o, &c);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int i = p.y - c.y1 - HEAD_H;
    item_t *it = i < 0 ? NULL : line_at(i / ROW_H);
    if (!it) return;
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
    int done, all;
    tally(&done, &all);
    if (!all && list_count() <= 1 && phone_missing(td.scr, NEED_BT, ICON_LIST, "list")) { /* nothing here, nothing comes */
        td.rows = td.count = NULL;
        return;
    }
    lv_obj_t *list = lv_obj_create(td.scr);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, LIST_W, SCR);
    lv_obj_set_pos(list, (SCR - LIST_W) / 2, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    td.rows = th_box(list, 0, 0, LIST_W, all ? HEAD_H + all * ROW_H + 130 : SCR, 0, th->bg); /* the last can reach the middle */
    lv_obj_set_style_bg_opa(td.rows, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(td.rows, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(td.rows, rows_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(td.rows, tapped, LV_EVENT_SHORT_CLICKED, NULL);
    const char *name = td.now && td.shown < td.now->lists && td.now->name[td.shown][0] ? td.now->name[td.shown] : "список";
    lv_obj_t *head = th_text(td.rows, th->small, th->text, th_label(name));
    lv_obj_set_width(head, 240);
    lv_obj_set_style_text_align(head, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(head, LV_LABEL_LONG_DOT);
    lv_obj_set_height(head, lv_font_get_line_height(th->small));
    lv_obj_align(head, LV_ALIGN_TOP_MID, 0, 42);
    td.count = th_text(td.rows, th->tiny, th->dim, "");
    lv_obj_align(td.count, LV_ALIGN_TOP_MID, 0, 74);
    counted();
    if (!all) {
        lv_obj_t *l = th_text(td.rows, th->small, th->dim, th_label("пусто\nдобавь в приложении\n«Пип» или в панели"));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 180);
    }
    int n = list_count();
    for (int i = 0; n > 1 && i < n; i++) /* which list of them: swipe sideways */
        th_box(td.scr, SCR / 2 - n * 9 + i * 18 + 4, 448, 10, 10, LV_RADIUS_CIRCLE, i == td.shown ? th->text : th->faint);
}

void todo_open(lv_obj_t *scr)
{
    ready();
    td.scr = scr, td.shown = 0;
    paint();
}

void todo_close(void) { td.scr = td.rows = td.count = NULL; }

bool todo_button(int id) { return id == PIP_BTN_PWR; } /* top: nothing to do; bottom: back */

static void paint_later(void *p) { (void)p; if (td.scr) paint(); } /* not from inside the list being rebuilt */

bool todo_gesture(int dir)
{
    if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return false;
    lv_indev_wait_release(lv_indev_active()); /* the swipe is no tap: nothing gets ticked */
    int n = list_count();
    if (n == 1 || (dir == LV_DIR_RIGHT && td.shown == 0)) shell_button(PIP_BTN_BOOT); /* back */
    else if (dir == LV_DIR_LEFT && td.shown + 1 < n) td.shown++, lv_async_call(paint_later, NULL);
    else if (dir == LV_DIR_RIGHT) td.shown--, lv_async_call(paint_later, NULL);
    return true;
}

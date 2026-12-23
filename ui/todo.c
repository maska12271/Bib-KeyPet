#include "todo.h"
#include "doodle.h"
#include "phone.h"
#include "bib.h"
#include "shell.h"
#include "theme.h"
#include "voice.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR 466
#define ROW_H 68  /* a checkbox line at least: room for a finger */
#define NAME_H 92 /* a row of the names page: the name and a dim line under it */
#define HEAD_H 108
#define LIST_W 340
#define ROWS 2000 /* of text on the screen in one note, as wrapped */
#define BOX 30
#define MAGIC 0x33544F4E /* "NOT3" */

enum { K_CHECK, K_PLAIN, K_BULLET, K_NUMBER };
/* the lines' text is one pool, each NUL-ended where its line says: a long answer and a short "milk" both fit. A note's
   lines stand together, in order */
typedef struct { uint32_t id, off; uint8_t kind, done, dirty, note; } line_t;
typedef struct { uint32_t magic; int16_t notes, n; uint32_t used; char name[TODO_NOTES][TODO_NAME]; line_t line[TODO_LINES]; char pool[TODO_POOL]; } book_t;
typedef struct { uint32_t id; uint8_t done, dirty; char text[64]; uint8_t list; } old_t; /* a line as the lists kept it */

/* the note shown, laid out once: a line's top (from under the head), its first row of text, its number in a numbered
   run; a row's text in the pool */
typedef struct {
    int32_t y[TODO_LINES + 1];
    uint16_t row0[TODO_LINES + 1], num[TODO_LINES];
    struct { uint32_t at; uint16_t len; } row[ROWS];
} lay_t;

static struct {
    book_t *now, *next; /* what is shown, and what is coming in from the phone */
    lay_t *lay;
    bool open;          /* the last line coming in may still get more */
    int shown, first, count; /* the note shown: its lines are line[first .. first + count - 1] */
    bool names; /* the page of their names is up */
    void (*save)(const char *, const void *, size_t);
    lv_obj_t *scr, *rows, *count_label;
    int tick_i, tick_v; /* the line whose box is filling or emptying (-1 none), 0..256 of it filled */
} td = {.tick_i = -1};

static bool ready(void) /* one block, well over 2 KB: the board puts it in PSRAM */
{
    if (td.now) return true;
    uint8_t *b = calloc(1, 2 * sizeof(book_t) + sizeof(lay_t));
    if (!b) return false;
    td.now = (book_t *)b, td.next = td.now + 1, td.lay = (lay_t *)(td.next + 1);
    return true;
}

static const char *txt(const line_t *l) { return td.now->pool + l->off; }
static size_t book_size(const book_t *b) { return offsetof(book_t, pool) + b->used; }

static void keep(void)
{
    if (!td.save || !ready()) return;
    td.now->magic = MAGIC;
    td.save("notes", td.now, book_size(td.now));
}
void todo_save(void) { keep(); }

static size_t whole(const char *s, size_t k) /* k bytes or fewer, not cutting a letter */
{
    while (k && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
    return k;
}

static void cut(char *to, size_t size, const char *from) /* cut whole letters; drop what the fonts cannot draw */
{
    size_t k = strlen(from);
    if (k >= size) k = whole(from, size - 1);
    memcpy(to, from, k), to[k] = 0;
    phone_drawable_only(to);
}

/* the last line of b gets more text, as far as the line and the pool allow */
static void append(book_t *b, const char *text)
{
    if (!b->n || !b->used) return;
    line_t *l = &b->line[b->n - 1];
    size_t at = b->used - 1, k = strlen(text), room = TODO_POOL - b->used, line_room = TODO_TEXT - (at - l->off);
    if (k > room) k = whole(text, room);
    if (k > line_room) k = whole(text, line_room);
    memcpy(b->pool + at, text, k);
    b->pool[at + k] = 0;
    b->used = (uint32_t)(at + k + 1);
}

/* the last line is whole: what the fonts cannot draw goes (only now: a piece may end in a space) */
static void finish(book_t *b)
{
    if (!b->n || !b->used) return;
    line_t *l = &b->line[b->n - 1];
    phone_drawable_only(b->pool + l->off);
    b->used = (uint32_t)(l->off + strlen(b->pool + l->off) + 1);
}

static bool start(book_t *b, uint32_t id, int kind, bool done, int note, const char *text)
{
    if (b->n >= TODO_LINES || b->used >= TODO_POOL) return false;
    line_t *l = &b->line[b->n++];
    memset(l, 0, sizeof *l);
    l->id = id, l->kind = (uint8_t)kind, l->done = done, l->note = (uint8_t)note, l->off = b->used;
    b->pool[b->used++] = 0;
    append(b, text);
    return true;
}

static void paint(void);

void todo_begin(void)
{
    if (ready()) td.next->n = td.next->notes = 0, td.next->used = 0, td.open = false;
}

static void close_line(void)
{
    if (td.open) finish(td.next), td.open = false;
}

void todo_name(const char *name)
{
    if (!ready()) return;
    close_line();
    if (td.next->notes >= TODO_NOTES) return;
    cut(td.next->name[td.next->notes], TODO_NAME, name);
    td.next->notes++;
}

void todo_add(uint32_t id, int state, const char *text)
{
    if (!ready()) return;
    close_line();
    int kind = state == TODO_PLAIN ? K_PLAIN : state == TODO_BULLET ? K_BULLET : state == TODO_NUMBER ? K_NUMBER : K_CHECK;
    td.open = start(td.next, id, kind, state == TODO_DONE, td.next->notes ? td.next->notes - 1 : 0, text);
}

void todo_more(const char *text)
{
    if (ready() && td.open) append(td.next, text);
}

static int note_count(void) { return td.now && td.now->notes > 1 ? td.now->notes : 1; }

void todo_end(void)
{
    if (!ready()) return;
    close_line();
    memcpy(td.now, td.next, book_size(td.next));
    if (td.shown >= note_count()) td.shown = 0;
    if (note_count() < 2) td.names = false;
    keep();
    if (td.scr) paint();
}

void todo_ticks(void (*tell)(uint32_t, bool))
{
    for (int i = 0; td.now && i < td.now->n; i++)
        if (td.now->line[i].dirty) tell(td.now->line[i].id, td.now->line[i].done);
}

void todo_seen(uint32_t id)
{
    for (int i = 0; td.now && i < td.now->n; i++)
        if (td.now->line[i].id == id && td.now->line[i].dirty) td.now->line[i].dirty = 0, keep();
}

void todo_on_save(void (*save)(const char *, const void *, size_t)) { td.save = save; }

void todo_restore(const char *key, const void *data, size_t size)
{
    if (!ready()) return;
    book_t *b = td.now;
    if (!strcmp(key, "notes")) {
        const book_t *s = data;
        if (size < offsetof(book_t, pool) || s->magic != MAGIC || s->used != size - offsetof(book_t, pool) || s->used > TODO_POOL ||
            s->n < 0 || s->n > TODO_LINES || s->notes < 0 || s->notes > TODO_NOTES)
            return;
        memcpy(b, data, size);
        for (int i = 0; i < b->n; i++)
            if (b->line[i].off >= b->used) b->n = (int16_t)i; /* nothing past what was kept */
        if (b->used) b->pool[b->used - 1] = 0;
    } else if (!strcmp(key, "todo")) { /* the lists' lines: checkboxes all */
        if (size % sizeof(old_t) || size / sizeof(old_t) > TODO_LINES) return;
        const old_t *o = data;
        b->n = 0, b->used = 0;
        for (size_t i = 0; i < size / sizeof(old_t); i++) {
            char t[65];
            memcpy(t, o[i].text, 64), t[64] = 0;
            if (start(b, o[i].id, K_CHECK, o[i].done, o[i].list, t)) finish(b), b->line[b->n - 1].dirty = o[i].dirty;
        }
    } else if (!strcmp(key, "todon")) { /* and their names, 40 bytes each */
        if (size % 40 || size / 40 > 3) return;
        b->notes = (int16_t)(size / 40);
        for (int i = 0; i < b->notes; i++) cut(b->name[i], 40, (const char *)data + i * 40);
    } else
        return;
    for (int i = 0; i < b->notes; i++) b->name[i][TODO_NAME - 1] = 0;
    for (int i = 0; i < b->n; i++) {
        line_t *l = &b->line[i];
        if (l->note >= TODO_NOTES) l->note = 0;
        if (l->kind > K_NUMBER) l->kind = K_CHECK;
    }
}

/* which lines are the note's shown */
static void find_note(void)
{
    td.first = td.count = 0;
    if (!td.now) return;
    while (td.first < td.now->n && td.now->line[td.first].note != td.shown) td.first++;
    while (td.first + td.count < td.now->n && td.now->line[td.first + td.count].note == td.shown) td.count++;
}
static line_t *line_at(int i) { return i >= 0 && i < td.count ? &td.now->line[td.first + i] : NULL; }

static void tally(int note, int *done, int *boxes, int *lines)
{
    *done = *boxes = *lines = 0;
    for (int k = 0; td.now && k < td.now->n; k++) {
        const line_t *l = &td.now->line[k];
        if (l->note != note) continue;
        (*lines)++;
        if (l->kind == K_CHECK) (*boxes)++, *done += l->done;
    }
}

const char *todo_report(void)
{
    static char t[32];
    if (td.names) {
        snprintf(t, sizeof t, "notes:%d", note_count());
        return t;
    }
    int done, boxes, lines;
    tally(td.shown, &done, &boxes, &lines);
    int k = snprintf(t, sizeof t, "%d/%d", done, boxes);
    if (note_count() > 1) snprintf(t + k, sizeof t - k, "@%d/%d", td.shown + 1, note_count());
    return t;
}

/* ---------- the app: one tall object that draws only the rows on screen (as the weather's hours: objects for every
   line would eat the board's internal RAM) ---------- */

/* where a line's text starts, by its kind */
static int indent(const line_t *l) { return l->kind == K_PLAIN ? 0 : BOX + 20; } /* every mark in one column */

/* the font is monospaced: so many letters fit a width, counted, not measured */
static int letters_in(const lv_font_t *font, int w)
{
    lv_font_glyph_dsc_t g;
    return lv_font_get_glyph_dsc(font, &g, 'M', 0) && g.adv_w ? w / g.adv_w : 20;
}

/* the line's text cut into rows of `fit` letters, at spaces where it can; from rows[n], returns the new n */
static int wrap(const line_t *l, int fit, int n)
{
    const char *p = txt(l);
    do {
        const char *q = p, *space = NULL;
        for (int k = 0; *q && k < fit; k++) {
            if (*q == ' ') space = q;
            do q++; while (((unsigned char)*q & 0xC0) == 0x80);
        }
        const char *end = q, *next = q;
        if (*q == ' ') next = q + 1;
        else if (*q && space > p) end = space, next = space + 1;
        if (n >= ROWS) break;
        td.lay->row[n].at = (uint32_t)(p - td.now->pool), td.lay->row[n].len = (uint16_t)(end - p), n++;
        p = next;
    } while (*p);
    return n;
}

static void layout(void)
{
    lay_t *a = td.lay;
    int lh = lv_font_get_line_height(th->mid), n = 0, number = 0;
    a->y[0] = 0;
    for (int i = 0; i < td.count; i++) {
        const line_t *l = line_at(i);
        number = l->kind == K_NUMBER ? number + 1 : 0;
        a->num[i] = (uint16_t)number;
        a->row0[i] = (uint16_t)n;
        n = wrap(l, letters_in(th->mid, LIST_W - indent(l)), n);
        int text_h = (n - a->row0[i]) * lh, h;
        if (l->kind == K_CHECK) h = text_h + 22 > ROW_H ? text_h + 22 : ROW_H;
        else if (l->kind == K_PLAIN) h = txt(l)[0] ? text_h + 4 : lh / 2; /* an empty line: a gap between paragraphs */
        else h = text_h + 14;
        a->y[i + 1] = a->y[i] + h;
    }
    a->row0[td.count] = (uint16_t)n;
}

static void text_at(lv_layer_t *layer, const lv_font_t *font, uint32_t color, const char *text, int x, int y, int w, int h)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = font, d.color = lv_color_hex(color), d.text = text, d.text_local = 1;
    lv_area_t a = {x, y, x + w - 1, y + h - 1};
    lv_draw_label(layer, &d, &a);
}

/* one line of it, cut with "..." when it is longer */
static void one_line(char *out, size_t size, const char *text, const lv_font_t *font, int w)
{
    int fit = letters_in(font, w), n = 0;
    size_t k = 0, cut_at = 0;
    for (; text[k] && text[k] != '\n'; k++) {
        if (((unsigned char)text[k] & 0xC0) == 0x80) continue;
        if (n == fit - 3) cut_at = k;
        if (++n > fit || k >= size - 4) break;
    }
    bool longer = text[k] && text[k] != '\n';
    if (longer) k = cut_at;
    memcpy(out, text, k);
    strcpy(out + k, longer ? "..." : "");
}

static void names_draw(lv_layer_t *layer, const lv_area_t *c)
{
    int line = lv_font_get_line_height(th->mid);
    for (int k = 0; k < note_count(); k++) {
        int y = c->y1 + HEAD_H + k * NAME_H;
        if (y + NAME_H <= 0 || y >= SCR) continue;
        char t[160];
        const char *name = td.now->name[k][0] ? td.now->name[k] : tr(TX_LIST);
        one_line(t, sizeof t, th_label(name), th->mid, LIST_W);
        text_at(layer, th->mid, th->text, t, c->x1, y + 10, LIST_W, line);
        /* under it: how much is ticked when it is a checklist, else how it starts */
        int done, boxes, lines;
        tally(k, &done, &boxes, &lines);
        const char *first = "";
        for (int i = 0; i < td.now->n; i++)
            if (td.now->line[i].note == k && txt(&td.now->line[i])[0]) { first = txt(&td.now->line[i]); break; }
        if (boxes && boxes == lines) snprintf(t, sizeof t, tr(TX_N_OF_N), done, boxes);
        else one_line(t, sizeof t, first, th->small, LIST_W);
        text_at(layer, th->small, th->dim, t, c->x1, y + 14 + line, LIST_W, lv_font_get_line_height(th->small));
    }
}

static void rows_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(lv_event_get_target(e), &c);
    if (td.names) {
        names_draw(layer, &c);
        return;
    }
    const lay_t *a = td.lay;
    int lh = lv_font_get_line_height(th->mid);
    for (int i = 0; i < td.count; i++) {
        int y = c.y1 + HEAD_H + a->y[i], h = a->y[i + 1] - a->y[i];
        if (y >= SCR) break;
        if (y + h <= 0) continue;
        const line_t *l = line_at(i);
        int x = c.x1 + indent(l), rows = a->row0[i + 1] - a->row0[i], ty = y + (h - rows * lh) / 2;
        bool done = l->kind == K_CHECK && l->done;
        if (l->kind == K_CHECK) {
            int v = i == td.tick_i ? td.tick_v : l->done ? 256 : 0, in = (BOX / 2) * (256 - v) / 256; /* the fill grows from its middle */
            lv_draw_rect_dsc_t box, fill;
            lv_draw_rect_dsc_init(&box), lv_draw_rect_dsc_init(&fill);
            box.radius = fill.radius = 9;
            fill.bg_color = lv_color_hex(th->accent), box.bg_opa = LV_OPA_TRANSP;
            box.border_color = lv_color_hex(v ? th->accent : th->dim), box.border_width = 3;
            int by = ty + (lh - BOX) / 2; /* beside the first row of its text */
            lv_area_t b = {c.x1 + 6, by, c.x1 + 6 + BOX - 1, by + BOX - 1};
            lv_draw_rect(layer, &box, &b);
            lv_area_t f = {b.x1 + in, b.y1 + in, b.x2 - in, b.y2 - in};
            if (v) lv_draw_rect(layer, &fill, &f);
            if (v > 160) { /* the tick */
                lv_draw_line_dsc_t t;
                lv_draw_line_dsc_init(&t);
                t.color = lv_color_hex(th->bg), t.width = 4, t.round_start = t.round_end = 1;
                t.p1 = (lv_point_precise_t){b.x1 + 7, b.y1 + 15}, t.p2 = (lv_point_precise_t){b.x1 + 13, b.y1 + 21};
                lv_draw_line(layer, &t);
                t.p1 = t.p2, t.p2 = (lv_point_precise_t){b.x1 + 23, b.y1 + 9};
                lv_draw_line(layer, &t);
            }
        } else if (l->kind == K_BULLET) {
            lv_draw_rect_dsc_t dot;
            lv_draw_rect_dsc_init(&dot);
            dot.radius = LV_RADIUS_CIRCLE, dot.bg_color = lv_color_hex(th->accent);
            lv_area_t b = {c.x1 + 13, ty + lh / 2 - 8, c.x1 + 28, ty + lh / 2 + 7}; /* under the box's middle */
            lv_draw_rect(layer, &dot, &b);
        } else if (l->kind == K_NUMBER) {
            char t[8];
            snprintf(t, sizeof t, "%d.", a->num[i]);
            text_at(layer, th->mid, th->accent, t, c.x1, ty, 60, lh);
        }
        for (int k = 0; k < rows; k++) {
            int ry = ty + k * lh;
            if (ry + lh <= 0 || ry >= SCR) continue;
            char t[128];
            int len = a->row[a->row0[i] + k].len;
            if (len > (int)sizeof t - 1) len = sizeof t - 1;
            memcpy(t, td.now->pool + a->row[a->row0[i] + k].at, (size_t)len), t[len] = 0;
            if (!len) continue;
            lv_draw_label_dsc_t d;
            lv_draw_label_dsc_init(&d);
            d.font = th->mid, d.text = t, d.text_local = 1;
            d.color = lv_color_hex(done ? th->dim : th->text);
            d.decor = done ? LV_TEXT_DECOR_STRIKETHROUGH : LV_TEXT_DECOR_NONE;
            lv_area_t r = {x, ry, c.x1 + LIST_W - 1, ry + lh - 1};
            lv_draw_label(layer, &d, &r);
        }
    }
}

static void counted(void)
{
    if (!td.count_label) return;
    int done, boxes, lines;
    tally(td.shown, &done, &boxes, &lines);
    char t[48];
    snprintf(t, sizeof t, tr(TX_N_OF_N), done, boxes);
    lv_label_set_text(td.count_label, boxes ? th_label(t) : "");
}

static void paint_later(void *way) { if (td.scr) paint(), th_slide(td.scr, (lv_dir_t)(intptr_t)way); } /* not from inside the list being rebuilt */
static void turn(int way) { lv_async_call(paint_later, (void *)(intptr_t)way); }

static void tick_exec(void *o, int32_t v) /* only the box is drawn again */
{
    td.tick_v = v;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    a.y1 += HEAD_H + td.lay->y[td.tick_i], a.y2 = a.y1 + td.lay->y[td.tick_i + 1] - td.lay->y[td.tick_i], a.x2 = a.x1 + 6 + BOX;
    lv_obj_invalidate_area(o, &a);
}

static void tapped(lv_event_t *e)
{
    if (!shell_tapped()) return;
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t c;
    lv_obj_get_coords(o, &c);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int y = p.y - c.y1 - HEAD_H;
    if (y < 0) return;
    if (td.names) { /* a name opens its note */
        if (y / NAME_H < note_count()) td.shown = y / NAME_H, td.names = false, turn(LV_DIR_LEFT);
        return;
    }
    for (int i = 0; i < td.count; i++) {
        if (y < td.lay->y[i] || y >= td.lay->y[i + 1]) continue;
        line_t *l = line_at(i);
        if (l->kind != K_CHECK) return;
        l->done = !l->done, l->dirty = 1;
        keep();
        phone_list_tick(l->id, l->done);
        voice_say(VOICE_TICK);
        counted();
        lv_obj_invalidate(o);
        td.tick_i = i, th_move(o, tick_exec, l->done ? 0 : 256, l->done ? 256 : 0, 160);
        return;
    }
}

static lv_obj_t *head(const char *text, int y)
{
    lv_obj_t *l = th_text(td.rows, th->small, th->text, th_label(text));
    lv_obj_set_width(l, 240);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(th->small));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

static void paint(void)
{
    lv_obj_clean(td.scr);
    shell_handle();
    td.rows = td.count_label = NULL, td.tick_i = -1;
    int n = note_count(), lines = td.now ? td.now->n : 0;
    if (!lines && n <= 1 && phone_missing(td.scr, NEED_BT, ICON_LIST, "list")) return; /* nothing here, nothing comes */
    if (n < 2) td.names = false;
    int tall;
    find_note();
    if (td.names) tall = HEAD_H + n * NAME_H + 130;
    else layout(), tall = td.count ? HEAD_H + td.lay->y[td.count] + 130 : SCR; /* the last can reach the middle */
    lv_obj_t *list = lv_obj_create(td.scr);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, LIST_W, SCR);
    lv_obj_set_pos(list, (SCR - LIST_W) / 2, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    td.rows = th_box(list, 0, 0, LIST_W, tall, 0, th->bg);
    lv_obj_set_style_bg_opa(td.rows, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(td.rows, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(td.rows, rows_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(td.rows, tapped, LV_EVENT_SHORT_CLICKED, NULL);
    if (td.names) {
        head(tr(TX_APP_LIST), 54);
        return;
    }
    const char *name = td.now && td.shown < td.now->notes && td.now->name[td.shown][0] ? td.now->name[td.shown] : tr(TX_LIST);
    head(name, 42);
    td.count_label = th_text(td.rows, th->tiny, th->dim, "");
    lv_obj_align(td.count_label, LV_ALIGN_TOP_MID, 0, 74);
    counted();
    if (!td.count) {
        lv_obj_t *l = th_text(td.rows, th->small, th->dim, th_label(tr(TX_LIST_EMPTY)));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 180);
    }
    if (n > 10) { /* too many for dots: which one, in figures */
        char t[32];
        snprintf(t, sizeof t, "%d / %d", td.shown + 1, n);
        lv_obj_t *l = th_text(td.scr, th->tiny, th->dim, t);
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -8), lv_obj_add_flag(l, TH_STILL);
    } else
        for (int i = 0; n > 1 && i < n; i++) /* which note of them: swipe sideways */
            lv_obj_add_flag(th_box(td.scr, SCR / 2 - n * 9 + i * 18 + 4, 448, 10, 10, LV_RADIUS_CIRCLE, i == td.shown ? th->text : th->faint), TH_STILL);
}

void todo_open(lv_obj_t *scr)
{
    ready();
    td.scr = scr, td.shown = 0, td.names = note_count() > 1;
    paint();
}

void todo_close(void) { td.scr = td.rows = td.count_label = NULL; }

bool todo_button(int id) /* top: nothing to do; bottom: from a note to their names, or back */
{
    if (id == BIB_BTN_PWR) return true;
    if (id != BIB_BTN_BOOT || td.names || note_count() < 2) return false;
    td.names = true;
    turn(LV_DIR_RIGHT); /* they lie to the left of the first note */
    return true;
}

bool todo_gesture(int dir)
{
    if (dir == LV_DIR_BOTTOM) return todo_button(BIB_BTN_BOOT); /* a pull down: their names, or back */
    if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return false;
    lv_indev_wait_release(lv_indev_active()); /* the swipe is no tap: nothing gets ticked */
    if (dir == LV_DIR_RIGHT || note_count() < 2) shell_button(BIB_BTN_BOOT); /* their names, or back */
    else if (!td.names && td.shown + 1 < note_count()) td.shown++, turn(LV_DIR_LEFT);
    return true;
}

#include "theme.h"
#include <limits.h>
#include <string.h>

LV_FONT_DECLARE(font_instr_20) LV_FONT_DECLARE(font_instr_24) LV_FONT_DECLARE(font_instr_28) LV_FONT_DECLARE(font_instr_96) LV_FONT_DECLARE(font_instr_40)

static const theme_t look = {
    .bg = 0x000000, .text = 0xE8E6E1, .dim = 0xA3A09A, .faint = 0x2A2A2A, .panel = 0x1C1C1C,
    .accent = 0xFF5A1F, .good = 0xE8E6E1, .small = &font_instr_20, .tiny = &font_instr_20, .tiny_bold = &font_instr_20,
    .mid = &font_instr_24, .body = &font_instr_28, .digits = &font_instr_96, .title = &font_instr_40, .radius = 6,
};
const theme_t *const th = &look;

/* UTF-8 upper case for Latin, Estonian and Russian, which is all the UI writes */
static void caps(char *out, const char *text, int max) /* every case pair is the same length, so it works in place too */
{
    const unsigned char *s = (const unsigned char *)text;
    int n = 0;
    while (*s && n < max) {
        if (*s >= 'a' && *s <= 'z') { out[n++] = (char)(*s++ - 32); continue; }
        if (s[0] == 0xC3 && s[1] >= 0xA0 && s[1] <= 0xBE && s[1] != 0xB7) { out[n++] = (char)0xC3, out[n++] = (char)(s[1] - 0x20), s += 2; continue; } /* õ ä ö ü */
        if (s[0] == 0xC5 && (s[1] == 0xA1 || s[1] == 0xBE)) { out[n++] = (char)0xC5, out[n++] = (char)(s[1] - 1), s += 2; continue; }          /* š ž */
        if (s[0] == 0xD0 && s[1] >= 0xB0 && s[1] <= 0xBF) { out[n++] = (char)0xD0, out[n++] = (char)(s[1] - 0x20), s += 2; continue; } /* а..п */
        if (s[0] == 0xD1 && s[1] >= 0x80 && s[1] <= 0x8F) { out[n++] = (char)0xD0, out[n++] = (char)(s[1] + 0x20), s += 2; continue; } /* р..я */
        if (s[0] == 0xD1 && s[1] == 0x91) { out[n++] = (char)0xD0, out[n++] = (char)0x81, s += 2; continue; }                   /* ё */
        out[n++] = (char)*s++;
    }
    out[n] = 0;
}

const char *th_label(const char *text)
{
    static char ring[4][96];
    static int slot;
    char *out = ring[slot = (slot + 1) % 4];
    caps(out, text, 92);
    return out;
}

lv_obj_t *th_text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(l, 1, 0);
    if (strlen(text) > 92) { /* a long one: upper-case the label's own copy */
        lv_label_set_text(l, text);
        caps(lv_label_get_text(l), lv_label_get_text(l), INT_MAX);
        lv_label_set_text(l, NULL);
    } else lv_label_set_text(l, th_label(text));
    return l;
}

/* primary: filled with the accent; secondary: outlined */
lv_obj_t *th_button(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_style_radius(b, th->radius, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, 20, 0);
    lv_obj_set_style_pad_ver(b, 12, 0);
    lv_obj_set_style_min_height(b, 52, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? th->accent : th->bg), 0);
    lv_obj_set_style_bg_opa(b, primary ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    if (!primary) {
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(th->faint), 0);
    }
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = th_text(b, th->small, primary ? th->bg : th->text, text);
    lv_obj_center(l);
    return b;
}


void th_screen(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_hex(th->bg), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
}

/* ---------- many small rectangles as one object ---------- */

typedef struct { th_cell_t *v; int n; } cellmap_t;

static void cells_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target_obj(e);
    cellmap_t *m = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t base, clip = layer->_clip_area;
    lv_obj_get_coords(o, &base);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    for (int i = 0; i < m->n; i++) {
        const th_cell_t *c = &m->v[i];
        lv_area_t a = {base.x1 + c->x, base.y1 + c->y, base.x1 + c->x + c->w - 1, base.y1 + c->y + c->h - 1};
        if (a.x2 < clip.x1 || a.x1 > clip.x2 || a.y2 < clip.y1 || a.y1 > clip.y2) continue;
        d.bg_color = lv_color_hex(c->color);
        lv_draw_rect(layer, &d, &a);
    }
}

static void cells_free(lv_event_t *e) { lv_free(lv_event_get_user_data(e)); }

lv_obj_t *th_cells(lv_obj_t *parent, th_cell_t *cells, int n)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    cellmap_t *m = lv_malloc(sizeof *m);
    LV_ASSERT_MALLOC(m);
    m->v = cells, m->n = n;
    lv_obj_add_event_cb(o, cells_draw, LV_EVENT_DRAW_MAIN, m);
    lv_obj_add_event_cb(o, cells_free, LV_EVENT_DELETE, m);
    return o;
}

lv_obj_t *th_header(lv_obj_t *scr, const char *text, int y)
{
    lv_obj_t *row = lv_obj_create(scr);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 4, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_t *l = th_text(row, th->tiny_bold, th->text, text);
    lv_obj_set_style_text_letter_space(l, 1, 0);
    return l;
}


static int utf8_len(const char *s)
{
    int n = 0;
    for (; *s; s++) n += (*s & 0xC0) != 0x80;
    return n;
}

void th_leader(lv_obj_t *label, const char *key, const char *val, int width)
{
    const lv_font_t *f = lv_obj_get_style_text_font(label, 0);
    int adv = lv_font_get_glyph_width(f, '.', 0) + lv_obj_get_style_text_letter_space(label, 0);
    char k[48], dots[48], out[160];
    lv_snprintf(k, sizeof k, "%s", th_label(key));
    int n = width / adv - utf8_len(k) - utf8_len(val) - 2;
    n = n < 1 ? 1 : n > 40 ? 40 : n;
    memset(dots, ' ', (size_t)n);
    dots[n] = 0;
    lv_snprintf(out, sizeof out, "%s #%06X %s# %s", k, (unsigned)th->dim, dots, val);
    lv_label_set_recolor(label, true);
    th_set_text(label, out);
}

void th_set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text)) lv_label_set_text(label, text);
}

void th_set_color(lv_obj_t *obj, uint32_t color)
{
    if (lv_color_to_u32(lv_obj_get_style_text_color(obj, 0)) != (lv_color_to_u32(lv_color_hex(color)))) lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
}

lv_obj_t *th_box(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color)
{
    lv_obj_t *d = lv_obj_create(parent);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, w, h);
    lv_obj_set_style_radius(d, radius, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(d, lv_color_hex(color), 0);
    lv_obj_set_pos(d, x, y);
    lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
    return d;
}

lv_obj_t *th_text_at(lv_obj_t *scr, const lv_font_t *font, uint32_t color, const char *text, int x, int y)
{
    lv_obj_t *l = th_text(scr, font, color, text);
    if (x < 0) lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    else lv_obj_set_pos(l, x, y), lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    return l;
}

lv_obj_t *th_button_at(lv_obj_t *scr, int x, int y, int w, const char *text, bool primary, lv_event_cb_t cb)
{
    lv_obj_t *b = th_button(scr, text, primary, cb);
    lv_obj_set_style_min_height(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_size(b, w, 44);
    lv_obj_set_pos(b, x, y);
    if (!primary) lv_obj_set_style_border_color(b, lv_color_hex(th->text), 0);
    return b;
}

/* a quiet panel with the text in ink */
lv_obj_t *th_plate(lv_obj_t *scr, int x, int y, int w, int h, const lv_font_t *font, const char *text, bool left, lv_obj_t **label)
{
    lv_obj_t *p = th_box(scr, x, y, w, h, th->radius, th->panel);
    lv_obj_t *l = th_text(p, font, th->text, text);
    if (left) lv_obj_align(l, LV_ALIGN_LEFT_MID, 16, 0);
    else lv_obj_center(l);
    if (label) *label = l;
    return p;
}

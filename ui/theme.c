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

void th_move(lv_obj_t *o, lv_anim_exec_xcb_t exec, int from, int to, uint32_t ms)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, exec);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void th_exec_y(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }

static void deaf(lv_obj_t *o) { for (uint32_t i = lv_obj_get_event_count(o); i-- > 0;) lv_obj_remove_event(o, i); }

void th_pop_out(lv_obj_t *o, lv_anim_exec_xcb_t exec, int from, int to)
{
    deaf(o);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) deaf(lv_obj_get_child(o, (int32_t)i));
    lv_anim_delete(o, NULL); /* still coming in */
    th_move(o, exec, from, to, 180);
    lv_anim_set_completed_cb(lv_anim_get(o, exec), lv_obj_delete_anim_completed_cb);
}

#define SLIDE 110 /* px: about a quarter of the glass */
static void slide(lv_obj_t *page, int32_t x, int32_t y)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(page); i++) {
        lv_obj_t *o = lv_obj_get_child(page, (int32_t)i);
        if (lv_obj_has_flag_any(o, TH_STILL | LV_OBJ_FLAG_USER_1)) continue;
        lv_obj_set_style_translate_x(o, x, 0), lv_obj_set_style_translate_y(o, y, 0);
    }
}
static void slide_x(void *page, int32_t v) { slide(page, v, 0); }
static void slide_y(void *page, int32_t v) { slide(page, 0, v); }

void th_slide(lv_obj_t *page, lv_dir_t way)
{
    bool x = way == LV_DIR_LEFT || way == LV_DIR_RIGHT;
    lv_anim_delete(page, slide_x), lv_anim_delete(page, slide_y); /* one still under way */
    th_move(page, x ? slide_x : slide_y, way == LV_DIR_LEFT || way == LV_DIR_TOP ? SLIDE : -SLIDE, 0, 220);
}

static lv_obj_t *cover; /* the picture on its way: an image, or with a host only its place holder */
static void (*cover_show)(const uint16_t *page, int x);
void th_cover_host(void (*show)(const uint16_t *page, int x)) { cover_show = show; }

static void cover_gone(lv_event_t *e)
{
    lv_draw_buf_t *b = lv_event_get_user_data(e);
    cover = NULL;
    if (cover_show) {
        cover_show(NULL, 0);
        lv_display_t *d = lv_obj_get_display(lv_event_get_target_obj(e));
        lv_display_enable_invalidation(d, true);
        lv_obj_invalidate(lv_display_get_screen_active(d)); /* the frame buffer still holds the old page */
    }
    lv_draw_buf_destroy(b);
}
static void cover_x(void *o, int32_t v)
{
    if (cover_show) cover_show((const uint16_t *)((lv_draw_buf_t *)lv_obj_get_user_data(o))->data, v);
    else lv_obj_set_x(o, v);
}

void th_cover(lv_obj_t *scr, void (*paint)(void), lv_dir_t way)
{
    lv_display_t *d = lv_obj_get_display(scr);
    if (cover) lv_obj_delete(cover); /* the one before is there at once */
    lv_refr_now(d); /* what is still to be drawn belongs to the old page */
    lv_display_enable_invalidation(d, false); /* the old page stays on the glass */
    paint();
    lv_draw_buf_t *b = lv_snapshot_take(scr, LV_COLOR_FORMAT_RGB565);
    if (!b) { /* no memory for it: the page is just there */
        lv_display_enable_invalidation(d, true);
        lv_obj_invalidate(scr);
        return;
    }
    if (lv_display_get_color_format(d) == LV_COLOR_FORMAT_RGB565_SWAPPED) { /* as the frame has it: a plain copy then */
        lv_draw_sw_rgb565_swap(b->data, b->header.stride / 2 * b->header.h);
        b->header.cf = LV_COLOR_FORMAT_RGB565_SWAPPED;
    }
    int from = way == LV_DIR_LEFT ? b->header.w : -b->header.w;
    cover = lv_image_create(scr);
    lv_obj_set_user_data(cover, b);
    lv_obj_add_event_cb(cover, cover_gone, LV_EVENT_DELETE, b);
    if (!cover_show) {
        lv_image_set_src(cover, b);
        lv_obj_set_x(cover, from);
        lv_obj_update_layout(cover);
        lv_display_enable_invalidation(d, true);
    } /* else LVGL draws nothing until it is over */
    th_move(cover, cover_x, from, 0, 320);
    lv_anim_set_completed_cb(lv_anim_get(cover, cover_x), lv_obj_delete_anim_completed_cb);
}

void th_press(lv_obj_t *o)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_recolor(o, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_set_style_recolor_opa(o, LV_OPA_20, LV_STATE_PRESSED);
}

void th_chip(lv_obj_t *chip, bool on)
{
    lv_obj_set_style_bg_color(chip, lv_color_hex(th->accent), 0);
    lv_obj_set_style_bg_opa(chip, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(chip, 2, 0);
    lv_obj_set_style_border_color(chip, lv_color_hex(on ? th->accent : th->faint), 0);
    th_set_color(lv_obj_get_child(chip, 0), on ? th->bg : th->dim);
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

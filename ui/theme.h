/* The look of the menu and the apps, «Приборка» (Bib's face has its own). */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t bg, text, dim, faint, panel, accent, good;
    const lv_font_t *small, *body, *digits, *title; /* title: capitals only, big: the menu's rows, a track */
    const lv_font_t *tiny, *tiny_bold;
    const lv_font_t *mid; /* between small and body: a notification's title in the list */
    int radius;           /* buttons and cards */
} theme_t;

extern const theme_t *const th;

/* helpers the apps share */
const char *th_label(const char *text);              /* upper-cased: labels are written in capitals */
lv_obj_t *th_text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text);
lv_obj_t *th_button(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb);
void th_screen(lv_obj_t *scr);                        /* the background */
lv_obj_t *th_header(lv_obj_t *scr, const char *text, int y); /* a page's name at the top */
void th_leader(lv_obj_t *label, const char *key, const char *val, int width); /* KEY      value, spread to width */
void th_set_text(lv_obj_t *label, const char *text); /* only when it changes: a set redraws the label even with the same text */
void th_set_color(lv_obj_t *obj, uint32_t color);    /* the text colour, the same way */
lv_obj_t *th_box(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color); /* a plain filled rectangle */
lv_obj_t *th_text_at(lv_obj_t *scr, const lv_font_t *font, uint32_t color, const char *text, int x, int y); /* x < 0: centred */
lv_obj_t *th_button_at(lv_obj_t *scr, int x, int y, int w, const char *text, bool primary, lv_event_cb_t cb); /* 44 px high */
lv_obj_t *th_plate(lv_obj_t *scr, int x, int y, int w, int h, const lv_font_t *font, const char *text, bool left, lv_obj_t **label);

/* many small rectangles as one object (the noise meter's bars) */
typedef struct { int16_t x, y; uint8_t w, h; uint32_t color; } th_cell_t;
lv_obj_t *th_cells(lv_obj_t *parent, th_cell_t *cells, int n); /* the array outlives it */

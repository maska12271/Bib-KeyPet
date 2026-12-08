/* «QR codes»: links, Wi-Fi and contacts saved from the phone, shown for another phone's camera to read. Bib keeps
   them; the app and the panel ask for the whole set and send the whole set back. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>

#define QR_MAX 8
#define QR_NAME 32 /* bytes */
#define QR_DATA 200 /* bytes: more would make the squares too small for a camera on this screen */

void qr_begin(void);            /* a new set is coming */
void qr_add(const char *line);  /* "<name>|<what the code says>"; too long or empty: left out */
void qr_end(void);              /* it is the set now, and kept */
void qr_each(void (*line)(const char *name, const char *data));
void qr_on_save(void (*save)(const char *key, const void *data, size_t size));
void qr_restore(const void *data, size_t size);
const char *qr_report(void);    /* "<shown>/<all>", 0/0 none */

void qr_open(lv_obj_t *scr);
void qr_close(void);
bool qr_button(int id);
bool qr_gesture(int dir);
bool qr_held(void);

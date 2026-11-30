/* «Список»: up to three named lists (to-dos, shopping) written on the phone (the Pip app) and ticked off here or there.
   The phone's lists are the ones that count: it sends them whole (begin, then for each: name, add..., end). A tick made
   on Pip is told to the phone at once ("@A list_done <id>") and also marked until the phone says it has it, so one made
   while the phone was away is asked for before the next lists replace these. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---------- the phone ---------- */
void todo_begin(void);
void todo_name(const char *name);                         /* a list starts: what follows is its lines */
void todo_add(uint32_t id, bool done, const char *text);
void todo_end(void);                                      /* the new lists replace the old */
void todo_ticks(void (*tell)(uint32_t id, bool done));    /* every tick the phone has not confirmed */
void todo_seen(uint32_t id);                              /* it has that one */

/* ---------- the host keeps it across restarts, in two pieces: "todo" the lines, "todon" the names ---------- */
void todo_on_save(void (*save)(const char *key, const void *data, size_t size));
void todo_restore(const char *key, const void *data, size_t size);

/* ---------- the app ---------- */
void todo_open(lv_obj_t *scr);
void todo_close(void);
bool todo_button(int id);
bool todo_gesture(int dir);    /* sideways: the next list, the one before; past the first, back */
const char *todo_report(void); /* "<done>/<all>" of the list shown, "@<n>/<of>" when there are several: for the checks */

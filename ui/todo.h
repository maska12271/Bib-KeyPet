/* «Заметки» (Notes, app id "list"): up to thirty named notes written on the phone (the Bib app or the panel), each a text
   whose lines are a checkbox (ticked here or there), a bullet, a numbered one or plain. The phone's notes are the ones
   that count: it sends them whole (begin, then for each: name, its lines..., end). A tick made on Bib is told to the
   phone at once ("@A list_done <id>") and also marked until the phone says it has it, so one made while the phone was
   away is asked for before the next notes replace these. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TODO_NOTES 30
#define TODO_NAME 80           /* bytes of a note's name, the end included */
#define TODO_LINES 1000        /* in all of them together */
#define TODO_TEXT 15000        /* bytes a line at most: the phone gives a note 5000 letters, up to 3 bytes each */
#define TODO_POOL (96 * 1024)  /* bytes of text in all the notes */

/* a line's state on the wire ("list item <id> <state> <text>", then "list more <text>" while it is longer than one line
   to Bib holds): what the one-list version sent was 0 or 1 */
enum { TODO_OPEN, TODO_DONE, TODO_PLAIN, TODO_BULLET, TODO_NUMBER };

/* ---------- the phone ---------- */
void todo_begin(void);
void todo_name(const char *name);                         /* a note starts: what follows is its lines */
void todo_add(uint32_t id, int state, const char *text);
void todo_more(const char *text);                          /* "list more <text>": the line goes on (a long one comes in pieces) */
void todo_end(void);                                      /* the new notes replace the old */
void todo_ticks(void (*tell)(uint32_t id, bool done));    /* every tick the phone has not confirmed */
void todo_seen(uint32_t id);                              /* it has that one */

/* ---------- the host keeps them across restarts: "notes", one block (the firmware: in the storage partition).
   "todo" (the lines) and "todon" (the names) are how the lists were kept before, read once. ---------- */
void todo_on_save(void (*save)(const char *key, const void *data, size_t size));
void todo_restore(const char *key, const void *data, size_t size);
void todo_save(void); /* hands what is kept now to the host again (after reading the old lists) */

/* ---------- the app ---------- */
void todo_open(lv_obj_t *scr);
void todo_close(void);
bool todo_button(int id);      /* bottom in a note of several: back to their names */
bool todo_gesture(int dir);    /* sideways in a note: left the next, right their names (one note: either way back) */
const char *todo_report(void); /* in a note "<ticked>/<boxes>", "@<k>/<of>" when there are several; "notes:<n>" their names */

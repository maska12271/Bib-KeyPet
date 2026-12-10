/* «Календарь»: the phone's events for the month before, this one and the next (the Android app reads the phone's calendar), kept on
   Bib and shown as a month grid (any month; the days with events dotted), a day's list and an event's card. An event
   less than an hour away, or under way, shows at the foot of Bib's face with what is left. An event's own reminders come as a card, like a notification.

   The wire (the app, the simulator), after "cal ", all times local seconds (the phone's wall clock as if it were UTC):
     begin <from> <to>     a new set, covering the days from <from> (a midnight) up to <to> (the midnight after the last)
     add <start> <end> <allday 0|1> <rrggbb> <title>|<place>   one event (an all-day one: from its first midnight to the
                           midnight after its last day); a title over CAL_TITLE or a place over CAL_PLACE bytes is cut
     rem <min> ...         the last event's reminders, minutes before its start (CAL_REMS at most; < 0: after it)
     end                   it is the set now, and kept; answered as "sum"
     sum                   answered "@A cal <crc32 hex> <events>": the CRC-32 of the lines after "cal " from begin to end,
                           each with its '\n', as they came (so the app sends the set only when it differs) */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CAL_MAX 400  /* events */
#define CAL_TITLE 128 /* bytes */
#define CAL_PLACE 96
#define CAL_REMS 5

void cal_command(const char *line, void (*out)(const char *line));
void cal_on_save(void (*save)(const void *data, size_t size));
void cal_restore(const void *data, size_t size);
const char *cal_report(void); /* "<month|day|event>:<events kept>:<yyyymm shown>[:<day>[:<event's place in the day>]]" */

/* the foot of Bib's face: made once on his screen, kept up to date by itself */
void cal_foot_create(lv_obj_t *scr);
const char *cal_foot(void); /* what it says now, "" when hidden */

void cal_open(lv_obj_t *scr);
void cal_close(void);
bool cal_button(int id);
bool cal_gesture(int dir);

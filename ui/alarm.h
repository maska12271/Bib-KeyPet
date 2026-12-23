/* «Будильник»: up to eight alarms, kept on Bib (the host keeps them across restarts) and edited here or in the app.
   One rings over every page, louder than the night and Bib's volume allow, until it is switched off the way it asks:
   a button (the bottom one gives 5 minutes more, three times), the maze (tilt the ball out) or sums (the right one of
   four answers, 1/2/3 in a row by level). Unsolved it gets louder every minute and gives up after its limit; the bottom
   button held 10 s is the emergency stop. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ALARM_MAX 8
enum { ALARM_BUTTON, ALARM_MAZE, ALARM_SUM, ALARM_HOWS };

typedef struct { /* all bytes: kept as it is (NVS `alm`) */
    bool on;
    uint8_t hour, min;
    uint8_t days;  /* bit 0 Monday .. bit 6 Sunday; 0: once (it switches itself off when it rings) */
    uint8_t vol;   /* 1..5 */
    uint8_t tune;  /* < VOICE_TUNES */
    uint8_t how;   /* ALARM_* */
    uint8_t level; /* 0 easy, 1 medium, 2 hard */
    bool ramp;     /* comes in softly over 30 s */
    uint8_t limit; /* minutes it rings unsolved before it gives up, 1..30 */
    char name[24];
} alarm_t;

/* The wire (the phone, the debug page, the simulator), after "alarm ":
     begin | add <on> <hhmm> <days> <vol> <tune> <how> <level> <ramp> <limit> [name] | end   the whole set, replacing the old
     list            answered "@M <on> <hhmm> <days> <vol> <tune> <how> <level> <ramp> <limit> [name]" lines, then "@M end"
     test <tune> <vol>   the tune once at that volume (tune -1: stop)
     now <how> <level> [limit]   ring at once (a try) */
void alarm_command(const char *line, void (*out)(const char *line));

/* ---------- the host keeps them ---------- */
void alarm_on_save(void (*save)(const void *data, size_t size));
void alarm_restore(const void *data, size_t size);
void alarm_on_change(void (*changed)(void)); /* changed on Bib: the host tells the phone ("@A alarm") */

/* ---------- the timer (apps.c) ---------- */
enum { TIMER_OFF, TIMER_MORE, TIMER_MISSED }; /* switched off, a minute more, nobody came in TIMER_LIMIT minutes */
#define TIMER_LIMIT 4 /* an alarm due meanwhile waits for it, and is dropped after 5 */
/* its time is up: rings over the page as an alarm with a button does, softer at night; false: an alarm rings, try later */
bool alarm_timer(int minutes, bool night, void (*over)(int how));

/* ---------- the shell ---------- */
void alarm_init(void);
void alarm_clock(bool real); /* the host: false while its clock is a guess (after a power loss, before the phone): nothing rings */
bool alarm_clock_known(void); /* the clock is a real one (the calendar trusts it too) */
bool alarm_button(int id); /* true: the alarm took the press */
void alarm_button_up(int id);
void alarm_imu(float ax, float ay, float dt);
void alarm_counts(int *on, int *all);
int64_t alarm_next(void); /* local seconds of the next ring (a snoozed one's included); -1: none, or no real clock */
const char *alarm_report(void); /* "idle", "snooze", "ring:<how or timer>:<s>[:<slot>:<got>/<need>]", "done:<s>", "gave_up", "stopped" */

/* ---------- the app ---------- */
void alarm_open(lv_obj_t *scr);
void alarm_close(void);
bool alarm_page_button(int id);
bool alarm_gesture(int dir);

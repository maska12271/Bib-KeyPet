/* Navigation: Bib's face <-> the list of apps <-> apps. Hosts call these instead of the bib_* ones. */
#pragma once
#include "lang.h"
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>


void shell_create(void);
void shell_time(int64_t unix_s, int tz_min);            /* wall clock for Bib and the apps */
void shell_imu(float ax, float ay, float az, float dt); /* accelerometer in g, device axes */
void shell_button(int id);                              /* top BIB_BTN_PWR = menu / open, bottom BIB_BTN_BOOT = back / meet */
void shell_button_up(int id);                           /* a key let go (only the bottom one tells: the top is the PMU's) */
const char *shell_where(void);                          /* "bib", "menu" or the open app's id */
bool shell_calm(void);                                  /* a plain page: the board may slow down between touches */
bool shell_open(const char *id);                        /* jump straight into an app */
bool shell_open_from_face(const char *id);              /* the same from something on Bib's face (the foot, a card): back goes to him, not the menu */
bool shell_open_from_panel(const char *id);             /* from a button of the settings panel: back goes to the panel */
void shell_names_changed(void);                         /* an app's name changed (the friend's): redraw the menu's rows */
void shell_language(int lang);                          /* LANG_*: the phone said which; the host keeps it */
/* the menu as the owner arranged it: "<its rows>|<under Other>|<hidden>", app ids with commas; NULL: as it comes */
void shell_menu_set(const char *spec);
void shell_menu(char *out, size_t size);                /* what it is now, all three parts */
const char *shell_menu_report(void);                    /* for the checks: the list shown, its row, its rows */

/* ---------- for the apps ---------- */
bool shell_on_handle(void);                             /* this touch began on the handle's strip at the top: a pull back, not the page's */
bool shell_tapped(void);                                /* the finger stayed where it came down: a tap, not the end of a drag */
void shell_handle(void);                                /* a page that cleaned its screen: the handle again */
typedef struct {
    const char *id, *name; /* name: its own, never translated (the friend's, "Bluetooth"); NULL or "": .title */
    tx_t title;
    int icon;       /* ICON_* from doodle.h */
    void (*open)(lv_obj_t *scr);
    void (*close)(void);                                  /* may be NULL */
    void (*imu)(float ax, float ay, float az, float dt); /* may be NULL */
    bool (*button)(int id);                               /* may be NULL; true = the app used the side button */
    void (*button_up)(int id);                            /* may be NULL; the key let go (for holding it) */
    bool vertical;                                        /* the app uses vertical drags itself: no swipe-down back */
    bool strip;                                           /* ... but a pull from the handle's strip at the top still goes back */
    bool awake;                                           /* there to be looked at: no falling asleep while it is open */
    bool (*held)(void);                                   /* may be NULL; true: the screen stays on for now (a stopwatch running) */
    const char *group;                                    /* NULL: in the menu; else the id of the app that lists it (back goes there) */
    bool panel;                                           /* pulled down from Bib's face (the settings): back goes up to him */
    bool horizontal;                                      /* takes sideways swipes itself (tracks, the timer's ring): no flick back */
    bool (*gesture)(int dir);                             /* may be NULL; a swipe (LV_DIR_*) it takes first: true, handled */
} app_t;

static inline const char *app_title(const app_t *a) { return a->name && *a->name ? a->name : tr(a->title); }

extern const app_t apps[];
extern const int app_count; /* the menu's: the first ones; the grouped ones follow up to app_total */
extern const int app_total;
void apps_init(void);                  /* background work that outlives an open app (the timer) */
/* the Settings app's link to the device: the host owns the panel's brightness and keeps the settings (firmware: NVS);
   without one (the web simulator) the app keeps brightness itself and saves nothing */
void apps_settings_host(int (*brightness)(void), void (*set_brightness)(int pct), void (*save)(void), void (*force)(int pct));
void apps_save(void); /* keep the settings, through the host */
void shell_find(bool on);               /* «Я здесь!»: loud and blinking until a touch, a button or a minute */
bool shell_finding(void);
void shell_alarm(bool on);               /* an alarm rings over everything (alarm.c): lit, the lock and Bib's face put by */
void shell_lock(bool on);                /* the pocket lock: see-through, nothing answers; hold the circle to open */
bool shell_locked(void);
bool shell_covered(void);                /* an alarm or the timer rings over the page: a game stands still */
void apps_find_light(bool on);          /* the screen at full while he calls */
void apps_version(const char *version); /* the firmware's, shown at the foot of the settings panel */
void apps_on_restart(void (*restart)(void)); /* the «About» page's button; without a host (the web simulator) there is none */
    /* force: show this % for now, never kept (-1: the owner's own again): the torch's full, the night's dim */
void apps_night(bool sched, int from, int to); /* night's schedule: on at `from`, off at `to` (hours, wrapping midnight) */
void apps_night_set(bool on);               /* night by hand now, till the schedule's next start or end */
void apps_night_level(int pct);             /* the night's brightness, 5..100 (25 at first); all kept by the host */
int apps_night_pct(void);
bool apps_night_on(void);                   /* the schedule is on */
int apps_night_from(void);
int apps_night_to(void);
bool apps_night_now(void);                  /* it is night now: dim, silent, no pop-ups */
const char *apps_xo_report(void);       /* noughts and crosses: the board and the turn, for the checks */
void apps_maze_solve(void);              /* the ball onto the mark (bibsim) */
void apps_dice_roll(int sides);           /* open the dice and throw this one (debug: dice 20) */
const char *apps_dice_tally(void);        /* this die's throws and their sum: "3:27" */
const char *apps_dice_timing(void);    /* the last roll: frames and the time spent drawing the dice (debug: dicet) */
const char *apps_dice_report(void);
const char *apps_timer_foot(void);  /* the time left shown at the foot of Bib's face, "" when no timer is at work */
const char *apps_panel_foot(void);  /* the settings panel's foot: "alarm" (the next one), "version", "said", "-" closed */
const char *apps_reaction_report(void); /* the last try: "243" (ms), "early"; "" none yet */    /* the last roll, e.g. "2d6:3+5=8", "d20adv:7,15=15"; "" while rolling or before */
void shell_home(void);                 /* back to Bib */
void shell_back(void);                 /* out of the open app, the way the bottom button would */
void shell_updating(void);             /* "Обновление" over everything, held lit: the panel or the app is flashing */
void shell_update_progress(int step, int percent); /* step 1: receiving and writing it, 2: checking it */
void shell_updating_end(void);         /* it did not work out: back to what was there */
int64_t shell_local_time(void);        /* seconds, already shifted to the local zone: feed it to gmtime_r */
void shell_battery(int percent, bool charging); /* from the power chip; -1 = unknown */
int shell_battery_level(bool *charging);        /* -1 = unknown */
const char *shell_battery_text(void);           /* "82%", "82%+" while charging, "--" */
lv_draw_buf_t *shell_icon(int icon);   /* an app's icon sprite, to show inside an app */

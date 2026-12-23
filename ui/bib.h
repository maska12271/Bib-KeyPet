/* Bib: the character screen. Portable LVGL code, shared by the simulator and the firmware. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>

#include "moods.h"

enum { BIB_BTN_PWR, BIB_BTN_BOOT };
enum { BIB_ACT_FEED, BIB_ACT_PLAY };

typedef struct {
    const char *mood;     /* what the face shows now */
    const char *reaction; /* "" when none */
    int steps;
    float tilt_x, tilt_y, shake;
    bool face_down;
    float frame_ms; /* face update + render, smoothed */
    /* the pet */
    float food, energy, fun, love, walk, day_mood;
    bool asleep, auto_mood;
    int hour;
    int mood_id;  /* the mood shown, BIB_* */
    bool petting; /* a finger stroking him now */
} bib_info_t;

void bib_create(lv_obj_t *parent);
void bib_set_mood(int mood);                      /* pin a mood by hand (turns the automatic one off) */
void bib_auto(bool on);                           /* mood follows the pet's needs and day */
void bib_time(int64_t unix_s, int tz_min);        /* wall clock, call often; the pet catches up any gap */
void bib_action(int act);                         /* BIB_ACT_*: feed, play */
void bib_feed_start(void);                        /* «Кормить»: three foods to pick from, then drag it onto his face */
bool bib_feed_pos(int i, int *x, int *y);         /* where food i of the three hangs while picking, -1: the chosen one (false: none) */
void bib_hiccups(void);                           /* hiccups start now (they also come on by themselves now and then) */
bool bib_hiccupping(void);
void bib_daydream(void);                          /* as if nothing had happened for a while: he drifts off */
bool bib_dreaming(void);
enum { WISH_NONE, WISH_FOOD, WISH_TOY };
int bib_wish(void); /* what the daydream now going on wishes for (a cloud over him), WISH_NONE: nothing */
const char *bib_puke_report(void);
float bib_face_fps(void);                         /* face frames drawn a second (calm: about 10), for the simulator */                /* the gag's splash: "<drops in the air>/<puddle 0|1>" */
const char *bib_feed_report(void);                /* "<off|pick|on>:<bites>:<food, or a+b+c while picking>:<ok|full>" */
bool bib_can_feed(void);                          /* false after he turned food down, until he is hungry again */
void bib_feed_stop(void);                         /* the food goes (play is starting) */
void bib_play_start(void);                        /* «Играть»: three toys to pick, then play with him (play.c) */
bool bib_can_play(void);                          /* false after he was too tired to play, until he has rested */
/* for play.c: his body */
void bib_tongue(bool on, float x, float y);       /* his tongue out from under his eyes to a screen point, or in */
float bib_tongue_reach(float t, float out, float hold, float in); /* how far out it is then, 0..1; < 0: back */
void bib_lunge(float dx, float dy);               /* a pounce or a headbutt toward a direction, px; springs back */
void bib_bump(float v);                           /* a squash (+) or stretch (-) kick */
void bib_tilt(float *x, float *y);                /* where downhill is, -1..1 (imu.h) */
/* The pet state to persist, and restoring it (false if it is from another version). */
const void *bib_pet_state(size_t *size);
bool bib_pet_restore(const void *data, size_t size);
/* Things he reacts to, each can be switched off (the debug page, filming) */
enum { BIB_F_SHAKE, BIB_F_BLOW, BIB_F_FACEDOWN, BIB_F_VOICE, BIB_F_BATTERY, BIB_F_TIME, BIB_F_NOISE,
       BIB_F_FRIEND, /* the other Bib (friend.h): noticing it, feelings */
       BIB_F_POCKET, /* the pocket lock by itself, when he is carried with the screen dark */
       BIB_F_GOAL,    /* the day's steps: he asks for a walk, is glad when they are made (day.c) */
       BIB_F_MORNING, /* the forecast in the morning (day.c) */
       BIB_F_COUNT };
void bib_feature(int f, bool on);
bool bib_feature_on(int f);
void *bib_pet(void); /* the live pet_t (pet.h), for the debug page */
void bib_dev(bool on);                    /* developer mode: a wireframe of the eyes and a HUD over the face (for filming) */
bool bib_dev_on(void);
void bib_dev_note(const char *line);      /* the host's line for the HUD: memory, the panel */
void bib_power(int seconds);             /* fall asleep (screen off, no drawing) after this long left alone; 0 = never */
int bib_power_after(void);
void bib_hold_awake(bool on);              /* an app that is there to be looked at keeps him awake */
void bib_covered(bool on);                 /* something lies over all of him (an update): his face is not drawn */
bool bib_carried(void); /* dark and on the move for a while: in a pocket or a bag */
void bib_lock(bool on); /* the pocket lock: touches and motion no longer keep the screen on */
void bib_motion_counts(bool on); /* moving the device counts as using it (a tilt game is open) */
int bib_display_level(void);               /* the panel: 0 off, 25 dimmed (about to sleep), 100 */
void bib_eco(bool on);                     /* energy saving: fewer frames, the eyes ignore the tilt, no listening for breath or bangs */
bool bib_eco_on(void);
bool bib_mic_wanted(void);                 /* Bib listens: the host may switch the microphone off when he does not */
void bib_wake(void);                       /* something to look at: wake up */
void bib_wake_up(void);                   /* power-on: eyes open out of black, sleepy, a shake, playful */
void bib_shake_ok(bool ok);                /* false while an app wants the shakes for itself */
void bib_battery(int pct, bool charging); /* plugged in he cheers up (not fed by it); under 10% he is tired */
void bib_pet_rebase(int64_t now); /* the clock jumped (a made-up time replaced by the real one): do not age him for it */
void bib_imu(float ax, float ay, float az, float dt); /* accelerometer in g, device axes, see imu.h */
void bib_button(int id);                          /* short press of a side button */
void bib_meet(void);                              /* hand him to someone: he decides if he likes them */
bool bib_display_on(void);                        /* false: lying face down, the screen may go dark (nothing is drawn) */
void bib_seen(void);                              /* someone touched him or pressed a button: after hours alone he greets or sulks */
enum { BIB_GAME_WON, BIB_GAME_LOST, BIB_GAME_RECORD };
void bib_game(int result);                        /* BIB_GAME_*, his side: he beat you, you beat him, a new best with him */
enum { BIB_CALL_ANSWERED, BIB_CALL_DECLINED, BIB_CALL_MISSED, BIB_PAIRED };
void bib_phone(int what);                         /* BIB_CALL_*: how a call went, the phone paired */
void bib_note(void);                              /* a new notification: a pile of them at once dismays him */
void bib_friend(int near);                        /* the other Bib's distance, PET_NEAR_* (pet.h): his mood tree reads it */
/* a still portrait of a mood: both eyes, looking ahead, into a size*size RGB565 buffer (the display's byte order) */
void bib_portrait(int mood, uint16_t *buf, int size);
void bib_portrait_cut(int mood, uint32_t *argb, int size); /* the eyes alone, see-through around them (ARGB8888) */
void bib_portrait_look(int mood, uint16_t *buf, int size, float dx, float dy); /* looking aside: radians, + right, down */
void bib_get_info(bib_info_t *out);
const char *bib_mood_name(int mood);
void bib_react(int mood, float secs, const char *name); /* show a mood for a while, e.g. when the timer rings */
void bib_overslept(void);                               /* an alarm snoozed or rung long: groggy and cross for a while */
void bib_glance(float x, float y, float secs);         /* look at a screen point for a while (0 secs: stop) */
enum { BIB_SWIPE_UP = -2, BIB_SWIPE_LEFT = -1, BIB_SWIPE_RIGHT = 1, BIB_SWIPE_DOWN = 2 };
void bib_on_swipe(void (*cb)(int dir));                  /* a quick one-way flick on the face: BIB_SWIPE_* */
int bib_find_mood(const char *name); /* -1 if unknown */
/* the slowest frame of the last secs seconds (ms, 0: none drawn), and what he showed then (mood, reaction or "") */
float bib_frame_worst(int secs, const char **mood, const char **reaction);
/* Debug keys: '1'..'9','0','-','=' moods, ' ' next mood, 'b' blink, 'm' meet */
void bib_key(char k);

/* The phone (an iPhone, or the Android app) as the UI sees it: what the phone told us and what we ask it to do.
   The host fills it in (firmware: BLE with ANCS, AMS and a HID key; simulator: a fake phone) and carries out the commands.
   Nothing here needs an app on the phone. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

enum { PHONE_OFF, PHONE_PAIRING, PHONE_ON };
enum {
    PHONE_NOTE_DISMISS, /* ANCS negative action: clears it on the phone too */
    PHONE_CALL_ANSWER,  /* ANCS positive / negative on the incoming-call notification */
    PHONE_CALL_DECLINE,
    PHONE_PLAY_PAUSE,   /* AMS remote commands */
    PHONE_NEXT,
    PHONE_PREV,
    PHONE_VOL_UP,
    PHONE_VOL_DOWN,
    PHONE_SHUTTER,      /* HID consumer key "volume up": the Camera app's shutter */
    PHONE_PAIR_OK,      /* the passkey matches */
    PHONE_PAIR_CANCEL,
    PHONE_FIND_PHONE,   /* only the Android app can: ring the phone */
    PHONE_FIND_STOP,
    PHONE_FOUND,        /* Bib itself was found: the app's «Найти» is over */
    PHONE_LIST_DONE,    /* «Список»: ticked, unticked on Bib (uid: the item) */
    PHONE_LIST_UNDONE,
    PHONE_SEEK,         /* music: play from second uid (the Android app; the iPhone cannot be told a place) */
    PHONE_SHUFFLE,      /* music: the iPhone's next shuffle / repeat mode (AMS); Android does not tell us its modes */
    PHONE_REPEAT,
    PHONE_CALL_END,     /* a call answered on Bib (the Android app): hang up */
    PHONE_CALL_PHONE,   /* from the phone's loudspeaker to its earpiece: it goes on there */
    PHONE_CALL_MUTE,    /* ringing: silence it, on the phone too (the host also sends the volume-down key) */
    PHONE_CMD_COUNT
};

/* ---------- host -> UI ---------- */
void phone_link(int state, uint32_t code);                                     /* PHONE_PAIRING: show the 6-digit code */
void phone_note(uint32_t uid, const char *app, const char *title, const char *text, int hour, int min, bool quiet); /* quiet: no banner */
void phone_note_gone(uint32_t uid);
void phone_card(const char *app, const char *title, const char *text, void (*open)(void)); /* Bib's own: a notification's banner (the
    title on up to three lines), kept nowhere; not at night nor while notifications are off. open: tapped, or the top button */
void phone_call(uint32_t uid, const char *name, const char *kind);             /* name NULL: the call is over */
void phone_call_talk(uint32_t uid, const char *name, int secs); /* the Android app: a call answered on Bib goes on, this long already */
void phone_call_gone(void); /* it went on without Bib (answered on the phone), or is over: no missed call */
void phone_track(const char *title, const char *artist, int dur_s, float pos_s, bool playing); /* title NULL: nothing */
void phone_volume(float v);                                                     /* 0..1 */
void phone_queue(int shuffle, int repeat); /* the iPhone's shuffle and repeat: 0 off, 1 one, 2 all (-1: not told) */

void phone_find_ack(void);  /* the app is ringing */
void phone_find_over(void); /* the phone was found there */

/* ---------- UI -> host ---------- */
void phone_found(void);
void phone_list_tick(uint32_t id, bool done);
void phone_drawable_only(char *s); /* drops what the fonts cannot draw (emoji) */
void phone_on_command(void (*cb)(int cmd, uint32_t uid));
const char *phone_command_name(int cmd);

/* ---------- for the shell and the app list ---------- */
bool phone_button(int id);      /* the pairing, call and banner overlays take the side buttons first */
const char *phone_where(void);  /* "pair", "call", "talk" or "banner" while one is up, else NULL */
void phone_notify_open(lv_obj_t *scr);
void phone_notify_close(void);
bool phone_notify_button(int id);
bool phone_notify_gesture(int dir); /* an open one: a swipe left, right or down goes back to the list */
void phone_music_open(lv_obj_t *scr);
void phone_music_close(void);
bool phone_music_button(int id);
void phone_find_open(lv_obj_t *scr);
void phone_find_close(void);
bool phone_find_button(int id);
const char *phone_find_state(void); /* "idle", "calling", "ringing" or "noapp" */
void phone_camera_open(lv_obj_t *scr);
void phone_camera_close(void);
bool phone_camera_button(int id);
void phone_on_input(int (*ready)(void)); /* host: does the phone listen to Bib's keys (the shutter): 1 yes, 0 not yet, -1 not asked */

/* ---------- a computer: Bib as a touchpad ----------
   The firmware is a second HID service to it (mouse, keys, media keys): a finger moves the pointer and scrolls, the top
   button is the right click. */
enum { HOST_OFF, HOST_PAIRING, HOST_ON };
enum { HOST_CLICK, HOST_MOVE,  /* the mouse: HOST_MOVE carries dx, dy in px */
       HOST_DOWN, HOST_UP,     /* the left button held (a drag: windows, files, a selection) and let go */
       HOST_SCROLL,            /* dy wheel notches, > 0: the page goes down */
       HOST_PLAY_PAUSE, HOST_TRACK_NEXT, HOST_TRACK_PREV, HOST_VOL_UP, HOST_VOL_DOWN, /* media keys */
       HOST_RIGHT };           /* the right button: a click */
void phone_host(int state, uint32_t code);                 /* host -> UI: a computer came (HOST_PAIRING: the code), or went */
int phone_host_state(void);
void phone_on_host(void (*cb)(int what, int dx, int dy));  /* UI -> host */

/* What notifications show on a screen anyone can glance at. HIDE (the default): the app and the time; the sender and
   the text only once you open one. OPEN: everything. OFF: nothing is fetched from the phone at all (calls still ring).
   Codes, passwords and banks are never kept, in any mode. */
enum { PHONE_PRIV_OPEN, PHONE_PRIV_HIDE, PHONE_PRIV_OFF, PHONE_PRIV_COUNT };

/* Bluetooth: the switch on the settings panel (the host keeps it and takes the radio off the air), and the page that
   holding it opens: who is connected, forgetting everyone */
enum { PEER_PHONE, PEER_APP, PEER_COMPUTER, PEER_UNKNOWN }; /* PHONE: an iPhone; APP: the Android app */
typedef struct {
    int role;
    bool encrypted, ready, ancs; /* ready, ancs: the iPhone's services looked up, and it lets notifications through */
} phone_peer_t;
typedef struct { int n; char name[20]; phone_peer_t peer[5]; } phone_bt_t; /* name: what Bib is listed as */
enum { BT_FORGET_ALL, BT_ON, BT_OFF };
void phone_on_bt(void (*query)(phone_bt_t *out), void (*act)(int what));
void phone_set_bt(bool on); /* the host is told through act(); keeping it is the caller's (apps_save) */
bool phone_bt_on(void);
const char *phone_bt_name(void); /* what Bib is listed as, "" when nobody can say */
void phone_bt_open(lv_obj_t *scr);
void phone_bt_close(void);

/* A page that cannot work says what is missing instead: true, and the page builds nothing else. The notice opens the
   page `id` anew by itself once that is no longer so. */
enum { NEED_BT,     /* Bluetooth on */
       NEED_PHONE,  /* an iPhone or the Android app */
       NEED_APP };  /* the Android app */
bool phone_missing(lv_obj_t *scr, int need, int icon, const char *id);
void phone_set_privacy(int mode);
void phone_hush(bool hush);   /* night: notifications are kept, but no banner and no waking him */
int phone_privacy(void);
int phone_note_count(void); /* notifications kept */
int phone_secret_count(void); /* of them, those whose words were not kept */
void phone_remote_open(lv_obj_t *scr);
void phone_remote_close(void);
bool phone_remote_button(int id);

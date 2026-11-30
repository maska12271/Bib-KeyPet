/* Boba and Biba: two Pips that notice each other and send feelings, over Bluetooth with no link between them.
   Each puts a marker in its broadcast (the scan response's manufacturer data) and listens for the other's in short scans:
     [0] 'p' (version 1)   [1..3] the Pip's id   [4] the mood it shows   [5] FRIEND_F_* flags
     [6] a feeling sent: low 4 bits which (1..8, 0 none), high 4 bits its number (1..15)
     [7] high 4 bits: the number of the last feeling it got from its friend (the sender sees it arrived)
   The signal strength says how near. They are introduced once (both open the app, held together, «Познакомить»): after
   that each listens only for the other and ignores every other Pip. The host does the radio (firmware: ble.c; the
   simulator: a pretend second Pip). A feeling waits in the marker until the friend has it, an hour at most. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FRIEND_MARKER 8
enum { FRIEND_F_PETTED = 1, FRIEND_F_MEETING = 2, FRIEND_F_ASLEEP = 4 };
#define FRIEND_FEELINGS 8

/* ---------- the radio (the host) ---------- */
void friend_self(const uint8_t id[3]);                                     /* who this Pip is (from its address) */
int friend_marker(uint8_t out[FRIEND_MARKER]);                             /* what to broadcast now; 0: nothing (off) */
void friend_on_marker(void (*changed)(void));                              /* it changed: put it on the air again */
void friend_heard(const uint8_t *m, int len, int rssi, const char *name);  /* a marker heard; name: its Bluetooth name or NULL */
void friend_listen(int *every_ms, int *window_ms);                         /* how to listen now; every 0: not at all */

/* ---------- kept across restarts (the host's "friend") ---------- */
void friend_on_save(void (*save)(const void *data, size_t size));
void friend_restore(const void *data, size_t size);
void friend_forget(void);
const char *friend_name(void); /* "" until introduced */

/* ---------- the app, named after the friend ---------- */
extern char friend_label[24]; /* «Друг» until they are introduced */
void friend_init(void);
void friend_open(lv_obj_t *scr);
void friend_close(void);
bool friend_button(int id);
void friend_send(int feeling);   /* 1..FRIEND_FEELINGS */
void friend_meet(bool on);       /* looking for a Pip to be introduced to */
void friend_pair(const uint8_t id[3], const char *name); /* introduced without looking (the simulator, the debug link) */
const char *friend_report(void); /* "friend=<name|-> near=<0..4> rssi=<dBm, 0 away> fsent=<feeling><+ delivered|~ waiting|-> fgot=<feeling|0> meeting=<0|1>" */

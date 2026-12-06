/* Boba and Biba: two Bibs that notice each other and send feelings, over Bluetooth with no link between them.
   Each puts a marker in its broadcast (the scan response's manufacturer data) and listens for the other's in short scans:
     [0] 'p' (version 1)   [1..3] the Bib's id   [4] the mood it shows   [5] FRIEND_F_* flags
     [6] a feeling sent: low 4 bits which (1..8, 0 none), high 4 bits its number (1..15)
     [7] high 4 bits: the number of the last feeling it got from its friend (the sender sees it arrived)
   The signal strength says how near. They are introduced once (both open the app, held together, «Познакомить»): after
   that each listens only for the other and ignores every other Bib. The host does the radio (firmware: ble.c; the
   simulator: a pretend second Bib). A feeling waits in the marker until the friend has it, an hour at most.
   Far apart, both phones carry the same markers over the internet (friend_far*): feelings and games work as when
   near, the reactions to being near do not happen. Heard by radio, the friend's carried markers are ignored.
   Being introduced, the two also swap public keys over the radio (in turns with the marker: 'k', id, part 0..3, 16 bytes)
   and so share a secret only they know; each hands it to its own phone as the code for the far way (friend_code).
   None of this needs a phone. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FRIEND_MARKER 8
#define FRIEND_AIR 21    /* the longest thing put on the air: a quarter of a public key */
#define FRIEND_KEY 64    /* a public key (P-256, x and y) */
#define FRIEND_SECRET 10 /* the secret the two share */
enum { FRIEND_F_PETTED = 1, FRIEND_F_MEETING = 2, FRIEND_F_ASLEEP = 4 };
#define FRIEND_FEELINGS 8

/* ---------- the radio (the host) ---------- */
void friend_self(const uint8_t id[3]);                                     /* who this Bib is (from its address) */
int friend_marker(uint8_t out[FRIEND_MARKER]);                             /* what it has to say now; 0: nothing (off) */
int friend_air(uint8_t out[FRIEND_AIR]);                                   /* what to broadcast now: that, or part of a key */
/* the key exchange (ECDH): a fresh pair, giving the public key; then the secret from the other's public key. Both are
   called from friend.c's own timer only (the UI task) */
void friend_on_crypto(bool (*keypair)(uint8_t pub[FRIEND_KEY]),
                      bool (*agree)(const uint8_t their[FRIEND_KEY], uint8_t secret[FRIEND_SECRET]));
const char *friend_code(void); /* the shared secret as the phones' 16-letter code; "" none */
void friend_on_marker(void (*changed)(void));                              /* it changed: put it on the air again */
void friend_heard(const uint8_t *m, int len, int rssi, const char *name);  /* a marker heard; name: its Bluetooth name or NULL */
void friend_listen(int *every_ms, int *window_ms);                         /* how to listen now; every 0: not at all */

/* ---------- far apart: the phones carry the markers (the host: lines over the debug link) ---------- */
void friend_on_far(void (*send)(const uint8_t m[FRIEND_MARKER])); /* give this marker to the phone */
void friend_far(bool up, bool peer);     /* the phone: relaying (said again at least every 150 s), the friend there too */
void friend_far_heard(const uint8_t *m); /* the friend's marker (FRIEND_MARKER bytes), through the phones */

/* ---------- kept across restarts (the host's "friend") ---------- */
void friend_on_save(void (*save)(const void *data, size_t size));
void friend_restore(const void *data, size_t size);
void friend_forget(void);
bool friend_line(char *t, size_t size); /* the Bluetooth page: who the friend is and whether it is heard (true) */
const char *friend_name(void); /* "" until introduced */
const char *friend_off(void);  /* why the other one cannot be reached: Bluetooth or «Друг рядом» off; NULL: it can */

/* ---------- the app, named after the friend ---------- */
extern char friend_label[24]; /* "" until they are introduced */
void friend_init(void);
void friend_open(lv_obj_t *scr);
void friend_close(void);
bool friend_button(int id);

/* ---------- games with the friend: the invitation and the moves; the apps draw the boards ---------- */
enum { FRIEND_GAME_NONE, FRIEND_GAME_INVITING, FRIEND_GAME_ASKED, FRIEND_GAME_PLAYING, FRIEND_GAME_GONE };
enum { FRIEND_KIND_XO, FRIEND_KIND_RPS, FRIEND_KIND_SEA, FRIEND_KINDS };
int friend_game(void);              /* FRIEND_GAME_* */
int friend_game_kind(void);         /* FRIEND_KIND_* of the game asked about or played */
bool friend_game_on(int kind);      /* that one is being played */
void friend_game_invite(int kind);  /* he is asked on his screen */
void friend_game_answer(bool yes);  /* to the friend's invitation; yes opens the board */
void friend_game_leave(void);
int friend_game_side(void);         /* 0: crosses, who asked and starts; 1: noughts */
int friend_game_round(void);        /* grows with each game begun */
const char *friend_game_why(void);  /* GONE: what happened */
void friend_game_moved(int value);  /* my move (0..255): only once friend_game_seen() */
bool friend_game_seen(void);        /* the friend has taken my last move */
int friend_game_take(void);         /* the friend's new move, -1 none; taking it tells him so */
void friend_game_reply(int r);      /* an answer (1..15) to the move just taken: a shot's result */
int friend_game_answer_for_me(void); /* his answer to my last move, -1 not yet */
bool friend_card_button(int id);    /* the invitation card takes the side buttons first */
void friend_send(int feeling);   /* 1..FRIEND_FEELINGS */
void friend_meet(bool on);       /* looking for a Bib to be introduced to */
void friend_pair(const uint8_t id[3], const char *name); /* introduced without looking (the simulator, the debug link) */
bool friend_meeting(void);        /* being introduced: the screen stays on */
const char *friend_report(void); /* "friend=<name|-> near=<0..4> rssi=<dBm, 0 away> fsent=<feeling><+ delivered|~ waiting|-> fgot=<feeling|0> meeting=<0|1> fview= game= far=<0 no|1 relaying|2 the friend too> fcode=<code|->" */

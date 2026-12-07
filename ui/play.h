/* Playing with Bib (play.c): «Играть» lays out three toys, a tap picks one, then a game on his face. Driven by bib.c. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>

enum { PLAY_DOWN, PLAY_MOVE, PLAY_UP };

void play_create(lv_obj_t *parent);        /* from bib_create: the toys' objects (drawn on first use) */
void play_update(float dt);                /* every frame, from bib.c */
bool play_touch(int what, float x, float y); /* a finger on his face (PLAY_*); true on PLAY_DOWN: a toy took this press */
void play_stop(void);
bool play_busy(void);                      /* toys out (picking or playing) */                      /* everything goes at once (feeding is starting) */
bool play_pos(int i, int *x, int *y);      /* for the simulator: toy i while picking, -1: what to touch in the game now */
const char *play_report(void);             /* "<off|pick|ball|laser|bubbles|snub>:<catches>:<ok|no>:<his own bumps and pops>" */

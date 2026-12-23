/* More games (games.c): rock paper scissors and sea battle, with Bib or with the friend's Bib (friend.h carries the
   moves); the tower and the rim runner, for one. Each is an app in the "games" group of apps.c. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void rps_open(lv_obj_t *scr);
void rps_close(void);
void sea_open(lv_obj_t *scr);
void sea_close(void);
void tower_open(lv_obj_t *scr);
void tower_close(void);
bool tower_button(int id);
void runner_open(lv_obj_t *scr);
void runner_close(void);
bool runner_button(int id);
/* small effects over a game's page: each cleans up after itself */
void fx_burst(lv_obj_t *scr, int x, int y, uint32_t color, int n, int reach);
void fx_ring(lv_obj_t *scr, int x, int y, uint32_t color, int reach);
#define FX_PEEK_Y 445 /* under the row of choices */
void fx_peek(lv_obj_t *scr, int mood, int y); /* Bib looks in from below for two seconds: BIB_*, his side of how it ended */
/* The best of each, kept by the host across restarts (NVS `best`): written only when one is beaten. 0: none yet */
typedef struct { uint16_t ball, reaction, tower, runner, maze, maze_t[4]; } scores_t; /* reaction: ms; maze: the level reached, 0..3;
                                                          maze_t: each level's best time, tenths of a second */
extern scores_t scores;
void scores_keep(void);
void scores_on_save(void (*save)(const void *data, size_t size));
void scores_restore(const void *data, size_t size);
const char *games_report(void); /* "rps=.. sea=.. tower=.. run=..": for the checks */

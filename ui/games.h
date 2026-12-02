/* More games (games.c): rock paper scissors and sea battle, with Bib or with the friend's Bib (friend.h carries the
   moves); the tower and the rim runner, for one. Each is an app in the "games" group of apps.c. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>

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
const char *games_report(void); /* "rps=.. sea=.. tower=.. run=..": for the checks */

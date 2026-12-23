/* The forecast the phone sends (the Bib app), kept for the next day, and the «Погода» app that shows it.
   One line (all times are the phone's local time, temperatures in whole °C, codes are WMO weather codes):
     <fetched, local seconds> <now_t> <now_code> <min> <max> <code> <rain%> <min1> <max1> <code1> <rain1%>
     <hours "h,t,code;h,t,code;..." or "-"> <city, may have spaces>
   The first four numbers after the time and the next four are today and tomorrow. The hours may end with today's
   sunrise and sunset, ";sun0841-1535" (or "sun0841-1535" alone for no hours): firmware from before stops reading there. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>

#define WEATHER_TOWNS 3
bool weather_set(const char *line);   /* the first town; false: not understood, nothing changed */
bool weather_set_town(int i, const char *line); /* 0 .. WEATHER_TOWNS - 1 */
void weather_count(int towns);        /* forget the towns from this one on */
bool weather_gesture(int dir);        /* a flick left / right: the next town / the one before */
/* the first town's day, by a forecast fresh enough (false: none): the sky in words; wet: rain, not snow; rain in % */
bool weather_today(const char **sky, int *min, int *max, int *rain, bool *wet);
const char *weather_report(void);     /* "none" or "t=<now>,days=<since fetched>,page=<n>": for the checks */
void weather_open(lv_obj_t *scr);
void weather_close(void);
bool weather_button(int id);          /* top: the hours / back to today */

/* The forecast the phone sends (the Pip app), kept for the next day, and the «Погода» app that shows it.
   One line (all times are the phone's local time, temperatures in whole °C, codes are WMO weather codes):
     <fetched, local seconds> <now_t> <now_code> <min> <max> <code> <rain%> <min1> <max1> <code1> <rain1%>
     <hours "h,t,code;h,t,code;..." or "-"> <city, may have spaces>
   The first four numbers after the time and the next four are today and tomorrow. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>

bool weather_set(const char *line);   /* false: not understood, nothing changed */
const char *weather_report(void);     /* "none" or "t=<now>,days=<since fetched>,page=<n>": for the checks */
void weather_open(lv_obj_t *scr);
void weather_close(void);
bool weather_button(int id);          /* top: the hours / back to today */

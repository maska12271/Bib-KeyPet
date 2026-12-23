/* What Bib says once a day, by himself, on a card over his face: the forecast in the morning, a walk when few steps were
   made, and the day's steps reached. Only when he is awake and looked at, never at night: he does not light the screen for it. */
#pragma once
#include <stdbool.h>

#define STEP_GOAL 5000 /* a day's steps */
void day_create(void);
const char *day_report(void); /* "<morning said><walk asked><goal reached>", 0 or 1 each: for the checks */

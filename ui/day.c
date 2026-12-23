#include "day.h"
#include "alarm.h"
#include "bib.h"
#include "lang.h"
#include "lvgl.h"
#include "phone.h"
#include "shell.h"
#include "weather.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SEEN_S 2 /* looked at this long, nothing else going on */
static struct {
    int64_t day;
    bool greeted, asked, cheered;
    int seen;
} d = {.day = -1};

static void open_weather(void) { shell_open_from_face("weather"); }
static void open_care(void) { shell_open_from_face("care"); }

static void tick(lv_timer_t *t)
{
    (void)t;
    if (!alarm_clock_known()) return;
    int64_t now = shell_local_time();
    int hour = (int)(now / 3600 % 24);
    bib_info_t in;
    bib_get_info(&in);
    if (now / 86400 != d.day) { /* a new day; just switched on, a goal reached before is no news */
        d.cheered = d.day < 0 && in.steps >= STEP_GOAL;
        d.day = now / 86400, d.greeted = d.asked = false;
    }
    bool free_ = !strcmp(shell_where(), "bib") && bib_display_on() && !in.asleep && !*in.reaction && !apps_night_now() &&
                 phone_privacy() != PHONE_PRIV_OFF;
    d.seen = free_ ? d.seen + 1 : 0;
    if (d.seen < SEEN_S) return;
    char title[64], text[64];
    int min, max, rain;
    const char *sky;
    bool wet;
    if (!d.greeted && hour >= 5 && hour < 11 && bib_feature_on(BIB_F_MORNING) && weather_today(&sky, &min, &max, &rain, &wet)) {
        d.greeted = true;
        snprintf(title, sizeof title, "%d…%d°, %s", min, max, sky);
        phone_card(tr(TX_MORNING), title, tr(wet && rain >= 50 ? TX_UMBRELLA : max <= 0 ? TX_DRESS_WARM : TX_NICE_DAY), open_weather);
        bib_react(BIB_HAPPY, 3, "good morning");
    } else if (!bib_feature_on(BIB_F_GOAL)) return;
    else if (!d.cheered && in.steps >= STEP_GOAL) {
        d.cheered = d.asked = true;
        snprintf(title, sizeof title, tr(TX_GOAL_DONE), STEP_GOAL);
        phone_card(tr(TX_BIB), title, tr(TX_GOAL_PROUD), open_care);
        bib_react(BIB_AMAZED, 4, "goal");
    } else if (!d.asked && hour >= 16 && hour < 20 && in.steps < STEP_GOAL / 2) {
        d.asked = true;
        snprintf(text, sizeof text, tr(TX_GOAL_SO_FAR), in.steps, STEP_GOAL);
        phone_card(tr(TX_BIB), tr(TX_GOAL_ASK), text, open_care);
        bib_react(BIB_CURIOUS, 3, "walk?");
    }
}

void day_create(void) { lv_timer_create(tick, 1000, NULL); }

const char *day_report(void)
{
    static char r[4];
    r[0] = (char)('0' + d.greeted), r[1] = (char)('0' + d.asked), r[2] = (char)('0' + d.cheered);
    return r;
}

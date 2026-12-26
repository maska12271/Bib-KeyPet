/* Small procedural sprites for effects around the face, drawn once into ARGB8888 buffers. Pure C. */
#pragma once
#include <stdint.h>

void doodle_rain_cloud(uint32_t *px, int w, int h); /* dark rain cloud, about 170x80 */
/* food for feeding him, each filling a square (about 72x72): a cookie, an apple, cheese, a carrot, a doughnut, a strawberry,
   a banana, pizza, a sweet, watermelon */
enum { FOOD_COOKIE, FOOD_APPLE, FOOD_CHEESE, FOOD_CARROT, FOOD_DONUT, FOOD_STRAWBERRY, FOOD_BANANA, FOOD_PIZZA, FOOD_CANDY,
       FOOD_WATERMELON, FOOD_COUNT };
void doodle_food(int food, uint32_t *px, int w, int h);
void doodle_food_rows(int food, uint32_t *px, int w, int y0, int y1); /* only rows y0..y1-1: to draw it a little at a time */
const char *doodle_food_name(int food); /* "cookie", "apple"...: for the simulator's status */

/* toys for playing with him, each filling a square: the picker's three (a beach ball, a laser dot, bubbles), then the
   laser's dot, one bubble and a bubble's pop as they look in the game */
enum { TOY_BALL, TOY_LASER, TOY_BUBBLES, TOY_DOT, TOY_BUBBLE, TOY_POP };
void doodle_toy(int toy, uint32_t *px, int w, int h);

/* a cartoon gag (after a shaking): a round green drop filling a square, and the puddle they make (about 2.6:1) */
enum { SPLASH_DROP, SPLASH_PUDDLE, SPLASH_TEAR }; /* TEAR: a teardrop (about 0.7:1), the hungry Bib's drool */
void doodle_splash(int kind, uint32_t *px, int w, int h);

/* App icons, about 150x150: a thin line drawing */
enum { ICON_CLOCK, ICON_TIMER, ICON_TORCH, ICON_BIB, ICON_GAME, ICON_BELL, ICON_MUSIC, ICON_CAMERA,
       ICON_STOPWATCH, ICON_NOISE, ICON_XO, ICON_EIGHT, ICON_COIN, ICON_DICE, ICON_MAZE, ICON_REMOTE, ICON_BT, ICON_WEATHER, ICON_FIND, ICON_LIST, ICON_FRIEND,
       ICON_RPS, ICON_SEA, ICON_TOWER, ICON_RUNNER, ICON_ASK, ICON_ALARM, ICON_QR, ICON_GALLERY, ICON_CAL, ICON_COUNT };
enum { GLYPH_SETTINGS = ICON_COUNT, GLYPH_SUN, GLYPH_SPEAKER, GLYPH_LEAF, GLYPH_CHAT, GLYPH_BELL_OFF, GLYPH_BOLT, GLYPH_MOON, GLYPH_CLOUD, GLYPH_DROPS, GLYPH_FLAKES, GLYPH_FOG,
       GLYPH_DRIZZLE, GLYPH_POUR, GLYPH_SLEET_DROPS, GLYPH_SLEET_FLAKE, GLYPH_BLIZZARD,
       GLYPH_LOCK }; /* masks only */
void doodle_icon(int icon, uint32_t ink, uint32_t line, uint32_t *px, int w, int h);
void doodle_icon_mask(int icon, uint8_t *a8, int stride, int size); /* just the symbol as coverage, for a menu row */

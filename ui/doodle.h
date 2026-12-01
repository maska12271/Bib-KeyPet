/* Small procedural sprites for effects around the face, drawn once into ARGB8888 buffers. Pure C. */
#pragma once
#include <stdint.h>

void doodle_rain_cloud(uint32_t *px, int w, int h); /* dark rain cloud, about 170x80 */

/* App icons, about 150x150: a glass disc with a white symbol, a thin line drawing, or a mosaic of cells */
enum { ICON_STYLE_GLASS, ICON_STYLE_OUTLINE, ICON_STYLE_BLOCKS };
enum { ICON_CLOCK, ICON_TIMER, ICON_TORCH, ICON_PIP, ICON_GAME, ICON_BELL, ICON_MUSIC, ICON_CAMERA,
       ICON_STOPWATCH, ICON_NOISE, ICON_XO, ICON_EIGHT, ICON_COIN, ICON_DICE, ICON_MAZE, ICON_REMOTE, ICON_BT, ICON_WEATHER, ICON_FIND, ICON_LIST, ICON_FRIEND,
       ICON_RPS, ICON_SEA, ICON_TOWER, ICON_RUNNER, ICON_ASK, ICON_COUNT };
enum { GLYPH_SETTINGS = ICON_COUNT, GLYPH_SUN, GLYPH_SPEAKER, GLYPH_LEAF, GLYPH_CHAT, GLYPH_BELL_OFF, GLYPH_BOLT, GLYPH_MOON, GLYPH_CLOUD, GLYPH_DROPS, GLYPH_FLAKES, GLYPH_FOG,
       GLYPH_DRIZZLE, GLYPH_POUR, GLYPH_SLEET_DROPS, GLYPH_SLEET_FLAKE, GLYPH_BLIZZARD,
       GLYPH_LOCK }; /* masks only */
void doodle_icon(int icon, int style, uint32_t color, uint32_t ink, uint32_t line, uint32_t *px, int w, int h);
void doodle_icon_mask(int icon, uint8_t *a8, int stride, int size); /* just the symbol as coverage, for a menu row */

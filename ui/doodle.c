#include "doodle.h"
#include <math.h>
#include <stdbool.h>
#include <string.h>

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float circle(float x, float y, float cx, float cy, float r) { return hypotf(x - cx, y - cy) - r; }
static float ellipse(float x, float y, float rx, float ry) /* approximate SDF, fine for small sprites */
{
    float k = sqrtf(x * x / (rx * rx) + y * y / (ry * ry));
    return (k - 1) * fminf(rx, ry);
}
/* smooth union: puffs of a cloud melt into one shape */
static float smin(float a, float b, float k)
{
    float h = clamp01(0.5f + 0.5f * (b - a) / k);
    return b + (a - b) * h - k * h * (1 - h);
}

/* lay color c with coverage a over the pixel (straight, non-premultiplied ARGB) */
static void over(uint32_t *p, uint32_t c, float a)
{
    if (a <= 0) return;
    float da = (*p >> 24) / 255.0f, oa = a + da * (1 - a);
    uint32_t o = (uint32_t)(oa * 255 + 0.5f) << 24;
    for (int sh = 0; sh < 24; sh += 8) {
        float s = (c >> sh) & 255, d = (*p >> sh) & 255;
        o |= (uint32_t)((s * a + d * da * (1 - a)) / oa + 0.5f) << sh;
    }
    *p = o;
}

static float cloud(float x, float y, const float (*puffs)[3], int n)
{
    float d = 1e9f;
    for (int i = 0; i < n; i++) d = smin(d, circle(x, y, puffs[i][0], puffs[i][1], puffs[i][2]), 10);
    return d;
}

void doodle_rain_cloud(uint32_t *px, int w, int h)
{
    static const float puffs[][3] = {{40, 50, 24}, {72, 34, 30}, {108, 38, 28}, {134, 52, 22}, {86, 56, 22}};
    memset(px, 0, (size_t)w * h * 4);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float fx = x + 0.5f, fy = y + 0.5f, d = cloud(fx, fy, puffs, 5);
            float top = clamp01((44 - fy) / 30) * clamp01(-d / 10); /* a little light on top */
            uint8_t g = (uint8_t)(92 + 36 * top);
            over(&px[y * w + x], 0xFF000000u | g << 16 | (g + 4) << 8 | (g + 12), clamp01(0.5f - d));
        }
}

/* ---------- app icons ---------- */

static float box(float x, float y, float hw, float hh, float r) /* rounded box SDF */
{
    float qx = fabsf(x) - hw + r, qy = fabsf(y) - hh + r;
    return hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r;
}
static float segment(float x, float y, float ax, float ay, float bx, float by, float r) /* capsule from a to b */
{
    float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
    float t = clamp01((px * dx + py * dy) / (dx * dx + dy * dy));
    return hypotf(px - dx * t, py - dy * t) - r;
}
static float ring(float x, float y, float r, float thick) { return fabsf(hypotf(x, y) - r) - thick; }

/* the white symbol, in a 100-unit box centred on 0 (y down); negative inside */
static float flake(float x, float y, float cx, float cy, float r) /* six arms: a snowflake */
{
    float px = x - cx, py = y - cy, d = 1e9f;
    for (int i = 0; i < 3; i++) {
        float a = i * 1.0471976f + 0.5235988f, c = cosf(a) * r, s = sinf(a) * r;
        d = fminf(d, segment(px, py, -c, -s, c, s, r * 0.2f));
    }
    return d;
}

static float glyph(int icon, float x, float y)
{
    switch (icon) {
    case ICON_CLOCK:
        return fminf(ring(x, y, 30, 4.5f), fminf(segment(x, y, 0, 0, 0, -20, 4.5f), segment(x, y, 0, 0, 14, 8, 4.5f)));
    case ICON_TIMER: { /* hourglass with sand running down */
        float frame = fminf(box(x, y + 36, 26, 4, 2), box(x, y - 36, 26, 4, 2));
        float ax = fabsf(x), glass = fmaxf(fabsf(y) - 32, ax - (4 + fabsf(y) * 0.62f));
        float hollow = fmaxf(fabsf(y) - 27, ax - (fabsf(y) * 0.62f - 1));
        float sand = fminf(fmaxf(-y - 2, fmaxf(y + 27, ax - (-y) * 0.62f + 3)), fmaxf(y - 14, fmaxf(-y + 26 - 52, ax - y * 0.62f + 3)));
        sand = fminf(fmaxf(fmaxf(y - 26, 12 - y), ax - (y * 0.62f - 3)), fmaxf(fmaxf(-y - 26, y + 14), ax - (-y * 0.62f - 3)));
        float stream = box(x, y - 2, 1.5f, 14, 1);
        return fminf(fminf(frame, fmaxf(glass, -hollow)), fminf(sand, stream));
    }
    case ICON_STOPWATCH: {
        float d = fminf(ring(x, y - 6, 28, 4.5f), segment(x, y, 0, -40, 0, -33, 4.5f));
        d = fminf(d, box(x, y + 44, 10, 3.5f, 2));                    /* button on top */
        float wedge = fmaxf(hypotf(x, y - 6) - 20, fmaxf(-x, y - 6)); /* the elapsed quarter */
        return fminf(d, wedge);
    }
    case ICON_TORCH: { /* a torch pointing up-right with three rays */
        float body = segment(x, y, -26, 26, -4, 4, 9);
        float head = fmaxf(circle(x, y, 6, -6, 15), -(x - y + 4) * 0.7071f - 2);
        float rays = fminf(segment(x, y, 22, -22, 34, -34, 3.5f), fminf(segment(x, y, 12, -30, 16, -44, 3.5f), segment(x, y, 30, -12, 44, -16, 3.5f)));
        return fminf(fminf(body, head), rays);
    }
    case ICON_PIP: { /* two eyes with pupils looking right: cut-outs */
        float eyes = fminf(ellipse(x + 17, y, 13, 17), ellipse(x - 17, y, 13, 17));
        float pupils = fminf(circle(x, y, -12, 2, 6), circle(x, y, 22, 2, 6));
        return fmaxf(eyes, -pupils);
    }
    case ICON_GAME: { /* a ball rolling toward a star */
        float ball = circle(x, y, -14, 12, 15);
        float ang = atan2f(y + 18, x - 20) + 1.5708f, r = hypotf(x - 20, y + 18);
        float star = r - (7 + 11 * powf(fabsf(cosf(2.5f * ang)), 3)); /* five pointy arms */
        float trail = fminf(segment(x, y, -42, 4, -34, 4, 2.5f), segment(x, y, -44, 16, -34, 16, 2.5f));
        return fminf(fminf(ball, star), trail);
    }
    case ICON_BELL: {
        float dome = fmaxf(ellipse(x, y + 2, 24, 30), y - 14);
        float rim = box(x, y - 16, 30, 4, 4), clapper = circle(x, y, 0, 26, 6);
        return fminf(fminf(dome, rim), clapper);
    }
    case ICON_MUSIC: {
        float heads = fminf(ellipse(x + 20, y - 22, 10, 8), ellipse(x - 16, y - 16, 10, 8));
        float stems = fminf(box(x + 11, y + 6, 3, 28, 1), box(x - 25, y + 0, 3, 28, 1));
        float beam = box(x + 3, y + 30, 21, 5, 1);
        return fminf(fminf(heads, stems), beam);
    }
    case ICON_CAMERA: {
        float body = box(x, y - 4, 34, 22, 6), top = box(x + 4, y + 22, 12, 6, 2);
        float lens = ring(x, y - 4, 13, 4);
        return fmaxf(fminf(body, top), -(hypotf(x, y - 4) - 17)) < lens ? fmaxf(fminf(body, top), -(hypotf(x, y - 4) - 17)) : lens;
    }
    case ICON_XO: { /* a cross and a nought */
        float cross = fminf(segment(x, y, -38, -14, -10, 14, 5), segment(x, y, -38, 14, -10, -14, 5));
        return fminf(cross, ring(x - 24, y, 14, 5));
    }
    case ICON_EIGHT: { /* a ball with its window and an 8 in it */
        float ball = hypotf(x, y) - 38, window = hypotf(x, y + 6) - 18;
        float eight = fminf(ring(x, y + 12, 5.5f, 2.6f), ring(x, y, 7, 2.6f));
        return fminf(fmaxf(ball, -window), eight);
    }
    case ICON_COIN: { /* a coin: a rim and a one */
        float rim = ring(x, y, 34, 5);
        float one = fminf(box(x, y, 3.5f, 18, 1.5f), segment(x, y, 0, -18, -9, -10, 3.5f));
        return fminf(rim, one);
    }
    case ICON_DICE: { /* a die showing three */
        float body = box(x, y, 34, 34, 9);
        float pips = fminf(hypotf(x + 17, y + 17) - 7, fminf(hypotf(x, y) - 7, hypotf(x - 17, y - 17) - 7));
        return fmaxf(body, -pips);
    }
    case ICON_MAZE: { /* two square rings, each with a way through (top, then bottom), and the goal in the middle */
        float outer = fmaxf(fabsf(box(x, y, 36, 36, 6)) - 4, -box(x, y + 36, 9, 9, 0));
        float inner = fmaxf(fabsf(box(x, y, 19, 19, 4)) - 4, -box(x, y - 19, 7, 9, 0));
        return fminf(fminf(outer, inner), hypotf(x, y) - 6);
    }
    case ICON_REMOTE: { /* a presenter: a slim body with two buttons, three rays from its tip */
        float body = fmaxf(box(x, y - 16, 17, 27, 15), -fminf(hypotf(x, y - 6) - 6.5f, hypotf(x, y - 26) - 6.5f));
        float rays = fminf(segment(x, y, 0, -22, 0, -40, 4), fminf(segment(x, y, -10, -20, -24, -34, 4), segment(x, y, 10, -20, 24, -34, 4)));
        return fminf(body, rays);
    }
    case ICON_BT: { /* the Bluetooth rune, one stroke */
        static const float p[6][2] = {{-17, -14}, {17, 16}, {0, 32}, {0, -32}, {17, -16}, {-17, 14}};
        float d = 1e9f;
        for (int i = 0; i < 5; i++) d = fminf(d, segment(x, y, p[i][0] * 1.1f, p[i][1] * 1.1f, p[i + 1][0] * 1.1f, p[i + 1][1] * 1.1f, 4.5f));
        return d;
    }
    case GLYPH_SETTINGS: { /* a gear: eight teeth round a ring */
        float r = hypotf(x, y), teeth = 30 + 9 * clamp01((cosf(8 * atan2f(y, x)) - 0.2f) * 2.5f);
        return fmaxf(r - teeth, -(r - 12));
    }
    case ICON_LIST: { /* three lines, each with its box */
        float d = 1e9f;
        for (int i = -1; i <= 1; i++)
            d = fminf(d, fminf(box(x + 24, y - i * 21, 7, 7, 3), segment(x, y, -6, i * 21, 30, i * 21, 5)));
        return d;
    }
    case ICON_FRIEND: { /* a heart: two lobes and a square turned on its corner */
        float u = (x - (y - 6)) * 0.7071f, v = (x + (y - 6)) * 0.7071f;
        return fminf(fminf(circle(x, y, -12, -7, 17), circle(x, y, 12, -7, 17)), box(u, v, 17, 17, 3));
    }
    case ICON_RPS: { /* scissors: two blades crossing, two rings for the fingers */
        float blades = fminf(segment(x, y, -10, 12, 18, -32, 4.5f), segment(x, y, 10, 12, -18, -32, 4.5f));
        return fminf(blades, fminf(fabsf(circle(x, y, -15, 24, 10)) - 4, fabsf(circle(x, y, 15, 24, 10)) - 4));
    }
    case ICON_SEA: { /* a sailing boat: a hull, a mast, a sail */
        float hull = fmaxf(box(x, y - 18, 32, 9, 7), y - 27 - 0.0f);
        float sail = fmaxf(fmaxf(2 - x, y - 6), ((x - 2) * 34 - (y + 30) * 26) / 42.8f);
        return fminf(fminf(hull, segment(x, y, -2, -34, -2, 10, 3.5f)), sail);
    }
    case ICON_TOWER: /* three blocks, stacked a little askew */
        return fminf(fminf(box(x - 6, y + 22, 18, 8, 3), box(x + 4, y + 2, 22, 8, 3)), box(x, y - 18, 30, 8, 3));
    case ICON_RUNNER: /* the round screen's rim and Pip running on it */
        return fminf(fabsf(hypotf(x, y) - 28) - 3.5f, circle(x, y, 0, -28, 10));
    case ICON_FIND: { /* a phone, ringing */
        float body = fminf(fabsf(box(x + 9, y, 16, 29, 7)) - 4, circle(x, y, -9, 18, 4));
        float wave1 = fmaxf(ring(x - 6, y + 4, 17, 3.5f), -(x - 15));
        float wave2 = fmaxf(ring(x - 6, y + 4, 30, 3.5f), -(x - 23));
        return fminf(body, fminf(wave1, wave2));
    }
    case ICON_WEATHER: { /* a sun peeping from behind a cloud */
        float sun = circle(x, y, 14, -14, 14);
        float cloud_ = fminf(fminf(circle(x, y, -18, 10, 16), circle(x, y, 2, 0, 20)), fminf(circle(x, y, 20, 12, 14), box(x, y - 16, 30, 9, 8)));
        return fminf(fmaxf(sun, -(cloud_ - 4)), cloud_);
    }
    case GLYPH_CLOUD: /* three puffs on a flat base */
        return fminf(fminf(circle(x, y, -22, 6, 19), circle(x, y, 3, -8, 25)), fminf(circle(x, y, 27, 8, 17), box(x, y - 14, 38, 11, 10)));
    case GLYPH_DROPS: /* three slanted drops under a cloud */
        return fminf(fminf(segment(x, y, -20, 10, -28, 34, 5), segment(x, y, 4, 10, -4, 34, 5)), segment(x, y, 28, 10, 20, 34, 5));
    case GLYPH_FLAKES: /* three snowflakes */
        return fminf(fminf(flake(x, y, -24, 20, 11), flake(x, y, 2, 34, 11)), flake(x, y, 27, 18, 11));
    case GLYPH_BLIZZARD: /* five, thick */
        return fminf(fminf(fminf(flake(x, y, -30, 16, 10), flake(x, y, -4, 18, 10)), fminf(flake(x, y, 22, 16, 10), flake(x, y, -17, 36, 10))),
                     flake(x, y, 11, 37, 10));
    case GLYPH_DRIZZLE: { /* small short drops */
        float d = 1e9f;
        static const float p[5][2] = {{-24, 14}, {0, 14}, {24, 14}, {-12, 31}, {12, 31}};
        for (int i = 0; i < 5; i++) d = fminf(d, segment(x, y, p[i][0], p[i][1], p[i][0] - 3, p[i][1] + 7, 3.5f));
        return d;
    }
    case GLYPH_POUR: { /* four long, thick drops */
        float d = 1e9f;
        for (int i = 0; i < 4; i++) d = fminf(d, segment(x, y, -26 + i * 19, 8, -36 + i * 19, 40, 5.5f));
        return d;
    }
    case GLYPH_SLEET_DROPS:
        return fminf(segment(x, y, -20, 12, -27, 34, 5), segment(x, y, 26, 12, 19, 34, 5));
    case GLYPH_SLEET_FLAKE:
        return flake(x, y, 1, 28, 13);
    case GLYPH_LOCK: { /* a padlock: the shackle over the body */
        float body = box(x, y - 14, 28, 22, 6);
        float arc = fmaxf(ring(x, y + 14, 17, 5.5f), y + 14);
        float legs = fminf(segment(x, y, -17, -14, -17, -6, 5.5f), segment(x, y, 17, -14, 17, -6, 5.5f));
        return fminf(body, fminf(arc, legs));
    }
    case GLYPH_FOG: /* two level strokes */
        return fminf(segment(x, y, -34, 14, 34, 14, 5), segment(x, y, -26, 32, 26, 32, 5));
    case GLYPH_MOON: /* a crescent: the night */
        return fmaxf(circle(x, y, 0, 0, 34), -circle(x, y, 18, -14, 30));
    case GLYPH_BOLT: /* a lightning bolt: reaction */
        return fminf(fminf(segment(x, y, 14, -40, -10, 2, 6), segment(x, y, -10, 2, 12, -2, 6)), segment(x, y, 12, -2, -12, 40, 6));
    case GLYPH_SUN: { /* a disc and eight rays */
        float d = hypotf(x, y) - 14;
        for (int i = 0; i < 8; i++) {
            float a = i * 0.7854f, c = cosf(a), s = sinf(a);
            d = fminf(d, segment(x, y, c * 23, s * 23, c * 34, s * 34, 4));
        }
        return d;
    }
    case GLYPH_SPEAKER: { /* a box, a cone opening right, two waves */
        float body = box(x + 24, y, 8, 10, 2);
        float cone = fmaxf(fmaxf(-(x + 18), x - 2), fabsf(y) - (9 + (x + 18) * 0.9f));
        float r = hypotf(x - 2, y), arc = fminf(fabsf(r - 15) - 3.5f, fabsf(r - 27) - 3.5f);
        return fminf(fminf(body, cone), fmaxf(arc, fabsf(y) - (x - 2) * 1.1f));
    }
    case GLYPH_LEAF: { /* a leaf at 45 degrees, split by its vein, on a short stem */
        float u = (x - y) * 0.7071f, v = (x + y) * 0.7071f;
        float leaf = fmaxf(hypotf(u, v - 14) - 36, hypotf(u, v + 14) - 36);
        return fminf(fmaxf(leaf, -(fabsf(v) - 2.0f)), segment(x, y, -22, 22, -34, 34, 4));
    }
    case ICON_ASK: /* «Спросить»: the same bubble */
    case GLYPH_CHAT: { /* a speech bubble with three dots: Pip's voice */
        float bubble = fminf(box(x, y + 6, 36, 24, 12), segment(x, y, -14, 14, -24, 34, 5));
        float dots = fminf(fminf(circle(x, y, -15, -6, 5), circle(x, y, 0, -6, 5)), circle(x, y, 15, -6, 5));
        return fmaxf(bubble, -dots);
    }
    case GLYPH_BELL_OFF: { /* the bell, crossed out: do not disturb */
        float bell = fminf(fminf(fmaxf(ellipse(x, y + 2, 24, 30), y - 14), box(x, y - 16, 30, 4, 4)), circle(x, y, 0, 26, 6));
        return fminf(fmaxf(bell, -segment(x, y, -36, -36, 36, 36, 9)), segment(x, y, -36, -36, 36, 36, 3.5f));
    }
    case ICON_NOISE: { /* a sound wave as five level bars */
        static const float hs[5] = {10, 22, 34, 24, 14};
        float d = 1e9f;
        for (int i = 0; i < 5; i++) d = fminf(d, box(x - (i - 2) * 16.0f, y, 4.5f, hs[i], 4.5f));
        return d;
    }
    }
    return 1e9f;
}

void doodle_icon_mask(int icon, uint8_t *a8, int stride, int size)
{
    float k = 100.0f / size;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
            a8[y * stride + x] = (uint8_t)(255 * clamp01(0.5f - glyph(icon, (x + 0.5f - size * 0.5f) * k, (y + 0.5f - size * 0.5f) * k) / k));
}

/* color: the disc (glass) or the cell panel (blocks); ink: the symbol (outline, blocks); line: the outline ring */
void doodle_icon(int icon, int style, uint32_t color, uint32_t ink, uint32_t line, uint32_t *px, int w, int h)
{
    memset(px, 0, (size_t)w * h * 4);
    float r = fminf(w, h) * 0.5f - 1, k = 100.0f / (2 * r * 0.78f); /* symbol spans ~78% of the disc */
    uint32_t dark = 0xFF000000u | (((color >> 16 & 255) * 3 / 4) << 16) | (((color >> 8 & 255) * 3 / 4) << 8) | ((color & 255) * 3 / 4);
    const float cell = 10; /* blocks: mosaic pitch, px */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float dx = x + 0.5f - w * 0.5f, dy = y + 0.5f - h * 0.5f;
            uint32_t *p = &px[y * w + x];
            float disc = hypotf(dx, dy) - r;
            if (style == ICON_STYLE_GLASS) {
                over(p, dark, clamp01(0.5f - disc));
                over(p, 0xFF000000u | color, clamp01(0.5f - disc) * clamp01((-dy + r * 0.2f) / (r * 0.9f) + 0.5f)); /* lit from the top */
                float gloss = ellipse(dx, dy + r * 0.6f, r * 0.5f, r * 0.22f);                                /* soft specular sheen */
                over(p, 0xFFFFFFFF, 0.10f * clamp01(0.5f - gloss / 10) * clamp01(0.5f - disc));
                over(p, 0xFFFFFFFF, 0.30f * clamp01(1.2f - fabsf(disc + 1.5f)) * clamp01(-dy / r + 0.1f));      /* thin bright rim on top */
                over(p, 0xFFFFFFFF, clamp01(0.5f - glyph(icon, dx * k, dy * k) / k));
            } else if (style == ICON_STYLE_OUTLINE) { /* thin lines: the ring and the symbol's outline */
                over(p, 0xFF000000u | line, clamp01(1.0f - fabsf(disc + 1.5f)));
                over(p, 0xFF000000u | ink, clamp01(1.4f - fabsf(glyph(icon, dx * k, dy * k) / k)));
            } else { /* blocks: a square panel, the symbol sampled on a grid of cells */
                float half = r * 0.86f;
                if (fabsf(dx) > half || fabsf(dy) > half) continue;
                over(p, 0xFF000000u | color, 1);
                float gx = (floorf(dx / cell) + 0.5f) * cell, gy = (floorf(dy / cell) + 0.5f) * cell;
                bool inside = fabsf(dx - gx) < cell * 0.4f && fabsf(dy - gy) < cell * 0.4f;
                if (inside && glyph(icon, gx * k, gy * k) < 0) over(p, 0xFF000000u | ink, 1);
            }
        }
}

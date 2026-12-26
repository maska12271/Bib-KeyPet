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
    case ICON_ALARM: { /* an alarm clock: a face with two hands, two bells on top, two legs */
        float d = fminf(ring(x, y - 4, 27, 4.5f), fminf(segment(x, y, 0, -4, 0, -18, 4), segment(x, y, 0, -4, 11, 5, 4)));
        float bells = fminf(fmaxf(circle(x, y, -26, -30, 12), -((x + 26) * -0.6f + (y + 30) * -0.8f) - 3),
                            fmaxf(circle(x, y, 26, -30, 12), -((x - 26) * 0.6f + (y + 30) * -0.8f) - 3));
        float legs = fminf(segment(x, y, -15, 26, -23, 38, 4), segment(x, y, 15, 26, 23, 38, 4));
        return fminf(d, fminf(bells, legs));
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
    case ICON_BIB: { /* two eyes with pupils looking right: cut-outs */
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
    case ICON_QR: { /* a QR code: three corner squares and a few of its dots */
        float d = 1e9f;
        static const float eye[3][2] = {{-20, -20}, {20, -20}, {-20, 20}};
        static const float dot[4][2] = {{11, 11}, {29, 11}, {20, 20}, {29, 29}};
        for (int i = 0; i < 3; i++) {
            float u = x - eye[i][0], v = y - eye[i][1];
            d = fminf(d, fminf(fabsf(box(u, v, 13, 13, 3)) - 3.5f, box(u, v, 4, 4, 1)));
        }
        for (int i = 0; i < 4; i++) d = fminf(d, box(x - dot[i][0], y - dot[i][1], 4.5f, 4.5f, 1));
        return d;
    }
    case ICON_GALLERY: { /* a picture: a frame, a sun, two hills */
        float frame = fabsf(box(x, y, 33, 26, 7)) - 3.5f, sun = circle(x, y, -13, -9, 5.5f);
        float hills = fminf(fminf(segment(x, y, -26, 20, -8, 2, 3.5f), segment(x, y, -8, 2, 6, 17, 3.5f)),
                            fminf(segment(x, y, 0, 12, 12, -2, 3.5f), segment(x, y, 12, -2, 27, 20, 3.5f)));
        return fminf(fminf(frame, sun), hills);
    }
    case ICON_CAL: { /* a calendar page: two rings on top, a filled band, six days */
        float page = box(x, y + 2, 32, 30, 7), frame = fabsf(page) - 3.5f, band = fmaxf(box(x, y + 22, 32, 10, 0), page);
        float rings = fminf(segment(x, y, -14, -40, -14, -26, 4), segment(x, y, 14, -40, 14, -26, 4));
        float d = fminf(fminf(frame, band), rings);
        for (int i = 0; i < 6; i++) d = fminf(d, box(x + 16 - i % 3 * 16, y - 4 - i / 3 * 14, 4.5f, 4.5f, 1));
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
    case ICON_RUNNER: /* the round screen's rim and Bib running on it */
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
    case GLYPH_CHAT: { /* a speech bubble with three dots: Bib's voice */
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

/* thin lines: the ring, and the symbol's outline in ink */
void doodle_icon(int icon, uint32_t ink, uint32_t line, uint32_t *px, int w, int h)
{
    memset(px, 0, (size_t)w * h * 4);
    float r = fminf(w, h) * 0.5f - 1, k = 100.0f / (2 * r * 0.78f); /* symbol spans ~78% of the disc */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float dx = x + 0.5f - w * 0.5f, dy = y + 0.5f - h * 0.5f;
            uint32_t *p = &px[y * w + x];
            float disc = hypotf(dx, dy) - r;
            over(p, 0xFF000000u | line, clamp01(1.0f - fabsf(disc + 1.5f)));
            over(p, 0xFF000000u | ink, clamp01(1.4f - fabsf(glyph(icon, dx * k, dy * k) / k)));
        }
}

void doodle_icon_mask(int icon, uint8_t *a8, int stride, int size)
{
    float k = 100.0f / size;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
            a8[y * stride + x] = (uint8_t)(255 * clamp01(0.5f - glyph(icon, (x + 0.5f - size * 0.5f) * k, (y + 0.5f - size * 0.5f) * k) / k));
}

/* ---------- food: shapes in radii of the sprite (y down), painted in layers ---------- */

static float poly(float x, float y, const float *v, int n) /* a closed polygon, x,y pairs (Inigo Quilez) */
{
    float d = (x - v[0]) * (x - v[0]) + (y - v[1]) * (y - v[1]), s = 1;
    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float ex = v[2 * j] - v[2 * i], ey = v[2 * j + 1] - v[2 * i + 1], wx = x - v[2 * i], wy = y - v[2 * i + 1];
        float t = clamp01((wx * ex + wy * ey) / (ex * ex + ey * ey)), bx = wx - ex * t, by = wy - ey * t;
        d = fminf(d, bx * bx + by * by);
        bool c1 = y >= v[2 * i + 1], c2 = y < v[2 * j + 1], c3 = ex * wy > ey * wx;
        if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) s = -s;
    }
    return s * sqrtf(d);
}
static float tilted(float x, float y, float cx, float cy, float rx, float ry, float a) /* an ellipse turned by a */
{
    float c = cosf(a), s = sinf(a), u = x - cx, v = y - cy;
    return ellipse(u * c + v * s, -u * s + v * c, rx, ry);
}

const char *doodle_food_name(int food)
{
    static const char *const n[FOOD_COUNT] = {"cookie", "apple", "cheese", "carrot", "donut", "strawberry", "banana", "pizza", "candy",
                                              "watermelon"};
    return food >= 0 && food < FOOD_COUNT ? n[food] : "?";
}

void doodle_food(int food, uint32_t *px, int w, int h) { doodle_food_rows(food, px, w, 0, h); }

void doodle_food_rows(int food, uint32_t *px, int w, int y0, int y1)
{
    memset(px + y0 * w, 0, (size_t)w * (y1 - y0) * 4);
    float c = w / 2.0f, r = c - 2;
#define PAINT(col, d) over(p, col, clamp01(0.5f - (d) * r))
#define PAINT_IN(col, d, m) over(p, col, clamp01(0.5f - (d) * r) * (m)) /* only inside m (a coverage) */
    for (int y = y0; y < y1; y++)
        for (int x = 0; x < w; x++) {
            uint32_t *p = &px[y * w + x];
            float u = (x + 0.5f - c) / r, v = (y + 0.5f - c) / r;
            switch (food) {
            case FOOD_COOKIE: {
                static const float chips[][3] = {{-.34f, -.38f, .17f}, {.28f, -.44f, .14f}, {.42f, .08f, .17f}, {-.44f, .24f, .14f}, {-.02f, .38f, .16f}, {.02f, -.02f, .12f}};
                float d = hypotf(u, v) - 1, in = clamp01(0.5f - d * r), rim = clamp01((d + 0.22f) / 0.22f); /* a darker baked edge */
                PAINT(0xFF000000u | (uint32_t)(228 - 58 * rim) << 16 | (uint32_t)(170 - 62 * rim) << 8 | (uint32_t)(98 - 40 * rim), d);
                for (int i = 0; i < 6; i++) PAINT_IN(0xFF4A2A14u, circle(u, v, chips[i][0], chips[i][1], chips[i][2]), in);
                break;
            }
            case FOOD_APPLE: {
                PAINT(0xFF7A4A24u, segment(u, v, 0, -.45f, .1f, -.9f, .07f));                     /* stalk */
                float body = smin(circle(u, v, -.27f, .12f, .68f), circle(u, v, .27f, .12f, .68f), .2f), in = clamp01(0.5f - body * r);
                PAINT(0xFFE53935u, body);
                PAINT_IN(0xFFC62828u, -circle(u, v, -.12f, -.06f, .82f), in);                       /* a crescent of shade low right */
                PAINT_IN(0xFFFFB3B0u, tilted(u, v, -.38f, -.12f, .1f, .2f, .3f), in);            /* shine */
                PAINT(0xFF5DBB3Fu, tilted(u, v, .34f, -.72f, .26f, .12f, -.45f));                 /* leaf */
                break;
            }
            case FOOD_CHEESE: {
                static const float wedge[] = {-.92f, .5f, .9f, .5f, .9f, -.72f};
                static const float holes[][3] = {{.5f, .16f, .18f}, {.08f, .3f, .12f}, {.64f, -.32f, .1f}, {-.36f, .36f, .08f}, {.3f, -.08f, .07f}};
                float body = poly(u, v, wedge, 3) - .05f, in = clamp01(0.5f - body * r);
                PAINT(0xFFF9C846u, body);
                PAINT_IN(0xFFFFE08Au, segment(u, v, -.92f, .5f, .9f, -.72f, .1f), in);            /* the cut face catches the light */
                for (int i = 0; i < 5; i++) PAINT_IN(0xFFD9A01Eu, circle(u, v, holes[i][0], holes[i][1], holes[i][2]), in);
                break;
            }
            case FOOD_CARROT: {
                float a = -.6f, cs = cosf(a), sn = sinf(a), s = u * cs + v * sn, t = -u * sn + v * cs; /* leaning over */
                PAINT(0xFF4CAF50u, segment(s, t, 0, -.5f, -.26f, -.92f, .09f));
                PAINT(0xFF4CAF50u, segment(s, t, 0, -.5f, 0, -.98f, .09f));
                PAINT(0xFF4CAF50u, segment(s, t, 0, -.5f, .26f, -.92f, .09f));
                static const float body[] = {-.34f, -.52f, .34f, -.52f, 0, .9f};
                float b = poly(s, t, body, 3) - .08f, in = clamp01(0.5f - b * r);
                PAINT(0xFFF57C1Fu, b);
                for (int i = 0; i < 3; i++) PAINT_IN(0xFFC85A10u, segment(s, t, -.2f + .08f * i, -.2f + .3f * i, -.02f + .05f * i, -.2f + .3f * i, .035f), in);
                break;
            }
            case FOOD_DONUT: {
                float rr = hypotf(u, v), band = fabsf(rr - .58f);
                PAINT(0xFFD9A066u, band - .38f);
                float ang = atan2f(v, u), glaze = band - (.27f + .05f * sinf(7 * ang)), in = clamp01(0.5f - glaze * r);
                PAINT(0xFFFF8FB8u, glaze);
                static const float spr[][5] = {{.55f, .1f, .25f, 0xFFFFFF}, {-.35f, -.45f, 1.3f, 0xFFE45C}, {-.6f, .2f, .5f, 0x5CC8FF},
                                               {.1f, -.62f, 2.2f, 0x7CE07C}, {.25f, .55f, 1.0f, 0xFFFFFF}, {-.25f, .58f, 2.6f, 0x5CC8FF},
                                               {.45f, -.4f, .7f, 0xFFE45C}, {-.62f, -.12f, 1.9f, 0x7CE07C}};
                for (int i = 0; i < 8; i++) {
                    float dx = cosf(spr[i][2]) * .07f, dy = sinf(spr[i][2]) * .07f;
                    PAINT_IN(0xFF000000u | (uint32_t)spr[i][3], segment(u, v, spr[i][0] - dx, spr[i][1] - dy, spr[i][0] + dx, spr[i][1] + dy, .04f), in);
                }
                break;
            }
            case FOOD_STRAWBERRY: {
                static const float tip[] = {-.6f, -.08f, .6f, -.08f, 0, .86f};
                float body = smin(circle(u, v, 0, -.12f, .64f), poly(u, v, tip, 3) - .14f, .25f), in = clamp01(0.5f - body * r);
                PAINT(0xFFE8324Au, body);
                static const float seeds[][2] = {{-.3f, -.2f}, {.05f, -.32f}, {.35f, -.15f}, {-.15f, .08f}, {.2f, .12f}, {-.38f, .15f}, {0, .38f}, {.3f, .38f}, {-.18f, .55f}};
                for (int i = 0; i < 9; i++) PAINT_IN(0xFFFFE08Au, ellipse(u - seeds[i][0], v - seeds[i][1], .045f, .075f), in);
                for (int i = 0; i < 5; i++) {
                    float a = -1.5708f + (i - 2) * .55f;
                    PAINT(0xFF3FA34Du, tilted(u, v, cosf(a) * .26f, -.66f + sinf(a) * .1f + .1f, .24f, .09f, a));
                }
                PAINT(0xFF3FA34Du, segment(u, v, 0, -.7f, .06f, -.95f, .05f));
                break;
            }
            case FOOD_BANANA: {
                float dx = u, dy = v + 1.2f, rr = hypotf(dx, dy), ang = atan2f(dx, dy), lim = .62f, rc = 1.45f;
                float e = fminf(fabsf(ang), lim), th = .3f * (1 - (e / lim) * (e / lim) * .75f), d;
                if (fabsf(ang) <= lim) d = fabsf(rr - rc) - th;
                else d = hypotf(dx - (ang > 0 ? 1 : -1) * rc * sinf(lim), dy - rc * cosf(lim)) - th;
                float in = clamp01(0.5f - d * r);
                PAINT(0xFFF7D44Au, d);
                PAINT_IN(0xFFE0B020u, -(rr - rc + .08f), in);                                    /* the inner curve in shade */
                PAINT(0xFF5A3A1Au, circle(u, v, rc * sinf(lim), -1.2f + rc * cosf(lim), .08f));
                PAINT(0xFF5A3A1Au, segment(u, v, -rc * sinf(lim), -1.2f + rc * cosf(lim), -rc * sinf(lim) - .1f, -1.34f + rc * cosf(lim), .06f));
                break;
            }
            case FOOD_PIZZA: {
                static const float slice[] = {-.78f, -.6f, .78f, -.6f, 0, .9f};
                float body = poly(u, v, slice, 3) - .05f, in = clamp01(0.5f - body * r);
                PAINT(0xFFF9C74Fu, body);
                static const float pep[][3] = {{-.26f, -.26f, .15f}, {.24f, -.22f, .13f}, {0, .26f, .13f}};
                for (int i = 0; i < 3; i++) PAINT_IN(0xFFC8323Au, circle(u, v, pep[i][0], pep[i][1], pep[i][2]), in);
                PAINT(0xFFD08C4Au, segment(u, v, -.8f, -.64f, .8f, -.64f, .15f));                 /* crust */
                break;
            }
            case FOOD_CANDY: {
                static const float lw[] = {-.36f, 0, -.95f, -.4f, -.95f, .4f}, rw[] = {.36f, 0, .95f, .4f, .95f, -.4f};
                PAINT(0xFFFF86A8u, fminf(poly(u, v, lw, 3), poly(u, v, rw, 3)) - .04f);
                float ball = circle(u, v, 0, 0, .46f), in = clamp01(0.5f - ball * r);
                PAINT(0xFFFF4F86u, ball);
                PAINT_IN(0xFFFFFFFFu, ring(u - .02f, v + .02f, .22f, .05f), in);
                PAINT_IN(0xFFFFD0DEu, tilted(u, v, -.2f, -.24f, .06f, .12f, .7f), in);
                break;
            }
            case FOOD_WATERMELON: {
                float cy = -.4f, flat = cy - v; /* the cut along the top */
                PAINT(0xFF3E9B3Au, fmaxf(circle(u, v, 0, cy, .96f), flat));
                PAINT(0xFFE8F5D0u, fmaxf(circle(u, v, 0, cy, .84f), flat));
                float flesh = fmaxf(circle(u, v, 0, cy, .76f), flat), in = clamp01(0.5f - flesh * r);
                PAINT(0xFFF2455Au, flesh);
                static const float seeds[][2] = {{-.36f, -.18f}, {0, -.08f}, {.36f, -.18f}, {-.18f, .14f}, {.18f, .14f}};
                for (int i = 0; i < 5; i++) PAINT_IN(0xFF262626u, ellipse(u - seeds[i][0], v - seeds[i][1], .045f, .08f), in);
                break;
            }
            }
        }
#undef PAINT
#undef PAINT_IN
}

void doodle_toy(int toy, uint32_t *px, int w, int h)
{
    memset(px, 0, (size_t)w * h * 4);
    float c = w / 2.0f, r = c - 2;
#define PAINT(col, d) over(p, col, clamp01(0.5f - (d) * r))
#define PAINT_IN(col, d, m) over(p, col, clamp01(0.5f - (d) * r) * (m))
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t *p = &px[y * w + x];
            float u = (x + 0.5f - c) / r, v = (y + 0.5f - c) / r, rr = hypotf(u, v);
            switch (toy) {
            case TOY_BALL: { /* a beach ball: six coloured gores meeting at a white cap */
                static const uint32_t gores[6] = {0xFFE53935u, 0xFFFFFFFFu, 0xFF1E88E5u, 0xFFFFFFFFu, 0xFFFDD835u, 0xFFFFFFFFu};
                float d = rr - .92f, in = clamp01(0.5f - d * r);
                int g = (int)((atan2f(v + .25f, u + .2f) + 3.14159265f) / 1.0471976f) % 6; /* the pole sits up and to the left */
                PAINT(gores[g], d);
                PAINT_IN(0xFFF2F2F2u, circle(u, v, -.2f, -.25f, .16f), in);
                PAINT_IN(0xFF000000u, -(circle(u, v, -.3f, -.35f, 1.12f)), in * .22f);     /* shade low right */
                break;
            }
            case TOY_LASER: case TOY_DOT: { /* a red dot in its own glow (the picker's has a ring round it) */
                float glow = clamp01(1 - rr) * clamp01(1 - rr);
                over(p, 0xFFFF2A2Au, glow * .55f);
                PAINT(0xFFFF3B30u, rr - .3f);
                PAINT(0xFFFFD0C8u, rr - .13f);
                if (toy == TOY_LASER) PAINT(0xFFFF6A5Au, fabsf(rr - .78f) - .04f);
                break;
            }
            case TOY_BUBBLES: case TOY_BUBBLE: {
                static const float one[1][3] = {{0, 0, .9f}}, three[3][3] = {{-.32f, .22f, .56f}, {.42f, .32f, .4f}, {.18f, -.5f, .38f}};
                const float (*b)[3] = toy == TOY_BUBBLE ? one : three;
                for (int i = 0; i < (toy == TOY_BUBBLE ? 1 : 3); i++) {
                    float d = circle(u, v, b[i][0], b[i][1], b[i][2]), in = clamp01(0.5f - d * r);
                    over(p, 0xFF9AD8FFu, in * .16f);                                        /* thin soapy film */
                    PAINT(0xFFBEE6FFu, fabsf(d + .04f) - .035f);                           /* the rim */
                    PAINT_IN(0xFFFFFFFFu, tilted(u, v, b[i][0] - b[i][2] * .4f, b[i][1] - b[i][2] * .42f, b[i][2] * .2f, b[i][2] * .1f, -.7f), in);
                }
                break;
            }
            case TOY_POP: { /* eight short dashes flying out */
                float a = atan2f(v, u), sector = fmodf(a + 3.14159265f + .3927f, .7854f) - .3927f;
                float dash = segment(rr * cosf(sector), rr * sinf(sector), .5f, 0, .85f, 0, .06f);
                PAINT(0xFFBEE6FFu, dash);
                break;
            }
            }
        }
#undef PAINT
#undef PAINT_IN
}

void doodle_splash(int kind, uint32_t *px, int w, int h)
{
    memset(px, 0, (size_t)w * h * 4);
    float r = h / 2.0f - 1; /* units: half the height */
#define PAINT(col, d) over(p, col, clamp01(0.5f - (d) * r))
#define PAINT_IN(col, d, m) over(p, col, clamp01(0.5f - (d) * r) * (m))
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t *p = &px[y * w + x];
            float u = (x + 0.5f - w / 2.0f) / r, v = (y + 0.5f - h / 2.0f) / r, d;
            if (kind == SPLASH_DROP) d = hypotf(u, v) - .92f; /* a round blob */
            else if (kind == SPLASH_TEAR) { /* a round bulb below, drawn out to a point above */
                static const float tip[] = {-.5f, .1f, .5f, .1f, 0, -.96f};
                d = smin(circle(u, v, 0, .42f, .54f), poly(u, v, tip, 3) - .06f, .3f);
            } else { /* a flat puddle: blobs melted into one, a lobe or two at the edge */
                float k = (float)w / h;
                d = smin(ellipse(u, v - .12f, k * .78f, .62f), smin(circle(u, v, -k * .62f, .28f, .3f), circle(u, v, k * .58f, .22f, .34f), .2f), .3f);
                d = smin(d, circle(u, v, k * .2f, .55f, .3f), .25f);
            }
            float in = clamp01(0.5f - d * r);
            if (kind != SPLASH_TEAR) {
                PAINT(0xFF4E9A2Au, d);                               /* a darker rim, as drawn with a marker */
                PAINT(0xFF8BD448u, d + .12f);                        /* bright lime: a cartoon, not the real thing */
            }
            if (kind == SPLASH_TEAR) {
                PAINT(0xFF3F86C8u, d);                                  /* a blue rim and a sky blue body: water, not a white line */
                PAINT(0xFF8FD3FFu, d + .16f);
                PAINT_IN(0xFFFFFFFFu, tilted(u, v, -.2f, .36f, .09f, .17f, .35f), in);
            } else if (kind == SPLASH_DROP) PAINT_IN(0xFFE6FFC8u, tilted(u, v, -.34f, -.36f, .2f, .12f, -.6f), in);
            else {
                float k = (float)w / h;
                PAINT_IN(0xFFE6FFC8u, tilted(u, v, -k * .32f, -.18f, k * .2f, .09f, -.05f), in);  /* shine */
                PAINT_IN(0xFFC8F09Au, circle(u, v, k * .3f, -.05f, .1f), in);                       /* a bubble */
                PAINT_IN(0xFFC8F09Au, circle(u, v, k * .42f, .16f, .06f), in);
            }
        }
#undef PAINT
#undef PAINT_IN
}

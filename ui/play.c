/* Playing with Bib. «Играть» lays out three toys along the bottom of the glass (a beach ball, a laser dot, bubbles) and a
   tap picks one:
   - ball: it rolls downhill as the keychain tilts, bounces off the rim, a flick throws it; rolling at his face it gets
     a headbutt back, and lying or rolling slowly near him he leans out and bumps it off himself (only what you sent
     counts);
   - laser: the dot follows a finger, his eyes chase it, and when it stops he pounces (a lunge and his tongue);
   - bubbles: they float up; a tap pops one, and now and then his tongue pops one (his own do not count).
   Each catch (a headbutt, a pounce, a pop) is a bit of play (PET_TOY): five make a game. Bored he cannot wait: he takes a
   toy himself and pounces sooner. Full of fun he loses interest halfway. Too tired, or not in the mood (glum, sulking,
   cross after a loss or a bad morning), he looks the toys over, then turns his eyes away and they fall off the glass;
   tired, «Играть» stays grey until he has rested (play_again). */
#include "play.h"
#include "bib.h"
#include "doodle.h"
#include "moods.h"
#include "pet.h"
#include "voice.h"
#include <math.h>
#include <stdio.h>

#define SCR 466
#define MID (SCR / 2.0f)
#define TOYS 3
#define ICON 84           /* a toy on the picker; the ball keeps this size */
#define DOT 64
#define BUB 56
#define BUBBLES 6
#define HITS 5            /* catches make a game */
#define PICK_IDLE_S 12.0f /* nobody picks: the toys fall away */
#define IDLE_S 10.0f      /* no catch, no touch this long: the game is over */
#define BORED_PICK_S 1.0f /* bored, he looks them over this long and takes one himself */
#define GRAB 60.0f        /* a finger this near a toy takes it */
#define BALL_R 38.0f
#define FACE_R 95.0f      /* the ball rolling this near his middle gets a headbutt */
#define REACH 175.0f      /* the ball lying or rolling slowly this near, he leans out and bumps it himself */
#define SNAP_OUT_S 0.1f   /* his tongue out to the dot or a bubble */
#define SNAP_IN_S 0.15f   /* and back */
#define SNUB_LOOK_S 1.6f  /* not playing: he looks the toys over this long, */
#define SNUB_S 3.6f       /* then away until they go */

enum { OFF, PICK, BALL, LASER, BUBBLES_ON, SNUB }; /* BALL + the toy's index; SNUB: out, but he will not play */
typedef struct { lv_obj_t *o; float x, y, hx, hy, vx, vy; bool falling; } item_t;
typedef struct { lv_obj_t *o; float x, y, vy, ph, pop; bool on; } bubble_t;
static struct {
    int mode, hits, snap_bub;
    bool no, drawn, held, moved;   /* no: too tired, «Играть» off till rested; moved: the dot moved since his pounce */
    bool yours;                    /* ball: your flick, toss or tilt sent it (only then is a headbutt a catch) */
    int his;                       /* what he did on his own: bumps of the ball, bubbles popped */
    float idle, cool, still, snap, self_pop, spawn, bump_t;
    float turn, way;               /* ball: how far it has rolled round, degrees; which way round, 1 or -1 */
    float fx, fy, pfx, pfy, fvx, fvy, sx, sy, dx, dy; /* the finger, its velocity (a flick); the tongue's target; the dot */
    item_t toy[TOYS];
    lv_draw_buf_t *icon[TOYS], *dot_b, *bub_b, *pop_b;
    lv_obj_t *dot;
    bubble_t bub[BUBBLES];
} pl;

static float frand(float a, float b) { return a + (b - a) * (float)lv_rand(0, 10000) / 10000.0f; }
static pet_t *pet(void) { return bib_pet(); }
static void place(lv_obj_t *o, float x, float y, int size) { lv_obj_set_pos(o, (int32_t)x - size / 2, (int32_t)y - size / 2); }
static void show(lv_obj_t *o, bool on) { lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !on); }

static lv_draw_buf_t *drawn(int toy, int size)
{
    lv_draw_buf_t *b = lv_draw_buf_create(size, size, LV_COLOR_FORMAT_ARGB8888, 0);
    LV_ASSERT_MALLOC(b);
    doodle_toy(toy, (uint32_t *)b->data, size, size);
    return b;
}

static void draw_once(void) /* the toys are drawn the first time he plays, not at power-on */
{
    if (pl.drawn) return;
    pl.drawn = true;
    for (int i = 0; i < TOYS; i++) lv_image_set_src(pl.toy[i].o, pl.icon[i] = drawn(TOY_BALL + i, ICON));
    lv_image_set_src(pl.dot, pl.dot_b = drawn(TOY_DOT, DOT));
    pl.bub_b = drawn(TOY_BUBBLE, BUB), pl.pop_b = drawn(TOY_POP, BUB);
    for (int i = 0; i < BUBBLES; i++) lv_image_set_src(pl.bub[i].o, pl.bub_b);
}

void play_create(lv_obj_t *parent)
{
    for (int i = 0; i < TOYS; i++) show(pl.toy[i].o = lv_image_create(parent), false);
    for (int i = 0; i < BUBBLES; i++) show(pl.bub[i].o = lv_image_create(parent), false);
    show(pl.dot = lv_image_create(parent), false);
}

static void drop(item_t *t, float vx) { t->falling = true, t->vx = vx, t->vy = -240; } /* a little hop, then off the glass */

static void end(bool fall) /* fall: the toy left out falls off the glass, else it just goes */
{
    for (int i = 0; i < TOYS; i++) {
        item_t *t = &pl.toy[i];
        if (lv_obj_has_flag(t->o, LV_OBJ_FLAG_HIDDEN) || t->falling) continue;
        if (fall) drop(t, t->x < MID ? -70 : 70);
        else show(t->o, false);
    }
    for (int i = 0; i < BUBBLES; i++) pl.bub[i].on = false, show(pl.bub[i].o, false);
    show(pl.dot, false);
    bib_tongue(false, 0, 0);
    pl.mode = OFF, pl.held = false, pl.snap = 0;
}

void play_stop(void) { end(false); }
bool play_busy(void) { return pl.mode != OFF; }

static void finish(int mood, float secs, const char *name) /* the game is over, one way or another */
{
    bib_react(mood, secs, name);
    end(true);
}

static void hit(void) /* a catch: a bit of play */
{
    int r = pet_event(pet(), PET_TOY);
    pl.hits++, pl.idle = 0;
    if (r == BIB_NO) pl.no = true, finish(BIB_TIRED, 2.5f, "worn out");
    else if (r == BIB_BORED) finish(BIB_BORED, 2.5f, "had enough"); /* full of fun: he looks away */
    else if (pl.hits >= HITS) finish(BIB_HAPPY, 2.0f, "play");
    else bib_react(BIB_HAPPY, 0.8f, "play");
}

/* not in the mood: glum, or something that happened still rankles. Bored stiff he plays anyway */
static bool unwilling(const pet_t *p)
{
    if (p->fun < pet_tune.play_bored) return false;
    if (p->after_mood >= 0) switch (p->after_why) {
        case PET_AFTER_SULK: case PET_AFTER_LOSE: case PET_AFTER_FED_UP: case PET_AFTER_GAG: case PET_AFTER_PARTED: case PET_AFTER_OVERSLEPT:
            return true;
        }
    return pet_valence(p) < pet_tune.play_mood;
}

bool bib_can_play(void)
{
    if (pl.no && pet()->energy >= pet_tune.play_again) pl.no = false; /* rested */
    return !pl.no;
}

void bib_play_start(void)
{
    pet_t *p = pet();
    if (p->asleep) { bib_action(BIB_ACT_PLAY); return; } /* nothing to play with: as before */
    bool tired = !bib_can_play() || p->energy < pet_tune.play_tired; /* «Играть» goes grey till he has rested */
    if (tired) pl.no = true;
    bib_feed_stop();
    end(false);
    draw_once();
    for (int i = 0; i < TOYS; i++) {
        item_t *t = &pl.toy[i];
        float a = 1.5708f + (i - 1) * 0.62f; /* along the bottom of the glass */
        t->hx = t->x = MID + cosf(a) * 158, t->hy = MID + sinf(a) * 158, t->y = t->hy + 90; /* they rise into view */
        t->falling = false;
        show(t->o, true);
    }
    pl.mode = tired || unwilling(p) ? SNUB : PICK, pl.hits = pl.his = 0, pl.idle = 0, pl.held = false;
}

static void snub(float dt) /* a look at each toy, then his eyes go up and away; he never takes one */
{
    float t0 = pl.idle, t = pl.idle += dt, k = fminf(1, dt * 8);
    for (int i = 0; i < TOYS; i++) {
        item_t *o = &pl.toy[i];
        o->x += (o->hx - o->x) * k, o->y += (o->hy - o->y) * k;
        place(o->o, o->x, o->y + sinf(lv_tick_get() / 333.0f + i * 2.1f) * 4, ICON);
    }
    if (t < SNUB_LOOK_S) {
        const item_t *o = &pl.toy[(int)(t / (SNUB_LOOK_S / TOYS)) % TOYS];
        bib_glance(o->hx, o->hy, 0.25f);
        return;
    }
    if (t0 < SNUB_LOOK_S) { /* away: tired, or a turned face */
        if (pl.no) bib_react(BIB_TIRED, SNUB_S - SNUB_LOOK_S + 1, "worn out");
        else bib_react(BIB_REFUSE, SNUB_S - SNUB_LOOK_S + 1, "not in the mood");
    }
    bib_glance(pl.toy[0].hx < MID ? MID + 170 : MID - 170, 60, 0.25f); /* up, away from the toys */
    if (t >= SNUB_S) end(true);
}

static void choose(int i) /* one of the three is taken: the others fall away and the game begins */
{
    for (int j = 0; j < TOYS; j++)
        if (j != i) drop(&pl.toy[j], pl.toy[j].x < pl.toy[i].x ? -90 : 90);
    item_t *t = &pl.toy[i];
    pl.mode = BALL + i, pl.idle = 0, pl.cool = 0.5f, pl.snap = 0, pl.held = false;
    if (pl.mode == BALL) t->vx = (MID - t->x) * 1.4f, t->vy = (MID - t->y) * 1.4f, pl.yours = true, pl.bump_t = 1.0f, pl.turn = 0, pl.way = 1; /* tossed at him */
    else show(t->o, false);
    if (pl.mode == LASER) pl.dx = t->x, pl.dy = t->y, pl.moved = false, pl.still = 0, show(pl.dot, true);
    if (pl.mode == BUBBLES_ON) pl.spawn = 0, pl.self_pop = 3.0f;
}

static void pop(int i, bool yours) /* only the ones you pop count: his own are just for fun */
{
    pl.bub[i].pop = 0.18f;
    lv_image_set_src(pl.bub[i].o, pl.pop_b);
    if (yours) hit();
    else {
        bib_react(BIB_HAPPY, 0.6f, "play"), pl.his++;
        if (bib_feature_on(BIB_F_VOICE)) voice_say(VOICE_POP); /* his tongue bursts it: the plip, not a chirp */
    }
}

/* his tongue out to (sx, sy) and back; true at the moment it gets there */
static bool tongue(float dt)
{
    float t0 = pl.snap, t = pl.snap += dt, k = bib_tongue_reach(t, SNAP_OUT_S, 0, SNAP_IN_S);
    if (k < 0) { bib_tongue(false, 0, 0), pl.snap = 0; return false; }
    bib_tongue(true, MID + (pl.sx - MID) * k, MID + 56 + (pl.sy - MID - 56) * k);
    return t0 < SNAP_OUT_S && t >= SNAP_OUT_S;
}

static void ball(float dt)
{
    item_t *b = &pl.toy[0];
    float x0 = b->x, y0 = b->y;
    if (pl.held) {
        b->x = pl.fx, b->y = pl.fy;
    } else {
        float tx, ty;
        bib_tilt(&tx, &ty);
        if (hypotf(tx, ty) > 0.25f) pl.yours = true; /* you are tilting it about */
        b->vx = (b->vx + tx * 900 * dt) * (1 - 0.5f * dt), b->vy = (b->vy + ty * 900 * dt) * (1 - 0.5f * dt); /* downhill, rolling to a stop */
        b->x += b->vx * dt, b->y += b->vy * dt;
        float dx = b->x - MID, dy = b->y - MID, d = hypotf(dx, dy) + 1e-3f, nx = dx / d, ny = dy / d, lim = MID - BALL_R - 4;
        float vn = b->vx * nx + b->vy * ny;
        if (d > lim) { /* the rim: it bounces */
            b->x = MID + nx * lim, b->y = MID + ny * lim;
            if (vn > 0) b->vx -= 1.8f * vn * nx, b->vy -= 1.8f * vn * ny;
        } else if (d < FACE_R && pl.cool <= 0 && vn < -150) {
            /* rolling at him: a headbutt back, a little aside (it loses speed: without a flick or a tilt the game runs
               down). A catch only if you sent it */
            float a = frand(-0.5f, 0.5f), ox = nx * cosf(a) - ny * sinf(a), oy = nx * sinf(a) + ny * cosf(a), out = -vn * 0.8f;
            b->vx = ox * out, b->vy = oy * out;
            pl.cool = 0.35f;
            bib_lunge(nx * 30, ny * 30);
            bib_bump(-2.0f);
            if (pl.yours) hit();
            else bib_react(BIB_HAPPY, 0.6f, "play");
            if (pl.mode != BALL) return;
        } else if (d < REACH && hypotf(b->vx, b->vy) < 140 && pl.cool <= 0 && (pl.bump_t -= dt) <= 0) {
            /* lying or rolling slowly within reach: he leans out and bumps it himself, off somewhere (not a catch) */
            float a = frand(-0.6f, 0.6f), ox = nx * cosf(a) - ny * sinf(a), oy = nx * sinf(a) + ny * cosf(a), out = frand(420, 560);
            b->vx = ox * out, b->vy = oy * out;
            bib_lunge(nx * 45, ny * 45);
            bib_bump(-2.5f);
            bib_react(BIB_HAPPY, 0.6f, "play");
            pl.cool = 0.5f, pl.yours = false, pl.his++;
            pl.bump_t = pet()->fun < pet_tune.play_bored ? frand(0.3f, 0.8f) : frand(0.6f, 1.8f); /* bored: he can't keep off it */
        }
    }
    bib_glance(b->x, b->y, 0.2f);
    float gone = hypotf(b->x - x0, b->y - y0);
    if (fabsf(b->x - x0) > gone * 0.2f) pl.way = b->x < x0 ? -1 : 1; /* straight up or down it goes on turning as it did */
    if (gone > 0.2f) pl.turn = fmodf(pl.turn + gone / BALL_R * 57.3f * pl.way + 360, 360), lv_image_set_rotation(b->o, (int32_t)(pl.turn * 10));
    place(b->o, b->x, b->y, ICON);
}

static void laser(float dt, bool bored)
{
    float ox = pl.dx, oy = pl.dy;
    if (pl.held) { /* the dot follows the finger, a little behind */
        float k = fminf(1, dt * 25);
        pl.dx += (pl.fx - pl.dx) * k, pl.dy += (pl.fy - pl.dy) * k;
    }
    if (hypotf(pl.dx - ox, pl.dy - oy) > 30 * dt) pl.still = 0, pl.moved = true;
    else pl.still += dt;
    if (pl.snap > 0) {
        if (tongue(dt)) {
            hit();
            if (pl.mode != LASER) return;
            if (!pl.held) { /* the laser zips off somewhere else */
                float a = frand(0, 6.283f), r = frand(60, 150);
                pl.dx = MID + cosf(a) * r, pl.dy = MID + sinf(a) * r;
            }
        }
        if (pl.snap == 0) pl.cool = 1.0f;
    } else if (pl.moved && pl.still > (bored ? 0.3f : 0.6f) && pl.cool <= 0) { /* it stopped: pounce */
        pl.snap = 1e-4f, pl.sx = pl.dx, pl.sy = pl.dy, pl.moved = false;
        bib_lunge((pl.dx - MID) * 0.15f, (pl.dy - MID) * 0.15f);
    }
    bib_glance(pl.dx, pl.dy, 0.2f);
    place(pl.dot, pl.dx, pl.dy, DOT);
}

static void bubbles(float dt, bool bored)
{
    int near = -1;
    float best = 170;
    if ((pl.spawn -= dt) <= 0) { /* a new one from the bottom */
        for (int i = 0; i < BUBBLES; i++)
            if (!pl.bub[i].on) {
                pl.bub[i].on = true, pl.bub[i].pop = 0, pl.bub[i].x = MID + frand(-120, 120), pl.bub[i].y = SCR - 50;
                pl.bub[i].vy = -frand(55, 85), pl.bub[i].ph = frand(0, 6.283f);
                lv_image_set_src(pl.bub[i].o, pl.bub_b);
                show(pl.bub[i].o, true);
                break;
            }
        pl.spawn = 0.7f;
    }
    for (int i = 0; i < BUBBLES; i++) {
        bubble_t *b = &pl.bub[i];
        if (!b->on) continue;
        if (b->pop > 0) {
            if ((b->pop -= dt) <= 0) b->on = false, show(b->o, false);
            continue;
        }
        b->y += b->vy * dt, b->x += sinf(lv_tick_get() / 500.0f + b->ph) * 20 * dt;
        if (b->y < MID && hypotf(b->x - MID, b->y - MID) > MID - 20) { b->on = false, show(b->o, false); continue; } /* gone over the top */
        place(b->o, b->x, b->y, BUB);
        float d = hypotf(b->x - MID, b->y - MID);
        if (d < best) best = d, near = i;
    }
    if (pl.snap > 0) {
        bool got = tongue(dt);
        if (pl.bub[pl.snap_bub].on && pl.bub[pl.snap_bub].pop <= 0) pl.sx = pl.bub[pl.snap_bub].x, pl.sy = pl.bub[pl.snap_bub].y;
        if (got && pl.bub[pl.snap_bub].on && pl.bub[pl.snap_bub].pop <= 0) pop(pl.snap_bub, false);
    } else if (near >= 0 && (pl.self_pop -= dt) <= 0) { /* now and then he pops one himself */
        pl.snap = 1e-4f, pl.snap_bub = near, pl.sx = pl.bub[near].x, pl.sy = pl.bub[near].y, pl.self_pop = bored ? 1.5f : 3.0f;
    }
    if (near >= 0) bib_glance(pl.bub[near].x, pl.bub[near].y, 0.2f);
}

void play_update(float dt)
{
    for (int i = 0; i < TOYS; i++) { /* toys dropped: they fall off the glass whatever else goes on */
        item_t *t = &pl.toy[i];
        if (!t->falling) continue;
        t->vy += 1500 * dt, t->x += t->vx * dt, t->y += t->vy * dt;
        if (t->y > SCR + ICON) t->falling = false, show(t->o, false);
        place(t->o, t->x, t->y, ICON);
    }
    if (pl.mode == OFF) return;
    pet_t *p = pet();
    if (p->asleep) { end(false); return; } /* face down: bedtime */
    bool bored = p->fun < pet_tune.play_bored;
    pl.cool -= dt;
    if (pl.held && dt > 0) { /* the finger's velocity, for a flick */
        pl.fvx += ((pl.fx - pl.pfx) / dt - pl.fvx) * 0.5f, pl.fvy += ((pl.fy - pl.pfy) / dt - pl.fvy) * 0.5f;
        pl.pfx = pl.fx, pl.pfy = pl.fy;
    }
    if (pl.mode == SNUB) { snub(dt); return; }
    if (pl.mode == PICK) {
        if ((pl.idle += dt) > PICK_IDLE_S) { end(true); return; }
        float k = fminf(1, dt * 8);
        for (int i = 0; i < TOYS; i++) {
            item_t *t = &pl.toy[i];
            t->x += (t->hx - t->x) * k, t->y += (t->hy - t->y) * k;
            place(t->o, t->x, t->y + sinf(lv_tick_get() / 333.0f + i * 2.1f) * 4, ICON);
        }
        const item_t *t = &pl.toy[(lv_tick_get() / 1100) % TOYS]; /* he looks them over, one after another */
        bib_glance(t->hx, t->hy, 0.25f);
        if (bored && pl.idle > BORED_PICK_S) choose((int)lv_rand(0, TOYS - 1)); /* can't wait: any will do */
        return;
    }
    if ((pl.idle += dt) > IDLE_S) { end(true); return; } /* nobody plays: the toy is left */
    if (pl.mode == BALL) ball(dt);
    else if (pl.mode == LASER) laser(dt, bored);
    else bubbles(dt, bored);
}

bool play_touch(int what, float x, float y)
{
    if (pl.mode == OFF) return false;
    pl.fx = x, pl.fy = y;
    if (what == PLAY_MOVE) { if (pl.held) pl.idle = 0; return pl.held; }
    if (what == PLAY_UP) {
        if (pl.held && pl.mode == BALL) { /* a flick throws it */
            pl.yours = true;
            float v = hypotf(pl.fvx, pl.fvy), k = v > 1200 ? 1200 / v : 1;
            pl.toy[0].vx = pl.fvx * k, pl.toy[0].vy = pl.fvy * k;
        }
        pl.held = false;
        return true;
    }
    pl.pfx = x, pl.pfy = y, pl.fvx = pl.fvy = 0;
    if (pl.mode == SNUB) { /* a toy pushed at him: a shake of the head */
        for (int i = 0; i < TOYS; i++)
            if (hypotf(x - pl.toy[i].x, y - pl.toy[i].y) < GRAB) { bib_react(BIB_NO, 1.0f, "not now"); return true; }
        return false;
    }
    if (pl.mode == PICK) {
        for (int i = 0; i < TOYS; i++)
            if (hypotf(x - pl.toy[i].x, y - pl.toy[i].y) < GRAB) { choose(i); return true; }
        return false;
    }
    if (pl.mode == BALL && hypotf(x - pl.toy[0].x, y - pl.toy[0].y) < BALL_R + 22) return pl.held = true, pl.idle = 0, true;
    if (pl.mode == LASER) return pl.held = true, pl.idle = 0, true; /* the dot jumps to the finger */
    if (pl.mode == BUBBLES_ON)
        for (int i = 0; i < BUBBLES; i++)
            if (pl.bub[i].on && pl.bub[i].pop <= 0 && hypotf(x - pl.bub[i].x, y - pl.bub[i].y) < BUB / 2 + 10) { pop(i, true); return true; }
    return false;
}

bool play_pos(int i, int *x, int *y)
{
    float px, py;
    if (i >= 0) {
        if ((pl.mode != PICK && pl.mode != SNUB) || i >= TOYS) return false;
        px = pl.toy[i].hx, py = pl.toy[i].hy;
    } else if (pl.mode == BALL) px = pl.toy[0].x, py = pl.toy[0].y;
    else if (pl.mode == LASER) px = pl.dx, py = pl.dy;
    else if (pl.mode == BUBBLES_ON) { /* the highest bubble up (the oldest) */
        int b = -1;
        for (int j = 0; j < BUBBLES; j++)
            if (pl.bub[j].on && pl.bub[j].pop <= 0 && (b < 0 || pl.bub[j].y < pl.bub[b].y)) b = j;
        if (b < 0) return false;
        px = pl.bub[b].x, py = pl.bub[b].y;
    } else return false;
    *x = (int)px, *y = (int)py;
    return true;
}

const char *play_report(void)
{
    static char r[48];
    static const char *const mode[] = {"off", "pick", "ball", "laser", "bubbles", "snub"};
    snprintf(r, sizeof r, "%s:%d:%s:%d", mode[pl.mode], pl.hits, pl.no ? "no" : "ok", pl.his);
    return r;
}

#include "bib.h"
#include "face.h"
#include "imu.h"
#include "mic.h"
#include "theme.h"
#include <stdio.h>
#include "doodle.h"
#include "pet.h"
#include "play.h"
#include "voice.h"
#include <math.h>
#include <string.h>

#define SCR 466
#define TAP_MS 300
#define SPREAD 0.55f  /* angle of each eye from the front of the (virtual, round) head, rad */
#define REST_SPACING 237.0f /* px between the eyes when looking straight */
#define HEAD_R (REST_SPACING / (2 * 0.5227f)) /* sin(SPREAD); turning the head slides the far eye behind the near one */
#define EYE_SCALE 1.45f /* mood table sizes -> screen */

typedef struct { float w, h, roll, taper, lid, tilt, smile, pw, ph, heart, glint, veins, wet; } shape_t;
#define SHAPE_N (int)(sizeof(shape_t) / sizeof(float))

/* One mood = eye shape + how Bib behaves in it. Anything left out is "neutral":
   w/h/pw/ph of 0 mean the neutral size, look_rate/look_amp/blink of 0 mean 1.
   roll/tilt are for the left eye (+ = inner corner down), mirrored for the right one. */
typedef struct {
    const char *name;
    shape_t s;
    float closed;              /* 0 open .. 1 shut */
    float gx, gy;              /* where it tends to look, -1..1 */
    float head_roll;
    float lid_asym, size_asym; /* right eye: extra lid, extra size */
    float cross;               /* pupils turned inward (+) */
    uint32_t tint;             /* white of the eye, 0 = white */
    float blush;
    float look_rate, look_amp; /* glances: how often, how far */
    float slow;                /* 0..1 sluggish */
    float tremble;             /* px */
    float sway_x, sway_y;      /* slow head circles / nods, rad */
    float nod, wag;            /* answers: the head nods yes / shakes no, rad */
    float blink;               /* blink frequency multiplier */
    float wink;                /* seconds between winks of the right eye, 0 = never */
    uint8_t fx;                /* scene effect around the face */
    const char *text;          /* drawn above the eyes */
    uint32_t text_color;
} mood_def_t;

enum { FX_NONE, FX_SWEAR, FX_RAIN, FX_DROOL, FX_ZZZ };

#define S(...) .s = {__VA_ARGS__}
static const mood_def_t moods[BIB_MOOD_COUNT] = {
    [BIB_NEUTRAL]     = {.name = "neutral"},
    [BIB_HAPPY]       = {"happy", S(.w = 118, .h = 124, .roll = -.06f, .taper = -.1f, .smile = .42f, .pw = .36f, .ph = .38f), .gy = -.8f, .head_roll = .12f},
    [BIB_SAD]         = {"sad", S(.w = 112, .h = 126, .roll = -.14f, .taper = .15f, .lid = .22f, .tilt = -.35f, .pw = .52f, .ph = .56f), .gy = .55f, .head_roll = -.1f, .slow = .3f},
    [BIB_ANGRY]       = {"angry", S(.w = 114, .h = 114, .roll = .16f, .taper = .3f, .lid = .3f, .tilt = .45f, .pw = .2f, .ph = .4f), .gy = .1f},
    [BIB_SURPRISED]   = {"surprised", S(.w = 124, .h = 160, .taper = -.05f, .pw = .24f, .ph = .26f), .gy = -.1f, .look_rate = 2},
    [BIB_SLEEPY]      = {"sleepy", S(.w = 122, .h = 124, .lid = .5f, .tilt = -.05f, .pw = .44f, .ph = .44f), .gy = .45f, .head_roll = .08f, .slow = .5f, .blink = 1.6f},
    [BIB_ASLEEP]      = {"asleep", S(.w = 122, .h = 124, .pw = .44f, .ph = .44f), .closed = 1, .gy = .4f, .head_roll = .1f, .fx = FX_ZZZ},
    [BIB_SKEPTICAL]   = {"skeptical", S(.w = 128, .h = 76, .roll = .04f, .lid = .08f, .pw = .52f, .ph = .3f), .lid_asym = .28f, .head_roll = -.06f},
    [BIB_CURIOUS]     = {"curious", S(.w = 124, .h = 148, .taper = -.05f, .pw = .5f, .ph = .54f), .lid_asym = -.1f, .gy = -.1f, .head_roll = .22f},
    [BIB_LOVE]        = {"love", S(.w = 120, .h = 128, .taper = -.08f, .smile = .2f, .pw = .46f, .ph = .46f, .heart = 1), .gy = -.15f, .head_roll = .1f, .blush = .6f},
    [BIB_DIZZY]       = {"dizzy", S(.w = 120, .h = 128, .lid = .12f, .pw = .34f, .ph = .34f), .lid_asym = .1f},
    [BIB_OUCH]        = {"ouch", S(.w = 126, .h = 26, .roll = .3f, .pw = .2f, .ph = .2f)},

    [BIB_STONED]      = {"stoned", S(.w = 124, .h = 122, .roll = -.04f, .lid = .42f, .tilt = -.04f, .smile = .24f, .pw = .46f, .ph = .48f, .veins = 1),
                         .gy = .1f, .head_roll = .1f, .tint = 0xFFE4E0, .look_amp = .5f, .slow = .75f, .sway_x = .06f, .sway_y = .04f, .blink = .6f},
    [BIB_PINKEYE]     = {"pinkeye", S(.w = 118, .h = 128, .lid = .25f, .tilt = -.1f), .gy = .2f, .lid_asym = .4f, .size_asym = .08f, .tint = 0xFF8C88, .slow = .2f, .blink = 2.5f},
    [BIB_NAUSEOUS]    = {"nauseous", S(.w = 116, .h = 124, .roll = -.06f, .lid = .3f, .tilt = -.2f, .pw = .38f, .ph = .4f), .gy = .2f, .lid_asym = .12f,
                         .tint = 0xD2F2B4, .slow = .4f, .sway_x = .12f, .sway_y = .08f}, /* green: shaken till he gags */
    [BIB_SICK]        = {"sick", S(.w = 112, .h = 118, .lid = .38f, .tilt = -.15f, .pw = .36f, .ph = .38f), .gy = .35f, .tint = 0xC6D0DA, .slow = .5f, .tremble = 1, .blink = 1.5f},
    [BIB_TIRED]       = {"tired", S(.w = 120, .h = 120, .lid = .45f, .tilt = -.12f, .pw = .42f, .ph = .44f), .gy = .3f, .look_amp = .6f, .slow = .45f, .blink = 1.8f},
    [BIB_EXHAUSTED]   = {"exhausted", S(.w = 118, .h = 112, .roll = -.06f, .lid = .62f, .tilt = -.15f), .gy = .45f, .head_roll = .12f, .slow = .7f, .sway_y = .05f, .blink = 2},

    [BIB_ANNOYED]     = {"annoyed", S(.w = 116, .h = 124, .roll = .06f, .lid = .2f, .tilt = .22f, .pw = .36f, .ph = .4f), .gx = .5f, .look_rate = .5f, .look_amp = .3f},
    [BIB_FURIOUS]     = {"furious", S(.w = 112, .h = 110, .roll = .2f, .taper = .35f, .lid = .36f, .tilt = .6f, .pw = .16f, .ph = .34f), .tint = 0xFFD6CC, .look_amp = .3f, .tremble = 1.2f},
    [BIB_RAGE]        = {"rage", S(.w = 110, .h = 106, .roll = .24f, .taper = .4f, .lid = .38f, .tilt = .7f, .pw = .14f, .ph = .3f), .tint = 0xFF3A28,
                         .look_rate = .3f, .look_amp = .2f, .tremble = 3},
    [BIB_SWEARING]    = {"swearing", S(.w = 118, .h = 118, .roll = .16f, .taper = .28f, .lid = .3f, .tilt = .5f, .pw = .2f, .ph = .38f), .look_rate = .5f,
                         .tremble = 1.5f, .fx = FX_SWEAR},
    [BIB_INDIGNANT]   = {"indignant", S(.w = 122, .h = 146, .roll = .08f, .lid = .12f, .tilt = .35f, .pw = .26f, .ph = .3f), .gy = -.2f, .head_roll = -.08f, .look_rate = 1.5f},
    [BIB_BELLIGERENT] = {"belligerent", S(.w = 116, .h = 112, .roll = .18f, .taper = .25f, .lid = .34f, .tilt = .5f, .pw = .3f, .ph = .42f), .gy = -.5f,
                         .look_rate = .4f, .look_amp = .2f},
    [BIB_HURT]        = {"hurt", S(.w = 114, .h = 124, .roll = -.12f, .lid = .2f, .tilt = -.32f, .pw = .5f, .ph = .54f, .glint = 1, .wet = 1),
                         .gx = -.3f, .gy = .3f, .head_roll = -.12f, .look_amp = .3f, .slow = .3f, .tremble = .4f},

    [BIB_SUSPICIOUS]  = {"suspicious", S(.w = 124, .h = 86, .lid = .44f, .tilt = .08f, .pw = .32f, .ph = .3f), .head_roll = .08f, .lid_asym = .08f,
                         .look_rate = .25f, .look_amp = .12f, .slow = .3f}, /* stares right at you */
    [BIB_CYNICAL]     = {"cynical", S(.w = 120, .h = 108, .lid = .42f, .tilt = -.08f, .pw = .34f, .ph = .36f), .gx = .3f, .gy = -.85f, .head_roll = .1f, .lid_asym = .1f,
                         .look_rate = .3f},
    [BIB_AFRAID]      = {"afraid", S(.w = 126, .h = 160, .roll = -.1f, .taper = -.1f, .lid = .08f, .tilt = -.3f, .pw = .18f, .ph = .2f), .gy = .1f,
                         .look_rate = 2.5f, .look_amp = .5f, .tremble = 2.2f},
    [BIB_NERVOUS]     = {"nervous", S(.w = 118, .h = 140, .lid = .06f, .tilt = -.15f, .pw = .3f, .ph = .32f), .look_rate = 4, .look_amp = .7f, .tremble = .8f, .blink = 2.2f},
    [BIB_DESPONDENT]  = {"despondent", S(.w = 108, .h = 114, .roll = -.12f, .lid = .34f, .tilt = -.4f, .pw = .42f, .ph = .46f), .gy = .7f, .head_roll = -.1f,
                         .look_rate = .4f, .look_amp = .4f, .slow = .6f},
    [BIB_LONELY]      = {"lonely", S(.w = 100, .h = 112, .roll = -.08f, .lid = .18f, .tilt = -.25f, .pw = .46f, .ph = .5f), .gx = -.6f, .gy = .5f, .tint = 0xD4DCE8,
                         .look_rate = .4f, .slow = .5f},
    [BIB_GLOOMY]      = {"gloomy", S(.w = 118, .h = 104, .lid = .5f, .tilt = .02f, .pw = .36f, .ph = .38f), .gy = .45f, .tint = 0x9EA3AA, .look_rate = .3f, .slow = .5f,
                         .fx = FX_RAIN},
    [BIB_DULL]        = {"dull", S(.w = 122, .h = 126, .lid = .35f, .pw = .3f, .ph = .32f), .head_roll = .15f, .lid_asym = .1f, .cross = .7f, .look_rate = .3f,
                         .slow = .6f, .blink = .5f},
    [BIB_SHY]         = {"shy", S(.w = 112, .h = 124, .roll = -.06f, .lid = .12f, .tilt = -.15f, .smile = .15f, .pw = .44f, .ph = .46f), .gx = -.7f, .gy = .55f,
                         .head_roll = -.15f, .blush = .9f, .look_rate = .6f, .look_amp = .4f},
    [BIB_SMUG]        = {"smug", S(.w = 124, .h = 104, .lid = .38f, .tilt = -.06f, .smile = .3f, .pw = .36f, .ph = .38f), .gx = .35f, .gy = -.1f, .head_roll = .14f,
                         .lid_asym = .08f, .look_rate = .4f, .slow = .2f},
    [BIB_BORED]       = {"bored", S(.w = 122, .h = 114, .lid = .45f, .tilt = -.04f, .pw = .34f, .ph = .36f), .gx = .5f, .gy = -.5f, .look_rate = .3f, .slow = .5f, .blink = .7f},
    [BIB_SHOCKED]     = {"shocked", S(.w = 138, .h = 172, .taper = -.08f, .pw = .14f, .ph = .15f), .look_rate = .02f, .look_amp = .05f, .tremble = 1, .blink = .05f,
                         .text = "!", .text_color = 0xFFFFFF},
    [BIB_DISMAYED]    = {"dismayed", S(.w = 118, .h = 146, .roll = -.12f, .lid = .12f, .tilt = -.4f, .pw = .3f, .ph = .32f), .gy = .1f, .look_rate = 2.5f,
                         .look_amp = .6f, .tremble = .6f},
    [BIB_PUZZLED]     = {"puzzled", S(.w = 120, .h = 132, .pw = .36f, .ph = .38f), .gx = .3f, .gy = -.3f, .head_roll = -.22f, .lid_asym = .3f, .size_asym = -.15f,
                         .look_rate = .5f, .text = "?", .text_color = 0xFFFFFF},

    [BIB_AMAZED]      = {"amazed", S(.w = 132, .h = 160, .taper = -.06f, .pw = .48f, .ph = .5f, .glint = 1), .gy = -.25f, .look_rate = .5f, .look_amp = .4f},
    /* one brow down, the other eye wide, chin up, looking right at you, and a wink now and then */
    [BIB_CHEEKY]      = {"cheeky", S(.w = 120, .h = 126, .lid = .22f, .tilt = .35f, .smile = .12f, .pw = .36f, .ph = .4f), .gy = -.25f, .head_roll = -.18f,
                         .lid_asym = -.3f, .size_asym = .1f, .look_rate = 1.2f, .look_amp = .3f, .wink = 2.8f},
    [BIB_CONTENT]     = {"content", S(.w = 124, .h = 124, .roll = -.06f, .taper = -.1f, .smile = .72f, .pw = .36f, .ph = .38f), .gy = -.3f, .head_roll = .1f, .look_rate = .3f, .slow = .4f, .blink = .6f},
    [BIB_COMFY]       = {"comfy", S(.w = 124, .h = 118, .lid = .38f, .smile = .2f, .pw = .4f, .ph = .42f), .gy = .1f, .look_rate = .3f, .slow = .6f, .blink = .5f},

    /* looking right at you, the head nods / shakes */
    [BIB_YES]         = {"yes", S(.w = 120, .h = 130, .taper = -.05f, .smile = .25f, .pw = .42f, .ph = .44f, .glint = .4f), .head_roll = .06f,
                         .look_rate = .1f, .look_amp = .1f, .nod = .13f},
    [BIB_NO]          = {"no", S(.w = 118, .h = 120, .roll = .04f, .lid = .2f, .tilt = .2f, .pw = .36f, .ph = .4f), .look_rate = .1f, .look_amp = .1f,
                         .wag = .2f},
    /* turns his face away, eyes half shut and a stern lid, and shakes his head */
    [BIB_REFUSE]      = {"refuse", S(.w = 116, .h = 112, .roll = .05f, .lid = .5f, .tilt = .1f, .pw = .3f, .ph = .34f), .gx = -.9f, .gy = .15f,
                         .head_roll = -.1f, .look_rate = .1f, .look_amp = .1f, .wag = .26f, .blink = .5f},
    [BIB_HUNGRY]      = {"hungry", S(.w = 124, .h = 142, .roll = -.08f, .lid = .08f, .tilt = -.3f, .pw = .5f, .ph = .54f, .glint = 1),
                         .gy = -.5f, .head_roll = .08f, .look_rate = .4f, .look_amp = .35f, .slow = .2f, .fx = FX_DROOL}, /* pleading up, drooling */
    [BIB_GROGGY]      = {"groggy", S(.w = 120, .h = 116, .roll = .05f, .lid = .52f, .tilt = .14f, .pw = .4f, .ph = .42f), /* one eye barely open, a frown */
                         .lid_asym = .14f, .size_asym = -.06f, .gy = .3f, .head_roll = .1f, .look_rate = .2f, .look_amp = .3f, .slow = .6f, .sway_y = .03f, .blink = 1.5f},
};
#undef S

static shape_t mood_shape(const mood_def_t *m)
{
    shape_t s = m->s;
    if (!s.w) s.w = 118;
    if (!s.h) s.h = 138;
    if (!s.pw) s.pw = .40f;
    if (!s.ph) s.ph = .44f;
    return s;
}
static float or1(float v) { return v ? v : 1; }

/* Damped spring: zeta < 1 overshoots, which is where the cartoon bounce comes from. */
typedef struct { float x, v; } spring_t;
static void spring(spring_t *s, float to, float stiff, float zeta, float dt)
{
    s->v += ((to - s->x) * stiff - s->v * 2.0f * sqrtf(stiff) * zeta) * dt;
    s->x += s->v * dt;
}

static struct {
    lv_obj_t *canvas, *text;
    lv_draw_buf_t *buf, *back; /* back: a second canvas when the face renders in the background (face_start) */
    face_t rface;              /* the frame being drawn in the background: a snapshot of face */
    face_rect_t front_rects[4], back_rects[4];
    bool pending;
    uint32_t last_swap;
    face_t face;
    imu_t imu;
    int mood, shown;
    /* reaction: a mood shown for a while on top of the base mood */
    int react_mood;
    float react_left, annoy, pet_total, pet_recent;
    bool toy;  /* this press is on a toy (play.c) */
    bool wipe; /* this press wiped the gag's puddle */
    float busy_until, tilt_seen[2]; /* the face drawn at full speed till then (stir), else at CALM_FRAME_MS */
    int draws, last_gap;            /* face frames started this second; the gap the last one waited for */
    float draws_t, ffps;            /* that second's start; face frames a second, for the simulator */
    float hic_left, hic_next, hic_roll; /* hiccups: how long they go on, the next one, the next roll of the dice */
    float untouched, dream_k;           /* nothing has happened this long; the daydream fading in and out (0..1) */
    float dream_left, dream_roll;       /* s of this one still to go; the next roll of the dice */
    bool dream;
    lv_obj_t *drool, *dream_bub[3];
    int wish;                           /* WISH_*: what this daydream dreams of */
    lv_obj_t *wish_o, *wish_icon;       /* the cloud and what is in it */
    lv_draw_buf_t *wish_b, *wish_ib;    /* drawn the first time he wishes */
    lv_draw_buf_t *drool_b[3]; /* the drop as it swells: small, middle, full */
    int drool_shown;
    float drool_t;
    int heaves;     /* gagging after a shaking: heaves to go (HEAVE_S each, once the shaking stops) */
    float heave_t;
    const char *react_name;
    bool meet_pending;
    spring_t shape[2][SHAPE_N];
    spring_t open, squash, look_x, look_y, head_yaw, head_pitch, head_roll, dizzy, lunge_x, lunge_y;
    spring_t tint[3], blush, tremble, nod, wag;
    const char *text_shown;
    float wink_t, next_wink;
    /* scene effects */
    lv_obj_t *rain_cloud;
    /* the pet behind the face */
    pet_t pet;
    bool auto_mood, bat_charging, no_shakes;
    unsigned feat_off; /* BIB_F_* bits switched off */
    float intro;       /* seconds into waking up after power-on; < 0: done */
    int bat_pct;
    int tz;
    int8_t near; /* the other Bib, PET_NEAR_* */
    float stroke_t, shakes, last_voice, greet_t;
    float dark_in;  /* > 0: the screen goes dark in this many seconds (lying face down) */
    bool dark;      /* the screen is off: nothing to draw */
    bool covered;   /* bib_covered(): something hides him whole */
    float room_db, mic_t, bang_wait, bang_db, last_bang; /* the room's level, and a bang waiting to be sure it is no breath */
    float notes[8];                                      /* when the last notifications came */
    int note_i;
    float sx, sy; /* where the finger went down */
    float glance_x, glance_y, glance_left; /* something on screen worth a look, e.g. a notification */
    void (*on_swipe)(int dir);
    int fx_shown;
    float zzz_t; /* when the letters last moved */
    float doze_t; /* nodding off: seconds since he began, -1 not */
    float spawn_t;
    float t, blink_t, next_blink, next_look, tgx, tgy, idle_roll, beat;
    float micro_x, micro_y, next_micro;
    bool touching, petting;
    float fx, fy, path, frame_ms;
    uint32_t last_tick, press_tick, last_draw;
    bool eco;
} s = {.bat_pct = -1, .intro = -1, .last_bang = -10}; /* the battery is unknown until the power chip says */

static float frand(float a, float b) { return a + (b - a) * (float)lv_rand(0, 10000) / 10000.0f; }
static void stir(float secs) { s.busy_until = fmaxf(s.busy_until, s.t + secs); } /* the face moves: draw at full speed */
static void blink(void) { s.blink_t = 0, stir(0.3f); }
const char *bib_mood_name(int mood) { return moods[mood].name; }

int bib_find_mood(const char *name)
{
    for (int i = 0; i < BIB_MOOD_COUNT; i++)
        if (!strcmp(moods[i].name, name)) return i;
    return -1;
}

/* what Bib says for a mood, -1 = nothing */
static int mood_voice(int mood)
{
    switch (mood) {
    case BIB_OUCH: return VOICE_POKE;
    case BIB_HAPPY: case BIB_CONTENT: case BIB_CHEEKY: case BIB_YES: return VOICE_HAPPY;
    case BIB_SAD: case BIB_HURT: case BIB_DESPONDENT: case BIB_LONELY: case BIB_GLOOMY: case BIB_HUNGRY: return VOICE_SAD;
    case BIB_ANGRY: case BIB_ANNOYED: case BIB_FURIOUS: case BIB_RAGE: case BIB_BELLIGERENT: case BIB_INDIGNANT: return VOICE_GROWL;
    case BIB_SURPRISED: case BIB_SHOCKED: case BIB_AMAZED: case BIB_AFRAID: case BIB_DISMAYED: return VOICE_OH;
    case BIB_LOVE: return VOICE_LOVE;
    case BIB_ASLEEP: case BIB_SLEEPY: case BIB_TIRED: case BIB_EXHAUSTED: case BIB_GROGGY: return VOICE_YAWN;
    case BIB_DIZZY: case BIB_STONED: return VOICE_DIZZY;
    case BIB_DULL: return VOICE_DERP;
    case BIB_NAUSEOUS: return VOICE_BURP;
    case BIB_CURIOUS: case BIB_PUZZLED: case BIB_SUSPICIOUS: return VOICE_HM;
    case BIB_SWEARING: return VOICE_CENSOR;
    case BIB_SKEPTICAL: case BIB_CYNICAL: case BIB_SMUG: case BIB_NO: case BIB_REFUSE: return VOICE_HMPH;
    }
    return -1;
}

#define FEAT(f) (!(s.feat_off >> (f) & 1))
#define HEARS(f) (FEAT(f) && !s.eco) /* listening for breath or bangs keeps the mic on: off when saving energy */
#define ECO_FRAME_MS 50   /* energy saving: at most 20 frames a second (the face is most of the battery after the panel) */
#define CALM_FRAME_MS 100 /* nothing on the move but his breath: ten face frames a second are plenty (big open eyes cost
                             ~46 ms a frame on both cores on the board) */
#define STIR_S 1.2f       /* full speed this long after anything happens: a look, a new mood, a touch, a tilt */
void bib_eco(bool on) { s.eco = on; }
bool bib_eco_on(void) { return s.eco; }
bool bib_mic_wanted(void) { return HEARS(BIB_F_BLOW) || HEARS(BIB_F_NOISE); }
void bib_feature(int f, bool on) { s.feat_off = on ? s.feat_off & ~(1u << f) : s.feat_off | 1u << f; }
bool bib_feature_on(int f) { return FEAT(f); }
void *bib_pet(void) { return &s.pet; }

static void say(int sound)
{
    if (sound < 0 || !FEAT(BIB_F_VOICE)) return;
    voice_say(sound);
    s.last_voice = s.t;
}

#define HEAVE_S 0.8f
static void react(int mood, float secs, const char *name)
{
    bool fresh = mood != s.react_mood || name != s.react_name;
    s.untouched = 0, s.dream = false, s.dream_left = s.dream_k = 0; /* something happened: no daydreaming */
    stir(secs + STIR_S);
    s.react_mood = mood;
    s.react_left = secs;
    s.react_name = name;
    if (!fresh) return; /* petting refreshes the same reaction every frame */
    static const struct { const char *name; int sound; } said[] = {
        {"yum", VOICE_NOM}, {"blown", VOICE_OH}, {"dislikes you", VOICE_HMPH}, {"time's up", -1 /* the timer rings itself, his voice on or off */},
        {"fed up", VOICE_GROWL}, {"gag", -1 /* the heaves end in a burp */}, {"hic", VOICE_HIC}, {"pet", VOICE_PURR}, {"meet", VOICE_HM}, {"face down", VOICE_YAWN}, {"won", VOICE_HAPPY}, {"lost", VOICE_SAD},
    };
    for (unsigned i = 0; i < sizeof said / sizeof said[0]; i++)
        if (!strcmp(name, said[i].name)) { say(said[i].sound); return; }
    say(mood_voice(mood));
}

void bib_react(int mood, float secs, const char *name) { react(mood, secs, name); }
void bib_overslept(void) { react(pet_event(&s.pet, PET_OVERSLEPT), 3.0f, "overslept"); }
void bib_on_swipe(void (*cb)(int dir)) { s.on_swipe = cb; }

void bib_set_mood(int mood)
{
    s.mood = (mood % BIB_MOOD_COUNT + BIB_MOOD_COUNT) % BIB_MOOD_COUNT;
    s.auto_mood = false;
    say(mood_voice(s.mood)); /* picked by hand: he says it */
}

void bib_auto(bool on) { s.auto_mood = on; }

void bib_time(int64_t now, int tz_min)
{
    s.tz = tz_min;
    if (s.pet.version != PET_VERSION) pet_init(&s.pet, now, tz_min, lv_rand(1, 0x7FFFFFFF));
    if (FEAT(BIB_F_TIME)) pet_update(&s.pet, now, tz_min);
    else s.pet.last = now; /* time stands still for him: nothing drops while filming */
    bool bat = FEAT(BIB_F_BATTERY), charging = bat && s.bat_charging; /* what the mood tree reads of the battery */
    if (charging && !s.pet.charging) s.pet.charge_since = s.pet.last;
    s.pet.charging = charging, s.pet.bat = (int8_t)(bat ? s.bat_pct : -1);
    s.pet.near = s.near;
    if (s.auto_mood) s.mood = pet_settle(&s.pet, tz_min);
}

/* plugged in he cheers up (comfy while it lasts), but it is not food: he is fed by hand (care page, the app) */
void bib_shake_ok(bool ok) { s.no_shakes = !ok; }
void bib_wake_up(void) { s.intro = 0, s.open.x = 0, s.open.v = 0; }

void bib_battery(int pct, bool charging)
{
    if (charging && !s.bat_charging && s.bat_pct >= 0 && FEAT(BIB_F_BATTERY)) say(VOICE_NOM); /* plugged in: a happy nom; no face, the charging screen covers it */
    s.bat_pct = pct, s.bat_charging = charging;
}

void bib_action(int act)
{
    int r = pet_event(&s.pet, act == BIB_ACT_FEED ? PET_FEED : PET_PLAY);
    if (r >= 0)
        react(r, 2.0f, act == BIB_ACT_PLAY ? (r == BIB_NO ? "worn out" : "play") : "yum");
}

/* ---------- feeding: «Кормить» lays three foods (of ten) along the bottom of the glass; a finger picks one and the others
   fall away. Drag it onto his face; while he chews three new ones come (never the one he just had): three pieces make a
   feed. Very hungry (food < feed_snap) he does not wait: his tongue whips out and snaps the food off the rim, like a
   gecko's; held out in a finger, he may snap it at once, after a moment, or wait to be fed (hand_now, hand_never);
   starving (food < feed_grab) he snaps at once and does not even wait for you to pick. Full, he turns his
   nose up, the food falls off the glass, and «Кормить» stays greyed out until he is hungry again (pet_feed_ok) ---------- */
#define FEED_OPTS 3
#define FEED_BITES 3
#define FEED_GRAB 60.0f   /* a finger this near a food takes it */
#define FEED_FACE 110.0f  /* let go this near the middle of his face and he eats it */
#define FEED_IDLE_S 12.0f /* nobody takes it: it falls away */
#define FEED_WAIT_S 0.9f  /* chewing, before the next three */
#define FEED_EYE_S 1.2f   /* starving: he looks them over this long, then takes one himself */
#define SNAP_LOOK_S 0.39f /* the gecko: he spots it, */
#define SNAP_BACK_S 0.15f /* (leaning back for this long at the end of it) */
#define SNAP_OUT_S 0.12f  /* the tongue shoots out, */
#define SNAP_HOLD_S 0.06f /* sticks */
#define SNAP_IN_S 0.18f   /* and comes back with it */
#define GULP_S 0.13f      /* food at his mouth shrinks away */
#define TONGUE_W 20
#define TONGUE_TIP 32
#define TONGUE_PTS 7
#define MOUTH_Y (SCR / 2 + 56)
#define TREAT 84
enum { FEED_OFF, FEED_PICK, FEED_ON };
typedef struct { lv_obj_t *o; int kind; bool falling; float gulp, x, y, hx, hy, vx, vy; } food_t; /* gulp: seconds left of being swallowed */
static struct {
    int mode, cur, last, bites, chews, crumbs; /* crumbs: to fly out now (effects) */
    bool held, finger; /* held: the food follows the finger; finger: this press took food (its release is no poke) */
    float idle, wait, chew_t, snap_t, ox, oy;
    float held_t, patience; /* how long the food has been held out to him, and how long he can bear it */
    food_t f[FEED_OPTS];
} feed = {.cur = -1};
/* the ten foods' pictures. One takes the board ~0.1 s or more, and three at once stopped the scene for as long: so they are
   drawn once, a row a tick while his face is on, and kept */
static lv_draw_buf_t *food_b[FOOD_COUNT];
static int food_rows; /* rows done, one food after another */
static void food_paint(int rows)
{
    for (; rows > 0 && food_rows < FOOD_COUNT * TREAT; rows--, food_rows++)
        doodle_food_rows(food_rows / TREAT, (uint32_t *)food_b[food_rows / TREAT]->data, TREAT, food_rows % TREAT, food_rows % TREAT + 1);
}
static lv_obj_t *tongue, *tongue_tip;
static lv_point_precise_t tongue_pts[TONGUE_PTS];
static float tongue_far; /* how far out it has been this time */

static bool food_shown(const food_t *f) { return !lv_obj_has_flag(f->o, LV_OBJ_FLAG_HIDDEN); }
static void food_drop(food_t *f, float vx) { f->falling = true, f->vx = vx, f->vy = -240; } /* a little hop, then off the glass */
static void tongue_hide(void)
{
    lv_obj_add_flag(tongue, LV_OBJ_FLAG_HIDDEN), lv_obj_add_flag(tongue_tip, LV_OBJ_FLAG_HIDDEN);
    tongue_far = 0;
}
static void tongue_to(float x, float y) /* from under his eyes out to x, y */
{
    float x0 = SCR / 2 + s.lunge_x.x, y0 = MOUTH_Y + s.lunge_y.x, dx = x - x0, dy = y - y0, len = hypotf(dx, dy) + 1e-3f;
    tongue_far = fmaxf(tongue_far, len);
    float slack = fminf((tongue_far - len) * 0.35f, len * 0.4f) * (dx < 0 ? 1 : -1); /* shot out taut; coming back it sags */
    for (int i = 0; i < TONGUE_PTS; i++) {
        float u = (float)i / (TONGUE_PTS - 1), b = slack * 4 * u * (1 - u);
        tongue_pts[i] = (lv_point_precise_t){x0 + dx * u + dy / len * b, y0 + dy * u - dx / len * b};
    }
    lv_line_set_points(tongue, tongue_pts, TONGUE_PTS);
    lv_obj_set_pos(tongue_tip, (int32_t)x - TONGUE_TIP / 2, (int32_t)y - TONGUE_TIP / 2);
    lv_obj_remove_flag(tongue, LV_OBJ_FLAG_HIDDEN), lv_obj_remove_flag(tongue_tip, LV_OBJ_FLAG_HIDDEN);
    s.next_blink = fmaxf(s.next_blink, 0.5f); /* his eyes stay on the prey */
}
float bib_tongue_reach(float t, float out, float hold, float in) /* 0..1 of the way there t seconds after it starts; < 0: it is back */
{
    if (t < out) { float p = 1 - t / out; return 1 - p * p; } /* fastest as it leaves him */
    float p = fmaxf(0, t - out - hold) / in;
    return p < 1 ? 1 - p * p : -1; /* and as it gets home */
}
void bib_tongue(bool on, float x, float y) { on ? tongue_to(x, y) : tongue_hide(); }
void bib_lunge(float dx, float dy) { s.lunge_x.v += dx * 9, s.lunge_y.v += dy * 9, stir(0.8f); }
void bib_bump(float v) { s.squash.v += v, stir(0.6f); }
void bib_tilt(float *x, float *y) { *x = s.imu.tilt_x, *y = s.imu.tilt_y; }

static void feed_end(bool drop) /* drop: whatever food is out falls off the glass, else it just goes */
{
    for (int i = 0; i < FEED_OPTS; i++) {
        food_t *f = &feed.f[i];
        if (!food_shown(f) || f->falling || f->gulp > 0) continue;
        if (drop) food_drop(f, f->x < SCR / 2 ? -70 : 70);
        else lv_obj_add_flag(f->o, LV_OBJ_FLAG_HIDDEN);
    }
    feed.mode = FEED_OFF, feed.held = false;
    tongue_hide();
}

static void feed_pick(int not) /* three different foods rise along the bottom of the glass, none of them `not` */
{
    food_paint((FEED_OPTS + 1) * TREAT - food_rows); /* only right after a start: enough to choose from */
    int ready = food_rows / TREAT;
    for (int i = 0; i < FEED_OPTS; i++) {
        food_t *f = &feed.f[i];
        bool again;
        do {
            f->kind = (int)lv_rand(0, ready - 1), again = f->kind == not;
            for (int j = 0; j < i; j++) again |= feed.f[j].kind == f->kind;
        } while (again);
        lv_image_set_src(f->o, food_b[f->kind]);
        float a = 1.5708f + (i - 1) * 0.62f;
        f->hx = f->x = SCR / 2 + cosf(a) * 158, f->hy = SCR / 2 + sinf(a) * 158, f->y = f->hy + 90; /* they rise into view */
        f->falling = false, f->gulp = 0;
        lv_image_set_scale(f->o, LV_SCALE_NONE);
        lv_obj_remove_flag(f->o, LV_OBJ_FLAG_HIDDEN);
    }
    feed.mode = FEED_PICK, feed.cur = -1;
    feed.held = false, feed.idle = feed.wait = feed.snap_t = 0;
}

void bib_feed_start(void)
{
    if (s.pet.asleep) { bib_action(BIB_ACT_FEED); return; } /* nothing to play with: as before */
    if (!pet_feed_ok(&s.pet)) { react(BIB_REFUSE, 1.6f, "refuses"); return; } /* he said no a moment ago */
    play_stop();
    feed_end(false);
    feed.bites = feed.chews = 0;
    feed_pick(-1);
}

void bib_feed_stop(void) { feed_end(false); }

static void feed_choose(int i, bool hang) /* one of the three is taken: the others fall away */
{
    for (int j = 0; j < FEED_OPTS; j++)
        if (j != i) food_drop(&feed.f[j], feed.f[j].x < feed.f[i].x ? -90 : 90);
    feed.mode = FEED_ON, feed.cur = i, feed.idle = feed.snap_t = 0;
    food_t *f = &feed.f[i];
    if (hang) { /* picked by a finger: it floats up to the rim (unless the finger brings it along) */
        float a = frand(-2.6f, -0.54f);
        f->hx = SCR / 2 + cosf(a) * 160, f->hy = SCR / 2 + sinf(a) * 160;
    } else {
        f->hx = f->x, f->hy = f->y; /* he took it himself: it stays where it was */
    }
}

bool bib_feed_pos(int i, int *x, int *y)
{
    if (i >= 0 ? feed.mode != FEED_PICK || i >= FEED_OPTS : feed.mode != FEED_ON || feed.wait > 0) return false;
    food_t *f = &feed.f[i >= 0 ? i : feed.cur];
    *x = (int)f->hx, *y = (int)f->hy;
    return true;
}

bool bib_can_feed(void) { return pet_feed_ok(&s.pet); }

const char *bib_feed_report(void)
{
    static char r[80];
    static const char *const mode[] = {"off", "pick", "on"};
    char food[48] = "-"; /* the chosen one, or while picking the three on offer */
    if (feed.cur >= 0) snprintf(food, sizeof food, "%s", doodle_food_name(feed.f[feed.cur].kind));
    else if (feed.mode == FEED_PICK)
        snprintf(food, sizeof food, "%s+%s+%s", doodle_food_name(feed.f[0].kind), doodle_food_name(feed.f[1].kind), doodle_food_name(feed.f[2].kind));
    snprintf(r, sizeof r, "%s:%d:%s:%s", mode[feed.mode], feed.bites, food, pet_feed_ok(&s.pet) ? "ok" : "full");
    return r;
}

static void feed_eat(void)
{
    food_t *f = &feed.f[feed.cur];
    int r = pet_event(&s.pet, PET_BITE);
    feed.held = false, feed.snap_t = 0;
    tongue_hide();
    if (r == BIB_REFUSE) { /* already full: nose up, a shake of the head, and the food falls off the glass */
        react(r, 1.6f, "refuses");
        food_drop(f, lv_rand(0, 1) ? 170 : -170); /* knocked aside */
        feed_end(true);
        return;
    }
    f->gulp = GULP_S;
    feed.chews = 3, feed.chew_t = 0, feed.last = f->kind;
    if (++feed.bites >= FEED_BITES || s.pet.food > pet_tune.full_line) { /* that is a feed (or he has had all he wants) */
        react(r, 2.0f, "yum");
        feed_end(false);
    } else {
        react(r, FEED_WAIT_S - 0.2f, "yum"); /* over before the next one, so each bite has its own nom */
        feed.wait = FEED_WAIT_S;
    }
}

static bool feed_snap(food_t *f, float dt) /* the gecko: true once the food is his */
{
    float t0 = feed.snap_t, t = feed.snap_t += dt, dx = f->x - SCR / 2, dy = f->y - MOUTH_Y;
    bib_glance(f->x, f->y, 0.2f);
    s.next_blink = fmaxf(s.next_blink, 0.5f);
    if (t0 < SNAP_LOOK_S - SNAP_BACK_S && t >= SNAP_LOOK_S - SNAP_BACK_S) bib_lunge(dx * -0.3f, dy * -0.3f), s.squash.v += 1.5f;
    if (t < SNAP_LOOK_S) return false;
    if (t0 < SNAP_LOOK_S) bib_lunge(dx * 0.5f, dy * 0.5f), s.squash.v -= 2.5f; /* and he throws himself after it */
    float k = bib_tongue_reach(t - SNAP_LOOK_S, SNAP_OUT_S, SNAP_HOLD_S, SNAP_IN_S);
    if (t < SNAP_LOOK_S + SNAP_OUT_S) feed.ox = f->x, feed.oy = f->y; /* out to it: on the rim, in a finger */
    else if (k >= 0) /* snatched: back with it */
        feed.held = false, f->x = SCR / 2 + (feed.ox - SCR / 2) * k, f->y = MOUTH_Y + (feed.oy - MOUTH_Y) * k;
    else {
        s.squash.v -= 3.0f; /* gulp */
        feed_eat();
        return true;
    }
    tongue_to(SCR / 2 + (feed.ox - SCR / 2) * k, MOUTH_Y + (feed.oy - MOUTH_Y) * k);
    return false;
}

static void feed_hold(void) /* a finger took the food: how long a hungry Bib holds back before snatching it */
{
    float r = frand(0, 1);
    feed.held = feed.finger = true, feed.held_t = feed.snap_t = 0;
    feed.patience = s.pet.food < pet_tune.feed_grab || r < pet_tune.hand_now ? 0         /* at once */
                    : r < pet_tune.hand_now + pet_tune.hand_never         ? 1e9f        /* he waits to be fed */
                                                                          : frand(1, 3); /* a moment of good manners */
}

static void food_place(const food_t *f, float bob) { lv_obj_set_pos(f->o, (int32_t)f->x - TREAT / 2, (int32_t)(f->y + bob) - TREAT / 2); }

static void feed_update(float dt)
{
    for (int i = 0; i < FEED_OPTS; i++) { /* food dropped: it falls off the glass whatever else goes on */
        food_t *f = &feed.f[i];
        if (f->gulp > 0) { /* swallowed: into where his mouth would be, smaller and smaller */
            float k = fminf(1, dt * 20);
            f->x += (SCR / 2 + s.lunge_x.x - f->x) * k, f->y += (MOUTH_Y + s.lunge_y.x - f->y) * k;
            if ((f->gulp -= dt) <= 0) lv_obj_add_flag(f->o, LV_OBJ_FLAG_HIDDEN);
            else lv_image_set_scale(f->o, (uint32_t)(LV_SCALE_NONE * (0.2f + 0.8f * f->gulp / GULP_S)));
            food_place(f, 0);
            continue;
        }
        if (!f->falling) continue;
        f->vy += 1500 * dt, f->x += f->vx * dt, f->y += f->vy * dt;
        if (f->y > SCR + TREAT) f->falling = false, lv_obj_add_flag(f->o, LV_OBJ_FLAG_HIDDEN);
        food_place(f, 0);
    }
    if (feed.mode == FEED_OFF) return;
    if (s.pet.asleep) { feed_end(false); return; } /* face down: bedtime */
    if (feed.chews > 0 && (feed.chew_t -= dt) <= 0) feed.chew_t = 0.22f, feed.chews--, feed.crumbs = 2, s.squash.v += 2.0f;
    float k = fminf(1, dt * 8); /* food let go floats back to where it hung */
    if (feed.mode == FEED_PICK) {
        if ((feed.idle += dt) > FEED_IDLE_S) { feed_end(true); return; } /* nobody chose: they fall away */
        for (int i = 0; i < FEED_OPTS; i++) {
            food_t *f = &feed.f[i];
            f->x += (f->hx - f->x) * k, f->y += (f->hy - f->y) * k;
            food_place(f, sinf(s.t * 3 + i * 2.1f) * 4);
        }
        const food_t *f = &feed.f[(int)(s.t / 1.1f) % FEED_OPTS]; /* he looks them over, one after another */
        bib_glance(f->hx, f->hy, 0.25f);
        if (s.pet.food < pet_tune.feed_grab && feed.idle > FEED_EYE_S) feed_choose((int)lv_rand(0, FEED_OPTS - 1), false); /* starving: any will do */
        return;
    }
    if (feed.wait > 0) {
        if ((feed.wait -= dt) <= 0) feed_pick(feed.last);
        return;
    }
    food_t *f = &feed.f[feed.cur];
    if (feed.held && feed.snap_t <= SNAP_LOOK_S) f->x = s.fx, f->y = s.fy, feed.idle = 0;
    bool hungry = s.pet.food < pet_tune.feed_snap, may = !feed.held || (feed.held_t += dt) >= feed.patience;
    if (feed.snap_t > 0 || (hungry && may)) { /* the gecko */
        if (!feed.held && feed.snap_t < SNAP_LOOK_S) f->x += (f->hx - f->x) * k, f->y += (f->hy - f->y) * k;
        if (feed_snap(f, dt)) return;
    } else if (feed.held) {
        if (hungry) bib_glance(f->x, f->y, 0.2f); /* eyes on it, holding back */
        else if (s.pet.food > pet_tune.full_line && hypotf(f->x - SCR / 2, f->y - SCR / 2) < FEED_FACE)
            react(BIB_REFUSE, 0.3f, "refuses"); /* he sees it coming and turns away */
    } else {
        if ((feed.idle += dt) > FEED_IDLE_S) { feed_end(true); return; } /* he gives up waiting: it falls away */
        f->x += (f->hx - f->x) * k, f->y += (f->hy - f->y) * k;
        bib_glance(f->x, f->y, 0.25f);
    }
    food_place(f, feed.held || feed.snap_t > SNAP_LOOK_S ? 0 : sinf(s.t * 3) * 4);
}

void bib_game(int result)
{
    static const struct { int ev; const char *name; } g[] = {{PET_WIN, "won"}, {PET_LOSE, "lost"}, {PET_RECORD, "record"}};
    react(pet_event(&s.pet, g[result].ev), 2.5f, g[result].name);
}

void bib_phone(int what)
{
    static const struct { int mood; const char *name; } r[] = {
        {BIB_NO, "declined"}, {BIB_PUZZLED, "missed call"}, {BIB_YES, "paired"}};
    if (!s.pet.asleep) react(r[what].mood, 2.5f, r[what].name);
}

/* a pile of notifications at once dismays him; one by one they are just a glance */
static void light_up(void);
void bib_wake(void) { light_up(); } /* something to look at came: a notification, a call */

void bib_note(void)
{
    light_up();
    s.notes[s.note_i++ % 8] = s.t;
    int n = 0;
    for (int i = 0; i < 8; i++) n += s.notes[i] > 0 && s.t - s.notes[i] < pet_tune.flood_s;
    if (n < pet_tune.flood_n || s.pet.asleep) return;
    react(pet_event(&s.pet, PET_FLOOD), 3.0f, "flood");
    memset(s.notes, 0, sizeof s.notes);
}

void bib_friend(int near) { s.near = (int8_t)near; }

/* lying face down the screen goes dark a second after he falls asleep; turned over, or a button, wakes it */
#define DARK_AFTER_S 1.0f
#define DARK_AGAIN_S 5.0f /* woken by a button while still face down: dark again after this */
bool bib_display_on(void) { return !s.dark; }

/* Power: left alone for a while (no touch, no button, not picked up, nothing from the phone) the screen dims, then goes
   dark and the face stops drawing - the face and the panel are most of the battery. A touch, a button, picking him up
   (turned more than 25 degrees from how he lay, once he has been still a moment) or a notification wakes him. In a
   pocket he is never still, and jolting alone keeps the screen on for a minute at most. Apps that are there to be looked at
   (a game, the timer, the torch...) hold him awake while open. */
#define DIM_BEFORE_S 5.0f
#define MOVE_HOLD_S 60.0f /* jolting holds the screen no longer than this after a wake or a finger: keys on the move */
#define REST_S 3.0f       /* asleep and still this long: from then on a turn wakes him */
static struct {
    int after;      /* seconds to sleep, 0 = never */
    float idle, lp[3], g[3], ref[3]; /* ref: gravity, slowly: where the device was a second or two ago */
    float since, rest; /* since: seconds from the last wake or finger; rest: still for this long, asleep, as g has it */
    bool moving_counts, locked; /* locked: in a pocket - only a deliberate press keeps or wakes the screen */
    bool dozed, dim, hold;
    float carried; /* seconds on the move while dark, going down four times slower when still */
} pw = {.after = 30};
void bib_power(int seconds) { pw.after = seconds < 0 ? 0 : seconds, pw.idle = 0; }
int bib_power_after(void) { return pw.after; }
void bib_hold_awake(bool on) { pw.hold = on; }
void bib_covered(bool on) { s.covered = on; }
void bib_motion_counts(bool on) { pw.moving_counts = on; }
void bib_lock(bool on) { pw.locked = on, pw.idle = 0; }
#define CARRIED_S 20.0f /* on the move in the dark this long: in a pocket */
#define CARRIED_G 0.1f
bool bib_carried(void) { return s.dark && pw.carried >= CARRIED_S; }
#define LOCKED_AFTER_S 6 /* locked, the screen does not stay on */
int bib_display_level(void) { return s.dark ? 0 : pw.dim ? 25 : 100; }

static void light_up(void)
{
    pw.idle = pw.since = pw.carried = 0, pw.dozed = pw.dim = false;
    s.dark = false;
    s.dark_in = s.imu.face_down && FEAT(BIB_F_FACEDOWN) ? DARK_AGAIN_S : 0;
}

void bib_seen(void)
{
    light_up();
    int r = pet_event(&s.pet, PET_SEEN); /* back after hours alone: glad, or sulking if he felt left */
    if (r >= 0) react(r, 3.0f, r == BIB_HURT ? "sulks" : "glad you're back"), s.greet_t = 1.2f;
}

const void *bib_pet_state(size_t *size)
{
    *size = sizeof s.pet;
    return &s.pet;
}

bool bib_pet_restore(const void *data, size_t size)
{
    const pet_t *p = data;
    if (size != sizeof *p || p->version != PET_VERSION) return false;
    s.pet = *p;
    return true;
}

static void meet(void)
{
    react(BIB_CURIOUS, 1.4f, "meet");
    s.meet_pending = true;
}

/* ---------- hiccups: now and then (hic_per_h) for a minute or so the face jumps with a «ик»; a scare cures them:
   a tap on his face ("boo!"), a bang, a drop ---------- */
void bib_hiccups(void)
{
    if (s.pet.asleep) return;
    s.hic_left = frand(40, 80), s.hic_next = 0.6f;
}

static void hic(void)
{
    s.lunge_y.v -= 320, s.squash.v -= 3.5f; /* the face jumps */
    blink();
    react(BIB_SURPRISED, 0.35f, "hic");
}

static bool scared(void) /* true: there were hiccups, and the scare cured them */
{
    if (s.hic_left <= 0) return false;
    s.hic_left = 0;
    return true;
}

static void hiccups(float dt)
{
    if (s.hic_left > 0) {
        if (s.pet.asleep) { s.hic_left = 0; return; }
        s.hic_left -= dt;
        if ((s.hic_next -= dt) <= 0) hic(), s.hic_next = frand(1.4f, 3.5f);
    } else if ((s.hic_roll -= dt) <= 0) { /* a roll a minute, awake and on show */
        s.hic_roll = 60;
        if (!s.pet.asleep && !s.dark && lv_rand(0, 9999) < pet_tune.hic_per_h / 60 * 10000) bib_hiccups();
    }
}

bool bib_hiccupping(void) { return s.hic_left > 0; }

/* ---------- daydreaming: now and then (dream_per_h), left alone in a calm mood, his eyes drift slowly off for DREAM_S and
   little thought bubbles rise; a touch snaps him out of it. Never over a bad mood ---------- */
#define DREAM_S 7
#define DREAM_QUIET_S 5 /* not right after something happened */
static int wish_pick(void);
void bib_daydream(void) { s.dream_left = DREAM_S, s.react_mood = -1, s.wish = wish_pick(); }
bool bib_dreaming(void) { return s.dream; }

/* A wish: hungry or bored, some of the daydreams (wish_chance) are of that: the bubbles rise between his eyes to a cloud with food
   or a toy in it, and he gazes up at it. The cloud is drawn once, the thing in it each time. */
#define WISH_W 128
#define WISH_H 76
#define WISH_ICON 50
int bib_wish(void) { return s.dream ? s.wish : WISH_NONE; }

static void wish_cloud(uint32_t *px) /* a plain cloud: two puffs on top, one each side, a flat bottom; antialiased */
{
    static const float c[4][3] = {{30, 50, 17}, {52, 32, 21}, {78, 27, 25}, {101, 48, 17}};
    for (int y = 0; y < WISH_H; y++)
        for (int x = 0; x < WISH_W; x++) {
            float d = 1e9f;
            for (int i = 0; i < 4; i++) d = fminf(d, sqrtf((x + .5f - c[i][0]) * (x + .5f - c[i][0]) + (y + .5f - c[i][1]) * (y + .5f - c[i][1])) - c[i][2]);
            float bx = fmaxf(fabsf(x + .5f - 65) - 36, 0), by = fmaxf(fabsf(y + .5f - 55) - 0, 0); /* the bottom: a rounded bar */
            d = fminf(d, sqrtf(bx * bx + by * by) - 15);
            float a = fminf(1, fmaxf(0, 0.5f - d));
            px[y * WISH_W + x] = (uint32_t)(a * 255) << 24 | 0xE8F0FF;
        }
}

static int wish_pick(void) /* what this daydream dreams of, if anything */
{
    const pet_t *p = &s.pet;
    float food = (pet_tune.urges[1].line - p->food) / pet_tune.urges[1].line, fun = (pet_tune.play_bored - p->fun) / pet_tune.play_bored;
    if (!bib_can_play()) fun = 0; /* too tired to want a game */
    if ((food <= 0 && fun <= 0) || lv_rand(0, 9999) >= pet_tune.wish_chance * 10000) return WISH_NONE;
    int w = food >= fun ? WISH_FOOD : WISH_TOY;
    if (!s.wish_b) {
        s.wish_b = lv_draw_buf_create(WISH_W, WISH_H, LV_COLOR_FORMAT_ARGB8888, 0);
        s.wish_ib = lv_draw_buf_create(WISH_ICON, WISH_ICON, LV_COLOR_FORMAT_ARGB8888, 0);
        LV_ASSERT_MALLOC(s.wish_b && s.wish_ib);
        wish_cloud((uint32_t *)s.wish_b->data);
        lv_image_set_src(s.wish_o, s.wish_b);
    }
    if (w == WISH_FOOD) doodle_food((int)lv_rand(0, FOOD_COUNT - 1), (uint32_t *)s.wish_ib->data, WISH_ICON, WISH_ICON);
    else {
        int toy = TOY_BALL + (int)lv_rand(0, 2); /* one of «Играть»'s three */
        uint32_t *px = (uint32_t *)s.wish_ib->data;
        doodle_toy(toy, px, WISH_ICON, WISH_ICON);
        for (int i = 0; toy == TOY_BUBBLES && i < WISH_ICON * WISH_ICON; i++) { /* pale blue on a pale cloud: a deeper blue, the
                                                                                    shine still white */
            uint32_t c = px[i], r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255, a = c >> 24;
            if (r < 240) px[i] = (a < 64 ? a * 3 : a) << 24 | (r / 4) << 16 | (g * 9 / 16) << 8 | (b * 7 / 8);
        }
    }
    lv_image_set_src(s.wish_icon, NULL), lv_image_set_src(s.wish_icon, s.wish_ib); /* drawn anew: show it anew */
    return w;
}

static void daydream(float dt)
{
    s.untouched += dt;
    bool can = !s.pet.asleep && !s.dark && s.react_mood < 0 && feed.mode == FEED_OFF && !play_busy() && s.hic_left <= 0 &&
               s.intro < 0 && !s.touching;
    if ((s.dream_roll -= dt) <= 0) { /* a roll a second */
        s.dream_roll = 1;
        bool calm = s.mood == BIB_NEUTRAL || s.mood == BIB_HAPPY || s.mood == BIB_CONTENT || s.mood == BIB_COMFY || s.mood == BIB_CURIOUS;
        bool wants = s.mood == BIB_HUNGRY || s.mood == BIB_BORED;
        if (can && s.dream_left <= 0 && s.dream_k <= 0 && s.auto_mood && (calm || wants) && s.untouched > DREAM_QUIET_S && s.glance_left <= 0 && !pw.dim &&
            lv_rand(0, 999999) < pet_tune.dream_per_h / 3600 * 1000000) {
            s.wish = wish_pick();
            if (calm || s.wish != WISH_NONE) s.dream_left = DREAM_S; /* hungry or bored, only of what he misses */
        }
    }
    s.dream_left = can && s.glance_left <= 0 ? fmaxf(0, s.dream_left - dt) : 0;
    s.dream = s.dream_left > 0;
    s.dream_k = s.dream ? fminf(1, s.dream_k + dt / 1.5f) : can ? fmaxf(0, s.dream_k - dt / 0.5f) : 0;
    static const float bx[2][3] = {{186, 154, 118}, {240, 234, 0}}, by[2][3] = {{84, 66, 56}, {126, 102, 0}}, br[3] = {7, 11, 16}; /* over his
        left eye, toward where he gazes; a wish's rise between his eyes to the cloud */
    bool wish = s.wish != WISH_NONE;
    for (int i = 0; i < 3; i++) { /* the bubbles come one after another and bob */
        float a = fminf(1, fmaxf(0, s.dream_k * 3 - i));
        lv_obj_t *o = wish && i == 2 ? s.wish_o : s.dream_bub[i];
        lv_obj_set_flag(s.dream_bub[i], LV_OBJ_FLAG_HIDDEN, a <= 0 || o != s.dream_bub[i]);
        lv_obj_set_flag(s.wish_o, LV_OBJ_FLAG_HIDDEN, !wish || s.dream_k * 3 - 2 <= 0);
        if (a <= 0) continue;
        lv_opa_t opa = (lv_opa_t)(a * 220);
        float bob = sinf(s.t * 1.3f + i) * 4;
        int32_t x, y;
        if (o == s.wish_o) x = SCR / 2 - WISH_W / 2, y = (int32_t)lroundf(14 + bob);
        else x = (int32_t)(bx[wish][i] - br[i]), y = (int32_t)lroundf(by[wish][i] - br[i] + bob);
        if (o == s.wish_o) { if (lv_obj_get_style_image_opa(o, 0) != opa) lv_obj_set_style_image_opa(o, opa, 0); }
        else if (lv_obj_get_style_bg_opa(o, 0) != opa) lv_obj_set_style_bg_opa(o, opa, 0); /* only when it */
        if (lv_obj_get_x(o) != x || lv_obj_get_y(o) != y) lv_obj_set_pos(o, x, y); /* changes */
    }
}

static void poke(void)
{
    blink();
    if (s.pet.asleep) { /* woken up: grumpy unless he has slept enough */
        int r = pet_event(&s.pet, PET_WAKE);
        react(r, 2.5f, "woken up");
        return;
    }
    if (scared()) { react(BIB_SURPRISED, 1.4f, "boo"); s.squash.v -= 4; return; } /* boo! the hiccups are gone */
    if (s.greet_t > 0) return; /* the touch that brought him back is not a poke */
    pet_event(&s.pet, PET_POKE);
    if ((s.annoy += 1) >= 2.5f) { /* about three pokes in a row; keep at it and he goes furious, red, swearing */
        int r = pet_event(&s.pet, PET_FED_UP);
        react(r, r == BIB_SWEARING ? 4.0f : 2.5f, "fed up");
        s.annoy = 0;
    } else if (!(s.react_mood >= 0 && s.react_left > 0 && !strcmp(s.react_name, "fed up"))) {
        react(BIB_OUCH, 0.45f, "poke"); /* not over a fed-up face: tapping on must show furious, rage, swearing */
    }
}

void bib_meet(void) { meet(); }

void bib_button(int id)
{
    s.untouched = 0;
    if (id == BIB_BTN_PWR) meet();
    else blink(); /* BOOT: free for now */
}

void bib_key(char k)
{
    static const char keys[] = "1234567890-=";
    for (int i = 0; i < (int)sizeof keys - 1 && i < BIB_MOOD_COUNT; i++)
        if (k == keys[i]) { bib_set_mood(i); s.react_mood = -1; }
    if (k == ' ') { bib_set_mood(s.mood + 1); s.react_mood = -1; }
    if (k == 'b') blink();
    if (k == 'm') meet();
}

void bib_imu(float ax, float ay, float az, float dt)
{
    int ev = imu_feed(&s.imu, ax, ay, az, dt);
    /* picked up? gravity, smoothed, against how he lay when he dozed off */
    float k = fminf(1, dt * 5);
    pw.lp[0] += (ax - pw.lp[0]) * k, pw.lp[1] += (ay - pw.lp[1]) * k, pw.lp[2] += (az - pw.lp[2]) * k;
    pw.since += dt;
    if (s.dark) pw.carried = fmaxf(0, fminf(CARRIED_S, pw.carried + (s.imu.energy > CARRIED_G ? dt : -dt / 4)));
    if (s.imu.energy > 0.35f && pw.since < MOVE_HOLD_S && !pw.locked) pw.idle = 0; /* handled, not just carried */
    if (s.imu.energy > 0.35f) s.untouched = 0;           /* and then he is not daydreaming either */
    if (fabsf(s.imu.tilt_x - s.tilt_seen[0]) + fabsf(s.imu.tilt_y - s.tilt_seen[1]) > 0.04f) /* tilted: the eyes roll */
        s.tilt_seen[0] = s.imu.tilt_x, s.tilt_seen[1] = s.imu.tilt_y, stir(0.8f);
    float k2 = fminf(1, dt * 0.7f);
    if (pw.ref[0] == 0 && pw.ref[1] == 0 && pw.ref[2] == 0) memcpy(pw.ref, pw.lp, sizeof pw.ref);
    pw.ref[0] += (pw.lp[0] - pw.ref[0]) * k2, pw.ref[1] += (pw.lp[1] - pw.ref[1]) * k2, pw.ref[2] += (pw.lp[2] - pw.ref[2]) * k2;
    if (pw.moving_counts && !s.dark) { /* a tilt game: tilting it is playing, though nothing touches the glass */
        float d = pw.lp[0] * pw.ref[0] + pw.lp[1] * pw.ref[1] + pw.lp[2] * pw.ref[2];
        float n = sqrtf((pw.lp[0] * pw.lp[0] + pw.lp[1] * pw.lp[1] + pw.lp[2] * pw.lp[2]) * (pw.ref[0] * pw.ref[0] + pw.ref[1] * pw.ref[1] + pw.ref[2] * pw.ref[2]));
        if (n > 0.1f && d / n < 0.9962f) { /* more than 5 degrees within the last second or two */
            if (pw.dim) light_up();
            pw.idle = 0;
        }
    }
    if (pw.dozed && !pw.locked) {
        float d = pw.lp[0] * pw.g[0] + pw.lp[1] * pw.g[1] + pw.lp[2] * pw.g[2];
        float n = sqrtf((pw.lp[0] * pw.lp[0] + pw.lp[1] * pw.lp[1] + pw.lp[2] * pw.lp[2]) * (pw.g[0] * pw.g[0] + pw.g[1] * pw.g[1] + pw.g[2] * pw.g[2]));
        float same = n > 0.1f ? d / n : 1; /* the cosine of the angle from g */
        if (pw.rest >= REST_S) {
            if (same < 0.906f) light_up(); /* turned more than 25 degrees */
        } else if (same < 0.990f || s.imu.energy > 0.1f) { /* still on the move, as in a pocket */
            memcpy(pw.g, pw.lp, sizeof pw.g), pw.rest = 0;
        } else {
            pw.rest += dt;
        }
    }
    if (!FEAT(BIB_F_FACEDOWN)) ev &= ~(IMU_FACE_DOWN | IMU_FACE_UP);
    if (ev & IMU_FACE_DOWN) { react(BIB_ASLEEP, INFINITY, "face down"); pet_event(&s.pet, PET_SLEEP); s.dark_in = DARK_AFTER_S; }
    if (ev & IMU_FACE_UP) {
        s.dark = false, s.dark_in = 0;
        int r = pet_event(&s.pet, PET_WAKE);
        react(r >= 0 ? r : BIB_SURPRISED, 1.5f, "woke up");
        blink();
    }
    if ((ev & IMU_UPSIDE) && !s.pet.asleep) react(BIB_PUZZLED, INFINITY, "upside down"); /* the world turned over */
    if ((ev & IMU_UPRIGHT) && s.react_mood >= 0 && !strcmp(s.react_name, "upside down")) s.react_left = 0;
    if ((ev & IMU_FALL) && !s.pet.asleep) { pet_event(&s.pet, PET_FRIGHT); react(BIB_SHOCKED, 2.0f, "dropped"); scared(); }
    if ((ev & IMU_SHAKE) && !s.imu.face_down && !s.no_shakes && FEAT(BIB_F_SHAKE)) {
        pet_event(&s.pet, PET_SHAKE);
        if ((s.shakes += 1) >= 2.5f) { /* about three in a row: he goes green and gags, and is queasy for a while */
            react(pet_event(&s.pet, PET_GAG), 4.5f, "gag");
            s.shakes = 0, s.heaves = 3, s.heave_t = -0.35f; /* a beat after the shaking stops, the heaves */
        }
        else react(BIB_DIZZY, 3.0f, "dizzy");
    }
    if (ev & IMU_STEP) pet_event(&s.pet, PET_STEP), s.untouched = 0; /* a walk is no time to daydream */
}

void bib_get_info(bib_info_t *o)
{
    *o = (bib_info_t){moods[s.shown].name, s.react_mood >= 0 ? s.react_name : "", (int)s.pet.steps_today,
                      s.imu.tilt_x, s.imu.tilt_y, s.imu.energy, s.imu.face_down, s.frame_ms,
                      s.pet.food, s.pet.energy, s.pet.fun, s.pet.love, s.pet.walk, s.pet.day_mood,
                      s.pet.asleep, s.auto_mood, pet_hour(s.pet.last, s.tz), s.shown, s.petting && s.touching};
}

/* ---------- scene effects: particles and sprites drawn over the face ---------- */
typedef struct { lv_obj_t *o; float x, y, vx, vy, life, max; } part_t;
#define N_SWEAR 2
#define N_DROPS 14 /* each one on the move is an area of its own for LVGL to redraw: few and long, not many and short */
#define DROP_STEP_S 0.04f
#define N_ZZZ 3
#define N_CRUMBS 6
#define CRUMB_PX 12
static part_t swear[N_SWEAR], drops[N_DROPS], zzz[N_ZZZ], crumbs[N_CRUMBS];

static part_t *free_part(part_t *pool, int n)
{
    for (int i = 0; i < n; i++)
        if (pool[i].life <= 0) return &pool[i];
    return NULL;
}

static void launch(part_t *p, float x, float y, float vx, float vy, float life)
{
    *p = (part_t){p->o, x, y, vx, vy, life, life};
    lv_obj_remove_flag(p->o, LV_OBJ_FLAG_HIDDEN);
}

/* move and fade (no shrinking: a scaled object is drawn through a layer, slow on the board) */
static void animate(part_t *pool, int n, float dt)
{
    for (int i = 0; i < n; i++) {
        part_t *p = &pool[i];
        if (p->life <= 0) continue;
        if ((p->life -= dt) <= 0) { lv_obj_add_flag(p->o, LV_OBJ_FLAG_HIDDEN); continue; }
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        float k = p->life / p->max, age = p->max - p->life;
        float opa = fminf(1, age / 0.12f) * fminf(1, k / 0.4f);
        lv_obj_set_style_opa(p->o, (lv_opa_t)(opa * 255), 0);
        lv_obj_set_pos(p->o, (int32_t)p->x - lv_obj_get_width(p->o) / 2, (int32_t)p->y - lv_obj_get_height(p->o) / 2);
    }
}

static lv_obj_t *sprite(lv_obj_t *parent, int w, int h, void (*draw)(uint32_t *, int, int))
{
    lv_draw_buf_t *b = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_ARGB8888, 0);
    LV_ASSERT_MALLOC(b);
    draw((uint32_t *)b->data, w, h);
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, b);
    lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    return img;
}

/* ---------- the gag's splash (a cartoon): on the last heave a spurt of green drops from under his eyes splats into a
   puddle at the bottom of the glass; it fades after a while, or a finger wipes it away ---------- */
#define PUKE_N 9
#define DROP_PX 30
#define PUDDLE_W 210
#define PUDDLE_H 70
#define PUDDLE_Y (SCR - 78)  /* the puddle's middle */
#define PUDDLE_S 7.0f        /* how long it lies there */
static struct {
    bool drawn;
    lv_draw_buf_t *drop_b, *pool_b;
    struct { lv_obj_t *o; float x, y, vx, vy; bool on; } d[PUKE_N];
    lv_obj_t *pool;
    float pool_t, pool_in; /* time left; how long it has been there */
} puke;

static void puke_create(lv_obj_t *parent)
{
    puke.pool = lv_image_create(parent);
    lv_obj_add_flag(puke.pool, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < PUKE_N; i++) {
        puke.d[i].o = lv_image_create(parent);
        lv_obj_add_flag(puke.d[i].o, LV_OBJ_FLAG_HIDDEN);
    }
}

static void puke_spurt(void) /* drawn the first time he needs it, not at power-on */
{
    if (!puke.drawn) {
        puke.drawn = true;
        puke.drop_b = lv_draw_buf_create(DROP_PX, DROP_PX, LV_COLOR_FORMAT_ARGB8888, 0);
        puke.pool_b = lv_draw_buf_create(PUDDLE_W, PUDDLE_H, LV_COLOR_FORMAT_ARGB8888, 0);
        LV_ASSERT_MALLOC(puke.drop_b);
        LV_ASSERT_MALLOC(puke.pool_b);
        doodle_splash(SPLASH_DROP, (uint32_t *)puke.drop_b->data, DROP_PX, DROP_PX);
        doodle_splash(SPLASH_PUDDLE, (uint32_t *)puke.pool_b->data, PUDDLE_W, PUDDLE_H);
        lv_image_set_src(puke.pool, puke.pool_b);
        lv_obj_set_pos(puke.pool, SCR / 2 - PUDDLE_W / 2, PUDDLE_Y - PUDDLE_H / 2);
        for (int i = 0; i < PUKE_N; i++) lv_image_set_src(puke.d[i].o, puke.drop_b);
    }
    for (int i = 0; i < PUKE_N; i++) { /* a fan of drops, out and down */
        float k = (i + 0.5f) / PUKE_N - 0.5f; /* from under his eyes, spread left to right */
        puke.d[i].x = SCR / 2 + s.lunge_x.x + k * 30, puke.d[i].y = SCR / 2 + 88 + s.lunge_y.x;
        puke.d[i].vx = k * 400 + frand(-30, 30), puke.d[i].vy = frand(-300, -120), puke.d[i].on = true;
        lv_obj_remove_flag(puke.d[i].o, LV_OBJ_FLAG_HIDDEN);
    }
    s.lunge_y.v += 260; /* the spurt throws him forward */
}

static void puke_update(float dt)
{
    for (int i = 0; i < PUKE_N; i++) {
        if (!puke.d[i].on) continue;
        puke.d[i].vy += 1400 * dt, puke.d[i].x += puke.d[i].vx * dt, puke.d[i].y += puke.d[i].vy * dt;
        if (puke.d[i].y >= PUDDLE_Y - 6 && puke.d[i].vy > 0) { /* splat: it joins the puddle */
            puke.d[i].on = false;
            lv_obj_add_flag(puke.d[i].o, LV_OBJ_FLAG_HIDDEN);
            if (puke.pool_t <= 0) puke.pool_in = 0, lv_obj_remove_flag(puke.pool, LV_OBJ_FLAG_HIDDEN);
            puke.pool_t = PUDDLE_S;
            continue;
        }
        lv_obj_set_pos(puke.d[i].o, (int32_t)puke.d[i].x - DROP_PX / 2, (int32_t)puke.d[i].y - DROP_PX / 2);
    }
    if (puke.pool_t <= 0) return;
    puke.pool_in += dt;
    if ((puke.pool_t -= dt) <= 0) { lv_obj_add_flag(puke.pool, LV_OBJ_FLAG_HIDDEN); return; }
    float a = fminf(1, fminf(puke.pool_in / 0.15f, puke.pool_t)); /* spreads in, fades out over the last second */
    lv_obj_set_style_image_opa(puke.pool, (lv_opa_t)(a * 255), 0);
}

static bool puke_wipe(float x, float y) /* a finger on the puddle wipes it away */
{
    if (puke.pool_t <= 0 || fabsf(x - SCR / 2) > PUDDLE_W / 2 + 10 || fabsf(y - PUDDLE_Y) > PUDDLE_H / 2 + 14) return false;
    puke.pool_t = fminf(puke.pool_t, 0.3f);
    return true;
}

const char *bib_puke_report(void)
{
    static char r[16];
    int n = 0;
    for (int i = 0; i < PUKE_N; i++) n += puke.d[i].on;
    snprintf(r, sizeof r, "%d/%d", n, puke.pool_t > 0);
    return r;
}

static void effects(int fx, float dt)
{
    if (fx != s.fx_shown) {
        lv_obj_set_flag(s.rain_cloud, LV_OBJ_FLAG_HIDDEN, fx != FX_RAIN);
        s.fx_shown = fx, s.spawn_t = 0;
    }
    s.spawn_t -= dt;
    part_t *p;
    if (fx == FX_SWEAR && s.spawn_t <= 0 && (p = free_part(swear, N_SWEAR))) {
        /* grawlix out of where a mouth would be, drifting up and away */
        static const char glyphs[] = "%$#@!&*";
        static const uint32_t colors[] = {0xFF4A3A, 0xFFD23A, 0xFFFFFF, 0xFF8A2A};
        char t[2] = {glyphs[lv_rand(0, sizeof glyphs - 2)], 0};
        lv_label_set_text(p->o, t);
        lv_obj_set_style_text_color(p->o, lv_color_hex(colors[lv_rand(0, 3)]), 0);
        launch(p, SCR / 2 + frand(-35, 35), 372, frand(-55, 55), frand(-130, -90), frand(1.2f, 1.7f));
        s.spawn_t = frand(0.9f, 1.4f); /* a curse every second or so, at most two in the air */
        if (s.t - s.last_voice > 4) say(VOICE_CENSOR); /* the beep once a spell, not per symbol */
    }
    if (fx == FX_DROOL) { /* a drop swells at the corner of the mouth he hasn't got, lets go and falls */
        static const int sz[3][2] = {{14, 20}, {20, 28}, {26, 36}}; /* width, height of the three stages */
        float t = s.drool_t = fmodf(s.drool_t + dt, 3.2f), x = SCR / 2 + s.lunge_x.x, y = SCR / 2 + 56 + s.lunge_y.x;
        int stage = t < 0.8f ? 0 : t < 1.6f ? 1 : 2;
        if (t >= 2.0f) y += 0.5f * 1400 * (t - 2.0f) * (t - 2.0f); /* it lets go and falls */
        else if (stage == 2) y += 4 * sinf((t - 1.6f) * 14); /* trembling before it goes */
        bool quiet = feed.mode != FEED_OFF || play_busy(); /* food or a toy on the glass: nothing to drool over */
        lv_obj_set_flag(s.drool, LV_OBJ_FLAG_HIDDEN, quiet || t > 2.8f);
        if (stage != s.drool_shown) s.drool_shown = stage, lv_image_set_src(s.drool, s.drool_b[stage]);
        lv_obj_set_pos(s.drool, (int32_t)x - sz[stage][0] / 2, (int32_t)y);
    } else lv_obj_add_flag(s.drool, LV_OBJ_FLAG_HIDDEN);
    if (fx == FX_RAIN && s.spawn_t <= 0 && (p = free_part(drops, N_DROPS))) {
        float cx = lv_obj_get_x(s.rain_cloud);
        launch(p, cx + frand(30, 140), 92, -25, frand(300, 360), 1.0f);
        s.spawn_t = frand(0.07f, 0.15f);
    }
    if (fx == FX_ZZZ && s.open.x < 0.15f && s.spawn_t <= 0 && (p = free_part(zzz, N_ZZZ))) { /* z, z, Z: off his brow, up and aside */
        launch(p, SCR / 2 + 92, 168, 15, -27, 3.6f);
        lv_obj_set_style_opa(p->o, 0, 0);
        s.spawn_t = 1.4f;
    }
    if (fx != FX_ZZZ) for (int i = 0; i < N_ZZZ; i++) zzz[i].life = fminf(zzz[i].life, 0.3f); /* awake: gone at once */
    for (; feed.crumbs > 0; feed.crumbs--) { /* each chew: two crumbs of what he eats, one each way */
        static int n;
        if (!(p = free_part(crumbs, N_CRUMBS))) { feed.crumbs = 0; break; }
        float a = ++n * 2.4f; /* any spot on the food will do for the colour */
        const uint32_t *px = (const uint32_t *)food_b[feed.last]->data;
        lv_obj_set_style_bg_color(p->o, lv_color_hex(px[(TREAT / 2 + (int)(sinf(a) * 14)) * TREAT + TREAT / 2 + (int)(cosf(a) * 14)] & 0xFFFFFF), 0);
        launch(p, SCR / 2 + s.lunge_x.x, MOUTH_Y + 14, (n & 1 ? 1 : -1) * (130 + 60 * sinf(a)), -170 + 70 * cosf(a), 0.6f);
    }
    for (int i = 0; i < N_CRUMBS; i++) crumbs[i].vy += 900 * dt;
    animate(crumbs, N_CRUMBS, dt);
    animate(swear, N_SWEAR, dt);
    static float drops_t;
    if ((drops_t += dt) >= DROP_STEP_S) animate(drops, N_DROPS, drops_t), drops_t = 0;
    lv_obj_set_pos(s.rain_cloud, SCR / 2 - 85 + (int32_t)(sinf(s.t * 0.7f) * 10), 26); /* the cloud drifts a little */
}

static void step(float dt, const mood_def_t *m, bool dizzy)
{
    float slow = m->slow;
    for (int i = 0; i < 2; i++) {
        shape_t to = mood_shape(m);
        if (i) to.lid += m->lid_asym;
        const float *tf = (const float *)&to;
        for (int j = 0; j < SHAPE_N; j++) spring(&s.shape[i][j], tf[j], 220 * (1 - 0.6f * slow), 0.5f, dt);
    }
    spring(&s.open, 1 - m->closed, 30, 1.0f, dt);
    spring(&s.squash, 0, 300, 0.25f, dt);
    spring(&s.lunge_x, 0, 160, 0.35f, dt), spring(&s.lunge_y, 0, 160, 0.35f, dt); /* a pounce, a headbutt: out and back */
    spring(&s.dizzy, dizzy, 20, 1.0f, dt);
    uint32_t tint = m->tint ? m->tint : 0xFFFFFF;
    for (int c = 0; c < 3; c++) spring(&s.tint[c], ((tint >> (16 - 8 * c)) & 255) / 255.0f, 20, 1.0f, dt);
    spring(&s.blush, m->blush, 20, 1.0f, dt);
    spring(&s.tremble, m->tremble, 20, 1.0f, dt);
    spring(&s.nod, m->nod, 20, 1.0f, dt);
    spring(&s.wag, m->wag, 20, 1.0f, dt);

    /* the eyes jump to the target, the head follows slowly and the eyes counter-rotate */
    float lean = s.eco ? 0 : 1; /* saving energy the eyes hold still instead of rolling with every tilt */
    float tx = s.tgx + m->gx + s.imu.tilt_x * 1.1f * lean, ty = s.tgy + m->gy + s.imu.tilt_y * 0.9f * lean; /* eyes roll downhill */
    tx = fmaxf(-1.2f, fminf(1.2f, tx));
    ty = fmaxf(-1.0f, fminf(1.0f, ty));
    float eye_k = 900 * (1 - 0.85f * slow), head_k = 45 * (1 - 0.7f * slow);
    float sway = s.t * 1.4f; /* nausea circles, respectful nods */
    spring(&s.look_x, tx * 0.9f + s.micro_x, eye_k, 0.65f, dt); /* micro-saccades move the pupils only */
    spring(&s.look_y, ty * 0.6f + s.micro_y, eye_k, 0.65f, dt);
    spring(&s.head_yaw, tx * 0.7f + m->sway_x * sinf(sway), head_k, 0.7f, dt);
    spring(&s.head_pitch, ty * 0.3f + m->sway_y * cosf(sway), head_k, 0.7f, dt);
    spring(&s.head_roll, m->head_roll + s.idle_roll, 30, 0.6f, dt);
}

static void power(float dt)
{
    if (lv_display_get_inactive_time(NULL) < 300 && !pw.locked) { /* a finger on the glass */
        if (pw.dozed) light_up();
        pw.idle = pw.since = 0;
    }
    pw.idle += dt;
    if (pw.hold && !pw.locked) pw.idle = 0;
    int after = pw.locked ? LOCKED_AFTER_S : pw.after;
    if (s.dark || after <= 0) { pw.dim = false; return; }
    pw.dim = pw.idle > after - fminf(DIM_BEFORE_S, after * 0.5f);
    if (pw.idle > after) {
        s.dark = true, pw.dozed = true, pw.dim = false;
        memcpy(pw.g, pw.lp, sizeof pw.g), pw.rest = 0;
    }
}

static void update(float dt)
{
    power(dt);
    feed_update(dt);
    play_update(dt);
    puke_update(dt);
    hiccups(dt);
    /* reactions */
    s.annoy = fmaxf(0, s.annoy - dt * 0.4f);
    s.shakes = fmaxf(0, s.shakes - dt / 20); /* three shakes within about a minute */
    if (s.heaves > 0 && !s.imu.shaking && (s.heave_t += dt) >= HEAVE_S) { /* gagging: a heave, a heave, a heave and a burp */
        s.heave_t = 0;
        if (--s.heaves == 0) say(VOICE_BURP), puke_spurt(); /* ...and up it comes */
    }
    if (s.petting && s.touching && (s.pet_recent -= dt) > 0) {
        s.pet_total += dt;
        if ((s.stroke_t += dt) > 0.5f) { s.stroke_t = 0; pet_event(&s.pet, PET_STROKE); }
        if (s.pet_total > 2.5f) react(BIB_LOVE, 2.5f, "love");
        else if (s.react_mood != BIB_LOVE) react(BIB_HAPPY, 1.0f, "pet");
        if (s.react_mood == BIB_HAPPY && !voice_busy()) say(VOICE_PURR); /* keeps purring while stroked */
    }
    /* the mic hears his own voice from the speaker: nothing it picks up then (or just after) is someone else's */
    static float hush;
    hush = voice_busy() ? 0 : hush + dt;
    bool ears = hush > 0.4f;
    if (!ears) s.bang_wait = 0;
    if (ears && mic_blowing() && HEARS(BIB_F_BLOW) && !s.pet.asleep) react(BIB_OUCH, 0.6f, "blown"); /* someone blows on him: he screws his eyes up */
    if (!mic_on()) s.mic_t = 0; /* switched off and on again: the room's level is learnt anew */
    if (mic_on() && HEARS(BIB_F_NOISE)) { /* a bang: far over the room's level, all at once */
        float db = mic_db();
        if ((s.mic_t += dt) < 2) s.room_db = db; /* the meter settles first */
        if (s.bang_wait > 0) { /* held back a moment: a breath on the mic starts the same way */
            s.bang_db = fmaxf(s.bang_db, db);
            if ((s.bang_wait -= dt) <= 0 && !mic_blowing() && !s.pet.asleep) {
                pet_event(&s.pet, PET_FRIGHT);
                react(s.bang_db >= pet_tune.shock_db ? BIB_SHOCKED : BIB_AFRAID, 2.0f, "bang");
                scared(); /* a fright cures hiccups */
            }
        } else if (ears && s.mic_t >= 2 && db >= pet_tune.loud_db && db - s.room_db >= pet_tune.loud_jump && s.t - s.last_bang > 3 && !mic_blowing())
            s.bang_wait = 0.45f, s.bang_db = db, s.last_bang = s.t;
        s.room_db += (db - s.room_db) * (1 - expf(-dt / 4)); /* a loud room becomes the room */
    }
    s.greet_t -= dt;
    if (s.dark_in > 0 && (s.dark_in -= dt) <= 0) s.dark = true;
    if (s.react_mood >= 0 && (s.react_left -= dt) <= 0) {
        s.react_mood = -1;
        if (s.meet_pending) {
            s.meet_pending = false;
            static const char *const said[BIB_MOOD_COUNT] = {[BIB_LOVE] = "likes you", [BIB_SHY] = "shy", [BIB_SUSPICIOUS] = "wary",
                                                             [BIB_ANGRY] = "dislikes you", [BIB_BELLIGERENT] = "dislikes you"};
            int r = pet_meet(&s.pet, (int)lv_rand(0, 99));
            react(r, 3.0f, said[r]);
        }
    }
    int mood = s.react_mood >= 0 ? s.react_mood : s.mood;
    if (mood != s.shown) {
        s.doze_t = mood == BIB_ASLEEP && s.react_mood < 0 && s.shown >= 0 && s.intro < 0 ? 0 : -1; /* put face down he just shuts them */
        /* his own mood swings get a comment now and then, not every time */
        if (s.react_mood < 0 && s.t - s.last_voice > 15 && lv_rand(0, 100) < 35) say(mood_voice(mood));
        s.shown = mood;
        s.next_look = 0;
        stir(1.5f); /* the new face springs into shape */
        s.squash.v -= 3.0f; /* anticipation: squash first, the spring overshoots into a stretch */
    }
    const mood_def_t *m = &moods[mood];
    /* waking up after power-on: out of black, sleepy and lopsided, a shake, then off he goes */
    static mood_def_t wake;
    if (s.intro >= 0) {
        float t = s.intro += dt;
        wake = moods[BIB_SLEEPY];
        wake.slow = 0.8f, wake.blink = 0.01f, wake.gy = 0.3f;
        if (t < 0.8f) wake.closed = 1;                                        /* still dark */
        else if (t < 3.0f) wake.closed = 1 - 0.6f * fminf(1, (t - 0.8f) / 1.6f), wake.lid_asym = 0.32f; /* one eye opens more */
        else if (t < 3.8f) {                                                  /* a shake to wake up */
            wake.closed = 0.25f, wake.lid_asym = 0.1f, wake.tremble = 3;
        } else {
            s.intro = -1;
            react(BIB_CHEEKY, 3.0f, "awake");
        }
        if (t >= 0.8f && t - dt < 0.8f) say(VOICE_YAWN);
        if (t >= 3.0f && t - dt < 3.0f) s.squash.v -= 4, say(VOICE_DIZZY);
        if (s.intro >= 0) m = &wake;
    }
    /* falling asleep: the lids droop, he catches himself, twice, his head nodding with them; then they stay shut */
    static mood_def_t doze;
    if (s.doze_t >= 0) {
        static const struct { float till, closed; } nod[] = {{0.7f, 0.95f}, {1.25f, 0.05f}, {2.0f, 1}, {2.4f, 0.45f}, {3.0f, 1}};
        int i = 0;
        s.doze_t += dt;
        while (i < 5 && s.doze_t > nod[i].till) i++;
        if (i == 5) s.doze_t = -1;
        else {
            doze = *m, m = &doze;
            doze.closed = fminf(nod[i].closed, 0.99f), doze.gy = 0.1f + 0.4f * nod[i].closed, doze.fx = 0, doze.look_amp = 0.05f, doze.blink = 0.01f;
            stir(0.2f);
        }
    }
    daydream(dt);
    static mood_def_t dream;
    if (s.dream) { /* his plain face with open eyes, slower, blinks far apart: a dream never looks like a bad mood */
        dream = moods[BIB_NEUTRAL];
        dream.slow = 0.6f, dream.blink = 0.35f;
        m = &dream;
    }
    bool awake = m->closed < 1 && s.intro < 0;
    float rate = or1(m->look_rate), amp = or1(m->look_amp);

    if (awake && (s.next_blink -= dt) <= 0) {
        blink();
        s.next_blink = lv_rand(0, 100) < 15 ? 0.3f : frand(1.8f, 5.0f) / or1(m->blink);
    }
    float shut = 0;
    if (s.blink_t >= 0) {
        const float close = 0.07f, open = 0.14f;
        shut = fmaxf(s.blink_t < close ? s.blink_t / close : 1.0f - (s.blink_t - close) / open, 0);
        if ((s.blink_t += dt) > close + open) s.blink_t = -1;
    }
    float wink = 0;
    if (awake && m->wink > 0 && (s.next_wink -= dt) <= 0) { s.wink_t = 0; s.next_wink = m->wink * frand(0.7f, 1.3f); }
    if (s.wink_t >= 0) {
        wink = fmaxf(0, s.wink_t < 0.08f ? s.wink_t / 0.08f : s.wink_t < 0.25f ? 1 : 1 - (s.wink_t - 0.25f) / 0.15f);
        if ((s.wink_t += dt) > 0.4f) s.wink_t = -1;
    }
    if (mood == BIB_LOVE && (s.beat -= dt) <= 0) { s.squash.v += 2.2f; s.beat = 0.7f; stir(0.4f); } /* heartbeat */

    if (s.touching && !s.petting) {
        s.tgx = (s.fx - SCR / 2) / 160.0f;
        s.tgy = (s.fy - SCR / 2) / 160.0f;
    } else if (s.glance_left > 0 && awake) {
        s.glance_left -= dt;
        s.tgx = (s.glance_x - SCR / 2) / 160.0f;
        s.tgy = (s.glance_y - SCR / 2) / 160.0f;
        if (s.glance_left <= 0) s.next_look = frand(0.3f, 0.8f);
    } else if (s.dream && s.wish != WISH_NONE) { /* up at the cloud, longingly */
        s.tgx = 0.12f * sinf(s.t * 0.4f);
        s.tgy = -0.75f;
        s.idle_roll = 0.08f * sinf(s.t * 0.23f);
    } else if (s.dream) { /* off somewhere: the eyes drift slowly, mostly up and away from the bubbles */
        s.tgx = -0.4f + 0.35f * sinf(s.t * 0.29f);
        s.tgy = -0.45f + 0.15f * sinf(s.t * 0.21f + 1.3f);
        s.idle_roll = 0.12f * sinf(s.t * 0.17f);
    } else if (mood == BIB_DIZZY) {
        s.tgx = cosf(s.t * 6) * 0.6f;
        s.tgy = sinf(s.t * 6) * 0.4f;
        s.idle_roll = sinf(s.t * 2.5f) * 0.25f;
    } else if ((s.next_look -= dt) <= 0) {
        bool centre = lv_rand(0, 100) < 25 || !awake;
        float nx = centre ? 0 : (lv_rand(0, 1) ? 1 : -1) * frand(0.4f, 1.1f) * amp, ny = centre ? 0 : frand(-0.6f, 0.6f) * amp;
        if (awake && fabsf(nx - s.tgx) > 0.9f && lv_rand(0, 100) < 50) blink(); /* big gaze shifts come with a blink */
        if (fabsf(nx - s.tgx) + fabsf(ny - s.tgy) > 0.2f) stir(0.4f); /* a new look: the eyes jump (the head follows calmly) */
        s.tgx = nx;
        s.tgy = ny;
        s.idle_roll = lv_rand(0, 100) < 25 ? frand(-0.12f, 0.12f) : 0; /* curious head tilt now and then */
        s.next_look = frand(0.5f, 2.2f) / rate;
    }
    if (awake && rate >= 0.2f && !s.dream && (s.next_micro -= dt) <= 0) {
        s.micro_x = frand(-0.08f, 0.08f);
        s.micro_y = frand(-0.06f, 0.06f);
        s.next_micro = frand(0.15f, 0.5f);
    }
    s.tgx = fmaxf(-1.2f, fminf(1.2f, s.tgx));
    s.tgy = fmaxf(-1.0f, fminf(1.0f, s.tgy));

    for (float left = dt; left > 0; left -= 1.0f / 120) step(fminf(left, 1.0f / 120), m, mood == BIB_DIZZY && s.intro < 0);
    lv_obj_set_flag(s.canvas, LV_OBJ_FLAG_HIDDEN, s.intro >= 0 && s.intro < 0.8f); /* black until he stirs */
    if (s.intro >= 3.0f) { /* the shake: the head whips side to side, fading out */
        float k = 1 - (s.intro - 3.0f) / 0.8f;
        s.head_yaw.x = sinf(s.intro * 34) * 0.45f * k, s.head_roll.x = sinf(s.intro * 27) * 0.25f * k;
    }
    s.t += dt;

    /* a heave: he hunches down and flattens, then jerks up and stretches */
    float heave_y = 0, heave_sq = 0, heave_shut = 0, hp_ = s.heaves > 0 && !s.imu.shaking ? s.heave_t / HEAVE_S : -1;
    if (hp_ >= 0 && hp_ < 0.6f) { float e = sinf(hp_ / 0.6f * 1.5708f); heave_y = 30 * e, heave_sq = 0.32f * e; }
    else if (hp_ >= 0.6f) { float q = (hp_ - 0.6f) / 0.4f, j = sinf(q * 3.14159f); heave_y = 30 * (1 - q) - 18 * j, heave_sq = 0.32f * (1 - q) - 0.4f * j, heave_shut = 0.6f * j; } /* eyes screwed up */
    float cx = SCR / 2 + s.lunge_x.x, cy = SCR / 2 + sinf(s.t * (awake ? 1.6f : 0.9f)) * (awake ? 2.5f : 5.0f) + s.lunge_y.x + heave_y;
    float swing = sinf(s.t * 13); /* yes / no: the head swings about twice a second, the pupils stay on you */
    float hy = s.head_yaw.x + s.wag.x * swing, hp = s.head_pitch.x + s.nod.x * swing, hr = s.head_roll.x;
    float open = fmaxf(s.open.x, 0) * (1 - shut) * (1 - heave_shut), sq = s.squash.x + heave_sq;
    float trem = fmaxf(s.tremble.x, 0), jx = frand(-1, 1) * trem, jy = frand(-1, 1) * trem;
    for (int i = 0; i < 2; i++) {
        float side = i ? 1.0f : -1.0f;
        shape_t cur;
        for (int j = 0; j < SHAPE_N; j++) ((float *)&cur)[j] = s.shape[i][j].x;
        const shape_t *sh = &cur;
        eye_t *e = &s.face.eye[i];
        float phi = hy + side * SPREAD;
        float k = EYE_SCALE * (1 + 0.35f * (cosf(phi) - 0.8525f)); /* cos(SPREAD): the far eye shrinks */
        float x0 = HEAD_R * sinf(phi), y0 = 240.0f * sinf(hp);

        if (i) k *= 1 + m->size_asym;
        e->w = sh->w * k * (1 + 0.12f * (1 - open)) * (1 - 0.5f * sq);
        e->h = sh->h * k * open * (1 + sq) * (i ? 1 - 0.95f * wink : 1);
        e->depth = sh->w * k * 0.5f; /* flatter discs foreshorten more when turned away */
        y0 += (sh->h * k - e->h) * 0.25f; /* closing settles toward the lower half */
        e->x = cx + x0 * cosf(hr) - y0 * sinf(hr) + jx + frand(-0.3f, 0.3f) * trem;
        e->y = cy + x0 * sinf(hr) + y0 * cosf(hr) + jy + frand(-0.3f, 0.3f) * trem;
        e->yaw = hy + side * SPREAD * 0.5f;
        e->pitch = hp;
        e->roll = hr - side * sh->roll;
        e->taper = sh->taper;
        e->lid = sh->lid;
        e->tilt = -side * sh->tilt;
        e->smile = sh->smile;
        /* dizzy: each pupil circles on its own, in opposite directions */
        float dz = s.dizzy.x * 0.45f, ph = s.t * 9 * side;
        e->look_x = fmaxf(-0.85f, fminf(0.85f, s.look_x.x - e->yaw + cosf(ph) * dz - side * m->cross));
        e->look_y = fmaxf(-0.7f, fminf(0.7f, s.look_y.x - hp + sinf(ph) * dz));
        e->pw = sh->pw;
        e->ph = sh->ph;
        e->heart = sh->heart;
        e->glint = sh->glint;
        e->veins = sh->veins;
        e->wet = sh->wet;
        e->wobble = 0.022f * fminf(e->w, e->h) * 0.5f;
        e->wob_t = s.t + i * 7.3f;

    }

    s.face.color = lv_color_to_u16(lv_color_make((uint8_t)(fminf(fmaxf(s.tint[0].x, 0), 1) * 255),
                                                 (uint8_t)(fminf(fmaxf(s.tint[1].x, 0), 1) * 255),
                                                 (uint8_t)(fminf(fmaxf(s.tint[2].x, 0), 1) * 255)));
    s.face.blush = fmaxf(s.blush.x, 0);
    /* the screen is dark: no rain, no bobbing "?" - they would keep LVGL drawing for nobody */
    effects(s.dark ? FX_NONE : m->fx, dt);
    const char *text = s.dark ? NULL : m->text;

    /* text above the eyes: swearing shakes, a question mark bobs */
    if (text != s.text_shown) {
        s.text_shown = text;
        lv_label_set_text(s.text, text ? text : "");
        lv_obj_set_style_text_color(s.text, lv_color_hex(m->text_color), 0);
    }
    if (text) {
        float bob = mood == BIB_SWEARING ? 0 : sinf(s.t * 3) * 6;
        lv_obj_align(s.text, LV_ALIGN_TOP_MID, (int)(jx * 2), 48 + (int)(bob + jy * 2));
    }

    /* keep the eyes inside the round screen: they move as a pair, so the one that hits the rim stops both */
    for (int pass = 0; pass < 3; pass++) {
        float mx = 0, my = 0, worst = 0;
        for (int i = 0; i < 2; i++) {
            eye_t *e = &s.face.eye[i];
            float dx = e->x - SCR / 2, dy = e->y - SCR / 2, d = sqrtf(dx * dx + dy * dy) + 1e-3f;
            float ea = e->w * 0.5f * (1 + fabsf(e->taper)), eb = e->h * 0.5f;
            float over = d + sqrtf(ea * dx * ea * dx + eb * dy * eb * dy) / d - (SCR / 2 - 8);
            if (over > worst) { worst = over; mx = -dx / d * over; my = -dy / d * over; }
        }
        if (worst <= 0) break;
        for (int i = 0; i < 2; i++) s.face.eye[i].x += mx, s.face.eye[i].y += my;
    }
}

/* LVGL redraws where an eye or a cheek was and is, a box each: boxes far apart stay apart, so the black between
   the eyes is not copied to the screen again */
static void redraw(const face_rect_t *was, const face_rect_t *now)
{
    for (int i = 0; i < 4; i++) {
        face_rect_t a = was[i].x2 >= was[i].x1 ? was[i] : now[i], b = now[i].x2 >= now[i].x1 ? now[i] : a;
        if (a.x2 < a.x1) continue;
        lv_area_t r = {LV_MIN(a.x1, b.x1), LV_MIN(a.y1, b.y1), LV_MAX(a.x2, b.x2), LV_MAX(a.y2, b.y2)};
        lv_obj_invalidate_area(s.canvas, &r);
    }
    animate(zzz, N_ZZZ, fminf(s.t - s.zzz_t, 0.25f)), s.zzz_t = s.t; /* with the face: no frames of their own */
}

/* how long frames take: smoothed, and the worst of each second with what was on then */
#define WORST_S 8
typedef struct { uint32_t sec; float ms; int mood; const char *reaction; } worst_t;
static worst_t worst[WORST_S];

/* ---------- developer mode: the wireframe and numbers under the skin, to show how he is made ---------- */
static struct {
    bool on;
    lv_obj_t *top, *bot;
    int frames;
    uint32_t since;
    float fps;
    char note[96];
} dev;
#define DEV_GREEN 0x34C759
#define DEV_PINK 0xFF2D95

/* The wireframe is plotted straight into the face's buffer, clipped to the boxes the renderer paints anyway (they are
   wiped with the next frame): no extra LVGL drawing, no extra area to refresh. */
static uint16_t *dev_px;
static face_rect_t dev_clip[4];
static uint16_t dev_ink(uint32_t rgb)
{
    uint16_t c = (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
    return s.face.swapped ? (uint16_t)(c << 8 | c >> 8) : c;
}

static void dev_dot(int x, int y, uint16_t c)
{
    for (int i = 0; i < 4; i++) {
        const face_rect_t *r = &dev_clip[i];
        if (x >= r->x1 && x <= r->x2 && y >= r->y1 && y <= r->y2) { dev_px[y * SCR + x] = c; return; }
    }
}

static void dev_line(float x1, float y1, float x2, float y2, uint16_t c, bool thick)
{
    int n = (int)fmaxf(fabsf(x2 - x1), fabsf(y2 - y1)) + 1;
    for (int k = 0; k <= n; k++) {
        int x = (int)(x1 + (x2 - x1) * k / n), y = (int)(y1 + (y2 - y1) * k / n);
        dev_dot(x, y, c);
        if (thick) dev_dot(x + 1, y, c), dev_dot(x, y + 1, c);
    }
}

static void dev_paint(uint16_t *px, const face_rect_t *clip)
{
    if (!dev.on) return;
    dev_px = px;
    memcpy(dev_clip, clip, sizeof dev_clip);
    uint16_t green = dev_ink(DEV_GREEN), white = dev_ink(0xFFFFFF), pink = dev_ink(DEV_PINK);
    for (int i = 0; i < 2; i++) {
        const eye_t *eye = &s.face.eye[i];
        float a = eye->w * 0.5f, b = eye->h * 0.5f, c = cosf(eye->roll), sn = sinf(eye->roll), px0 = 0, py0 = 0;
        for (int k = 0; k <= 32; k++) { /* the outline the shape springs toward */
            float t = k * 6.2831853f / 32, x = cosf(t) * a, y = sinf(t) * b;
            float X = eye->x + x * c - y * sn, Y = eye->y + x * sn + y * c;
            if (k) dev_line(px0, py0, X, Y, green, true);
            px0 = X, py0 = Y;
        }
        float ly = eye->y - b + eye->lid * eye->h; /* the lid */
        dev_line(eye->x - a, ly - eye->tilt * a, eye->x + a, ly + eye->tilt * a, green, true);
        float gx = eye->x + sinf(eye->look_x) * a, gy = eye->y + sinf(eye->look_y) * b; /* the gaze */
        dev_line(eye->x, eye->y, gx, gy, white, false);
        dev_line(gx - 8, gy, gx + 8, gy, white, false), dev_line(gx, gy - 8, gx, gy + 8, white, false);
    }
    for (int i = 0; i < 4; i++) { /* what the renderer repainted */
        const face_rect_t *r = &clip[i];
        if (r->x2 < r->x1) continue;
        dev_line(r->x1, r->y1, r->x2, r->y1, pink, false), dev_line(r->x2, r->y1, r->x2, r->y2, pink, false);
        dev_line(r->x2, r->y2, r->x1, r->y2, pink, false), dev_line(r->x1, r->y2, r->x1, r->y1, pink, false);
    }
}

static void dev_text(void)
{
    static const char *const why[] = {"сон", "карточка дня", "тело", "послевкусие", "нужда", "ночь", "занят", "палитра"};
    pet_why_t w;
    pet_mood_why(&s.pet, s.tz, &w);
    char t[160], b[200];
    snprintf(t, sizeof t, "DEV MODE\n%.0f к/с  кадр %.0f мс\n%s%s%s  <- %s", dev.fps, s.frame_ms, moods[s.shown].name,
             s.react_mood >= 0 ? " / " : "", s.react_mood >= 0 ? s.react_name : "", w.kind >= 0 && w.kind < 8 ? why[w.kind] : "?");
    snprintf(b, sizeof b, "наклон %+.1f %+.1f\nтряска %.1f  мик %.0f дБ  бат %d%%%s%s", s.imu.tilt_x, s.imu.tilt_y, s.imu.energy,
             mic_on() ? mic_db() : 0.0f, s.bat_pct, dev.note[0] ? "\n" : "", dev.note);
    lv_label_set_text(dev.top, t);
    lv_label_set_text(dev.bot, b);
}

static void dev_frame(void) /* each shown frame: count it, and redraw the wireframe where it was and is */
{
    if (!dev.on) return;
    dev.frames++;
    if (lv_tick_elaps(dev.since) >= 500) {
        dev.fps = dev.frames * 1000.0f / lv_tick_elaps(dev.since), dev.frames = 0, dev.since = lv_tick_get();
        dev_text();
    }
}

void bib_dev(bool on)
{
    dev.on = on;
    lv_obj_set_flag(dev.top, LV_OBJ_FLAG_HIDDEN, !on);
    lv_obj_set_flag(dev.bot, LV_OBJ_FLAG_HIDDEN, !on);
    dev.since = lv_tick_get(), dev.frames = 0;
    if (on) dev_text();
}
bool bib_dev_on(void) { return dev.on; }
void bib_dev_note(const char *line) { snprintf(dev.note, sizeof dev.note, "%s", line); }

static void dev_create(lv_obj_t *parent)
{
    for (int i = 0; i < 2; i++) {
        lv_obj_t *t = lv_label_create(parent);
        lv_obj_set_style_text_font(t, th->tiny, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(DEV_GREEN), 0);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(t, 330);
        lv_obj_align(t, i ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_TOP_MID, 0, i ? -18 : 26);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_CLICKABLE);
        if (i) dev.bot = t;
        else dev.top = t;
    }
    bib_dev(false);
}

static void frame_took(float ms)
{
    s.frame_ms += (ms - s.frame_ms) * 0.1f;
    dev_frame();
    uint32_t sec = lv_tick_get() / 1000;
    if (worst[sec % WORST_S].sec != sec || ms > worst[sec % WORST_S].ms)
        worst[sec % WORST_S] = (worst_t){sec, ms, s.shown, s.react_mood >= 0 ? s.react_name : ""};
}

float bib_frame_worst(int secs, const char **mood, const char **reaction)
{
    uint32_t now = lv_tick_get() / 1000;
    int k = -1;
    for (int i = 0; i < WORST_S; i++)
        if (now - worst[i].sec < (uint32_t)secs && worst[i].ms > 0 && (k < 0 || worst[i].ms > worst[k].ms)) k = i;
    if (mood) *mood = k < 0 ? "" : moods[worst[k].mood].name;
    if (reaction) *reaction = k < 0 ? "" : worst[k].reaction;
    return k < 0 ? 0 : worst[k].ms;
}

/* how long the next face frame waits after the last one: nothing at full speed while anything moves; calm, ten a second */
static uint32_t frame_gap(void)
{
    const mood_def_t *m = &moods[s.shown];
    bool calm = s.t > s.busy_until && !s.touching && s.react_mood < 0 && s.glance_left <= 0 && s.blink_t < 0 &&
                s.wink_t < 0 && s.intro < 0 && feed.mode == FEED_OFF && !play_busy() && s.heaves <= 0 && s.hic_left <= 0 &&
                (m->fx == FX_NONE || m->fx == FX_ZZZ || m->fx == FX_RAIN) && m->tremble < 0.5f && s.shown != BIB_DIZZY && !dev.on; /* dev mode measures the full rate */
    uint32_t gap = calm ? CALM_FRAME_MS : 0;
    return s.eco && gap < ECO_FRAME_MS ? ECO_FRAME_MS : gap;
}

static void counted(uint32_t gap) /* a face frame is on its way */
{
    s.last_gap = (int)gap, s.draws++;
    if (s.t - s.draws_t >= 1) s.ffps = s.draws / (s.t - s.draws_t), s.draws = 0, s.draws_t = s.t;
}

float bib_face_fps(void) { return s.ffps; }

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t el = lv_tick_elaps(s.last_tick);
    s.last_tick = lv_tick_get();
    update(fminf(el / 1000.0f, 0.25f)); /* dark, LVGL may run only five times a second */
    if (s.dark || s.covered || lv_obj_get_screen(s.canvas) != lv_screen_active()) { /* dark, covered or an app is open: keep living, skip drawing */
        s.last_swap = lv_tick_get(); /* and the time away is no slow frame */
        return;
    }
    if (s.t > 3) food_paint(1); /* after the first look round */
    if (face_start) { /* the firmware draws the next frame in the background while LVGL shows this one */
        if (face_busy) return;
        if (s.pending) { /* it is ready: swap the canvases and redraw where the eyes were and are */
            uint8_t *d = s.buf->data;
            s.buf->data = s.back->data, s.back->data = d;
            dev_paint((uint16_t *)s.buf->data, s.rface.drawn);
            redraw(s.front_rects, s.rface.drawn);
            memcpy(s.back_rects, s.front_rects, sizeof s.back_rects);
            memcpy(s.front_rects, s.rface.drawn, sizeof s.front_rects);
            s.pending = false;
            if (!s.last_gap) frame_took((float)lv_tick_elaps(s.last_swap)); /* a frame held back on purpose is no slow frame */
            s.last_swap = lv_tick_get();
        }
        uint32_t gap = frame_gap();
        if (lv_tick_elaps(s.last_draw) < gap) return; /* the cores rest until the next frame is due */
        s.last_draw = lv_tick_get();
        counted(gap);
        s.rface = s.face; /* this moment's eyes, drawn over what the back canvas held two frames ago */
        memcpy(s.rface.drawn, s.back_rects, sizeof s.rface.drawn);
        s.pending = true;
        face_start(&s.rface, (uint16_t *)s.back->data, SCR, SCR);
        return;
    }
    uint32_t gap = frame_gap();
    if (lv_tick_elaps(s.last_draw) < gap) return;
    s.last_draw = lv_tick_get();
    counted(gap);
    face_rect_t was[4];
    memcpy(was, s.face.drawn, sizeof was);
    face_draw(&s.face, (uint16_t *)s.buf->data, SCR, SCR);
    dev_paint((uint16_t *)s.buf->data, s.face.drawn);
    redraw(was, s.face.drawn);
    if (!gap) frame_took((float)lv_tick_elaps(s.last_tick));
}

/* tap = poke, press and stroke = pet, press and hold = Bib looks at the finger */
static void touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        lv_point_t p;
        lv_indev_get_point(lv_indev_active(), &p);
        float d = code == LV_EVENT_PRESSED ? 0 : hypotf(p.x - s.fx, p.y - s.fy);
        s.fx = p.x;
        s.fy = p.y;
        s.path += d;
        if (d > 1.5f) s.pet_recent = 0.3f;
        if (lv_tick_elaps(s.press_tick) > 450 && s.path > 80 && !feed.finger && !s.toy) s.petting = true; /* quicker is a swipe; food or a toy dragged is no stroke */
        if (code == LV_EVENT_PRESSING && s.toy) play_touch(PLAY_MOVE, s.fx, s.fy);
    }
    if (code == LV_EVENT_PRESSED) {
        if (s.dream) react(BIB_SURPRISED, 0.8f, "daydream over"), blink(), s.greet_t = 1.2f; /* snapped out: that touch is no poke */
        s.untouched = 0;
        bib_seen();
        s.sx = s.fx, s.sy = s.fy;
        s.press_tick = lv_tick_get();
        s.touching = true;
        s.petting = false;
        s.path = s.pet_total = 0;
        if (feed.mode == FEED_PICK) { /* picked one of the three (a tap sends it up to the rim, a drag brings it along) */
            for (int i = 0; i < FEED_OPTS && !feed.held; i++)
                if (hypotf(s.fx - feed.f[i].x, s.fy - feed.f[i].y) < FEED_GRAB) feed_choose(i, true), feed_hold();
        } else if (feed.mode == FEED_ON && feed.wait <= 0 && feed.snap_t <= SNAP_LOOK_S &&
                   hypotf(s.fx - feed.f[feed.cur].x, s.fy - feed.f[feed.cur].y) < FEED_GRAB)
            feed_hold(); /* took it (not once his tongue is out) */
        if (!feed.finger) s.toy = play_touch(PLAY_DOWN, s.fx, s.fy); /* a toy took this press */
        if (!feed.finger && !s.toy) s.wipe = puke_wipe(s.fx, s.fy);   /* or the puddle: wiped */
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        s.touching = false;
        stir(0.6f); /* the eyes settle after the finger */
        s.next_look = frand(0.4f, 1.0f);
        if (feed.finger) { /* let go of the food: on his face he eats it, anywhere else it floats back (if his tongue left any) */
            feed.finger = false;
            if (feed.held && code == LV_EVENT_RELEASED && hypotf(s.fx - SCR / 2, s.fy - SCR / 2) < FEED_FACE) feed_eat();
            else feed.held = false;
            return;
        }
        if (s.wipe) { s.wipe = false; return; } /* wiping is no poke */
        if (s.toy) { /* let go of a toy (a flick throws the ball) */
            s.toy = false;
            play_touch(PLAY_UP, s.fx, s.fy);
            return;
        }
        float dx = s.fx - s.sx, dy = s.fy - s.sy;
        uint32_t ms = lv_tick_elaps(s.press_tick);
        /* a quick one-way flick is a swipe (to the apps, the settings); slow back-and-forth strokes stay petting */
        bool across = ms < 450 && fabsf(dx) > 110 && fabsf(dy) < fabsf(dx) * 0.6f && s.path < fabsf(dx) * 1.4f;
        bool along = ms < 450 && fabsf(dy) > 110 && fabsf(dx) < fabsf(dy) * 0.6f && s.path < fabsf(dy) * 1.4f;
        int dir = across ? (dx < 0 ? BIB_SWIPE_LEFT : BIB_SWIPE_RIGHT) : dy < 0 ? BIB_SWIPE_UP : BIB_SWIPE_DOWN;
        if (code == LV_EVENT_RELEASED && (across || along) && s.on_swipe) s.on_swipe(dir);
        else if (code == LV_EVENT_RELEASED && ms < TAP_MS && s.path < 25) poke();
    }
}

void bib_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, lv_color_black(), 0);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE); /* toys and food come in from beyond the glass: no scrollbars, and nothing to drag the page about */

    /* the face is drawn in the screen's own byte order (the board's panel takes RGB565 swapped): LVGL then copies it
       to the frame as it is, without a pass swapping every pixel */
    s.face.swapped = lv_display_get_color_format(NULL) == LV_COLOR_FORMAT_RGB565_SWAPPED;
    lv_color_format_t cf = s.face.swapped ? LV_COLOR_FORMAT_RGB565_SWAPPED : LV_COLOR_FORMAT_RGB565;
    s.buf = lv_draw_buf_create(SCR, SCR, cf, 0);
    LV_ASSERT_MALLOC(s.buf);
    lv_draw_buf_clear(s.buf, NULL);
    if (face_start) {
        s.back = lv_draw_buf_create(SCR, SCR, cf, 0);
        LV_ASSERT_MALLOC(s.back);
        lv_draw_buf_clear(s.back, NULL);
        for (int i = 0; i < 4; i++) s.front_rects[i] = s.back_rects[i] = (face_rect_t){0, 0, -1, -1};
    }
    s.canvas = lv_canvas_create(parent);
    lv_canvas_set_draw_buf(s.canvas, s.buf);
    lv_obj_add_flag(s.canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s.canvas, touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s.canvas, touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s.canvas, touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s.canvas, touch_cb, LV_EVENT_PRESS_LOST, NULL);
    dev_create(parent); /* over the canvas */

    s.face.color = 0xFFFF;
    s.face.pupil_color = 0x18C3; /* #1C1C1C: a touch above black so a pupil at the rim still reads on AMOLED */
    s.face.heart_color = 0xFA2F; /* #FF4479 */
    s.face.shading = 0; /* flat whites: the soft shadow crescent cost a third of the ESP32 frame */
    s.face.blush_color = 0xFBD4; /* #FF7AA0 */
    shape_t start = mood_shape(&moods[0]);
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < SHAPE_N; j++) s.shape[i][j].x = ((const float *)&start)[j];
    for (int c = 0; c < 3; c++) s.tint[c].x = 1;

    s.face.vein_color = 0xD9A7;  /* #D8343A */
    s.face.water_color = 0xAEDF; /* #A8D8FF */
    s.wink_t = s.doze_t = -1;
    s.hic_roll = 60;

    s.rain_cloud = sprite(parent, 170, 80, doodle_rain_cloud);
    for (int i = 0; i < N_DROPS; i++) {
        lv_obj_t *d = drops[i].o = lv_obj_create(parent);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 3, 24);
        lv_obj_set_style_radius(d, 2, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(0x9CC4FF), 0);
        lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < N_CRUMBS; i++) {
        lv_obj_t *c = crumbs[i].o = lv_obj_create(parent);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, CRUMB_PX, CRUMB_PX);
        lv_obj_set_style_radius(c, 4, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < N_ZZZ; i++) {
        lv_obj_t *l = zzz[i].o = lv_label_create(parent);
        lv_obj_set_style_text_font(l, i == 1 ? &lv_font_montserrat_48 : &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0x7F98B8), 0);
        lv_label_set_text(l, "z");
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < N_SWEAR; i++) {
        lv_obj_t *l = swear[i].o = lv_label_create(parent);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_48, 0);
        lv_obj_set_size(l, 60, 58);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    }

    tongue = lv_line_create(parent); /* under the food and the toys: its tip carries them */
    lv_obj_set_style_line_width(tongue, TONGUE_W, 0);
    lv_obj_set_style_line_rounded(tongue, true, 0);
    lv_obj_set_style_line_color(tongue, lv_color_hex(0xFF6F91), 0);
    tongue_tip = lv_obj_create(parent);
    lv_obj_remove_style_all(tongue_tip);
    lv_obj_remove_flag(tongue_tip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(tongue_tip, TONGUE_TIP, TONGUE_TIP);
    lv_obj_set_style_radius(tongue_tip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(tongue_tip, lv_color_hex(0xFF6F91), 0);
    lv_obj_set_style_bg_opa(tongue_tip, LV_OPA_COVER, 0);
    tongue_hide();
    for (int i = 0; i < FOOD_COUNT; i++) {
        food_b[i] = lv_draw_buf_create(TREAT, TREAT, LV_COLOR_FORMAT_ARGB8888, 0);
        LV_ASSERT_MALLOC(food_b[i]);
    }
    for (int i = 0; i < FEED_OPTS; i++) {
        feed.f[i].o = lv_image_create(parent);
        lv_image_set_src(feed.f[i].o, food_b[i]);
        lv_obj_add_flag(feed.f[i].o, LV_OBJ_FLAG_HIDDEN);
    }
    play_create(parent);
    puke_create(parent);
    static const int tear[3][2] = {{14, 20}, {20, 28}, {26, 36}};
    for (int i = 0; i < 3; i++) { /* the drool: a teardrop in three sizes, drawn once */
        s.drool_b[i] = lv_draw_buf_create(tear[i][0], tear[i][1], LV_COLOR_FORMAT_ARGB8888, 0);
        LV_ASSERT_MALLOC(s.drool_b[i]);
        doodle_splash(SPLASH_TEAR, (uint32_t *)s.drool_b[i]->data, tear[i][0], tear[i][1]);
    }
    s.drool = lv_image_create(parent);
    lv_image_set_src(s.drool, s.drool_b[0]);
    lv_obj_add_flag(s.drool, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 3; i++) { /* the daydream's thought bubbles: 14, 22, 32 px */
        lv_obj_t *b = s.dream_bub[i] = lv_obj_create(parent);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 14 + i * 8 + (i == 2) * 2, 14 + i * 8 + (i == 2) * 2);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0xE8F0FF), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    }
    s.wish_o = lv_image_create(parent); /* a wish's cloud, drawn when first needed */
    lv_obj_add_flag(s.wish_o, LV_OBJ_FLAG_HIDDEN);
    s.wish_icon = lv_image_create(s.wish_o);
    lv_obj_align(s.wish_icon, LV_ALIGN_TOP_LEFT, (WISH_W - WISH_ICON) / 2, 16);

    s.text = lv_label_create(parent);
    lv_obj_set_style_text_font(s.text, &lv_font_montserrat_48, 0);
    lv_label_set_text(s.text, "");
    s.open.x = 1;
    s.react_mood = -1;
    s.auto_mood = true;
    s.blink_t = -1;
    s.next_blink = 2;
    s.last_tick = lv_tick_get();
    lv_timer_create(tick_cb, face_start ? 4 : 16, NULL); /* in the background mode a finished frame is picked up quickly */
}

void bib_portrait(int mood, uint16_t *buf, int size) { bib_portrait_look(mood, buf, size, 0, 0); }

static void portrait(int mood, uint16_t *buf, int size, float dx, float dy, bool plain, bool mask);
void bib_portrait_look(int mood, uint16_t *buf, int size, float dx, float dy) { portrait(mood, buf, size, dx, dy, false, false); }

void bib_portrait_cut(int mood, uint32_t *argb, int size)
{
    size_t n = (size_t)size * size;
    uint16_t *px = lv_malloc(2 * n * sizeof *px), *m = px + n; /* the eyes on black, and their shape in white */
    memset(argb, 0, n * sizeof *argb);
    if (!px) return;
    portrait(mood, px, size, 0, 0, true, false);
    portrait(mood, m, size, 0, 0, true, true);
    for (size_t i = 0; i < n; i++) {
        uint32_t a = m[i] >> 5 & 63, c[3] = {(px[i] >> 11) * 255u / 31, (px[i] >> 5 & 63) * 255u / 63, (px[i] & 31) * 255u / 31};
        if (!a) continue;
        for (int k = 0; k < 3; k++) c[k] = c[k] * 63 / a > 255 ? 255 : c[k] * 63 / a; /* the black it was mixed with, out */
        argb[i] = (a * 255 / 63) << 24 | c[0] << 16 | c[1] << 8 | c[2];
    }
    lv_free(px);
}

/* plain: RGB565 whatever the screen's byte order; mask: the eyes' whole shape in white */
static void portrait(int mood, uint16_t *buf, int size, float dx, float dy, bool plain, bool mask)
{
    const mood_def_t *m = &moods[mood];
    shape_t sh = mood_shape(m);
    face_t f = s.face; /* the colours */
    float k = EYE_SCALE * size / SCR, c = size / 2.0f;
    for (int i = 0; i < 4; i++) f.drawn[i] = (face_rect_t){0, 0, -1, -1};
    f.blush = m->blush;
    if (m->tint && !mask) f.color = lv_color_to_u16(lv_color_hex(m->tint));
    else f.color = 0xFFFF;
    if (plain) f.swapped = 0, f.blush = 0;
    if (mask) f.pupil_color = f.heart_color = 0xFFFF;
    for (int i = 0; i < 2; i++) {
        float side = i ? 1 : -1;
        eye_t *e = &f.eye[i];
        memset(e, 0, sizeof *e);
        float closed = m->closed;
        e->w = sh.w * k * (i ? 1 + m->size_asym : 1);
        e->h = sh.h * k * (1 - 0.9f * closed) * (i ? 1 + m->size_asym : 1);
        e->depth = sh.w * k * 0.5f;
        e->x = c + side * REST_SPACING / 2 * size / SCR;
        e->y = c + m->gy * 6 * size / SCR;
        e->yaw = side * SPREAD * 0.5f;
        e->roll = m->head_roll * 0.5f - side * sh.roll;
        e->taper = sh.taper;
        e->lid = fminf(1, sh.lid + (i ? m->lid_asym : 0));
        e->tilt = -side * sh.tilt;
        e->smile = sh.smile;
        e->look_x = fmaxf(-0.85f, fminf(0.85f, m->gx * 0.3f + dx - e->yaw - side * m->cross));
        e->look_y = fmaxf(-0.7f, fminf(0.7f, m->gy * 0.3f + dy));
        e->pw = sh.pw, e->ph = sh.ph, e->heart = sh.heart, e->glint = sh.glint;
        if (!mask) e->veins = sh.veins, e->wet = sh.wet;
    }
    memset(buf, 0, (size_t)size * size * 2);
    face_draw(&f, buf, size, size);
}

void bib_glance(float x, float y, float secs)
{
    s.glance_x = x, s.glance_y = y, s.glance_left = secs;
    if (secs > 0) stir(0.5f);
}

void bib_pet_rebase(int64_t now)
{
    s.pet.last = now;
}

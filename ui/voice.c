#include "voice.h"
#include <math.h>
#include <string.h>

#define MAX_SYL 14
#define TWO_PI 6.2831853f

/* One syllable: a pitched source through a "mouth" filter that opens and closes. */
typedef struct {
    float f0, f1;       /* pitch glide, Hz */
    float dur, gap;     /* s */
    float vib_rate, vib_depth;
    float rough;        /* growl: amplitude flutter */
    float bright;       /* mouth cutoff as a multiple of the pitch */
    float open;         /* how much the mouth opens mid-syllable (cutoff x) */
    float noise;        /* breath */
    float amp;
    uint8_t wave;       /* 0 soft (sine + harmonic), 1 buzzy (saw), 2 beep (square) */
} syl_t;

typedef struct { syl_t s[MAX_SYL]; int n; } phrase_t;

static struct {
    int rate;
    float volume;
    phrase_t cur;
    volatile int pending; /* set by voice_say from the UI side, picked up by the audio side */
    int i;                /* current syllable, == cur.n when idle */
    float t, phase, low, band;
    uint32_t rng, noise;
} v = {.rate = 16000, .volume = 0.8f, .pending = -1};

static uint32_t next(uint32_t *s) { *s ^= *s << 13, *s ^= *s >> 17, *s ^= *s << 5; return *s; }
static float rnd(float a, float b) { return a + (b - a) * (next(&v.rng) % 10000) / 10000.0f; }
static float semi(float n) { return powf(2, n / 12); }

static void add(phrase_t *p, syl_t s)
{
    if (p->n < MAX_SYL) {
        if (!s.amp) s.amp = 1;
        if (!s.bright) s.bright = 4;
        if (!s.open) s.open = 1.6f;
        p->s[p->n++] = s;
    }
}

/* «Биб», the alarms' first tune: the timer's rising tune in his own voice, sung twice */
static void tune_bib(phrase_t *p)
{
    static const float n[] = {0, 4, 7, 12};
    for (int r = 0; r < 2; r++)
        for (int i = 0; i < 4; i++)
            add(p, (syl_t){.f0 = 660 * semi(n[i]), .f1 = 660 * semi(n[i] + .5f), .dur = .12f, .gap = i == 3 ? .25f : .03f, .vib_rate = 7, .vib_depth = .015f});
}

/* ---------- the other tunes: real alarm sounds, not his voice ----------
   Bells and the marimba are struck resonators (a two-pole filter rings like a decaying sine; a strike is an impulse
   into it), the beepers plain band-limited tones. One round each; the alarm says it again while it rings. */
#define RES 8
typedef struct { float a1, a2, y1, y2; } res_t;
static struct {
    int tune;   /* < 0: none */
    float t;    /* in the round */
    float next; /* the next strike */
    float len;  /* the round, its silence included */
    float ph, click;
    int step;
    res_t r[RES];
} al = {.tune = -1};

static void strike(res_t *r, float f, float t60, float amp, bool fresh)
{
    float w = TWO_PI * f / v.rate, d = expf(-6.9f / (t60 * v.rate));
    r->a1 = 2 * d * cosf(w), r->a2 = -d * d;
    if (fresh) r->y1 = r->y2 = 0;
    r->y1 += amp * sinf(w);
}

/* a bell of three partials on resonators k..k+2: {Hz, T60 s, amplitude} */
static void bell(int k, const float (*p)[3])
{
    for (int i = 0; i < 3; i++) strike(&al.r[k + i], p[i][0], p[i][1], p[i][2], false);
    al.click = .12f;
}

static void al_event(void)
{
    static const float clock_a[3][3] = {{1880, .45f, .5f}, {4520, .2f, .3f}, {6250, .1f, .15f}};
    static const float clock_b[3][3] = {{2120, .45f, .5f}, {5050, .2f, .3f}, {6900, .08f, .12f}};
    static const float phone_a[3][3] = {{1150, .6f, .5f}, {2990, .25f, .3f}, {4700, .12f, .15f}};
    static const float phone_b[3][3] = {{1380, .6f, .5f}, {3590, .25f, .3f}, {5650, .12f, .15f}};
    static const float marimba[] = {0, 7, 12, 14, 16, 14, 12, 7};
    al.next = 1e9f;
    switch (al.tune) {
    case 1: /* «Звонок»: the hammer between two bells, 24 strikes a second for 1.7 s */
        if (al.t < 1.7f) bell(al.step & 1 ? 3 : 0, al.step & 1 ? clock_b : clock_a), al.next = ++al.step / 24.0f;
        break;
    case 3: /* «Телефон»: an old phone's bells, ring... ring */
        if (al.t < .9f || (al.t >= 1.25f && al.t < 2.15f)) bell(al.step & 1 ? 3 : 0, al.step & 1 ? phone_b : phone_a);
        al.step++;
        if (al.t < 2.15f) al.next = al.step / 20.0f;
        break;
    case 4: /* «Маримба»: eight notes up and back */
        if (al.step < 8) {
            float f = 587.3f * semi(marimba[al.step]);
            res_t *r = &al.r[(al.step % 4) * 2];
            strike(r, f, .8f, .6f, true), strike(r + 1, 3.93f * f, .15f, .25f, true);
            al.next = ++al.step * .17f;
        }
        break;
    }
}

static void al_start(int t)
{
    static const float len[VOICE_TUNES] = {0, 2.5f, 1.8f, 3.6f, 2.2f, 2.3f};
    memset(&al, 0, sizeof al);
    al.tune = t, al.len = len[t];
    al_event();
}

/* a tone's on/off with soft 3 ms edges: on for `on` s out of every `every` s, n times */
static float gate(float t, float on, float every, int n)
{
    int i = (int)(t / every);
    float x = t - i * every;
    return i >= n || x >= on ? 0 : fminf(1, fminf(x, on - x) / .003f);
}

static float al_sample(void)
{
    while (al.t >= al.next) al_event();
    float y = 0;
    for (int i = 0; i < RES; i++) {
        res_t *r = &al.r[i];
        float o = r->a1 * r->y1 + r->a2 * r->y2;
        r->y2 = r->y1, r->y1 = o, y += o;
    }
    if (al.click > .001f) y += al.click * ((int32_t)next(&v.noise) / 2147483648.0f), al.click *= .9f;
    float g = 0, f = 0;
    if (al.tune == 2) /* «Пик-пик»: a digital clock, two runs of four beeps */
        f = 2600, g = al.t < .62f ? gate(al.t, .07f, .13f, 4) : gate(al.t - .62f, .07f, .13f, 4);
    else if (al.tune == 5) /* «Тревога»: high, low, four times */
        f = (int)(al.t / .22f) & 1 ? 960 : 1320, g = gate(al.t, .215f, .22f, 8);
    if (g > 0) {
        al.ph += f / v.rate, al.ph -= floorf(al.ph);
        float a = TWO_PI * al.ph;
        y += .7f * g * (al.tune == 2 ? sinf(a) + .25f * sinf(3 * a) : sinf(a) + sinf(3 * a) / 3 + sinf(5 * a) / 5);
    }
    al.t += 1.0f / v.rate;
    if (al.t >= al.len) al.tune = -1;
    return y;
}

/* every call makes a slightly different phrase, so he never sounds like a recording */
static void compose(phrase_t *p, int sound)
{
    memset(p, 0, sizeof *p);
    if (sound >= VOICE_COUNT + VOICE_TUNES) return; /* voice_stop(): silence */
    if (sound >= VOICE_COUNT) { if (sound == VOICE_COUNT) tune_bib(p); return; } /* the others: al_start() */
    float base = 520 * semi(rnd(-2, 2));
    switch (sound) {
    case VOICE_POKE:
        add(p, (syl_t){.f0 = base * 1.4f, .f1 = base * 2.1f, .dur = .09f, .bright = 5});
        break;
    case VOICE_HAPPY:
        for (int i = 0, n = 2 + (int)rnd(0, 2); i < n; i++)
            add(p, (syl_t){.f0 = base * semi(i * 3), .f1 = base * semi(i * 3 + 5), .dur = rnd(.08f, .12f), .gap = .04f, .vib_rate = 9, .vib_depth = .02f});
        break;
    case VOICE_SAD:
        add(p, (syl_t){.f0 = base * .8f, .f1 = base * .55f, .dur = .45f, .gap = .08f, .vib_rate = 5, .vib_depth = .03f, .bright = 2.5f, .open = 1.2f});
        add(p, (syl_t){.f0 = base * .62f, .f1 = base * .42f, .dur = .5f, .vib_rate = 5, .vib_depth = .04f, .bright = 2.2f, .open = 1.1f, .noise = .05f});
        break;
    case VOICE_GROWL:
        for (int i = 0, n = 1 + (int)rnd(0, 2); i < n; i++)
            add(p, (syl_t){.f0 = base * .38f, .f1 = base * .3f, .dur = rnd(.2f, .3f), .gap = .05f, .rough = .9f, .bright = 6, .open = 1.4f, .wave = 1, .amp = .9f});
        break;
    case VOICE_OH:
        add(p, (syl_t){.f0 = base * .9f, .f1 = base * 1.9f, .dur = .16f, .gap = .03f, .open = 2.4f});
        add(p, (syl_t){.f0 = base * 1.7f, .f1 = base * 2.3f, .dur = .1f});
        break;
    case VOICE_LOVE:
        add(p, (syl_t){.f0 = base * 1.6f, .f1 = base * 1.1f, .dur = .7f, .vib_rate = 11, .vib_depth = .06f, .bright = 3.5f, .open = 1.8f});
        break;
    case VOICE_PURR:
        add(p, (syl_t){.f0 = 95, .f1 = 90, .dur = .9f, .rough = 1, .bright = 5, .open = 1.2f, .wave = 1, .noise = .1f, .amp = .55f});
        break;
    case VOICE_NOM:
        for (int i = 0; i < 3; i++)
            add(p, (syl_t){.f0 = base * .55f, .f1 = base * .5f, .dur = .08f, .gap = .07f, .bright = 1.8f, .open = 1.1f, .amp = .8f});
        add(p, (syl_t){.f0 = base, .f1 = base * 1.5f, .dur = .12f});
        break;
    case VOICE_HIC:
        add(p, (syl_t){.f0 = base * 1.2f, .f1 = base * 2.4f, .dur = .07f, .bright = 6, .open = 2, .noise = .3f, .amp = .8f});
        break;
    case VOICE_POP: /* not a voice: a short rising plip with a splash in it */
        add(p, (syl_t){.f0 = 700, .f1 = 1700, .dur = .045f, .bright = 3, .open = 1.5f, .noise = .25f, .amp = .9f});
        break;
    case VOICE_BURP:
        add(p, (syl_t){.f0 = 130, .f1 = 85, .dur = .38f, .rough = 1, .bright = 7, .open = 1.5f, .wave = 1, .noise = .15f});
        break;
    case VOICE_YAWN:
        add(p, (syl_t){.f0 = base * .6f, .f1 = base * .95f, .dur = .45f, .bright = 2, .open = 2.5f, .noise = .12f, .amp = .7f});
        add(p, (syl_t){.f0 = base * .9f, .f1 = base * .45f, .dur = .6f, .bright = 2, .open = 1.4f, .noise = .1f, .amp = .6f});
        break;
    case VOICE_DIZZY:
        add(p, (syl_t){.f0 = base * 1.3f, .f1 = base * .6f, .dur = .8f, .vib_rate = 6, .vib_depth = .14f, .open = 1.4f});
        break;
    case VOICE_DERP:
        add(p, (syl_t){.f0 = base * .7f, .f1 = base * .5f, .dur = .25f, .vib_rate = 14, .vib_depth = .08f, .bright = 2.5f, .wave = 1});
        add(p, (syl_t){.f0 = base * .5f, .f1 = base * .75f, .dur = .2f, .vib_rate = 14, .vib_depth = .08f, .bright = 2.5f, .wave = 1});
        break;
    case VOICE_HM:
        add(p, (syl_t){.f0 = base * .7f, .f1 = base * 1.05f, .dur = .28f, .bright = 1.8f, .open = 1.6f});
        break;
    case VOICE_CENSOR: /* angry garble, then the bleep */
        for (int i = 0; i < 5; i++)
            add(p, (syl_t){.f0 = base * rnd(.4f, .8f), .f1 = base * rnd(.4f, .8f), .dur = rnd(.05f, .09f), .gap = .015f, .rough = .6f, .wave = 1, .bright = 6});
        add(p, (syl_t){.f0 = 1000, .f1 = 1000, .dur = .35f, .bright = 3, .open = 1, .wave = 2, .amp = .45f});
        break;
    case VOICE_ALARM: { /* a little rising tune, sung twice */
        static const float notes[] = {0, 4, 7, 12};
        for (int r = 0; r < 2; r++)
            for (int i = 0; i < 4; i++)
                add(p, (syl_t){.f0 = 660 * semi(notes[i]), .f1 = 660 * semi(notes[i] + .5f), .dur = .12f, .gap = i == 3 ? .25f : .03f, .vib_rate = 7, .vib_depth = .015f});
        break;
    }
    case VOICE_TICK: /* not Bib: a short dry click, like a picker wheel's detent */
        add(p, (syl_t){.f0 = 2600, .f1 = 1800, .dur = .014f, .bright = 2, .open = 1, .noise = .6f, .wave = 2, .amp = .5f});
        break;
    case VOICE_FIND: { /* three soft rising notes, then a breath; the same every time */
        static const float notes[] = {0, 4, 7};
        for (int i = 0; i < 3; i++)
            add(p, (syl_t){.f0 = 784 * semi(notes[i]), .f1 = 784 * semi(notes[i]), .dur = i == 2 ? .45f : .22f, .gap = i == 2 ? .55f : .05f,
                           .bright = 3, .open = 1.2f});
        break;
    }
    case VOICE_HMPH:
        add(p, (syl_t){.f0 = base * .5f, .f1 = base * .35f, .dur = .22f, .rough = .5f, .bright = 3, .open = 1.2f, .noise = .25f, .wave = 1});
        break;
    }
}

void voice_init(int rate) { v.rate = rate; v.i = v.cur.n = 0; v.rng = 0x1234567u; v.noise = 99; }
static void (*on_say)(void);
void voice_on_say(void (*cb)(void)) { on_say = cb; }
void voice_say(int sound)
{
    if (sound < 0 || sound >= VOICE_COUNT) return;
    v.pending = sound;
    if (on_say) on_say();
}
void voice_set_volume(float vol) { v.volume = vol < 0 ? 0 : vol > 1 ? 1 : vol; }
float voice_volume(void) { return v.volume; }
static bool muted;
void voice_mute(bool m) { muted = m; }
static bool shout;
static int shouted; /* samples rendered since he began to call */
#define SHOUT_FROM 0.04f /* softer than his usual sounds, even with the speaker turned up for the call */
#define SHOUT_TO 3.0f
void voice_shout(bool on)
{
    if (on && !shout) shouted = 0;
    shout = on;
    if (on && on_say) on_say();
}
bool voice_shouting(void) { return shout; }
static float alarm_g = -1;
static bool (*stream)(int16_t *);
void voice_stream(bool (*next)(int16_t *))
{
    stream = next;
    if (next && on_say) on_say();
}
bool voice_streaming(void) { return stream != NULL; }
void voice_tune(int t)
{
    v.pending = VOICE_COUNT + (t < 0 || t >= VOICE_TUNES ? 0 : t);
    if (on_say) on_say();
}
void voice_stop(void) { v.pending = VOICE_COUNT + VOICE_TUNES; }
void voice_alarm(float gain) { alarm_g = gain < 0 ? -1 : gain > 3 ? 3 : gain; }
bool voice_loud(void) { return shout || alarm_g >= 0 || stream; }
bool voice_busy(void) { return v.pending >= 0 || v.i < v.cur.n || al.tune >= 0 || stream; }

const char *voice_name(int sound)
{
    static const char *const names[VOICE_COUNT] = {"poke", "happy", "sad", "growl", "oh", "love", "purr", "nom",
                                                   "burp", "yawn", "dizzy", "derp", "hm", "censor", "alarm", "hmph", "tick", "find", "hic", "pop"};
    return sound >= 0 && sound < VOICE_COUNT ? names[sound] : "";
}

bool voice_render(int16_t *out, int n)
{
    int sound = v.pending;
    if (sound >= 0) {
        v.pending = -1, compose(&v.cur, sound), v.i = 0, v.t = 0, al.tune = -1;
        if (sound > VOICE_COUNT && sound < VOICE_COUNT + VOICE_TUNES) al_start(sound - VOICE_COUNT);
    }
    bool loud = false;
    const float dt = 1.0f / v.rate;
    float up = 0; /* the shout's gain: rising evenly to the ear (by the same factor each second) */
    if (shout) {
        up = SHOUT_FROM * powf(SHOUT_TO / SHOUT_FROM, fminf(1, shouted / (float)(VOICE_SHOUT_S * v.rate)));
        if (shouted < VOICE_SHOUT_S * v.rate) shouted += n;
    }
    for (int k = 0; k < n; k++) {
        float y = 0;
        if (v.i < v.cur.n) {
            const syl_t *s = &v.cur.s[v.i];
            if (v.t < s->dur) {
                float x = v.t / s->dur;
                float f = s->f0 * powf(s->f1 / s->f0, x) * (1 + s->vib_depth * sinf(TWO_PI * s->vib_rate * v.t));
                v.phase += f * dt;
                v.phase -= floorf(v.phase);
                float src = s->wave == 1 ? 2 * v.phase - 1
                          : s->wave == 2 ? (v.phase < 0.5f ? 0.7f : -0.7f)
                                         : sinf(TWO_PI * v.phase) + 0.3f * sinf(2 * TWO_PI * v.phase);
                src += s->noise * ((int32_t)next(&v.noise) / 2147483648.0f);
                /* the mouth: a resonant low-pass whose cutoff opens mid-syllable (Chamberlin SVF) */
                float fc = fminf(f * s->bright * (1 + (s->open - 1) * sinf(3.14159f * x)), v.rate * 0.16f);
                float g = 2 * sinf(3.14159f * fc / v.rate);
                v.low += g * v.band;
                v.band += g * (src - v.low - 0.9f * v.band);
                float env = fminf(v.t / 0.008f, 1) * (x > 0.7f ? (1 - x) / 0.3f : 1);
                if (s->rough > 0) env *= 1 - s->rough * 0.45f * (1 + sinf(TWO_PI * 38 * v.t));
                y = v.low * env * s->amp;
            } else if (v.t >= s->dur + s->gap) {
                v.i++, v.t = 0;
            }
            v.t += dt;
        }
        if (al.tune >= 0) y += al_sample();
        y *= shout ? up : alarm_g >= 0 ? alarm_g : muted ? 0 : v.volume * 0.6f;
        y = y / (1 + fabsf(y)); /* soft clip */
        int32_t o = (int32_t)(y * 32000);
        bool (*next)(int16_t *) = stream;
        if (next) { /* speech from outside: at his volume, past the soft clip; a call or an alarm ends it */
            int16_t w;
            if (shout || alarm_g >= 0 || !next(&w)) stream = NULL;
            else o += (int32_t)(w * v.volume), loud |= w > 320 || w < -320;
        }
        out[k] = (int16_t)(o > 32767 ? 32767 : o < -32768 ? -32768 : o);
        if (fabsf(y) > 0.01f) loud = true;
    }
    return loud;
}

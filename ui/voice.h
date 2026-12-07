/* Bib's voice: babbling chirps synthesized on the fly, no samples. Pure C.
   The UI calls voice_say(); the audio side pulls PCM with voice_render() from its own task/callback. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    VOICE_POKE,    /* "eep!" */
    VOICE_HAPPY,   /* rising chirps */
    VOICE_SAD,     /* slow falling "uuu" */
    VOICE_GROWL,   /* annoyed / angry */
    VOICE_OH,      /* surprised "oh!?" */
    VOICE_LOVE,    /* warbly trill */
    VOICE_PURR,    /* while petted */
    VOICE_NOM,     /* eating */
    VOICE_BURP,    /* too full */
    VOICE_YAWN,    /* going to sleep */
    VOICE_DIZZY,   /* wobbly glide */
    VOICE_DERP,    /* shaken silly */
    VOICE_HM,      /* curious */
    VOICE_CENSOR,  /* swearing: garble and a beep */
    VOICE_ALARM,   /* the timer's little song */
    VOICE_HMPH,    /* doesn't like you */
    VOICE_TICK,    /* a detent click: the menu wheel passing a row */
    VOICE_FIND,    /* a soft chime, over and over while he calls to be found */
    VOICE_HIC,     /* a hiccup: a short squeak with a catch of breath */
    VOICE_POP,     /* a bubble bursts: a quick wet plip */
    VOICE_COUNT
};

void voice_init(int sample_rate);
void voice_say(int sound);       /* replaces whatever is playing */
void voice_set_volume(float v);  /* 0 = mute .. 1 */
float voice_volume(void);
void voice_mute(bool m);        /* night: silent, the volume kept as it is */
void voice_shout(bool on);      /* to be found, whatever the volume or the night: quiet at first, as loud as the
                                   speaker goes after VOICE_SHOUT_S of it */
#define VOICE_SHOUT_S 15
bool voice_shouting(void);
/* Alarms (alarm.c): a tune sung once (the alarm says it again while it rings), and the alarm's own loudness, over the
   night, the mute and Bib's volume: 1 is his usual at full volume, up to 3 (soft-clipped); < 0 lets it go */
#define VOICE_TUNES 6
void voice_tune(int tune);
void voice_stop(void); /* whatever is playing stops now */
void voice_alarm(float gain);
bool voice_loud(void); /* shouting or an alarm: the board turns its speaker up */
bool voice_busy(void);
/* Speech from outside (ask.c: an answer read aloud), 16 kHz: next() gives a sample, false when it is over. At Bib's volume,
   even at night: it was asked for. NULL stops it. */
void voice_stream(bool (*next)(int16_t *s));
bool voice_streaming(void);
void voice_on_say(void (*cb)(void)); /* called when a sound is asked for (the board wakes its speaker loop) */
/* Fill n mono 16-bit samples (silence when idle); returns true if anything was audible. */
bool voice_render(int16_t *out, int n);
const char *voice_name(int sound);

/* Voice checks: every sound is audible, ends, and sits where it should in pitch. With a path, also writes
   all of them in a row to a WAV to listen to (a second path: the alarms' tunes). Run by sim/check.py. */
#include "voice.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c, msg, ...) do { if (!(c)) { fprintf(stderr, "FAIL: " msg "\n", ##__VA_ARGS__); exit(1); } } while (0)
#define RATE 16000
static int16_t pcm[RATE * 60];

/* renders one sound; returns its length in samples, and its zero-crossing pitch estimate */
static int render(int sound, int16_t *out, float *pitch)
{
    voice_say(sound);
    int n = 0, crossings = 0, voiced = 0;
    while (voice_busy() && n < RATE * 5) {
        voice_render(out + n, 160);
        for (int i = n; i < n + 160; i++) {
            if (abs(out[i]) > 800) voiced++;
            if (i > 0 && (out[i - 1] < 0) != (out[i] < 0) && abs(out[i]) + abs(out[i - 1]) > 400) crossings++;
        }
        n += 160;
    }
    *pitch = voiced ? crossings / 2.0f / (voiced / (float)RATE) : 0;
    return n;
}

int main(int argc, char **argv)
{
    voice_init(RATE);
    float pitch[VOICE_COUNT];
    int total = 0;
    for (int s = 0; s < VOICE_COUNT; s++) {
        int n = render(s, pcm + total, &pitch[s]);
        double e = 0;
        for (int i = 0; i < n; i++) e += (double)pcm[total + i] * pcm[total + i];
        float rms = sqrtf((float)(e / n));
        printf("%-7s %5.2f s  rms %5.0f  pitch ~%4.0f Hz\n", voice_name(s), n / (float)RATE, rms, pitch[s]);
        CHECK(rms > 1000, "%s is too quiet", voice_name(s));
        CHECK(n < RATE * 3, "%s does not end", voice_name(s));
        total += n;
        memset(pcm + total, 0, RATE / 2 * 2); /* half a second between sounds */
        total += RATE / 2;
    }
    CHECK(pitch[VOICE_HAPPY] > pitch[VOICE_SAD] * 1.4f, "happy should sit well above sad");
    CHECK(pitch[VOICE_GROWL] < pitch[VOICE_HAPPY] * 0.7f, "a growl is low");
    /* the alarms' tunes, at a middle volume: each audible, each round ending; two rounds of each to listen to */
    static int16_t tunes[RATE * 60];
    int tn = 0;
    voice_alarm(1.3f);
    for (int t = 0; t < VOICE_TUNES; t++) {
        for (int round = 0; round < 2; round++) {
            voice_tune(t);
            int n = 0;
            while (voice_busy() && n < RATE * 5) voice_render(tunes + tn + n, 160), n += 160;
            double e = 0;
            for (int i = 0; i < n; i++) e += (double)tunes[tn + i] * tunes[tn + i];
            if (!round) printf("tune %d  %5.2f s  rms %5.0f\n", t, n / (float)RATE, sqrt(e / n));
            CHECK(sqrt(e / n) > 1500, "tune %d is too quiet", t);
            CHECK(n < RATE * 4, "tune %d does not end", t);
            tn += n;
        }
        memset(tunes + tn, 0, RATE * 2), tn += RATE; /* a second between tunes */
    }
    voice_alarm(-1);
    /* to be found: quiet at first, much louder after a while, even with the volume at 0 */
    voice_set_volume(0);
    voice_shout(true);
    double early = 0, late = 0;
    for (int i = 0, said = 0; i < (VOICE_SHOUT_S + 5) * 10; i++) { /* tenths of a second */
        static int16_t part[RATE / 10];
        if (!voice_busy()) voice_say(VOICE_FIND), said++;
        voice_render(part, RATE / 10);
        for (int k = 0; k < RATE / 10; k++) {
            if (i < 20) early += (double)part[k] * part[k];
            if (i >= (VOICE_SHOUT_S + 3) * 10) late += (double)part[k] * part[k];
        }
    }
    voice_shout(false);
    early = sqrt(early / (2 * RATE)), late = sqrt(late / (2 * RATE));
    printf("find: first 2 s rms %.0f, after %d s %.0f\n", early, VOICE_SHOUT_S, late);
    CHECK(early > 500 && late > early * 3, "calling to be found should start soft and grow");
    while (voice_busy()) { static int16_t rest[1600]; voice_render(rest, 1600); }
    int16_t quiet[1600];
    voice_say(VOICE_HAPPY);
    bool any = false;
    for (int i = 0; i < 20; i++) any |= voice_render(quiet, 1600);
    CHECK(!any, "mute is silent");

    for (int a = 1; a < argc && a < 3; a++) { /* 16-bit mono WAVs: Bib's sounds, then the alarms' tunes */
        if (a == 2) memcpy(pcm, tunes, (size_t)tn * 2), total = tn;
        FILE *f = fopen(argv[a], "wb");
        uint32_t data = (uint32_t)total * 2, riff = 36 + data, fmt = 16, rate = RATE, bps = RATE * 2;
        uint16_t pcmfmt = 1, ch = 1, align = 2, bits = 16;
        fwrite("RIFF", 1, 4, f), fwrite(&riff, 4, 1, f), fwrite("WAVEfmt ", 1, 8, f), fwrite(&fmt, 4, 1, f);
        fwrite(&pcmfmt, 2, 1, f), fwrite(&ch, 2, 1, f), fwrite(&rate, 4, 1, f), fwrite(&bps, 4, 1, f);
        fwrite(&align, 2, 1, f), fwrite(&bits, 2, 1, f), fwrite("data", 1, 4, f), fwrite(&data, 4, 1, f);
        fwrite(pcm, 2, (size_t)total, f);
        fclose(f);
    }
    puts("voice_test ok");
    return 0;
}

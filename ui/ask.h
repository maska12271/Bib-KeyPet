/* «Спросить»: hold a finger on the screen and speak; Bib records (the microphone at 16 kHz), squeezes it to 4-bit
   IMA ADPCM and hands it to the host, which sends it to the phone. The phone turns it into text, asks an AI, and sends
   both back. Portable: the host does the sending (firmware: debug.c, "@V" lines). */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

#define ASK_RATE 16000
#define ASK_MAX_S 8

/* the host: send this recording (IMA ADPCM, 4 bits a sample, low nibble first); false: nobody to send it to */
void ask_on_send(bool (*send)(const uint8_t *adpcm, int bytes, int samples));
/* A line from the phone, without its "ask " (they count only while Bib waits):
     "think"          an answer will follow the question (an app without one never says it: the question is all)
     "heard <text>"   what it understood
     "part <text>"    the answer, in pieces that fit a line; "done" after the last
     "error <why>"    it could not
   and, once the answer is there and was tapped (read aloud):
     "say <bytes>"    its sound follows (the phone's voice, IMA ADPCM at ASK_RATE), in packets for ask_say_data
     "nosay <why>"    there is none */
void ask_line(const char *line);
/* the host: ask the phone for the answer's sound (start), or tell it to stop sending */
void ask_on_say(void (*say)(bool start));
/* A packet of the sound, [offset, 4 bytes LE][bytes], from any task. After a gap: the offset to send from again, else -1. */
int ask_say_data(const uint8_t *packet, int n);

void ask_open(lv_obj_t *scr);
void ask_close(void);
bool ask_button(int id);
bool ask_held(void); /* recording, waiting or still typing the answer: the screen stays on */
const char *ask_report(void); /* "<state>:<samples>:<text> reply=<bytes>@<scrolled> … say=<off|asked|on|failed>" for the checks */

/* IMA ADPCM, exposed for the tests: n samples in, n / 2 bytes out (n even) */
void ask_adpcm(const int16_t *in, int n, uint8_t *out);

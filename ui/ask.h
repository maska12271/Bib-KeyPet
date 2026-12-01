/* «Спросить»: hold a finger on the screen and speak; Pip records (the microphone at 16 kHz), squeezes it to 4-bit
   IMA ADPCM and hands it to the host, which sends it to the phone. The phone turns it into text (and later asks an
   AI) and sends the text back. Portable: the host does the sending (firmware: debug.c, "@V" lines). */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

#define ASK_RATE 16000
#define ASK_MAX_S 8

/* the host: send this recording (IMA ADPCM, 4 bits a sample, low nibble first); false: nobody to send it to */
void ask_on_send(bool (*send)(const uint8_t *adpcm, int bytes, int samples));
void ask_heard(const char *text); /* the phone: what it understood */
void ask_error(const char *why);  /* the phone: it could not */

void ask_open(lv_obj_t *scr);
void ask_close(void);
bool ask_button(int id);
const char *ask_report(void); /* "<state>:<samples>:<text>" for the checks */

/* IMA ADPCM, exposed for the tests: n samples in, n / 2 bytes out (n even) */
void ask_adpcm(const int16_t *in, int n, uint8_t *out);

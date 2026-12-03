/* A pretend iPhone for the simulators: it feeds phone.h like the BLE link will, and answers the keychain's commands. */
#pragma once

void fake_phone_init(void);
/* kind: 'L' link (0 off, 1 pairing, 2 an iPhone, 3 the Android app), 'N' the next sample notification, 'C' call (1 rings, 0 hangs up),
   'M' music (1 plays the sample album, 0 stops), 'H' (1) the Android phone has not switched Bib's keys on */
void fake_phone(char kind, int arg);
const char *fake_phone_last(void);
const char *fake_music_report(void); /* "music=<playing>:<s>:<shuffle>:<repeat>" as the fake phone has it */ /* the last command the keychain sent, "" if none */
int fake_phone_shots(void);        /* photos taken with the shutter */
void fake_host(int arg);              /* the fake computer: 0 gone, 1 asks to pair, 2 paired and back */
const char *fake_host_report(void); /* "host=on clicks=.. mx=.. my=..": what the remote sent it */

/* A pretend second Bib ("Biba"), heard only when Bib listens (friend_listen), as the radio would. kind:
   'b' it is here at this signal (dBm, e.g. "-55"; "" gone), 'e' it sends a feeling (1..8), 'i' someone strokes it (0/1),
   'j' its mood (a name), 'c' it looks for a Bib to be introduced to, 'z' the two were introduced before */
void fake_friend(char kind, const char *arg); /* 'y' <0|1|2>: the phones' relay (none, up, it is on it too) */
void fake_friend_tick(float dt);
const char *fake_friend_report(void);
void fake_voice_init(void);           /* «Спросить»: the phone takes the recording and answers a second later */
void fake_voice_phone(int mode);      /* 0 no phone app to send it to; 1.. how it answers (main.c, v) */
const char *fake_voice_report(void);  /* "vsent=<bytes>/<samples>" of the last one sent */ /* "peer=<the feeling it got, 0 none>" */

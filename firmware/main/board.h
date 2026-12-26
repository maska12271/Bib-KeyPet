/* What the board glue in main.c shares with ble.c. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

void ui_lock(void);   /* LVGL is not thread-safe: every touch of the UI from another task goes inside */
void ui_unlock(void);
void tz_set(int min); /* sets tz_min and keeps it (NVS "tz"): the clock survives a restart, its zone with it */
extern int tz_min;    /* local time zone, minutes east of UTC; the iPhone sets it */

void ble_start(void); /* the iPhone link: ANCS notifications and calls, AMS music, CTS time */
void ble_quiet(bool quiet); /* every link down and no advertising (saving energy while asleep); false: back on air */
const char *ble_name(void);          /* what phones and computers list it as ("Bib" unless renamed) */
void ble_set_name(const char *name); /* renamed from the panel: kept in NVS, on the air at once; "" = back to "Bib" */
void batlog_dump(void (*out)(const char *)); /* the battery log as "@B seq uptime_s mV % flags lit% asleep% wakeups/s" rows, then "@B end" */
/* saving energy while dark, each part switchable for measuring (debug "pwr <bits>", not kept across a restart) */
enum { PWR_WAKES = 1, /* the sensors, microphone, speaker and LVGL loops wake less often while dark */
       PWR_RADIO = 2, /* advertising slows while dark */
       PWR_BATCH = 4, /* dark: the accelerometer fills its own FIFO, read 4 times a second; the bottom key wakes by
                         interrupt; the speaker and microphone loops wait to be called */
       PWR_CALM = 8,  /* lit on a plain page (shell_calm) and left alone: the chip slows down and light-sleeps between
                         wakeups as in the dark, the accelerometer's FIFO read 20 times a second; a touch, a button or
                         steady drawing brings it back to full speed */
       PWR_PANEL = 16, /* dark: the panel's controller sleeps, and its task waits to be called */
       PWR_TOUCH = 32 /* dark and locked in a pocket, or face down: the touch chip sleeps */ };
void pmu_report(char *out, int size); /* debug "pmu": the power chip's rails, "@U ..." */
void power_bits_set(int bits);
int power_bits(void);
void ble_dark(bool dark); /* dark or on a plain page (true), or back: with PWR_RADIO the advertising slows down */
void ble_links(char *out, int size); /* debug "links": the connections and their intervals, as "@L ..." */
int ble_try_pace(int conn, int min, int max, int latency, int timeout); /* debug "pace": 0 or why the radio said no */
int ble_host_mode(int m); /* debug "hostpace <m>": how the computer's link is paced while dark (ble.c); -1 just asks */
void loop_report(char *out, int size); /* "@W ..." how often each loop woke since the last call, a second */
int qmi_debug(const char *what, int reg, int val, char *out, int size); /* "qmi r|w|fifo": the accelerometer's registers */
void sleep_report(char *out, int size); /* "@Z ..." why light sleeps ended and how long they lasted, then starts again */
void batlog_clear(void);

void debug_start(void);
void settings_save(void);       /* power, features, brightness, privacy, Bluetooth into NVS */
void settings_bright(int pct);  /* the panel's full brightness, 10..100 */
int settings_brightness(void);
void debug_line(char *line);              /* a command line from the BLE debug link (queued for the debug task) */
bool ble_debug_on(void);
void ble_update_pace(bool fast); /* an update starts (true) or failed (false): the link that sends it at full speed */
void ble_app_tick(void); /* once a second: the app's link slower yet while the screen is off */
void ble_relaxed(void); /* the app's link: fewer, further apart packets (not for the iPhone's or a computer's) */
int ble_debug_mtu(void); /* the debug link's ATT MTU: an update packet is at most this - 3 */
void ble_app_phone(bool on);
int ble_input_ready(void);  /* the phone listens to Bib's keys (the camera's shutter): 1 yes, 0 not yet, -1 not asked */
void ble_input_report(void); /* "@A input <n>" to the app */
bool ble_app_here(void);      /* the Bib app (Android) is on the debug link */   /* the Bib app (Android) on the debug link is the phone: notifications, the actions back */
void weather_load(void);        /* the last forecast from NVS */
/* updates over Bluetooth (ota.c) */
void ota_command(const char *args); /* "begin <size> <sha256>", "abort", "info" */
void ota_data(const uint8_t *d, int n); /* from the update characteristic: [offset LE32][bytes] */
void ota_disconnected(void);
bool ota_active(void);
/* the gallery's photos (photos.c) */
void photos_load(void);
void photos_command(const char *args); /* "list", "put <id> <bytes> <crc>", "del <id>", "abort" */
void photos_data(const uint8_t *d, int n);
void photos_disconnected(void);
bool photos_active(void);
void debug_put(const char *s); /* a line out on the debug link: USB, and Bluetooth when the page or the app is there */
void ble_debug_send(const char *s, int n); /* to the BLE debug page */
 /* the USB debug link: status out, commands in (tools/bibdebug.py) */

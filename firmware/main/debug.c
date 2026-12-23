/* The debug link over USB: a status line a second and the day's history out, text commands in.
   tools/bibdebug.py talks to it. Lines out start with '@' so they stand out of the log:
     @S {json}          now: mood, why, needs, valence, features, the worst frame of the last 5 s (fw)...
     @H t mood f e fu l w day v asleep why   one history row (a minute each, the last 24 h; kept in flash)
     @N a,b,c           mood names, in order
     @K name value min max   one knob of the mood tree (pet_knobs[]), a line each, then
     @T {json}          the urges [need, line, mood, other face]
   why = [kind, which, value]: the branch of the tree that picked the mood (ui/pet.h pet_mood_why).
   Commands in: mood <i> | auto | react <i> <s> | need <0-4> <v> | day <v> | annoy <v> | urge <i> <line>
                pool <great> <good> <meh> | set <knob> <v> | feat <f> <0|1> | hic | dream | friend [send n|meet|forget] | eco <0|1> | bat [clear] | demo <s> [i ...] | hist | names | tune
                open <app> | home | btn <0|1> | meet | pet | feed | play | sleep | wake | rare [mood] | game <0 won|1 lost|2 record> */
#include "board.h"
#include "esp_pm.h"
#include "driver/usb_serial_jtag.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mic.h"
#include "pet.h"
#include "bib.h"
#include "phone.h"
#include "shell.h"
#include "day.h"
#include "weather.h"
#include "todo.h"
#include "qr.h"
#include "cal.h"
#include "friend.h"
#include "games.h"
#include "ask.h"
#include "alarm.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include "tinycrypt/ecc_dh.h"
#include "esp_log.h"
#include "nvs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#define HIST_N (24 * 60)
typedef struct { int32_t t; uint8_t mood, need[5], why; int8_t day, v; uint8_t asleep, tag[2]; } hist_t; /* 16 bytes */
#define HIST_TAG(h) ((h).tag[0] == 'P' && (h).tag[1] == 'h') /* ours: the partition may hold another firmware's bytes */
_Static_assert(sizeof(hist_t) == 16, "a flash slot");
static hist_t *hist;
static int hist_n, hist_at;

/* In flash: a ring of 16-byte slots at the start of the "storage" partition, a 4 KB sector erased as the ring
   enters it (once every ~4 h: no wear to speak of). After a restart the newest 24 h come back in order. */
#define RING_SECTORS 6
#define RING_SLOTS (RING_SECTORS * 4096 / 16)
static const esp_partition_t *ring;
static int ring_next;

static void hist_load(void)
{
    if (!(ring = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage"))) return;
    hist_t *all = heap_caps_malloc(RING_SLOTS * sizeof *all, MALLOC_CAP_SPIRAM);
    if (!all || esp_partition_read(ring, 0, all, RING_SLOTS * sizeof *all) != ESP_OK) { free(all); return; }
    int newest = -1;
    for (int i = 0; i < RING_SLOTS; i++)
        if (HIST_TAG(all[i]) && all[i].t > 1735689600 && (newest < 0 || all[i].t > all[newest].t)) newest = i;
    ring_next = newest < 0 ? 0 : (newest + 1) % RING_SLOTS;
    /* the slots before the newest, oldest first, as long as time runs forward */
    int n = 0, start = newest;
    while (newest >= 0 && n + 1 < HIST_N) {
        int prev = (start - 1 + RING_SLOTS) % RING_SLOTS;
        if (n + 1 >= RING_SLOTS || !HIST_TAG(all[prev]) || all[prev].t <= 1735689600 || all[prev].t >= all[start].t) break;
        start = prev, n++;
    }
    if (newest >= 0 && (hist = heap_caps_calloc(HIST_N, sizeof *hist, MALLOC_CAP_SPIRAM)))
        for (int k = 0; k <= n; k++) hist[hist_n++] = all[(start + k) % RING_SLOTS], hist_at = hist_n % HIST_N;
    free(all);
}

static void ring_put(const hist_t *h)
{
    if (!ring || h->t <= 1735689600) return; /* no real time yet: nothing worth keeping */
    if (ring_next % 256 == 0) esp_partition_erase_range(ring, (size_t)ring_next * 16, 4096);
    esp_partition_write(ring, (size_t)ring_next * 16, h, sizeof *h);
    ring_next = (ring_next + 1) % RING_SLOTS;
}
static int demo_s, demo_list[BIB_MOOD_COUNT], demo_n, demo_k;
static int64_t demo_next;

static QueueHandle_t ble_lines; /* commands from the BLE link, run here rather than in the BLE host task */

/* The status over Bluetooth: the app and the panel only show the battery, so they get a short line, every half minute
   or when it changes - a full one each second cost both batteries. The developer page asks for all ("status full"). */
static bool ble_full;
static int ble_bat = -2, ble_ch;
static int64_t ble_said;

static void put(const char *s) /* to USB, and to the page over Bluetooth when it is there */
{
    fputs(s, stdout), fflush(stdout);
    if (ble_debug_on()) ble_debug_send(s, (int)strlen(s));
}
void debug_put(const char *s) { put(s); }

void debug_line(char *line)
{
    char l[400];
    snprintf(l, sizeof l, "%s", line);
    if (ble_lines) xQueueSend(ble_lines, l, 0);
}

static void status_short(void)
{
    char s[40];
    bool ch;
    ble_bat = shell_battery_level(&ch), ble_ch = ch;
    snprintf(s, sizeof s, "@S {\"bat\":%d,\"ch\":%d}\n", ble_bat, ble_ch);
    ble_said = esp_timer_get_time();
    ble_debug_send(s, (int)strlen(s));
}

static void status(bool usb, bool ble) /* the whole of it, to whoever wants it */
{
    bib_info_t in;
    bib_get_info(&in);
    pet_t *p = bib_pet();
    pet_why_t w;
    pet_mood_why(p, tz_min, &w);
    bool ch;
    int bat = shell_battery_level(&ch);
    unsigned feat = 0;
    for (int f = 0; f < BIB_F_COUNT; f++) feat |= bib_feature_on(f) << f;
    const char *fw_mood, *fw_react;
    float fw = bib_frame_worst(5, &fw_mood, &fw_react); /* the slowest of Bib's frames lately */
    static char b[820]; /* static: the task's stack had ~0.5 KB to spare with it there */
    snprintf(b, sizeof b,
             "@S {\"m\":\"%s\",\"mi\":%d,\"r\":\"%s\",\"auto\":%d,\"sl\":%d,\"n\":[%.3f,%.3f,%.3f,%.3f,%.3f],\"day\":%.3f,"
             "\"an\":%.2f,\"v\":%.3f,\"h\":%d,\"why\":[%d,%d,%.3f],\"st\":%d,\"bat\":%d,\"ch\":%d,\"db\":%.0f,\"fms\":%.1f,"
             "\"feat\":%u,\"scr\":\"%s\",\"t\":%lld,\"demo\":%d,\"af\":[%d,%d,%lld],\"rare\":[%d,%lld],\"un\":%.2f,\"wk\":%.1f,"
             "\"wake\":%lld,\"pool\":%d,\"hold\":[%d,%lld],\"fw\":[%.0f,\"%s\",\"%s\"],\"nr\":%d}\n",
             in.mood, bib_find_mood(in.mood), in.reaction, in.auto_mood, in.asleep, p->food, p->energy, p->fun, p->love, p->walk,
             p->day_mood, p->annoy, pet_valence(p), in.hour, w.kind, w.which, w.value, in.steps, bat, ch, mic_on() ? mic_db() : -1,
             in.frame_ms, feat, shell_where(), (long long)time(NULL), demo_s,
             p->after_mood, p->after_why, (long long)(p->after_until - p->last), p->rare_mood, (long long)(p->rare_at - p->last),
             p->unseen, p->stride, (long long)(p->woke_at ? p->last - p->woke_at : -1), p->pool, p->hold,
             (long long)(p->hold >= 0 ? p->last - p->hold_since : 0), fw, fw_mood, fw_react, p->near);
    if (usb) fputs(b, stdout), fflush(stdout);
    if (ble) ble_debug_send(b, (int)strlen(b));
}

static void report(void) /* once a second: who is listening, and what they need */
{
    bool usb = usb_serial_jtag_is_connected(), ble = ble_debug_on();
    ble_app_tick();
    if (!ble) ble_full = false, ble_bat = -2;
    static int privacy_told = -1; /* changed on Bib: the app keeps notifications back while they are off */
    if (!ble) privacy_told = -1;
    else if (phone_privacy() != privacy_told) {
        char s[24];
        privacy_told = phone_privacy();
        snprintf(s, sizeof s, "@A privacy %d\n", privacy_told);
        put(s);
    }
    static int night_told = -1; /* night changed on Bib, or by the clock: the app asks for @C again */
    int night_now = apps_night_on() | apps_night_now() << 1 | apps_night_from() << 2 | apps_night_to() << 7 | apps_night_pct() << 12;
    if (!ble) night_told = -1;
    else if (night_now != night_told) {
        if (night_told >= 0) put("@A night\n");
        night_told = night_now;
    }
    if (usb || (ble && ble_full)) status(usb, ble && ble_full);
    if (ble && !ble_full) {
        bool ch;
        int bat = shell_battery_level(&ch);
        if (ble_bat == -2 || bat != ble_bat || ch != ble_ch || esp_timer_get_time() - ble_said > 30000000LL) status_short();
    }
}

static void hist_add(void)
{
    if (!hist && !(hist = heap_caps_calloc(HIST_N, sizeof *hist, MALLOC_CAP_SPIRAM))) return;
    bib_info_t in;
    bib_get_info(&in);
    pet_t *p = bib_pet();
    pet_why_t w;
    pet_mood_why(p, tz_min, &w);
    hist_t *h = &hist[hist_at];
    *h = (hist_t){(int32_t)time(NULL), (uint8_t)bib_find_mood(in.mood), {0}, (uint8_t)(w.kind * 16 + w.which),
                  (int8_t)(p->day_mood * 100), (int8_t)(pet_valence(p) * 100), p->asleep, {'P', 'h'}};
    const float n[5] = {p->food, p->energy, p->fun, p->love, p->walk};
    for (int i = 0; i < 5; i++) h->need[i] = (uint8_t)(n[i] * 255);
    ring_put(h);
    hist_at = (hist_at + 1) % HIST_N;
    if (hist_n < HIST_N) hist_n++;
}

static void hist_dump(void)
{
    char b[96];
    for (int k = 0; k < hist_n; k++) {
        hist_t *h = &hist[(hist_at - hist_n + k + HIST_N) % HIST_N];
        snprintf(b, sizeof b, "@H %ld %d %d %d %d %d %d %d %d %d %d\n", (long)h->t, h->mood, h->need[0], h->need[1], h->need[2],
                 h->need[3], h->need[4], h->day, h->v, h->asleep, h->why);
        put(b);
        if (k % 32 == 31) vTaskDelay(1); /* let the USB drain */
    }
    put("@H end\n");
}

static void names(void)
{
    static char b[1200];
    int n = snprintf(b, sizeof b, "@N ");
    for (int i = 0; i < BIB_MOOD_COUNT && n < (int)sizeof b - 32; i++) n += snprintf(b + n, sizeof b - n, "%s%s", i ? "," : "", bib_mood_name(i));
    snprintf(b + n, sizeof b - n, "\n");
    put(b);
}

static void tune(void)
{
    char b[400];
    for (int i = 0; i < pet_knob_count; i++) {
        const pet_knob_t *k = &pet_knobs[i];
        snprintf(b, sizeof b, "@K %s %.4g %.4g %.4g\n", k->name, *k->v, k->min, k->max);
        put(b);
    }
    int n = snprintf(b, sizeof b, "@T {\"urges\":[");
    for (int i = 0; i < PET_URGES; i++) {
        const pet_urge_t *u = &pet_tune.urges[i];
        n += snprintf(b + n, sizeof b - n, "%s[%d,%.3f,%d,%d]", i ? "," : "", u->need, u->line, u->mood, u->alt);
    }
    snprintf(b + n, sizeof b - n, "]}\n");
    put(b);
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void config(void) /* @C: everything the settings page shows */
{
    static char b[368];
    char other[24]; /* the other Bib's name, "" none: without anything that would break the JSON */
    snprintf(other, sizeof other, "%s", friend_name());
    for (char *c = other; *c; c++)
        if (*c == '"' || *c == '\\' || (unsigned char)*c < ' ') *c = ' ';
    int n = snprintf(b, sizeof b, "@C {\"ver\":\"%s\",\"btname\":\"%s\",\"power\":%d,\"bright\":%d,\"eco\":%d,\"privacy\":%d,\"night\":[%d,%d,%d,%d,%d],\"lang\":\"%s\",\"feat\":[",
                     esp_app_get_description()->version, ble_name(), bib_power_after(), settings_brightness(), bib_eco_on(),
                     phone_privacy(), apps_night_on(), apps_night_from(), apps_night_to(), apps_night_pct(), apps_night_now(), lang_code());
    for (int f = 0; f < BIB_F_COUNT; f++) n += snprintf(b + n, sizeof b - n, "%s%d", f ? "," : "", bib_feature_on(f));
    snprintf(b + n, sizeof b - n, "],\"friend\":\"%s\",\"far\":\"%s\",\"mtu\":%d}\n", other, friend_code(), ble_debug_mtu()); /* mtu: how much a page may write at once over Bluetooth */
    put(b);
}

static char *next_field(char **s) /* the next "|"-separated field of *s, cut in place */
{
    char *f = *s, *e = strchr(f, '|');
    if (e) *e = 0, *s = e + 1;
    else *s = f + strlen(f);
    return f;
}

/* The Bib app (Android): it says hello, sets the clock, and brings the phone's notifications, which Android does not
   offer to accessories the way the iPhone's ANCS does. Done here on Bib goes back as "@A <action> <uid>". */
/* the forecast from the phone is kept: it still shows tomorrow after a restart */
/* what the phone left with us: the forecasts ("wx", "wx1", "wx2") and the list ("todo"), kept across restarts */
static const char *const wx_keys[WEATHER_TOWNS] = {"wx", "wx1", "wx2"};

static void weather_keep(int town, const char *s) /* NULL: forget it */
{
    nvs_handle_t h;
    if (nvs_open("keypet", NVS_READWRITE, &h) != ESP_OK) return;
    if (s ? nvs_set_str(h, wx_keys[town], s) == ESP_OK : nvs_erase_key(h, wx_keys[town]) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

static void list_keep(const char *key, const void *data, size_t size)
{
    nvs_handle_t h;
    if (nvs_open("keypet", NVS_READWRITE, &h) != ESP_OK) return;
    if (size ? nvs_set_blob(h, key, data, size) == ESP_OK : nvs_erase_key(h, key) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}
/* Kept in the "storage" partition, too big for NVS (24 KB, nearly full): «Заметки» (todo.h) at 1 MB in two 128 KB
   slots, «Календарь» (cal.h) at 1.25 MB in two more. The slots are written in turn (a power cut while writing
   leaves the other one); each starts with its head, and the newest whole one counts. Written by the debug task, not
   the UI: erasing the sectors takes a while. */
typedef struct { uint32_t magic, seq, size, sum; } kept_head_t;
typedef struct {
    const char *name;
    uint32_t at, slot, magic;
    void (*restore)(const void *data, size_t size);
    uint8_t *due; /* what the UI left to be written, after room for its head; NULL: nothing */
    size_t due_n;
    uint32_t seq, sum, size;    /* the slot that counts: what is in it */
    int which;
} kept_t;
static void notes_restore(const void *data, size_t size) { todo_restore("notes", data, size); }
static kept_t notes = {"notes", 1024 * 1024, 128 * 1024, 0x4E544942 /* "BITN" */, notes_restore};
static kept_t calk = {"cal", 1280 * 1024, 128 * 1024, 0x4C414342 /* "BCAL" */, cal_restore};
static bool notes_old; /* the lists of before are still in NVS */

static void kept_keep(kept_t *k, const void *data, size_t size) /* the UI task, holding the lock */
{
    if (size > k->slot - sizeof(kept_head_t)) return;
    uint8_t *d = heap_caps_malloc(sizeof(kept_head_t) + size, MALLOC_CAP_SPIRAM);
    if (!d) return;
    memcpy(d + sizeof(kept_head_t), data, size);
    free(k->due);
    k->due = d, k->due_n = size;
}

static bool kept_load(kept_t *k) /* at the start: the newest whole slot to its owner */
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!p) return false;
    kept_head_t h[2];
    int best = -1;
    for (int i = 0; i < 2; i++)
        if (esp_partition_read(p, k->at + i * k->slot, &h[i], sizeof h[i]) == ESP_OK && h[i].magic == k->magic &&
            h[i].size <= k->slot - sizeof h[i] && (best < 0 || h[i].seq > h[best].seq)) {
            uint8_t *d = heap_caps_malloc(h[i].size ? h[i].size : 1, MALLOC_CAP_SPIRAM);
            bool whole = d && esp_partition_read(p, k->at + i * k->slot + sizeof h[i], d, h[i].size) == ESP_OK &&
                         esp_rom_crc32_le(0, d, h[i].size) == h[i].sum;
            free(d);
            if (whole) best = i;
        }
    if (best < 0) return false;
    k->seq = h[best].seq, k->which = best, k->sum = h[best].sum, k->size = h[best].size;
    uint8_t *d = heap_caps_malloc(h[best].size ? h[best].size : 1, MALLOC_CAP_SPIRAM);
    if (d && esp_partition_read(p, k->at + best * k->slot + sizeof h[best], d, h[best].size) == ESP_OK) k->restore(d, h[best].size);
    free(d);
    return true;
}

static bool kept_write(kept_t *k, uint8_t *d, size_t n, bool again) /* d: room for the head, then n bytes */
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!p) return false;
    kept_head_t h = {k->magic, k->seq + 1, (uint32_t)n, esp_rom_crc32_le(0, d + sizeof h, n)};
    if (h.sum == k->sum && h.size == k->size && !again) return false; /* the same again (the phone sends it on every connection) */
    memcpy(d, &h, sizeof h);
    int which = !k->which;
    size_t at = k->at + which * k->slot, len = (sizeof h + n + 4095) & ~(size_t)4095;
    if (esp_partition_erase_range(p, at, len) != ESP_OK || esp_partition_write(p, at, d, sizeof h + n) != ESP_OK) {
        ESP_LOGW(k->name, "not written");
        return false;
    }
    k->seq = h.seq, k->which = which, k->sum = h.sum, k->size = h.size;
    ESP_LOGI(k->name, "%u bytes kept, slot %d", (unsigned)n, which);
    return true;
}

static bool kept_pump(kept_t *k, bool again) /* the debug task: the newest into the other slot; true: written */
{
    if (!k->due) return false;
    ui_lock();
    size_t n = k->due_n;
    uint8_t *d = k->due; /* ours now */
    k->due = NULL;
    ui_unlock();
    bool ok = kept_write(k, d, n, again);
    free(d);
    return ok;
}

static void notes_pump(void)
{
    if (kept_pump(&notes, notes_old) && notes_old) { /* the lists of before are notes now: NVS gets its room back */
        nvs_handle_t nv;
        if (nvs_open("keypet", NVS_READWRITE, &nv) == ESP_OK) nvs_erase_key(nv, "todo"), nvs_erase_key(nv, "todon"), nvs_commit(nv), nvs_close(nv);
        notes_old = false;
    }
    kept_pump(&calk, false);
}

static void cal_keep(const void *data, size_t size) { kept_keep(&calk, data, size); }

static void list_save(const char *key, const void *data, size_t size)
{
    if (!strcmp(key, "notes")) kept_keep(&notes, data, size);
    else list_keep(key, data, size);
}

static bool voice_send(const uint8_t *adpcm, int bytes, int samples);
static void say_ask(bool start) { put(start ? "@A say\n" : "@A say stop\n"); } /* the answer, read aloud */
static void alarm_keep(const void *data, size_t size) { list_keep("alm", data, size); }
static void scores_save(const void *data, size_t size) { list_keep("best", data, size); }
static void alarm_told(void) { put("@A alarm\n"); } /* changed on Bib: the phone asks "alarm list" */
static void alarm_out(const char *line)
{
    char t[112];
    snprintf(t, sizeof t, "%s\n", line);
    put(t);
}
static void friend_keep(const void *data, size_t size) /* who the other Bib is, and what the two share */
{
    static char told[17];
    list_keep("friend", data, size);
    if (strcmp(told, friend_code())) strcpy(told, friend_code()), put("@A friend\n"); /* the phone asks "config" again */
}

/* the keys two Bibs swap when introduced (friend.h): ECDH on P-256 with tinycrypt, the code the Bluetooth stack pairs
   with (it gives it its random numbers), from the UI task */
static uint8_t friend_private[32];

static bool friend_keypair(uint8_t pub[FRIEND_KEY])
{
    int64_t t = esp_timer_get_time();
    bool ok = uECC_make_key(pub, friend_private, uECC_secp256r1()) == 1;
    ESP_LOGI("friend", "key pair %s in %lld ms", ok ? "made" : "failed", (esp_timer_get_time() - t) / 1000);
    return ok;
}

static bool friend_agree(const uint8_t their[FRIEND_KEY], uint8_t secret[FRIEND_SECRET])
{
    uint8_t shared[13 + 32] = "keypet friend", hash[32];
    if (uECC_valid_public_key(their, uECC_secp256r1()) != 0) return false; /* not a point of the curve */
    if (uECC_shared_secret(their, friend_private, shared + 13, uECC_secp256r1()) != 1) return false;
    mbedtls_sha256(shared, sizeof shared, hash, 0);
    memcpy(secret, hash, FRIEND_SECRET);
    return true;
}

static void far_send(const uint8_t *m) /* a far friend: the phone carries our marker (friend.h) */
{
    char t[16 + 2 * FRIEND_MARKER];
    int n = snprintf(t, sizeof t, "@A far ");
    for (int i = 0; i < FRIEND_MARKER; i++) n += snprintf(t + n, sizeof t - n, "%02x", m[i]);
    snprintf(t + n, sizeof t - n, "\n");
    put(t);
}

void weather_load(void)
{
    nvs_handle_t h;
    static char s[400];
    todo_on_save(list_save);
    qr_on_save(list_keep);
    cal_on_save(cal_keep);
    alarm_on_save(alarm_keep);
    scores_on_save(scores_save);
    alarm_on_change(alarm_told);
    friend_on_save(friend_keep);
    friend_on_far(far_send);
    friend_on_crypto(friend_keypair, friend_agree);
    ask_on_send(voice_send);
    ask_on_say(say_ask);
    photos_load();
    bool notes_had = kept_load(&notes);
    kept_load(&calk);
    if (nvs_open("keypet", NVS_READONLY, &h) != ESP_OK) return;
    size_t menu_len = sizeof s;
    if (nvs_get_blob(h, "menu", s, &menu_len) == ESP_OK && menu_len && !s[menu_len - 1]) shell_menu_set(s);
    for (int i = 0; i < WEATHER_TOWNS; i++) {
        size_t n = sizeof s;
        if (nvs_get_str(h, wx_keys[i], s, &n) == ESP_OK) weather_set_town(i, s);
    }
    static const char *const lists[] = {"todo", "todon", "friend", "alm", "qr", "best"};
    for (int i = 0; i < 6; i++) {
        size_t size = 0;
        if (nvs_get_blob(h, lists[i], NULL, &size) != ESP_OK || !size) continue;
        void *data = malloc(size);
        if (data && nvs_get_blob(h, lists[i], data, &size) == ESP_OK) {
            if (i < 2) { /* the lists of before: read unless the notes in flash came already */
                if (!notes_had) todo_restore(lists[i], data, size);
                notes_old = true;
            }
            else if (i == 2) friend_restore(data, size);
            else if (i == 3) alarm_restore(data, size);
            else if (i == 4) qr_restore(data, size);
            else scores_restore(data, size);
        }
        free(data);
    }
    nvs_close(h);
    if (notes_old) todo_save(); /* the old lists become the notes kept in flash (written again if they were already) */
}

/* «Спросить»: a recording for the phone. The app hands it over (LVGL task); this task sends it as lines:
   "@V begin <samples> <rate> <bytes>", "@V d <base64>" (90 bytes each), "@V end". The phone answers
   with "ask ..." lines (ui/ask.h). */
static const uint8_t *volatile voice_data;
static volatile int voice_bytes, voice_samples;

static bool voice_send(const uint8_t *adpcm, int bytes, int samples)
{
    if (!ble_app_here() && !usb_serial_jtag_is_connected()) return false; /* on a cable: a computer can listen too */
    voice_bytes = bytes, voice_samples = samples, voice_data = adpcm;
    return true;
}

static void voice_pump(void) /* the debug task: the whole recording, waiting when the link is full */
{
    const uint8_t *d = voice_data;
    if (!d) return;
    voice_data = NULL;
    char t[160];
    int64_t t0 = esp_timer_get_time();
    snprintf(t, sizeof t, "@V begin %d %d %d\n", voice_samples, ASK_RATE, voice_bytes);
    put(t);
    for (int at = 0; at < voice_bytes; at += 90) {
        size_t out = 0;
        int k = voice_bytes - at < 90 ? voice_bytes - at : 90;
        memcpy(t, "@V d ", 5);
        mbedtls_base64_encode((unsigned char *)t + 5, sizeof t - 7, &out, d + at, (size_t)k);
        t[5 + out] = '\n', t[6 + out] = 0;
        put(t);
    }
    put("@V end\n");
    ESP_LOGI("ask", "recording sent: %d bytes in %lld ms", voice_bytes, (long long)(esp_timer_get_time() - t0) / 1000);
}

static void list_tell(uint32_t id, bool done)
{
    char t[40];
    snprintf(t, sizeof t, "@A %s %u\n", done ? "list_done" : "list_undone", (unsigned)id);
    put(t);
}

static void qr_out(const char *name, const char *data)
{
    char t[16 + QR_NAME + QR_DATA];
    snprintf(t, sizeof t, "@A qr %s|%s\n", name, data);
    put(t);
}

static bool app_line(char *line)
{
    if (!strncmp(line, "ota ", 4)) { ota_command(line + 4); return true; }
    if (!strncmp(line, "gal ", 4)) { photos_command(line + 4); return true; }
    if (!strcmp(line, "find") || !strcmp(line, "find stop")) { /* «Найти Биба» */
        ui_lock(), shell_find(!line[4]), ui_unlock();
        return true;
    }
    if (!strcmp(line, "findack") || !strcmp(line, "findover")) { /* the phone Bib looks for: ringing, found */
        ui_lock(), line[4] == 'a' ? phone_find_ack() : phone_find_over(), ui_unlock();
        return true;
    }
    /* "weather <line>" the first town, "weather2", "weather3" the others; "wxcount <n>": only that many are left */
    int town = !strncmp(line, "weather ", 8) ? 0 : !strncmp(line, "weather2 ", 9) ? 1 : !strncmp(line, "weather3 ", 9) ? 2 : -1;
    if (town >= 0) {
        const char *w = line + (town ? 9 : 8);
        ui_lock();
        bool ok = weather_set_town(town, w);
        ui_unlock();
        if (ok) weather_keep(town, w);
        put(ok ? "@A weather\n" : "@A weather?\n");
        return true;
    }
    if (!strncmp(line, "wxcount ", 8)) {
        int n = atoi(line + 8);
        ui_lock(), weather_count(n), ui_unlock();
        for (int i = n < 0 ? 0 : n; i < WEATHER_TOWNS; i++) weather_keep(i, NULL);
        return true;
    }
    if (!strncmp(line, "ask ", 4)) { /* «Спросить»: what the phone heard and what came of it (ask.h) */
        ui_lock(), ask_line(line + 4), ui_unlock();
        return true;
    }
    if (!strncmp(line, "far ", 4)) { /* the friend far away: "far on <it is there 0|1>", "far off", "far <marker, hex>" */
        const char *c = line + 4;
        uint8_t m[FRIEND_MARKER];
        unsigned byte;
        int i = 0;
        while (strlen(c) == 2 * FRIEND_MARKER && i < FRIEND_MARKER && sscanf(c + 2 * i, "%2x", &byte) == 1) m[i++] = (uint8_t)byte;
        ui_lock();
        if (!strncmp(c, "on ", 3)) friend_far(true, c[3] == '1');
        else if (!strcmp(c, "off")) friend_far(false, false);
        else if (i == FRIEND_MARKER) friend_far_heard(m);
        ui_unlock();
        return true;
    }
    if (!strncmp(line, "alarm ", 6)) { /* «Будильник»: the set from the phone, the list back, a try (alarm.h) */
        ui_lock(), alarm_command(line + 6, alarm_out), ui_unlock();
        return true;
    }
    if (!strcmp(line, "menu") || !strncmp(line, "menu ", 5)) { /* the menu's arrangement (shell.h); "menu -": as it came */
        char t[200] = "@A menu ";
        bool set = line[4] != 0, reset = set && !strcmp(line + 5, "-");
        ui_lock();
        if (set) shell_menu_set(reset ? NULL : line + 5);
        shell_menu(t + 8, sizeof t - 9);
        ui_unlock();
        if (set) list_keep("menu", t + 8, reset ? 0 : strlen(t + 8) + 1);
        strcat(t, "\n");
        put(t);
        return true;
    }
    if (!strncmp(line, "qr ", 3)) { /* «QR codes»: the phone's set whole ("qr begin", "qr add name|text", "qr end"), or
                                      "qr list": what is kept comes back as "@A qr name|text" lines, then "@A qr_end" */
        const char *c = line + 3;
        ui_lock();
        if (!strcmp(c, "begin")) qr_begin();
        else if (!strncmp(c, "add ", 4)) qr_add(c + 4);
        else if (!strcmp(c, "end")) qr_end();
        else if (!strcmp(c, "list")) qr_each(qr_out), put("@A qr_end\n");
        ui_unlock();
        return true;
    }
    if (!strncmp(line, "cal ", 4)) { /* «Календарь»: the phone's events whole, or "cal sum" (cal.h) */
        ui_lock(), cal_command(line + 4, put), ui_unlock();
        return true;
    }
    if (!strncmp(line, "list ", 5)) { /* «Заметки»: the phone's notes whole (todo.h), or what it asks about ticks */
        const char *c = line + 5;
        unsigned id;
        int done, at = 0;
        ui_lock();
        if (!strcmp(c, "begin")) todo_begin();
        else if (!strncmp(c, "name", 4)) todo_name(c[4] ? c + 5 : ""); /* a note may be nameless */
        else if (sscanf(c, "item %u %d %n", &id, &done, &at) == 2 && at) todo_add(id, done, c + at);
        else if (!strncmp(c, "more ", 5)) todo_more(c + 5);
        else if (!strcmp(c, "end")) todo_end();
        else if (!strcmp(c, "ticks")) todo_ticks(list_tell), put("@A list_ticks_end\n");
        else if (sscanf(c, "seen %u", &id) == 1) todo_seen(id);
        ui_unlock();
        return true;
    }
    if (!strcmp(line, "app") || !strncmp(line, "app ", 4)) { /* the app is here: it is the phone now */
        ble_app_phone(true);
        ui_lock(), phone_link(PHONE_ON, 0), ui_unlock();
        put("@A hello\n");
        ble_input_report();
        ble_relaxed();
        ble_bat = -2; /* the battery at once */
        return true;
    }
    long long unix_s;
    int tz;
    if (sscanf(line, "time %lld %d", &unix_s, &tz) == 2) { /* time <unix seconds> <minutes east of UTC> */
        struct timeval tv = {.tv_sec = (time_t)unix_s};
        settimeofday(&tv, NULL);
        tz_set(tz);
        return true;
    }
    /* what plays on the Android phone: "track <dur s> <pos s> <0|1> title|artist", "track none", "mvol <0..100>" */
    if (!strcmp(line, "track none")) { ui_lock(), phone_track(NULL, NULL, 0, 0, false), ui_unlock(); return true; }
    int tdur, tplay, tat = 0, tvol;
    float tpos;
    if (sscanf(line, "track %d %f %d %n", &tdur, &tpos, &tplay, &tat) == 3 && tat) {
        char *s = line + tat, *title = next_field(&s);
        ui_lock(), phone_track(title, s, tdur, tpos, tplay != 0), ui_unlock();
        return true;
    }
    if (sscanf(line, "mvol %d", &tvol) == 1) { ui_lock(), phone_volume(tvol / 100.0f), ui_unlock(); return true; }
    unsigned uid;
    int hh, mm, quiet, at = 0;
    if (sscanf(line, "note %u %d:%d %d %n", &uid, &hh, &mm, &quiet, &at) == 4 && at) { /* note <uid> <hh:mm> <quiet> app|title|text */
        char *s = line + at, *app = next_field(&s), *title = next_field(&s), *text = s;
        ui_lock(), phone_note(uid, app, title, text, hh, mm, quiet != 0), ui_unlock();
        return true;
    }
    /* a phone call: "call ring <uid> name|number", "call talk <uid> <s> name" (answered on Bib), "call over <missed 0|1>" */
    int talk_s, call_at = 0;
    if (sscanf(line, "call ring %u %n", &uid, &call_at) == 1 && call_at) {
        char *s = line + call_at, *name = next_field(&s);
        ui_lock(), phone_call(uid, name, s), ui_unlock();
        return true;
    }
    if (sscanf(line, "call talk %u %d %n", &uid, &talk_s, &call_at) == 2 && call_at) {
        ui_lock(), phone_call_talk(uid, line + call_at, talk_s), ui_unlock();
        return true;
    }
    if (!strncmp(line, "call over ", 10)) {
        ui_lock(), line[10] == '1' ? phone_call(0, NULL, NULL) : phone_call_gone(), ui_unlock();
        return true;
    }
    if (sscanf(line, "notegone %u", &uid) == 1) {
        ui_lock(), phone_note_gone(uid), ui_unlock();
        return true;
    }
    return false;
}

/* The key «Спросить» sends the server (worker/): written at the factory by tools/askkey.py, read by the app. "askkey" says
   it ("@A askkey <key>", "-" none); "askkey <key>" keeps it, "askkey -" forgets it. */
static void askkey(const char *set)
{
    char key[72] = "";
    nvs_handle_t h;
    if (nvs_open("keypet", set ? NVS_READWRITE : NVS_READONLY, &h) == ESP_OK) {
        if (set && (*set == '-' ? nvs_erase_key(h, "askkey") : nvs_set_str(h, "askkey", set)) == ESP_OK) nvs_commit(h);
        size_t n = sizeof key;
        if (nvs_get_str(h, "askkey", key, &n) != ESP_OK) key[0] = 0;
        nvs_close(h);
    }
    char t[96];
    snprintf(t, sizeof t, "@A askkey %s\n", key[0] ? key : "-");
    put(t);
}

static bool key_ok(const char *s) /* letters, digits, dots, dashes: it is a line to the server */
{
    size_t n = strlen(s);
    if (!n || n > 64) return false;
    for (; *s; s++)
        if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || *s == '.' || *s == '-' || *s == '_')) return false;
    return true;
}

static void command(char *line)
{
    if (!strncmp(line, "btname ", 7)) { ble_set_name(line + 7); config(); return; } /* the rest of the line, spaces and all */
    if (!strcmp(line, "askkey")) { askkey(NULL); return; }
    if (!strncmp(line, "askkey ", 7)) { if (key_ok(line + 7)) askkey(line + 7); return; }
    if (app_line(line)) return;
    char *arg[20];
    int n = 0;
    for (char *t = strtok(line, " \t\r"); t && n < 20; t = strtok(NULL, " \t\r")) arg[n++] = t;
    if (!n) return;
    const char *c = arg[0];
    float a1 = n > 1 ? strtof(arg[1], NULL) : 0, a2 = n > 2 ? strtof(arg[2], NULL) : 0;
    pet_t *p = bib_pet();
    if (!strcmp(c, "hist")) { hist_dump(); return; }
    if (!strcmp(c, "names")) { names(); return; }
    if (!strcmp(c, "tune")) { tune(); return; }
    if (!strcmp(c, "config")) { config(); return; }
    if (!strcmp(c, "pet")) { /* the app's «Stats»: each need in %, steps today, asleep */
        char t[96], more[32] = ""; /* "pet more": the day's goal (0 off), may he be fed, may he play; older apps take seven only */
        if (n > 1) snprintf(more, sizeof more, " %d %d %d", bib_feature_on(BIB_F_GOAL) ? STEP_GOAL : 0,
                            bib_can_feed() && p->food <= pet_tune.full_line, bib_can_play() && p->energy >= pet_tune.play_tired);
        snprintf(t, sizeof t, "@A pet %d %d %d %d %d %d %d%s\n", (int)(p->food * 100 + .5f), (int)(p->energy * 100 + .5f),
                 (int)(p->fun * 100 + .5f), (int)(p->love * 100 + .5f), (int)(p->walk * 100 + .5f), (int)p->steps_today, p->asleep, more);
        put(t);
        return;
    }
    if (!strcmp(c, "dicet")) { char t[96]; snprintf(t, sizeof t, "@D %s\n", apps_dice_timing()); put(t); return; }
    if (!strcmp(c, "stack")) { printf("stack: debug task %u bytes never used\n", (unsigned)uxTaskGetStackHighWaterMark(NULL)); return; }
    if (!strcmp(c, "status")) { /* "status full": everything each second over Bluetooth too (the developer page) */
        ble_full = n > 1 && !strcmp(arg[1], "full");
        ble_bat = -2;
        return;
    }
    if (!strcmp(c, "pm")) { esp_pm_dump_locks(stdout); return; } /* who keeps the chip awake */
    if (!strcmp(c, "sleep")) { char t[200]; sleep_report(t, sizeof t); put(t); return; }
    if (!strcmp(c, "hostpace")) {
        char t[16];
        snprintf(t, sizeof t, "@Q %d\n", ble_host_mode(n > 1 ? atoi(arg[1]) : -1));
        put(t);
        return;
    }
    if (!strcmp(c, "pace") && n == 6) { /* pace <link> <min> <max> <latency> <timeout>: try a link's pace, "@Q <error>" */
        char t[24];
        snprintf(t, sizeof t, "@Q %d\n", ble_try_pace(atoi(arg[1]), atoi(arg[2]), atoi(arg[3]), atoi(arg[4]), atoi(arg[5])));
        put(t);
        return;
    }
    if (!strcmp(c, "links")) { char t[240]; ble_links(t, sizeof t); put(t); return; }
    if (!strcmp(c, "loops")) { char t[120]; loop_report(t, sizeof t); put(t); return; }
    if (!strcmp(c, "qmi") && n > 1) { /* "qmi r <reg> [n]", "qmi w <reg> <val>", "qmi fifo", "qmi unit [bytes]"; hex or decimal */
        char t[200];
        qmi_debug(arg[1], n > 2 ? (int)strtol(arg[2], NULL, 0) : 0, n > 3 ? (int)strtol(arg[3], NULL, 0) : n > 2 && !strcmp(arg[1], "unit") ? (int)strtol(arg[2], NULL, 0) : 0, t, sizeof t);
        put(t);
        return;
    }
    if (!strcmp(c, "timers")) { esp_timer_dump(stdout); return; } /* every esp_timer: period, times armed and fired (with ESP_TIMER_PROFILING) */
    if (!strcmp(c, "pwr")) { /* "pwr <bits>": PWR_WAKES 1, PWR_RADIO 2, PWR_BATCH 4, PWR_CALM 8, PWR_PANEL 16 (all by default), for measuring; answers "@P <bits>" */
        if (n > 1) power_bits_set(atoi(arg[1]));
        char t[24];
        snprintf(t, sizeof t, "@P %d\n", power_bits());
        put(t);
        return;
    }
    if (!strcmp(c, "pmu")) { char t[200]; pmu_report(t, sizeof t); put(t); return; } /* the power chip's rails, only read */
    if (!strcmp(c, "bat")) { if (n > 1 && !strcmp(arg[1], "clear")) batlog_clear(); batlog_dump(put); return; }
    ui_lock();
    if (!strcmp(c, "mood") && n > 1) bib_set_mood((int)a1);
    else if (!strcmp(c, "auto")) bib_auto(true), demo_s = 0;
    else if (!strcmp(c, "react") && n > 1) bib_react((int)a1, n > 2 ? a2 : 3, bib_mood_name((int)a1));
    else if (!strcmp(c, "need") && n > 2) {
        float *v[5] = {&p->food, &p->energy, &p->fun, &p->love, &p->walk};
        if (a1 >= 0 && a1 < 5) *v[(int)a1] = clamp01(a2);
    } else if (!strcmp(c, "day") && n > 1) p->day_mood = a1 < -1 ? -1 : a1 > 1 ? 1 : a1;
    else if (!strcmp(c, "annoy") && n > 1) p->annoy = a1 < 0 ? 0 : a1;
    else if (!strcmp(c, "urge") && n > 2 && a1 >= 0 && a1 < PET_URGES) pet_tune.urges[(int)a1].line = a2 < 0.01f ? 0.01f : a2;
    else if (!strcmp(c, "pool") && n > 3) pet_tune.great = a1, pet_tune.good = a2, pet_tune.meh = strtof(arg[3], NULL);
    else if (!strcmp(c, "set") && n > 2 && pet_knob(arg[1])) *pet_knob(arg[1]) = a2;
    else if (!strcmp(c, "rare")) pet_rare_now(p, n > 1 ? bib_find_mood(arg[1]) : -1);
    else if (!strcmp(c, "game") && n > 1 && a1 >= 0 && a1 <= 2) bib_game((int)a1);
    else if (!strcmp(c, "feat") && n > 2) bib_feature((int)a1, a2 != 0), settings_save();
    else if (!strcmp(c, "friend")) { /* friend [send <1..8> | meet | forget]: the other Bib */
        if (n > 2 && !strcmp(arg[1], "send")) friend_send((int)a2);
        else if (n > 1 && !strcmp(arg[1], "meet")) friend_meet(true);
        else if (n > 1 && !strcmp(arg[1], "forget")) friend_forget();
        char t[128];
        snprintf(t, sizeof t, "@F %s\n", friend_report());
        put(t);
    }
    else if (!strcmp(c, "power") && n > 1) bib_power((int)a1), settings_save();      /* seconds to sleep, 0 never */
    else if (!strcmp(c, "eco") && n > 1) bib_eco(a1 != 0), settings_save();              /* energy saving */
    else if (!strcmp(c, "bright") && n > 1) settings_bright((int)a1), settings_save(); /* % */
    else if (!strcmp(c, "privacy") && n > 1) phone_set_privacy((int)a1), settings_save();
    else if (!strcmp(c, "lang") && n > 1 && lang_of(arg[1]) >= 0) { /* en, et, ru: the phone's choice, said on every connect */
        if (lang_of(arg[1]) != lang_now()) shell_language(lang_of(arg[1])), settings_save();
    }
    else if (!strcmp(c, "demo")) {
        demo_s = (int)a1, demo_n = 0, demo_k = 0, demo_next = 0;
        for (int i = 2; i < n && demo_n < BIB_MOOD_COUNT; i++) demo_list[demo_n++] = atoi(arg[i]);
        if (!demo_n) for (int i = 0; i < BIB_MOOD_COUNT; i++) demo_list[demo_n++] = i;
        if (!demo_s) bib_auto(true);
        else shell_home();
    } else if (!strcmp(c, "open") && n > 1) shell_open(arg[1]);
    else if (!strcmp(c, "home")) shell_home();
    else if (!strcmp(c, "night") && n > 1) { /* night 1 23 7 [25]: the schedule on, from 23:00 to 07:00 [at 25 %] */
        apps_night(a1 != 0, n > 2 ? (int)a2 : apps_night_from(), n > 3 ? atoi(arg[3]) : apps_night_to());
        if (n > 4) apps_night_level(atoi(arg[4]));
        settings_save();
    } else if (!strcmp(c, "nightnow") && n > 1) apps_night_set(a1 != 0), settings_save(); /* night by hand: 1 on, 0 off */
    else if (!strcmp(c, "dice") && n > 1) apps_dice_roll((int)a1); /* dice 20: throw a d20 */
    else if (!strcmp(c, "btn") && n > 1) shell_button((int)a1), shell_button_up((int)a1); /* a press, let go at once */
    else if (!strcmp(c, "meet")) bib_meet();
    else if (!strcmp(c, "update")) shell_updating(); /* the panel flashes next */
    else if (!strcmp(c, "dev")) bib_dev(n > 1 ? a1 != 0 : !bib_dev_on()); /* the developer overlay */
    else if (!strcmp(c, "feed")) bib_action(BIB_ACT_FEED);
    else if (!strcmp(c, "play")) bib_action(BIB_ACT_PLAY);
    else if (!strcmp(c, "hic")) bib_hiccups();
    else if (!strcmp(c, "dream")) bib_daydream();
    else if (!strcmp(c, "sleep")) pet_event(p, PET_SLEEP);
    else if (!strcmp(c, "wake")) pet_event(p, PET_WAKE);
    ui_unlock();
    if (!strcmp(c, "urge") || !strcmp(c, "pool") || !strcmp(c, "set")) tune();
}

static void debug_task(void *arg)
{
    (void)arg;
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.rx_buffer_size = 4096; /* the panel sends the notes at once */
    ble_lines = xQueueCreateWithCaps(200, 400, MALLOC_CAP_SPIRAM); /* the notes arrive at once, run as they come; internal RAM is scarce */
    hist_load();
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) vTaskDelete(NULL);
    static char line[400]; /* as long as Bluetooth's: a QR code's line */
    int len = 0;
    int64_t next_status = 0, next_hist = 0;
    for (;;) {
        uint8_t buf[64];
        static char bl[400];
        bool cable = usb_serial_jtag_is_connected();
        if (!cable && xQueueReceive(ble_lines, bl, pdMS_TO_TICKS(500))) command(bl);
        int r = usb_serial_jtag_read_bytes(buf, sizeof buf, cable ? pdMS_TO_TICKS(50) : 0);
        for (int i = 0; i < r; i++) {
            if (buf[i] == '\n') line[len] = 0, command(line), len = 0;
            else if (len < (int)sizeof line - 1) line[len++] = (char)buf[i];
        }
        while (xQueueReceive(ble_lines, bl, 0)) command(bl);
        voice_pump();
        notes_pump();
        int64_t now = esp_timer_get_time();
        if (now >= next_status) next_status = now + 1000000, ota_active() ? (void)0 : report(); /* quiet while updating */
        if (now >= next_hist && time(NULL) > 1735689600) { next_hist = now + 60000000; ui_lock(), hist_add(), ui_unlock(); }
        if (demo_s && now >= demo_next) { /* the show: one mood after another */
            demo_next = now + (int64_t)demo_s * 1000000;
            ui_lock(), bib_set_mood(demo_list[demo_k++ % demo_n]), ui_unlock();
        }
    }
}

/* 8 KB: it runs the app's lines - a forecast into NVS, a notification's banner and an update's screen drawn by LVGL */
void debug_start(void) { xTaskCreate(debug_task, "debug", 8192, NULL, 3, NULL); }

/* Firmware updates over Bluetooth, from the Bib app or the web panel (paired link only).
     "ota begin <bytes> <sha256 hex> [<packed bytes>]"  -> "@O ready <ATT MTU>" (or "@O error <why>"); packets up to
                                        MTU - 3 bytes. With <packed bytes> the answer is "@O ready <ATT MTU> z" and what
                                        is sent is the image as a zlib stream of that size (offsets and acks count its
                                        bytes); without the "z" (an older version) the image is sent as it is.
     data on the update characteristic: [offset, 4 bytes LE][bytes], in order -> "@O ack <bytes in>" now and then,
                                        "@O resend <offset>" after a gap, or after a packet there was no room for
     all in and written: checked (SHA-256 of what came, then the image's own check) -> "@O flash 0", "@O flash 100",
     "@O done", restart. "ota abort" stops; "ota info" -> "@O info <version> <build id>".
   The image goes into the spare slot as it comes, through a 256 KB ring in PSRAM, so an update no longer needs room for
   the whole image (it was 1.9 MB of ~2 MB free). The senders keep at most 24 KB unacknowledged, and the acks are held
   back while the ring is nearly full, so it does not overflow (a packet that still finds no room is asked for again).
   The spare slot is only made the one to boot once everything is in and right: until then the running version is not
   touched. With rollback on, a new version that does not come up is replaced by the one before (main.c marks it good
   after a while). */
#include "board.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "miniz.h" /* the unpacker in the chip's ROM */
#include "shell.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ota";
#define ACK_EVERY 8192
#define IDLE_MS 20000
#define PIECE 65536u /* the ring, in pieces (one big block of PSRAM is not always to be had) */
#define PIECES 4u
#define RING (PIECE * PIECES)
#define SLACK (64u * 1024)   /* acks stop this far short of a full ring: more than a sender keeps in flight */
#define SECTOR 4096u         /* one flash write: a whole sector, so each is erased just before it is written */
#define SECTORS_A_TURN 16    /* about half a second of erasing and writing, then the acks again */

static struct {
    uint8_t *piece[PIECES]; /* the ring */
    uint32_t size;       /* bytes to come: the image, or it packed */
    uint32_t image, out; /* the image's size, and how much of it is on flash */
    volatile uint32_t got, written; /* bytes in (the Bluetooth task), bytes taken out of the ring (the update task) */
    tinfl_decompressor *z; /* NULL: the image comes as it is */
    uint8_t *dict;         /* the unpacker's last 32 KB of output */
    tinfl_status zs;
    uint8_t sha[32];
    volatile bool receiving, gap, abort, busy; /* busy: from begin until restart or failure */
    int64_t last_data;
    TaskHandle_t task;
    const esp_partition_t *slot;
    esp_ota_handle_t h;
    bool open; /* h is begun and not yet ended */
    mbedtls_sha256_context sum;
} ota;

bool ota_active(void) { return ota.busy; }

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    char t[96];
    va_list a;
    va_start(a, fmt);
    vsnprintf(t, sizeof t - 1, fmt, a);
    va_end(a);
    strcat(t, "\n");
    debug_put(t);
}

static void screen(int step, int pct) /* step 1: receiving, 2: installing */
{
    ui_lock();
    shell_updating();
    shell_update_progress(step, pct);
    ui_unlock();
}

static void drop(void)
{
    for (unsigned i = 0; i < PIECES; i++) free(ota.piece[i]), ota.piece[i] = NULL;
    free(ota.z), ota.z = NULL;
    free(ota.dict), ota.dict = NULL;
    if (ota.open) esp_ota_abort(ota.h), ota.open = false; /* the half-written slot is left as it is: nothing boots it */
    mbedtls_sha256_free(&ota.sum);
}

static bool reserve(bool packed)
{
    bool ok = true;
    for (unsigned i = 0; i < PIECES && ok; i++) ok = (ota.piece[i] = heap_caps_malloc(PIECE, MALLOC_CAP_SPIRAM));
    if (ok && packed) {
        ota.z = heap_caps_malloc(sizeof *ota.z, MALLOC_CAP_SPIRAM);
        ota.dict = heap_caps_malloc(TINFL_LZ_DICT_SIZE, MALLOC_CAP_SPIRAM);
        ok = ota.z && ota.dict;
    }
    if (!ok) {
        ESP_LOGW(TAG, "no room for the ring: %u bytes of PSRAM free", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        drop();
    }
    return ok;
}

static uint8_t *in_ring(uint32_t at) { at %= RING; return ota.piece[at / PIECE] + at % PIECE; }

static void finish_failed(const char *why)
{
    ESP_LOGW(TAG, "update failed: %s", why);
    say("@O error %s", why);
    ota.receiving = false;
    drop();
    ui_lock();
    shell_updating_end();
    ui_unlock();
    ble_update_pace(false);
    ota.busy = false;
}

/* the picked file really is this firmware: an ESP image whose description says "keypet" */
static bool is_keypet(const uint8_t *b, uint32_t n)
{
    if (n < 32 + sizeof(esp_app_desc_t) || b[0] != 0xE9) return false;
    esp_app_desc_t d;
    memcpy(&d, b + 32, sizeof d);
    return d.magic_word == ESP_APP_DESC_MAGIC_WORD && !strncmp(d.project_name, "keypet", sizeof d.project_name);
}

static const char *put_image(const uint8_t *p, uint32_t k) /* the image's next bytes, onto flash. NULL: fine */
{
    if (!ota.out && !is_keypet(p, k)) return "not-bib"; /* the description is at the start */
    if (k > ota.image - ota.out) return "damaged";
    mbedtls_sha256_update(&ota.sum, p, k);
    if (esp_ota_write(ota.h, p, k) != ESP_OK) return "flash";
    ota.out += k;
    return NULL;
}

/* something to do: a sector in the ring, or the last of what comes, or unpacked bytes not yet taken */
static bool pending(void)
{
    uint32_t k = ota.got - ota.written;
    return k >= SECTOR || (k && ota.got == ota.size) || ota.zs == TINFL_STATUS_HAS_MORE_OUTPUT;
}

static const char *write_some(void) /* what has come, unpacked if it came packed, onto flash. NULL: fine */
{
    for (uint32_t from = ota.out; ota.out - from < SECTORS_A_TURN * SECTOR && pending();) {
        uint32_t at = ota.written, k = ota.got - at;
        if (k > SECTOR) k = SECTOR;
        if (k > PIECE - at % PIECE) k = PIECE - at % PIECE; /* unpacking leaves `at` anywhere: not past this piece */
        const uint8_t *p = in_ring(at);
        const char *why = NULL;
        if (!ota.z) {
            why = put_image(p, k);
        } else {
            uint32_t d = ota.out % TINFL_LZ_DICT_SIZE;
            size_t in = k, n = TINFL_LZ_DICT_SIZE - d;
            ota.zs = tinfl_decompress(ota.z, p, &in, ota.dict, ota.dict + d, &n,
                                      TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_HAS_MORE_INPUT);
            if (ota.zs < TINFL_STATUS_DONE || (ota.zs == TINFL_STATUS_DONE && at + in != ota.size)) return "damaged";
            if (n) why = put_image(ota.dict + d, n);
            k = in;
        }
        if (why) return why;
        ota.written = at + k;
    }
    return NULL;
}

static const char *install(void) /* all written: checked, then booted from next time. NULL: done; else why not */
{
    uint8_t sha[32];
    mbedtls_sha256_finish(&ota.sum, sha);
    if (memcmp(sha, ota.sha, 32)) return "damaged";
    screen(2, 0);
    say("@O flash 0");
    ota.open = false; /* esp_ota_end lets go of the handle either way */
    if (esp_ota_end(ota.h) != ESP_OK) return "check"; /* the image's own check of itself */
    screen(2, 100);
    say("@O flash 100");
    if (esp_ota_set_boot_partition(ota.slot) != ESP_OK) return "flash";
    return NULL;
}

static void ota_task(void *arg)
{
    (void)arg;
    uint32_t acked = 0;
    int shown = -1;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pending() ? 0 : pdMS_TO_TICKS(150)); /* more to write: no wait */
        if (ota.abort) { finish_failed("stopped"); break; }
        const char *why = write_some();
        if (why) { finish_failed(why); break; }
        int64_t idle = (esp_timer_get_time() - ota.last_data) / 1000;
        uint32_t got = ota.got, room = ota.written + RING - SLACK, ackable = got < room ? got : room;
        if (ota.gap && got - ota.written <= RING - SLACK) ota.gap = false, say("@O resend %u", (unsigned)got), acked = got;
        else if (ackable > acked && (ackable - acked >= ACK_EVERY || idle > 300 || (idle > 1500 && idle % 1500 < 150)))
            say("@O ack %u", (unsigned)ackable), acked = ackable;
        int pct = (int)((uint64_t)got * 100 / ota.size);
        if (pct != shown) shown = pct, screen(1, pct);
        if (ota.written == ota.size && ota.zs != TINFL_STATUS_HAS_MORE_OUTPUT) { /* short: the SHA-256 says so */
            ota.receiving = false;
            say("@O ack %u", (unsigned)got);
            why = install();
            if (why) { finish_failed(why); break; }
            ESP_LOGI(TAG, "update written: restarting");
            say("@O done");
            vTaskDelay(pdMS_TO_TICKS(1500));
            esp_restart();
        }
        if (idle > IDLE_MS) { finish_failed("timeout"); break; }
    }
    ota.task = NULL;
    vTaskDelete(NULL);
}

static bool hex32(const char *s, uint8_t *out)
{
    for (int i = 0; i < 32; i++) {
        unsigned v;
        if (sscanf(s + i * 2, "%2x", &v) != 1) return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

static void begin(const char *args)
{
    unsigned size, packed = 0;
    char sha[72];
    if (ota.busy) { say("@O error busy"); return; }
    if (sscanf(args, "%u %64s %u", &size, sha, &packed) < 2 || strlen(sha) != 64 || !hex32(sha, ota.sha)) { say("@O error bad-request"); return; }
    bool charging;
    int pct = shell_battery_level(&charging);
    if (!charging && pct >= 0 && pct < 30) { say("@O error battery"); return; }
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    if (size < 100000 || !slot || size > slot->size) { say("@O error too-big"); return; }
    mbedtls_sha256_init(&ota.sum); /* before anything that may drop() */
    bool z = packed && packed < size;
    if (!reserve(z)) { say("@O error memory"); return; }
    esp_err_t e = esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota.h); /* erases nothing yet: sector by sector */
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "esp_ota_begin: %s", esp_err_to_name(e));
        drop();
        say("@O error flash");
        return;
    }
    ota.open = true, ota.slot = slot;
    mbedtls_sha256_starts(&ota.sum, 0);
    ota.image = size, ota.size = z ? packed : size;
    ota.got = ota.written = ota.out = 0, ota.gap = ota.abort = false;
    ota.zs = TINFL_STATUS_NEEDS_MORE_INPUT;
    if (z) tinfl_init(ota.z);
    ota.last_data = esp_timer_get_time();
    ota.busy = ota.receiving = true;
    screen(1, 0);
    if (xTaskCreate(ota_task, "ota", 6144, NULL, 4, &ota.task) != pdPASS) { finish_failed("memory"); return; }
    ESP_LOGI(TAG, "receiving %u bytes for an image of %u", (unsigned)ota.size, size);
    say("@O ready %d%s", ble_debug_mtu(), z ? " z" : "");
    ble_update_pace(true);
}

void ota_command(const char *args)
{
    if (!strncmp(args, "begin ", 6)) begin(args + 6);
    else if (!strcmp(args, "abort")) ota.abort = ota.busy;
    else if (!strcmp(args, "info")) {
        const esp_app_desc_t *d = esp_app_get_description();
        say("@O info %s %02x%02x%02x%02x", d->version, d->app_elf_sha256[0], d->app_elf_sha256[1], d->app_elf_sha256[2], d->app_elf_sha256[3]);
    }
}

void ota_data(const uint8_t *d, int n) /* from the Bluetooth host task: only copy */
{
    if (!ota.receiving || n <= 4) return;
    uint32_t at = d[0] | d[1] << 8 | d[2] << 16 | (uint32_t)d[3] << 24, k = (uint32_t)n - 4;
    ota.last_data = esp_timer_get_time();
    if (at != ota.got) { /* a packet went missing (or came again): ask from where we are */
        if (at > ota.got) ota.gap = true;
        return;
    }
    if (k > ota.size - at) k = ota.size - at;
    if (at + k - ota.written > RING) { ota.gap = true; return; } /* no room: it is asked for again */
    for (uint32_t done = 0; done < k;) { /* a packet may straddle two pieces, or the ring's end */
        uint32_t to = (at + done) % RING, part = PIECE - to % PIECE < k - done ? PIECE - to % PIECE : k - done;
        memcpy(ota.piece[to / PIECE] + to % PIECE, d + 4 + done, part);
        done += part;
    }
    ota.got = at + k;
    if (ota.task && (ota.got % SECTOR < k || ota.got == ota.size)) xTaskNotifyGive(ota.task); /* a sector to write */
}

void ota_disconnected(void)
{
    if (ota.receiving) ota.abort = true;
}
